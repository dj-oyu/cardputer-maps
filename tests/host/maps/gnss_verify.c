/* Simulate time, the extension rail and the byte IRQ without any serial IO. */
#include <assert.h>
#include <stdio.h>
#include "cap_gnss.h"

#define CZ_MAP_CAP_HOST
#define MAP_CAP_IO
enum { CZ_PLATFORM_HW = 1, CZ_IOE_EXT_5V_OUT = 12 };
typedef struct { bool hw; unsigned dir, out; } cz_ioe_state_t;
static u64 ms;
static unsigned writes;
static bool rail, fail;
static u64 cz_time_ms(void) { return ms; }
static int cz_platform(void) { return CZ_PLATFORM_HW; }
static int cz_ioe_get_state(cz_ioe_state_t *s)
{
    unsigned bit = 1u << CZ_IOE_EXT_5V_OUT;
    *s = (cz_ioe_state_t){true, bit, rail ? bit : 0};
    return 0;
}
static int cz_ioe_gpio_write(int pin, bool level)
{
    assert(pin == CZ_IOE_EXT_5V_OUT);
    ++writes;
    if (fail) return -CZ_EIO;
    rail = level;
    return 0;
}
#include "../../../apps/maps/cap_gnss.c"

static void send_report(const char *body)
{
    unsigned sum = 0;
    cz_map_cap_rx_byte('$');
    for (; *body; ++body) {
        sum ^= *body;
        cz_map_cap_rx_byte(*body);
    }
    char end[6];
    snprintf(end, sizeof end, "*%02X\r\n", sum & 255);
    for (int i = 0; i < 5; ++i) cz_map_cap_rx_byte(end[i]);
}

int main(void)
{
    cz_map_point_t pos = {1,2};
    cz_map_gnss_t fix;
    assert(cap_gnss_read(&fix, &pos, &cap_station_grid) == CAP_OFF);
    assert(cap_ext_state()==CAP_EXT_OFF);
    assert(cap_gnss_open() && rail && !cap_gnss_open());
    assert(cap_ext_state()==CAP_EXT_ON && !cap_ext_disable());
    ms = 8000;
    assert(cap_gnss_read(&fix, &pos, &cap_station_grid) == CAP_NO_DEVICE);
    assert(!cap_has_fix() && !fix.valid && pos.east == 1 && pos.north == 2);
    cap_gnss_close();
    assert(!rail && writes == 2);
    rail = true;
    assert(cap_gnss_open());
    send_report("GNRMC,123000,V,,,,,,,010126,,,N");
    assert(cap_gnss_read(&fix, &pos, &cap_station_grid) == CAP_NO_FIX);
    const char *gga = "GNGGA,123002,3540.872,N,13945.840,E,1,09,0.9,13.8,M,,,,";
    ms += 1000;
    send_report("GNRMC,123001,A,3540.872,N,13945.840,E,2,47,010126,,,A");
    send_report(gga);
    assert(cap_gnss_read(&fix, &pos, &cap_station_grid) == CAP_INSIDE);
    assert(fix.valid && pos.east == 0 && pos.north == 0);
    assert(fix.course_valid && fix.course_deg == 47 && fix.speed_dkph == 37);
    assert(fix.sats == 9 && fix.hdop10 == 9 && fix.quality == 1);
    ms += 3000;
    assert(cap_gnss_read(&fix, &pos, &cap_station_grid) == CAP_LOST && !fix.valid);
    send_report(gga);
    assert(cap_gnss_read(&fix, &pos, &cap_station_grid) == CAP_INSIDE);
    assert(!fix.course_valid && !fix.speed_dkph);
    ms += 3000;
    send_report("GNRMC,123007,A,4304.116,N,14121.054,E,2,,010126,,,A");
    pos.east = 123;
    assert(cap_gnss_read(&fix, &pos, &cap_station_grid) == CAP_OUTSIDE && fix.valid);
    assert(pos.east == 123 && !fix.sats && !fix.quality && !fix.hdop10 && !fix.course_valid);
    assert(cap_gnss_read(&fix, &pos, &cap_sapporo_grid) == CAP_INSIDE);
    assert(pos.east == 0 && pos.north == 0);
    send_report("GNGGA,123008,,,,,0,00,,,,,,,");
    assert(cap_gnss_read(&fix, &pos, &cap_sapporo_grid) == CAP_LOST);
    for (int i = 0; i < 65; ++i) send_report(gga);
    ms += 12000;
    assert(cap_gnss_read(&fix, &pos, &cap_station_grid) == CAP_LOST && !fix.valid);
    send_report(gga);
    assert(cap_gnss_read(&fix, &pos, &cap_station_grid) == CAP_INSIDE);
    ms += 8000;
    assert(cap_gnss_read(&fix, &pos, &cap_station_grid) == CAP_NO_DEVICE);
    cap_gnss_close();
    assert(rail && writes == 2);
    rail = false;
    assert(cap_gnss_open());
    fail = true;
    cap_gnss_close();
    assert(cap_power_error() && writes == 5);
    assert(cap_ext_state()==CAP_EXT_ON && !cap_ext_disable());
    fail=false;
    assert(cap_ext_disable() && cap_ext_state()==CAP_EXT_OFF);
    assert(cz_map_grid_project(&cap_station_grid,356842000,1397887000,&pos));
    assert(pos.east == 2236 && pos.north == 332);
    assert(cz_map_grid_project(&cap_station_grid,356780000,1397620000,&pos));
    assert(pos.east == -181 && pos.north == -355);
    assert(cz_map_grid_project(&cap_tokyo_grid,356780000,1397620000,&pos));
    assert(pos.east == -181 && pos.north == -355);
    cz_map_grid_t grid = {.lat_e7=600000000, .lon_e7=1799990000};
    assert(cz_map_grid_project(&grid,600010000,-1799990000,&pos));
    assert(pos.east == 111 && pos.north == 111);
    grid.zone = 7;
    assert(!cz_map_grid_project(&grid,600010000,-1799990000,&pos));
    puts("Maps GNSS power, timeout, recovery, stale motion and local projections passed");
}
