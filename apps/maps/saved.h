#pragma once
#include "atlas.h"

bool cz_map_saved(bool sapporo, bool pinned, cz_map_point_t point, cz_map_point_t *selected);
bool cz_map_saved_named(bool sapporo, bool pinned, cz_map_point_t point, cz_map_point_t *selected,
                         char *name, size_t capacity);
