#ifdef CZ_MAP_SD_TRIAL
#include "cap_gnss.h"
#include "nmea.h"
#include <cz/board.h>
#include <cz/board_ioe.h>
#include <cz/kernel.h>
#include <cz/services.h>
#include <cz/tty.h>
#include <math.h>
#include <string.h>

/* RX on GPIO15, 115200 8N1. The trial console routes bytes here with
 * IRQs masked. Only complete reports are published. Timestamp at receipt
 * so a delayed map redraw cannot turn an old report into a fresh fix. */
enum { SLOTS = 64 };
typedef struct {
    u64 ms;
    unsigned len;
    char data[128];
} sentence_t;
static sentence_t queue[SLOTS];
static volatile unsigned head, tail, received, dropped;
static unsigned partial;
static volatile bool capture;
static bool owned, powered_here, restore_error;
static unsigned valid, rmc, gga, fixes;
static cz_map_gnss_t receiver;

void cz_map_cap_rx_byte(u8 c)
{
    if (!capture) return;
    ++received;
    if (c == '$') {
        partial = 0;
        if (head - tail == SLOTS) {
            ++dropped;
            return;
        }
    } else if (!partial) {
        return;
    }
    sentence_t *s = &queue[head % SLOTS];
    if (c == '\r' || c == '\n') {
        s->ms = cz_time_ms();
        s->len = partial;
        ++head;
        partial = 0;
    } else if (c < ' ' || c > '~' || partial >= sizeof(s->data) - 1) {
        ++dropped;
        partial = 0;
    } else {
        s->data[partial++] = (char)c;
    }
}

static int digit16(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static void consume(const sentence_t *s)
{
    unsigned n = s->len;
    const char *p = s->data;
    if (n < 10 || p[n - 3] != '*') return;
    int hi = digit16(p[n - 2]), lo = digit16(p[n - 1]);
    if (hi < 0 || lo < 0) return;
    int sum = 0;
    for (unsigned j = 1; j < n - 3; ++j) sum ^= p[j];
    if (sum != (hi << 4 | lo)) return;
    ++valid;
    bool is_rmc = !memcmp(p + 3, "RMC,", 4);
    if (!is_rmc && memcmp(p + 3, "GGA,", 4)) return;
    for (unsigned j = 0; j < n; ++j) cz_map_feed(&receiver, p[j], s->ms);
    if (!cz_map_feed(&receiver, '\n', s->ms)) return;
    if (is_rmc) ++rmc;
    else ++gga;
    if (receiver.valid) ++fixes;
}

static void drain(void)
{
    /* Single core, cooperative threads. Producer cannot reuse our slot
     * until tail advances. Bound each pass even during sustained input. */
    unsigned end = head;
    while (tail != end) {
        sentence_t *s = &queue[tail % SLOTS];
        consume(s);
        memset(s, 0, sizeof *s);
        ++tail;
    }
}

bool cap_gnss_open(void)
{
    if (owned || cz_platform() != CZ_PLATFORM_HW) return false;
    owned = true;
    cz_ioe_state_t st;
    const unsigned bit = 1u << CZ_IOE_EXT_5V_OUT;
    if (cz_ioe_get_state(&st) || !st.hw || !(st.dir & bit)) {
        owned = false;
        return false;
    }
    powered_here = !(st.out & bit);
    if (powered_here && cz_ioe_gpio_write(CZ_IOE_EXT_5V_OUT, true)) {
        powered_here = false;
        owned = false;
        return false;
    }
    valid = rmc = gga = fixes = 0;
    restore_error = false;
    received = dropped = head = tail = partial = 0;
    capture = true;
    return true;
}

void cap_gnss_close(void)
{
    if (!capture) return;
    capture = false;
    drain();
    memset(queue, 0, sizeof queue);
    memset(&receiver, 0, sizeof receiver);
    if (powered_here && cz_ioe_gpio_write(CZ_IOE_EXT_5V_OUT, false))
        restore_error = cz_ioe_gpio_write(CZ_IOE_EXT_5V_OUT, false) != 0;
    powered_here = owned = false;
}

static unsigned status(cz_map_point_t *out)
{
    if (!capture) return CAP_OFF;
    drain();
    if (!cz_map_fresh(&receiver, cz_time_ms())) return CAP_NO_FIX;
    /* Local second-order expansion of the converter's Zone IX projection
     * around the Tokyo origin, including grid convergence. Offsets account
     * for rounding the pack origin to eighths of a metre. Use this only
     * within the trial area. Subtract in double to avoid signed overflow. */
    double x = (receiver.lon_e7 - 1397640000.0) / 1e7;
    double y = (receiver.lat_e7 - 356812000.0) / 1e7;
    if (x < -0.01 || x > 0.04 || y < -0.006 || y > 0.006) return CAP_OUTSIDE;
    int e = (int)round(-0.03522 + 90516.14726*x + 78.30490*y - 1129.39923*x*y
                       - 0.30828*x*x + 0.95814*y*y);
    int n = (int)round(-0.03651 - 63.88794*x + 110942.03285*y - 0.75569*x*y
                       + 460.731*x*x + 9.23158*y*y);
    if (e < -700 || e > 3100 || n < -530 || n > 530) return CAP_OUTSIDE;
    if (out) *out = (cz_map_point_t){e, n};
    return CAP_INSIDE;
}

bool cap_gnss_poll(cz_map_point_t *point) { return status(point) == CAP_INSIDE; }
bool cap_has_fix(void) { return status(NULL) >= CAP_OUTSIDE; }
bool cap_power_error(void) { return restore_error; }

void cap_stats(unsigned v[6])
{
    if (capture) drain();
    v[0] = received;
    v[1] = valid;
    v[2] = rmc;
    v[3] = gga;
    v[4] = fixes;
    v[5] = dropped;
}

void cap_gnss_stats(unsigned v[8])
{
    v[6] = status(NULL);
    cap_stats(v);
    v[7] = restore_error;
}

static int capstat(cz_tty_t *tty, int argc, char **argv)
{
    bool test = argc == 2 && !strcmp(argv[1], "test");
    if (argc != 1 && !test) return 1;
    if (test) {
        if (!cap_gnss_open()) return 1;
        for (int sec = 0; sec < 24; ++sec) {
            if (cz_shell_sleep(tty, 1000)) break;
            drain();
        }
    }
    unsigned v[8];
    cap_gnss_stats(v);
    if (test) cap_gnss_close();
    cz_tty_printf(tty, "cap rx=%u valid=%u rmc=%u gga=%u fixes=%u drops=%u status=%u restore_error=%u\n",
                  v[0], v[1], v[2], v[3], v[4], v[5], v[6], (unsigned)restore_error);
    return restore_error || (test && !(v[2] || v[3]));
}
CZ_SHELL_CMD(capstat, "capstat [test] - receive-only GNSS counters (24 s test)", capstat);
#endif
