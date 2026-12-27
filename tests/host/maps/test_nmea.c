#include <assert.h>
#include "nmea.h"

static bool send_body(cz_map_gnss_t *g, const char *s, u64 ms)
{
    const char hex[] = "0123456789abcdef";
    unsigned sum = 0;
    assert(!cz_map_feed(g, '$', ms));
    for (; *s; ++s) {
        sum ^= (unsigned char)*s;
        assert(!cz_map_feed(g, *s, ms));
    }
    assert(!cz_map_feed(g, '*', ms));
    assert(!cz_map_feed(g, hex[sum >> 4], ms));
    assert(!cz_map_feed(g, hex[sum & 15], ms));
    return cz_map_feed(g, '\n', ms);
}

void test_nmea(void)
{
    cz_map_gnss_t g = {0};
    assert(!cz_map_fresh(&g, 0));
    const char *rmc = "GNRMC,120000,A,1230.0000,S,04515.0000,W,10.0,359.9,010126,,,A";
    assert(send_body(&g, rmc, 100));
    assert(g.lat_e7 == -125000000 && g.lon_e7 == -452500000);
    assert(g.speed_dkph == 185 && g.course_deg == 0);
    assert(!cz_map_fresh(&g, 99) && cz_map_fresh(&g, 100));
    assert(cz_map_fresh(&g, 3099) && !cz_map_fresh(&g, 3100));

    assert(send_body(&g, "GPGGA,120004,0000.00006,N,00000.00012,E,1,09,1,-3.5,M,,,,", 4100));
    assert(g.lat_e7 == 10 && g.lon_e7 == 20);
    assert(g.sats == 9 && g.alt_m == -4 && g.speed_dkph == 185);
    assert(cz_map_fresh(&g, 4100));

    const char *bad[] = {
        "GNRMC,120005,A,1260.0,N,04500.0,E,0,0",
        "GNRMC,120005,A,9000.1,S,04500.0,E,0,0",
        "GNRMC,120005,A,1230.0,E,04500.0,E,0,0",
        "GNRMC,120005,A,1230.0,N,18000.1,W,0,0",
        "GNRMC,120005,A,1230.0,N,04500.0,E,9999999999999999999999,0",
        "GNRMC,120005,A,1230.0,N,04500.0,E,0,361",
        "GNRMC,120005,A,1230.0,N,04500.0,E,0,1.2.3",
        "GNGGA,120005,1230.0,N,04500.0,E,1,10,1,5,ft",
        "GNGGA,120005,1230.0,N,04500.0,E,1,123,1,5,M",
        "GNGGA,120005,1230.0,N,04500.0,E,X,10,1,5,M",
        "GPGLL,1230.0,N,04500.0,E,120005,A",
        "GNRMC,120005,V",
    };
    for (unsigned i = 0; i < CZ_ARRAY_SIZE(bad); ++i)
        assert(!send_body(&g, bad[i], 5100));
    for (const char *p = "noise$GNRMC,,V,,,,,,*XY\r\n$GNRMC,,V,,,,,,*00\n$"; *p; ++p)
        assert(!cz_map_feed(&g, *p, 5100));
    for (int i = 0; i < 512; ++i) assert(!cz_map_feed(&g, 'a', 5100));
    assert(g.valid && g.lat_e7 == 10 && g.lon_e7 == 20 && g.last_ms == 4100);
    assert(g.sats == 9 && g.alt_m == -4 && g.speed_dkph == 185);

    assert(send_body(&g, "GNRMC,120006,V,,,,,,,010126,,,N", 6100));
    assert(!cz_map_fresh(&g, 6100) && g.last_ms == 4100 && g.lat_e7 == 10);
    assert(g.sats == 0 && g.speed_dkph == 0);
    assert(!cz_map_feed(&g, '$', 6101));
    assert(!cz_map_feed(&g, 'G', 6101));
    assert(send_body(&g, "GPRMC,120007,A,9000,N,18000,W,,", 7100));
    assert(g.valid && g.lat_e7 == 900000000 && g.lon_e7 == -1800000000);
    assert(send_body(&g, "GNGGA,120008,,,,,0,00,,,,,,,", 8100));
    assert(!g.valid && g.last_ms == 7100);
    assert(send_body(&g, rmc, 9100) && cz_map_fresh(&g, 9100));
}
