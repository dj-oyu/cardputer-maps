#pragma once
#include "atlas.h"

bool cz_map_open_city(void);
void cz_map_close_city(void);
void cz_map_city(bool buildings);
void cz_map_remote_city(u8 *data, size_t size);
bool cz_map_has_tiles(void);
bool cz_map_has_graph(void);
bool cz_map_has_buildings(void);

#include "nmea.h"
int cz_map_pack_count(void);
int cz_map_pack_active(void);
const char *cz_map_pack_name(int i);
const cz_map_grid_t *cz_map_grid(int i);
bool cz_map_switch_pack(int i);
const char *cz_map_optional(const char *name, const char *fallback);
