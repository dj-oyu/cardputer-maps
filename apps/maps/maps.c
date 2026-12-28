#include "map_profile.h"
#include <cz/ui.h>
#include <math.h>
#include <stdio.h>
#include "nav.h"
#include "tokyo.h"
#include "view.h"
#include "routing.h"
#include "steps.h"
#include "saved.h"
#include "replay.h"
#include "places.h"
#include "regions.h"
#ifdef CZ_MAP_SD_TRIAL
#include "cap_gnss.h"
static bool receiving;
static unsigned fix_state;
#endif

#define INK CZ_RGB(18,42,62)
#define MINT CZ_RGB(89,235,194)
#define BLUE CZ_RGB(35,86,211)
#define TEAL CZ_RGB(0,135,116)
#define CORAL CZ_RGB(218,59,60)
#define SMALL (&cz_font_6x8)
#define BODY (&cz_font_8x16)

static cz_map_nav_t nav;
static bool buildings, available, cpu_only;

static bool heading, routing;
static int course, path_count, distance_m;
static cz_map_point_t path[512], trip_target;

static int px(cz_map_point_t p) { return cz_map_pixel(p.east,p.north).x; }
static int py(cz_map_point_t p) { return cz_map_pixel(p.east,p.north).y; }

static void route_to_pin(void)
{
    path_count = 0;
    if (!routing || !nav.pinned) return;
    if (cz_map_trip_active() && nav.pin.east==trip_target.east && nav.pin.north==trip_target.north) {
        path_count=cz_map_remaining(nav.second,nav.position,path,CZ_ARRAY_SIZE(path),&distance_m);
        return;
    }
    path_count = cz_map_path(nav.position,nav.pin,path,CZ_ARRAY_SIZE(path),&distance_m);
}

static void destination(cz_map_point_t pin)
{
    nav.pin = pin;
    nav.pinned = true;
    routing = cz_map_has_graph();
    route_to_pin();
}

/* Fit the selected walk, including both off-network endpoints. Keep
 * room above the pin and below the route for the scale and attribution. */
static void overview(void)
{
    int left = nav.position.east, right = left;
    int top = nav.position.north, bottom = top;
    for (int i = 0; i <= CZ_MAX(0,path_count); ++i) {
        cz_map_point_t p = i == 0 ? nav.pin : path[i-1];
        left = CZ_MIN(left,p.east);
        right = CZ_MAX(right,p.east);
        top = CZ_MAX(top,p.north);
        bottom = CZ_MIN(bottom,p.north);
    }
    nav.follow = false;
    nav.center = (cz_map_point_t){(left+right)/2,(top+bottom)/2};
    nav.mpp = 1;
    int c = cz_map_view.cosine, s = cz_map_view.sine;
    if (c < 0) c = -c;
    if (s < 0) s = -s;
    int width = (right-left)*c + (top-bottom)*s;
    int height = (right-left)*s + (top-bottom)*c;
    while (nav.mpp < 8 && (width > 280*16384*nav.mpp || height > 68*16384*nav.mpp))
        nav.mpp *= 2;
}

static void step(unsigned seconds)
{
    cz_map_advance(&nav,seconds);
    if (!nav.muted && cz_map_live(&nav)) route_to_pin();
}

static void segment(cz_map_point_t a, cz_map_point_t b, int width, cz_color_t color)
{
    cz_gfx_line_w(px(a), py(a), px(b), py(b), width, color);
}

static void draw_map(void)
{
    cz_rect_t old, area = {0,34,320,140};
    cz_gfx_get_clip(&old);
    cz_gfx_set_clip(&area);
    if (cz_map_live(&nav) && nav.gnss.speed_dkph) course = nav.gnss.course_deg;
    cz_map_camera(nav.center,nav.mpp,heading ? course : 0);
    if (cz_map_tokyo()) cz_map_city(buildings,cpu_only);
    else cz_map_basemap();
#ifdef CZ_MAP_SD_TRIAL
    if (!receiving)
#endif
    if (!routing && !cz_map_trip_active())
        for (int w = 5; w >= 3; w -= 2)
            for (unsigned i = 1; i < cz_map_route_count; ++i)
                segment(cz_map_route[i-1], cz_map_route[i], w, w == 5 ? CZ_WHITE : BLUE);
    for (unsigned i = 1; i <= nav.second && i < CZ_ARRAY_SIZE(nav.trail); ++i)
        if (nav.trail[i-1].received && nav.trail[i].received)
            segment(nav.trail[i-1].point, nav.trail[i].point, 3, TEAL);
    if (routing && path_count > 0) {
        for (int w = 5; w >= 3; w -= 2)
            for (int i = 1; i < path_count; ++i)
                segment(path[i-1],path[i],w,w == 5 ? CZ_WHITE : CZ_RGB(132,49,199));
        cz_gfx_circle(px(path[path_count-1]),py(path[path_count-1]),3,CZ_RGB(132,49,199),true);
    }
    if (nav.pinned) {
        int x = px(nav.pin), y = py(nav.pin);
        cz_gfx_vline(x, y-10, 11, INK);
        cz_gfx_circle(x, y-10, 6, CZ_WHITE, true);
        cz_gfx_circle(x, y-10, 5, CORAL, true);
    }
#ifdef CZ_MAP_SD_TRIAL
    if (!receiving || fix_state == CAP_INSIDE) {
#endif
    int x = px(nav.position), y = py(nav.position);
    bool live = cz_map_live(&nav);
    cz_color_t color = live ? BLUE : CORAL;
    if (live && nav.gnss.speed_dkph) {
        double angle = (heading ? 0 : nav.gnss.course_deg) * (3.141592653589793 / 180);
        int dx = (int)round(13*sin(angle)), dy = (int)round(-13*cos(angle));
        cz_gfx_line_w(x,y,x+dx,y+dy,6,CZ_WHITE);
        cz_gfx_line_w(x,y,x+dx,y+dy,3,INK);
    }
    cz_gfx_circle(x,y,9,INK,true);
    cz_gfx_circle(x,y,8,CZ_WHITE,true);
    cz_gfx_circle(x,y,6,color,true);
    cz_gfx_circle(x,y,2,CZ_WHITE,true);
#ifdef CZ_MAP_SD_TRIAL
    }
#endif
    if (!nav.follow) {
        cz_gfx_hline(151,87,19,INK);
        cz_gfx_vline(160,78,19,INK);
        cz_gfx_circle(160,87,4,CZ_WHITE,false);
    }
    char scale[16];
    snprintf(scale, sizeof scale, "%d m", nav.mpp * 50);
    cz_gfx_round_rect(5,119,60,18,4,INK,true);
    cz_gfx_text(35-cz_gfx_text_width(scale,SMALL)/2,121,scale,SMALL,CZ_WHITE,INK);
    cz_gfx_hline(10,133,50,MINT);
    cz_gfx_vline(10,130,4,MINT);
    cz_gfx_vline(59,130,4,MINT);
    cz_gfx_circle(304,49,11,INK,true);
    cz_gfx_text(301,46,"N",SMALL,MINT,INK);
    cz_gfx_circle(304-9*cz_map_view.sine/16384,49-9*cz_map_view.cosine/16384,2,CORAL,true);
    if (cz_map_tokyo()) {
        const char *credit = buildings ? "(c) OpenStreetMap contributors + PLATEAU" : "(c) OpenStreetMap contributors";
        cz_gfx_text_right(319,131,credit,&cz_font_5x7,CZ_WHITE,INK);
    }
    cz_gfx_set_clip(&old);
}

static void draw(unsigned rate, bool paused)
{
    draw_map();
    char buf[60];
    bool live = cz_map_live(&nav);
    cz_gfx_fill_rect(0,CZ_UI_APP_Y,320,34-CZ_UI_APP_Y,INK);
    cz_gfx_round_rect(5,15,32,16,4,MINT,true);
#ifdef CZ_MAP_SD_TRIAL
    if (receiving) cz_gfx_text(11,15,"GPS",BODY,INK,MINT);
    else
#endif
    cz_gfx_text(11,15,"SIM",BODY,INK,MINT);
    cz_gfx_text(44,15,cz_map_tokyo() ? (buildings ? (cz_map_has_gl() ? "Tokyo GL" : "Tokyo CPU") : "Tokyo Sta") : "Port Azure",BODY,CZ_WHITE,INK);
    if (buildings || cz_map_accelerated()) cz_gfx_text(120,19,cz_map_projection(false),SMALL,MINT,INK);
    else if (cz_map_has_tiles()) cz_gfx_text(120,19,"TILE",SMALL,MINT,INK);
    if (cz_map_gpu_roads()) cz_gfx_text(184,19,"G",&cz_font_5x7,MINT,INK);
    if (heading) cz_gfx_text(151,19,"H-UP",SMALL,CZ_ORANGE,INK);
#ifdef CZ_MAP_SD_TRIAL
    if (receiving) snprintf(buf,sizeof buf,"%s",fix_state==CAP_INSIDE?"FIX":fix_state==CAP_OUTSIDE?"OUTSIDE":"NO FIX");
    else
#endif
    if (live && !nav.muted)
        snprintf(buf,sizeof buf,"%u SAT   %d km/h",nav.gnss.sats,(nav.gnss.speed_dkph+5)/10);
    else
        snprintf(buf,sizeof buf,"%s",live ? "SIGNAL OFF" : "FIX LOST");
    cz_gfx_text_right(313,15,buf,BODY,live && !nav.muted ? MINT : CZ_ORANGE,INK);
    cz_gfx_fill_rect(0,140,320,30,INK);
    cz_gfx_hline(0,140,320*(int)nav.second/(int)nav.end,MINT);
    const char *mode = nav.second == nav.end ? "END" : paused ? "PAUSE" : "PLAY";
    snprintf(buf,sizeof buf,"%02u:%02u %s %ux  %s",nav.second/60,nav.second%60,
             mode,rate,nav.follow ? "FOLLOW" : "PAN");
    cz_gfx_text(6,142,buf,BODY,CZ_WHITE,INK);
    if (nav.pinned && routing) {
        if (path_count > 0) snprintf(buf,sizeof buf,"WALK %d m",distance_m);
        else snprintf(buf,sizeof buf,"NO PATH");
    } else if (nav.pinned) {
        int dx = nav.pin.east-nav.position.east, dy = nav.pin.north-nav.position.north;
        snprintf(buf,sizeof buf,"PIN %d m",(int)round(sqrt(dx*dx+dy*dy)));
    } else {
        snprintf(buf,sizeof buf,"E%d N%d",nav.position.east,nav.position.north);
    }
#ifdef CZ_MAP_SD_TRIAL
    if (receiving) {
        cz_gfx_fill_rect(0,142,320,28,INK);
        cz_gfx_text(6,143,"GNSS  G Simulation  Enter Follow",BODY,CZ_WHITE,INK);
        cz_gfx_text(6,159,"Arrows Pan  I/O Zoom  Esc Back",SMALL,MINT,INK);
        return;
    }
#endif
    cz_gfx_text_right(314,142,buf,BODY,live ? MINT : CZ_ORANGE,INK);
    if (routing && path_count>0 && live && !nav.muted) {
        static const char *const cues[]={"Start","Left","Right","Back","End"};
        cz_map_step_t next[3];
        cz_map_steps(path,path_count,next,3);
        int gap=(int)round(hypot(nav.position.east-path[0].east,nav.position.north-path[0].north));
        if (gap>5) snprintf(buf,sizeof buf,"Start gap %d m",gap);
        else if (path_count==1) snprintf(buf,sizeof buf,"End gap %d m",
                (int)round(hypot(nav.pin.east-path[0].east,nav.pin.north-path[0].north)));
        else snprintf(buf,sizeof buf,"%s in %d m",cues[next[1].action],next[1].metres);
        cz_gfx_text(6,159,buf,SMALL,MINT,INK);
        cz_gfx_text_right(314,159,"P Sim  L Steps  Y Saved  W Clear",SMALL,CZ_WHITE,INK);
        return;
    }
    cz_gfx_text(6,159,routing && nav.pinned ? "L Steps  D Direct  W Clear  Enter Follow  H Help" :
                cz_map_tokyo() ? "M Maps  S Find  Y Saved  W Pin  D Walk  H Help" :
                "M Maps  S Search  W Pin  I/O Zoom  H Help",SMALL,CZ_WHITE,INK);
}

#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
/* Recreate the same three viewpoints as mapbench, with the navigation UI. */
void map_profile_draw(bool boxes, unsigned k)
{
#ifdef CZ_MAP_SD_TRIAL
    if (k >= 200) {
        /* Same station, isolate zoom from rotation in two 48-view legs. */
        unsigned i = k - 200;
        nav.center = (cz_map_point_t){185, -48};
        nav.mpp = i < 48 ? 1 << (i % 4) : 2;
        nav.follow = false;
        heading = i >= 48;
        course = nav.gnss.course_deg = heading ? (int)((i-48)*15 % 360) : 0;
        buildings = boxes;
        cpu_only = routing = false;
        draw(8, true);
        return;
    }
    if(k>=100){
        /* Four east/west transects, then zoom and orientation changes. */
        k-=100;
        unsigned leg=k/20, step=k%20;
        static const int scale[]={1,2,4,8};
        int j=leg<4?leg:(k-80)%4;
        int east=leg<4 ? -380+170*(int)((leg&1)?19-step:step) : 185;
        nav.center=(cz_map_point_t){east,leg<4?0:-48};
        nav.mpp=scale[j];
        nav.follow=false;
        heading=k>=84;
        course=nav.gnss.course_deg=heading?(int)((k-80)/4)*31:0;
        buildings=boxes;cpu_only=routing=false;
        draw(8,true);
        return;
    }
#endif
    buildings = boxes;
    cpu_only = routing = false;
    heading = k != 0;
    nav.gnss.course_deg = course = k*27;
    nav.center = nav.position = cz_map_route[k*(cz_map_route_count-1)/4];
    nav.mpp = 4-k;
    nav.trail[0].point = nav.position;
    draw(8, true);
}
void map_profile_reset(void) { cz_map_reset(&nav); }
#endif

static void help(void)
{
    static const char *rows[] = {
        "Arrows  Pan           Enter  Follow",
        "S Find  V Search mode W      Pin / clear",
        "D       Walk / direct U      Heading up",
        "I/O Zoom  3 Boxes 4 Roads Q Math",
        "Space   Play/pause    N      Step 1 sec",
        "T       Speed         R      Restart",
        "G       Toggle GNSS   M      Regions",
    };
    cz_gfx_fill_rect(0,CZ_UI_APP_Y,320,CZ_UI_APP_H,INK);
    cz_gfx_text(10,15,cz_map_tokyo() ? "TOKYO   /   SIMULATED GNSS" : "PORT AZURE   /   SIMULATED GNSS",BODY,MINT,INK);
    for (unsigned i = 0; i < CZ_ARRAY_SIZE(rows); ++i)
        cz_gfx_text(10,34+16*i,rows[i],BODY,CZ_WHITE,INK);
    cz_gfx_text(10,151,cz_map_has_graph() ? "Esc Back   P Sim   L Steps   Y Saved" : "Esc Back   Walk needs Tokyo graph",BODY,MINT,INK);
}

static void maps_main(void *arg)
{
    (void)arg;
#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
    if (map_profile_busy) return;
    map_profile_busy = true;
#endif
    available = cz_map_open_city();
    cpu_only = buildings = heading = routing = false;
    course = path_count = 0;
    cz_map_reset(&nav);
    bool paused = false, guide = false;
#ifdef CZ_MAP_SD_TRIAL
    receiving=false;
    if(available){paused=true;buildings=true;nav.mpp=2;}
#endif
    unsigned rate = 8;
    int backend = MAP_NEON;
    int timer = 0;
    while (!cz_ui_should_quit()) {
        int period = guide || paused || nav.second == nav.end ? 0 : rate == 1 ? 1000 : 250;
#ifdef CZ_MAP_SD_TRIAL
        if (receiving) period=1000;
#endif
        if (period != timer) cz_ui_set_tick(timer = period);
        if (guide) help();
        else if (cz_map_region_active()) cz_map_region_draw(&nav);
        else draw(rate,paused);
        cz_gfx_present();
        cz_ui_event_t ev;
        int type;
#ifdef CZ_MAP_SD_TRIAL
wait_for_input:
#endif
        do {
            type = cz_ui_get_event(&ev,-1);
        } while (type == CZ_UI_EV_KEY && !cz_ui_key_down(&ev));
        if (type == CZ_UI_EV_QUIT) break;
#ifdef CZ_MAP_SD_TRIAL
        if(receiving && type==CZ_UI_EV_TICK){
            unsigned status[8];
            cz_map_point_t pos;
            bool inside=cap_gnss_poll(&pos);
            cap_gnss_stats(status);
            if(fix_state==status[6] && (!inside || (pos.east==nav.position.east && pos.north==nav.position.north))){
                /* Wait for another key or fix without repainting a stationary map. */
                goto wait_for_input;
            }
            fix_state=status[6];
            if(inside){
                nav.position=pos;
                if(nav.follow)nav.center=pos;
            }
            continue;
        }
#endif
        if (type == CZ_UI_EV_TICK && timer) step(rate == 1 ? 1 : rate/4);
        if (!cz_ui_key_down(&ev)) continue;
        int key = ev.key.code;
        if (guide) {
            if (key == CZ_KEY_H || key == CZ_KEY_ESC) guide = false;
            continue;
        }
#ifdef CZ_MAP_SD_TRIAL
        if(key==CZ_KEY_G && !cz_map_region_active() && available){
            if(receiving){
                cap_gnss_close();receiving=false;cz_map_reset(&nav);
                if(cap_power_error())cz_ui_toast("Cap restore failed",1500);
            }else if(cap_gnss_open()){
                receiving=true;fix_state=CAP_NO_FIX;
                routing=heading=false;course=path_count=0;
                cz_map_trip_clear();cz_map_reset(&nav);nav.muted=true;
                nav.gnss.valid=false;nav.gnss.speed_dkph=0;
            }else cz_ui_toast("GNSS unavailable",1200);
            paused=true;
            continue;
        }
        if(receiving && key!=CZ_KEY_ESC && key!=CZ_KEY_LEFT && key!=CZ_KEY_RIGHT &&
           key!=CZ_KEY_DOWN && key!=CZ_KEY_UP && key!=CZ_KEY_I && key!=CZ_KEY_O &&
           key!=CZ_KEY_ENTER && key!=CZ_KEY_3)continue;
#endif
        if (key == CZ_KEY_M || key == CZ_KEY_J || key == CZ_KEY_K || key == CZ_KEY_B ||
            (cz_map_region_active() && key != CZ_KEY_SPACE && key != CZ_KEY_V && key != CZ_KEY_T && key != CZ_KEY_N)) {
            cz_ui_set_tick(0);
            timer = 0;
            cz_map_region_key(key,backend);
            if (key == CZ_KEY_ENTER) { nav.follow = true; nav.center = nav.position; }
            continue;
        }
        if (key == CZ_KEY_ESC) break;
        switch (key) {
        case CZ_KEY_V: {
            static const char *const modes[] = {"Text only", "Vectors / NEON", "Vectors / QPU"};
            cz_ui_set_tick(0);
            timer = 0;
            int choice = cz_ui_menu("Search mode",modes,3,backend);
            if (choice >= 0) backend = choice;
            break;
        }
        case CZ_KEY_Y: {
            if (!cz_map_tokyo()) {
                cz_ui_toast("Saved places need a city map",1500);
                break;
            }
            cz_ui_set_tick(0);
            timer = 0;
            cz_map_point_t pin;
            if (cz_map_saved(false,nav.pinned,nav.pinned ? nav.pin : nav.center,&pin)) {
                destination(pin);
                overview();
            }
            break;
        }
        case CZ_KEY_S: {
            cz_map_point_t pin;
            cz_ui_set_tick(0);
            timer = 0;
            if (cz_map_choose(nav.position,&pin,backend)) {
                destination(pin);
                overview();
            }
            break;
        }
        case CZ_KEY_P:
            if (!routing || !nav.pinned || path_count<2 || !cz_map_live(&nav) || nav.muted)
                cz_ui_toast("Choose a walk with a live fix",1600);
            else if (!cz_map_trip(path,path_count,CZ_ARRAY_SIZE(nav.trail)))
                cz_ui_toast("Walk too long or too short",1600);
            else {
                trip_target=nav.pin;
                cz_map_reset(&nav);
                nav.mpp=2;
                destination(trip_target);
                paused=false;
            }
            break;
        case CZ_KEY_L:
            cz_ui_set_tick(0);
            timer = 0;
            if (cz_map_inspect(path,routing && nav.pinned ? path_count : 0,distance_m,
                               nav.position,nav.pin,&nav.center)) {
                nav.follow = false;
                nav.mpp = 1;
            }
            break;
        case CZ_KEY_U: heading = !heading; break;
        case CZ_KEY_D:
            if (!cz_map_has_graph()) cz_ui_toast("Tokyo graph required",1500);
            else if (!nav.pinned) destination(nav.center);
            else {
                routing = !routing;
                route_to_pin();
            }
            break;
        case CZ_KEY_4:
            if (cz_map_tokyo()) cz_map_toggle_roads();
            break;
        case CZ_KEY_Q:
            if (cz_map_tokyo()) cz_map_projection(true);
            else cz_ui_toast("Install a city map first",1500);
            break;
        case CZ_KEY_3:
            if (available) {
#ifdef CZ_MAP_SD_TRIAL
                cpu_only = false;
#else
                cpu_only = buildings && cz_map_has_gl();
#endif
                buildings = !buildings || cpu_only;
            }
            break;
        case CZ_KEY_H: guide = true; break;
        case CZ_KEY_R:
            cz_map_trip_clear();
            cz_map_reset(&nav);
            routing = paused = false;
            break;
        case CZ_KEY_N: paused = true; step(1); break;
        case CZ_KEY_T: rate = rate == 1 ? 8 : rate == 8 ? 32 : 1; break;
        case CZ_KEY_SPACE: paused = !paused; break;
        case CZ_KEY_G: cz_map_signal(&nav); route_to_pin(); break;
        case CZ_KEY_W:
            if (nav.pinned) nav.pinned = routing = false;
            else destination(nav.center);
            break;
        case CZ_KEY_ENTER: nav.follow = true; nav.center = nav.position; break;
        case CZ_KEY_I: if (nav.mpp > 1) nav.mpp /= 2; break;
        case CZ_KEY_O: if (nav.mpp < 8) nav.mpp *= 2; break;
        case CZ_KEY_LEFT: case CZ_KEY_RIGHT: case CZ_KEY_UP: case CZ_KEY_DOWN:
            nav.follow = false;
            nav.center = cz_map_pan(((key == CZ_KEY_RIGHT)-(key == CZ_KEY_LEFT))*32,
                                    ((key == CZ_KEY_UP)-(key == CZ_KEY_DOWN))*24);
            int ew = cz_map_tokyo() ? 700 : 1600;
            int ns = cz_map_tokyo() ? 530 : 1200;
#ifdef CZ_MAP_SD_TRIAL
            nav.center.east = CZ_CLAMP(nav.center.east,-ew,available?3100:ew);
#else
            nav.center.east = CZ_CLAMP(nav.center.east,-ew,ew);
#endif
            nav.center.north = CZ_CLAMP(nav.center.north,-ns,ns);
            break;
        }
    }
    cz_ui_set_tick(0);
    cz_map_trip_clear();
    cz_map_region_reset();
#ifdef CZ_MAP_SD_TRIAL
    if(receiving){cap_gnss_close();receiving=false;}
#endif
    cz_map_close_city();
#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
    map_profile_busy = false;
#endif
}

CZ_APP(maps, .title = "Maps", .main = maps_main, .glyph = 'M',
       .color = TEAL, .order = 31);
