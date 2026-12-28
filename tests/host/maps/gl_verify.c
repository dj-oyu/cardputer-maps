/* Check the GL stream without a device. */
#include "buildings.h"
#include <cz/gl.h>
#include <assert.h>
#include <stdio.h>

static float stream[3072*5];
static u16 surface[320*106];
static bool active, mapped, fail_map, fail_draw;
static int draws, tris, last_tris, destroyed;
static cz_gl_ctx_t *ctx;

cz_gl_ctx_t *cz_gl_create(int w, int h)
{
    assert(!ctx && w == 320 && h == 106);
    return ctx = (cz_gl_ctx_t *)surface;
}
void cz_gl_destroy(cz_gl_ctx_t *c)
{
    assert(c == ctx && !active && !mapped);
    ctx = NULL;
    ++destroyed;
}
void cz_gl_bind(cz_gl_ctx_t *c) { assert(c == ctx); }
int cz_gl_begin_frame_wait(cz_gl_ctx_t *c, int t)
{
    assert(c == ctx && t >= 0 && !active);
    active = true;
    tris = 0;
    return 0;
}
int cz_gl_end_frame(cz_gl_ctx_t *c, u16 *dst)
{
    assert(c == ctx && active && !mapped && !dst);
    active = false;
    return fail_draw ? -1 : tris;
}
const u16 *cz_gl_output(cz_gl_ctx_t *c) { assert(c == ctx && !active); return surface; }
unsigned glCreateProgram(void) { return 1; }
unsigned glCreateShader(int t) { return t; }
void glShaderSource(unsigned s, int n, const char *const *src, const int *len)
{
    assert(s && n == 1 && *src && !len);
}
void glCompileShader(unsigned s) { assert(s); }
void glAttachShader(unsigned p, unsigned s) { assert(p && s); }
void glDeleteShader(unsigned s) { assert(s); }
void glBindAttribLocation(unsigned p, unsigned i, const char *n) { assert(p && i < 2 && n); }
void glLinkProgram(unsigned p) { assert(p); }
void glGetProgramiv(unsigned p, int key, int *ok) { assert(p && key == GL_LINK_STATUS); *ok = 1; }
void glUseProgram(unsigned p) { assert(p); }
int glGetUniformLocation(unsigned p, const char *n) { assert(p && n); return 0; }
void glUniform2f(int l, float x, float y) { assert(!l && x == 1.f/2560 && y == 1.f/848); }
void glDisable(int c) { assert(c == GL_CULL_FACE || c == GL_DEPTH_TEST); }
void glClearColor(float r,float g,float b,float a) { assert(!r && !g && !b && a == 1); }
void glGenBuffers(int n, u32 *v) { assert(n == 1); *v = 1; }
void glBindBuffer(int t, u32 id) { assert(t == GL_ARRAY_BUFFER && id); }
void glBufferData(int t, ptrdiff_t n, const void *p, int usage)
{
    assert(t == GL_ARRAY_BUFFER && n == sizeof(stream) && !p && usage == GL_STREAM_DRAW);
}
void glVertexAttribPointer(u32 i, int size, int type, bool norm, int stride, const void *p)
{
    assert(size == (i ? 3 : 2) && type == GL_FLOAT && !norm && stride == 20);
    assert((uintptr_t)p == i*8);
}
void glEnableVertexAttribArray(u32 i) { assert(i < 2); }
int glGetError(void) { return 0; }
void *glMapBufferRange(int t, ptrdiff_t off, ptrdiff_t len, unsigned access)
{
    assert(active && !mapped && t == GL_ARRAY_BUFFER && !off && len == sizeof(stream));
    assert(access == GL_MAP_WRITE_BIT);
    if (fail_map) return NULL;
    mapped = true;
    return stream;
}
bool glUnmapBuffer(int t) { assert(t == GL_ARRAY_BUFFER && mapped); mapped = false; return true; }
void glClear(u32 mask) { assert(active && mask == GL_COLOR_BUFFER_BIT); }
void glDrawArrays(int mode, int first, int count)
{
    assert(active && !mapped && mode == GL_TRIANGLES && !first && count % 6 == 0);
    tris = count/3;
    last_tris = tris;
    draws++;
}
const u16 *test_gl_pixels(void) { return surface; }

void test_gl(void)
{
    cz_map_pixel_t a = {0,34}, b = {8,34};
    assert(buildings_begin());
    assert(road_quad(a,b,1,true));
    assert((int)stream[0]+2560 == -8 && (int)stream[1]+848 == 8);
    assert(stream[2] == 1 && stream[3] == 192/255.f && stream[4] == 89/255.f);
    assert(buildings_flush() && draws == 1 && tris == 2);
    for (int i=0; i<513; ++i) assert(road_quad(a,b,1,false));
    assert(draws == 2 && last_tris == 1024);
    assert(buildings_flush() && draws == 3 && tris == 2);
    fail_map = true;
    assert(!road_quad(a,b,1,false) && !active && !ctx);
    fail_map = false;
    fail_draw = true;
    assert(buildings_begin() && road_quad(a,b,1,false));
    assert(!buildings_flush() && !active && !ctx);
    assert(buildings_begin() && road_quad(a,b,1,false));
    buildings_close();
    assert(!active && !ctx && destroyed == 3);
    fail_draw = false;
    cz_map_pixel_t p[] = {{-1,32},{2,32},{2,35},{-1,35}};
    assert(buildings_begin() && buildings_quad(p,255,127,0));
    assert((int)stream[0]+2560 == -16 && (int)stream[1]+848 == -32);
    assert(stream[2] == 1 && stream[3] == 127/255.f && !stream[4]);
    assert(stream[0] == stream[15] && stream[10] == stream[20]);
    assert(road_quad(a,a,3,true));
    assert(stream[30] != stream[35] && stream[36] != stream[41]);
    assert(buildings_flush() && buildings_flush());
    p[0].x = 2048;
    assert(!buildings_quad(p,255,127,0) && !ctx);
    puts("Maps GL batch checks passed");
}
