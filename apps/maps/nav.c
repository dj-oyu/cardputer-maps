#include "nav.h"
#include "replay.h"
#include <string.h>

bool cz_map_live(const cz_map_nav_t *n)
{
    return cz_map_fresh(&n->gnss, n->second * 1000ULL);
}

static void sample(cz_map_nav_t *n)
{
    if (n->muted) return;
    char bytes[200];
    int count = cz_map_replay(n->second, bytes, sizeof bytes);
    bool accepted = false;
    for (int i = 0; i < count; ++i)
        accepted |= cz_map_feed(&n->gnss, bytes[i], n->second * 1000ULL);
    if (!accepted || !cz_map_live(n)) return;
    cz_map_project(n->gnss.lat_e7, n->gnss.lon_e7, &n->position.east, &n->position.north);
    if (n->follow) n->center = n->position;
    if (n->second < CZ_ARRAY_SIZE(n->trail)) {
        n->trail[n->second].point = n->position;
        n->trail[n->second].received = true;
    }
}

void cz_map_reset(cz_map_nav_t *n)
{
    memset(n, 0, sizeof *n);
    n->mpp = 4;
    n->follow = true;
    n->end = cz_map_duration();
    sample(n);
}

void cz_map_advance(cz_map_nav_t *n, unsigned seconds)
{
    while (seconds-- && n->second < n->end) {
        ++n->second;
        sample(n);
    }
}

void cz_map_signal(cz_map_nav_t *n)
{
    n->muted = !n->muted;
    if (!n->muted) sample(n);
}
