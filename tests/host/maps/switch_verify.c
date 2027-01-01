/* Exercise the real navigation loop's fix handler with mock mount and receiver. */
#include <assert.h>
#include <stdlib.h>
void *cz_calloc(size_t n,size_t w) {return calloc(n,w);}
void cz_free(void *p) {free(p);}
#include <cz/ui.h>
#undef CZ_APP
#define CZ_APP(id, ...)
#include "../../../apps/maps/maps.c"

const cz_jp_cell_t *cz_jp_load(int lat,int lon) { (void)lat; (void)lon; return NULL; }
const cz_jp_cell_t *cz_jp_extended(int lat,int lon) { return cz_jp_load(lat,lon); }
const cz_jp_cell_t *cz_jp_corridor(int lat,int lon,cz_map_point_t a,cz_map_point_t b)
{ (void)a; (void)b; return cz_jp_load(lat,lon); }
const cz_jp_cell_t *cz_jp_first(int lat,int lon) { return cz_jp_load(lat,lon); }
static unsigned searches, requests;
static int ahead_lat,ahead_lon;
void cz_map_japan_ahead(int lat,int lon)
{
    if (!lat && !lon) return;
    requests++;
    ahead_lat=lat;
    ahead_lon=lon;
}
int cz_jp_long(int lat,int lon,cz_map_point_t from,cz_map_point_t to,cz_map_point_t *p,int cap,int *metres)
{
    (void)lat; (void)lon;
    assert(cap>=2);
    searches++;
    p[0]=from; p[1]=to;
    *metres=(int)round(hypot(to.east-from.east,to.north-from.north));
    return 2;
}
int cz_jp_walk(const cz_jp_cell_t *cell,cz_map_point_t a,cz_map_point_t b,cz_map_point_t *out,int cap,int *m)
{ (void)cell; (void)a; (void)b; (void)out; (void)cap; (void)m; return -1; }
static int current;
static bool offline;
static cz_map_gnss_t sample;
int cz_map_pack_active(void) { return current; }
int cz_map_pack_count(void) { return 2; }
const cz_map_grid_t *cz_map_grid(int i) { return i ? &cap_sapporo_grid : &cap_station_grid; }
bool cz_map_switch_pack(int i)
{
    if (offline) return false;
    current=i;
    return true;
}
bool cz_map_japan_open(int lat,int lon,cz_map_point_t *p)
{ (void)lat; (void)lon; (void)p; return false; }
bool cz_map_japan_follow(int lat,int lon,cz_map_point_t *p,cz_map_point_t *pin,cz_map_point_t *points,int count)
{ (void)pin; (void)points; (void)count; return cz_map_japan_open(lat,lon,p); }
bool cz_map_region_active(void) { return false; }
void cz_ui_toast(const char *s,int t) { (void)s; (void)t; }
bool cap_power_error(void) { return false; }
void cap_gnss_close(void) {}
unsigned cap_gnss_read(cz_map_gnss_t *f, cz_map_point_t *p, const cz_map_grid_t *g)
{
    *f=sample;
    if (!f->valid) return CAP_LOST;
    return cz_map_grid_project(g,f->lat_e7,f->lon_e7,p) ? CAP_INSIDE : CAP_OUTSIDE;
}

/* A staged rename can fail between rotating and publishing a view. */
struct cz_file { bool present; saved_views bytes; };
static cz_file_t slots[4];
static int slot(const char *name)
{
    if (!strcmp(name,RESUME_FILE)) return 0;
    if (!strcmp(name,RESUME_FILE ".bak")) return 1;
    if (!strcmp(name,RESUME_FILE ".tmp")) return 2;
    assert(!strcmp(name,RESUME_FILE ".off"));
    return 3;
}
const char *cz_map_pack_name(int i) {return i?"north":"east";}
int cz_stat(const char *name,cz_stat_t *st)
{
    (void)st;
    return slots[slot(name)].present?0:-CZ_ENOENT;
}
int cz_open(const char *name,int flags,cz_file_t **out)
{
    assert(flags==CZ_O_RDONLY);
    *out=&slots[slot(name)];
    return cz_stat(name,NULL);
}
i64 cz_fsize(cz_file_t *f) {return sizeof f->bytes;}
ssize_t cz_read(cz_file_t *f,void *p,size_t n)
{
    assert(n==sizeof f->bytes || n==sizeof(map_sample));
    memcpy(p,&f->bytes,n);
    return n;
}
int cz_close(cz_file_t *f) {(void)f;return 0;}
int cz_write_file(const char *name,const void *p,size_t n)
{
    cz_file_t *f=&slots[slot(name)];
    assert(n==sizeof f->bytes);
    memcpy(&f->bytes,p,n);
    f->present=true;
    return 0;
}
int cz_rename(const char *src,const char *dst)
{
    assert(slots[slot(src)].present);
    slots[slot(dst)]=slots[slot(src)];
    slots[slot(src)].present=false;
    return 0;
}
static void check_session(void)
{
    current=0;
    available=save_view=true;
    receiving=false;
    reset_view();
    nav.mpp=4;
    bearing=90;
    nav.pinned=true;
    nav.pin=nav.center;
    strcpy(pin_name,"saved");
    session_save();
    assert(slots[0].present);
    bearing=180;
    session_save();
    assert(slots[1].present);
    reset_view();
    session_load();
    assert(nav.pinned && !strcmp(pin_name,"saved") && bearing==180);
    slots[0].bytes.view.angle++;
    session_load();
    assert(bearing==90 && nav.mpp==4 && save_view);
    slots[0].present=false;
    bearing=15;
    session_load();
    assert(bearing==90);
    slots[3].present=true;
    bearing=45;
    session_load();
    assert(!save_view && bearing==45);
    assert(capture_view(&before_replay.view));
    before_replay.remote=(map_session){0};
    cz_file_t log={0};
    track=&log;
    receiving=replaying=true;
    sample_number=0;
    map_sample m={.magic=0x3152544d,.state=CAP_INSIDE,
        .lat=cap_station_grid.lat_e7,.lon=cap_station_grid.lon_e7,.hdop=15};
    m.checksum=record_crc(&m,sizeof m-4);
    memcpy(&log.bytes,&m,sizeof m);
    assert(track_read() && live_position() && replaying);
    m.state=CAP_LOST;
    m.checksum=record_crc(&m,sizeof m-4);
    memcpy(&log.bytes,&m,sizeof m);
    assert(track_read() && !live_position() && replaying);
    m.checksum^=1;
    memcpy(&log.bytes,&m,sizeof m);
    bearing=70;
    assert(track_read() && !replaying && !receiving && !track && bearing==45);
    reset_view();
}

static void check_label(const char *expected)
{
    char label[32];
    gps_label(label,sizeof label);
    assert(!strcmp(label,expected));
}

int main(void)
{
    map_session test={.magic=0x3153564d,.scale=2};
    test.checksum=record_crc(&test,sizeof test-4);
    assert(session_valid(&test));
    test.angle=25;
    assert(!session_valid(&test));
    test.scale=3;
    test.checksum=record_crc(&test,sizeof test-4);
    assert(!session_valid(&test));
    test.scale=1;
    test.center.east=4000001;
    test.checksum=record_crc(&test,sizeof test-4);
    assert(!session_valid(&test));
    (void)maps_main;
    check_label("GPS OFF");
    receiving=true;
    fix_state=CAP_NO_FIX;
    check_label("GPS  NO FIX");
    reset_view();
    sample=(cz_map_gnss_t){.lat_e7=356812000,.lon_e7=1397640000,.valid=true};
    assert(read_fix() && current==0 && live_position());
    nav.gnss.sats=9;
    nav.gnss.speed_dkph=72;
    check_label("GPS 9 SAT HDOP -- 7 km/h");
    nav.gnss.hdop10=18;
    check_label("GPS 9 SAT HDOP 1.8 7 km/h");
    nav.gnss.hdop10=51;
    check_label("GPS  LOW ACCURACY");
    nav.follow=false;
    sample.lat_e7=430686000;
    sample.lon_e7=1413509000;
    assert(read_fix() && current==0 && !live_position());
    check_label("GPS  OUTSIDE");
    nav.follow=true;
    offline=true;
    read_fix();
    assert(current==0 && !live_position());
    offline=false;
    assert(read_fix() && current==1 && live_position());
    assert(nav.center.east==0 && nav.center.north==0);
    sample.valid=false;
    assert(read_fix() && !live_position());
    check_label("GPS  FIX LOST");
    sample=(cz_map_gnss_t){.lat_e7=356780000,.lon_e7=1397620000,.valid=true};
    assert(read_fix() && current==0 && live_position());
    assert(nav.center.east==-181 && nav.center.north==-355);
    int lat,lon;
    nav.center=(cz_map_point_t){0,820000};
    assert(atlas_center(&lat,&lon) && lat>430000000 && lon==1397640000);
    current=1;
    nav.center=(cz_map_point_t){-81460,-110940};
    assert(atlas_center(&lat,&lon) && lat==420686000 && lon==1403509000);
    nav.center.north=2000000;
    assert(!atlas_center(&lat,&lon));
    current=2; /* National slot */
    reset_view();
    routing=nav.pinned=true;
    nav.pin=(cz_map_point_t){3000,0};
    sample=(cz_map_gnss_t){.lat_e7=430686000,.lon_e7=1413509000,.valid=true,.last_ms=1000};
    read_fix();
    assert(searches==1 && path_count==2 && distance_m==3000);
    sample.lon_e7+=1200;
    sample.last_ms+=1000;
    read_fix();
    assert(searches==1 && distance_m<3000 && nav.center.east==nav.position.east);
    sample.lat_e7+=6000;
    for (int i=0;i<2;i++) {
        sample.last_ms+=1000;
        read_fix();
        assert(searches==1);
    }
    sample.valid=false;
    read_fix();
    assert(path_count==2 && nav.pinned && !walker.outside);
    sample.valid=true;
    for (int i=0;i<3;i++) {
        sample.last_ms+=1000;
        read_fix();
        assert(searches==(i==2?2u:1u));
    }
    assert(path[0].north==nav.position.north && path[1].east==3000);
    /* The mock national grid ends at +741 m east and +599 m north.
     * Follow a turn to the north despite an eastbound compass course. */
    assert(!requests);
    nav.position=(cz_map_point_t){700,500};
    path[0]=(cz_map_point_t){710,500};
    path[1]=(cz_map_point_t){710,780};
    nav.gnss.course_valid=true;
    nav.gnss.course_deg=90;
    nav.gnss.speed_dkph=42;
    follow_ahead(nav.position,false);
    int y,x;
    assert(atlas_point((cz_map_point_t){710,603},&y,&x));
    assert(requests==1 && ahead_lat==y && ahead_lon==x);
    routing=false;
    nav.follow=false;
    follow_ahead(nav.position,false);
    nav.follow=true;
    nav.gnss.hdop10=51;
    follow_ahead(nav.position,false);
    assert(requests==1);
    nav.gnss.hdop10=10;
    apply_fix(CAP_INSIDE,nav.gnss,nav.position);
    assert(atlas_point((cz_map_point_t){745,500},&y,&x));
    assert(requests==2 && ahead_lat==y && ahead_lon==x);
    nav.gnss.course_valid=false;
    sample=nav.gnss;
    sample.last_ms+=1000;
    apply_fix(CAP_INSIDE,sample,(cz_map_point_t){700,503});
    assert(atlas_point((cz_map_point_t){700,603},&y,&x));
    assert(requests==3 && ahead_lat==y && ahead_lon==x);
    sample.last_ms+=4000;
    apply_fix(CAP_INSIDE,sample,(cz_map_point_t){703,503});
    assert(requests==3);
    routing=false;
    nav.follow=false;
    sample.speed_dkph=0;
    sample.course_valid=true;
    apply_fix(CAP_INSIDE,sample,nav.position);
    int redraws=0;
    for (int i=1;i<=86400;i++) {
        sample.last_ms+=1000;
        sample.course_deg=i%360;
        redraws+=apply_fix(CAP_INSIDE,sample,nav.position);
    }
    printf("stationary redraws %d/86400\n",redraws);
    assert(redraws==0);
    sample.speed_dkph=24;
    assert(apply_fix(CAP_INSIDE,sample,nav.position));
    sample.course_deg=25;
    assert(apply_fix(CAP_INSIDE,sample,nav.position));
    check_session();
    puts("Maps follow, pan, failed mount, loss, return, reroute and lookahead passed");
}
