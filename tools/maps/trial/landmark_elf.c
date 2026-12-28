/* Classic reference by default. LM_EXTENDED selects the actual Maps shaders.
 * SD reads, validation, readback and logging are outside the draw timing. */
#include <cz/elfapp.h>
#include <cz/vfs.h>
#include <cz/kernel.h>
#include <stdio.h>
#include <string.h>
#include <cz/gl.h>
#include <cz/gfx.h>
#ifdef LM_EXTENDED
#include <cz/v3d.h>
#define CZ_MAP_SD_TRIAL 1
/* Use LM_NC to run against the original ELF ABI or isolate VBO changes. */
#ifdef LM_NC
#define cz_gl_create_cached(w,h) NULL
#endif
#ifdef LM_PROFILE
#include "map_profile.h"
#undef MP_START
#undef MP_END
#undef map_profile_submit
static unsigned submit_us, blit_us;
static u16 check[320*106];
#define MP_START(name) u64 name = cz_time_us()
#define MP_END(name, field) (blit_us += cz_time_us() - (name))
#define map_profile_submit(name) (submit_us += cz_time_us() - (name))
#endif
#include "map_gl.c"
#define LM_LOG "elfgl.txt"
#else
#define LM_LOG "v3d.txt"
#include "view.h"
static cz_gl_ctx_t *ctx;
static bool map_gl_open(void) {
    ctx=cz_gl_create(320,106);
    if (!ctx) return false;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glClearColor(0,0,0,1);
    return true;
}
static void map_gl_close(void) { if(ctx) cz_gl_destroy(ctx); }
static bool map_triangle(cz_map_pixel_t *p,u8 r,u8 g,u8 b) {
    glColor3ub(r,g,b);
    for (int k=0;k<3;k++)
        glVertex2f((p[k].x-160)/160.f,(87-p[k].y)/53.f);
    return true;
}
static bool map_gl_flush(void) {
    glEnd();
    int rc=cz_gl_end_frame(ctx,NULL);
    if (rc<=0) return false;
    cz_gfx_blit_key(0,34,320,106,cz_gl_output(ctx),CZ_BLACK);
    return true;
}

#endif
#define LM_ELF
#include "landmark_bench.inc"

static void lm_main(void *arg) {
    (void)arg;
    int rc=trial(true);
    map_gl_close();
    pos+=snprintf(logbuf+pos,sizeof logbuf-pos,"end %d\n",rc);
    cz_write_file(LM_LOG,logbuf,pos);
}
CZ_ELF_APP("lmtrial", .title="Landmark trial", .main=lm_main, .perms=CZ_PERM_GPU);
