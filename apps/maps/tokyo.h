#pragma once
#include "atlas.h"

bool cz_map_open_city(void);
void cz_map_close_city(void);
void cz_map_city(bool buildings);
void cz_map_remote_city(u8 *data, size_t size);
bool cz_map_has_tiles(void);
bool cz_map_has_gl(void);
bool cz_map_has_graph(void);
