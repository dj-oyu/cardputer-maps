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
bool cz_map_japan_available(void);
bool cz_map_japan_contains(int lat, int lon);
bool cz_map_japan_open(int lat, int lon, cz_map_point_t *point);
/* Hint for the next ZIP cell, in E7 degrees. (0,0) cancels queued hints. */
void cz_map_japan_ahead(int lat, int lon);
/* Change national cells without losing a walking route. On success point
 * is the new fix and pin (if set) and path use the new grid origin. */
bool cz_map_japan_follow(int lat, int lon, cz_map_point_t *point, cz_map_point_t *pin,
                         cz_map_point_t *path, int count);
void cz_map_japan_close(void);
void cz_map_after_present(void);
const char *cz_map_japan_area(void);
int cz_map_pack_count(void);
int cz_map_pack_active(void);
const char *cz_map_pack_name(int i);
const cz_map_grid_t *cz_map_grid(int i);
bool cz_map_switch_pack(int i);
const char *cz_map_optional(const char *name, const char *fallback);

void cz_map_diagnose(char *text, size_t capacity);
