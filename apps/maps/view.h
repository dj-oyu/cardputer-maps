#pragma once
#include "atlas.h"

enum {
    CZ_MAP_TOP = 12, CZ_MAP_BOTTOM = 170,
    CZ_MAP_HEIGHT = CZ_MAP_BOTTOM - CZ_MAP_TOP,
    CZ_MAP_HALF_H = CZ_MAP_HEIGHT / 2,
    CZ_MAP_CY = CZ_MAP_TOP + CZ_MAP_HALF_H
};

/* Retain whole metres per pixel for the existing scales. -1 and -2
 * represent half and quarter metres. Compute in quarter metres. */
static inline int cz_map_mpp4(int mpp)
{
    return mpp == -2 ? 1 : mpp == -1 ? 2 : mpp * 4;
}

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
    int scale = cz_map_mpp4(v->mpp) * 4096;
    return (cz_map_pixel_t){160 + (e*v->cosine - n*v->sine)/scale,
                           CZ_MAP_CY - (e*v->sine + n*v->cosine)/scale};
}
