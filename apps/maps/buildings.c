/* Road and PLATEAU geometry for the programmable GL path. */
#include "buildings.h"
#include "map_gl.h"
#include <math.h>
#include <cz/board.h>

enum { TOP = 34 };

bool buildings_begin(void)
{
    return cz_platform() == CZ_PLATFORM_HW && map_gl_open();
}

void buildings_close(void) { map_gl_close(); }
bool buildings_flush(void) { return map_gl_flush(); }

static bool quad_fixed(const cz_map_pixel_t p[4], u8 r, u8 g, u8 b)
{
    for (unsigned i=0; i<4; ++i)
        if (p[i].x < -32768 || p[i].x > 32767 || p[i].y < -32768 || p[i].y > 32767) {
            map_gl_close();
            return false;
        }
    return map_gl_quad(p, r, g, b);
}

bool buildings_quad(const cz_map_pixel_t p[4], u8 r, u8 g, u8 b)
{
    cz_map_pixel_t fixed[4];
    for (int i=0; i<4; ++i)
        fixed[i]=(cz_map_pixel_t){p[i].x*16,(p[i].y-TOP)*16};
    return quad_fixed(fixed,r,g,b);
}

/* Extend both ends by half the width to close joins. Use subpixel corners
 * so a one-pixel diagonal does not collapse when rounded to whole pixels. */
bool road_quad(cz_map_pixel_t a, cz_map_pixel_t b, int width, bool major)
{
    if (width<1 || width>12) return false;
    int dx=b.x-a.x, dy=b.y-a.y;
    double scale=dx || dy ? 8.0*width/hypot(dx,dy) : 0;
    int x=scale ? (int)round(dx*scale) : width*8;
    int y=(int)round(dy*scale);
    int ax=a.x*16-x, ay=(a.y-TOP)*16-y;
    int bx=b.x*16+x, by=(b.y-TOP)*16+y;
    cz_map_pixel_t p[4]={{ax-y,ay+x},{bx-y,by+x},{bx+y,by-x},{ax+y,ay-x}};
    return quad_fixed(p,255,major ? 192 : 255,major ? 89 : 255);
}
