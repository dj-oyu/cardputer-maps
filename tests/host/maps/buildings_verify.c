#include "buildings.h"
#include <cz/board.h>
#include <cz/gfx.h>
#include <cz/mem.h>
#include <cz/v3d.h>
#include <assert.h>
#include <stdio.h>

void test_gl(void);
const u16 *test_gl_pixels(void);

static cz_platform_t platform = CZ_PLATFORM_EMU;
static cz_v3d_nv_vertex_t vb[13];
static u16 image[320*106];
static int init, submits, blits, frees;
static bool fail;
static u32 cap = 13;
cz_platform_t cz_platform(void) { return platform; }
int cz_v3d_init(void) { ++init; return 0; }
cz_v3d_nv_vertex_t *cz_v3d_vertex_buffer(u32 *n) { *n = cap; return vb; }
void *cz_dma_alloc(size_t n, size_t a) { assert(n == sizeof(image) && a == 64); return image; }
void cz_dma_free(void *p) { assert(p == image); ++frees; }
int cz_v3d_submit_frame(cz_v3d_frame_t *f, cz_v3d_stats_t *stats)
{
    assert(!stats && f->verts == vb && f->out_rgb565 == image);
    assert(f->w == 320 && f->h == 106 && f->mode == CZ_V3D_PRIM_TRIANGLES);
    assert(!f->clear_rgb565 && !f->depth_test && !f->cull_back && f->store_ms);
    assert(f->count == (submits ? 6u : 12u));
    assert(vb[0].xs == -16 && vb[0].ys == -32 && vb[3].xs == -16);
    assert(vb[2].ys == 16 && vb[4].xs == 32 && vb[5].xs == -16);
    assert(vb[0].r == 1 && vb[0].g == 127/255.0f && vb[0].b == 0);
    ++submits;
    return fail ? -1 : 0;
}
void cz_gfx_blit_key(int x, int y, int w, int h, const u16 *src, u16 key)
{
    assert(!x && y == 34 && w == 320 && h == 106 && src == (buildings_using_gl() ? test_gl_pixels() : image) && !key);
    ++blits;
}
int main(void)
{
    cz_map_pixel_t p[] = {{-1,32},{2,32},{2,35},{-1,35}};
    assert(!buildings_begin() && !init);
    platform = CZ_PLATFORM_HW;
    cap = 5;
    assert(!buildings_begin());
    cap = 13;
    assert(buildings_begin());
    for (int i = 0; i < 3; ++i) assert(buildings_quad(p,255,127,0));
    assert(submits == 1 && blits == 1);
    assert(buildings_flush() && buildings_flush() && submits == 2 && blits == 2);
    fail = true;
    assert(buildings_quad(p,255,127,0) && !buildings_flush() && blits == 2);
    p[0].x = 2048;
    assert(!buildings_quad(p,255,127,0));
    assert(buildings_begin());
    assert(road_quad((cz_map_pixel_t){0,34},(cz_map_pixel_t){8,34},1,false));
    assert(vb[0].xs==-8 && vb[0].ys==8 && vb[2].xs==136 && vb[2].ys==-8);
    assert(road_quad((cz_map_pixel_t){5,55},(cz_map_pixel_t){5,55},3,true));
    assert(vb[6].xs!=vb[7].xs && vb[7].ys!=vb[8].ys && vb[6].g==192/255.0f);
    buildings_close();
    buildings_close();
    assert(frees == 1);
    puts("Maps V3D batch checks passed");
    test_gl();
}
