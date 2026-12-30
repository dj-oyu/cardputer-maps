#include "sd_stream.h"
#include <cz/kernel.h>
#include <cz/mem.h>
#include <string.h>

/* One cooperative reader, one immutable file. At most one thread is in
 * fill() at a time. The worker cannot change any current-frame slot. */
enum { PAGE = 4096, BANK = 64, SLOTS = 4*BANK, RUN = 8 };
typedef struct {
    u32 page[SLOTS];
    unsigned count;
} plan_t;
typedef struct {
    u64 stamp;
    u64 revision; /* last successful fill, independent of LRU hits */
    u32 page;
    bool pinned, speculative;
    u8 cost; /* bonus in cache sweeps for pages expensive to fetch separately */
} slot_t;

/* The scatter buffer must also miss if any source page was replaced. */
typedef struct {
    u32 offset;
    u16 length, start;
    u64 revision;
} span_t;
static bool optimize = true, retain = true;
/* The sole reader assigns increasing IDs even across file switches. */
static u64 last_revision;

static struct {
    cz_file_t *file;
    u32 size;
    const sd_cell_t *cells;
    u8 *const *ram;
    u64 ram_revision;
    int mode;
    void *storage[SLOTS/BANK];
    unsigned capacity;
    u8 *data[SLOTS/BANK], *scratch;
    slot_t slot[SLOTS];
    span_t spans[32];
    unsigned cursor, next;
    u64 tick;
    plan_t demand, hints, pending;
    sd_stream_stats_t stats;
    cz_thread_t *worker;
    cz_waitq_t wake, done;
    bool busy, cancel, stop, ready, failed;
} s;

void sd_stream_retain(bool enabled)
{
    if (!s.file) retain = enabled;
}

void sd_stream_optimize(bool enabled)
{
    if (!s.file) optimize = enabled;
}

/* Insert in file order and coalesce duplicate requests before I/O. */
static bool insert(plan_t *p, u32 page)
{
    unsigned i = 0;
    while (i < p->count && p->page[i] < page) ++i;
    if (i < p->count && p->page[i] == page) return true;
    if (p->count == SLOTS) return false;
    for (unsigned j = p->count; j > i; --j) p->page[j] = p->page[j-1];
    p->page[i] = page;
    p->count++;
    return true;
}

static int find_page(u32 page)
{
    for (unsigned i = 0; i < s.capacity; ++i)
        if (s.slot[i].stamp && s.slot[i].page == page) return i;
    return -1;
}

/* Choose a consecutive destination to read directly into the cache. Use
 * empty slots first and otherwise minimize the newest victim rank.
 * Zoom cycles can exceed capacity. A short, isolated read has more setup
 * cost per page than a long sequential DMA. Give those pages a bounded
 * recency bonus, never at the expense of a pinned slot or a shorter run. */
static unsigned destination(u32 first, unsigned *n)
{
    unsigned best = s.capacity, longest = 0;
    u64 oldest = ~(u64)0;
    for (unsigned i = 0; i < s.capacity; ++i) {
        u64 newest = 0;
        unsigned j = 0;
        while (j < *n && i+j < s.capacity && i%BANK+j < BANK && !s.slot[i+j].pinned) {
            const slot_t *slot = &s.slot[i+j];
            u64 rank = slot->stamp;
            if (retain && rank) rank += slot->cost * s.capacity;
            if (rank > newest) newest = rank;
            ++j;
        }
        if (j > longest || (j == longest && newest < oldest)) {
            best = i;
            longest = j;
            oldest = newest;
            if (j == *n && !newest) break;
        }
    }
    /* When a cold run fits in its natural position, leave both neighbours
     * available for adjoining pages on future frames. Never evict a page
     * just for locality, nor split an otherwise contiguous read. */
    unsigned natural = first % s.capacity;
    if (optimize && longest && !oldest && natural%BANK + longest <= BANK) {
        unsigned j = 0;
        while (j < longest && !s.slot[natural+j].stamp && !s.slot[natural+j].pinned)
            ++j;
        if (j == longest) best = natural;
    }
    *n = longest;
    return best;
}

/* Banks grow only at a frame boundary, after draining the previous hint.
 * Old pages stay in place. A single SD read cannot straddle two banks. */
static bool add_bank(void)
{
    unsigned i = s.capacity/BANK;
    if (i >= SLOTS/BANK) return false;
    void *raw = cz_malloc((BANK + (i ? 0 : RUN))*PAGE + 63);
    if (!raw) return false;
    s.storage[i] = raw;
    s.data[i] = (u8 *)(((uintptr_t)raw + 63) & ~(uintptr_t)63);
    if (!i) s.scratch = s.data[0] + BANK*PAGE;
    s.capacity += BANK;
    return true;
}

static u8 *slot_ptr(unsigned slot)
{
    return s.data[slot/BANK] + slot%BANK*PAGE;
}

static bool fill(const plan_t *p, bool hint, bool partial)
{
    unsigned failures = 0;
    plan_t misses = {0};
    for (unsigned i = 0; i < p->count; ++i) {
        int j = find_page(p->page[i]);
        if (j < 0) {
            misses.page[misses.count++] = p->page[i];
            if (!hint) ++s.stats.misses;
        } else {
            slot_t *slot = &s.slot[j];
            slot->pinned = true;
            if (!hint) {
                ++s.stats.hits;
                if (slot->speculative) ++s.stats.pref_hits;
                slot->speculative = false;
                slot->stamp = ++s.tick;
            }
        }
    }
    for (unsigned i = 0; i < misses.count;) {
        if (hint && s.cancel) break;
        unsigned n = 1;
        u32 first = misses.page[i];
        while (n < RUN && i+n < misses.count && misses.page[i+n] == first+n &&
               (!s.cells || (first+n)%(MAP_CELL_BYTES/PAGE))) ++n;
        unsigned start = destination(first, &n);
        if (!n) return hint;
        for (unsigned j = start; j < start+n; ++j) {
            slot_t *slot = &s.slot[j];
            if (slot->stamp) {
                ++s.stats.evictions;
                if (slot->speculative) ++s.stats.wasted;
            }
            slot->stamp = 0; /* failed or partial reads must never hit */
        }
        u32 offset = first*PAGE, length = n*PAGE;
        u64 begin = cz_time_us();
        cz_file_t *file=s.file;
        if (s.cells) {
            const sd_cell_t *cell=&s.cells[offset/MAP_CELL_BYTES];
            file=cell->file;
            offset=cell->base+offset%MAP_CELL_BYTES;
        }
        bool ok = file && cz_seek(file, offset, CZ_SEEK_SET) == offset &&
                  cz_read(file, slot_ptr(start), length) == length;
        u32 elapsed = (u32)(cz_time_us() - begin);
        ++s.stats.reads;
        s.stats.bytes += length;
        s.stats.io_us += elapsed;
        if (hint) {
            ++s.stats.pref_reads;
            s.stats.pref_bytes += length;
            s.stats.pref_us += elapsed;
        }
        if (!ok || last_revision == ~(u64)0) {
            ++s.stats.errors;
            if (ok || !partial || ++failures >= 3) return false;
            /* The failed run has stamp zero. Do not promote a short
             * transfer or retry a missing card indefinitely. */
            i += n;
            cz_yield();
            continue;
        }
        u8 cost = n < RUN/2 ? RUN/2 - n : 0;
        u64 revision = ++last_revision;
        for (unsigned j = 0; j < n; ++j)
            s.slot[start+j] = (slot_t){++s.tick, revision, first+j, true, hint, cost};
        i += n;
        if (i < misses.count) cz_yield();
    }
    return true;
}

static void prefetch(void *unused)
{
    (void)unused;
    for (;;) {
        while (!s.busy && !s.stop) cz_waitq_wait(&s.wake, -1);
        if (s.stop) break;
        /* On a speculative failure leave the missing pages for demand I/O. */
        fill(&s.pending, true, false);
        s.busy = false;
        cz_waitq_wake_all(&s.done);
    }
}

void sd_stream_drain(void)
{
    if (!s.busy) return;
    u64 t = cz_time_us();
    while (s.busy) cz_waitq_wait(&s.done, -1);
    s.stats.wait_us += (u32)(cz_time_us() - t);
}

void sd_stream_close(void)
{
    if (s.worker) {
        s.cancel = true;
        s.stop = true;
        cz_waitq_wake_all(&s.wake);
        cz_thread_join(s.worker);
    }
    for (unsigned i=0; i<s.capacity/BANK; ++i) cz_free(s.storage[i]);
    memset(&s, 0, sizeof(s));
}

bool sd_stream_open(cz_file_t *file, u32 bytes, int mode)
{
    if (s.file || s.ram || !file || !bytes || bytes % PAGE || mode < 0 || mode > SD_STREAM_ASYNC ||
        cz_fsize(file) != bytes) return false;
    if (!add_bank()) return false;
    s.size = bytes;
    s.file = file;
    s.mode = mode;
    if (mode == SD_STREAM_ASYNC) {
        cz_waitq_init(&s.wake);
        cz_waitq_init(&s.done);
        s.worker = cz_thread_create("maps-sd", prefetch, NULL, 16*1024, CZ_PRIO_NORMAL);
        if (!s.worker) {
            sd_stream_close();
            return false;
        }
    }
    return true;
}

bool sd_stream_cells(const sd_cell_t *cells, int mode)
{
    if (!cells || !cells[0].file || cz_fsize(cells[0].file)>0x7fffffff ||
        !sd_stream_open(cells[0].file,(u32)cz_fsize(cells[0].file),mode)) return false;
    s.cells=cells;
    s.size=MAP_CELLS*MAP_CELL_BYTES;
    return true;
}

bool sd_stream_ram(const sd_cell_t *cells, u8 *const *payload)
{
    if (s.file || s.ram || !cells || !payload || !payload[0]) return false;
    s.cells=cells;
    s.ram=payload;
    s.ram_revision=++last_revision;
    s.size=MAP_CELLS*MAP_CELL_BYTES;
    return true;
}

void sd_stream_begin(void)
{
    /* Build the new plan while the previous speculative read finishes. */
    s.demand.count = s.hints.count = 0;
    s.failed = s.ready = false;
}

static bool valid(u32 offset, u32 length)
{
    if ((!s.file && !s.ram) || !length || offset>=s.size || length>s.size-offset) return false;
    if (!s.cells) return true;
    const sd_cell_t *cell=&s.cells[offset/MAP_CELL_BYTES];
    u32 local=offset%MAP_CELL_BYTES;
    return (s.ram ? s.ram[offset/MAP_CELL_BYTES]!=NULL : cell->file!=NULL) && local<cell->size && length<=cell->size-local;
}

bool sd_stream_cached(u32 offset, u32 length)
{
    if (!valid(offset, length)) return false;
    if (s.ram) return true;
    u32 end = (offset + length - 1)/PAGE;
    if (end - offset/PAGE >= SLOTS) return false;
    for (u32 i = offset/PAGE; i <= end; ++i)
        if (find_page(i) < 0) return false;
    return true;
}

bool sd_stream_need(u32 offset, u32 length, bool speculative)
{
    if (!valid(offset, length) || s.ready) return false;
    if (s.ram) return true;
    if (speculative && s.mode == SD_STREAM_NONE) return true;
    u32 end = (offset + length - 1)/PAGE;
    for (u32 i = offset/PAGE; i <= end; ++i) {
        if (!insert(speculative ? &s.hints : &s.demand, i)) {
            if (speculative) break;
            s.failed = true;
            return false;
        }
    }
    return true;
}

static bool prepare(bool partial)
{
    if (s.failed || s.ready) return false;
    if (s.ram) { s.ready=true; return true; }
    if (!s.file) return false;
    /* Cancel unissued hints. A DMA already in flight owns its destination
     * until completion. It remains useful if demand catches up with it. */
    s.cancel = true;
    sd_stream_drain();
    s.cancel = false;
    while (s.demand.count > s.capacity)
        if (!add_bank()) return false;
    for (unsigned j = 0; j < s.capacity; ++j) s.slot[j].pinned = false;
    if (!fill(&s.demand, false, partial)) return false;
    s.ready = true;
    if (!s.hints.count) return true;
    if (s.worker) {
        s.pending = s.hints;
        s.busy = true;
        cz_waitq_wake_one(&s.wake);
        cz_yield(); /* launch the first read before drawing */
    } else {
        fill(&s.hints, true, false);
    }
    return true;
}

bool sd_stream_prepare(void) { return prepare(false); }
bool sd_stream_prepare_partial(void) { return prepare(true); }

/* The maximum is an exact version for a fixed range. A replacement of
 * even its oldest page receives a number newer than the previous maximum.
 * stamp == 0 excludes evicted, pending and failed reads via find_page. */
static inline u64 resolve_range(u32 offset, u32 length, int *slots)
{
    if (!s.ready || !valid(offset, length) || length > RUN*PAGE) return 0;
    if (s.ram) return s.ram_revision;
    unsigned first = offset/PAGE, end = (offset+length-1)/PAGE;
    u64 revision = 0;
    for (unsigned i = first; i <= end; ++i) {
        int j = find_page(i);
        if (j < 0 || !s.slot[j].pinned || s.slot[j].speculative) return 0;
        if (slots) slots[i-first] = j;
        if (s.slot[j].revision > revision) revision = s.slot[j].revision;
    }
    return revision;
}

u64 sd_stream_revision(u32 offset, u32 length)
{
    return resolve_range(offset, length, NULL);
}

const u8 *sd_stream_data(u32 offset, u32 length)
{
    int slots[RUN+1] = {0};
    u64 revision = resolve_range(offset, length, slots);
    if (!revision) return NULL;
    if (s.ram) return s.ram[offset/MAP_CELL_BYTES] + offset%MAP_CELL_BYTES;
    unsigned first = offset/PAGE, end = (offset+length-1)/PAGE;
    bool contiguous = true;
    for (unsigned i = 1; i <= end-first; ++i)
        if (slots[i]/BANK != slots[0]/BANK || slots[i] != slots[0] + (int)i) contiguous = false;
    if (contiguous) return slot_ptr(slots[0]) + offset%PAGE;
    /* Validation and multiple style passes often revisit the same chunk.
     * The immutable file guarantees identical bytes until close. Still
     * require current demand pins above, even on a scratch hit. */
    u8 *dst = s.scratch;
    if (optimize) {
        for (unsigned i = 0; i < CZ_ARRAY_SIZE(s.spans); ++i) {
            span_t *span = &s.spans[i];
            if (span->offset == offset && span->length == length && span->revision == revision)
                return s.scratch + span->start;
        }
        if (s.cursor + length > RUN*PAGE) s.cursor = 0;
        unsigned start = s.cursor;
        for (unsigned i = 0; i < CZ_ARRAY_SIZE(s.spans); ++i) {
            span_t *span = &s.spans[i];
            if (span->start < start+length && span->start+span->length > start)
                span->length = 0;
        }
        s.spans[s.next] = (span_t){offset, (u16)length, (u16)start, revision};
        s.next = (s.next+1) % CZ_ARRAY_SIZE(s.spans);
        s.cursor = (start+length+3u) & ~3u;
        dst += start;
    }
    s.stats.scatter_bytes += length;
    for (unsigned i = first, done = 0; i <= end; ++i) {
        unsigned skip = i == first ? offset%PAGE : 0;
        unsigned n = CZ_MIN(PAGE-skip, length-done);
        memcpy(dst+done, slot_ptr(slots[i-first]) + skip, n);
        done += n;
    }
    return dst;
}

void sd_stream_stats(sd_stream_stats_t *out)
{
    if (out) *out = s.stats;
}
