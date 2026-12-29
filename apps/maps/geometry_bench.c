/* Run independently from the UI camera. No SD I/O or LCD work inside the timer. */
#include "project.h"
#include <cz/tty.h>
#include <cz/kernel.h>
#include <cz/mem.h>
#include <cz/vfs.h>
#include <string.h>
#include <math.h>

enum { MAX_POINTS=2048, RUNS=5 };
typedef struct {
    float xy[2*MAX_POINTS], result[2*MAX_POINTS];
    u8 codes[MAX_POINTS];
} sample_t;

/* A fixed rotated view at 2 m/px. The scale is folded into the clip planes. */
static const float matrix[]={13107,-9830,-9830,-13107};
static const float planes[]={-168*32768,168*32768,-(CZ_MAP_HALF_H+8)*32768,(CZ_MAP_HALF_H+8)*32768};

static unsigned extract(sample_t *s, const u8 *p, size_t bytes, bool boxes)
{
    unsigned n=0;
    while (bytes) {
        if (bytes<4 || p[3] || p[2]<2 || p[2]>128) return 0;
        unsigned size=4+4*p[2];
        if (size>bytes) return 0;
        if (boxes ? p[0]==10 : (p[0]==5 || p[0]==6)) {
            for (unsigned i=4; i<size && n<MAX_POINTS; i+=4) {
                int x=(i16)(p[i]|p[i+1]<<8), y=(i16)(p[i+2]|p[i+3]<<8);
                if (x<-2048 || x>2048 || y<-2048 || y>2048) return 0;
                s->xy[2*n]=x;
                s->xy[2*n+1]=y;
                ++n;
            }
        }
        p+=size;
        bytes-=size;
    }
    return n;
}

static int measure(cz_tty_t *tty, sample_t *s, unsigned n, unsigned limit)
{
    u64 elapsed[RUNS], dispatch=0;
    unsigned peak=0;
    const char *name=limit ? "QPU" : "NEON";
    for (unsigned run=0; run<RUNS; ++run) {
        if (cz_shell_interrupted(tty)) return -CZ_ECANCELED;
        u64 start=cz_time_us();
        if (limit) {
            u64 launch=0;
            int rc=cz_map_qpu_xy(s->xy,n,matrix,s->result,planes,s->codes,limit,&peak,&launch);
            if (rc) {
                cz_tty_printf(tty,"mapgeom QPU unavailable or failed rc=%d limit=%u\n",rc,limit);
                return rc;
            }
            dispatch+=launch;
        } else {
            project_neon(s->xy,n,matrix,s->result);
            project_planes(s->result,n,planes,s->codes);
        }
        u64 us=cz_time_us()-start;
        unsigned at=run;
        while (at && us<elapsed[at-1]) {
            elapsed[at]=elapsed[at-1];
            --at;
        }
        elapsed[at]=us;
        for (unsigned i=0; i<n; ++i) {
            double x=s->xy[2*i], y=s->xy[2*i+1];
            double a=x*matrix[0]+y*matrix[1], b=x*matrix[2]+y*matrix[3];
            unsigned code=(a<planes[0])|((a>planes[1])<<1)|((b<planes[2])<<2)|((b>planes[3])<<3);
            if (!(fabs(s->result[2*i]-a)<=4 && fabs(s->result[2*i+1]-b)<=4) || s->codes[i]!=code) {
                cz_tty_printf(tty,"mapgeom %s mismatch at vertex %u\n",name,i);
                return -CZ_EIO;
            }
        }
        cz_yield();
    }
    cz_tty_printf(tty,"mapgeom %s PASS points=%u limit=%u peak=%u median_us=%lu mean_launch_us=%lu\n",
                  name,n,limit,peak,elapsed[RUNS/2],dispatch/RUNS);
    return 0;
}

static int cmd_geometry(cz_tty_t *tty, int argc, char **argv)
{
    const char *area=argc>1 ? argv[1] : "tokyo";
    bool boxes=!strcmp(area,"plateau");
    const char *file=boxes ? "/sd/maps/plateau.bin" : !strcmp(area,"tokyo") ?
                     "/sd/maps/tokyo.bin" : !strcmp(area,"sapporo") ? "/sd/maps/jp/sapporo.bin" : NULL;
    if (!file || argc>2) {
        cz_tty_printf(tty,"usage: mapgeom [tokyo|sapporo|plateau]\n");
        return 1;
    }
    char *data=NULL;
    size_t bytes;
    cz_stat_t st;
    if (cz_stat(file,&st)<0 || !st.size || st.size>512*1024 || cz_read_file(file,&data,&bytes)<0) {
        cz_tty_printf(tty,"mapgeom cannot read %s\n",file);
        return 1;
    }
    sample_t *s=cz_malloc(sizeof(*s));
    unsigned n=s ? extract(s,(const u8 *)data,bytes,boxes) : 0;
    cz_free(data);
    if (!n) {
        if (s) cz_free(s);
        cz_tty_printf(tty,"mapgeom invalid geometry or insufficient memory\n");
        return 1;
    }
    const unsigned limits[]={0,1,2,4,8,12};
    int rc=0;
    for (unsigned i=0; i<CZ_ARRAY_SIZE(limits) && !rc; ++i)
        rc=measure(tty,s,n,limits[i]);
    cz_free(s);
    return rc ? 1 : 0;
}

CZ_SHELL_CMD(mapgeom, "mapgeom [tokyo|sapporo|plateau] - check projection and clipping", cmd_geometry);
