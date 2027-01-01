/* Shared city renderer for installed CMP1 packs. */
#include "sd_stream.h"
static bool *selected;
static u8 *draw_passes;
static u16 *building_order;
static u64 *validated;
/* ZIP rows can change slot, order and bounds between frames. Keep their
 * source row number (including rows skipped by the neighbour filter). */
static u16 *zip_rows;
static cz_file_t *city_file;
static unsigned stream_mode = 2, prepare_us, visible_chunks, building_triangles, stream_failures,
                dma_seen;
static bool force_detail, have_previous, stream_buildings;
static bool adaptive_lod = true;
static bool reference_lod;
static unsigned lod_reused;
static unsigned triple_seen;
static cz_map_view_t previous_view;
static u8 *idx, *chunk_bounds;

static u32 crc_table[256];
static u32 crc(const u8 *p, unsigned n) {
    u32 v = ~0u;
    while (n--)
        v = crc_table[(v ^ *p++) & 255] ^ (v >> 8);
    return ~v;
}
static u16 r16(const u8 *p) { return p[0] + 256u * p[1]; }
static u32 r32(const u8 *p) { return r16(p) + 65536u * r16(p + 2); }
static bool read_exact_file(const char *path, u8 *p, unsigned n) {
    cz_file_t *f;
    if (cz_open(path, CZ_O_RDONLY, &f) < 0)
        return false;
    bool ok = cz_fsize(f) == n && cz_read(f, p, n) == n;
    cz_close(f);
    return ok;
}

static void zip_stop(void);
static void zip_clear(void);
#include "pack.inc"

static sd_cell_t neighbours[MAP_CELLS];
static u8 *jp_data[MAP_CELLS];
static unsigned jp_ram;
#include "zip_cell.inc"
#include "zip_cache.inc"
#include "zip_worker.inc"
static int shift_x[MAP_CELLS],shift_y[MAP_CELLS];
static int jp_slot(int x,int y)
{
    if (!x && !y) return 0;
    int s=(y+1)*3+x+1;
    return s<4 ? s+1 : s;
}

#include "zip_view.inc"
static void visible_reset(void);
static unsigned mounted_mask, centre_entries;
static bool warm_pending;

static void close_stream(void) {
    visible_reset();
    warm_pending=false;
    mounted_mask=centre_entries=0;
    if (jp_data[0]) {
        zip_predict(0,0,0,0);
        sd_stream_close();
    }
    for (int i=0;i<MAP_CELLS;i++) {
        zip_release(jp_data[i]);
        jp_data[i]=NULL;
    }
    jp_ram=0;
    if (city_file) {
        sd_stream_close();
        cz_close(city_file);
    }
    for (int i=1;i<MAP_CELLS;i++)
        if (neighbours[i].file) cz_close(neighbours[i].file);
    memset(neighbours,0,sizeof neighbours);
    cz_free(validated);
    validated = NULL;
    cz_free(zip_rows);
    zip_rows=NULL;
    cz_free(idx);
    idx = chunk_bounds = NULL;
    city_file = NULL;
    active = -1;
}
static void init_crc(void) {
    /* Only the map thread initializes this, before the first ZIP job.
     * Later opens may overlap another core reading the same table. */
    static bool ready;
    if (ready) return;
    for (unsigned i = 0; i < 256; i++) {
        u32 x = i;
        for (int k = 0; k < 8; k++)
            x = (x >> 1) ^ ((x & 1) ? 0xedb88320u : 0);
        crc_table[i] = x;
    }
    ready = true;
}

/* Append the visible border of a neighbour to the central cell. Offsets
 * stay relative to the source file until the cache actually needs a page. */
static bool append_cell(const u8 *r, int dx, int dy, unsigned *used)
{
    if (!r) return false;
    unsigned n=r32(r+12), bytes=r32(r+16), pos=r32(r+8);
    if (!n || n>65535 || !bytes || bytes>MAP_CELL_BYTES || bytes%4096 ||
        r32(r+4)>=64 || pos>0x50000000u || (!jp_zip && pos%4096)) return false;
    int slot=jp_slot(dx,dy);
    int sx=(int)round(dx*2783*cos(pack->grid.lat_e7*(3.141592653589793/1800000000.0))*8);
    int sy=dy*22188;
    cz_file_t *file=NULL;
    unsigned base=pos+((38*n+4095u)&~4095u), start=*used;
    u8 *tmp=NULL, *payload=NULL;
    const u8 *meta;
    if (jp_zip) {
        if (bytes>80u*1024*1024-jp_ram) return false;
        meta=zip_acquire(r,&payload);
        if (!meta) return false;
        base=0;
    } else {
        char path[64];
        snprintf(path,sizeof path,"/sd/maps/japan/g%03u.bin",r32(r+4));
        if (cz_open(path,CZ_O_RDONLY,&file)<0) return false;
        tmp=cz_malloc(38*n);
        if (!tmp || cz_fsize(file)>0x7fffffff || base+bytes>cz_fsize(file) ||
            cz_seek(file,pos,CZ_SEEK_SET)!=pos || cz_read(file,tmp,38*n)!=38*n ||
            crc(tmp,32*n)!=r32(r+20) || crc(tmp+32*n,6*n)!=r32(r+24)) goto fail;
        meta=tmp;
    }
    for (unsigned i=0;i<n;i++) {
        const u8 *q=meta+32*i, *b=meta+32*n+6*i;
        i16 xy[2];
        bool shifted=q[8]==7 && slot;
        u32 size=r32(q+24),off=r32(q+20);
        if (!size || size>32768 || size>bytes || off>bytes-size ||
            (q[8]!=1 && q[8]!=7) || (q[8]==7 ? q[9]!=255 : q[9]>3)) goto fail;
        for (int a=0;a<2;a++)
            if ((i32)r32(q+a*4)<-9 || (i32)r32(q+a*4)>9) goto fail;
        if (shifted) {
            int x=(i16)r16(b)+sx/8,y=(i16)r16(b+2)+sy/8;
            int pad=520+r16(b+4);
            if (x<pack->grid.west-pad || x>pack->grid.east+pad ||
                y<pack->grid.south-pad || y>pack->grid.north+pad) continue;
            if (x < -32768 || x>32767 || y < -32768 || y>32767) goto fail;
            xy[0]=(i16)x;
            xy[1]=(i16)y;
        }
        if (*used>=65535) goto fail;
        u8 *dst=idx+32*(*used), *bounds=chunk_bounds+6*(*used);
        __builtin_memcpy(dst,q,32);
        dst[11]=(u8)slot;
        if (zip_rows) zip_rows[*used]=(u16)i;
        off+=slot*MAP_CELL_BYTES;
        __builtin_memcpy(dst+20,&off,4);
        __builtin_memcpy(bounds,b,6);
        if (shifted) __builtin_memcpy(bounds,xy,4);
        ++*used;
    }
    neighbours[slot]=(sd_cell_t){file,base,bytes};
    jp_data[slot]=payload;
    if (payload) jp_ram+=bytes;
    shift_x[slot]=sx;
    shift_y[slot]=sy;
    cz_free(tmp);
    return true;
fail:
    *used=start;
    cz_free(tmp);
    zip_release(payload);
    if (file) cz_close(file);
    return false;
}

static bool mount_stream(void) {
    if (pack==&packs[NATIONAL]) {
        unsigned x=pack->grid.lon_e7/250000,y=pack->grid.lat_e7/250000,n=0;
        idx=cz_malloc(44u*65535);
        if (!idx) return false;
        chunk_bounds=idx+32u*65535;
        if (jp_zip) zip_rows=cz_malloc(65535u*sizeof(*zip_rows));
        if (!append_cell(jp_find(x,y),0,0,&n)) goto bad;
        city_file=neighbours[0].file;
        if (jp_zip) {
            /* The final camera is installed after switching packs. Resolve
             * additional cells only when preparing the actual first view. */
            centre_entries=n;
            mounted_mask=1;
            warm_pending=true;
        } else {
            for (int dy=-1;dy<=1;dy++) for (int dx=-1;dx<=1;dx++)
                if (dx || dy) append_cell(jp_find(x+dx,y+dy),dx,dy,&n);
        }
        pack->entries=n;
        selected=(bool *)(idx+38u*65535);
        draw_passes=idx+39u*65535;
        building_order=(u16 *)(void *)(idx+40u*65535);
        if (!jp_zip) validated=cz_calloc(n,sizeof(*validated));
        stream_buildings=false;
        for (unsigned i=0;i<n;i++) if (idx[32*i+8]==7) stream_buildings=true;
        if (jp_zip) {
            if (!sd_stream_ram(neighbours,jp_data)) goto bad;
        } else if (!sd_stream_cells(neighbours,stream_mode)) goto bad;
        have_previous=false;
        stream_failures=0;
        return true;
    }
    unsigned bytes=pack->bytes;
    stream_buildings=false;
    idx=cz_malloc(44u * pack->entries);
    if (!idx) return false;
    chunk_bounds=idx+32*pack->entries;
    selected=(bool *)(idx+38*pack->entries);
    draw_passes=idx+39*pack->entries;
    building_order=(u16 *)(void *)(idx+40*pack->entries);
    /* Optional per-entry memo. A tight heap still permits full validation. */
    validated=cz_calloc(pack->entries, sizeof(*validated));
    if (!read_exact_file(pack_path("map.idx"),idx,32*pack->entries) ||
        crc(idx,32*pack->entries)!=pack->index_crc ||
        !read_exact_file(pack_path("bounds.bin"),chunk_bounds,6*pack->entries) ||
        crc(chunk_bounds,6*pack->entries)!=pack->bounds_crc) goto bad;
    for (unsigned i=0;i<pack->entries;i++) {
        const u8 *q=idx+32*i;
        unsigned size=r32(q+24);
        if (q[8]==7) stream_buildings=true;
        if (!size || size>32768 || size>bytes || r32(q+20)>bytes-size ||
            (q[8]!=1 && q[8]!=2 && q[8]!=7) ||
            (q[8]==2 ? q[9]!=255 : q[9]>3)) goto bad;
        for (int axis=0;axis<2;axis++) {
            i64 delta=(i64)(i32)r32(q+4*axis)*32768-(axis?pack->y:pack->x);
            if (delta < -300000 || delta > 300000) goto bad;
        }
    }
    if (cz_open(pack_path("d0000.bin"),CZ_O_RDONLY,&city_file)<0) goto bad;
    if (!sd_stream_open(city_file,bytes,stream_mode)) goto bad;
    have_previous = false;
    stream_failures = 0;
    return true;
bad:
    close_stream();
    return false;
}
static int chunk_origin(const u8 *q, int a) {
    /* Extract the even or odd lane of the interleaved tile number. */
    unsigned bits = (q[10] >> a) & 0x55u;
    bits = (bits | (bits >> 1)) & 0x33u;
    int v = (int)((bits | (bits >> 2)) & 15u);
    return (int)r32(q + a * 4) * 32768 + v * 2048 - (a ? pack->y : pack->x) +
           (active==NATIONAL ? (a ? shift_y[q[11]] : shift_x[q[11]]) : 0);
}

static bool in_view(unsigned i, bool city, cz_map_point_t c, cz_map_point_t d) {
    u8 *q = idx + 32 * i;
    int x,y,z,pad;
    if (q[8] == 7) {
        if (!city)
            return false;
        x = (i16)r16(chunk_bounds + 6 * i);
        y = (i16)r16(chunk_bounds + 6 * i + 2);
        z = 0;
        pad = r16(chunk_bounds + 6 * i + 4);
    } else {
        x = chunk_origin(q, 0) / 8;
        y = chunk_origin(q, 1) / 8;
        z = 256;
        pad = q[8] == 2 ? 16 * cz_map_mpp4(cz_map_view.mpp) : 2;
    }
    if (x > c.east + d.east + pad || x + z < c.east - d.east - pad ||
        y > c.north + d.north + pad || y + z < c.north - d.north - pad)
        return false;
    return true;
}

#include "zip_visible.inc"

/* A new mask changes only the view-local neighbour records. The central
 * records and their validation stamps stay intact. The RAM stream borrows
 * these arrays, so edits happen strictly between frames. */
static void mount_visible(void)
{
    unsigned mask=zip_view_mask(&pack->grid);
    if (mask==mounted_mask) return;
    visible_reset();
    for (int slot=1;slot<MAP_CELLS;slot++) {
        zip_release(jp_data[slot]);
        jp_data[slot]=NULL;
        neighbours[slot]=(sd_cell_t){0};
    }
    jp_ram=neighbours[0].size;
    unsigned x=pack->grid.lon_e7/250000,y=pack->grid.lat_e7/250000;
    unsigned n=centre_entries;
    for (int dy=-1;dy<=1;dy++) for (int dx=-1;dx<=1;dx++)
        if ((dx || dy) && (mask & (1u<<jp_slot(dx,dy))))
            append_cell(jp_find(x+dx,y+dy),dx,dy,&n);
    if (validated)
        memset(validated+centre_entries,0,(n-centre_entries)*sizeof(*validated));
    pack->entries=n;
    stream_buildings=false;
    for (unsigned i=0;i<n;i++) if (idx[32*i+8]==7) { stream_buildings=true; break; }
    mounted_mask=mask;
}

void cz_map_after_present(void)
{
    if (warm_pending && jp_data[0] && have_previous) {
        warm_pending=false;
        const cz_map_grid_t *g=&pack->grid;
        int x=g->lon_e7/250000, y=g->lat_e7/250000;
        /* Prefer the side closest to the viewport while stationary. */
        cz_map_point_t d=cz_map_extent(168,CZ_MAP_HALF_H+8), c=cz_map_view.center;
        int left=c.east-d.east-g->west, right=g->east-c.east-d.east;
        int bottom=c.north-d.north-g->south, top=g->north-c.north-d.north;
        int dx=0,dy=0;
        if (CZ_MIN(left,right)<CZ_MIN(bottom,top)) dx=left<right?-1:1;
        else dy=bottom<top?-1:1;
        zip_warm(x,y);
        /* Stationary views warm only the eight immediate neighbours. */
        zip_prioritize(jp_find(x+dx,y+dy));
    }
}

/* At 2 m/px the extra geometry is cheap enough to avoid a cold LOD switch.
 * Require the whole finer view, including labels, to fit without any reads.
 * Never splice different levels across tile boundaries. Prefer the normal
 * level when both are warm. Repeat this decision for the predicted viewport
 * so crossing the edge of the cached area prefetches the usual level. */
static bool reuse_detail(bool city, cz_map_point_t c, cz_map_point_t d) {
    bool have_detail = false, normal_miss = false;
    for (unsigned i = 0; i < pack->entries; ++i) {
        const u8 *q = idx + 32 * i;
        unsigned level = q[9];
        if (level != 0 && level != 255 && (level != 1 || normal_miss))
            continue;
        if (!in_view(i, city, c, d))
            continue;
        bool cached = sd_stream_cached(r32(q + 20), r32(q + 24));
        if (level == 1)
            normal_miss = !cached;
        else if (!cached)
            return false;
        else if (level == 0)
            have_detail = true;
    }
    return have_detail && normal_miss;
}

/* JPN1 stores each full building once. Reduce only the visible radius if
 * the pinned pages for that view exceed the available cache. */
static int building_radius;
static bool select_tiles(bool city, cz_map_point_t c, bool speculative) {
    cz_map_point_t d = cz_map_extent(168, CZ_MAP_HALF_H + 8);
    int lod = force_detail           ? 0
              : cz_map_view.mpp <= 1 ? 0
              : cz_map_view.mpp == 2 ? 1
              : cz_map_view.mpp == 4 ? 2
                                     : 3;
    if (lod == 1 && reference_lod)
        lod = 0;
    else if (lod == 1 && !jp_data[0] && adaptive_lod && reuse_detail(city, c, d)) {
        lod = 0;
        if (!speculative)
            lod_reused = 1;
    }
    for (unsigned k=0;k<visible_count;k++) {
        unsigned i=visible_index(k);
        u8 *q = idx + 32 * i;
        if (!speculative)
            selected[i] = false;
        if (q[9] != 255 && q[9] != lod)
            continue;
        if (!in_view(i, city, c, d))
            continue;
        if (q[8]==7 && building_radius) {
            int x=(i16)r16(chunk_bounds+6*i)-c.east;
            int y=(i16)r16(chunk_bounds+6*i+2)-c.north;
            if (x < -building_radius || x > building_radius ||
                y < -building_radius || y > building_radius) continue;
        }
        if (speculative && selected[i])
            continue;
        if (!sd_stream_need(r32(q + 20), r32(q + 24), speculative))
            return false;
        if (!speculative) {
            selected[i] = true;
            visible_chunks++;
        }
    }
    return true;
}
/* Bounds-check variable records before handing any bytes to GL. */
static bool validate_chunk(unsigned i, const u8 *a, u32 len) {
    if (!a || len < 8 || crc(a, len) != r32(idx + 32 * i + 28))
        return false;
    int layer = idx[32 * i + 8];
    if (memcmp(a, layer == 1 ? "GEO2" : layer == 2 ? "LBL2" : "B3D2", 4))
        return false;
    unsigned count = r16(a + 4);
    a += 8;
    len -= 8;
    draw_passes[i] = 0;
    while (count--) {
        if (len < 16)
            return false;
        unsigned size;
        if (layer == 2) {
            if (a[14] > 96)
                return false;
            size = 16 + a[14];
            draw_passes[i] = 128;
        } else if (layer == 7) {
            if (len < 20)
                return false;
            unsigned n = r16(a + 16), nt = r16(a + 18);
            size = 20 + 6 * n + 8 * nt;
            if (size > len || n > 2048 || !n || !nt ||
                (i64)(i32)r32(a+8)-pack->x < -300000 || (i64)(i32)r32(a+8)-pack->x > 300000 ||
                (i64)(i32)r32(a+12)-pack->y < -300000 || (i64)(i32)r32(a+12)-pack->y > 300000)
                return false;
            for (unsigned v = 0; v < nt; v++)
                for (int h = 0; h < 3; h++)
                    if (r16(a + 20 + 6 * n + 8 * v + 2 * h) >= n)
                        return false;
            draw_passes[i] = 64;
        } else {
            unsigned n = a[14], nt = a[15];
            size = 16 + 4 * n + nt * 3;
            if (layer != 1 || a[10] < 1 || a[10] > 6 || size > len || n > 128)
                return false;
            for (unsigned j = 0; j < nt * 3; j++)
                if (a[16 + n * 4 + j] >= n)
                    return false;
            draw_passes[i] |= 1u << (a[10] - 1);
        }
        size = (size + 3) & ~3u;
        if (size > len)
            return false;
        len -= size;
        a += size;
    }
    return !len;
}
/* A revision identifies the bytes of this range while pinned. The
 * immutable index fixes its offset, length, CRC and layer for this mount.
 * Only publish the revision after every record and index has passed. */
static bool validate_selected(unsigned i) {
    const u8 *q = idx + 32*i;
    u32 offset = r32(q + 20), len = r32(q + 24);
    u64 revision = 0;
    u8 *proof=NULL;
    if (zip_rows) {
        /* Only JPZ1 uses this path. Its view-local slot and translated
         * offset never change the bytes, CRC, layer or validation origin.
         * Bits 0..6 encode road/building passes; bit 7 means checked. */
        if (!sd_stream_revision(offset,len)) return false;
        unsigned slot=q[11];
        proof=jp_data[slot]+neighbours[slot].size+zip_rows[i];
        if (*proof) {
            draw_passes[i]=*proof & 127;
            return true;
        }
    }
    if (validated) {
        revision = sd_stream_revision(offset, len);
        if (!revision)
            return false;
        if (validated[i] == revision)
            return true;
        validated[i] = 0;
    }
    if (!validate_chunk(i, sd_stream_data(offset, len), len))
        return false;
    if (proof) *proof=128|draw_passes[i];
    if (validated)
        validated[i] = revision;
    return true;
}

#ifdef CZ_MAP_DMA_PROBE
extern bool map_sd_dma_active(void);
extern bool map_spi_dma_active(void);
#endif
/* Missing chunks must not suppress healthy neighbours. Keep the first
 * index for each damaged cell so we can mark it after GL composition. */
static unsigned damaged[64], damaged_count;
static bool view_unavailable;
static bool prepare_view(bool city) {
    damaged_count=0;
    view_unavailable=true;
    u64 t = cz_time_us();
    visible_chunks = building_triangles = dma_seen = triple_seen = lod_reused = 0;
    if (jp_data[0]) mount_visible();
    sd_stream_begin();
    cz_map_point_t c = cz_map_view.center;
    visible_prepare(pack->entries,c,cz_map_extent(168,CZ_MAP_HALF_H+8));
    building_radius=0;
    if (!select_tiles(city,c,false)) {
        if (active!=NATIONAL || !city) return false;
        for (building_radius=640;;building_radius/=2) {
            sd_stream_begin();
            visible_chunks=0;
            if (select_tiles(building_radius!=0,c,false)) break;
            if (!building_radius) return false;
        }
    }
    if (jp_data[0]) {
        /* Predict in map metres after rotation. The initial warm-up
         * is scheduled only once the first frame has been presented. */
        const cz_map_grid_t *g=&pack->grid;
        int dx=have_previous ? c.east-previous_view.center.east : 0;
        int dy=have_previous ? c.north-previous_view.center.north : 0;
        int x=0,y=0;
        if (dx || dy) {
            x=(dx>0 && c.east>=g->east-900)-(dx<0 && c.east<=g->west+900);
            y=(dy>0 && c.north>=g->north-900)-(dy<0 && c.north<=g->south+900);
        }
        if (dx || dy)
            zip_predict(g->lon_e7/250000,g->lat_e7/250000,x,y);
    } else if (stream_mode && have_previous && previous_view.mpp == cz_map_view.mpp &&
        previous_view.sine == cz_map_view.sine && previous_view.cosine == cz_map_view.cosine) {
        int dx = c.east - previous_view.center.east, dy = c.north - previous_view.center.north;
        if ((dx || dy) && dx >= -256 && dx <= 256 && dy >= -256 && dy <= 256) {
            cz_map_point_t next = {c.east + dx, c.north + dy};
            if (!select_tiles(city, next, true))
                return false;
        }
    }
    previous_view = cz_map_view;
    have_previous = true;
    if (!sd_stream_prepare_partial())
        return false;
    prepare_us = cz_time_us() - t;
    for (unsigned k=0;k<visible_count;k++) {
        unsigned i=visible_index(k);
        if (!selected[i] || validate_selected(i)) continue;
        selected[i]=false;
        stream_failures++;
        unsigned j=0;
        for (;j<damaged_count;j++) {
            const u8 *a=idx+32*i, *b=idx+32*damaged[j];
            if (!memcmp(a,b,8) && a[10]==b[10]) break;
        }
        if (j==damaged_count && j<CZ_ARRAY_SIZE(damaged)) damaged[damaged_count++]=i;
    }
    if (visible_chunks && damaged_count) {
        unsigned i=0;
        while (i<visible_count && !selected[visible_index(i)]) ++i;
        if (i==visible_count) return false;
    }
    view_unavailable=false;
    return true;
}
static cz_map_pixel_t project_point(int x, int y, int h) {
    cz_map_view_t *v = &cz_map_view;
    x -= 8 * v->center.east;
    y -= 8 * v->center.north;
    int units = 2 * cz_map_mpp4(v->mpp); /* CMP1 coordinates are in eighths of a metre. */
    return (cz_map_pixel_t){160 + (((i64)x * v->cosine - (i64)y * v->sine) / 16384 + h / 6) / units,
                            CZ_MAP_CY - (((i64)x * v->sine + (i64)y * v->cosine) / 16384 + h / 2) / units};
}
/* Chunk radii include height in every direction. Before submitting a
 * building, reject it only if every vertex lies beyond the same edge.
 * Leave two pixels for shader rounding. The common in-view case takes
 * one vertex, and a mesh spanning the viewport still goes through. */
static bool mesh_outside(const u8 *xyz, unsigned n, int east, int north)
{
    const cz_map_view_t *v = &cz_map_view;
    const int units = 2 * cz_map_mpp4(v->mpp);
    /* Integer projection truncates towards zero. Compare at the first
     * excluded pixel on each side, before dividing by the pixel scale. */
    const int right = 163 * units;
    const int top = (CZ_MAP_CY - CZ_MAP_TOP + 3) * units;
    const int bottom = (CZ_MAP_BOTTOM - CZ_MAP_CY + 3) * units;
    east -= 8 * v->center.east;
    north -= 8 * v->center.north;
    unsigned sides = 15;
    for (unsigned i = 0; i < n; ++i, xyz += 6) {
        i64 x = east + (i16)r16(xyz), y = north + (i16)r16(xyz + 2);
        int h = (i16)r16(xyz + 4);
        i64 dx = (x * v->cosine - y * v->sine) / 16384 + h / 6;
        i64 dy = (x * v->sine + y * v->cosine) / 16384 + h / 2;
        sides &= (dx <= -right) | ((dx >= right) << 1) |
                 ((dy >= top) << 2) | ((dy <= -bottom) << 3);
        if (!sides)
            return false;
    }
    return true;
}

/* Render far buildings first for the oblique projection, independently
 * of their SD block and current compass bearing. */
static unsigned building_count, drawn_count;
static int view_depth(unsigned i) {
    int x = (i16)r16(chunk_bounds + 6*i), y = (i16)r16(chunk_bounds + 6*i + 2);
    return x*cz_map_view.sine + y*cz_map_view.cosine;
}

/* Sort signed depth descending. Flipping every bit except the sign bit
 * gives an ascending unsigned key, including for negative depths. */
static inline unsigned depth_byte(unsigned i, unsigned shift, bool north_up) {
    if (north_up)
        return ((r16(chunk_bounds + 6*i + 2) ^ 0x7fffu) >> shift) & 255u;
    return (((u32)view_depth(i) ^ 0x7fffffffu) >> shift) & 255u;
}

static void order_buildings(void) {
    building_count = drawn_count = 0;
    unsigned limit=jp_data[0] ? visible_count : pack->entries;
    for (unsigned k=0;k<limit;k++) {
        unsigned i=visible_index(k);
        if (selected[i] && idx[32*i + 8] == 7)
            building_order[building_count++] = (u16)i;
    }
    if (building_count < 2)
        return;

    /* CMP1 limits entries to 65535. The original four bytes per entry
     * hold two u16 lists, and even the final prefix sum fits in u16.
     * Stable low-to-high passes preserve pack order for equal depths.
     * An even number of swaps leaves the result at the original address. */
    u16 *src = building_order, *dst = building_order + pack->entries;
    /* Positive scaling preserves signed Y order, including ties. */
    bool north_up = !cz_map_view.sine && cz_map_view.cosine > 0;
    for (unsigned shift = 0; shift < (north_up ? 16u : 32u); shift += 8) {
        u16 next[256] = {0};
        for (unsigned j = 0; j < building_count; ++j)
            ++next[depth_byte(src[j], shift, north_up)];
        unsigned base = 0;
        for (unsigned k = 0; k < 256; ++k) {
            unsigned n = next[k];
            next[k] = (u16)base;
            base += n;
        }
        for (unsigned j = 0; j < building_count; ++j) {
            u16 i = src[j];
            dst[next[depth_byte(i, shift, north_up)]++] = i;
        }
        u16 *swap = src;
        src = dst;
        dst = swap;
    }
}

static cz_map_pixel_t projected_vertices[2048];
#if __has_include(<cz/smp.h>)
#include <cz/smp.h>
#endif

/* The map thread owns the camera and the sorted list until the join.
 * Each item reads only pinned geometry and writes distinct verdicts. */
enum { MESH_BATCH = 512, MESH_GROUP = 32 };
static struct mesh_ref {
    const u8 *xyz;
    int east, north;
    u16 nv, nt;
} meshes[MESH_BATCH];
static bool outside[MESH_BATCH];

static void project_meshes(void *arg, int item, int core)
{
    (void)core;
    unsigned first = item * MESH_GROUP;
    unsigned end = CZ_MIN(first + MESH_GROUP, *(const unsigned *)arg);
    for (unsigned i = first; i < end; ++i) {
        const struct mesh_ref *m = &meshes[i];
        outside[i] = mesh_outside(m->xyz, m->nv, m->east, m->north);
    }
}

static bool submit_meshes(unsigned n)
{
    unsigned groups = (n + MESH_GROUP - 1) / MESH_GROUP;
#if __has_include(<cz/smp.h>)
    if (groups > 1)
        cz_parallel_for(groups, project_meshes, &n);
    else
#endif
        for (unsigned i = 0; i < groups; ++i) project_meshes(&n, i, 0);

    /* GL stays on the caller, in stable depth order. */
    for (unsigned i = 0; i < n; ++i) {
        if (outside[i]) continue;
        const struct mesh_ref *m = &meshes[i];
        int vx = m->east, vy = m->north;
        unsigned nv = m->nv, nt = m->nt, before = building_triangles;
        const u8 *xyz = m->xyz, *a = xyz + 6 * nv;
        if (!map_mesh(xyz, a, nt, vx, vy))
            return false;
#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
        cz_map_pixel_t *p = projected_vertices;
        /* Legacy visible triangle statistics only. */
        for (unsigned j = 0; j < nv; j++, xyz += 6)
            p[j] = project_point(vx + (i16)r16(xyz), vy + (i16)r16(xyz + 2),
                                 (i16)r16(xyz + 4));
        for (unsigned j = 0; j < nt; j++) {
            const u8 *f = a + 8 * j;
            cz_map_pixel_t t[3] = {p[r16(f)], p[r16(f + 2)], p[r16(f + 4)]};
            if (((t[1].x - t[0].x) * (t[2].y - t[0].y) ==
                     (t[2].x - t[0].x) * (t[1].y - t[0].y) ||
                 (t[0].y < CZ_MAP_TOP && t[1].y < CZ_MAP_TOP && t[2].y < CZ_MAP_TOP) ||
                 (t[0].y >= CZ_MAP_BOTTOM && t[1].y >= CZ_MAP_BOTTOM && t[2].y >= CZ_MAP_BOTTOM) ||
                 (t[0].x < 0 && t[1].x < 0 && t[2].x < 0) ||
                 (t[0].x >= 320 && t[1].x >= 320 && t[2].x >= 320)))
                continue;
            building_triangles++;
        }
#else
        building_triangles += nt;
#endif
        drawn_count += building_triangles != before;
    }
    return true;
}

static bool draw_stream(bool city) {
    if (!prepare_view(city))
        return false;
    cz_map_pixel_t *p = projected_vertices;
    order_buildings();
    struct label_box { int left, right, top; } boxes[16];
    unsigned nlabels = 0;
    int m4 = cz_map_mpp4(cz_map_view.mpp);
    used_v3d = false;
    for (int pass = 1; pass <= 8; pass++) {
        if (pass == 5 && !buildings_begin())
            return false;
        if (pass == 7 && building_count && !map_gl_terrain(&cz_map_view, 0))
            return false;
        if (pass == 8) {
            if (!buildings_flush())
                return false;
            used_v3d = city;
        }
        unsigned pending = 0;
        unsigned limit = pass == 7 ? building_count : visible_count;
        for (unsigned slot = 0; slot < limit; slot++) {
            unsigned i = pass == 7 ? building_order[slot] : visible_index(slot);
            if (!selected[i] || !(draw_passes[i] & (1u << (pass - 1))))
                continue;
            u8 *q = idx + 32 * i;
            if (q[8] != (pass < 7 ? 1 : pass == 7 ? 7 : 2))
                continue;
            int x = 0, y = 0;
            if (pass != 7) {
                x = chunk_origin(q, 0);
                y = chunk_origin(q, 1);
            }
            const u8 *a = sd_stream_data(r32(q + 20), r32(q + 24));
            if (!a)
                return false;
#ifdef CZ_MAP_DMA_PROBE
            if (!triple_seen && map_sd_dma_active()) {
                dma_seen = 1;
                if (map_spi_dma_active())
                    triple_seen = 1;
            }
#endif
            unsigned count = r16(a + 4);
            a += 8;
            while (count--) {
                if (pass == 8) {
                    cz_map_pixel_t at = project_point(x + r16(a + 8), y + r16(a + 10), 0);
                    char s[97] = {0};
                    memcpy(s, a + 16, a[14]);
                    int w = cz_gfx_text_width(s, &cz_font_6x8);
                    int left = at.x - w / 2, right = left + w;
                    if (left < 177 && right > 143 && at.y > CZ_MAP_CY - 23 && at.y < CZ_MAP_CY + 16)
                        at.y = CZ_MAP_CY + 19;
                    bool fits = w > 0 && left >= 3 && right <= 317 && at.y > CZ_MAP_TOP + 2 &&
                                at.y < CZ_MAP_BOTTOM - 20 && (at.y >= 41 || right < 242) &&
                                (at.y >= 33 || left > 144) && (at.y < 138 || left > 69);
                    for (unsigned j = 0; fits && j < nlabels; ++j)
                        if (left < boxes[j].right + 4 && right + 4 > boxes[j].left &&
                            at.y < boxes[j].top + 11 && at.y + 11 > boxes[j].top)
                            fits = false;
                    if (fits && nlabels < CZ_ARRAY_SIZE(boxes)) {
                        boxes[nlabels++] = (struct label_box){left, right, at.y};
                        cz_gfx_text(left, at.y, s, &cz_font_6x8, CZ_RGB(36, 63, 72), CZ_WHITE);
                    }
                    a += (16 + a[14] + 3) & ~3;
                    continue;
                }
                if (pass == 7) {
                    int vx = (int)r32(a + 8) - pack->x, vy = (int)r32(a + 12) - pack->y;
                    if (active==NATIONAL) {
                        vx+=shift_x[q[11]];
                        vy+=shift_y[q[11]];
                    }
                    unsigned nv = r16(a + 16), nt = r16(a + 18);
                    if (nv > 2048)
                        return false;
                    const u8 *xyz = a + 20;
                    meshes[pending++] = (struct mesh_ref){xyz, vx, vy, nv, nt};
                    a = xyz + 6 * nv + 8 * nt + 2 * (nv & 1);
                    /* A file-backed scratch span expires on the next data call. */
                    if (pending == MESH_BATCH || (!jp_data[0] && !count)) {
                        if (!submit_meshes(pending)) return false;
                        pending = 0;
                    }
                    continue;
                }
                int nv = a[14], nt = a[15];
                const u8 *v = a + 16, *f = v + 4 * nv;
                int style = a[10];
                a = f + ((nt * 3 + 3) & ~3);
                if (style != pass)
                    continue;
                for (int j = 0; j < nv; j++, v += 4)
                    p[j] = project_point(x + r16(v), y + r16(v + 2), 0);
                if (nt) {
                    cz_color_t col = pass == 1   ? CZ_RGB(167, 211, 157)
                                     : pass == 2 ? CZ_RGB(116, 193, 228)
                                                 : CZ_RGB(211, 207, 197);
                    for (int j = 0; j < nt; j++, f += 3) {
                        cz_map_pixel_t t[3] = {p[f[0]], p[f[1]], p[f[2]]};
                        cz_map_fill(t, 3, col, 255);
                    }
                } else
                    for (int j = 1; j < nv; j++) {
                        if (pass == 4)
                            cz_gfx_line_w(p[j - 1].x, p[j - 1].y, p[j].x, p[j].y, 1,
                                          CZ_RGB(149, 141, 142));
                        else if (!road_quad(p[j - 1], p[j], CZ_MIN(12, 1 + (pass == 5 ? 20 : 40) / m4), pass == 6))
                            return false;
                    }
            }
        }
        if (pending && !submit_meshes(pending)) return false;
    }
    return true;
}
