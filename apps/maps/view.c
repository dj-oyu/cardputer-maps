#include "view.h"
#include <math.h>

cz_map_view_t cz_map_view;

void cz_map_camera(cz_map_point_t center, int mpp, int course)
{
    double a = course * (3.141592653589793/180);
    cz_map_view = (cz_map_view_t){center, mpp, (int)round(cos(a)*16384),
                                             (int)round(sin(a)*16384)};
}

cz_map_point_t cz_map_pan(int right, int up)
{
    const cz_map_view_t *v = &cz_map_view;
    i64 scale = cz_map_mpp4(v->mpp);
    i64 east = (right*v->cosine + up*v->sine)*scale;
    i64 north = (up*v->cosine - right*v->sine)*scale;
    /* At high magnification a whole metre spans up to four pixels.
     * Round the inverse transform symmetrically to the nearest metre. */
    if (scale < 4) {
        east += east < 0 ? -32768 : 32768;
        north += north < 0 ? -32768 : 32768;
    }
    return (cz_map_point_t){v->center.east + east/65536, v->center.north + north/65536};
}

cz_map_point_t cz_map_extent(int w, int h)
{
    int c = cz_map_view.cosine, s = cz_map_view.sine;
    if (c < 0) c = -c;
    if (s < 0) s = -s;
    i64 scale = cz_map_mpp4(cz_map_view.mpp);
    return (cz_map_point_t){((w*c + h*s)*scale+65535)/65536,
                            ((w*s + h*c)*scale+65535)/65536};
}
