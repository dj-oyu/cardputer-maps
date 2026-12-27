#pragma once
#include "atlas.h"
#include "nmea.h"

typedef struct {
    cz_map_gnss_t gnss;
    cz_map_point_t center, position, pin;
    unsigned second, end;
    int mpp;
    bool follow, muted, pinned;
    struct { cz_map_point_t point; bool received; } trail[1536];
} cz_map_nav_t;

void cz_map_reset(cz_map_nav_t *nav);
void cz_map_advance(cz_map_nav_t *nav, unsigned seconds);
void cz_map_signal(cz_map_nav_t *nav);
bool cz_map_live(const cz_map_nav_t *nav);
