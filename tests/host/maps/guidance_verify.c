/* Exercise real turn extraction and voice gating without linking audio. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "nav.h"
#include "steps.h"
#include "follow_route.h"

static cz_map_nav_t nav;
static cz_walk_follow_t walker;
static bool receiving=true, routing=true, replaying;
static int course, path_count=3, distance_m=40;
static cz_map_point_t path[]={{0,0},{0,20},{20,20}};
static unsigned spoken;
static bool audible, installed;
static void cz_ui_toast(const char *s,int ms) { assert(s && ms>0); }
static bool live_position(void) { return nav.gnss.valid; }
static bool cz_speak_audible(void) { return audible; }
static bool cz_speak_available(void) { return installed; }
static void cz_speak(const char *s,const char *v) { assert(s && !v); spoken++; }
#define MAP_GUIDANCE_SPEECH
#include "guidance.inc"

int main(void)
{
    char buf[60];
    guidance_reset();
    guidance_voice_toggle();
    assert(!voice_enabled);
    installed=true;
    guidance_voice_toggle();
    assert(voice_enabled);

    nav.follow=nav.pinned=true;
    walker.joined=true;
    nav.pin=path[2];
    nav.gnss=(cz_map_gnss_t){.course_deg=359,.course_valid=true,.speed_dkph=30,
                             .rmc_ms=1000,.hdop10=13,.valid=true,.sats=8};
    nav.position=(cz_map_point_t){4,0};
    replaying=true;
    assert(guidance_marker().east==0 && nav.position.east==4);
    assert(course==359 && !spoken);
    guidance_gps(buf,sizeof buf);
    assert(strstr(buf,"LOG") && strstr(buf,"HDOP 1.3") && strstr(buf,"*"));
    nav.gnss.course_deg=1;
    nav.gnss.rmc_ms+=1000;
    replaying=false;
    audible=true;
    guidance_marker();
    assert(course==359 && !spoken);
    audible=false;
    guidance_marker();
    guidance_marker();
    assert(spoken==1);
    guidance_label(buf,sizeof buf);
    assert(strstr(buf,"Right in 20 m") && strstr(buf,"~1 min"));
    nav.gnss.course_deg=21;
    nav.gnss.rmc_ms+=1000;
    guidance_marker();
    assert(course==10);
    guidance_marker();
    assert(course==10);
    nav.gnss.speed_dkph=6;
    nav.gnss.rmc_ms+=1000;
    nav.gnss.course_deg=180;
    guidance_marker();
    assert(course==10 && !guidance_moving());
    nav.gnss.speed_dkph=14;
    guidance_marker();
    assert(!guidance_moving());
    nav.gnss.speed_dkph=22;
    guidance_marker();
    assert(guidance_moving() && course==180);
    nav.gnss.hdop10=26;
    assert(guidance_marker().east==4);
    nav.gnss.hdop10=0;
    assert(guidance_marker().east==4);
    nav.gnss.hdop10=15;
    nav.position.east=9;
    assert(guidance_marker().east==9);
    nav.position.east=8;
    assert(guidance_marker().east==0);
    nav.follow=false;
    assert(guidance_marker().east==8);
    nav.follow=true;
    walker.joined=false;
    assert(guidance_marker().east==8);
    path_count=1;
    distance_m=0;
    nav.position=nav.pin;
    guidance_marker();
    assert(spoken==1); /* A nearby pin alone cannot close a path gap. */
    path[0]=nav.pin;
    guidance_marker();
    guidance_marker();
    assert(spoken==2);
    guidance_label(buf,sizeof buf);
    assert(strstr(buf,"Near destination"));
    guidance_voice_off();
    assert(!voice_enabled);
    puts("Maps course, matching, turn, gaps and voice policy passed");
}
