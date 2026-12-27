#pragma once
#include <cz/types.h>

/* Zero-initialize once per byte stream. Positions are signed degrees x 10^7. */
typedef struct {
    i32 lat_e7, lon_e7, speed_dkph, course_deg, alt_m;
    unsigned sats;
    bool valid;
    u64 last_ms;
    unsigned len;
    char line[128];
} cz_map_gnss_t;

/* True at CR or LF for an accepted report, including an explicit loss of fix. */
bool cz_map_feed(cz_map_gnss_t *g, char byte, u64 now_ms);
bool cz_map_fresh(const cz_map_gnss_t *g, u64 now_ms);
