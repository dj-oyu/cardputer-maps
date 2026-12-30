/* Roads use screen pixels. PLATEAU stays in its local coordinate system
 * until the vertex shader projects it into the same map viewport. */
#include "map_profile.h"
#include "map_gl.h"
#include <cz/gl.h>

enum { WIDTH = 320, HEIGHT = CZ_MAP_HEIGHT, TOP = CZ_MAP_TOP };
/* The literal in terrain_vs must round to exactly 2.f / HEIGHT. */
_Static_assert(HEIGHT == 158, "update the terrain shader projection");
static cz_gl_ctx_t *ctx;
static bool drawing;
static unsigned roads, terrain;
static int camera_loc, offset_loc;
static int center_x, center_y, shift_x, shift_y;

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

static unsigned link_program(const char *vs)
{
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
    return ok ? program : 0;
}

static bool map_program(void)
{
    static const char road_vs[] =
        "attribute vec2 pos;attribute vec3 color;uniform mat4 mvp;varying vec3 rgb;"
        "void main(){gl_Position=mvp*vec4(pos,0.,1.);rgb=color;}";
    /* Truncate rotation, oblique height and zoom separately, just like
     * the integer map grid. Bias 1/6 slightly up so exact multiples of
     * six stay on their cell boundary for either sign of a short. */
    static const char terrain_vs[] =
        "attribute vec3 pos;attribute vec3 color;"
        "uniform vec3 camera;uniform vec4 offset;varying vec3 rgb;"
        "void main(){vec2 p=pos.xy+offset.xy;"
        "vec2 r=vec2(p.x*camera.x-p.y*camera.y,p.x*camera.y+p.y*camera.x);"
        "vec2 h=trunc(pos.zz*vec2(.1666667,.5));"
        "vec2 d=trunc((trunc(r)+h-offset.zw)*camera.z);"
        "gl_Position=vec4(d*vec2(.00625,.01265822785),0.,1.);rgb=color;}";
    roads = link_program(road_vs);
    if (!roads) return false;
    terrain = link_program(terrain_vs);
    if (!terrain) return false;
    camera_loc = glGetUniformLocation(terrain, "camera");
    offset_loc = glGetUniformLocation(terrain, "offset");
    if (camera_loc < 0 || offset_loc < 0) return false;
    glUseProgram(roads);
    int location = glGetUniformLocation(roads, "mvp");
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
    glUseProgram(roads);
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

bool map_gl_terrain(const cz_map_view_t *view, int top)
{
    if (!begin_layer()) return false;
    glUseProgram(terrain);
    glUniform3f(camera_loc, view->cosine / 16384.f, view->sine / 16384.f, 1.f / (2 * cz_map_mpp4(view->mpp)));
    center_x = 8 * view->center.east;
    center_y = 8 * view->center.north;
    /* A landmark inspection can centre the view at half the model height. */
    shift_x = top / 12;
    shift_y = top / 4;
    return true;
}

/* Each B3D2 face stores three little-endian u16 indices and one shade.
 * The client array stays valid until all faces of this mesh have been read. */
bool map_mesh(const u8 *xyz, const u8 *faces, unsigned count, int east, int north)
{
    if (!drawing) return false;
    glUniform4f(offset_loc, east - center_x, north - center_y, shift_x, shift_y);
    glVertexAttribPointer(0, 3, GL_SHORT, false, 6, xyz);
    int last = -1;
    for (unsigned i = 0; i < count; ++i, faces += 8) {
        int v = faces[6];
        if (v != last) {
            glVertexAttrib4Nub(1, v * 3 / 4, 20 + v * 4 / 5, 36 + v * 5 / 6, 255);
            last = v;
        }
        glDrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, faces);
    }
    return true;
}

#if defined(CZ_MAP_LANDMARK_BENCH) && defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
#include "landmark_bench.inc"
#endif
