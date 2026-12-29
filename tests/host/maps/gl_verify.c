/* A strict recorder for the public GL calls. No simulated rasterizer. */
#include <assert.h>
#include <cz/gl.h>
#include "map_gl.h"

struct cz_gl_ctx { int unused; };
static cz_gl_ctx_t token;
static bool open, frame, cleared, drawing;
static int mode;
int frames, presents, vertices, ends, creates, destroys;
bool fail_create, fail_present;
map_corner_t points[6];
unsigned color;

cz_gl_ctx_t *cz_gl_create_layer(int w, int h)
{
    assert(!open && w == 320 && h == 106);
    if (fail_create) return NULL;
    open = true;
    creates++;
    return &token;
}

void cz_gl_destroy(cz_gl_ctx_t *ctx)
{
    assert(open && ctx == &token && !drawing);
    open = frame = false;
    destroys++;
}

void glMatrixMode(int value) { assert(open); mode = value; }
void glLoadIdentity(void) { assert(mode == GL_PROJECTION || mode == GL_MODELVIEW); }
void glOrtho(float l, float r, float b, float t, float n, float f)
{
    assert(mode == GL_PROJECTION && l == 0 && r == 320 && b == 140 && t == 34 && n == -1 && f == 1);
}
void glDisable(int cap) { assert(cap == GL_CULL_FACE || cap == GL_DEPTH_TEST); }
void glClearColor(float r,float g,float b,float a) { assert(!r && !g && !b && !a); }
int glGetError(void) { return 0; }

void cz_gl_begin_frame(cz_gl_ctx_t *ctx)
{
    assert(open && ctx == &token && !frame && mode == GL_MODELVIEW);
    frame = true;
    cleared = false;
    vertices = 0;
    frames++;
}
void glClear(u32 mask) { assert(frame && !drawing && mask == GL_COLOR_BUFFER_BIT); cleared = true; }
void glBegin(int m) { assert(cleared && !drawing && m == GL_TRIANGLES); drawing = true; }
void glColor3ub(u8 r,u8 g,u8 b)
{
    assert(frame);
    color = (r << 16) | (g << 8) | b;
}
void glVertex2f(float x,float y)
{
    assert(drawing);
    if (vertices < 6) points[vertices] = (map_corner_t){x,y};
    vertices++;
}
void glEnd(void) { assert(drawing && vertices%3 == 0); drawing = false; ends++; }
bool cz_gl_present_layer(cz_gl_ctx_t *ctx, int x, int y)
{
    assert(ctx == &token && frame && !drawing && x == 0 && y == 34);
    frame = false;
    presents++;
    return !fail_present;
}

static const cz_map_pixel_t *array;
int pointers, elements, flushes;
void glEnableClientState(int a)
{
    assert(frame && !drawing && a == GL_VERTEX_ARRAY);
}
void glVertexPointer(int n, int type, int stride, const void *p)
{
    assert(!drawing && n == 2 && type == GL_INT && stride == sizeof(*array));
    array = p;
    pointers++;
}
void glDrawElements(int mode, int n, int type, const void *indices)
{
    assert(frame && !drawing && array && mode == GL_TRIANGLES && n == 3 && type == GL_UNSIGNED_SHORT);
    const u8 *src = indices;
    for (int i=0; i<n; ++i) {
        unsigned index = src[2*i] + 256u * src[2*i + 1];
        if (vertices < 6) points[vertices] = (map_corner_t){array[index].x,array[index].y};
        vertices++;
    }
    elements++;
}
void glFlush(void)
{
    assert(frame && !drawing);
    flushes++;
}
