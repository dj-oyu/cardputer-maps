#pragma once

#include "view.h"

enum { MAP_GL_QUADS = 1024, MAP_ROAD_CHUNK = 511 };

bool map_gl_open(void);
bool map_gl_quad(const cz_map_pixel_t fixed[4], u8 r, u8 g, u8 b);
bool map_gl_flush(void);
bool map_gl_kick(void);
void map_gl_close(void);
