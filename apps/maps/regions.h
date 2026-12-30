#pragma once
#include "nav.h"

enum { MAP_JAPAN, MAP_KANTO, MAP_HOKKAIDO, MAP_SAPPORO = 9 };
bool cz_map_region_open(int id);
void cz_map_region_reset(void);
void cz_map_region_close(void);
bool cz_map_region_active(void);
bool cz_map_sapporo(void);
void cz_map_region_draw(const cz_map_nav_t *nav, bool gps, bool browse, bool hud);
void cz_map_region_key(int key, int backend);
/* After cz_map_camera(), within the map clip. False if no atlas coverage. */
bool cz_map_wide_draw(bool pane);
