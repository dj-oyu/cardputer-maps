#include "buildings.h"
#include <cz/board.h>
#include <cz/gfx.h>
#include <assert.h>

void test_gl(void);
const u16 *test_gl_pixels(void);
static cz_platform_t platform = CZ_PLATFORM_EMU;
static unsigned blits;
cz_platform_t cz_platform(void) { return platform; }

void cz_gfx_blit_key(int x, int y, int w, int h, const u16 *src, u16 key)
{
    assert(!x && y == 34 && w == 320 && h == 106 && src == test_gl_pixels() && !key);
    ++blits;
}

int main(void)
{
    assert(!buildings_begin());
    platform = CZ_PLATFORM_HW;
    test_gl();
    assert(blits == 4);
    buildings_close();
}
