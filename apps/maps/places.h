#pragma once
#include "atlas.h"

typedef struct {
    cz_map_point_t pos;
    const char *name;
    int distance2;
    int relevance;
} cz_map_place_t;

int cz_map_places(const u8 *data, size_t size, const char *query, cz_map_point_t origin,
                  cz_map_place_t *out, int capacity);
int cz_map_rank(const u8 *data, size_t size, const char *text, cz_map_point_t origin,
                const float *scores, cz_map_place_t *out, int capacity);
int cz_map_rank_distances(const u8 *data, size_t size, const char *query, cz_map_point_t origin,
                          const float *scores, const float *distances, cz_map_place_t *out, int capacity);
enum { MAP_LITERAL, MAP_NEON, MAP_QPU };
bool cz_map_choose(cz_map_point_t origin, cz_map_point_t *selected, int backend);
