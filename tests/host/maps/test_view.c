#include "view.h"
#include <assert.h>

void test_view(void)
{
    cz_map_point_t c = {-45,70};
    const int zoom[] = {-2, -1, 1, 2, 4, 8, 16, 32, 64, 128, 250, 500, 1000, 2000};
    for (unsigned i = 0; i < CZ_ARRAY_SIZE(zoom); ++i) {
        int m = zoom[i];
        int scale = i < 2 ? (1 << i) : 4*m;
        assert(cz_map_mpp4(m) == scale);
        cz_map_camera(c,m,0);
        assert(cz_map_pan(32,24).east == c.east + 8*scale);
        assert(cz_map_pan(32,24).north == c.north + 6*scale);
        for (int a = 0; a < 360; ++a) {
            cz_map_camera(c,m,a);
            cz_map_point_t d = cz_map_extent(160,79);
            for (int x = -160; x <= 160; x += 320)
                for (int y = -79; y <= 79; y += 158) {
                    cz_map_point_t q = cz_map_pan(x,y);
                    assert(q.east >= c.east-d.east && q.east <= c.east+d.east);
                    assert(q.north >= c.north-d.north && q.north <= c.north+d.north);
                    cz_map_pixel_t p = cz_map_pixel(q.east,q.north);
                    int tol = m == -2 ? 3 : 2;
                    assert(p.x >= 160+x-tol && p.x <= 160+x+tol);
                    assert(p.y >= 91-y-tol && p.y <= 91-y+tol);
                }
        }
    }
    cz_map_camera(c,1,90);
    assert(cz_map_pixel(c.east+10,c.north).y == 81);
    assert(cz_map_pan(10,0).north == c.north-10);
}
