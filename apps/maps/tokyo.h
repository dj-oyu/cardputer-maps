#pragma once
#include "atlas.h"

bool cz_map_open_city(void);
void cz_map_close_city(void);
void cz_map_city(bool buildings, bool cpu_only);
void cz_map_remote_city(u8 *data, size_t size);
void cz_map_toggle_roads(void);
bool cz_map_gpu_roads(void);
bool cz_map_accelerated(void);
const char *cz_map_projection(bool cycle);
bool cz_map_has_tiles(void);
bool cz_map_has_v3d(void);
bool cz_map_has_graph(void);
void cz_map_toggle_backend(void);
bool cz_map_gl(void);
