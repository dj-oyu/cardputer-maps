/* Fixed records on the little-endian target. No pointer, receiver state or
 * playback clock survives a launch. Reject damaged records as a unit. */
#include <cz/vfs.h>
#define RESUME_FILE "/sd/maps/view.dat"
#define TRACK_FILE "/sd/maps/walk.log"
static const int scales[]={-2,-1,1,2,4,8,16,32,64,128,250,500,1000,2000};
typedef struct {
    u32 magic;
    char id[16];
    int lat, lon, zone, scale, angle;
    cz_map_point_t center, pin, start;
    cz_map_bookmark_t target;
    char label[CZ_MAP_NAME_BYTES];
    u32 flags, checksum;
} map_session;
static map_session away;
static void forget_away(void) { away=(map_session){0}; }
typedef struct { map_session view, remote; } saved_views;
static saved_views before_replay;
enum { HAS_PIN=1, HAS_START=2, WALK=4, HUD=8, BUILDINGS=16, NATIONAL_VIEW=32 };

static bool save_view;
static u32 record_crc(const void *record,size_t bytes)
{
    const u8 *p=record;
    u32 c=~0u;
    while (bytes--) {
        c^=*p++;
        for (int i=0;i<8;i++) c=(c>>1)^(0xedb88320u & (0u-(c&1)));
    }
    return ~c;
}

static bool safe_point(cz_map_point_t p,int d)
{
    return p.east>=-d && p.east<=d && p.north>=-d && p.north<=d;
}

static bool session_valid(const map_session *s)
{
    int limit=(s->flags&NATIONAL_VIEW)?CZ_JP_ROUTE_EXTENT:20000;
    if (s->magic!=0x3153564d || s->id[15] || s->label[sizeof s->label-1] ||
        s->flags>=64 || s->angle<0 || s->angle>=360 ||
        s->lat < -850000000 || s->lat>850000000 || s->lon < -1800000000 || s->lon>1800000000 ||
        (s->zone!=0 && s->zone!=9) || !safe_point(s->center,4000000) ||
        !safe_point(s->pin,limit) || !safe_point(s->start,limit) ||
        s->checksum!=record_crc(s,sizeof(*s)-4)) return false;
    for (unsigned i=0;i<CZ_ARRAY_SIZE(scales);i++)
        if (s->scale==scales[i]) return true;
    return false;
}

static bool capture_view(map_session *s)
{
    int active=cz_map_pack_active();
    const cz_map_grid_t *g=cz_map_grid(active);
    if (!g || !available) return false;
    *s=(map_session){.magic=0x3153564d,.lat=g->lat_e7,.lon=g->lon_e7,.zone=g->zone,
        .scale=nav.mpp,.angle=orientation(),.center=nav.center,
        .flags=(hud?HUD:0)|(buildings?BUILDINGS:0)|(national_view()?NATIONAL_VIEW:0)};
    if (!national_view()) snprintf(s->id,sizeof s->id,"%s",cz_map_pack_name(active));
    if (nav.pinned && safe_point(nav.pin,national_view()?CZ_JP_ROUTE_EXTENT:20000)) {
        s->flags|=HAS_PIN|(routing?WALK:0);
        s->pin=nav.pin;
        atlas_point(nav.pin,&s->target.lat_e7,&s->target.lon_e7);
        snprintf(s->label,sizeof s->label,"%s",pin_name);
    }
    if ((fixed_start || (nav.pinned && routing && browsing())) && !receiving && safe_point(nav.position,national_view()?CZ_JP_ROUTE_EXTENT:20000)) {
        s->flags|=HAS_START;
        s->start=nav.position;
    }
    s->checksum=record_crc(s,sizeof(*s)-4);
    return session_valid(s);
}

static bool same_grid(const map_session *s)
{
    const cz_map_grid_t *g=cz_map_grid(cz_map_pack_active());
    return g && g->lat_e7==s->lat && g->lon_e7==s->lon && g->zone==s->zone;
}

static void retain_pin(const map_session *s)
{
    if (!(s->flags&HAS_PIN)) return;
    const cz_map_grid_t *g=cz_map_grid(cz_map_pack_active());
    cz_map_point_t pin=s->pin;
    bool outside=g && !national_view() && (g->west || g->east || g->south || g->north) &&
        (pin.east<g->west || pin.east>g->east || pin.north<g->south || pin.north>g->north);
    if ((!same_grid(s) || outside) && (!g || !s->target.lat_e7 ||
        !cz_map_grid_project(g,s->target.lat_e7,s->target.lon_e7,&pin))) {
        away=*s;
        cz_ui_toast("Destination outside map",1300);
        return;
    }
    away.flags=0;
    nav.pin=pin;
    nav.pinned=true;
    snprintf(pin_name,sizeof pin_name,"%s",s->label);
    routing=(s->flags&WALK)!=0;
    if (routing && (receiving || fixed_start)) route_to_pin();
}

static bool restore_view(const map_session *s)
{
    if (!session_valid(s)) return false;
    if (s->flags&NATIONAL_VIEW) {
        if (!japan_at(s->lat,s->lon,s->scale)) return false;
    } else {
        int i=0;
        while (i<cz_map_pack_count() && strcmp(cz_map_pack_name(i),s->id)) ++i;
        if (i>=cz_map_pack_count() || (cz_map_pack_active()!=i && !cz_map_switch_pack(i))) return false;
        available=true;
        reset_view();
    }
    if (!same_grid(s)) return false;
    cz_map_point_t center=local_center(s->center);
    if (s->scale<=8 && (center.east!=s->center.east || center.north!=s->center.north))
        return false;
    nav.follow=false;
    nav.center=s->scale>8 ? s->center : local_center(s->center);
    nav.mpp=s->scale;
    bearing=s->angle;
    buildings=(s->flags&BUILDINGS)!=0;
    hud=(s->flags&HUD)!=0;
    if ((s->flags&HAS_START) && !receiving) {
        fixed_start=true;
        nav.position=s->start;
    }
    retain_pin(s);
    return true;
}

static bool read_view(const char *name,saved_views *s)
{
    cz_file_t *f;
    if (cz_open(name,CZ_O_RDONLY,&f)<0) return false;
    bool ok=cz_fsize(f)==sizeof *s && cz_read(f,s,sizeof *s)==sizeof *s;
    cz_close(f);
    return ok && session_valid(&s->view);
}

static void session_load(void)
{
    saved_views s;
    away.flags=0;
    cz_stat_t disabled;
    save_view=cz_stat(RESUME_FILE ".off",&disabled)<0;
    if (!save_view) return;
    bool ok=read_view(RESUME_FILE,&s);
    if (!ok && read_view(RESUME_FILE ".bak",&s)) {
        ok=true;
        cz_ui_toast("Using previous view",1300);
    }
    if (!ok && cz_stat(RESUME_FILE,&disabled)==-CZ_ENOENT) return;
    if (ok && session_valid(&s.remote) && (s.remote.flags&HAS_PIN)) away=s.remote;
    if (!ok || !restore_view(&s.view)) {
        save_view=false;
        cz_ui_toast("Saved view unavailable",1500);
    }
}

static void session_save(void)
{
    saved_views s={0};
    if (!save_view || !capture_view(&s.view)) return;
    if (away.flags && !nav.pinned) s.remote=away;
    saved_views previous;
    if (cz_write_file(RESUME_FILE ".tmp",&s,sizeof s)<0 ||
        (read_view(RESUME_FILE,&previous) && cz_rename(RESUME_FILE,RESUME_FILE ".bak")<0) ||
        cz_rename(RESUME_FILE ".tmp",RESUME_FILE)<0)
        cz_ui_toast("Cannot save map view",1200);
}

/* Opt-in, local-only. One record per receiver tick, including signal loss.
 * Never send replay data to the live receiver or silently replace a log. */
typedef struct {
    u32 magic, state;
    int lat, lon, speed, course;
    unsigned sats, hdop, has_course, checksum;
} map_sample;
static cz_file_t *track;
static unsigned sample_number;
static void track_end(void)
{
    if (track) cz_close(track);
    track=NULL;
    if (replaying) {
        receiving=replaying=false;
        nav.gnss=(cz_map_gnss_t){0};
        fix_state=CAP_OFF;
        nav.follow=false;
        walker=(cz_walk_follow_t){0};
        path_count=0;
        away=before_replay.remote;
        if (!restore_view(&before_replay.view)) reset_view();
    }
}

static void track_write(void)
{
    map_sample s={.magic=0x3152544d,.state=fix_state,.lat=nav.gnss.lat_e7,.lon=nav.gnss.lon_e7,
        .speed=nav.gnss.speed_dkph,.course=nav.gnss.course_deg,.sats=nav.gnss.sats,
        .hdop=nav.gnss.hdop10,.has_course=nav.gnss.course_valid};
    s.checksum=record_crc(&s,sizeof s-4);
    if (cz_write(track,&s,sizeof s)!=sizeof s || ++sample_number>=86400) {
        track_end();
        cz_ui_toast("Recording stopped",1500);
    }
}

static bool track_read(void)
{
    map_sample s;
    ssize_t n=cz_read(track,&s,sizeof s);
    if (n!=sizeof s || s.magic!=0x3152544d || s.state>CAP_LOST || s.state==CAP_NO_DEVICE ||
        s.lat < -900000000 || s.lat>900000000 || s.lon < -1800000000 || s.lon>1800000000 ||
        s.speed<0 || s.speed>20000 || s.course<0 || s.course>360 || s.sats>999 ||
        s.has_course>1 || s.hdop>99999 || s.checksum!=record_crc(&s,sizeof s-4)) {
        track_end();
        cz_ui_toast(n ? "Damaged recording" : "Replay finished",1500);
        return true;
    }
    cz_map_gnss_t fix={.lat_e7=s.lat,.lon_e7=s.lon,.speed_dkph=s.speed,.course_deg=s.course,
        .course_valid=s.has_course!=0,.sats=s.sats,.hdop10=s.hdop,.last_ms=1000ull*++sample_number,
        .valid=s.state==CAP_INSIDE || s.state==CAP_OUTSIDE};
    const cz_map_grid_t *g=cz_map_grid(cz_map_pack_active());
    cz_map_point_t pos=nav.position;
    unsigned state=s.state;
    if (fix.valid) state=cz_map_grid_project(g?g:&cap_tokyo_grid,s.lat,s.lon,&pos)?CAP_INSIDE:CAP_OUTSIDE;
    apply_fix(state,fix,pos);
    return true;
}

static void japan_target(cz_map_bookmark_t target, const char *label);

static void tools_menu(void)
{
    const char *items[]={"Check map data","Search Japan",track?"Stop recording / replay":
        receiving?"Record GPS to SD":"Replay GPS from SD",
        save_view?"Save view on exit: on":"Save view on exit: off",
        "Return to destination", "Delete GPS log"};
    int i=cz_ui_menu("Map tools",items,CZ_ARRAY_SIZE(items),0);
    if (i==0) {
        char text[256];
        cz_map_diagnose(text,sizeof text);
        cz_ui_message("Map data",text);
    } else if (i==1) {
        int lat,lon;
        char label[sizeof pin_name]={0};
        if (cz_jp_choose_global(&lat,&lon,label,sizeof label))
            japan_target((cz_map_bookmark_t){lat,lon},label);
    } else if (i==2) {
        if (track) {track_end();return;}
        if (!available) {cz_ui_toast("Open a map first",1400);return;}
        sample_number=0;
        if (receiving) {
            if (!cz_ui_confirm("Save location on SD?","Replace /maps/walk.log?")) return;
            if (cz_open(TRACK_FILE,CZ_O_WRONLY|CZ_O_CREAT|CZ_O_TRUNC,&track)<0) {
                track=NULL;
                cz_ui_toast("Cannot save recording",1500);
            }
        } else {
            if (cz_open(TRACK_FILE,CZ_O_RDONLY,&track)<0) {
                track=NULL;
                cz_ui_toast("No GPS recording",1400);
                return;
            }
            before_replay.remote=away;
            if (!capture_view(&before_replay.view)) {track_end();return;}
            nav.gnss=(cz_map_gnss_t){0};
            fix_state=CAP_NO_FIX;
            walker=(cz_walk_follow_t){0};
            path_count=0;
            nav.follow=receiving=replaying=true;
            track_read();
        }
    } else if (i==3) {
        if (!save_view) {
            int rc=cz_unlink(RESUME_FILE ".off");
            save_view=rc==0 || rc==-CZ_ENOENT;
        }
        else if (cz_ui_confirm("Turn off resume?","Remove saved view from SD?")) {
            if (cz_write_file(RESUME_FILE ".off","1",1)<0) {
                cz_ui_toast("SD write failed",1200);
                return;
            }
            save_view=false;
            const char *files[]={RESUME_FILE,RESUME_FILE ".bak",RESUME_FILE ".tmp"};
            for (unsigned j=0;j<CZ_ARRAY_SIZE(files);j++) {
                int rc=cz_unlink(files[j]);
                if (rc<0 && rc!=-CZ_ENOENT) cz_ui_toast("Cannot clear view",1500);
            }
        }
    } else if (i==4) {
        if (away.flags) {
            map_session previous=away;
            if (!restore_view(&previous)) cz_ui_toast("Map unavailable",1300);
            else if (nav.pinned) nav.center=nav.pin;
        } else if (nav.pinned) {nav.follow=false;nav.center=nav.pin;}
        else cz_ui_toast("No destination",1200);
    } else if (i==5 && !track && cz_ui_confirm("Delete recording?","Remove /maps/walk.log?")) {
        if (cz_unlink(TRACK_FILE)<0) cz_ui_toast("Cannot remove log",1300);
    }
}
