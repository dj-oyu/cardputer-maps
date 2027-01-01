#pragma once
#include "atlas.h"

typedef struct {
    const u8 *vertices, *edges, *places;
    unsigned nvertices, nedges, nplaces, place_bytes;
} cz_jp_cell_t;
typedef struct { cz_map_point_t point; char name[96]; } cz_jp_hit_t;

/* POI and graph buffers are independent. A grid change or close invalidates
 * both. Expansions can replace previous expanded spans but retain the home graph. */
const cz_jp_cell_t *cz_jp_nearby(int lat_e7, int lon_e7);
bool cz_jp_partial(void);
bool cz_jp_more(const cz_jp_cell_t *cell, cz_map_point_t from, u32 radius2);
const cz_jp_cell_t *cz_jp_first(int lat_e7, int lon_e7);
const cz_jp_cell_t *cz_jp_corridor(int lat_e7, int lon_e7, cz_map_point_t a, cz_map_point_t b);
const cz_jp_cell_t *cz_jp_extended(int lat_e7, int lon_e7);
const cz_jp_cell_t *cz_jp_load(int lat_e7, int lon_e7);
void cz_jp_close(void);
/* Component-wise bound in the active national tangent plane. */
enum { CZ_JP_ROUTE_EXTENT=600000 };
int cz_jp_long(int lat_e7,int lon_e7,cz_map_point_t from,cz_map_point_t to,
               cz_map_point_t *path,int cap,int *metres);
int cz_jp_walk(const cz_jp_cell_t *cell, cz_map_point_t from, cz_map_point_t to,
               cz_map_point_t *path, int cap, int *metres);
void cz_jp_walk_reset(void);
int cz_jp_find(const cz_jp_cell_t *cell, cz_map_point_t from, const char *query,
               cz_jp_hit_t *hits, int cap);
bool cz_jp_choose(const cz_jp_cell_t *cell, cz_map_point_t from, cz_map_point_t *pin,
                  char *name, size_t capacity);

/* Optional JSI1 name and address index. Results are independent of the camera. */
typedef struct { int lat_e7, lon_e7; char name[96]; } cz_jp_global_hit_t;
int cz_jp_global_find(const char *query, cz_jp_global_hit_t *hits, int cap);
bool cz_jp_choose_global(int *lat_e7, int *lon_e7, char *name, size_t capacity);
