#pragma once
#include "atlas.h"

/* Retain an immutable caller-owned graph until reset with (NULL, 0).
 * A failed install also clears any previous graph. */
bool cz_map_graph(const u8 *data, size_t size);

/* Plan against a temporary pack without replacing the active GNSS graph. */
int cz_map_preview(const u8 *data, size_t size, cz_map_point_t from, cz_map_point_t to,
                   cz_map_point_t *path, int cap, int *metres);

/* Single-caller shortest walking path over snapped graph vertices.
 * Returns point count or a negative CZ error. Distance excludes snap gaps. */
int cz_map_path(cz_map_point_t start, cz_map_point_t end,
                cz_map_point_t *out, int cap, int *metres);
