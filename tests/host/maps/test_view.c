#include "view.h"
#include <assert.h>

void test_view(void)
{
    cz_map_point_t c = {-45,70};
    for (int m = 1; m <= 8; m *= 2) {
        for (int a = 0; a < 360; ++a) {
            cz_map_camera(c,m,a);
            cz_map_point_t d = cz_map_extent(160,53);
            for (int x = -160; x <= 160; x += 320)
                for (int y = -53; y <= 53; y += 106) {
                    cz_map_point_t q = cz_map_pan(x,y);
                    assert(q.east >= c.east-d.east && q.east <= c.east+d.east);
                    assert(q.north >= c.north-d.north && q.north <= c.north+d.north);
                    cz_map_pixel_t p = cz_map_pixel(q.east,q.north);
                    assert(p.x >= 158+x && p.x <= 162+x && p.y >= 85-y && p.y <= 89-y);
                }
        }
    }
    cz_map_camera(c,1,90);
    assert(cz_map_pixel(c.east+10,c.north).y == 77);
    assert(cz_map_pan(10,0).north == c.north-10);
}
