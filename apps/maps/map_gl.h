#pragma once
#include "view.h"

typedef struct { float x, y; } map_corner_t;

bool map_gl_open(void);
bool map_gl_quad(const map_corner_t p[4], u8 r, u8 g, u8 b);
bool map_gl_flush(void);
void map_gl_close(void);
/* Start the building pass after the roads. Mesh origins and signed xyz
 * are in eighths of a metre, as stored on SD. */
bool map_gl_terrain(const cz_map_view_t *view, int top);
bool map_mesh(const u8 *xyz, const u8 *faces, unsigned count, int east, int north);
