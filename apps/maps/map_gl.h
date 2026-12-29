#pragma once
#include "view.h"

typedef struct { float x, y; } map_corner_t;

bool map_gl_open(void);
bool map_gl_quad(const map_corner_t p[4], u8 r, u8 g, u8 b);
bool map_gl_flush(void);
void map_gl_close(void);
#ifdef CZ_MAP_SD_TRIAL
bool map_mesh(const cz_map_pixel_t *p, const u8 *faces, unsigned count);
#endif
