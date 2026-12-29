/* Map coordinates are screen pixels, with north up in the default view.
 * The graphics implementation owns vertex storage and compositing. */
#include "map_profile.h"
#include "map_gl.h"
#include <cz/gl.h>

enum { WIDTH = 320, HEIGHT = 106, TOP = 34 };
static cz_gl_ctx_t *ctx;
static bool drawing, immediate;

void map_gl_close(void)
{
    if (!ctx) return;
    if (immediate) glEnd();
    drawing = immediate = false;
    cz_gl_destroy(ctx);
    ctx = NULL;
}

bool map_gl_open(void)
{
    if (ctx) return true;
    ctx = cz_gl_create_layer(WIDTH, HEIGHT);
    if (!ctx) return false;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, WIDTH, TOP + HEIGHT, TOP, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glClearColor(0, 0, 0, 0);
    if (!glGetError()) return true;
    map_gl_close();
    return false;
}

static bool begin_layer(void)
{
    if (drawing) return true;
    if (!map_gl_open()) return false;
    cz_gl_begin_frame(ctx);
    glClear(GL_COLOR_BUFFER_BIT);
    drawing = true;
    return true;
}

bool map_gl_flush(void)
{
    if (!drawing) return true;
    MP_START(t_submit);
    if (immediate) glEnd();
    else glFlush();
    drawing = immediate = false;
    map_profile_submit(t_submit);
    MP_START(t_blit);
    bool ok = cz_gl_present_layer(ctx, 0, TOP);
    MP_END(t_blit, MP_BLIT);
    if (ok && !glGetError()) return true;
    map_gl_close();
    return false;
}

bool map_gl_quad(const map_corner_t p[4], u8 r, u8 g, u8 b)
{
    if (!begin_layer()) return false;
    if (!immediate) {
        glBegin(GL_TRIANGLES);
        immediate = true;
    }
    glColor3ub(r, g, b);
    glVertex2f(p[0].x, p[0].y);
    glVertex2f(p[1].x, p[1].y);
    glVertex2f(p[2].x, p[2].y);
    glVertex2f(p[0].x, p[0].y);
    glVertex2f(p[2].x, p[2].y);
    glVertex2f(p[3].x, p[3].y);
    return true;
}

#ifdef CZ_MAP_SD_TRIAL
/* Each B3D2 face stores three little-endian u16 indices and one shade.
 * The client array stays valid until all faces of this mesh have been read. */
bool map_mesh(const cz_map_pixel_t *p, const u8 *faces, unsigned count)
{
    if (!begin_layer()) return false;
    if (immediate) {
        glEnd();
        immediate = false;
    }
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(2, GL_INT, sizeof(*p), p);
    for (unsigned i = 0; i < count; ++i, faces += 8) {
        int v = faces[6];
        glColor3ub(v * 3 / 4, 20 + v * 4 / 5, 36 + v * 5 / 6);
        glDrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, faces);
    }
    return true;
}
#endif

#if defined(CZ_MAP_LANDMARK_BENCH) && defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH) && defined(CZ_MAP_SD_TRIAL)
#include "landmark_bench.inc"
#endif
