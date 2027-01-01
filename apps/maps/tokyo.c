#include "map_profile.h"
#include "tokyo.h"
#include "view.h"
#include "polygon.h"
#include "tiles.h"
#include "regions.h"
#include "routing.h"
#include <cz/vfs.h>
#include <string.h>
#include <math.h>
#include <cz/ui.h>
#include "buildings.h"
#include "map_gl.h"
#include <cz/mem.h>
#include <cz/gfx.h>
#include <cz/kernel.h>

typedef struct { u8 *data; size_t size; } layer_t;
static layer_t streets, skyline, graph;
static bool tiled;
static bool drawing_v3d, failed_v3d, used_v3d;
/* Road rendering starts on GL, even when the first map is Sapporo.
 * A failed layer is replayed on the CPU until the map is reopened. */
static bool gpu_roads = true, replay_roads;

static void finish_roads(void)
{
    if (gpu_roads && !buildings_flush()) {
        replay_roads=true;
        gpu_roads=false;
        cz_ui_toast("Roads reverted to CPU",1500);
    }
}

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

#include "sd_city.inc"
#include "jp_nav.inc"

bool cz_map_has_buildings(void)
{
    return (city_file || jp_data[0]) ? stream_buildings : skyline.data != NULL;
}

static bool open_pack(int i)
{
    pack=&packs[i];
    if (!mount_stream()) return false;
    pack->checked=pack->valid=0;
    if (pack->trip_size && (!tokyo_origin() || !load(&streets,pack_path("trip.bin"),false) ||
        streets.size!=pack->trip_size || crc(streets.data,streets.size)!=pack->trip_crc)) {
        if (pack->version!=2) {
            cz_map_close_city();
            return false;
        }
        cz_free(streets.data);
        streets=(layer_t){0};
        cz_map_default();
        cz_ui_toast("Trip unavailable",1500);
    }
    active=i;
    gpu_roads=true;
    if (i!=NATIONAL) load(&graph,cz_map_optional("graph.bin","/sd/maps/graph.bin"),false);
    return true;
}

/* Keep the previous catalogue entry until the replacement is readable. */
bool cz_map_japan_open(int lat, int lon, cz_map_point_t *point)
{
    if (lat<190000000 || lat>470000000 || lon<1200000000 || lon>1550000000) return false;
    unsigned x=lon/250000, y=lat/250000;
    const u8 *r=jp_find(x,y);
    if (!r) return false;
    u32 count=r32(r+12), size=r32(r+16);
    if (!count || count>65535 || !size || size>512u*1024*1024 || size%4096 ||
        r32(r+4)>=64 || r32(r+8)>0x50000000u || (!jp_zip && r32(r+8)%4096)) return false;
    city_pack_t candidate={.entries=count,.bytes=size,.revision=1,
        .index_crc=r32(r+20),.bounds_crc=r32(r+24),
        .grid={.lat_e7=(int)(y*250000+125000),.lon_e7=(int)(x*250000+125000),
               .south=-1387,.north=1387}};
    int half=(int)ceil(111320*cos(candidate.grid.lat_e7*(3.141592653589793/1800000000.0))/80);
    candidate.grid.west=-half;
    candidate.grid.east=half;
    snprintf(candidate.id,sizeof candidate.id,"jp-%u-%u",x,y);
    if (!cz_map_grid_project(&candidate.grid,lat,lon,point)) return false;
    if (active==NATIONAL && !strcmp(candidate.id,pack->id)) return true;
    int previous=active;
    city_pack_t old=packs[NATIONAL];
    u32 mask=jp_mask;
    /* Neighbouring national cells share the GL layer and do not own a
     * local graph or a replay. Release only the previous frame's map data. */
    if (previous==NATIONAL && jp_zip) close_stream();
    else cz_map_close_city();
    packs[NATIONAL]=candidate;
    jp_mask=r32(r+28);
    if (open_pack(NATIONAL)) return true;
    packs[NATIONAL]=old;
    jp_mask=mask;
    if (previous<0 || !open_pack(previous)) cz_map_open_city();
    return false;
}

void cz_map_japan_ahead(int lat, int lon)
{
    if (active!=NATIONAL || !jp_zip || !jp_index) return;
    if (!lat && !lon) { zip_ahead(NULL); return; }
    if (lat<190000000 || lat>470000000 || lon<1200000000 || lon>1550000000) return;
    int x=lon/250000, y=lat/250000;
    if (x==pack->grid.lon_e7/250000 && y==pack->grid.lat_e7/250000) return;
    zip_ahead(jp_find(x,y));
}

bool cz_map_japan_follow(int lat, int lon, cz_map_point_t *point, cz_map_point_t *pin,
                         cz_map_point_t *path, int count)
{
    if (active!=NATIONAL || !point || (count>0 && !path)) return false;
    /* The national slot is overwritten on mount. Keep the old origin by
     * value, and leave all caller coordinates intact on a missing cell. */
    const cz_map_grid_t old=pack->grid;
    cz_map_point_t fix;
    if (!cz_map_japan_open(lat,lon,&fix)) return false;
    *point=fix;
    const cz_map_grid_t *g=&pack->grid;
    if (old.lat_e7==g->lat_e7 && old.lon_e7==g->lon_e7) return true;
    if (!pin && count<=0) return true;
    /* National cells use a local tangent plane. A north/south crossing
     * changes the east scale as well as the origin. */
    const double rad=3.141592653589793/1800000000.0;
    double dx=111320*cos(g->lat_e7*rad);
    double ratio=dx/(111320*cos(old.lat_e7*rad));
    double east=(old.lon_e7-g->lon_e7)*dx/1e7;
    double north=(old.lat_e7-g->lat_e7)*.011094;
    for (int i=pin ? -1 : 0;i<count || i<0;i++) {
        cz_map_point_t *p=i<0 ? pin : &path[i];
        p->east=(int)round(p->east*ratio+east);
        p->north=(int)round(p->north+north);
    }
    return true;
}

bool cz_map_switch_pack(int i)
{
    if (i<0 || i>=pack_count) return false;
    if (i==active) return true;
    int previous=active;
    cz_map_close_city();
    if (open_pack(i)) return true;
    if (previous<0 || !open_pack(previous)) cz_map_open_city();
    return false;
}

bool cz_map_open_city(void)
{
    init_crc();
    discover();
    for (int pass=0; pass<2; ++pass)
        for (int i=0;i<pack_count;i++) {
            pack=&packs[i];
            if (tokyo_origin()==(pass==0) && open_pack(i)) return true;
        }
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
    close_stream();
    gpu_roads=true;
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
    int mpp4 = cz_map_mpp4(cz_map_view.mpp);
    int kind = d[0], n = d[2];
    if (kind!=5 && kind!=6 && kind!=7 && kind!=10 && (kind!=8 || label_pass))
        finish_roads();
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
        int h = 1+2*d[1]/mpp4;
        if (r+h/3 >= 0 && l < 320 && b >= CZ_MAP_TOP && t-h < CZ_MAP_BOTTOM) {
            if (n == 4) tower(p,h);
        }
    } else if (r >= -9 && l < 329 && b >= CZ_MAP_TOP-9 && t < CZ_MAP_BOTTOM+9) {
        if (kind == 8) {
            static const char *const labels[] = {"", "Tokyo Sta", "JP Tower", "Marunouchi",
                "Wadakura", "Gaien", "Forum", "Oazo"};
            if (!d[1] || d[1] >= CZ_ARRAY_SIZE(labels)) return;
            const char *name = cz_map_sapporo() ? "Sapporo Sta" : labels[d[1]];
            int width = cz_gfx_text_width(name,&cz_font_6x8);
            int x = l-width/2;
            if (x < 179 && x+width > 141 && t >= CZ_MAP_CY-16 && t <= CZ_MAP_CY+16) t = CZ_MAP_CY+19;
            if (x < 3 || x+width > 315 || t < CZ_MAP_TOP+7 || t > CZ_MAP_BOTTOM-21 ||
                (t < 46 && x+width > 242) || (t < 37 && x < 144)) return;
            cz_gfx_round_rect(x-2,t-5,width+4,11,3,CZ_WHITE,true);
            cz_gfx_text(x,t-4,name,&cz_font_6x8,CZ_RGB(36,63,72),CZ_WHITE);
        } else if (kind <= 3) cz_map_fill(p,n,colors[kind],255);
        else if (kind <= 6) {
            int w = kind == 4 ? 1 : CZ_MIN(12, 1 + (kind == 5 ? 20 : 40)/mpp4);
            MP_START(t_road);
            for (int i=1; i<n; ++i) {
                if (kind==4 || !gpu_roads)
                    cz_gfx_line_w(p[i-1].x,p[i-1].y,p[i].x,p[i].y,w,colors[kind]);
                else if (!road_quad(p[i-1],p[i],w,kind==6)) {
                    buildings_close();
                    gpu_roads=false;
                    replay_roads=true;
                }
            }
            MP_END(t_road, MP_ROAD);
        }
    }
}

static void visit(const u8 *d)
{
    cz_map_pixel_t p[128];
    for (unsigned i=0; i<d[2]; ++i) {
        const u8 *q=d+4+4*i;
        p[i]=cz_map_pixel((i16)(q[0]|q[1]<<8),(i16)(q[2]|q[3]<<8));
    }
    draw_record(d,p);
}

static void render(layer_t layer)
{
    int records=0;
    for (size_t offset=0; offset<layer.size;) {
        const u8 *d=layer.data+offset;
        visit(d);
        offset+=4+d[2]*4;
        if (++records%128==0) {
            MP_START(t_yield);
            cz_yield();
            MP_END(t_yield, MP_YIELD);
        }
    }
}

static void clear_map(void)
{
    replay_roads=false;
    cz_gfx_fill_rect(0,CZ_MAP_TOP,320,CZ_MAP_HEIGHT,CZ_RGB(240,236,224));
    for (unsigned i = 0; i < CZ_ARRAY_SIZE(labels); ++i) labels[i][0] = 0;
}

void cz_map_remote_city(u8 *data, size_t size)
{
    clear_map();
    label_pass = true;
    render((layer_t){data,size});
    finish_roads();
    if (replay_roads) {
        clear_map();
        render((layer_t){data,size});
    }
}

static void no_data(int x,int y)
{
    cz_gfx_text(x-21,y-4,"No Data",&cz_font_6x8,CZ_RGB(95,99,101),CZ_RGB(225,225,219));
}

static void mark_unavailable(void)
{
    const cz_map_grid_t *g=&pack->grid;
    cz_map_point_t c=cz_map_view.center,d=cz_map_extent(160,CZ_MAP_HALF_H);
    if (c.east-d.east<g->west || c.east+d.east>g->east ||
        c.north-d.north<g->south || c.north+d.north>g->north) {
        for (int y=43;y<155;y+=34)
            for (int x=28;x<320;x+=66) {
                cz_map_point_t p=cz_map_pan(x-160,CZ_MAP_CY-y);
                if (active==NATIONAL) {
                    int a=(p.east>g->east)-(p.east<g->west);
                    int b=(p.north>g->north)-(p.north<g->south);
                    if (neighbours[jp_slot(a,b)].size) continue;
                }
                cz_map_point_t pad=cz_map_extent(22,5);
                if (p.east+pad.east<g->west || p.east-pad.east>g->east ||
                    p.north+pad.north<g->south || p.north-pad.north>g->north)
                    no_data(x,y);
            }
    }
    for (unsigned j=0;j<damaged_count;j++) {
        const u8 *q=idx+32*damaged[j];
        cz_map_pixel_t p=cz_map_pixel(chunk_origin(q,0)/8+128,chunk_origin(q,1)/8+128);
        int radius=724/cz_map_mpp4(cz_map_view.mpp);
        if (p.x+radius<0 || p.x-radius>=320 || p.y+radius<CZ_MAP_TOP || p.y-radius>=170) continue;
        no_data(CZ_CLAMP(p.x,22,298),CZ_CLAMP(p.y,40,153));
    }
}

void cz_map_city(bool buildings)
{
    if (city_file || jp_data[0]) {
        clear_map();
        if (!draw_stream(buildings)) {
            stream_failures++;
            buildings_close();
            clear_map();
            if (view_unavailable) {
                no_data(160,65);
                cz_gfx_text(118,110,"SD read failed",&cz_font_6x8,CZ_RED,CZ_WHITE);
            } else cz_gfx_text(115,65,"Map draw failed",&cz_font_6x8,CZ_RED,CZ_WHITE);
        } else mark_unavailable();
        return;
    }
    MP_START(t_city);
    clear_map();
    label_pass = false;
    cz_map_point_t c = cz_map_view.center, d = cz_map_extent(168,CZ_MAP_HALF_H+8);
    if (tiled && !cz_map_tiles_draw(c.east-d.east,c.north-d.north,
                                    c.east+d.east,c.north+d.north,visit)) {
        cz_map_tiles_close();
        tiled = false;
        buildings_close();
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
    finish_roads();
    if (replay_roads) {
        cz_map_city(buildings);
        return;
    }
    used_v3d = false;
    if (buildings) {
        MP_START(t_tower);
#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
        u32 nested = map_profile ? map_profile->us[MP_SUBMIT]+map_profile->us[MP_BLIT]+map_profile->us[MP_YIELD] : 0;
#endif
        drawing_v3d = !failed_v3d && buildings_begin();
        render(skyline);
        if (drawing_v3d) {
            flush_faces();
            drawing_v3d = false;
            if (failed_v3d) {
                /* Discard the whole partial overlay before replaying on CPU. */
                buildings_close();
                cz_map_city(buildings);
                return;
            }
            used_v3d = true;
        }
        MP_END(t_tower, MP_TOWER);
#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
        if (map_profile) map_profile->us[MP_TOWER] -= map_profile->us[MP_SUBMIT]+map_profile->us[MP_BLIT]+map_profile->us[MP_YIELD]-nested;
#endif
    }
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
    bool still = lcd && !strcmp(argv[2],"still");
    if (lcd && !sample && !plain && !city && !still && strcmp(argv[2],"stages")) return 1;
    if (lcd && !cz_display_is_on()) return 1;
    if (strcmp(argv[1],"gl")) return 1;
    map_profile_busy = true;
    int rc=1;
    cz_v3d_stall_t *stats=cz_malloc(128*sizeof(*stats));
    u16 *pix=cz_calloc(320*170,2);
    u64 load_start = cz_time_us();
    if (!pix || !stats || !load(&streets,"/tmp/m-road.bin",false) ||
        !load(&skyline,"/tmp/m-city.bin",true)) goto done;
    if (lcd) cz_tty_printf(tty,"mapload us=%u\n",(unsigned)(cz_time_us()-load_start));
    cz_gfx_ctx_t ctx;
    cz_gfx_ctx_init(&ctx,pix,320,170,1,NULL,NULL);
    cz_gfx_ctx_t *old=cz_gfx_ctx_bind(NULL,&ctx);
    cz_rect_t clip={0,CZ_MAP_TOP,320,CZ_MAP_BOTTOM};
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
        map_profile_t profile = {0};
        if (lcd && (!burst || !j)) cz_display_wait_idle();
        if (sample) cz_v3d_stall_begin(stats,128,NULL);
        if (lcd && !plain) map_profile = &profile;
        u64 start=cz_time_us();
        if (!lcd || city) cz_map_city(i&1);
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
            for (int x=CZ_MAP_TOP*320; x<CZ_MAP_BOTTOM*320; ++x) digest=(digest^pix[x])*16777619u;
            cz_tty_printf(tty,"stage %d %d %u %u %u %u %u %u %u %u %u %u %d ",
                j,i,us,profile.us[MP_CITY],profile.us[MP_ROAD],profile.us[MP_TOWER],
                profile.us[MP_SUBMIT],profile.us[MP_BLIT],profile.us[MP_YIELD],
                profile.us[MP_LABEL],profile.bin,profile.render,n);
            cz_tty_printf(tty,"%u %u %u %u %u %u %u %u %u %08x\n",
                (unsigned)(staged-t),(unsigned)(end-staged),(unsigned)(b.busy_us-a.busy_us),
                (unsigned)(b.pixels_sent-a.pixels_sent),b.dma_chunks-a.dma_chunks,
                b.rects_sent-a.rects_sent,b.flushes-a.flushes,b.flushes_skipped-a.flushes_skipped,0u,digest);
            if (!j && i==3 && cz_write_file("/tmp/stage.565",pix,320*170*2)) {rc=3; break;}
            continue;
        }
        u16 *out=pix+CZ_MAP_TOP*320;
        unsigned hash=2166136261u;
        for(int x=0;x<320*CZ_MAP_HEIGHT;x++) hash=(hash^out[x])*16777619u;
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
            if(cz_write_file(path,out,320*CZ_MAP_HEIGHT*2)){rc=3;break;}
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
    if (pix) cz_free(pix);
    if (stats) cz_free(stats);
    map_profile_busy = false;
    return rc;
}
CZ_SHELL_CMD(mapbench,"mapbench gl [city|stages|plain|sample|still|serial|stream]",mapbench);
#endif

#include "sd_diagnose.inc"
