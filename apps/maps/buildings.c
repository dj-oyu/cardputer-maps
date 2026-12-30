/* Road and PLATEAU footprints in screen pixels. */
#include "buildings.h"
#include "map_gl.h"
#include <math.h>

bool buildings_begin(void) { return map_gl_open(); }
void buildings_close(void) { map_gl_close(); }
bool buildings_flush(void) { return map_gl_flush(); }

bool buildings_quad(const cz_map_pixel_t p[4], u8 r, u8 g, u8 b)
{
    map_corner_t corners[4];
    for (int i = 0; i < 4; ++i)
        corners[i] = (map_corner_t){p[i].x, p[i].y};
    return map_gl_quad(corners, r, g, b);
}

/* Square caps overlap adjoining segments by half the road width. */
bool road_quad(cz_map_pixel_t a, cz_map_pixel_t b, int width, bool major)
{
    if (width < 1 || width > 12) return false;
    double dx = (double)b.x - a.x, dy = (double)b.y - a.y;
    double scale = dx || dy ? 0.5 * width / sqrt(dx*dx + dy*dy) : 0;
    double x = scale ? dx * scale : width * 0.5, y = dy * scale;
    map_corner_t corners[] = {
        {a.x - x - y, a.y - y + x}, {b.x + x - y, b.y + y + x},
        {b.x + x + y, b.y + y - x}, {a.x - x + y, a.y - y - x}
    };
    return map_gl_quad(corners, 255, major ? 192 : 255, major ? 89 : 255);
}
