/* Include at the end of map_gl.c in a Maps profiling build only.
 * 15 + 45*k degree headings, centred at half the reference height.
 * Data are separate B3D2 chunks. SD, validation and captures are untimed. */
#include <cz/gfx.h>
#include <cz/tty.h>
#include <cz/vfs.h>
#include <cz/mem.h>
#include <stdio.h>
#include <string.h>
#ifdef LM_ELF
#define LM_ROOT ""
#ifdef LM_EXTENDED
#define LM_FRAME "p"
#else
#define LM_FRAME "v"
#endif
#else
#define LM_ROOT "/sd/lmtrace/"
#define LM_FRAME "p"
#endif
enum { MAXV=2048, MAXLEN=65536, SITES=5 };
#ifdef LM_EXTENDED
/* Keep a software run on old firmware practical. Same heading on both builds. */
enum { HEADINGS=1, RUNS=4 };
#else
enum { HEADINGS=8, RUNS=6 };
#endif
static cz_map_pixel_t xy[MAXV];
static u8 buf[2][MAXLEN] __attribute__((aligned(8)));
static char logbuf[16384];
static int pos;
static const int sine[8]={4240,14189,15826,8192,-4240,-14189,-15826,-8192};
static unsigned word(const u8 *b) { return b[0]+256u*b[1]; }
static bool valid(const u8 *b, int len) {
    if (len < 28 || memcmp(b,"B3D2",4) || word(b+4)!=1) return false;
    unsigned n=word(b+24), t=word(b+26);
    if (!n || !t || n>MAXV || (unsigned)len!=28+6*n+8*t+2*(n&1)) return false;
    for (unsigned i=0; i<t; i++)
        for (int j=0; j<3; j++)
            if (word(b+28+6*n+8*i+2*j)>=n) return false;
    return true;
}
static const u8 *project_mesh(const u8 *b,int a,int m,int top) {
    int s=sine[a],c=sine[(a+2)%8],n=word(b+24);
    b+=28;
    for (int i=0;i<n;i++,b+=6) {
        int x=(i16)word(b),y=(i16)word(b+2),h=(i16)word(b+4);
        xy[i]=(cz_map_pixel_t){160+((x*c-y*s)/16384+h/6-top/12)/(8*m),
                              CZ_MAP_CY-((x*s+y*c)/16384+h/2-top/4)/(8*m)};
    }
    return b;
}

/* Keep the old visible triangle count as untimed reference metadata. */
static int visible_faces(const u8 *b, int t)
{
    int submitted=0;
    for (int i=0;i<t;i++,b+=8) {
        cz_map_pixel_t p[]={xy[word(b)],xy[word(b+2)],xy[word(b+4)]};
        if ((p[1].x-p[0].x)*(p[2].y-p[0].y)==(p[2].x-p[0].x)*(p[1].y-p[0].y)
            || (p[0].y<CZ_MAP_TOP && p[1].y<CZ_MAP_TOP && p[2].y<CZ_MAP_TOP)
            || (p[0].y>=CZ_MAP_BOTTOM && p[1].y>=CZ_MAP_BOTTOM && p[2].y>=CZ_MAP_BOTTOM)
            || (p[0].x<0 && p[1].x<0 && p[2].x<0)
            || (p[0].x>=320 && p[1].x>=320 && p[2].x>=320)) continue;
        submitted++;
    }
    return submitted;
}

static bool draw(const u8 *b,int a,int m,int top)
{
    int t=word(b+26);
#if defined(LM_ELF) && !defined(LM_EXTENDED)
    const u8 *f=project_mesh(b,a,m,top);
    cz_gl_begin_frame(ctx);
    glClear(GL_COLOR_BUFFER_BIT);
    glBegin(GL_TRIANGLES);
    for (int i=0;i<t;++i,f+=8) {
        cz_map_pixel_t p[]={xy[word(f)],xy[word(f+2)],xy[word(f+4)]};
        int v=f[6];
        map_triangle(p,v*3/4,20+v*4/5,36+v*5/6);
    }
#else
    cz_map_view_t view={.mpp=m,.cosine=sine[(a+2)%8],.sine=sine[a]};
    if (!map_gl_terrain(&view,top) || !map_mesh(b+28,b+28+6*word(b+24),t,0,0)) return false;
#endif
    return map_gl_flush();
}

static int trial(bool capture) {
    if (!map_gl_open()) return 1;
    for (int site=0;site<SITES;site++) for (int m=2;m<=4;m*=2) {
        char path[36];
        int top=0;
        for (int i=0;i<2;i++) {
            snprintf(path,sizeof path,LM_ROOT "m%d_%d.bin",site,i?m:0);
            cz_file_t *f;
            u64 start=cz_time_us();
            if (cz_open(path,CZ_O_RDONLY,&f)) return 2;
            int len=cz_read(f,buf[i],MAXLEN);
            cz_close(f);
            unsigned us=cz_time_us()-start;
            if (!valid(buf[i],len)) return 3;
            if (!i) for (unsigned k=0;k<word(buf[0]+24);k++) {
                int h=(i16)word(buf[0]+32+6*k);
                if (h>top) top=h;
            }
            pos+=snprintf(logbuf+pos,sizeof logbuf-pos,"sd %d %d %d %d %u\n",site,m,i,len,us);
        }
        int reference[2][HEADINGS];
        for (int run=-1;run<RUNS;run++) for (int j=0;j<2;j++) {
            int i=(run+1+j)%2;
            unsigned elapsed=0, tris=0;
#ifndef LM_ELF
            map_profile_t profile = {0};
            map_profile = &profile;
#endif
            for (int a=0;a<HEADINGS;a++) {
#ifdef LM_PROFILE
                submit_us = blit_us = 0;
                if (run == -1) cz_gfx_fill_rect(0,CZ_MAP_TOP,320,CZ_MAP_HEIGHT,0x1234);
#endif
                u64 start=cz_time_us();
                bool ok=draw(buf[i],a,m,top);
                elapsed+=cz_time_us()-start;
                if (run==-1)
                    reference[i][a]=visible_faces(project_mesh(buf[i],a,m,top),word(buf[i]+26));
                int n=ok ? reference[i][a] : -1;
#ifdef LM_PROFILE
                pos+=snprintf(logbuf+pos,sizeof logbuf-pos,"phase %d %d %d %d %u %u\n",
                              site,m,i,run,submit_us,blit_us);
                if (run == -1) {
                    const u16 *src = cz_gl_output(ctx);
                    cz_gfx_read(0,CZ_MAP_TOP,320,CZ_MAP_HEIGHT,check);
                    for (unsigned k=0;k<320*CZ_MAP_HEIGHT;k++)
                        if (check[k] != (src[k] ? src[k] : 0x1234)) return 6;
                }
#endif
#ifdef LM_EXTENDED
                cz_v3d_stats_t st = {0};
                bool hw = cz_v3d_last_stats(&st);
                pos+=snprintf(logbuf+pos,sizeof logbuf-pos,"gpu %d %d %d %d %u %u %u %u %u\n",
                              site,m,i,run,hw,st.tile_count,st.bin_us,st.render_us,st.errstat);
#endif
                if (n<=0) {
                    pos+=snprintf(logbuf+pos,sizeof logbuf-pos,"fail %d %d %d %d %u\n",run,i,a,n,cz_gl_triangles_last(ctx));
                    return 4;
                }
                tris+=n;
                if (capture && run==-1 && a==0) {
                    snprintf(path,sizeof path,LM_ROOT LM_FRAME "%d_%d_%d.raw",site,m,i);
                    if (cz_write_file(path,cz_gl_output(ctx),320*CZ_MAP_HEIGHT*2)) return 5;
                }
                cz_yield();
            }
#ifdef LM_ELF
            if (run>=0) pos+=snprintf(logbuf+pos,sizeof logbuf-pos,
                "draw %d %d %d %d %u %u\n",site,m,i,run,elapsed,tris);
#else
            map_profile = NULL;
            if (run>=0) pos+=snprintf(logbuf+pos,sizeof logbuf-pos,
                "draw %d %d %d %d %u %u %u %u %u %u %u\n",site,m,i,run,elapsed,tris,profile.us[MP_SUBMIT],profile.us[MP_BLIT],profile.batches,profile.bin,profile.render);
#endif
        }
    }
    return 0;
}

#ifndef LM_ELF
static int landmark_cmd(cz_tty_t *tty, int argc, char **argv)
{
    if (map_profile_busy || ctx || argc > 2 || (argc==2 && strcmp(argv[1],"capture")))
        return 1;
    map_profile_busy = true;
    u16 *pixels = cz_calloc(320*170, 2);
    if (!pixels) {
        map_profile_busy = false;
        return 1;
    }
    cz_gfx_ctx_t canvas;
    cz_gfx_ctx_init(&canvas, pixels, 320, 170, 1, NULL, NULL);
    cz_gfx_ctx_t *old = cz_gfx_ctx_bind(NULL, &canvas);
    pos = 0;
    int rc = trial(argc==2);
    map_profile = NULL;
    map_gl_close();
    cz_gfx_ctx_bind(NULL, old);
    cz_free(pixels);
    for (char *p = logbuf; *p; ) {
        char *end = strchr(p, '\n');
        if (!end) break;
        *end = 0;
        cz_tty_printf(tty, "%s\n",p);
        p = end+1;
    }
    cz_tty_printf(tty, "end %d\n",rc);
    map_profile_busy = false;
    return rc;
}
CZ_SHELL_CMD(lmtrace, "lmtrace [capture]", landmark_cmd);
#endif
