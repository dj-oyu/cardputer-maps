#include "atlas.h"

static const cz_map_point_t town[] = {
    {0,0}, {220,0}, {360,140}, {600,140}, {600,400}, {220,400},
    {0,180}, {-300,180}, {-500,-20}, {-500,-300}, {-160,-300}, {0,-140}, {0,0}
};
const cz_map_point_t *cz_map_route = town;
unsigned cz_map_route_count = CZ_ARRAY_SIZE(town);
static cz_map_point_t walk[128];

bool cz_map_tokyo(void) { return cz_map_route == walk; }

void cz_map_default(void)
{
    cz_map_route = town;
    cz_map_route_count = CZ_ARRAY_SIZE(town);
}

static int coord(const u8 *p)
{
    return (i16)(p[0] | (p[1] << 8));
}

/* Validate all records before switching routes. This is the only input
 * boundary for SD geometry, including the optional building layer. */
bool cz_map_load_route(const u8 *data, size_t size, bool buildings)
{
    const u8 *route = NULL;
    unsigned count = 0;
    if (!data || !size) return false;
    while (size) {
        if (size < 4) return false;
        int kind = data[0], n = coord(data+2);
        if (buildings ? kind != 10 : (kind < 1 || kind > 8)) return false;
        if (n < 2 || n > 128 || (size_t)(4+4*n) > size) return false;
        if (kind == 7) {
            if (route) return false;
            route = data+4;
            count = n;
        }
        for (int i = 4; i < 4+4*n; i += 2) {
            int v = coord(data+i);
            if (v < -2048 || v > 2048) return false;
        }
        data += 4+4*n;
        size -= 4+4*n;
    }
    if (buildings) return true;
    if (!route) return false;
    unsigned distance = 0;
    for (unsigned i = 0; i < count; ++i) {
        int x = coord(route+4*i), y = coord(route+4*i+2);
        if (i) {
            int dx = x-coord(route+4*i-4), dy = y-coord(route+4*i-2);
            distance += (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
        }
    }
    if (!distance || distance > 2000) return false;
    for (unsigned i = 0; i < count; ++i)
        walk[i] = (cz_map_point_t){coord(route+4*i), coord(route+4*i+2)};
    cz_map_route = walk;
    cz_map_route_count = count;
    return true;
}
