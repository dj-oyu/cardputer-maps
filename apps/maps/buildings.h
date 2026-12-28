#pragma once
#include "view.h"

bool buildings_begin(void);
bool buildings_quad(const cz_map_pixel_t p[4], u8 r, u8 g, u8 b);
bool road_quad(cz_map_pixel_t a, cz_map_pixel_t b, int width, bool major);
bool buildings_flush(void);
void buildings_close(void);

void buildings_select_gl(bool enable);
bool buildings_using_gl(void);
