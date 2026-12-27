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
    return (cz_map_point_t){
        v->center.east + (right*v->cosine + up*v->sine)*v->mpp/16384,
        v->center.north + (up*v->cosine - right*v->sine)*v->mpp/16384
    };
}

cz_map_point_t cz_map_extent(int w, int h)
{
    int c = cz_map_view.cosine, s = cz_map_view.sine;
    if (c < 0) c = -c;
    if (s < 0) s = -s;
    return (cz_map_point_t){((w*c + h*s)*cz_map_view.mpp+16383)/16384,
                            ((w*s + h*c)*cz_map_view.mpp+16383)/16384};
}
