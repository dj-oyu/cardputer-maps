#pragma once
#include "nmea.h"
#include <math.h>
#include <string.h>

/* One tracker per active walking route. The caller supplies fresh fixes in
 * the same tangent plane as the route. No pointers into replaceable cells. */
typedef struct {
    cz_map_point_t start, pin;
    u64 attempt_ms, sample_ms;
    unsigned outside;
    double remainder;
    bool active, sampled, joined;
} cz_walk_follow_t;

static inline void cz_walk_begin(cz_walk_follow_t *w, cz_map_point_t from,
                                 cz_map_point_t pin, u64 now)
{
    *w=(cz_walk_follow_t){.start=from,.pin=pin,.attempt_ms=now,.active=true};
}

static inline void cz_walk_lost(cz_walk_follow_t *w)
{
    w->outside=0;
    w->sampled=false;
}

/* Squared distance to a finite segment, including zero-length edges. */
static inline double walk_segment2(cz_map_point_t p, cz_map_point_t a,
                                   cz_map_point_t b, double *fraction)
{
    double dx=(double)b.east-a.east, dy=(double)b.north-a.north;
    double x=(double)p.east-a.east, y=(double)p.north-a.north;
    double length2=dx*dx+dy*dy;
    double f=length2 ? (x*dx+y*dy)/length2 : 0;
    f=CZ_CLAMP(f,0.,1.);
    if (fraction) *fraction=f;
    x-=dx*f;
    y-=dy*f;
    return x*x+y*y;
}

/* Return true only when a new search is needed. Ordinary progress trims
 * the polyline in place; route inspection and drawing share that suffix. */
static inline bool cz_walk_update(cz_walk_follow_t *w, cz_map_point_t p,
                                  cz_map_point_t pin, cz_map_point_t *path,
                                  int *count, int *metres, const cz_map_gnss_t *fix)
{
    if (!fix->valid || fix->hdop10>50) {
        cz_walk_lost(w);
        return false;
    }
    u64 now=fix->last_ms;
    bool changed=!w->active || pin.east!=w->pin.east || pin.north!=w->pin.north;
    if (changed || *count<=0) {
        /* Retry missing data or a disconnected route at most once per 10 s. */
        if (!changed && now-w->attempt_ms<10000) return false;
        cz_walk_begin(w,p,pin,now);
        return true;
    }

    /* GGA and RMC often describe the same fix. Missing reports break the
     * streak even when no explicit "no fix" sentence was received. */
    if (w->sampled && now-w->sample_ms>=3000) cz_walk_lost(w);
    int n=*count, first=0;
    double best=walk_segment2(p,path[0],path[0],NULL), fraction=0;
    /* A later parallel street can be closer than the one being walked.
     * Once near the route, stop looking beyond the next local bends.
     * Before finding a match we still allow reacquisition after a gap. */
    double ahead=0;
    for (int i=1;i<n && best>0 && ahead<40;i++) {
        double f;
        double d=walk_segment2(p,path[i-1],path[i],&f);
        double length=hypot(path[i].east-path[i-1].east,path[i].north-path[i-1].north);
        if (best<=20*20 && ahead+length*f>40) break;
        if (d<best) {
            best=d;
            first=i-1;
            fraction=f;
            ahead=-length*f;
        }
        if (best<=20*20) ahead+=length;
    }
    /* Unmapped gaps to a station or a building are not route edges.
     * Approaching the first anchor or leaving the last one for the pin
     * must not keep triggering searches for the same anchors. */
    if (best>30*30 && (w->joined || walk_segment2(p,w->start,path[0],NULL)>30*30) &&
        walk_segment2(p,path[n-1],pin,NULL)>30*30) {
        if (w->sampled && now-w->sample_ms<800) return false;
        w->sampled=true;
        w->sample_ms=now;
        if (++w->outside<3) return false;
        cz_walk_begin(w,p,pin,now);
        return true;
    }
    cz_walk_lost(w);
    if (best>20*20) return false;
    w->joined=true;

    cz_map_point_t head=path[first];
    if (fraction>0) {
        cz_map_point_t end=path[first+1];
        head.east+=(int)round(fraction*(end.east-head.east));
        head.north+=(int)round(fraction*(end.north-head.north));
        if (head.east==end.east && head.north==end.north) first++;
    }
    if (!first && head.east==path[0].east && head.north==path[0].north) return false;
    double used=w->remainder;
    for (int i=1;i<=first;i++)
        used+=hypot(path[i].east-path[i-1].east,path[i].north-path[i-1].north);
    used+=hypot(head.east-path[first].east,head.north-path[first].north);
    int done=(int)round(used);
    w->remainder=used-done;
    *metres=first==n-1 ? 0 : CZ_MAX(0,*metres-done);
    *count=n-first;
    if (first) memmove(path,path+first,*count*sizeof *path);
    path[0]=head;
    return false;
}
