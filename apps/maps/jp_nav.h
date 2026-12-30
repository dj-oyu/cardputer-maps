#pragma once
#include "atlas.h"

typedef struct {
    const u8 *vertices, *edges, *places;
    unsigned nvertices, nedges, nplaces, place_bytes;
} cz_jp_cell_t;
typedef struct { cz_map_point_t point; char name[96]; } cz_jp_hit_t;

/* The active cell owns these spans until a change of grid or close. */
const cz_jp_cell_t *cz_jp_load(int lat_e7, int lon_e7);
void cz_jp_close(void);
int cz_jp_walk(const cz_jp_cell_t *cell, cz_map_point_t from, cz_map_point_t to,
               cz_map_point_t *path, int cap, int *metres);
void cz_jp_walk_reset(void);
int cz_jp_find(const cz_jp_cell_t *cell, cz_map_point_t from, const char *query,
               cz_jp_hit_t *hits, int cap);
bool cz_jp_choose(const cz_jp_cell_t *cell, cz_map_point_t from, cz_map_point_t *pin,
                  char *name, size_t capacity);
