#include "map_profile.h"
#include <cz/ui.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nav.h"
#include "tokyo.h"
#include "view.h"
#include "routing.h"
#include "jp_nav.h"
#include "detour.h"
#include "steps.h"
#include "saved.h"
#include "replay.h"
#include "places.h"
#include "regions.h"
#include "cap_gnss.h"
#include "follow_route.h"
static cz_walk_follow_t walker;
static bool receiving, replaying;
static unsigned fix_state;

#define INK CZ_RGB(18,42,62)
#define MINT CZ_RGB(89,235,194)
#define BLUE CZ_RGB(35,86,211)
#define TEAL CZ_RGB(0,135,116)
#define CORAL CZ_RGB(218,59,60)
#define SMALL (&cz_font_6x8)
#define BODY (&cz_font_8x16)

static cz_map_nav_t nav;
static bool buildings, available;

static bool heading, routing, hud = true;
static char pin_name[CZ_MAP_NAME_BYTES];
static int bearing, course, path_count, distance_m;

/* Bearing at the top edge of the display, clockwise from north. */
static int orientation(void)
{
    return heading ? course : bearing;
}
static cz_map_point_t path[CZ_MAP_WALK_POINTS], trip_target;
static bool fixed_start;

static int px(cz_map_point_t p) { return cz_map_pixel(p.east,p.north).x; }
static int py(cz_map_point_t p) { return cz_map_pixel(p.east,p.north).y; }

static bool live_position(void);
static bool national_view(void);
static const cz_jp_cell_t *navigation_cell(void)
{
    if (!national_view()) return NULL;
    const cz_map_grid_t *g=cz_map_grid(cz_map_pack_active());
    return g ? cz_jp_load(g->lat_e7,g->lon_e7) : NULL;
}

static const cz_jp_cell_t *nearby_places(void)
{
    const cz_map_grid_t *g=cz_map_grid(cz_map_pack_active());
    return g ? cz_jp_first(g->lat_e7,g->lon_e7) : NULL;
}

static bool indirect_walk(void)
{
    double direct=hypot(nav.pin.east-nav.position.east,nav.pin.north-nav.position.north);
    return distance_m>2.5*direct+50;
}

static bool can_walk(void)
{
    if (!national_view()) return cz_map_has_graph();
    const cz_jp_cell_t *cell=navigation_cell();
    return cell && cell->nedges;
}

static void route_to_pin(void)
{
    path_count = 0;
    if (!routing || !nav.pinned || (receiving && fix_state!=CAP_INSIDE)) return;
    if (cz_map_trip_active() && nav.pin.east==trip_target.east && nav.pin.north==trip_target.north) {
        path_count=cz_map_remaining(nav.second,nav.position,path,CZ_ARRAY_SIZE(path),&distance_m);
        return;
    }
    if (national_view()) {
        const cz_map_grid_t *g=cz_map_grid(cz_map_pack_active());
        if (!g) return;
        /* The small graph clips dense neighborhoods. Switch to global
         * indices before either endpoint can fall outside that window. */
        if (fabs((double)nav.pin.east)>2000 || fabs((double)nav.pin.north)>2000 ||
            fabs((double)nav.position.east)>2000 || fabs((double)nav.position.north)>2000) {
            if (hypot(nav.position.east-nav.pin.east,nav.position.north-nav.pin.north)>20000)
                cz_ui_toast("Searching walking route...",1000);
            path_count=cz_jp_long(g->lat_e7,g->lon_e7,nav.position,nav.pin,
                                  path,CZ_ARRAY_SIZE(path),&distance_m);
            return;
        }
        const cz_jp_cell_t *cell=cz_jp_corridor(g->lat_e7,g->lon_e7,nav.position,nav.pin);
        if (!cell) return;
        path_count=walk_with_detour(cell,g->lat_e7,g->lon_e7,nav.position,nav.pin,
                                    path,CZ_ARRAY_SIZE(path),&distance_m);
        return;
    }
    path_count = cz_map_path(nav.position,nav.pin,path,CZ_ARRAY_SIZE(path),&distance_m);
}

static void forget_away(void);

static void destination(cz_map_point_t pin)
{
    forget_away();
    nav.pin = pin;
    nav.pinned = true;
    routing = can_walk();
    route_to_pin();
    walker=(cz_walk_follow_t){0};
    if (receiving && live_position() && routing)
        cz_walk_begin(&walker,nav.position,nav.pin,nav.gnss.last_ms);
}

static cz_map_point_t local_center(cz_map_point_t p);

/* Fit the selected walk, including both off-network endpoints. Keep
 * room above the pin and below the route for the scale and attribution. */
static void overview(void)
{
    if (receiving && !live_position()) { nav.follow=false; nav.center=nav.pin; nav.mpp=1; return; }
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
    i64 width = (i64)(right-left)*c + (i64)(top-bottom)*s;
    i64 height = (i64)(right-left)*s + (i64)(top-bottom)*c;
    /* Reserve space even if HUD is off, so Tab can restore the pane
     * without covering either endpoint. Shift only as far as needed. */
    while (nav.mpp < 2000 && (width > (CZ_MAP_PANE_X-24)*16384LL*nav.mpp ||
                            height > 84LL*16384*nav.mpp))
        nav.mpp = nav.mpp==128 ? 250 : nav.mpp*2;
    if (nav.mpp>8) return;
    int shift=width/(2*16384*nav.mpp) - (CZ_MAP_PANE_X-12-160);
    if (shift>0) {
        int metres=CZ_MIN(shift,(320-CZ_MAP_PANE_X)/2)*nav.mpp;
        nav.center.east+=metres*cz_map_view.cosine/16384;
        nav.center.north-=metres*cz_map_view.sine/16384;
        nav.center=local_center(nav.center);
    }
}

static bool browsing(void)
{
    return cz_map_pack_active()>=0 && !cz_map_tokyo();
}

static bool live_position(void)
{
    return receiving ? fix_state==CAP_INSIDE : !browsing() && cz_map_live(&nav);
}

#include "guidance.inc"

static void reset_view(void)
{
    guidance_reset();
    walker=(cz_walk_follow_t){0};
    fixed_start=false;
    pin_name[0]=0;
    cz_map_trip_clear();
    cz_map_reset(&nav);
    if (cz_map_pack_active()>=0) nav.mpp=2;
    if (browsing() || receiving) {
        nav.gnss=(cz_map_gnss_t){0};
        nav.trail[0].received=false;
        nav.center=nav.position=(cz_map_point_t){0,0};
        const cz_map_grid_t *g=cz_map_grid(cz_map_pack_active());
        if (g && (g->west>0 || g->east<0 || g->south>0 || g->north<0))
            nav.center=nav.position=(cz_map_point_t){(g->west+g->east)/2,(g->south+g->north)/2};
    }
    heading=routing=false;
    bearing=course=path_count=0;
}

static void stop_receiver(void)
{
    cz_map_japan_ahead(0,0);
    cap_gnss_close();
    guidance_reset();
    receiving=false;
    if (cap_power_error()) cz_ui_toast("Cap restore failed",1500);
    fix_state=CAP_OFF;
    nav.gnss=(cz_map_gnss_t){0};
    nav.follow=false;
    walker=(cz_walk_follow_t){0};
    routing=false;
    path_count=0;
}

static bool atlas_point(cz_map_point_t point, int *lat, int *lon);

/* Look for the first exit, not the cell containing the final destination.
 * Aim just across the edge so the incoming view is the first to be decoded. */
static bool ahead_edge(const cz_map_grid_t *g, cz_map_point_t p,
                       double dx, double dy, double *left)
{
    double len=hypot(dx,dy);
    if (!len) return false;
    double f=1;
    if (p.east+dx>g->east) f=(g->east-p.east)/dx;
    if (p.east+dx<g->west) f=(g->west-p.east)/dx;
    if (p.north+dy>g->north) f=CZ_MIN(f,(g->north-p.north)/dy);
    if (p.north+dy<g->south) f=CZ_MIN(f,(g->south-p.north)/dy);
    if (len*f>*left) return true;
    *left-=len;
    if (f>=1) return false;
    double t=CZ_MIN(1.,f+4/len);
    cz_map_point_t entry={p.east+(int)round(t*dx),p.north+(int)round(t*dy)};
    int lat,lon;
    if (atlas_point(entry,&lat,&lon)) cz_map_japan_ahead(lat,lon);
    return true;
}

static void follow_ahead(cz_map_point_t previous, bool continuous)
{
    if (!receiving || !national_view()) return;
    if (!nav.follow || !nav.gnss.valid || nav.gnss.hdop10>50) {
        cz_map_japan_ahead(0,0);
        return;
    }
    const cz_map_grid_t *g=cz_map_grid(cz_map_pack_active());
    if (!g) return;
    cz_map_point_t p=nav.position;
    bool walk=routing && nav.pinned && path_count>0;
    double left=walk ? 512 : 180;
    if (p.east-g->west>left && g->east-p.east>left &&
        p.north-g->south>left && g->north-p.north>left) return;
    if (walk) {
        for (int i=0;i<path_count;i++) {
            if (ahead_edge(g,p,path[i].east-p.east,path[i].north-p.north,&left)) return;
            p=path[i];
        }
        return;
    }
    double dx,dy;
    if (nav.gnss.course_valid && nav.gnss.speed_dkph>=10) {
        double rad=nav.gnss.course_deg*(3.141592653589793/180);
        dx=sin(rad);
        dy=cos(rad);
    } else if (continuous && !nav.gnss.course_valid) {
        dx=p.east-previous.east;
        dy=p.north-previous.north;
        double len=hypot(dx,dy);
        if (len<2) return;
        dx/=len;
        dy/=len;
    } else return;
    ahead_edge(g,p,dx*left,dy*left,&left);
}

/* The receiver and simulated journeys share the entire navigation update. */
static bool apply_fix(unsigned state, cz_map_gnss_t fix, cz_map_point_t pos)
{
    int current=cz_map_pack_active();
    bool continuous=state==CAP_INSIDE && fix_state==CAP_INSIDE && nav.gnss.valid &&
                    nav.gnss.hdop10<=50 && fix.last_ms>nav.gnss.last_ms &&
                    fix.last_ms-nav.gnss.last_ms<3000;
    if (state==CAP_NO_DEVICE) {
        stop_receiver();
        cz_ui_toast("No GNSS reports / GPS off",1800);
        return true;
    }
    if (state==CAP_OUTSIDE && nav.follow && national_view() && fix.hdop10<=50 &&
        cz_map_japan_follow(fix.lat_e7,fix.lon_e7,&pos,nav.pinned?&nav.pin:NULL,path,path_count)) {
        state=CAP_INSIDE;
        if (routing && nav.pinned && walker.active) {
            walker.pin=nav.pin;
            walker.joined=true; /* The old start is in a different grid. */
        }
    }
    if (state==CAP_OUTSIDE && nav.follow && !nav.pinned && fix.hdop10<=50) {
        for (int i=0; i<cz_map_pack_count(); ++i) {
            if (i==current || !cz_map_grid_project(cz_map_grid(i),fix.lat_e7,fix.lon_e7,&pos)) continue;
            if (!cz_map_switch_pack(i)) continue;
            reset_view();
            available=buildings=true;
            state=CAP_INSIDE;
            break;
        }
    }
    if (state==CAP_OUTSIDE && nav.follow && !nav.pinned && fix.hdop10<=50 &&
        cz_map_japan_open(fix.lat_e7,fix.lon_e7,&pos)) {
        reset_view();
        available=buildings=true;
        state=CAP_INSIDE;
    }
    bool changed=state!=fix_state || (cz_map_region_active() &&
        (nav.gnss.lat_e7!=fix.lat_e7 || nav.gnss.lon_e7!=fix.lon_e7)) || nav.gnss.sats!=fix.sats ||
        nav.gnss.speed_dkph!=fix.speed_dkph || ((fix.speed_dkph>=10 || nav.gnss.speed_dkph>=10) &&
        nav.gnss.course_deg!=fix.course_deg) ||
        nav.gnss.course_valid!=fix.course_valid || nav.gnss.hdop10!=fix.hdop10 ||
        (nav.gnss.hdop10<=25)!=(fix.hdop10<=25) || (nav.gnss.hdop10>50)!=(fix.hdop10>50);
    nav.gnss=fix;
    fix_state=state;
    if (state==CAP_INSIDE) {
        cz_map_point_t previous=nav.position;
        bool moved=pos.east!=nav.position.east || pos.north!=nav.position.north;
        nav.position=pos;
        if (nav.follow) nav.center=pos;
        if (routing && nav.pinned &&
            cz_walk_update(&walker,pos,nav.pin,path,&path_count,&distance_m,&fix)) {
            route_to_pin();
            changed=true;
        }
        follow_ahead(previous,continuous);
        return changed || moved;
    }
    cz_map_japan_ahead(0,0);
    cz_walk_lost(&walker);
    return changed;
}

static bool read_fix(void)
{
    const cz_map_grid_t *grid=cz_map_grid(cz_map_pack_active());
    cz_map_point_t pos=nav.position;
    cz_map_gnss_t fix;
    unsigned state=cap_gnss_read(&fix,&pos,grid ? grid : &cap_tokyo_grid);
    return apply_fix(state,fix,pos);
}

static void step(unsigned seconds)
{
    cz_map_advance(&nav,seconds);
    if (!nav.muted && live_position()) route_to_pin();
}

static void segment(cz_map_point_t a, cz_map_point_t b, int width, cz_color_t color)
{
    int x=px(a),y=py(a),u=px(b),v=py(b);
    if ((x < -width && u < -width) || (y < -width && v < -width) ||
        (x > 320+width && u > 320+width) || (y > 170+width && v > 170+width)) return;
    cz_gfx_line_w(x,y,u,v,width,color);
}

static cz_map_point_t local_center(cz_map_point_t p)
{
    const cz_map_grid_t *g=cz_map_grid(cz_map_pack_active());
    int ew=cz_map_tokyo()?700:1600, ns=cz_map_tokyo()?530:1200;
    return (cz_map_point_t){CZ_CLAMP(p.east,g?g->west:-ew,g?g->east:ew),
                            CZ_CLAMP(p.north,g?g->south:-ns,g?g->north:ns)};
}

static bool outside_pack(void)
{
    cz_map_point_t p=local_center(nav.center);
    return p.east!=nav.center.east || p.north!=nav.center.north;
}

/* A national lookup changes the local coordinate origin. Never reuse a
 * route, pin or GNSS point in the new coordinates. */
static bool japan_at(int lat, int lon, int scale)
{
    cz_map_point_t pos;
    if (!cz_map_japan_open(lat,lon,&pos)) return false;
    reset_view();
    available=true;
    nav.center=nav.position=pos;
    nav.follow=false;
    nav.mpp=scale;
    if (receiving) {
        fix_state=CAP_NO_FIX;
        if (!replaying) read_fix();
    }
    return true;
}

/* Invert the tangent plane used by cz_map_wide_draw, including the
 * fixed scales of legacy packs. Never extrapolate Zone IX across Japan. */
static bool atlas_point(cz_map_point_t point, int *lat, int *lon)
{
    const cz_map_grid_t *g=cz_map_grid(cz_map_pack_active());
    if (!g && cz_map_tokyo()) g=&cap_tokyo_grid;
    if (!g) return false;
    int dx=g->dx ? g->dx : (int)round(111320*cos(g->lat_e7*(3.141592653589793/1800000000.0)));
    int dy=g->dy ? g->dy : 110940;
    if (dx<10000 || dy<10000) return false;
    double y=g->lat_e7+point.north*1e7/dy;
    double x=g->lon_e7+point.east*1e7/dx;
    if (y<190000000 || y>470000000 || x<1200000000 || x>1550000000) return false;
    if (g->zone==9 && fabs((double)point.east)<=20000 && fabs((double)point.north)<=20000) {
        cz_map_grid_t local=*g;
        local.west=local.east=local.south=local.north=0;
        for (int i=0;i<3;i++) {
            cz_map_point_t actual;
            if (!cz_map_grid_project(&local,(int)round(y),(int)round(x),&actual)) return false;
            x+=(point.east-actual.east)*1e7/dx;
            y+=(point.north-actual.north)*1e7/dy;
        }
    }
    *lat=(int)round(y);
    *lon=(int)round(x);
    return true;
}

static bool atlas_center(int *lat, int *lon)
{
    return atlas_point(nav.center,lat,lon);
}

/* The national slot is outside the list of installed local packs. */
static bool national_view(void)
{
    return cz_map_pack_active()>=cz_map_pack_count();
}

#include "session.inc"

static void japan_bookmarks(cz_map_point_t save)
{
    cz_map_bookmark_t geo={0}, target;
    char label[sizeof pin_name];
    snprintf(label,sizeof label,"%s",pin_name);
    /* Outside Japan we can still open the list and jump back. */
    atlas_point(save,&geo.lat_e7,&geo.lon_e7);
    if (!cz_map_saved_japan(nav.pinned,geo,&target,label,sizeof label)) return;
    japan_target(target,label);
}

static void japan_target(cz_map_bookmark_t target,const char *label)
{
    if (national_view() && ((fixed_start && !receiving) || (receiving && live_position()))) {
        const cz_map_grid_t *g=cz_map_grid(cz_map_pack_active());
        if (g) {
            double dx=111320*cos(g->lat_e7*(3.141592653589793/1800000000.0));
            cz_map_point_t pin={(int)round((target.lon_e7-g->lon_e7)*dx/1e7),
                                (int)round((target.lat_e7-g->lat_e7)*.011094)};
            if (fabs((double)pin.east)<=CZ_JP_ROUTE_EXTENT && fabs((double)pin.north)<=CZ_JP_ROUTE_EXTENT) {
                snprintf(pin_name,sizeof pin_name,"%s",label);
                destination(pin);
                overview();
                return;
            }
        }
    }
    int scale=nav.mpp>8 ? 2 : nav.mpp;
    int angle=bearing;
    if (!japan_at(target.lat_e7,target.lon_e7,scale)) {
        cz_ui_toast("No data here",1300);
        return;
    }
    bearing=angle;
    snprintf(pin_name,sizeof pin_name,"%s",label);
    destination(nav.center);
}

/* Keep a planned route in the new tangent plane while inspecting a
 * distant bend. Never move a live GNSS fix with a manual pan. */
static bool inspect_walk(int lat,int lon,int scale)
{
    if (receiving || !national_view() || !routing || path_count<1) return false;
    const cz_map_grid_t *g=cz_map_grid(cz_map_pack_active());
    if (!g || fabs((double)nav.center.east)>CZ_JP_ROUTE_EXTENT || fabs((double)nav.center.north)>CZ_JP_ROUTE_EXTENT)
        return false;
    double dx=111320*cos(g->lat_e7*(3.141592653589793/1800000000.0));
    int old_lat=g->lat_e7, old_lon=g->lon_e7;
    cz_map_point_t center;
    if (!cz_map_japan_open(lat,lon,&center)) return false;
    g=cz_map_grid(cz_map_pack_active());
    double next=111320*cos(g->lat_e7*(3.141592653589793/1800000000.0));
    double east=(old_lon-g->lon_e7)*next/1e7, north=(old_lat-g->lat_e7)*.011094;
    for (int i=-2;i<path_count;i++) {
        cz_map_point_t *point=i==-2?&nav.position:i==-1?&nav.pin:&path[i];
        point->east=(int)round(point->east*next/dx+east);
        point->north=(int)round(point->north+north);
    }
    nav.center=center;
    nav.mpp=scale;
    return true;
}

static bool japan_pan(int scale)
{
    int lat,lon;
    if (!atlas_center(&lat,&lon)) return false;
    if (nav.pinned && inspect_walk(lat,lon,scale)) return true;
    map_session held={0};
    if (nav.pinned && !capture_view(&held)) return false;
    int angle=bearing, start_lat=0,start_lon=0;
    bool keep=fixed_start && !receiving && national_view() &&
              atlas_point(nav.position,&start_lat,&start_lon);
    if (!japan_at(lat,lon,scale)) return false;
    if (keep) {
        const cz_map_grid_t *g=cz_map_grid(cz_map_pack_active());
        if (g) {
            double dx=111320*cos(g->lat_e7*(3.141592653589793/1800000000.0));
            cz_map_point_t start={(int)round((start_lon-g->lon_e7)*dx/1e7),
                                  (int)round((start_lat-g->lat_e7)*.011094)};
            if (fabs((double)start.east)<=CZ_JP_ROUTE_EXTENT && fabs((double)start.north)<=CZ_JP_ROUTE_EXTENT) {
                nav.position=start;
                fixed_start=true;
            } else cz_ui_toast("Start reset: outside walk range",1600);
        }
    }
    bearing=angle;
    retain_pin(held.flags?&held:&away);
    return true;
}

static void zoom_step(int direction)
{

    for (int i=0;i<(int)CZ_ARRAY_SIZE(scales);i++) {
        if (scales[i]!=nav.mpp) continue;
        int next=i+direction;
        if (next<0 || next>=(int)CZ_ARRAY_SIZE(scales)) return;
        if (scales[next]==8 && direction<0 && outside_pack()) {
            if (japan_pan(8)) return;
            cz_ui_toast("No detail here. Enter to return",1300);
            return;
        }
        nav.mpp=scales[next];
        return;
    }
}

static void badge(int x, int y, const char *text, cz_color_t fg);

static void draw_map(void)
{
    cz_rect_t old, area = {0,CZ_MAP_TOP,320,CZ_MAP_BOTTOM};
    cz_gfx_get_clip(&old);
    cz_gfx_set_clip(&area);
    cz_map_point_t marker=guidance_marker();
    cz_map_camera(nav.follow && receiving && live_position()?marker:nav.center,nav.mpp,orientation());
    if (nav.mpp>8) {
        if (!cz_map_wide_draw(hud && nav.pinned && pin_name[0]) && hud) badge(4,34,"No atlas",CZ_ORANGE);
    } else if (cz_map_tokyo() || browsing()) cz_map_city(buildings);
    else {
        cz_gfx_fill_rect(0,CZ_MAP_TOP,320,CZ_MAP_HEIGHT,INK);
        badge(137,67,"No Data",CZ_WHITE);
        badge(40,94,"A: Maps   M: Atlas   K: Tools   Esc: Exit",MINT);
        cz_gfx_set_clip(&old);
        return;
    }
    if (nav.mpp<=8 && !receiving && !browsing() && !routing && !cz_map_trip_active())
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
    if (browsing() && !receiving) {
        cz_gfx_circle(px(nav.position),py(nav.position),5,INK,true);
        cz_gfx_circle(px(nav.position),py(nav.position),3,MINT,true);
    }
    if ((!receiving && !browsing()) || (receiving && fix_state==CAP_INSIDE)) {
    int x = px(marker), y = py(marker);
    bool live = live_position();
    cz_color_t color = live ? BLUE : CORAL;
    if (live && guidance_moving()) {
        double angle = (course - orientation()) * (3.141592653589793 / 180);
        int dx = (int)round(13*sin(angle)), dy = (int)round(-13*cos(angle));
        cz_gfx_line_w(x,y,x+dx,y+dy,6,CZ_WHITE);
        cz_gfx_line_w(x,y,x+dx,y+dy,3,INK);
    }
    cz_gfx_circle(x,y,9,INK,true);
    cz_gfx_circle(x,y,8,CZ_WHITE,true);
    cz_gfx_circle(x,y,6,color,true);
    cz_gfx_circle(x,y,2,CZ_WHITE,true);
    }
    if (!nav.follow) {
        cz_gfx_hline(151,CZ_MAP_CY,19,INK);
        cz_gfx_vline(160,CZ_MAP_CY-9,19,INK);
        cz_gfx_circle(160,CZ_MAP_CY,4,CZ_WHITE,false);
    }
    if (nav.mpp<=8 && (cz_map_tokyo() || browsing())) {
        const char *credit = buildings && cz_map_has_buildings() ?
            "(c) OpenStreetMap contributors + PLATEAU" : "(c) OpenStreetMap contributors";
        cz_gfx_text_right(319,162,credit,&cz_font_5x7,CZ_WHITE,INK);
    }
    cz_gfx_set_clip(&old);
}

static void badge(int x, int y, const char *text, cz_color_t fg)
{
    cz_gfx_round_rect(x,y,cz_gfx_text_width(text,SMALL)+10,14,4,INK,true);
    cz_gfx_text(x+5,y+3,text,SMALL,fg,INK);
}

static void pin_pane(void)
{
    if (!hud || !nav.pinned || !pin_name[0]) return;
    const char *origin=receiving ? (live_position() ? "GPS" : NULL) :
                       browsing() ? "Start" : live_position() ? "SIM" : NULL;
    if (national_view() && origin) origin="Direct";
    cz_map_pin_detail(pin_name,nav.pin,nav.position,origin);
}

static void gps_label(char *buf, size_t size)
{
    if (!receiving) snprintf(buf,size,"GPS OFF");
    else if (!live_position())
        snprintf(buf,size,"%s  %s",replaying?"LOG":"GPS",fix_state==CAP_OUTSIDE ? "OUTSIDE" :
                 fix_state==CAP_LOST ? "FIX LOST" : "NO FIX");
    else if (nav.gnss.hdop10>50)
        snprintf(buf,size,"%s  LOW ACCURACY",replaying?"LOG":"GPS");
    else
        guidance_gps(buf,size);
}

static void draw(unsigned rate, bool paused)
{
    draw_map();

    if (away.flags && !nav.pinned) badge(4,48,"Off map: K to return",CZ_ORANGE);
    if (!hud || (!cz_map_tokyo() && !browsing())) return;
    char buf[60];
    bool live = live_position();
    if (receiving)
        gps_label(buf,sizeof buf);
    else if (browsing())
        snprintf(buf,sizeof buf,"PLAN");
    else if (!live || nav.muted)
        snprintf(buf,sizeof buf,"SIM  %s",live ? "SIGNAL OFF" : "FIX LOST");
    else
        snprintf(buf,sizeof buf,"SIM  %s  %ux  %d km/h",
                 nav.second==nav.end ? "END" : paused ? "PAUSE" : "PLAY",
                 rate,(nav.gnss.speed_dkph+5)/10);
    badge(4,16,buf,(receiving && (!live || nav.gnss.hdop10>50)) || nav.muted ? CZ_ORANGE : MINT);

    /* North stays at the rim in map coordinates. */
    if (heading || bearing) {
        snprintf(buf,sizeof buf,heading ? "UP %03d" : "%03d",orientation());
        badge(286-10-cz_gfx_text_width(buf,SMALL),20,buf,MINT);
    }
    cz_gfx_circle(303,27,12,INK,true);
    cz_gfx_text(300,24,"N",SMALL,CZ_WHITE,INK);
    cz_gfx_circle(303-10*cz_map_view.sine/16384,27-10*cz_map_view.cosine/16384,2,CORAL,true);

    if (nav.mpp>=250) snprintf(buf,sizeof buf,"%d km",nav.mpp/25);
    else snprintf(buf,sizeof buf,"%d m",10*cz_map_mpp4(nav.mpp));
    cz_gfx_round_rect(4,148,56,19,4,INK,true);
    cz_gfx_text(32-cz_gfx_text_width(buf,SMALL)/2,150,buf,SMALL,CZ_WHITE,INK);
    cz_gfx_hline(12,162,40,MINT);
    cz_gfx_vline(12,159,4,MINT);
    cz_gfx_vline(51,159,4,MINT);
    badge(66,153,"H Help",CZ_WHITE);

    pin_pane();
    if (nav.mpp>8 && outside_pack() && !(national_view() && nav.pinned)) {
        int lat,lon;
        if (!atlas_center(&lat,&lon) || !cz_map_japan_contains(lat,lon))
            badge(4,131,"No detail  Enter: return",CZ_ORANGE);
        return;
    }
    if (!nav.pinned || (receiving && !live) || (!routing && pin_name[0])) return;
    if (routing && path_count>0 && live && !nav.muted) {
        guidance_label(buf,sizeof buf);
    } else if (routing && path_count==1)
        snprintf(buf,sizeof buf,"Same walk node");
    else if (routing && path_count>0 && national_view()) {
        cz_map_point_t end=path[path_count-1];
        int gaps=(int)round(hypot(nav.position.east-path[0].east,nav.position.north-path[0].north))+
                 (int)round(hypot(nav.pin.east-end.east,nav.pin.north-end.north));
        snprintf(buf,sizeof buf,"%s %d m  Gaps %d m",indirect_walk()?"Detour":"Path",distance_m,gaps);
    } else if (routing && path_count>0)
        snprintf(buf,sizeof buf,"Walk %d m",distance_m);
    else if (routing)
        snprintf(buf,sizeof buf,"%s",path_count==-CZ_ENOSPC?"Walk limit":path_count==-CZ_ENOMEM?"Low memory":"No path");
    else
        snprintf(buf,sizeof buf,"Pin %d m",(int)round(hypot(nav.pin.east-nav.position.east,
                                                        nav.pin.north-nav.position.north)));
    badge(4,131,buf,MINT);
}

#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
/* Recreate the same three viewpoints as mapbench, with the navigation UI. */
void map_profile_draw(bool boxes, unsigned k)
{
    bearing = 0;
    if (k >= 200) {
        /* Same station, isolate zoom from rotation in two 48-view legs. */
        unsigned i = k - 200;
        nav.center = (cz_map_point_t){185, -48};
        nav.mpp = i < 48 ? 1 << (i % 4) : 2;
        nav.follow = false;
        heading = i >= 48;
        course = nav.gnss.course_deg = heading ? (int)((i-48)*15 % 360) : 0;
        buildings = boxes;
        routing = false;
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
        buildings=boxes;routing=false;
        draw(8,true);
        return;
    }
    buildings = boxes;
    routing = false;
    heading = k != 0;
    nav.gnss.course_deg = course = k*27;
    if (!cz_map_route_count) return;
    nav.center = nav.position = cz_map_route[k*(cz_map_route_count-1)/4];
    nav.mpp = 4-k;
    nav.trail[0].point = nav.position;
    draw(8, true);
}
void map_profile_reset(void) { cz_map_reset(&nav); }
#endif

static const char *power_label(void)
{
    switch (cap_ext_state()) {
    case CAP_EXT_ON:  return "G  5V Ext ON";
    case CAP_EXT_OFF: return "G  5V Ext OFF";
    default:          return "G  5V Ext N/A";
    }
}

static void help(void)
{
    char gps[32], power[64];
    gps_label(gps,sizeof gps);
    snprintf(power,sizeof power,"%-18s%s",power_label(),
             cz_map_tokyo() || browsing() ? gps : "");
    if (cz_map_region_active()) {
        const char *rows[] = {
            "Arrows  Pan       I/O    Zoom",
            "M       Choose region",
            power,
            "Tab HUD           Enter / Esc  Return",
            cz_map_sapporo() ? "S Find    B Bookmarks    A Set start" : "S Open Sapporo",
            cz_map_sapporo() ? "W Pin     D Walk     L Steps" : "",
        };
        cz_gfx_fill_rect(0,CZ_UI_APP_Y,320,CZ_UI_APP_H,INK);
        cz_gfx_text(8,14,"REGION CONTROLS",BODY,MINT,INK);
        cz_gfx_text_right(312,18,"H / Esc  Close",SMALL,MINT,INK);
        for (unsigned i=0; i<CZ_ARRAY_SIZE(rows); ++i)
            cz_gfx_text(12,42+20*i,rows[i],SMALL,CZ_WHITE,INK);
        return;
    }
    bool plan = browsing() && !receiving;
    bool sim = !receiving && !plan;
    const char *rows[] = {
        "Arrows  Pan        Enter  Follow",
        "I/O     Zoom to atlas  Q/E Rotate 15",
        "0       North up   U      Course up",
        "3       Buildings  Tab    HUD",
        national_view() ? "S       Find nearby (name or type)" :
                          "S       Find       V      Search mode",
        national_view() ? "W Pin/clear  B Japan bookmarks  Y Local" :
                          "W       Pin/clear  B      Bookmarks",
        "D       Walk/line  L      Steps",
        "A Packs  M Regions  K Tools/search  J Voice",
        sim ? "Space   Play/pause  T Speed  N Step" :
        plan ? "R       Start at map centre" : "Enter   Return to GPS position",
        sim ? "R Reset    P Simulate walk" :
        plan && national_view() ? "R Start, zoom out, pan, W to walk" : "",
        power,
    };
    cz_gfx_fill_rect(0,CZ_UI_APP_Y,320,CZ_UI_APP_H,INK);
    cz_gfx_text(8,14,"MAP CONTROLS",BODY,MINT,INK);
    cz_gfx_text_right(312,18,"H / Esc  Close",SMALL,MINT,INK);
    for (unsigned i=0; i<CZ_ARRAY_SIZE(rows); ++i)
        cz_gfx_text(16,34+12*i,rows[i],SMALL,CZ_WHITE,INK);
}

/* Coordinates are city shortcuts, not the storage keys used for bookmarks. */
static const struct { const char *name; int lat,lon; } cities[]={
    {"Tokyo",356812000,1397671000}, {"Sapporo",430687000,1413508000},
    {"Sendai",382604000,1408824000}, {"Yokohama",354660000,1396220000},
    {"Nagoya",351704000,1368816000}, {"Kyoto",349856000,1357588000},
    {"Osaka",347026000,1354959000}, {"Hiroshima",343975000,1324755000},
    {"Takamatsu",343508000,1340466000}, {"Fukuoka",335900000,1304207000},
    {"Naha",262126000,1276810000}
};

static const char *map_label(int i, bool menu)
{
    const char *id=cz_map_pack_name(i);
    if (!id) return cz_map_tokyo() ? "Tokyo" : "Maps";
    if (!strcmp(id,"tokyo")) return "Tokyo";
    if (!strcmp(id,"tokyo-local")) return menu ? "Tokyo (local)" : "Tokyo";
    if (!strcmp(id,"sapporo")) return "Sapporo";
    const cz_map_grid_t *g=cz_map_grid(i);
    if (g && !g->zone) {
        for (unsigned k=0;k<CZ_ARRAY_SIZE(cities);k++)
            if (cities[k].lat/250000==g->lat_e7/250000 &&
                cities[k].lon/250000==g->lon_e7/250000)
                return menu && k==0 ? "Tokyo Station" :
                       menu && k==1 ? "Sapporo Station" : cities[k].name;
        if (!strncmp(id,"jp-",3)) return cz_map_japan_area();
    }
    return id;
}

static bool choose_japan(void)
{
    const char *names[CZ_ARRAY_SIZE(cities)+1];
    for (unsigned k=0;k<CZ_ARRAY_SIZE(cities);k++) names[k]=cities[k].name;
    names[CZ_ARRAY_SIZE(cities)]="Latitude / longitude";
    int i=cz_ui_menu("Japan",names,CZ_ARRAY_SIZE(names),0);
    if (i<0) return false;
    int lat,lon;
    if ((unsigned)i<CZ_ARRAY_SIZE(cities)) {
        lat=cities[i].lat;
        lon=cities[i].lon;
    } else {
        char buf[48]={0}, *end;
        if (cz_ui_input("Japan","Lat lon (35.6812 139.7671)",buf,sizeof buf,false)<0) return false;
        double a=strtod(buf,&end);
        if (*end!=' ' && *end!=',') goto invalid;
        double b=strtod(end+1,&end);
        if (*end || !(a>=19 && a<=47 && b>=120 && b<=155)) goto invalid;
        lat=(int)round(a*1e7);
        lon=(int)round(b*1e7);
    }
    map_session held={0};
    if (nav.pinned) capture_view(&held);
    if (japan_at(lat,lon,2)) {
        buildings=true;
        retain_pin(held.flags?&held:&away);
        return true;
    }
    cz_ui_toast("No data here",1300);
    return false;
invalid:
    cz_ui_toast("Invalid coordinates",1300);
    return false;
}

/* The OS owns the status bar and fits the title around its indicators. */
static void map_title(char *previous)
{
    char title[40];
    if (cz_map_region_active()) {
        snprintf(title,sizeof title,"Maps");
    } else {
        const char *name=nav.mpp>8 && outside_pack() && cz_map_grid(cz_map_pack_active()) ? "Japan" :
                         map_label(cz_map_pack_active(),false);
        int m=cz_map_mpp4(nav.mpp);
        char zoom[12];
        if (m<4) snprintf(zoom,sizeof zoom,"%s",m==1 ? "0.25" : "0.5");
        else snprintf(zoom,sizeof zoom,"%d",m/4);
        snprintf(title,sizeof title,"%.15s  %.4s m/px%s",name,zoom,hud ? "" :
                 replaying ? " LOG" : receiving ? " GPS" : browsing() ? "" : " SIM");
    }
    if (strcmp(previous,title)) {
        cz_ui_set_title(title);
        strcpy(previous,title);
    }
}

static void maps_main(void *arg)
{
    (void)arg;
#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
    if (map_profile_busy) return;
    map_profile_busy = true;
#endif
    available = cz_map_open_city();
    receiving=false;
    buildings=available;
    hud=true;
    char previous_title[40]={0};
    if (!available && cz_map_japan_available() &&
        japan_at(cities[0].lat,cities[0].lon,2))
        buildings=true;
    else
        reset_view();
    track=NULL;
    replaying=false;
    session_load();
    bool paused=cz_map_pack_active()>=0, guide=false;
    unsigned rate = 8;
    int backend = MAP_NEON;
    int timer = 0;
    while (!cz_ui_should_quit()) {
        int period = guide || paused || nav.second == nav.end ? 0 : rate == 1 ? 1000 : 250;
        if (receiving) period=1000;
        if (period != timer) cz_ui_set_tick(timer = period);
        map_title(previous_title);
        if (guide) help();
        else if (cz_map_region_active()) cz_map_region_draw(&nav,receiving,browsing(),hud);
        else draw(rate,paused);
        if (track && !guide) badge(4,31,replaying?"REPLAY":"REC",CZ_ORANGE);
        cz_gfx_present();
        cz_map_after_present();
        cz_ui_event_t ev;
        int type;
wait_for_input:
        do {
            type = cz_ui_get_event(&ev,-1);
        } while (type == CZ_UI_EV_KEY && !cz_ui_key_down(&ev));
        if (type == CZ_UI_EV_QUIT) break;
        if (type == CZ_UI_EV_REDRAW) previous_title[0]=0;
        if (receiving && type==CZ_UI_EV_TICK) {
            if (replaying) { track_read(); continue; }
            bool redraw=read_fix();
            if (track && receiving) { track_write(); if (!track) redraw=true; }
            else if (track) track_end();
            if (!redraw) goto wait_for_input;
            continue;
        }
        if (type == CZ_UI_EV_TICK && timer) step(rate == 1 ? 1 : rate/4);
        if (!cz_ui_key_down(&ev)) continue;
        int key = ev.key.code;
        if (!guide && !cz_map_region_active() && key==CZ_KEY_K) {
            cz_ui_set_tick(timer=0);
            tools_menu();
            paused=true;
            continue;
        }
        if (!available && !cz_map_region_active() && key!=CZ_KEY_A &&
            key!=CZ_KEY_M && key!=CZ_KEY_ESC) continue;
        if (key==CZ_KEY_G && (cz_map_tokyo() || browsing())) {
            if (ev.key.action!=CZ_KEY_PRESSED) goto wait_for_input;
            if (replaying) {track_end();continue;}
            if (track) track_end();
            int state=cap_ext_state();
            if (state==CAP_EXT_UNKNOWN) {
                cz_ui_toast("5V Ext unavailable",1200);
                continue;
            }
            if (receiving) {
                stop_receiver();
                if (cap_power_error()) continue;
            } else if (state==CAP_EXT_ON) {
                if (!cap_ext_disable()) {
                    cz_ui_toast("5V Ext busy or write failed",1400);
                    continue;
                }
            } else if (cap_gnss_open()) {
                receiving=true;
                fix_state=CAP_NO_FIX;
                /* Keep the destination and the current map while waiting for
                 * the first fix. A simulated start must not drive guidance. */
                fixed_start=false;
                cz_map_trip_clear();
                nav.gnss=(cz_map_gnss_t){0};
                nav.second=0;
                nav.muted=false;
                nav.follow=true;
                path_count=0;
                walker=(cz_walk_follow_t){0};
            } else {
                cz_ui_toast("5V Ext busy or write failed",1400);
                continue;
            }
            paused=true;
            if (!guide) cz_ui_toast(power_label(),900);
            continue;
        }
        if (guide) {
            if (key == CZ_KEY_H || key == CZ_KEY_ESC) guide = false;
            continue;
        }
        if (key==CZ_KEY_A && !cz_map_region_active()) {
            int n=cz_map_pack_count();
            bool jp=cz_map_japan_available();
            if (!n && !jp) { cz_ui_toast("No SD packs installed",1200); continue; }
            const char *names[33];
            for (int i=0;i<n;i++) names[i]=map_label(i,true);
            if (jp) names[n]="Japan...";
            cz_ui_set_tick(timer=0);
            int initial=CZ_CLAMP(cz_map_pack_active(),0,n+jp-1);
            int i=cz_ui_menu("Local maps",names,n+jp,initial);
            if (jp && i==n) {
                if (choose_japan()) paused=true;
                continue;
            }
            if (i>=0 && i!=cz_map_pack_active()) {
                map_session held={0};
                if (nav.pinned) capture_view(&held);
                if (cz_map_switch_pack(i)) {
                    available=buildings=paused=true;
                    reset_view();
                    nav.follow=false;
                    if (receiving && !replaying) read_fix();
                    retain_pin(held.flags?&held:&away);
                } else cz_ui_toast("Map unreadable",1500);
            }
            continue;
        }
        if (!cz_map_region_active() && nav.mpp>8 && outside_pack() &&
            ((browsing() && !receiving && key==CZ_KEY_R) ||
             (!national_view() && !nav.pinned && (key==CZ_KEY_W || key==CZ_KEY_D)))) {
            cz_ui_toast("Outside local map",1000);
            continue;
        }
        if (browsing() && !receiving && !cz_map_region_active() && key==CZ_KEY_R) {
            nav.position=nav.center;
            fixed_start=true;
            route_to_pin();
            cz_ui_toast("Start at map centre",900);
            continue;
        }
        if ((receiving || browsing()) &&
            (key==CZ_KEY_P || key==CZ_KEY_N || key==CZ_KEY_T || key==CZ_KEY_SPACE || key==CZ_KEY_R))
            continue;
        if (key == CZ_KEY_M ||
            (cz_map_region_active() && key != CZ_KEY_H && key != CZ_KEY_TAB &&
             key != CZ_KEY_SPACE && key != CZ_KEY_V && key != CZ_KEY_T && key != CZ_KEY_N)) {
            cz_ui_set_tick(0);
            timer = 0;
            cz_map_region_key(key,backend);
            if (key == CZ_KEY_ENTER) { nav.follow = true; nav.center = nav.position; }
            continue;
        }
        if (key == CZ_KEY_ESC) break;
        switch (key) {
        case CZ_KEY_J: guidance_voice_toggle(); break;
        case CZ_KEY_V: {
            if (national_view()) {
                cz_ui_toast("Japan uses text search",1200);
                break;
            }
            static const char *const modes[] = {"Text only", "Vectors / NEON", "Vectors / QPU"};
            cz_ui_set_tick(0);
            timer = 0;
            int choice = cz_ui_menu("Search mode",modes,3,backend);
            if (choice >= 0) backend = choice;
            break;
        }
        case CZ_KEY_B: case CZ_KEY_Y: {
            if (!cz_map_tokyo() && !browsing()) {
                cz_ui_toast("Saved places need a city map",1500);
                break;
            }
            cz_ui_set_tick(0);
            timer = 0;
            cz_map_point_t pin;
            cz_map_point_t save=nav.pinned ? nav.pin : nav.center;
            if (key==CZ_KEY_B && national_view()) {
                japan_bookmarks(save);
                break;
            }
            if (cz_map_saved_named(false,nav.pinned,save,
                                   &pin,pin_name,sizeof pin_name)) {
                destination(pin);
                nav.center=pin;
                nav.follow=false;
                if (nav.mpp>8) nav.mpp=2;
            }
            break;
        }
        case CZ_KEY_S: {
            cz_map_point_t pin;
            cz_ui_set_tick(0);
            timer = 0;
            cz_map_point_t from=live_position()?nav.position:local_center(nav.center);
            bool chosen;
            if (national_view()) {
                if (outside_pack() && !japan_pan(2)) {
                    cz_ui_toast("Open a detailed map here first",1500);
                    break;
                }
                from=live_position()?nav.position:nav.center;
                chosen=cz_jp_choose(nearby_places(),from,&pin,pin_name,sizeof pin_name);
            } else {
                chosen=cz_map_choose_named(from,&pin,backend,pin_name,sizeof pin_name);
            }
            if (chosen) {
                destination(pin);
                overview();
            }
            break;
        }
        case CZ_KEY_P:
            if (!routing || !nav.pinned || path_count<2 || !live_position() || nav.muted)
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
                nav.mpp=1;
                if (national_view() && outside_pack() && !japan_pan(1)) nav.mpp=16;
            }
            break;
        case CZ_KEY_Q: case CZ_KEY_E:
            bearing=(orientation()+(key==CZ_KEY_E ? 15 : 345))%360;
            heading=false;
            break;
        case CZ_KEY_0:
            bearing=0;
            heading=false;
            break;
        case CZ_KEY_U:
            if (!heading && !live_position()) {
                cz_ui_toast("Course up needs a fix",1000);
                break;
            }
            heading=!heading;
            bearing=0;
            break;
        case CZ_KEY_TAB: hud=!hud; break;
        case CZ_KEY_D:
            if (!can_walk()) cz_ui_toast("No walking graph in this map",1500);
            else if (!nav.pinned) destination(nav.center);
            else {
                routing = !routing;
                route_to_pin();
                if (receiving && routing && live_position())
                    cz_walk_begin(&walker,nav.position,nav.pin,nav.gnss.last_ms);
            }
            break;
        case CZ_KEY_3:
            if (available && cz_map_has_buildings()) {
                buildings=!buildings;
                cz_ui_toast(buildings ? "Buildings on" : "Buildings off",700);
            } else cz_ui_toast("No buildings in this map",1000);
            break;
        case CZ_KEY_H: guide = true; break;
        case CZ_KEY_R:
            forget_away();
            cz_map_trip_clear();
            cz_map_reset(&nav);
            pin_name[0]=0;
            routing = paused = false;
            break;
        case CZ_KEY_N: paused = true; step(1); break;
        case CZ_KEY_T: rate = rate == 1 ? 8 : rate == 8 ? 32 : 1; break;
        case CZ_KEY_SPACE: paused = !paused; break;
        case CZ_KEY_W:
            forget_away();
            pin_name[0]=0;
            if (nav.pinned) nav.pinned = routing = false;
            else {
                destination(nav.center);
                if (national_view() && nav.mpp>8 && path_count>0) overview();
            }
            break;
        case CZ_KEY_ENTER:
            nav.follow=true;
            if (receiving && !replaying && !live_position()) {
                read_fix();
                if (!live_position()) break;
            }
            nav.center=nav.position;
            if (national_view() && outside_pack() && nav.mpp<=8 && nav.pinned)
                japan_pan(nav.mpp);
            break;
        case CZ_KEY_I:
            zoom_step(-1);
            break;
        case CZ_KEY_O:
            zoom_step(1);
            break;
        case CZ_KEY_LEFT: case CZ_KEY_RIGHT: case CZ_KEY_UP: case CZ_KEY_DOWN:
            nav.follow = false;
            nav.center = cz_map_pan(((key == CZ_KEY_RIGHT)-(key == CZ_KEY_LEFT))*32,
                                    ((key == CZ_KEY_UP)-(key == CZ_KEY_DOWN))*24);
            if (nav.mpp<=8) {
                if (!outside_pack() || !japan_pan(nav.mpp))
                    nav.center=local_center(nav.center);
            }
            else {
                /* Keep the atlas within Japan's supported geographic range. */
                int lat,lon;
                if ((cz_map_grid(cz_map_pack_active()) || cz_map_tokyo()) &&
                    !atlas_center(&lat,&lon)) nav.center=cz_map_view.center;
            }
            break;
        }
    }
    cz_ui_set_tick(0);
    cz_map_trip_clear();
    guidance_voice_off();
    track_end();
    session_save();
    cz_map_region_reset();
    if(receiving){cap_gnss_close();receiving=false;}
    cz_map_close_city();
    cz_jp_close();
    cz_map_japan_close();
#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
    map_profile_busy = false;
#endif
}

CZ_APP(maps, .title = "Maps", .main = maps_main, .glyph = 'M',
       .color = TEAL, .order = 31);
