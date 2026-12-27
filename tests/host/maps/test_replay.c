#include "atlas.h"
#include "nmea.h"
#include "replay.h"
#include <assert.h>
#include <string.h>

void test_replay(void)
{
    char data[200], copy[200];
    unsigned duration = cz_map_duration();
    assert(duration > 0);
    int n = cz_map_replay(0, data, sizeof(data));
    assert(n > 0 && !strncmp(data, "$GNRMC,120000,A,", 16));
    assert(cz_map_replay(0, copy, n) == -CZ_ENOSPC);
    assert(cz_map_replay(0, copy, n + 1) == n && !strcmp(data, copy));
    assert(cz_map_replay(0, copy, 0) == -CZ_ENOSPC);

    cz_map_gnss_t g = {0};
    unsigned next = 0;
    int x = cz_map_route[0].east, y = cz_map_route[0].north;
    for (unsigned t = 0; t <= duration; t++) {
        n = cz_map_replay(t, data, sizeof(data));
        assert(n > 0 && strlen(data) == (size_t)n);
        assert(strstr(data, "\r\n$GNGGA,") && !strcmp(data + n - 2, "\r\n"));
        unsigned reports = 0;
        for (int i = 0; i < n; i++) reports += cz_map_feed(&g, data[i], t * 1000);
        assert(reports == 2 && g.valid && g.sats == 9 && g.alt_m == 22);
        assert(t < duration ? g.speed_dkph > 0 : g.speed_dkph == 0);
        int east, north;
        cz_map_project(g.lat_e7, g.lon_e7, &east, &north);
        int dx = east - x, dy = north - y;
        assert(dx * dx + dy * dy <= 14 * 14);
        x = east;
        y = north;
        while (next < cz_map_route_count && cz_map_route[next].east == x &&
               cz_map_route[next].north == y) next++;
    }
    assert(next == cz_map_route_count);
    assert(cz_map_replay(duration + 1, copy, sizeof(copy)) == n && !strcmp(data, copy));
}
