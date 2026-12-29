#pragma once
#include "atlas.h"

/* Zero-initialize once per byte stream. Positions are signed degrees x 10^7. */
typedef struct {
    i32 lat_e7, lon_e7, speed_dkph, course_deg, alt_m;
    unsigned sats, hdop10, quality;
    bool course_valid;
    u64 rmc_ms, gga_ms;
    bool valid;
    u64 last_ms;
    unsigned len;
    char line[128];
} cz_map_gnss_t;

/* True at CR or LF for an accepted report, including an explicit loss of fix. */
bool cz_map_feed(cz_map_gnss_t *g, char byte, u64 now_ms);
bool cz_map_fresh(const cz_map_gnss_t *g, u64 now_ms);

/* Signed latitude/longitude in 1e-7 degrees. Bounds are metres relative to
 * the origin. Zone IX uses the packer's grid. Zone 0 accepts legacy metres
 * per degree or zero for the equirectangular defaults. */
typedef struct {
    i32 lat_e7, lon_e7;
    int zone, west, east, south, north, dx, dy;
} cz_map_grid_t;
extern const cz_map_grid_t cap_tokyo_grid, cap_sapporo_grid, cap_station_grid;
bool cz_map_grid_project(const cz_map_grid_t *grid, i32 lat_e7, i32 lon_e7,
                         cz_map_point_t *out);
