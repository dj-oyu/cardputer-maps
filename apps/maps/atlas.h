#pragma once
#include <cz/types.h>

typedef struct { int east, north; } cz_map_point_t;
extern const cz_map_point_t *cz_map_route;
extern unsigned cz_map_route_count;
bool cz_map_tokyo(void);
bool cz_map_load_route(const u8 *data, size_t size, bool buildings);
void cz_map_default(void);

void cz_map_basemap(void);
