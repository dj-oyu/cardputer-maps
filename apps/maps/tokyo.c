#include "tokyo.h"
#include "view.h"
#include "polygon.h"
#include "tiles.h"
#include "regions.h"
#include "routing.h"
#include <cz/vfs.h>
#include <cz/ui.h>
#include <cz/board.h>
#include <cz/gl.h>

/* The same module also builds against older TinyGL headers. */
extern void glVertex2f(float, float) __attribute__((weak));
extern void glColor3ub(u8, u8, u8) __attribute__((weak));
#include <cz/mem.h>
#include <cz/gfx.h>
#include <cz/kernel.h>

typedef struct { u8 *data; size_t size; } layer_t;
static layer_t streets, skyline, graph;
static bool tiled;
static cz_gl_ctx_t *overlay;
static unsigned faces;
static bool drawing_gl, failed_gl, used_gl;

bool cz_map_has_gl(void) { return used_gl; }

bool cz_map_has_tiles(void) { return tiled; }
bool cz_map_has_graph(void) { return graph.data != NULL; }

static bool load(layer_t *layer, const char *path, bool buildings)
{
    cz_stat_t st;
    cz_file_t *f;
    if (cz_stat(path, &st) < 0 || !st.size || st.size > (layer == &graph ? 512 : 192)*1024 ||
        cz_open(path, CZ_O_RDONLY, &f) < 0) return false;
    u8 *p = cz_malloc(st.size);
    bool ok = p && cz_read(f, p, st.size) == (ssize_t)st.size &&
              (layer == &graph ? cz_map_graph(p, st.size) : cz_map_load_route(p, st.size, buildings));
    cz_close(f);
    if (!ok) {
        if (p) cz_free(p);
        return false;
    }
    *layer = (layer_t){p, st.size};
    return true;
}

bool cz_map_open_city(void)
{
    tiled = cz_map_tiles_open();
    if (tiled && !load(&streets, "/sd/maps/trip.bin", false)) {
        cz_map_tiles_close();
        tiled = false;
    }
    if (!tiled && !load(&streets, "/sd/maps/tokyo.bin", false)) return false;
    load(&graph, "/sd/maps/graph.bin", false);
    return load(&skyline, "/sd/maps/plateau.bin", true);
}

void cz_map_close_city(void)
{
    cz_gl_destroy(overlay);
    overlay = NULL;
    drawing_gl = failed_gl = used_gl = false;
    cz_map_tiles_close();
    tiled = false;
    cz_map_graph(NULL,0);
    if (graph.data) cz_free(graph.data);
    graph = (layer_t){0};
    if (streets.data) cz_free(streets.data);
    if (skyline.data) cz_free(skyline.data);
    streets = skyline = (layer_t){0};
    cz_map_default();
}

/* Draw a single opaque layer into a keyed surface. Use a batch size
 * independent of the street data and check that every quad was accepted. */
static void flush_faces(void)
{
    if (!faces) return;
    glEnd();
    int triangles = cz_gl_end_frame(overlay,NULL);
    if (triangles == (int)faces*2)
        cz_gfx_blit_key(0,34,320,106,cz_gl_output(overlay),CZ_BLACK);
    else
        failed_gl = true;
    faces = 0;
}

static void face(const cz_map_pixel_t *p, u8 r, u8 g, u8 b, int alpha)
{
    if (!drawing_gl) {
        cz_map_fill(p,4,CZ_RGB(r,g,b),alpha);
        return;
    }
    if (failed_gl) return;
    if (!faces) {
        cz_gl_begin_frame(overlay);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glOrtho(0,320,140,34,-1,1);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glClearColor(0,0,0,1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glBegin(GL_QUADS);
    }
    glColor3ub(r,g,b);
    for (int i=0; i<4; ++i) glVertex2f((float)p[i].x,(float)p[i].y);
    if (++faces == 128) flush_faces();
}

static void tower(const cz_map_pixel_t *p, int h)
{
    cz_map_pixel_t roof[4];
    for (int i = 0; i < 4; ++i)
        roof[i] = (cz_map_pixel_t){p[i].x+h/3,p[i].y-h};
    for (int i = 0; i < 4; ++i) {
        int j = (i+1)%4;
        int dx = p[j].x-p[i].x, dy = p[j].y-p[i].y;
        if (dx*h + dy*(h/3) <= 0) continue;
        cz_map_pixel_t side[] = {p[i],p[j],roof[j],roof[i]};
        if (dy < 0) face(side,69,107,139,255);
        else face(side,109,145,165,255);
    }
    face(roof,187,220,235,154);
    if (drawing_gl) return;
    for (int i = 0; i < 4; ++i) {
        int j = (i+1)%4;
        cz_gfx_line(roof[i].x,roof[i].y,roof[j].x,roof[j].y,CZ_RGB(85,133,162));
    }
}

/* Defer the seven label anchors until after the building pass. */
static u8 labels[8][12];
static bool label_pass;

static void visit(const u8 *d)
{
    int mpp = cz_map_view.mpp;
    int kind = d[0], n = d[2];
    if (kind == 8 && !label_pass) {
        if (d[1] && d[1] < CZ_ARRAY_SIZE(labels))
            for (int k = 0; k < 12; ++k) labels[d[1]][k] = d[k];
        return;
    }
    static const cz_color_t colors[] = {0, CZ_RGB(167,211,157), CZ_RGB(116,193,228),
        CZ_RGB(211,207,197), CZ_RGB(149,141,142), CZ_WHITE, CZ_RGB(255,192,89)};
    cz_map_pixel_t p[128];

    int l = 4096, r = -4096, t = 4096, b = -4096;
    for (int i = 0; i < n; ++i) {
        const u8 *q = d+4+4*i;
        p[i] = cz_map_pixel((i16)(q[0] | (q[1]<<8)), (i16)(q[2] | (q[3]<<8)));
        int x = p[i].x, y = p[i].y;
        l = CZ_MIN(l,x);
        r = CZ_MAX(r,x);
        t = CZ_MIN(t,y);
        b = CZ_MAX(b,y);
    }
    if (kind == 10) {
        int h = 1+d[1]/(2*mpp);
        if (r+h/3 >= 0 && l < 320 && b >= 34 && t-h < 140) {
            if (n == 4) tower(p,h);
        }
    } else if (r >= -6 && l < 326 && b >= 28 && t < 146) {
        if (kind == 8) {
            static const char *const labels[] = {"", "Tokyo Sta", "JP Tower", "Marunouchi",
                "Wadakura", "Gaien", "Forum", "Oazo"};
            if (!d[1] || d[1] >= CZ_ARRAY_SIZE(labels)) return;
            const char *name = cz_map_sapporo() ? "Sapporo Sta" : labels[d[1]];
            int width = cz_gfx_text_width(name,&cz_font_6x8);
            int x = l-width/2;
            if (x < 179 && x+width > 141 && t >= 71 && t <= 103) t = 106;
            if (x < 3 || x+width > 315 || t < 41 || t > 119 || (t < 65 && x+width > 290)) return;
            cz_gfx_round_rect(x-2,t-5,width+4,11,3,CZ_WHITE,true);
            cz_gfx_text(x,t-4,name,&cz_font_6x8,CZ_RGB(36,63,72),CZ_WHITE);
        } else if (kind <= 3) cz_map_fill(p,n,colors[kind],255);
        else if (kind <= 6) {
            int w = kind == 4 ? 1 : 1 + (kind == 5 ? 5 : 10)/mpp;
            for (int i = 1; i < n; ++i)
                cz_gfx_line_w(p[i-1].x,p[i-1].y,p[i].x,p[i].y,w,colors[kind]);
        }
    }
}

static void render(layer_t layer)
{
    int records = 0;
    for (size_t offset = 0; offset < layer.size;) {
        const u8 *d = layer.data+offset;
        visit(d);
        offset += 4+d[2]*4;
        if (++records % 128 == 0) {
            if (drawing_gl) flush_faces();
            cz_yield();
        }
    }
}

static void clear_map(void)
{
    cz_gfx_fill_rect(0,34,320,106,CZ_RGB(240,236,224));
    for (unsigned i = 0; i < CZ_ARRAY_SIZE(labels); ++i) labels[i][0] = 0;
}

void cz_map_remote_city(u8 *data, size_t size)
{
    clear_map();
    label_pass = true;
    render((layer_t){data,size});
}

void cz_map_city(bool buildings)
{
    clear_map();
    label_pass = false;
    cz_map_point_t c = cz_map_view.center, d = cz_map_extent(168,61);
    if (tiled && !cz_map_tiles_draw(c.east-d.east,c.north-d.north,
                                    c.east+d.east,c.north+d.north,visit)) {
        cz_map_tiles_close();
        tiled = false;
        clear_map();
        layer_t backup;
        if (load(&backup,"/sd/maps/tokyo.bin",false)) {
            cz_free(streets.data);
            streets = backup;
        } else {
            cz_ui_toast("Map tile read failed",1500);
        }
    }
    if (!tiled) render(streets);
    used_gl = false;
    if (buildings) {
        if (!failed_gl && !overlay && cz_platform()==CZ_PLATFORM_HW && glVertex2f && glColor3ub) {
            overlay = cz_gl_create(320,106);
            if (!overlay) failed_gl = true;
        }
        drawing_gl = overlay && !failed_gl;
        render(skyline);
        if (drawing_gl) {
            flush_faces();
            drawing_gl = false;
            if (failed_gl) {
                /* Discard the whole partial overlay before replaying on CPU. */
                cz_map_city(buildings);
                return;
            }
            used_gl = true;
        }
    }
    label_pass = true;
    for (unsigned i = 1; i < CZ_ARRAY_SIZE(labels); ++i)
        if (labels[i][0]) visit(labels[i]);
}
