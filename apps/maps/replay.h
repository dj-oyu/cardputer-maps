#pragma once
#include <cz/types.h>

/* Last sample time, inclusive. Later samples stay at the destination. */
unsigned cz_map_duration(void);
/* NUL-terminated RMC + GGA. Returns bytes excluding NUL or a negative CZ error. */
int cz_map_replay(unsigned second, char *out, size_t cap);
/* Local metres relative to the active map origin. */
void cz_map_project(i32 lat_e7, i32 lon_e7, int *east, int *north);
