#include "buildings.h"
#include "map_gl.h"
#include <cz/board.h>
#include <cz/gfx.h>
#include <assert.h>

void test_gl(void);
const u16 *test_gl_pixels(void);
static cz_platform_t platform = CZ_PLATFORM_EMU;
static unsigned blits;
static cz_rect_t clip = {0, 0, 320, 170}, last;
void cz_gfx_get_clip(cz_rect_t *out) { *out = clip; }
void cz_gfx_set_clip(const cz_rect_t *r) { clip = *r; }
cz_platform_t cz_platform(void) { return platform; }

void cz_gfx_blit_key(int x, int y, int w, int h, const u16 *src, u16 key)
{
    assert(!x && y == 34 && w == 320 && h == 106 && src == test_gl_pixels() && !key);
    last = clip;
    ++blits;
}

int main(void)
{
    assert(!buildings_begin());
    platform = CZ_PLATFORM_HW;
    test_gl();
    assert(blits == 4);
    buildings_close();
#ifdef CZ_MAP_SD_TRIAL
    extern bool map_triangle(const cz_map_pixel_t *, u8, u8, u8);
    cz_map_pixel_t a[] = {{12,45},{24,45},{20,60}};
    cz_map_pixel_t b[] = {{48,65},{72,65},{52,75}};
    clip = (cz_rect_t){16,40,70,90};
    assert(map_gl_open());
    assert(map_triangle(a,1,2,3) && map_gl_kick());
    assert(map_triangle(b,1,2,3) && map_gl_flush());
    assert(blits == 5 && last.x0 == 16 && last.x1 == 70 && last.y0 == 44 && last.y1 == 77);
    assert(clip.x0 == 16 && clip.y0 == 40 && clip.x1 == 70 && clip.y1 == 90);
    clip.x0 = 40;
    assert(map_triangle(a,1,2,3) && map_gl_flush() && blits == 5);
    map_gl_close();
#endif
}
