#include "tokyo.h"
#include "search.h"
#include <cz/kernel.h>
#include <cz/mem.h>
#include <cz/tty.h>
#include <cz/vfs.h>
#include <math.h>
#include <string.h>

void cz_map_search_close(cz_map_search_t *s)
{
    if (s->scores) cz_free(s->scores);
    if (s->file) cz_free(s->file);
    *s = (cz_map_search_t){0};
}

bool cz_map_search_open(cz_map_search_t *s, const u8 *places, size_t bytes, bool sapporo)
{
    const char *path = sapporo ? "/sd/maps/jp/vectors.bin" : cz_map_optional("vectors.bin","/sd/maps/vectors.bin");
    cz_stat_t st;
    size_t n;
    if (cz_stat(path,&st) < 0 || st.size > 1024*1024 ||
        cz_read_file(path,&s->file,&n) < 0) return false;
    if (cz_map_vectors(&s->index,(const u8 *)s->file,n,places,bytes) == 0)
        s->scores = cz_malloc(s->index.count*sizeof(float));
    if (s->scores) return true;
    cz_map_search_close(s);
    return false;
}

int cz_map_score(cz_map_search_t *s, int backend, u64 *launch)
{
    *launch = 0;
    if (backend == MAP_QPU)
        return cz_map_qpu(s->index.rows,s->index.count,s->query,s->scores,launch);
    if (backend != MAP_NEON) return -CZ_EINVAL;
    cz_map_neon(s->index.rows,s->index.count,s->query,s->scores);
    return 0;
}

static int measure(cz_tty_t *tty, cz_map_search_t *s, int backend,
                   const float *reference, unsigned repeats, unsigned limit)
{
    const char *name = backend == MAP_QPU ? "QPU" : "NEON";
    u64 times[5];
    unsigned peak=0;
    for (unsigned i = 0; i < repeats; ++i) {
        if (cz_shell_interrupted(tty)) return -CZ_ECANCELED;
        u64 launch, start = cz_time_us();
        int rc = backend==MAP_QPU ?
            cz_map_qpu_workers(s->index.rows,s->index.count,s->query,s->scores,&launch,limit,&peak) :
            cz_map_score(s,backend,&launch);
        u64 elapsed = cz_time_us()-start;
        if (rc) {
            cz_tty_printf(tty,"mapvec %s unavailable or failed rc=%d\n",name,rc);
            return rc;
        }
        float peak = 0;
        for (unsigned j = 0; j < s->index.count; ++j) {
            float err = fabsf(s->scores[j]-reference[j]);
            if (!(err <= 0.0001f)) {
                cz_tty_printf(tty,"mapvec %s mismatch row=%u\n",name,j);
                return -CZ_EIO;
            }
            if (err > peak) peak = err;
        }
        cz_tty_printf(tty,"mapvec %s PASS run=%u score_us=%lu launch_us=%lu max_err_ppm=%u\n",
                      name,i+1,elapsed,launch,(unsigned)(peak*1000000+0.5f));
        unsigned at = i;
        while (at && elapsed < times[at-1]) {
            times[at] = times[at-1];
            --at;
        }
        times[at] = elapsed;
        cz_yield();
    }
    if (backend==MAP_QPU) cz_tty_printf(tty,"mapvec QPU worker_limit=%u peak_workers=%u\n",limit,peak);
    if (repeats > 1)
        cz_tty_printf(tty,"mapvec %s median_us=%lu\n",name,times[repeats/2]);
    return 0;
}

static int run(cz_tty_t *tty, const u8 *places, size_t size, cz_map_search_t *s,
               const char *text, bool bench, int backend)
{
    u64 start = cz_time_us();
    int terms = cz_map_query(&s->index,text,s->query);
    cz_tty_printf(tty,"mapvec rows=%u dim=%u terms=%d query_us=%lu\n",
                  s->index.count,CZ_MAP_DIM,terms,cz_time_us()-start);
    if (terms) {
        float *ref = cz_malloc(s->index.count*sizeof(float));
        if (!ref) return -CZ_ENOMEM;
        cz_map_scalar(s->index.rows,s->index.count,s->query,ref);
        int rc = measure(tty,s,backend,ref,bench ? 5 : 1,8);
        for (unsigned limit=1; !rc && bench && limit<=8; limit*=2)
            rc = measure(tty,s,MAP_QPU,ref,5,limit);
        cz_free(ref);
        if (rc) return rc;
    } else if (bench) {
        cz_tty_printf(tty,"mapvec unknown query, try coffee\n");
        return -CZ_EINVAL;
    } else {
        cz_tty_printf(tty,"mapvec text only\n");
    }
    cz_map_place_t hits[5];
    start = cz_time_us();
    int n = cz_map_rank(places,size,text,(cz_map_point_t){0,0},
                        terms ? s->scores : NULL,hits,CZ_ARRAY_SIZE(hits));
    if (n < 0) return n;
    cz_tty_printf(tty,"mapvec results=%d rank_us=%lu\n",n,cz_time_us()-start);
    for (int i = 0; i < n; ++i)
        cz_tty_printf(tty,"%d. %s (%d m)\n",i+1,hits[i].name,(int)sqrt(hits[i].distance2));
    return 0;
}

static int cmd_mapvec(cz_tty_t *tty, int argc, char **argv)
{
    bool bench = argc > 1 && !strcmp(argv[1],"bench");
    if (argc < 2 || (!bench && strcmp(argv[1],"neon") && strcmp(argv[1],"qpu"))) {
        cz_tty_printf(tty,"usage: mapvec neon|qpu|bench [query]\n");
        return 1;
    }
    char query[128] = "";
    size_t used = 0;
    for (int i = 2; i < argc; ++i) {
        size_t len = strlen(argv[i]);
        if (used+len+2 > sizeof query) return 1;
        if (used) query[used++] = ' ';
        memcpy(query+used,argv[i],len+1);
        used += len;
    }
    const char *path = "/sd/maps/places.bin";
    cz_stat_t st;
    char *data = NULL;
    size_t bytes;
    cz_map_search_t s = {0};
    u64 start = cz_time_us();
    int rc = -CZ_EINVAL;
    if (cz_stat(path,&st) < 0 || st.size > 256*1024 ||
        cz_read_file(path,&data,&bytes) < 0 ||
        !cz_map_search_open(&s,(const u8 *)data,bytes,false)) {
        cz_tty_printf(tty,"mapvec needs matching places.bin and vectors.bin in /sd/maps\n");
    } else {
        cz_tty_printf(tty,"mapvec load_us=%lu\n",cz_time_us()-start);
        rc = run(tty,(const u8 *)data,bytes,&s,used ? query : "coffee",bench,
                 !strcmp(argv[1],"qpu") ? MAP_QPU : MAP_NEON);
    }
    cz_map_search_close(&s);
    if (data) cz_free(data);
    return rc ? 1 : 0;
}

CZ_SHELL_CMD(mapvec, "mapvec neon|qpu|bench [query] - verify offline POI vector scores", cmd_mapvec);
