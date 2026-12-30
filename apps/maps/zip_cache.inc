/* JPZ1 rows identify immutable geometry and its bounds for one open atlas.
 * All cache state transitions run on the cooperative CPU without yielding.
 * Hold a pin across file operations and inflate, which can both yield. */
enum { ZIP_SLOTS = 24, ZIP_LIMIT = 96 * 1024 * 1024 };
typedef struct {
    u8 row[32], *meta, *payload;
    unsigned bytes, pins;
    u64 stamp;
    bool loading;
    cz_waitq_t ready;
} zip_entry_t;

static zip_entry_t zip_entries[ZIP_SLOTS];
/* Prefer other eviction victims over the next route cell. This is not
 * an ownership pin: a demand read may still reclaim the last free slot. */
static zip_entry_t *zip_keep;
static unsigned zip_used;
static u64 zip_clock;
static struct {
    unsigned hits, misses, waits, evictions, prefetched, failures;
} zip_stats;

static zip_entry_t *zip_find(const u8 *r)
{
    if (!r) return NULL;
    for (unsigned i=0; i<ZIP_SLOTS; i++) {
        zip_entry_t *e=&zip_entries[i];
        if (e->bytes && !memcmp(e->row,r,sizeof e->row)) return e;
    }
    return NULL;
}

static bool zip_cached(const u8 *r)
{
    zip_entry_t *e=zip_find(r);
    return e && !e->loading && e->payload;
}

static void zip_drop(zip_entry_t *e)
{
    if (e==zip_keep) zip_keep=NULL;
    zip_used-=e->bytes;
    cz_free(e->meta);
    memset(e,0,sizeof *e);
}

/* Called only after joining the worker and releasing all mapped cells. */
static void zip_clear(void)
{
    for (unsigned i=0; i<ZIP_SLOTS; i++)
        if (zip_entries[i].bytes) zip_drop(&zip_entries[i]);
    zip_clock=0;
    memset(&zip_stats,0,sizeof zip_stats);
}

static zip_entry_t *zip_reserve(unsigned bytes)
{
    zip_entry_t *slot=NULL;
    for (;;) {
        zip_entry_t *oldest=NULL;
        for (unsigned i=0; i<ZIP_SLOTS; i++) {
            zip_entry_t *e=&zip_entries[i];
            if (!e->bytes) slot=e;
            else if (!e->pins && (!oldest || oldest==zip_keep ||
                     (e!=zip_keep && e->stamp<oldest->stamp))) oldest=e;
        }
        if (slot && bytes<=ZIP_LIMIT-zip_used) {
            slot->meta=cz_malloc(bytes);
            if (slot->meta) {
                slot->bytes=bytes;
                zip_used+=bytes;
                return slot;
            }
        }
        if (!oldest) return NULL;
        zip_drop(oldest);
        zip_stats.evictions++;
    }
}

static const u8 *zip_acquire(const u8 *r,u8 **payload)
{
    *payload=NULL;
    if (!r) return NULL;
    zip_entry_t *e=zip_find(r);
    if (e) {
        /* Pin before sleeping so a fast worker cannot evict our result
         * between wakeup and resumption. A failed load publishes nothing. */
        e->pins++;
        if (e->loading) {
            zip_stats.waits++;
            while (e->loading) cz_waitq_wait(&e->ready,-1);
        }
        if (!e->payload) {
            if (!--e->pins) zip_drop(e);
            return NULL;
        }
        zip_stats.hits++;
    } else {
        unsigned n=r32(r+12), size=r32(r+16), compressed=r32(r+24);
        if (!n || n>65535 || !size || size>16u*1024*1024 || size%4096 ||
            !compressed || compressed>20u*1024*1024 || r32(r+4)>=64 ||
            r32(r+8)>0x50000000u) return NULL;
        unsigned split=(38*n+15u)&~15u;
        zip_stats.misses++;
        /* Each unpacked cell owns one proof byte per original row, outside
         * the inflated data and charged to the same eviction budget. */
        e=zip_reserve(split+size+n);
        if (!e) {
            zip_stats.failures++;
            return NULL;
        }
        memcpy(e->row,r,sizeof e->row);
        e->pins=1;
        e->loading=true;
        char path[64];
        snprintf(path,sizeof path,"/sd/maps/japan/g%03u.zip",r32(r+4));
        cz_file_t *file;
        bool ok=false;
        if (cz_open(path,CZ_O_RDONLY,&file)>=0) {
            /* zip_cell checks both the ZIP header and the inflated CRC. */
            ok=cz_fsize(file)<=0x7fffffff &&
               zip_cell(file,e->row,e->meta,e->meta+split);
            cz_close(file);
        }
        if (ok) {
            e->payload=e->meta+split;
            memset(e->payload+size,0,n);
        }
        e->loading=false;
        if (e->pins>1) cz_waitq_wake_all(&e->ready);
        if (!ok) {
            zip_stats.failures++;
            if (!--e->pins) zip_drop(e);
            return NULL;
        }
    }
    e->stamp=++zip_clock;
    *payload=e->payload;
    return e->meta;
}

static void zip_release(u8 *payload)
{
    if (!payload) return;
    for (unsigned i=0; i<ZIP_SLOTS; i++) {
        zip_entry_t *e=&zip_entries[i];
        if (e->payload==payload && e->pins) {
            e->pins--;
            return;
        }
    }
}

static void zip_prefetch(const u8 *r)
{
    if (!r || zip_find(r)) return;
    u8 *payload;
    if (zip_acquire(r,&payload)) {
        zip_stats.prefetched++;
        zip_release(payload);
    }
}
