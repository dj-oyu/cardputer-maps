#pragma once
#include "atlas.h"

enum { CZ_MAP_WALK_POINTS=4096 };
enum { MAP_START, MAP_LEFT, MAP_RIGHT, MAP_BACK, MAP_END };
typedef struct { int index, metres, action; } cz_map_step_t;
int cz_map_steps(const cz_map_point_t *p, int n, cz_map_step_t *steps, int cap);
bool cz_map_inspect(const cz_map_point_t *p, int n, int metres,
                    cz_map_point_t from, cz_map_point_t to, cz_map_point_t *focus);
