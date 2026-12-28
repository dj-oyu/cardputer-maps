#include "map_profile.h"
/* Private PLATEAU renderer. Drain the shared NV buffer before each yield. */
#include "buildings.h"
#include "map_gl.h"
#include <math.h>
#include <cz/board.h>
#include <cz/gfx.h>
#include <cz/mem.h>
#include <cz/v3d.h>

enum { WIDTH = 320, TOP = 34, HEIGHT = 106 };
static u16 *pixels;
static cz_v3d_nv_vertex_t *vertices;
static u32 count, capacity;

static bool use_gl;

bool buildings_using_gl(void) { return use_gl; }

void buildings_select_gl(bool enable)
{
    if (enable != use_gl) buildings_close();
    use_gl = enable;
}

bool buildings_begin(void)
{
    count = 0;
    if (cz_platform() != CZ_PLATFORM_HW) return false;
    if (use_gl) return map_gl_open();
    if (cz_v3d_init() < 0) return false;
    vertices = cz_v3d_vertex_buffer(&capacity);
    if (!vertices || capacity < 6) return false;
    if (!pixels) pixels = cz_dma_alloc(WIDTH * HEIGHT * sizeof(*pixels), 64);
    return pixels != NULL;
}

void buildings_close(void)
{
    if (use_gl) map_gl_close();
    if (pixels) cz_dma_free(pixels);
    pixels = NULL;
    vertices = NULL;
    count = capacity = 0;
}

bool buildings_flush(void)
{
    if (use_gl) return map_gl_flush();
    if (!count) return true;
    cz_v3d_frame_t frame = {
        .verts = vertices, .count = count, .mode = CZ_V3D_PRIM_TRIANGLES,
        .w = WIDTH, .h = HEIGHT, .out_rgb565 = pixels, .store_ms = true,
        .clear_rgb565 = CZ_BLACK, .fs_id = CZ_V3D_FS_GOURAUD
    };
    count = 0;
    MP_START(t_submit);
    if (cz_v3d_submit_frame(&frame, NULL) < 0) return false;
    map_profile_submit(t_submit);
    MP_START(t_blit);
    cz_gfx_blit_key(0, TOP, WIDTH, HEIGHT, map_profile_source(pixels), CZ_BLACK);
    MP_END(t_blit, MP_BLIT);
    return true;
}

static bool quad_fixed(const cz_map_pixel_t p[4], u8 r, u8 g, u8 b)
{
    static const u8 corners[] = {0,1,2,0,2,3};
    for (unsigned i=0; i<4; ++i)
        if (p[i].x < -32768 || p[i].x > 32767 || p[i].y < -32768 || p[i].y > 32767) {
            if (use_gl) map_gl_close();
            return false;
        }
    if (use_gl) return map_gl_quad(p, r, g, b);
    if (!vertices || !pixels || capacity < 6) return false;
    if (capacity - count < 6 && !buildings_flush()) return false;
    for (unsigned i = 0; i < 6; ++i) {
        cz_map_pixel_t v = p[corners[i]];
        vertices[count++] = (cz_v3d_nv_vertex_t){
            .xs = v.x, .ys = v.y, .zs = 0.5f, .rhw = 1.0f,
            .r = r/255.0f, .g = g/255.0f, .b = b/255.0f
        };
    }
    return true;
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
