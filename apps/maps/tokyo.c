#include "map_profile.h"
#include "tokyo.h"
#include "view.h"
#include "polygon.h"
#include "tiles.h"
#include "regions.h"
#include "routing.h"
#include <cz/vfs.h>
#include <string.h>
#include <cz/ui.h>
#include "buildings.h"
#include "map_gl.h"
#include "project.h"
#include <cz/mem.h>
#include <cz/gfx.h>
#include <cz/kernel.h>

typedef struct { u8 *data; size_t size; } layer_t;
static layer_t streets, skyline, graph;
static bool tiled;
static int projection;

bool cz_map_accelerated(void) { return projection!=PROJ_CPU; }

const char *cz_map_projection(bool cycle)
{
    static const char *const names[]={"CPU","NEON","QPU"};
    if (cycle) projection=(projection+1)%3;
    return names[projection];
}
static bool drawing_v3d, failed_v3d, used_v3d;
static bool gpu_roads;
typedef struct { cz_map_pixel_t a,b; int width; bool major; } road_t;
static road_t roads[MAP_ROAD_CHUNK];
static unsigned queued;
static bool pipeline, replay_roads;

bool cz_map_gpu_roads(void) { return gpu_roads; }

void cz_map_toggle_roads(void)
{
    gpu_roads=!gpu_roads && buildings_begin();
    cz_ui_toast(gpu_roads ? "Roads: GL" : "Roads: CPU",1000);
}

static void cpu_road(road_t s)
{
    cz_gfx_line_w(s.a.x,s.a.y,s.b.x,s.b.y,s.width,s.major ? CZ_RGB(255,192,89) : CZ_WHITE);
}

/* Keep private segments across tile I/O. Map the VBO only at submission. */
enum boundary { COMPOSITE, CONTINUE, KICK };
static void drain_roads(enum boundary end)
{
    if (!queued) return;
    MP_START(t_road);
#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
    u32 nested = map_profile ? map_profile->us[MP_SUBMIT] : 0;
#endif
    bool ok=buildings_begin();
    for (unsigned i=0; ok && i<queued; ++i) {
        road_t s=roads[i];
        ok=road_quad(s.a,s.b,s.width,s.major);
    }
    MP_END(t_road, MP_ROAD);
#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
    if (map_profile) map_profile->us[MP_ROAD] -= map_profile->us[MP_SUBMIT]-nested;
#endif
    if (ok && end == KICK) ok = map_gl_kick();
    if (ok && end == COMPOSITE) ok = buildings_flush();
    if (!ok) {
        if (pipeline) replay_roads = true;
        buildings_close();
        gpu_roads=false;
        for (unsigned i=0; i<queued; ++i) cpu_road(roads[i]);
        cz_ui_toast("Roads reverted to CPU",1500);
    }
    queued=0;
}

bool cz_map_has_gl(void) { return used_v3d; }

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

#ifdef CZ_MAP_SD_TRIAL
#include "sd_city.inc"
#endif

bool cz_map_open_city(void)
{
#ifdef CZ_MAP_SD_TRIAL
    if (mount_stream() && load(&streets, CITY_PATH("trip.bin"), false)) {
        gpu_roads=true;
        return true;
    }
    close_stream();
#endif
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
#ifdef CZ_MAP_SD_TRIAL
    close_stream();
#endif
    projection=PROJ_CPU;
    gpu_roads=false;
    queued=0;
    buildings_close();
    drawing_v3d = failed_v3d = used_v3d = false;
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

static void flush_faces(void)
{
    if (!failed_v3d && !buildings_flush()) failed_v3d = true;
}

static void face(const cz_map_pixel_t *p, u8 r, u8 g, u8 b, int alpha)
{
    if (!drawing_v3d)
        cz_map_fill(p,4,CZ_RGB(r,g,b),alpha);
    else if (!failed_v3d && !buildings_quad(p,r,g,b))
        failed_v3d = true;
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
    if (drawing_v3d) return;
    for (int i = 0; i < 4; ++i) {
        int j = (i+1)%4;
        cz_gfx_line(roof[i].x,roof[i].y,roof[j].x,roof[j].y,CZ_RGB(85,133,162));
    }
}

/* Defer the seven label anchors until after the building pass. */
static u8 labels[8][12];
static bool label_pass;

static void draw_record(const u8 *d, const cz_map_pixel_t *p)
{
    int mpp = cz_map_view.mpp;
    int kind = d[0], n = d[2];
    if (kind!=5 && kind!=6 && !(pipeline && (kind==7 || kind==8 || kind==10)))
        drain_roads(COMPOSITE);
    if (kind == 8 && !label_pass) {
        if (d[1] && d[1] < CZ_ARRAY_SIZE(labels))
            for (int k = 0; k < 12; ++k) labels[d[1]][k] = d[k];
        return;
    }
    static const cz_color_t colors[] = {0, CZ_RGB(167,211,157), CZ_RGB(116,193,228),
        CZ_RGB(211,207,197), CZ_RGB(149,141,142), CZ_WHITE, CZ_RGB(255,192,89)};

    int l = 4096, r = -4096, t = 4096, b = -4096;
    for (int i = 0; i < n; ++i) {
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
            for (int i=1; i<n; ++i) {
                if (kind==4) {
                    cz_gfx_line_w(p[i-1].x,p[i-1].y,p[i].x,p[i].y,w,colors[kind]);
                    continue;
                }
                road_t segment={p[i-1],p[i],w,kind==6};
                if (queued==CZ_ARRAY_SIZE(roads)) drain_roads(pipeline ? KICK : COMPOSITE);
                if (gpu_roads) roads[queued++]=segment;
                else cpu_road(segment);
            }
        }
    }
}

/* Tile callback data may live in an evicted page or a stack scratch buffer.
 * Copy records before returning and preserve their original painter order. */
static struct {
    u8 records[6*PROJ_POINTS]; /* >=2 points per 4-byte record header */
    float xy[2*PROJ_POINTS];
    cz_map_pixel_t pixels[PROJ_POINTS];
    u8 codes[PROJ_POINTS];
    unsigned count, bytes;
    int roof;
} batch;

static void scalar_record(const u8 *d)
{
    cz_map_pixel_t p[128];
    for (unsigned i=0; i<d[2]; ++i) {
        const u8 *q=d+4+4*i;
        p[i]=cz_map_pixel((i16)(q[0]|q[1]<<8),(i16)(q[2]|q[3]<<8));
    }
    draw_record(d,p);
}

static void drain(void)
{
    if (!batch.count) return;
    if (drawing_v3d && !pipeline) flush_faces();
    if (!project_points(batch.xy,batch.count,projection,batch.pixels,batch.codes,batch.roof)) {
        projection=PROJ_CPU;
        cz_ui_toast("Projection unavailable: CPU",1500);
    }
    unsigned first=0;
    for (unsigned offset=0; offset<batch.bytes;) {
        const u8 *d=batch.records+offset;
        if (projection==PROJ_CPU) scalar_record(d);
        else if (map_visible(batch.codes+first,d[2])) draw_record(d,batch.pixels+first);
        first+=d[2];
        offset+=4+4*d[2];
    }
    batch.count=batch.bytes=batch.roof=0;
    if (drawing_v3d && !pipeline) flush_faces();
}

static void visit(const u8 *d)
{
    unsigned n=d[2];
    if (batch.count+n>PROJ_POINTS || (d[0]>=7 && d[0]!=10)) drain();
    if (projection==PROJ_CPU || d[0]==8) {
        scalar_record(d);
        return;
    }
    if (d[0]==7) return;
    if (d[0]==10) batch.roof=CZ_MAX(batch.roof,1+d[1]/(2*cz_map_view.mpp));
    memcpy(batch.records+batch.bytes,d,4+4*n);
    batch.bytes+=4+4*n;
    for (unsigned i=0; i<n; ++i) {
        const u8 *q=d+4+4*i;
        batch.xy[2*batch.count]=(i16)(q[0]|q[1]<<8)-cz_map_view.center.east;
        batch.xy[2*batch.count+1]=(i16)(q[2]|q[3]<<8)-cz_map_view.center.north;
        ++batch.count;
    }
}

static void render(layer_t layer)
{
    int records=0;
    for (size_t offset=0; offset<layer.size;) {
        const u8 *d=layer.data+offset;
        visit(d);
        offset+=4+d[2]*4;
        if (++records%128==0) {
            if (drawing_v3d && !pipeline) flush_faces();
            MP_START(t_yield);
            cz_yield();
            MP_END(t_yield, MP_YIELD);
        }
    }
    drain();
    if (!pipeline) drain_roads(COMPOSITE);
}

static void clear_map(void)
{
    queued=0;
    batch.count=batch.bytes=batch.roof=0;
    cz_gfx_fill_rect(0,34,320,106,CZ_RGB(240,236,224));
    for (unsigned i = 0; i < CZ_ARRAY_SIZE(labels); ++i) labels[i][0] = 0;
}

void cz_map_remote_city(u8 *data, size_t size)
{
    clear_map();
    label_pass = true;
    render((layer_t){data,size});
}

void cz_map_city(bool buildings, bool cpu_only)
{
#ifdef CZ_MAP_SD_TRIAL
    if (city_file) {
        clear_map();
        if (!draw_stream(buildings)) {
            stream_failures++;
            pipeline=false;
            buildings_close();
            clear_map();
            cz_ui_toast("Tile unavailable",1000);
        }
        return;
    }
#endif
    MP_START(t_city);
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
    /* No GL frame lease is held over a yield. Keep the conservative
     * boundaries for tile I/O, remote maps and shared QPU projection. */
    pipeline = !tiled && projection != PROJ_QPU && gpu_roads;
    replay_roads = false;
    if (!tiled) render(streets);
    else drain();
    bool join = pipeline && buildings && !cpu_only && !failed_v3d;
    drain_roads(join ? CONTINUE : COMPOSITE);
    if (replay_roads) {
        pipeline = false;
        cz_map_city(buildings, cpu_only);
        return;
    }
    used_v3d = false;
    if (buildings) {
        MP_START(t_tower);
#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
        u32 nested = map_profile ? map_profile->us[MP_SUBMIT]+map_profile->us[MP_BLIT]+map_profile->us[MP_YIELD] : 0;
#endif
        drawing_v3d = !cpu_only && !failed_v3d && buildings_begin();
        render(skyline);
        if (drawing_v3d) {
            flush_faces();
            drawing_v3d = false;
            if (failed_v3d) {
                /* Discard the whole partial overlay before replaying on CPU. */
                pipeline = false;
                cz_map_city(buildings,true);
                return;
            }
            used_v3d = true;
        }
        MP_END(t_tower, MP_TOWER);
#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
        if (map_profile) map_profile->us[MP_TOWER] -= map_profile->us[MP_SUBMIT]+map_profile->us[MP_BLIT]+map_profile->us[MP_YIELD]-nested;
#endif
    }
    pipeline = false;
    MP_START(t_label);
    label_pass = true;
    for (unsigned i = 1; i < CZ_ARRAY_SIZE(labels); ++i)
        if (labels[i][0]) visit(labels[i]);
    MP_END(t_label, MP_LABEL);
    MP_END(t_city, MP_CITY);
}

#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
#include <cz/tty.h>
#include <cz/v3d.h>
#include <cz/v3d_stall.h>
#include <cz/display_lcd.h>
#include <cz/hal.h>
map_profile_t *map_profile;
bool map_profile_busy;

/* Diagnostic control only. Include the copy in MP_BLIT and report its
 * duration separately, never bill it twice. */
const u16 *map_profile_source(const u16 *pixels)
{
    if (!map_profile || !map_profile->scratch) return pixels;
    u64 start = cz_time_us();
    memcpy(map_profile->scratch, pixels, 320*106*sizeof(u16));
    map_profile->copy_us += cz_time_us()-start;
    return map_profile->scratch;
}

void map_profile_submit(u64 start)
{
    if (!map_profile) return;
    map_profile->us[MP_SUBMIT] += cz_time_us()-start;
    cz_v3d_stats_t st;
    if (cz_v3d_last_stats(&st)) {
        map_profile->bin += st.bin_us;
        map_profile->render += st.render_us;
        ++map_profile->batches;
    }
}

#ifdef CZ_MAP_SD_TRIAL
#include "sd_bench.inc"
#endif
static int mapbench(cz_tty_t *tty,int argc,char **argv)
{
    if (map_profile_busy || streets.data || argc<2 || argc>3) return 1;
    bool lcd = argc==3;
    bool stream = lcd && !strcmp(argv[2],"stream");
    bool burst = stream || (lcd && !strcmp(argv[2],"serial"));
    bool plain = burst || (lcd && !strcmp(argv[2],"plain"));
    bool sample = !lcd || !strcmp(argv[2],"sample");
    bool city = lcd && !strcmp(argv[2],"city");
    bool copy = lcd && !strcmp(argv[2],"copy");
    bool still = lcd && !strcmp(argv[2],"still");
    if (lcd && !sample && !plain && !city && !still && !copy && strcmp(argv[2],"stages")) return 1;
    if (lcd && !cz_display_is_on()) return 1;
    if (strcmp(argv[1],"gl")) return 1;
    map_profile_busy = true;
    int rc=1;
    cz_v3d_stall_t *stats=cz_malloc(128*sizeof(*stats));
    u16 *pix=cz_calloc(320*170,2);
    u16 *scratch = copy ? cz_malloc(320*106*sizeof(u16)) : NULL;
    u64 load_start = cz_time_us();
    if ((copy && !scratch) || !pix || !stats || !load(&streets,"/tmp/m-road.bin",false) ||
        !load(&skyline,"/tmp/m-city.bin",true)) goto done;
    if (lcd) cz_tty_printf(tty,"mapload us=%u\n",(unsigned)(cz_time_us()-load_start));
    cz_gfx_ctx_t ctx;
    cz_gfx_ctx_init(&ctx,pix,320,170,1,NULL,NULL);
    cz_gfx_ctx_t *old=cz_gfx_ctx_bind(NULL,&ctx);
    cz_rect_t clip={0,34,320,140};
    if (!lcd || city) cz_gfx_set_clip(&clip);
    else {
        clip = (cz_rect_t){0,CZ_UI_APP_Y,320,170};
        map_profile_reset();
    }
    gpu_roads=true;
    rc=0;
    cz_display_stats_t base = {0};
    u64 begin = 0;
    unsigned drawn = 0, queued = 0, waited = 0;
    for (int j=0;j<6 && !rc;j++) for (int i=0;i<6;i++) {
        if (burst && j==1 && !i) {
            cz_display_wait_idle();
            cz_display_get_stats(&base);
            begin = cz_time_us();
        }
        int k=still ? 1 : i/2;
        unsigned index=k*(cz_map_route_count-1)/4;
        cz_map_camera(cz_map_route[index],4-k,k*27);
        map_profile_t profile = {.scratch = scratch};
        if (lcd && (!burst || !j)) cz_display_wait_idle();
        if (sample) cz_v3d_stall_begin(stats,128,NULL);
        if (lcd && !plain) map_profile = &profile;
        u64 start=cz_time_us();
        if (!lcd || city) cz_map_city(i&1,false);
        else map_profile_draw(still || (i&1), k);
        unsigned us=cz_time_us()-start;
        map_profile = NULL;
        int n=sample ? cz_v3d_stall_end() : plain ? -1 : (int)profile.batches;
        if((!plain && n<=0) || !gpu_roads || ((i&1) && !used_v3d)) {
            cz_tty_printf(tty,"map error i=%d submits=%d roads=%d buildings=%d\n",i,n,gpu_roads,used_v3d);
            rc=2;break;
        }
        /* The LCD driver snapshots changed pixels before returning.
         * Keep serial output, hashes and file I/O in the warm-up only. */
        if (burst && j) {
            drawn += us;
            u64 t = cz_time_us();
            if (cz_display_flush(pix, &clip)) { rc=4; break; }
            u64 staged = cz_time_us();
            queued += staged-t;
            if (!stream) {
                cz_display_wait_idle();
                waited += cz_time_us()-staged;
            }
            continue;
        }
        if (lcd) {
            cz_display_stats_t a,b;
            cz_display_get_stats(&a);
            u64 t = cz_time_us();
            int error = cz_display_flush(pix, &clip);
            u64 staged = cz_time_us();
            cz_display_wait_idle();
            u64 end = cz_time_us();
            cz_display_get_stats(&b);
            if (error || b.errors != a.errors || !cz_display_is_on()) { rc=4; break; }
            unsigned digest=2166136261u;
            for (int x=34*320; x<140*320; ++x) digest=(digest^pix[x])*16777619u;
            cz_tty_printf(tty,"stage %d %d %u %u %u %u %u %u %u %u %u %u %d ",
                j,i,us,profile.us[MP_CITY],profile.us[MP_ROAD],profile.us[MP_TOWER],
                profile.us[MP_SUBMIT],profile.us[MP_BLIT],profile.us[MP_YIELD],
                profile.us[MP_LABEL],profile.bin,profile.render,n);
            cz_tty_printf(tty,"%u %u %u %u %u %u %u %u %u %08x\n",
                (unsigned)(staged-t),(unsigned)(end-staged),(unsigned)(b.busy_us-a.busy_us),
                (unsigned)(b.pixels_sent-a.pixels_sent),b.dma_chunks-a.dma_chunks,
                b.rects_sent-a.rects_sent,b.flushes-a.flushes,b.flushes_skipped-a.flushes_skipped,profile.copy_us,digest);
            if (!j && i==3 && cz_write_file("/tmp/stage.565",pix,320*170*2)) {rc=3; break;}
            continue;
        }
        u16 *out=pix+34*320;
        unsigned hash=2166136261u;
        for(int x=0;x<320*106;x++) hash=(hash^out[x])*16777619u;
        cz_tty_printf(tty,"map j=%d i=%d us=%u n=%d hash=%08x counts=",j,i,us,n,hash);
        for(int e=0;e<16;e++) {
            unsigned sum=0;
            for(int q=0;q<n;q++) sum+=stats[q].render[e];
            cz_tty_printf(tty,"%s%u",e?",":"",sum);
        }
        cz_tty_printf(tty,"\n");
        if(!j) {
            char path[]="/tmp/map0.565";
            path[8]='0'+i;
            if(cz_write_file(path,out,320*106*2)){rc=3;break;}
        }
        cz_yield();
    }
    if (lcd) {
        if (burst) {
            u64 drain = cz_time_us();
            cz_display_wait_idle();
            u64 end = cz_time_us();
            if (!rc) {
                cz_display_stats_t b;
                cz_display_get_stats(&b);
                unsigned frames = b.flushes-base.flushes;
                if (frames!=30 || b.errors!=base.errors || b.flushes_skipped!=base.flushes_skipped ||
                    !cz_display_is_on() || b.dma_chunks==base.dma_chunks) rc=4;
                cz_tty_printf(tty,"burst frames=%u total=%u draw=%u flush=%u wait=%u drain=%u "
                    "busy=%u pixels=%u rects=%u chunks=%u errors=%u skipped=%u\n",
                    frames,(unsigned)(end-begin),drawn,queued,waited,(unsigned)(end-drain),
                    (unsigned)(b.busy_us-base.busy_us),(unsigned)(b.pixels_sent-base.pixels_sent),
                    b.rects_sent-base.rects_sent,b.dma_chunks-base.dma_chunks,
                    b.errors-base.errors,b.flushes_skipped-base.flushes_skipped);
            }
        }
        cz_display_flush(cz_gfx_ctx_default()->screen.fb, &clip);
        cz_display_wait_idle();
    }
    cz_gfx_ctx_bind(NULL,old);
done:
    cz_map_close_city();
    if (scratch) cz_free(scratch);
    if (pix) cz_free(pix);
    if (stats) cz_free(stats);
    map_profile_busy = false;
    return rc;
}
CZ_SHELL_CMD(mapbench,"mapbench gl [city|stages|plain|sample|still|copy|serial|stream]",mapbench);
#endif
