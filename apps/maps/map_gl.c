#include "map_profile.h"
/* OpenGL ES 2 geometry for roads and PLATEAU. Keep
 * 12.4 coordinates until the vertex shader, including subpixel road joins. */
#include "map_gl.h"
#include <cz/gl.h>
#include <cz/gfx.h>
#include <cz/kernel.h>

enum { WIDTH = 320, HEIGHT = 106, TOP = 34, LIMIT = 6 * MAP_GL_QUADS };
typedef struct { float x, y, r, g, b; } vertex_t;
static cz_gl_ctx_t *ctx;
static vertex_t *mapped;
static unsigned count;
static cz_gl_fence_t fence;
static bool retained;
static float channel[256];

void map_gl_close(void)
{
    if (!ctx) return;
    if (fence) {
        cz_gl_fence_wait(fence, -1);
        fence = 0;
    }
    retained = false;
    if (mapped) {
        cz_gl_bind(ctx);
        glUnmapBuffer(GL_ARRAY_BUFFER);
    }
    cz_gl_destroy(ctx);
    ctx = NULL;
    mapped = NULL;
    count = 0;
}

bool map_gl_open(void)
{
    static const char *const src[] = {
        "attribute vec2 pos; attribute vec3 color; varying vec3 rgb;"
        "uniform vec2 scale;"
        "void main(){gl_Position=vec4(pos.x*scale.x,-pos.y*scale.y,0.,1.);rgb=color;}",
        "precision mediump float; varying vec3 rgb;"
        "void main(){gl_FragColor=vec4(rgb,1.);}"
    };
    if (ctx) return true;
    ctx = cz_gl_create_cached(WIDTH, HEIGHT);
    if (!ctx) ctx = cz_gl_create(WIDTH, HEIGHT);
    if (!ctx) return false;
    /* Preserve the same rounding as byte / 255.f. */
    for (unsigned i = 0; i < 256; ++i) channel[i] = i / 255.f;
    unsigned program = glCreateProgram();
    for (int i = 0; i < 2; ++i) {
        unsigned shader = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        glShaderSource(shader, 1, &src[i], NULL);
        glCompileShader(shader);
        glAttachShader(program, shader);
        glDeleteShader(shader);
    }
    glBindAttribLocation(program, 0, "pos");
    glBindAttribLocation(program, 1, "color");
    glLinkProgram(program);
    int linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) goto fail;
    glUseProgram(program);
    glUniform2f(glGetUniformLocation(program, "scale"), 2.f/(16*WIDTH), 2.f/(16*HEIGHT));
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glClearColor(0, 0, 0, 1);
    unsigned vbo = 0;
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, LIMIT*sizeof(vertex_t), NULL, GL_STREAM_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, false, sizeof(vertex_t), NULL);
    glVertexAttribPointer(1, 3, GL_FLOAT, false, sizeof(vertex_t), (void *)(2*sizeof(float)));
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    if (vbo && !glGetError()) return true;
fail:
    map_gl_close();
    return false;
}

/* One in-flight stream. While the worker bins the previous chunk the
 * caller can project records into its private road queue. */
static bool finish(void)
{
    if (!fence) return true;
    MP_START(t_wait);
    int rc = cz_gl_fence_wait(fence, -1);
    fence = 0;
    if (rc || glGetError()) {
        map_gl_close();
        return false;
    }
    map_profile_submit(t_wait);
    return true;
}

static bool submit(bool async)
{
    if (!finish()) return false;
    if (!mapped) return true;
    MP_START(t_submit);
    bool ok = glUnmapBuffer(GL_ARRAY_BUFFER);
    mapped = NULL;
    if (!ok || cz_gl_begin_frame_wait(ctx, 16)) {
        map_gl_close();
        return false;
    }
    /* Later chunks load existing tile color. Roads and buildings share
     * painter order and need a single CPU composite at the layer boundary. */
    if (!retained) glClear(GL_COLOR_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLES, 0, count);
    count = 0;
    retained = true;
    if (async && (fence = cz_gl_submit(ctx))) {
        cz_yield();
        MP_END(t_submit, MP_SUBMIT);
        return true;
    }
    int tris = cz_gl_end_frame(ctx, NULL);
    /* Clipping at the map boundary may split or discard input triangles.
     * The frontend counts post-clip primitives. Check completion status. */
    if (tris < 0 || glGetError()) {
        map_gl_close();
        return false;
    }
    map_profile_submit(t_submit);
    return true;
}

bool map_gl_kick(void) { return submit(true); }

bool map_gl_flush(void)
{
    if (!submit(false)) return false;
    if (!retained) return true;
    const u16 *pixels = cz_gl_output(ctx);
    if (!pixels) {
        map_gl_close();
        return false;
    }
    retained = false;
    MP_START(t_blit);
    cz_gfx_blit_key(0, TOP, WIDTH, HEIGHT, map_profile_source(pixels), CZ_BLACK);
    MP_END(t_blit, MP_BLIT);
    return true;
}

/* VC4 truncates toward zero after viewport scaling. Centre the fixed
 * coordinate first and aim inside its quantization interval, so small
 * reciprocal and multiply errors cannot move a join by 1/16 pixel. */
static float screen_coord(int fixed, int extent)
{
    int relative = fixed - extent*8;
    return relative + (relative < 0 ? -0.25f : 0.25f);
}

bool map_gl_quad(const cz_map_pixel_t p[4], u8 r, u8 g, u8 b)
{
    if (count > LIMIT - 6 && !submit(false)) return false;
    if (!mapped) {
        if (!ctx || !finish()) return false;
        cz_gl_bind(ctx);
        mapped = glMapBufferRange(GL_ARRAY_BUFFER, 0, LIMIT*sizeof(vertex_t), GL_MAP_WRITE_BIT);
        if (!mapped) {
            map_gl_close();
            return false;
        }
    }
    /* Quantize each corner once. Both triangles use the same diagonal. */
    vertex_t *dst = mapped + count;
    float red = channel[r], green = channel[g], blue = channel[b];
    dst[0] = (vertex_t){screen_coord(p[0].x, WIDTH), screen_coord(p[0].y, HEIGHT), red, green, blue};
    dst[1] = (vertex_t){screen_coord(p[1].x, WIDTH), screen_coord(p[1].y, HEIGHT), red, green, blue};
    dst[2] = (vertex_t){screen_coord(p[2].x, WIDTH), screen_coord(p[2].y, HEIGHT), red, green, blue};
    dst[3] = dst[0];
    dst[4] = dst[2];
    dst[5] = (vertex_t){screen_coord(p[3].x, WIDTH), screen_coord(p[3].y, HEIGHT), red, green, blue};
    count += 6;
    return true;
}

#ifdef CZ_MAP_SD_TRIAL

bool map_triangle(const cz_map_pixel_t *p, u8 r, u8 g, u8 b) {
    if (count == LIMIT && !submit(false))
        return false;
    if (!mapped) {
        if (!ctx || !finish())
            return false;
        cz_gl_bind(ctx);
        mapped = glMapBufferRange(GL_ARRAY_BUFFER, 0, LIMIT * sizeof(vertex_t), GL_MAP_WRITE_BIT);
        if (!mapped)
            return false;
    }
    for (int i = 0; i < 3; i++)
        mapped[count++] =
            (vertex_t){screen_coord(p[i].x * 16, WIDTH), screen_coord((p[i].y - TOP) * 16, HEIGHT),
                       channel[r], channel[g], channel[b]};
    return true;
}

#endif

#if defined(CZ_MAP_LANDMARK_BENCH) && defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH) && defined(CZ_MAP_SD_TRIAL)
#include "landmark_bench.inc"
#endif
