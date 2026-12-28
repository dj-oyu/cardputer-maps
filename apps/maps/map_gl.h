#pragma once

#include "view.h"

enum { MAP_GL_QUADS = 512 };

bool map_gl_open(void);
bool map_gl_quad(const cz_map_pixel_t fixed[4], u8 r, u8 g, u8 b);
bool map_gl_flush(void);
void map_gl_close(void);
