#include "tiles.h"
#include <cz/kernel.h>
#include <cz/mem.h>
#include <cz/vfs.h>
#include <string.h>

enum { PAGE_BYTES = 4096, SLOTS = 8, LIMIT = 192*1024, MAX_RECORD = 4+128*4 };

typedef struct {
    u64 used;
    u32 offset;
    u8 bytes[PAGE_BYTES];
} page_t;

typedef struct {
    page_t pages[SLOTS];
    u64 clock;
    u32 count, size;
    u8 index[];
} cache_t;

static cache_t *cache;
static cz_file_t *file;

static u32 le32(const u8 *p)
{
    return p[0] | ((u32)p[1]<<8) | ((u32)p[2]<<16) | ((u32)p[3]<<24);
}

static u32 offset(u32 i)
{
    return i == cache->count ? cache->size : le32(cache->index + 8*i + 4);
}

void cz_map_tiles_close(void)
{
    if (file) cz_close(file);
    if (cache) cz_free(cache);
    file = NULL;
    cache = NULL;
}

bool cz_map_tiles_open(void)
{
    cz_map_tiles_close();
    cz_file_t *f;
    if (cz_open("/sd/maps/tiles.bin", CZ_O_RDONLY, &f) < 0) return false;
    file = f;
    u8 header[8];
    if (cz_read(file, header, 8) != 8 || memcmp(header, "CZT1", 4)) goto fail;
    u32 count = le32(header+4);
    if (!count || count > LIMIT/12) goto fail;
    u32 bytes = count*8;
    i64 total = cz_fsize(file);
    if (total <= 8+bytes || total > 8+bytes+LIMIT) goto fail;
    cache = cz_calloc(1, sizeof(*cache) + bytes);
    if (!cache || cz_read(file, cache->index, bytes) != (ssize_t)bytes) goto fail;
    cache->count = count;
    cache->size = (u32)total-8-bytes;
    if (offset(0)) goto fail;
    for (u32 i = 0; i < count; ++i) {
        u32 mask = le32(cache->index+8*i);
        u32 start = offset(i), end = offset(i+1);
        if (!mask || mask >> 30 || end > cache->size || end <= start ||
            end-start < 12 || end-start > MAX_RECORD || (end & 3)) goto fail;
    }
    return true;
fail:
    cz_map_tiles_close();
    return false;
}

static const u8 *page_at(u32 base)
{
    page_t *oldest = cache->pages;
    for (int i = 0; i < SLOTS; ++i) {
        page_t *p = &cache->pages[i];
        if (p->used && p->offset == base) {
            p->used = ++cache->clock;
            return p->bytes;
        }
        if (p->used < oldest->used) oldest = p;
    }
    u32 address = 8 + 8*cache->count + base;
    u32 length = CZ_MIN(cache->size-base, (u32)PAGE_BYTES);
    if (cz_seek(file, address, CZ_SEEK_SET) != address ||
        cz_read(file, oldest->bytes, length) != (ssize_t)length) return NULL;
    oldest->used = ++cache->clock;
    oldest->offset = base;
    return oldest->bytes;
}

static const u8 *record_at(u32 pos, u32 length, u8 *scratch)
{
    u32 in_page = pos % PAGE_BYTES;
    const u8 *data = page_at(pos-in_page);
    if (!data) return NULL;
    u32 first = PAGE_BYTES-in_page;
    if (length <= first) return data+in_page;
    memcpy(scratch, data+in_page, first);
    data = page_at(pos+first);
    if (!data) return NULL;
    memcpy(scratch+first, data, length-first);
    return scratch;
}

static bool valid(const u8 *p, u32 length, int previous)
{
    int k = p[0], n = p[2];
    if (k < previous || k == 7 || k > 8 || n < 2 || n > 128 ||
        p[3] || length != 4u+4u*n || (k <= 3 && n < 3)) return false;
    if (k == 8 && (n != 2 || !p[1] || p[1] > 7)) return false;
    for (int i = 0; i < n; ++i) {
        const u8 *q = p + 4 + 4*i;
        int x = (i16)(q[0] | (q[1]<<8)), y = (i16)(q[2] | (q[3]<<8));
        if (x < -700 || x > 700 || y < -530 || y > 530) return false;
    }
    return true;
}

bool cz_map_tiles_draw(int west, int south, int east, int north,
                       void (*visit)(const u8 *record))
{
    if (!cache || !visit || east < west || north < south) return false;
    u32 mask = 0;
    for (int y = 0; y < 5; ++y) {
        int bottom = 256*y - 640;
        if (south >= bottom+256 || north < bottom) continue;
        for (int x = 0; x < 6; ++x) {
            int left = 256*x - 768;
            if (east >= left && west < left+256) mask |= 1u << (6*y+x);
        }
    }
    int previous = 1;
    u8 scratch[MAX_RECORD];
    for (u32 i = 0; i < cache->count; ++i) {
        if ((i & 127) == 127) cz_yield();
        if (!(mask & le32(cache->index+8*i))) continue;
        u32 start = offset(i), length = offset(i+1)-start;
        const u8 *record = record_at(start, length, scratch);
        if (!record || !valid(record, length, previous)) {
            cz_map_tiles_close();
            return false;
        }
        previous = record[0];
        visit(record);
    }
    return true;
}
