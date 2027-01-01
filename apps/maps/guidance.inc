/* Included by maps.c after live_position. Keep raw fixes, route progress
 * and camera state independent of the optional display adjustment. */
#if defined(__CARDPUTER_OS__) && __has_include(<cz/speak.h>)
#include <cz/speak.h>
#define MAP_GUIDANCE_SPEECH
#endif

static struct {
    bool moving, oriented, snapped, announced;
    u64 course_ms;
    int action;
    cz_map_point_t turn;
    cz_map_step_t next;
    int gap, end_gap;
} guide_state;

static bool voice_enabled;

static void guidance_reset(void)
{
    memset(&guide_state,0,sizeof guide_state);
}

static void guidance_voice_off(void)
{
    voice_enabled=false;
    guide_state.announced=false;
}

static void guidance_voice_toggle(void)
{
#ifdef MAP_GUIDANCE_SPEECH
    if (voice_enabled) {
        guidance_voice_off();
        cz_ui_toast("Voice off",800);
    } else if (!cz_speak_available()) {
        cz_ui_toast("Install speech models on SD",1800);
    } else {
        voice_enabled=true;
        cz_ui_toast("Voice on (GPS, Japanese)",1400);
    }
#else
    cz_ui_toast("Speech unavailable",1200);
#endif
}

static bool guidance_moving(void)
{
    return guide_state.moving;
}

static void guidance_heading(void)
{
    const cz_map_gnss_t *f=&nav.gnss;
    if (!live_position() || !f->course_valid || f->hdop10>50 ||
        f->speed_dkph < (guide_state.moving ? 10 : 20)) {
        guide_state.moving=false;
        return;
    }
    if (guide_state.moving && f->rmc_ms && f->rmc_ms==guide_state.course_ms) return;
    int delta=(f->course_deg-course+540)%360-180;
    /* Use the shorter arc, never averaging 359 and 1 into 180. */
    if (!guide_state.oriented || !receiving || delta>=60 || delta<=-60)
        course=f->course_deg;
    else if (delta>=5 || delta<=-5)
        course=(course+delta/2+360)%360;
    guide_state.moving=guide_state.oriented=true;
    guide_state.course_ms=f->rmc_ms;
}

static bool guidance_usable(void)
{
    return nav.gnss.valid && nav.gnss.hdop10 && nav.gnss.hdop10<=25;
}

static bool guidance_arrived(void)
{
    return receiving && guidance_usable() && distance_m<=8 && guide_state.end_gap<=8 &&
        hypot(nav.position.east-nav.pin.east,nav.position.north-nav.pin.north)<=8;
}

#ifdef MAP_GUIDANCE_SPEECH
static void guidance_announce(void)
{
    if (!voice_enabled || replaying || !receiving || !nav.follow || !guidance_usable()) return;
    cz_map_step_t next=guide_state.next;
    bool arrived=guidance_arrived();
    if (!arrived && (!guide_state.snapped || next.action==MAP_END ||
                     next.metres>25 || next.metres<6)) return;
    int action=arrived ? MAP_END : next.action;
    cz_map_point_t turn=arrived ? nav.pin : path[next.index];
    if (guide_state.announced && guide_state.action==action &&
        hypot(turn.east-guide_state.turn.east,turn.north-guide_state.turn.north)<=6) return;
    if (cz_speak_audible()) return;
    static const char *const phrases[]={"","まもなく左に曲がります。","まもなく右に曲がります。",
                                        "まもなく折り返します。","目的地の近くです。"};
    cz_speak(phrases[action],NULL);
    guide_state.action=action;
    guide_state.turn=turn;
    guide_state.announced=true;
}
#endif

static cz_map_point_t guidance_marker(void)
{
    guidance_heading();
    guide_state.snapped=false;
    if (!live_position() || !routing || !nav.pinned || nav.muted || path_count<1) {
        if (!routing || !nav.pinned) guide_state.announced=false;
        return nav.position;
    }
    /* cz_walk_update already projects the raw fix onto the local suffix.
     * Never choose another street here or snap to an unmapped end gap. */
    double gap=hypot(nav.position.east-path[0].east,nav.position.north-path[0].north);
    guide_state.gap=(int)round(gap);
    cz_map_point_t end=path[path_count-1];
    guide_state.end_gap=(int)round(hypot(nav.pin.east-end.east,nav.pin.north-end.north));
    guide_state.snapped=receiving && nav.follow && guidance_usable() &&
                         walker.joined && path_count>1 && gap<=8;
    cz_map_step_t steps[3];
    if (cz_map_steps(path,path_count,steps,3)>=2) {
        guide_state.next=steps[1];
#ifdef MAP_GUIDANCE_SPEECH
        guidance_announce();
#endif
    }
    return guide_state.snapped ? path[0] : nav.position;
}

static void guidance_gps(char *buf, size_t size)
{
    unsigned d=nav.gnss.hdop10;
    if (d)
        snprintf(buf,size,"%s %u SAT HDOP %u.%u %d km/h%s",replaying?"LOG":"GPS",
                 nav.gnss.sats,d/10,d%10,(nav.gnss.speed_dkph+5)/10,guide_state.snapped?" *":"");
    else
        snprintf(buf,size,"%s %u SAT HDOP -- %d km/h",replaying?"LOG":"GPS",nav.gnss.sats,(nav.gnss.speed_dkph+5)/10);
}

static void guidance_label(char *buf, size_t size)
{
    static const char *const cues[]={"Start","Left","Right","Back","End"};
    cz_map_step_t next=guide_state.next;
    if (guidance_arrived())
        snprintf(buf,size,"Near destination");
    else if (!guide_state.snapped && guide_state.gap>5)
        snprintf(buf,size,"%s %d m",walker.joined?"Off path":"Start gap",guide_state.gap);
    else if (path_count==1)
        snprintf(buf,size,"End gap %d m",guide_state.end_gap);
    else
        snprintf(buf,size,"%s in %d m  Walk %d m  ~%d min",
                 cues[next.action],next.metres,distance_m,(distance_m+79)/80);
}
