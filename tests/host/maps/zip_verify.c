/* Exercise the production JPZ cache and predictor with synthetic ZIP entries.
 * Only one side runs between waits, like CardputerOS cooperative scheduling. */
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <cz/kernel.h>
#include <cz/mem.h>
#include <cz/vfs.h>

enum { SIDE=9, CX=5590, CY=1427 };
static u8 rows[SIDE*SIDE][32], *jp_index=rows[0];
static bool jp_zip=true;
static unsigned opens, closes, decoded, decodes[SIDE*SIDE];
static bool bad_crc, fail_worker, block_decode, in_decode;
static u8 *inflight;
static pthread_mutex_t cpu=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t progress=PTHREAD_COND_INITIALIZER;
static unsigned idle, waits;
struct cz_file { int unused; };
struct cz_thread { pthread_t id; cz_thread_fn fn; void *arg; };
static struct cz_thread worker;

static void *start(void *arg)
{
    struct cz_thread *t=arg;
    pthread_mutex_lock(&cpu);
    t->fn(t->arg);
    pthread_mutex_unlock(&cpu);
    return NULL;
}
cz_thread_t *cz_thread_create(const char *name, cz_thread_fn fn, void *arg, size_t size, int prio)
{
    (void)name; (void)size;
    assert(prio==CZ_PRIO_LOW && !worker.fn);
    if (fail_worker) return NULL;
    worker.fn=fn;
    worker.arg=arg;
    assert(!pthread_create(&worker.id,NULL,start,&worker));
    return &worker;
}
void cz_thread_join(cz_thread_t *t)
{
    assert(t==&worker && worker.fn);
    pthread_mutex_unlock(&cpu);
    assert(!pthread_join(worker.id,NULL));
    pthread_mutex_lock(&cpu);
    worker.fn=NULL;
}
void cz_yield(void) {}
void cz_waitq_init(cz_waitq_t *q) { memset(q,0,sizeof *q); }
static pthread_cond_t worker_cv=PTHREAD_COND_INITIALIZER, reader_cv=PTHREAD_COND_INITIALIZER;
static cz_waitq_t *sleeping;
int cz_waitq_wait(cz_waitq_t *q,int timeout)
{
    assert(timeout<0 && worker.fn);
    if (pthread_equal(worker.id,pthread_self())) {
        sleeping=q;
        ++idle;
        pthread_cond_signal(&progress);
        pthread_cond_wait(&worker_cv,&cpu);
        sleeping=NULL;
    } else {
        ++waits;
        pthread_cond_wait(&reader_cv,&cpu);
    }
    return 0;
}
void cz_waitq_wake_one(cz_waitq_t *q)
{
    pthread_cond_signal(sleeping==q ? &worker_cv : &reader_cv);
}
void cz_waitq_wake_all(cz_waitq_t *q)
{
    pthread_cond_broadcast(sleeping==q ? &worker_cv : &reader_cv);
}
void *cz_malloc(size_t n) { return malloc(n); }
void cz_free(void *p) { free(p); }
int cz_open(const char *name,int flags,cz_file_t **out)
{
    static struct cz_file file;
    assert(flags==CZ_O_RDONLY && strstr(name,"/sd/maps/japan/") && strstr(name,".zip"));
    opens++;
    *out=&file;
    return 0;
}
int cz_close(cz_file_t *f) { assert(f); closes++; return 0; }
i64 cz_fsize(cz_file_t *f) { assert(f); return 1024*1024; }
static u32 r32(const u8 *p) { u32 x; memcpy(&x,p,4); return x; }
static void put(u8 *p,u32 x) { memcpy(p,&x,4); }
static const u8 *jp_find(unsigned x,unsigned y)
{
    unsigned i=x-(CX-4), j=y-(CY-4);
    return i<SIDE && j<SIDE ? rows[j*SIDE+i] : NULL;
}
static bool zip_cell(cz_file_t *f,const u8 *r,u8 *meta,u8 *data)
{
    unsigned id=r32(r+8)/256;
    assert(f && id<SIDE*SIDE);
    decoded++;
    decodes[id]++;
    if (block_decode) {
        inflight=rows[id];
        in_decode=true;
        pthread_cond_signal(&progress);
        while (block_decode) pthread_cond_wait(&worker_cv,&cpu);
        in_decode=false;
    }
    memset(meta,id,38*r32(r+12));
    data[0]=(u8)id;
    return !bad_crc;
}

#include "../../../apps/maps/zip_cache.inc"
#include "../../../apps/maps/zip_worker.inc"

static void check_cache(void)
{
    u8 *a=NULL, *b=NULL;
    u8 *r=rows[0];
    bad_crc=true;
    assert(!zip_acquire(r,&a) && !zip_cached(r));
    bad_crc=false;
    unsigned before=decoded;
    const u8 *m=zip_acquire(r,&a);
    assert(m && a && zip_cached(r));
    assert(!a[4096] && zip_used==48+4096+1);
    a[4096]=128|16;
    assert(zip_acquire(r,&b)==m && b==a && b[4096]==(128|16));
    zip_release(b);
    assert(decoded==before+1);
    for (unsigned i=1;i<SIDE*SIDE;i++) {
        assert(zip_acquire(rows[i],&b) && b[0]==i);
        zip_release(b);
    }
    assert(zip_cached(r) && !zip_cached(rows[1]) && a[0]==0);
    zip_release(a);
    zip_clear();
    assert(!zip_cached(r) && opens==closes);
    assert(zip_acquire(r,&a) && !a[4096]);
    zip_release(a);
    zip_clear();
}

static void drain(void)
{
    unsigned start_idle=idle;
    while (idle==start_idle) pthread_cond_wait(&progress,&cpu);
}

static void check_direction(int dx,int dy,unsigned expected)
{
    unsigned before=decoded;
    zip_predict(CX,CY,dx,dy);
    drain();
    assert(decoded-before==expected);
    for (int j=-2;j<=2;j++) for (int i=-2;i<=2;i++) {
        bool edge=(abs(i)>1 || abs(j)>1) && abs(i-dx)<=1 && abs(j-dy)<=1;
        assert(zip_cached(jp_find(CX+i,CY+j))==edge);
    }
    zip_predict(CX,CY,dx,dy);
    zip_stop();
    assert(decoded-before==expected);
    zip_clear();
}

static void check_warm(void)
{
    unsigned before=decoded;
    u8 *data;
    assert(zip_acquire(jp_find(CX,CY),&data));
    zip_warm(CX,CY);
    assert(zip_jobs.count==8);
    zip_prioritize(jp_find(CX+1,CY));
    assert(zip_jobs.pending[7]==jp_find(CX+1,CY));
    zip_predict(CX,CY,1,1);
    assert(zip_jobs.count==13);
    assert(zip_jobs.pending[12]==jp_find(CX+1,CY+1));
    /* Reverse before the first decode; only the west strip should survive. */
    zip_predict(CX,CY,-1,0);
    assert(zip_jobs.count==11);
    assert(zip_jobs.pending[10]==jp_find(CX-1,CY));
    zip_warm(CX,CY);
    assert(zip_jobs.count==11);
    drain();
    assert(decoded-before==12);
    for (int j=-1;j<=1;j++)
        for (int i=-2;i<=1;i++)
            assert(zip_cached(jp_find(CX+i,CY+j)));
    zip_predict(CX,CY,0,0);
    zip_warm(CX,CY);
    assert(!zip_jobs.count);
    zip_release(data);
    zip_stop();
    zip_clear();

    /* A miss or an eviction must not create a continuous decompression
     * loop. The foreground can still fetch a cell after a failed prefetch. */
    before=decoded;
    bad_crc=true;
    zip_predict(CX,CY,1,1);
    zip_warm(CX,CY);
    assert(zip_jobs.count==14);
    drain();
    bad_crc=false;
    assert(decoded-before==14 && !zip_used);
    zip_predict(CX,CY,0,0);
    zip_predict(CX,CY,1,1);
    assert(!zip_jobs.count);
    assert(zip_acquire(jp_find(CX,CY),&data));
    zip_release(data);
    zip_warm(CX+1,CY);
    assert(zip_jobs.count==8);
    zip_predict(0,0,0,0);
    assert(!zip_jobs.count);
    zip_stop();
    assert(decoded-before==15);
    zip_clear();
}

static void check_route(void)
{
    /* Replan while the queued camera job is asleep. A target outside
     * its mask must not index the camera bitmap or become lower priority. */
    const u8 *target=jp_find(CX+3,CY+3);
    block_decode=true;
    zip_warm(CX,CY);
    zip_ahead(jp_find(CX-3,CY-3));
    zip_ahead(target);
    zip_predict(CX,CY,-1,0);
    zip_prioritize(jp_find(CX-1,CY));
    assert(zip_jobs.urgent==9);
    while (!in_decode) pthread_cond_wait(&progress,&cpu);
    assert(inflight==target);
    block_decode=false;
    pthread_cond_signal(&worker_cv);
    drain();
    assert(!zip_jobs.urgent && zip_keep==zip_find(target));
    assert(!zip_cached(jp_find(CX-3,CY-3)));
    for (int i=2;i<=4;i++) for (int j=2;j<=4;j++)
        assert(zip_cached(jp_find(CX+i,CY+j)));

    /* A full LRU should still hand the target to the next mount without
     * another decode. A zero camera cancels all speculative work. */
    for (int i=0;i<ZIP_SLOTS+1;i++) zip_prefetch(rows[i]);
    assert(zip_cached(target));
    zip_ahead(jp_find(CX-3,CY+3));
    assert(zip_jobs.urgent);
    zip_predict(0,0,0,0);
    assert(!zip_jobs.urgent && !zip_jobs.target && !zip_keep);
    unsigned before=decoded;
    u8 *payload;
    assert(zip_acquire(target,&payload) && decoded==before);
    zip_release(payload);
    zip_stop();
    zip_clear();
}

static void check_limits(void)
{
    u8 *pins[6]={0};
    unsigned before=opens;
    put(rows[0]+24,0);
    assert(!zip_acquire(rows[0],&pins[0]) && opens==before);
    put(rows[0]+24,128);
    /* Six 16 MiB cells plus metadata would exceed the 96 MiB budget. */
    for (unsigned i=0;i<6;i++) put(rows[i]+16,16u*1024*1024);
    for (unsigned i=0;i<5;i++) assert(zip_acquire(rows[i],&pins[i]));
    assert(!zip_acquire(rows[5],&pins[5]) && !pins[5]);
    /* Route preference must yield to a demand read at the RAM limit. */
    zip_keep=zip_find(rows[0]);
    zip_release(pins[0]);
    assert(zip_acquire(rows[5],&pins[5]) && !zip_cached(rows[0]));
    assert(!zip_keep);
    for (unsigned i=1;i<6;i++) {
        assert(zip_cached(rows[i]) && pins[i][0]==i);
        zip_release(pins[i]);
    }
    zip_clear();
    for (unsigned i=0;i<6;i++) put(rows[i]+16,4096);
    assert(!zip_used);
}

static void check_race(bool fail)
{
    unsigned before=decoded, old_waits=waits;
    bad_crc=fail;
    block_decode=true;
    zip_predict(CX,CY,-1,0);
    while (!in_decode) pthread_cond_wait(&progress,&cpu);
    unsigned id=r32(inflight+8)/256;
    unsigned count=decodes[id];
    zip_predict(CX,CY,0,0);
    block_decode=false;
    pthread_cond_signal(&worker_cv);
    u8 *data=NULL;
    const u8 *meta=zip_acquire(inflight,&data);
    if (fail) assert(!meta && !data && !zip_cached(inflight));
    else assert(meta && data[0]==id);
    bad_crc=false;
    assert(waits>old_waits && decodes[id]==count && decoded==before+1);
    zip_release(data);
    zip_stop();
    zip_clear();
}

int main(void)
{
    alarm(15);
    pthread_mutex_lock(&cpu);
    for (unsigned i=0;i<SIDE*SIDE;i++) {
        u8 *r=rows[i];
        put(r,(CX-4+i%SIDE) | ((CY-4+i/SIDE)<<16));
        put(r+4,i%64);
        put(r+8,i*256);
        put(r+12,1);
        put(r+16,4096);
        put(r+20,0x10000+i);
        put(r+24,128);
    }
    check_cache();
    fail_worker=true;
    zip_predict(CX,CY,1,0);
    zip_stop();
    fail_worker=false;
    check_direction(1,0,3);
    check_direction(-1,0,3);
    check_direction(0,1,3);
    check_direction(1,-1,5);
    check_warm();
    check_route();
    check_limits();
    check_race(false);
    check_race(true);
    assert(!worker.fn && opens==closes);
    pthread_mutex_unlock(&cpu);
    puts("Maps ZIP cache, directional prefetch and foreground handoff passed");
}
