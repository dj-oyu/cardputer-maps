#include "cap_gnss.h"
#ifndef CZ_MAP_CAP_HOST
#include <cz/kernel.h>
#include <cz/tty.h>
#if __has_include(<cz/board_ioe.h>) && __has_include(<cz/services.h>)
#define MAP_CAP_IO 1
#include <cz/board.h>
#include <cz/board_ioe.h>
#include <cz/services.h>
#endif
#endif
#include <string.h>

/* RX on GPIO15, 115200 8N1. The console routes bytes here with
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
static bool restore_error;
static u64 opened_ms, report_ms, resume_ms;
#ifdef MAP_CAP_IO
static bool owned, powered_here;
#endif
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
    report_ms = s->ms;
    if (is_rmc) ++rmc;
    else ++gga;
    if (receiver.valid) ++fixes;
}

static void drain(void)
{
    /* Single core, cooperative threads. Producer cannot reuse our slot
     * until tail advances. Bound each pass even during sustained input. */
    unsigned end = head;
    bool full = end - tail == SLOTS;
    while (tail != end) {
        sentence_t *s = &queue[tail % SLOTS];
        consume(s);
        memset(s, 0, sizeof *s);
        ++tail;
    }
    /* A long modal dialog may fill the IRQ queue. Allow the next live
     * cycle through before classifying the receiver as disconnected.
     * Never retimestamp the old fixes themselves. */
    if (full && (rmc || gga)) resume_ms = cz_time_ms();
}

int cap_ext_state(void)
{
#ifdef MAP_CAP_IO
    cz_ioe_state_t st;
    const unsigned bit = 1u << CZ_IOE_EXT_5V_OUT;
    if (cz_platform()==CZ_PLATFORM_HW && !cz_ioe_get_state(&st) && st.hw && (st.dir & bit))
        return st.out & bit ? CAP_EXT_ON : CAP_EXT_OFF;
#endif
    return CAP_EXT_UNKNOWN;
}

/* An explicit OFF command can disable a previously enabled rail. Never
 * interfere with another active receiver session (e.g. capstat test). */
bool cap_ext_disable(void)
{
#ifdef MAP_CAP_IO
    if (owned || cap_ext_state()!=CAP_EXT_ON) return false;
    restore_error = cz_ioe_gpio_write(CZ_IOE_EXT_5V_OUT,false)!=0;
    return !restore_error;
#else
    return false;
#endif
}

bool cap_gnss_open(void)
{
#ifndef MAP_CAP_IO
    /* Standalone SDK has no IO expander. The OS build supplies the driver. */
    return false;
#else
    if (owned || cz_platform() != CZ_PLATFORM_HW) return false;
    owned = true;
    int state=cap_ext_state();
    if (state==CAP_EXT_UNKNOWN) {
        owned = false;
        return false;
    }
    powered_here = state==CAP_EXT_OFF;
    if (powered_here && cz_ioe_gpio_write(CZ_IOE_EXT_5V_OUT, true)) {
        powered_here = false;
        owned = false;
        return false;
    }
    valid = rmc = gga = fixes = 0;
    restore_error = false;
    received = dropped = head = tail = partial = 0;
    opened_ms = report_ms = resume_ms = cz_time_ms();
    capture = true;
    return true;
#endif
}

void cap_gnss_close(void)
{
    if (!capture) return;
    capture = false;
    drain();
    memset(queue, 0, sizeof queue);
    memset(&receiver, 0, sizeof receiver);
#ifdef MAP_CAP_IO
    if (powered_here && cz_ioe_gpio_write(CZ_IOE_EXT_5V_OUT, false))
        restore_error = cz_ioe_gpio_write(CZ_IOE_EXT_5V_OUT, false) != 0;
    powered_here = owned = false;
#endif
}

unsigned cap_gnss_read(cz_map_gnss_t *fix, cz_map_point_t *point, const cz_map_grid_t *grid)
{
    if (fix) memset(fix, 0, sizeof *fix);
    if (!capture) return CAP_OFF;
    drain();
    u64 now = cz_time_ms();
    /* A powered receiver may have no satellites for several minutes. Keep
     * waiting while it is reporting, even if every report has no fix. */
    if (now - (rmc || gga ? report_ms : opened_ms) >= 8000 &&
        now - resume_ms >= 3000) return CAP_NO_DEVICE;
    if (!cz_map_fresh(&receiver, now)) return fixes ? CAP_LOST : CAP_NO_FIX;
    if (fix) {
        *fix = receiver;
        /* The two report streams can stop independently. Never keep an
         * old heading alive just because a new GGA position arrived. */
        if (now - fix->rmc_ms >= 3000) {
            fix->course_valid = false;
            fix->course_deg = fix->speed_dkph = 0;
        }
        if (now - fix->gga_ms >= 3000) {
            fix->quality = fix->hdop10 = fix->sats = 0;
            fix->alt_m = 0;
        }
    }
    return cz_map_grid_project(grid, receiver.lat_e7, receiver.lon_e7, point)
        ? CAP_INSIDE : CAP_OUTSIDE;
}

static unsigned status(cz_map_point_t *out)
{
    return cap_gnss_read(NULL, out, &cap_station_grid);
}

bool cap_gnss_poll(cz_map_point_t *point) { return status(point) == CAP_INSIDE; }
bool cap_has_fix(void)
{
    unsigned state = status(NULL);
    return state == CAP_INSIDE || state == CAP_OUTSIDE;
}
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

#ifndef CZ_MAP_CAP_HOST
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
    unsigned satellites=receiver.sats;
    if (test) cap_gnss_close();
    cz_tty_printf(tty, "cap rx=%u valid=%u rmc=%u gga=%u fixes=%u drops=%u status=%u restore_error=%u sats=%u\n",
                  v[0], v[1], v[2], v[3], v[4], v[5], v[6], (unsigned)restore_error, satellites);
    return restore_error || (test && !(v[2] || v[3]));
}
CZ_SHELL_CMD(capstat, "capstat [test] - receive-only GNSS counters (24 s test)", capstat);
#endif
