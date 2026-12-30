#include "polygon.h"

void cz_map_fill(const cz_map_pixel_t *p, int n, cz_color_t color, int alpha)
{
    int xs[128], top = CZ_MAP_BOTTOM, bottom = CZ_MAP_TOP;
    for (int i = 0; i < n; ++i) {
        top = CZ_MIN(top,p[i].y);
        bottom = CZ_MAX(bottom,p[i].y);
    }
    for (int y = CZ_MAX(top,CZ_MAP_TOP); y < CZ_MIN(bottom,CZ_MAP_BOTTOM); ++y) {
        int used = 0;
        cz_map_pixel_t a = p[n-1];
        for (int i = 0; i < n; ++i) {
            cz_map_pixel_t b = p[i];
            if ((a.y > y) != (b.y > y)) {
                int x = a.x + (int)((i64)(b.x-a.x)*(y-a.y)/(b.y-a.y));
                int j = used++;
                while (j && xs[j-1] > x) {
                    xs[j] = xs[j-1];
                    --j;
                }
                xs[j] = x;
            }
            a = b;
        }
        for (int i = 1; i < used; i += 2)
            if (xs[i] > xs[i-1]) {
                int x = xs[i-1], w = xs[i]-x;
                if (alpha == 255) cz_gfx_hline(x,y,w,color);
                else cz_gfx_fill_rect_alpha(x,y,w,1,color,(u8)alpha);
            }
    }
}
