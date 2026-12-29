/* Map coordinates are screen pixels, with north up in the default view.
 * The graphics implementation owns vertex storage and compositing. */
#include "map_profile.h"
#include "map_gl.h"
#include <cz/gl.h>

enum { WIDTH = 320, HEIGHT = 106, TOP = 34 };
static cz_gl_ctx_t *ctx;
static bool drawing;

void map_gl_close(void)
{
    if (!ctx) return;
    drawing = false;
    cz_gl_destroy(ctx);
    ctx = NULL;
}

static bool attach(unsigned program, int type, const char *src)
{
    unsigned shader = glCreateShader(type);
    if (!shader) return false;
    glShaderSource(shader, 1, &src, NULL);
    glCompileShader(shader);
    int ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok) glAttachShader(program, shader);
    glDeleteShader(shader);
    return ok != 0;
}

static bool map_program(void)
{
    static const char vs[] =
        "attribute vec2 pos;attribute vec3 color;uniform mat4 mvp;varying vec3 rgb;"
        "void main(){gl_Position=mvp*vec4(pos,0.,1.);rgb=color;}";
    static const char fs[] =
        "precision mediump float;varying vec3 rgb;void main(){gl_FragColor=vec4(rgb,1.);}";
    unsigned program = glCreateProgram();
    if (!program || !attach(program, GL_VERTEX_SHADER, vs) ||
        !attach(program, GL_FRAGMENT_SHADER, fs)) return false;
    glBindAttribLocation(program, 0, "pos");
    glBindAttribLocation(program, 1, "color");
    glLinkProgram(program);
    int ok = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok) return false;
    glUseProgram(program);
    int location = glGetUniformLocation(program, "mvp");
    if (location < 0) return false;
    /* Top-down screen pixels, same view for roads and PLATEAU faces. */
    const float mvp[16] = {
        [0] = 2.f / WIDTH, [5] = -2.f / HEIGHT, [10] = -1, [12] = -1,
        [13] = (2.f * TOP + HEIGHT) / HEIGHT, [15] = 1
    };
    glUniformMatrix4fv(location, 1, false, mvp);
    glEnableVertexAttribArray(0);
    return true;
}

bool map_gl_open(void)
{
    if (ctx) return true;
    ctx = cz_gl_create_layer(WIDTH, HEIGHT);
    if (!ctx) return false;
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glClearColor(0, 0, 0, 0);
    if (map_program() && !glGetError()) return true;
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
    glFlush();
    drawing = false;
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
    static const u16 indices[] = {0, 1, 2, 0, 2, 3};
    glVertexAttribPointer(0, 2, GL_FLOAT, false, sizeof(*p), p);
    glVertexAttrib4Nub(1, r, g, b, 255);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, indices);
    return true;
}

#ifdef CZ_MAP_SD_TRIAL
/* Each B3D2 face stores three little-endian u16 indices and one shade.
 * The client array stays valid until all faces of this mesh have been read. */
bool map_mesh(const cz_map_pixel_t *p, const u8 *faces, unsigned count)
{
    if (!begin_layer()) return false;
    glVertexAttribPointer(0, 2, GL_INT, false, sizeof(*p), p);
    for (unsigned i = 0; i < count; ++i, faces += 8) {
        int v = faces[6];
        glVertexAttrib4Nub(1, v * 3 / 4, 20 + v * 4 / 5, 36 + v * 5 / 6, 255);
        glDrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, faces);
    }
    return true;
}
#endif

#if defined(CZ_MAP_LANDMARK_BENCH) && defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH) && defined(CZ_MAP_SD_TRIAL)
#include "landmark_bench.inc"
#endif
