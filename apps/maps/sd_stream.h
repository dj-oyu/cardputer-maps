#pragma once
#include <cz/vfs.h>

/* Single renderer. The caller retains the open, page-aligned payload file,
 * but lends its cursor exclusively to this stream until close. */
enum { SD_STREAM_NONE = 0, SD_STREAM_SYNC = 1, SD_STREAM_ASYNC = 2 };
typedef struct {
    u32 reads, bytes, io_us;           /* all seek + read requests, including hints */
    u32 pref_reads, pref_bytes, pref_us;
    u32 hits, misses, pref_hits;       /* unique demand pages, pref_hits within hits */
    u32 evictions, wasted;             /* wasted = unused hinted pages evicted */
    u32 wait_us, errors, scatter_bytes; /* waiting for outstanding I/O, failed reads, span copies */
} sd_stream_stats_t;

/* Configure before opening. Persists across close, defaults to enabled. */
void sd_stream_optimize(bool enabled);
/* Bias eviction against short, expensive reads. Same lifetime as optimize. */
void sd_stream_retain(bool enabled);
/* Snapshot only. A pending read is not resident. Does not pin or refresh LRU. */
bool sd_stream_cached(u32 offset, u32 length);
bool sd_stream_open(cz_file_t *file, u32 bytes, int mode);
/* JPN1 addresses use a 64 MiB virtual span per neighbouring cell. */
enum { MAP_CELL_BYTES = 64*1024*1024, MAP_CELLS = 9 };
typedef struct { cz_file_t *file; u32 base, size; } sd_cell_t;
bool sd_stream_cells(const sd_cell_t *cells, int mode);
bool sd_stream_ram(const sd_cell_t *cells, u8 *const *payload);
void sd_stream_close(void);
void sd_stream_begin(void);
/* Add actual ranges before hints where possible. At most 256 distinct
 * demand pages, allocated in banks of 64. Extra hints are silently dropped. */
bool sd_stream_need(u32 offset, u32 length, bool speculative);
bool sd_stream_prepare(void);
/* Keep healthy pinned pages when a demand read fails. Missing ranges
 * still return NULL and revision zero. Used only by the map renderer. */
bool sd_stream_prepare_partial(void);
/* After prepare, return a nonzero revision for a readable range, or zero
 * if unavailable. Stable across hits, changes whenever any backing page
 * is reloaded. Compare only for the same immutable pack and chunk index. */
u64 sd_stream_revision(u32 offset, u32 length);
/* Only after prepare. Up to 32768 bytes, borrowed until the next data
 * call, begin or close. Do not pass this storage directly to a GPU job. */
const u8 *sd_stream_data(u32 offset, u32 length);
void sd_stream_drain(void);
void sd_stream_stats(sd_stream_stats_t *out);  /* cumulative since open */
