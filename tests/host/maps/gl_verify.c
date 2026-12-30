/* A strict recorder for the public GL calls. No simulated rasterizer. */
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <cz/gl.h>
#include "map_gl.h"

struct cz_gl_ctx { int unused; };
static cz_gl_ctx_t token;
static bool open, frame, cleared, active, projected, enabled;
static unsigned attached, next_program, current_program;
float camera[3], offset[4];
int frames, presents, vertices, creates, destroys, links;
bool fail_create, fail_present, fail_shader, fail_link;
map_corner_t points[6];
unsigned color;

cz_gl_ctx_t *cz_gl_create_layer(int w, int h)
{
    assert(!open && w == 320 && h == 158);
    if (fail_create) return NULL;
    open = true;
    creates++;
    return &token;
}

void cz_gl_destroy(cz_gl_ctx_t *ctx)
{
    assert(open && ctx == &token);
    active = projected = enabled = open = frame = false;
    attached = next_program = current_program = 0;
    destroys++;
}

unsigned glCreateProgram(void) { assert(open && next_program < 2); attached = 0; return 3 + next_program++; }
unsigned glCreateShader(int type)
{
    assert(type == GL_VERTEX_SHADER || type == GL_FRAGMENT_SHADER);
    return type == GL_VERTEX_SHADER ? 1 : 2;
}
void glShaderSource(unsigned id, int n, const char *const *src, const int *length)
{
    assert(n == 1 && !length && strstr(*src, "void main()"));
    assert(strstr(*src, id == 1 ? "gl_Position" : "gl_FragColor"));
    if (id == 1 && strstr(*src,"attribute vec3 pos")) {
        /* The projected GL fast path compares the binary32 constants. */
        const char *scale = strstr(*src, "d*vec2(");
        assert(scale);
        char *end;
        assert(strtof(scale + 7, &end) == 2.f/320 && *end == ',');
        assert(strtof(end + 1, NULL) == 2.f/158);
    }
}
void glCompileShader(unsigned id) { assert(id == 1 || id == 2); }
void glGetShaderiv(unsigned id, int pname, int *out)
{
    assert(pname == GL_COMPILE_STATUS);
    *out = !(fail_shader && id == 2);
}
void glAttachShader(unsigned p, unsigned id) { assert((p == 3 || p == 4)); attached |= id; }
void glDeleteShader(unsigned id) { assert(id == 1 || id == 2); }
void glBindAttribLocation(unsigned p, unsigned i, const char *name)
{
    assert((p == 3 || p == 4) && i < 2 && !strcmp(name, i ? "color" : "pos"));
}
void glLinkProgram(unsigned p) { assert((p == 3 || p == 4) && attached == 3); links++; }
void glGetProgramiv(unsigned p, int pname, int *out)
{
    assert((p == 3 || p == 4) && pname == GL_LINK_STATUS);
    *out = !fail_link;
}
void glUseProgram(unsigned p) { assert((p == 3 || p == 4)); current_program = p; active = true; }
int glGetUniformLocation(unsigned p, const char *name)
{
    if (p == 4) {
        if (!strcmp(name, "camera")) return 8;
        assert(!strcmp(name, "offset"));
        return 9;
    }
    assert(p == 3 && !strcmp(name, "mvp"));
    return 7;
}
void glUniform3f(int loc, float x, float y, float z)
{
    assert(frame && current_program == 4 && loc == 8);
    camera[0] = x; camera[1] = y; camera[2] = z;
}
void glUniform4f(int loc, float x, float y, float z, float w)
{
    assert(frame && current_program == 4 && loc == 9);
    offset[0] = x; offset[1] = y; offset[2] = z; offset[3] = w;
}
void glUniformMatrix4fv(int loc, int count, int transpose, const float *v)
{
    assert(active && current_program == 3 && loc == 7 && count == 1 && !transpose);
    const float projection[16] = {
        [0] = 1.f/160, [5] = -1.f/79, [10] = -1, [12] = -1, [13] = 91.f/79, [15] = 1
    };
    for (int i = 0; i < 16; ++i) assert(v[i] == projection[i]);
    projected = true;
}
void glEnableVertexAttribArray(u32 i) { assert(i == 0); enabled = true; }
void glDisable(int cap) { assert(cap == GL_CULL_FACE || cap == GL_DEPTH_TEST); }
void glClearColor(float r,float g,float b,float a) { assert(!r && !g && !b && !a); }
int glGetError(void) { return 0; }

void cz_gl_begin_frame(cz_gl_ctx_t *ctx)
{
    assert(open && ctx == &token && !frame && active && projected && enabled);
    frame = true;
    cleared = false;
    vertices = 0;
    frames++;
}
void glClear(u32 mask) { assert(frame && mask == GL_COLOR_BUFFER_BIT); cleared = true; }
void glVertexAttrib4Nub(unsigned i, u8 r, u8 g, u8 b, u8 a)
{
    assert(frame && active && i == 1 && a == 255);
    color = ((unsigned)r << 16) | ((unsigned)g << 8) | b;
}
bool cz_gl_present_layer(cz_gl_ctx_t *ctx, int x, int y)
{
    assert(ctx == &token && frame && x == 0 && y == 12);
    frame = false;
    presents++;
    return !fail_present;
}

static const void *array;
static int array_type;
int pointers, elements, quads, flushes;
void glVertexAttribPointer(u32 index, int n, int type, bool normalized, int stride, const void *p)
{
    assert(frame && enabled && !index && !normalized);
    assert((current_program == 4 && type == GL_SHORT && n == 3 && stride == 6) ||
           (current_program == 3 && type == GL_FLOAT && n == 2 && stride == sizeof(map_corner_t)));
    array_type = type;
    array = p;
    if (type == GL_SHORT) pointers++;
}
void glDrawElements(int mode, int n, int type, const void *indices)
{
    assert(cleared && active && array && mode == GL_TRIANGLES && type == GL_UNSIGNED_SHORT);
    assert(n == (array_type == GL_FLOAT ? 6 : 3));
    const u8 *src = indices;
    for (int i=0; i<n; ++i) {
        unsigned index = src[2*i] + 256u * src[2*i + 1];
        if (vertices < 6) {
            if (array_type == GL_FLOAT) points[vertices] = ((const map_corner_t *)array)[index];
            else {
                i16 xyz[3];
                memcpy(xyz, (const u8 *)array + 6 * index, sizeof(xyz));
                points[vertices] = (map_corner_t){xyz[0], xyz[1]};
            }
        }
        vertices++;
    }
    if (array_type == GL_SHORT) elements++;
    else quads++;
}
void glFlush(void) { assert(frame); flushes++; }
