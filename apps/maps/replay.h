#pragma once
#include "atlas.h"

/* Snapshot a planned walk independently of subsequent route calculations. */
bool cz_map_trip(const cz_map_point_t *path, int count, unsigned limit);
void cz_map_trip_clear(void);
bool cz_map_trip_active(void);
int cz_map_remaining(unsigned second, cz_map_point_t fix, cz_map_point_t *path,
                     unsigned cap, int *metres);

/* Last sample time, inclusive. Later samples stay at the destination. */
unsigned cz_map_duration(void);
/* NUL-terminated RMC + GGA. Returns bytes excluding NUL or a negative CZ error. */
int cz_map_replay(unsigned second, char *out, size_t cap);
/* Local metres relative to the active map origin. */
void cz_map_project(i32 lat_e7, i32 lon_e7, int *east, int *north);
