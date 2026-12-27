#pragma once
#include "atlas.h"

/* Clockwise course from north. Rotate the world in the opposite direction.
 * Coefficients are Q14. Inputs are bounded local metres. */
typedef struct { int x, y; } cz_map_pixel_t;
typedef struct {
    cz_map_point_t center;
    int mpp, cosine, sine;
} cz_map_view_t;

extern cz_map_view_t cz_map_view;
void cz_map_camera(cz_map_point_t center, int mpp, int course);
cz_map_point_t cz_map_pan(int right, int up);
cz_map_point_t cz_map_extent(int half_width, int half_height);

static inline cz_map_pixel_t cz_map_pixel(int east, int north)
{
    const cz_map_view_t *v = &cz_map_view;
    int e = east - v->center.east, n = north - v->center.north;
    int scale = v->mpp * 16384;
    return (cz_map_pixel_t){160 + (e*v->cosine - n*v->sine)/scale,
                           87 - (e*v->sine + n*v->cosine)/scale};
}
