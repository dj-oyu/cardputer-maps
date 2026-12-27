#pragma once
#include "vector.h"
#include "places.h"

typedef struct {
    char *file;
    cz_map_vectors_t index;
    float query[CZ_MAP_DIM];
    float *scores;
} cz_map_search_t;

bool cz_map_search_open(cz_map_search_t *s, const u8 *places, size_t bytes, bool sapporo);
void cz_map_search_close(cz_map_search_t *s);
int cz_map_score(cz_map_search_t *s, int backend, u64 *launch);
