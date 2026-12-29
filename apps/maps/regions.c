#include "regions.h"
#include "polygon.h"
#include "places.h"
#include "tokyo.h"
#include "routing.h"
#include "steps.h"
#include "saved.h"
#include <cz/kernel.h>
#include <cz/mem.h>
#include <cz/ui.h>
#include <cz/vfs.h>
#include <stdio.h>
#include <string.h>

#define SEA CZ_RGB(159,209,231)
#define INK CZ_RGB(18,42,62)
#define MINT CZ_RGB(89,235,194)
static const char *const names[] = {"Japan","Kanto","Hokkaido","Tohoku","Chubu",
                                    "Kansai","Chugoku","Shikoku","Kyushu + Okinawa","Sapporo"};
static const char *const files[] = {"japan","kanto","hokkaido","tohoku","chubu",
                                    "kansai","chugoku","shikoku","kyushu","sapporo"};
typedef struct { int x,y,scale; } camera_t;
static camera_t cameras[10];
static int area = -1;
static u8 *data;
static size_t size;
static bool selected;
static cz_map_point_t pin, start, walk[512];
static char *network;
static size_t network_bytes;
static int points, metres;

static void plan(void)
{
    points = 0;
    if (!selected) return;
    if (!network) {
        const char *file = "/sd/maps/jp/graph.bin";
        cz_stat_t st;
        if (cz_stat(file,&st)<0 || st.size>512*1024 ||
            cz_read_file(file,&network,&network_bytes)<0) {
            cz_ui_toast("Install jp/graph.bin for walking",1800);
            return;
        }
    }
    points = cz_map_preview((u8 *)network,network_bytes,start,pin,walk,CZ_ARRAY_SIZE(walk),&metres);
    if (points <= 0) {
        cz_ui_toast(points == -CZ_EINVAL ? "Invalid walking graph" : "No nearby path",1600);
        return;
    }
    int l=start.east, r=l, b=start.north, t=b;
    for (int i=0; i<=points; ++i) {
        cz_map_point_t q=i==points ? pin : walk[i];
        l=CZ_MIN(l,q.east); r=CZ_MAX(r,q.east);
        t=CZ_MAX(t,q.north); b=CZ_MIN(b,q.north);
    }
    camera_t *v=&cameras[MAP_SAPPORO];
    *v=(camera_t){(l+r)/2,(t+b)/2,1};
    while (v->scale<16 && (r-l>270*v->scale || t-b>70*v->scale)) v->scale*=2;
}

static void draw_plan(void)
{
    for (int w=5; w>=3; w-=2) {
        for (int i=1; i<points; ++i) {
            cz_map_pixel_t a=cz_map_pixel(walk[i-1].east,walk[i-1].north);
            cz_map_pixel_t b=cz_map_pixel(walk[i].east,walk[i].north);
            cz_gfx_line_w(a.x,a.y,b.x,b.y,w,w==5 ? CZ_WHITE : CZ_RGB(132,49,199));
        }
    }
    cz_map_pixel_t p=cz_map_pixel(start.east,start.north);
    cz_gfx_circle(p.x,p.y,7,INK,true);
    cz_gfx_text(p.x-3,p.y-4,"A",&cz_font_6x8,MINT,INK);
    cz_gfx_hline(154,87,13,INK);
    cz_gfx_vline(160,81,13,INK);
}

static int word(const u8 *d) { return (i16)(d[0] | (d[1]<<8)); }

bool cz_map_region_active(void) { return area >= 0; }
bool cz_map_sapporo(void) { return area == MAP_SAPPORO; }

static bool valid(const u8 *p, size_t n, int id)
{
    bool city = id == MAP_SAPPORO;
    if (!city) {
        if (n < 12 || memcmp(p,"JPM1",4) || word(p+4)!=id ||
            word(p+6)<100 || word(p+6)>20000) return false;
        p += 12;
        n -= 12;
    }
    if (!n) return false;
    while (n) {
        if (n<4) return false;
        int k = p[0], count = word(p+2);
        if (!k || count < 1 || count > 128) return false;
        if (city) {
            if (k==7 || k>8 || count<2 || (k==8 && count!=2)) return false;
        } else if (k>4 || (k==4 && count!=1)) return false;
        size_t bytes = 4+4*count+(!city && k==4 ? 24 : 0);
        if (bytes>n || (!city && k==4 && p[bytes-1])) return false;
        if (city)
            for (size_t i=4; i<bytes; i+=2)
                if (word(p+i)<-700 || word(p+i)>700) return false;
        n -= bytes;
        p += bytes;
    }
    return true;
}

bool cz_map_region_open(int id)
{
    if (id < 0 || id > MAP_SAPPORO) return false;
    if (area == id) return true;
    char path[64], *buf = NULL;
    snprintf(path,sizeof path,"/sd/maps/jp/%s.bin",files[id]);
    size_t n;
    cz_stat_t st;
    if (cz_stat(path,&st)<0 || st.size>512*1024 || cz_read_file(path,&buf,&n)<0 ||
        !valid((const u8 *)buf,n,id)) {
        if (buf) cz_free(buf);
        cz_ui_toast("Region not installed",1500);
        return false;
    }
    if (data) cz_free(data);
    data = (u8 *)buf;
    size = n;
    area = id;
    if (!cameras[id].scale)
        cameras[id] = cz_map_sapporo() ? (camera_t){0,0,4} :
            (camera_t){word(data+8),word(data+10),word(data+6)};
    return true;
}

void cz_map_region_close(void)
{
    if (data) cz_free(data);
    data = NULL;
    area = -1;
    if (network) cz_free(network);
    network = NULL;
}

void cz_map_region_reset(void)
{
    cz_map_region_close();
    memset(cameras,0,sizeof cameras);
    selected=false;
    start=(cz_map_point_t){0,0};
    points=0;
}

static cz_map_pixel_t screen(int x, int y)
{
    camera_t v = cameras[area];
    int dx = x-v.x, dy = y-v.y;
    /* Atlas coordinates use 100 m units. Fit the long axis of Japan
     * along the LCD. Regional and street views are north-up. */
    if (area == MAP_JAPAN)
        return (cz_map_pixel_t){160+(78*dx+63*dy)/v.scale,88+(63*dx-78*dy)/v.scale};
    return (cz_map_pixel_t){160+100*dx/v.scale,88-100*dy/v.scale};
}

static void atlas(const cz_map_nav_t *nav, bool gps, bool browse)
{
    cz_gfx_fill_rect(0,34,320,106,SEA);
    cz_map_pixel_t p[128];
    cz_rect_t taken[20];
    int used = 0;
    unsigned iteration = 0;
    cz_map_pixel_t fix = screen(3403+nav->position.east/100,-354+nav->position.north/100);
    if (gps && nav->gnss.valid)
        fix=screen((int)(((i64)nav->gnss.lon_e7-1360000000)*904/10000000),
                   (int)(((i64)nav->gnss.lat_e7-360000000)*1110/10000000));
    for (size_t off=12; off<size;) {
        if (++iteration%128==0) cz_yield();
        const u8 *r=data+off;
        int k=r[0], n=r[2];
        off += 4+4*n+(k==4 ? 24 : 0);
        int l=320,t=140,b=34,right=0;
        for (int i=0; i<n; ++i) {
            p[i]=screen(word(r+4+4*i),word(r+6+4*i));
            l=CZ_MIN(l,p[i].x); right=CZ_MAX(right,p[i].x);
            t=CZ_MIN(t,p[i].y); b=CZ_MAX(b,p[i].y);
        }
        if (right<0 || b<34 || l>=320 || t>=140) continue;
        if (k==4) {
            int x=p[0].x, y=p[0].y;
            const char *name=(const char *)r+8;
            int w=cz_gfx_text_width(name,&cz_font_6x8);
            int left = x+4+w<318 ? x+4 : x-w-4;
            if (left<1 || y<40 || y>133 || used>=20 || (y>118 && left<68)) continue;
            cz_rect_t box={left-2,y-6,left+w+2,y+6};
            bool overlap=false;
            for (int i=0; i<used; ++i)
                if (box.x0<taken[i].x1 && box.x1>taken[i].x0 &&
                    box.y0<taken[i].y1 && box.y1>taken[i].y0) overlap=true;
            if (overlap) continue;
            taken[used++]=box;
            cz_gfx_circle(x,y,2,INK,true);
            cz_gfx_round_rect(left-1,y-5,w+2,11,2,CZ_WHITE,true);
            cz_gfx_text(left,y-4,name,&cz_font_6x8,INK,CZ_WHITE);
            continue;
        }
        if (k==1) cz_map_fill(p,n,r[1] ? CZ_RGB(215,230,186) : CZ_RGB(226,228,213),255);
        cz_color_t c = k==1 ? CZ_RGB(104,151,134) :
            k==2 ? CZ_RGB(140,145,152) : CZ_RGB(243,166,55);
        for (int i=1; i<n; ++i)
            cz_gfx_line(p[i-1].x,p[i-1].y,p[i].x,p[i].y,c);
    }
    if ((gps ? nav->gnss.valid : !browse && cz_map_tokyo()) && fix.x>=0 && fix.x<320 && fix.y>=34 && fix.y<140) {
        cz_gfx_circle(fix.x,fix.y,5,CZ_WHITE,true);
        cz_gfx_circle(fix.x,fix.y,4,(gps || cz_map_live(nav))?CZ_RGB(31,81,209):CZ_RED,true);
    }
}

void cz_map_region_draw(const cz_map_nav_t *nav, bool gps, bool browse)
{
    cz_rect_t old, map={0,34,320,140};
    cz_gfx_get_clip(&old);
    cz_gfx_set_clip(&map);
    camera_t v=cameras[area];
    if (cz_map_sapporo()) {
        cz_map_camera((cz_map_point_t){v.x,v.y},v.scale,0);
        cz_map_remote_city(data,size);
        draw_plan();
        cz_map_point_t pos;
        if (gps && nav->gnss.valid && cz_map_grid_project(&cap_sapporo_grid,nav->gnss.lat_e7,nav->gnss.lon_e7,&pos)) {
            cz_map_pixel_t q=cz_map_pixel(pos.east,pos.north);
            cz_gfx_circle(q.x,q.y,6,CZ_WHITE,true);
            cz_gfx_circle(q.x,q.y,4,CZ_RGB(31,81,209),true);
        }
        if (selected) {
            cz_map_pixel_t q=cz_map_pixel(pin.east,pin.north);
            cz_gfx_circle(q.x,q.y,6,CZ_WHITE,true);
            cz_gfx_circle(q.x,q.y,4,CZ_RED,true);
        }
        cz_gfx_text_right(318,131,"(c) OpenStreetMap contributors",&cz_font_5x7,CZ_WHITE,INK);
    } else atlas(nav,gps,browse);
    char buf[58];
    if (cz_map_sapporo()) snprintf(buf,sizeof buf,"%d m",v.scale*40);
    else snprintf(buf,sizeof buf,"%d km",v.scale*40/1000);
    cz_gfx_fill_rect(4,120,52,18,INK);
    cz_gfx_text(8,122,buf,&cz_font_6x8,MINT,INK);
    cz_gfx_hline(9,134,40,CZ_WHITE);
    cz_gfx_set_clip(&old);
    cz_gfx_fill_rect(0,CZ_UI_APP_Y,320,34-CZ_UI_APP_Y,INK);
    cz_gfx_text(6,15,names[area],&cz_font_8x16,MINT,INK);
    if (area==MAP_JAPAN) cz_gfx_text(65,19,"N 39 deg right",&cz_font_6x8,CZ_WHITE,INK);
    if (gps) snprintf(buf,sizeof buf,"%s",nav->gnss.valid?"GPS FIX":"GPS NO FIX");
    else if (browse) snprintf(buf,sizeof buf,"OFFLINE");
    else snprintf(buf,sizeof buf,"SIM %s %02u:%02u",!cz_map_tokyo() ? "DEMO" :
             cz_map_live(nav) ? "Tokyo" : "Lost",nav->second/60,nav->second%60);
    cz_gfx_text_right(314,15,buf,&cz_font_8x16,CZ_WHITE,INK);
    cz_gfx_fill_rect(0,140,320,30,INK);
    if (cz_map_sapporo()) {
        if (points>0) snprintf(buf,sizeof buf,"PLAN   Walk %d m",metres);
        else snprintf(buf,sizeof buf,"%s",selected ? "PLAN   No path" : "PLAN   S Find");
        cz_gfx_text(6,141,buf,&cz_font_8x16,MINT,INK);
        cz_gfx_text_right(314,141,"A Start   W Pin",&cz_font_8x16,CZ_WHITE,INK);
        cz_gfx_text(6,159,"S Find  Y Saved  D Walk  L Steps  I/O Zoom  Enter GPS",&cz_font_6x8,CZ_WHITE,INK);
        return;
    }
    cz_gfx_text(6,141,"J Japan   K Kanto   B Hokkaido   M Maps",&cz_font_8x16,MINT,INK);
    cz_gfx_text(6,159,"S Sapporo   Arrows Pan   I/O Zoom   Enter GPS",&cz_font_6x8,CZ_WHITE,INK);
}

void cz_map_region_key(int key, int backend)
{
    if (key==CZ_KEY_M) {
        int id=cz_ui_menu("Offline maps",names,CZ_ARRAY_SIZE(names),area<0?0:area);
        if (id>=0) cz_map_region_open(id);
        return;
    }
    if (key==CZ_KEY_J) { cz_map_region_open(MAP_JAPAN); return; }
    if (key==CZ_KEY_K) { cz_map_region_open(MAP_KANTO); return; }
    if (key==CZ_KEY_B) { cz_map_region_open(MAP_HOKKAIDO); return; }
    if (area<0) return;
    camera_t *v=&cameras[area];
    if (cz_map_sapporo()) {
        if (key==CZ_KEY_Y) {
            cz_map_point_t p=selected ? pin : (cz_map_point_t){v->x,v->y};
            if (cz_map_saved(true,selected,p,&pin)) {
                selected=true;
                v->x=pin.east;
                v->y=pin.north;
                plan();
            }
            return;
        }
        if (key==CZ_KEY_L) {
            cz_map_point_t focus;
            if (cz_map_inspect(walk,points,metres,start,pin,&focus))
                *v=(camera_t){focus.east,focus.north,1};
            return;
        }
        if (key==CZ_KEY_A) {
            start=(cz_map_point_t){v->x,v->y};
            plan();
            return;
        }
        if (key==CZ_KEY_W || key==CZ_KEY_D) {
            if (!selected) pin=(cz_map_point_t){v->x,v->y};
            selected=key==CZ_KEY_D || !selected;
            plan();
            return;
        }
    }
    if (key==CZ_KEY_S) {
        if (!cz_map_sapporo()) cz_map_region_open(MAP_SAPPORO);
        else if (cz_map_choose((cz_map_point_t){v->x,v->y},&pin,backend)) {
            v->x=pin.east; v->y=pin.north; selected=true;
            plan();
        }
        return;
    }
    if (key==CZ_KEY_ESC || key==CZ_KEY_ENTER) { cz_map_region_close(); return; }
    if (key==CZ_KEY_I) v->scale=CZ_MAX(cz_map_sapporo()?1:250,(v->scale+1)/2);
    if (key==CZ_KEY_O) v->scale=CZ_MIN(cz_map_sapporo()?16:20000,v->scale*2);
    int dx=((key==CZ_KEY_RIGHT)-(key==CZ_KEY_LEFT))*32;
    int dy=((key==CZ_KEY_UP)-(key==CZ_KEY_DOWN))*24;
    if (cz_map_sapporo()) {
        v->x=CZ_CLAMP(v->x+dx*v->scale,-700,700);
        v->y=CZ_CLAMP(v->y+dy*v->scale,-530,530);
    } else {
        int e=area ? dx*100 : 78*dx-63*dy;
        int n=area ? dy*100 : 63*dx+78*dy;
        v->x=CZ_CLAMP(v->x+e*v->scale/10000,-13000,13000);
        v->y=CZ_CLAMP(v->y+n*v->scale/10000,-14500,10700);
    }
}
