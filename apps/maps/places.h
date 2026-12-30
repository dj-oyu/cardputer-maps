#pragma once
#include "atlas.h"

typedef struct {
    cz_map_point_t pos;
    const char *name;
    u32 distance2;
    int relevance;
} cz_map_place_t;

int cz_map_places(const u8 *data, size_t size, const char *query, cz_map_point_t origin,
                  cz_map_place_t *out, int capacity);
int cz_map_rank(const u8 *data, size_t size, const char *text, cz_map_point_t origin,
                const float *scores, cz_map_place_t *out, int capacity);
int cz_map_rank_distances(const u8 *data, size_t size, const char *query, cz_map_point_t origin,
                          const float *scores, const float *distances, cz_map_place_t *out, int capacity);
/* places.bin stores 59 UTF-8 bytes plus NUL. Saved names are shorter. */
enum { CZ_MAP_NAME_BYTES = 60, CZ_MAP_PANE_X = 208 };
void cz_map_pin_detail(const char *name, cz_map_point_t pin, cz_map_point_t from,
                       const char *origin);
enum { MAP_LITERAL, MAP_NEON, MAP_QPU };
bool cz_map_choose(cz_map_point_t origin, cz_map_point_t *selected, int backend);
bool cz_map_choose_named(cz_map_point_t origin, cz_map_point_t *selected, int backend,
                         char *name, size_t capacity);
