/* Host exercise of the actual renderer and stream, with no physical SD. */
#include <assert.h>
#include <stdlib.h>
#include "../../../apps/maps/tokyo.c"

cz_map_view_t cz_map_view;
static void put32(u8 *p, u32 x)
{
    for (int i = 0; i < 4; ++i) p[i] = x >> (8*i);
}

struct entry { int depth; unsigned id; };
static int compare(const void *a, const void *b)
{
    const struct entry *x = a, *y = b;
    if (x->depth != y->depth) return x->depth > y->depth ? -1 : 1;
    return (x->id > y->id) - (x->id < y->id);
}

static void check_order(unsigned n)
{
    pack->entries = n;
    idx = calloc(n, 32);
    chunk_bounds = calloc(n, 6);
    selected = calloc(n, sizeof *selected);
    building_order = calloc(2*n, sizeof *building_order);
    struct entry *ref = calloc(n, sizeof *ref);
    assert(idx && chunk_bounds && selected && building_order && ref);
    const int rotations[][2] = {{0,16384},{9860,13085},{-16384,0},{0,-16384}};
    for (unsigned k = 0; k < CZ_ARRAY_SIZE(rotations); ++k) {
        cz_map_view.sine = rotations[k][0];
        cz_map_view.cosine = rotations[k][1];
        unsigned used = 0;
        for (unsigned i = 0; i < n; ++i) {
            /* Include signed extremes, repeated depths and mixed layer IDs. */
            int x = (int)((i * 277u) & 65535) - 32768;
            int y = (int)(i % 11) - 5;
            if (i == 1) x = y = 32767;
            if (k == 3) x = y = 0;
            put32(chunk_bounds + 6*i, (u16)x | ((u32)(u16)y << 16));
            idx[32*i + 8] = (k == 1 && i % 5 == 2) ? 1 : 7;
            selected[i] = k != 2 || i % 7 == 0;
            if (selected[i] && idx[32*i + 8] == 7)
                ref[used++] = (struct entry){x*cz_map_view.sine + y*cz_map_view.cosine, i};
        }
        qsort(ref, used, sizeof *ref, compare);
        order_buildings();
        assert(building_count == used && !drawn_count);
        for (unsigned i = 0; i < used; ++i) assert(building_order[i] == ref[i].id);
    }
    memset(selected, 0, n * sizeof *selected);
    order_buildings();
    assert(!building_count);
    free(ref);
    free(building_order);
    free(selected);
    free(chunk_bounds);
    free(idx);
}

enum { PAGE_SIZE = 4096, OFFSET = 64*PAGE_SIZE - 8, LENGTH = 24 };
struct cz_file { u32 cursor; bool short_read; };
static u8 disk[129*PAGE_SIZE];
void *cz_malloc(size_t size) { return malloc(size); }
void cz_free(void *p) { free(p); }
u64 cz_time_us(void) { return 0; }
bool cz_should_yield(void) { return false; }
void cz_yield(void) {}
static size_t mock_size=sizeof disk;
i64 cz_fsize(cz_file_t *f) { (void)f; return mock_size; }
int cz_stat(const char *path, cz_stat_t *st)
{
    assert(!strcmp(path,PACK_ROOT "/west/pack.bin"));
    st->size=mock_size;
    return 0;
}
int cz_open(const char *path,int flags,cz_file_t **out)
{
    static cz_file_t file;
    assert(!strncmp(path,PACK_ROOT "/west/",sizeof(PACK_ROOT "/west/")-1));
    assert(flags==CZ_O_RDONLY);
    file.cursor=0;
    *out=&file;
    return 0;
}
int cz_close(cz_file_t *f) { (void)f; return 0; }
void cz_ui_toast(const char *text,int ms) { (void)text; (void)ms; }
i64 cz_seek(cz_file_t *f, i64 off, int whence)
{
    assert(whence == CZ_SEEK_SET && off >= 0 && (u64)off <= sizeof disk);
    return f->cursor = off;
}
ssize_t cz_read(cz_file_t *f, void *dst, size_t n)
{
    assert(n <= sizeof disk - f->cursor);
    if (f->short_read) n /= 2;
    memcpy(dst, disk + f->cursor, n);
    f->cursor += n;
    return n;
}

/* Synchronous mode must never schedule a worker. */
void cz_waitq_init(cz_waitq_t *q) { (void)q; abort(); }
int cz_waitq_wait(cz_waitq_t *q, int t) { (void)q; (void)t; abort(); }
void cz_waitq_wake_all(cz_waitq_t *q) { (void)q; abort(); }
void cz_waitq_wake_one(cz_waitq_t *q) { (void)q; abort(); }
void cz_thread_join(cz_thread_t *t) { (void)t; abort(); }
cz_thread_t *cz_thread_create(const char *n, cz_thread_fn fn, void *arg, size_t s, int p)
{
    (void)n; (void)fn; (void)arg; (void)s; (void)p;
    abort();
}

static bool prepare_chunk(void)
{
    sd_stream_begin();
    assert(!sd_stream_revision(OFFSET, LENGTH));
    assert(sd_stream_need(OFFSET, LENGTH, false));
    return sd_stream_prepare();
}

static void check_validation(void)
{
    struct cz_file file = {0};
    u8 index[32] = {0}, passes = 0;
    u64 proof = 0;
    idx = index;
    draw_passes = &passes;
    validated = &proof;
    pack->entries = 1;
    idx[8] = 1;
    put32(idx+20, OFFSET);
    put32(idx+24, LENGTH);
    memcpy(disk+OFFSET, "GEO2", 4);
    disk[OFFSET+4] = 1;
    disk[OFFSET+18] = 5;
    init_crc();
    put32(idx+28, crc(disk+OFFSET, LENGTH));
    assert(sd_stream_open(&file, sizeof disk, SD_STREAM_SYNC));
    /* Force the two pages on opposite sides of a bank boundary. */
    sd_stream_begin();
    assert(sd_stream_need(0, 65*PAGE_SIZE, false));
    assert(sd_stream_prepare());
    assert(validate_selected(0) && passes == 16);
    u64 rev = sd_stream_revision(OFFSET, LENGTH);
    assert(rev && proof == rev);
    assert(prepare_chunk() && sd_stream_revision(OFFSET, LENGTH) == rev);
    assert(validate_selected(0) && passes == 16);
    /* The optional allocation may fail. Without a memo, validate every
     * time and rebuild the draw mask, even if the pages remain pinned. */
    validated = NULL;
    passes = 0;
    assert(validate_selected(0) && passes == 16);
    idx[28] ^= 1;
    assert(!validate_selected(0));
    idx[28] ^= 1;
    validated = &proof;
    sd_stream_close();
    assert(!sd_stream_revision(OFFSET, LENGTH));

    /* Hold the first page while evicting the second and simulate a read
     * error followed by a successful read containing corrupt data. */
    assert(sd_stream_open(&file, sizeof disk, SD_STREAM_SYNC));
    sd_stream_begin();
    assert(sd_stream_need(0, 65*PAGE_SIZE, false));
    assert(sd_stream_prepare() && validate_selected(0));
    assert(proof > rev);
    rev = proof;
    sd_stream_stats_t stats;
    sd_stream_stats(&stats);
    assert(stats.scatter_bytes == LENGTH);
    sd_stream_begin();
    assert(sd_stream_need(0, 64*PAGE_SIZE, false));
    assert(sd_stream_need(65*PAGE_SIZE, 64*PAGE_SIZE, false));
    assert(sd_stream_prepare());
    assert(!sd_stream_cached(64*PAGE_SIZE, PAGE_SIZE));
    assert(!sd_stream_revision(OFFSET, LENGTH));
    file.short_read = true;
    assert(!prepare_chunk() && !sd_stream_revision(OFFSET, LENGTH));
    file.short_read = false;
    disk[OFFSET+18] = 6;
    assert(prepare_chunk() && sd_stream_revision(OFFSET, LENGTH) > rev);
    assert(!validate_selected(0) && !validate_selected(0));
    sd_stream_stats(&stats);
    assert(stats.scatter_bytes == 2*LENGTH && stats.errors == 1);
    assert(!proof);
    /* Keep readable neighbours when the SD card returns a short read. */
    sd_stream_close();
    assert(sd_stream_open(&file,sizeof disk,SD_STREAM_SYNC));
    sd_stream_begin();
    assert(sd_stream_need(0,PAGE_SIZE,false) && sd_stream_prepare());
    file.short_read=true;
    sd_stream_begin();
    assert(sd_stream_need(0,2*PAGE_SIZE,false) && sd_stream_prepare_partial());
    assert(sd_stream_data(0,16) && !sd_stream_data(PAGE_SIZE,16));
    assert(!sd_stream_revision(PAGE_SIZE-4,8));
    file.short_read=false;
    sd_stream_begin();
    assert(sd_stream_need(0,2*PAGE_SIZE,false) && sd_stream_prepare_partial());
    assert(sd_stream_revision(PAGE_SIZE-4,8));
    sd_stream_close();
}

static void check_neighbours(void)
{
    struct cz_file files[2]={0};
    sd_cell_t cells[MAP_CELLS]={
        {files, 2*PAGE_SIZE, PAGE_SIZE},
        {files+1, 5*PAGE_SIZE, PAGE_SIZE}
    };
    disk[2*PAGE_SIZE]=43;
    disk[5*PAGE_SIZE]=67;
    assert(sd_stream_cells(cells,SD_STREAM_SYNC));
    sd_stream_begin();
    assert(!sd_stream_need(PAGE_SIZE-1,2,false));
    assert(!sd_stream_need(2*MAP_CELL_BYTES,1,false));
    assert(sd_stream_need(0,1,false));
    assert(sd_stream_need(MAP_CELL_BYTES,1,false));
    assert(sd_stream_prepare());
    assert(sd_stream_data(0,1)[0]==43);
    assert(sd_stream_data(MAP_CELL_BYTES,1)[0]==67);
    assert(!sd_stream_cached(2*MAP_CELL_BYTES,1));
    sd_stream_close();

    u8 *ram[MAP_CELLS]={disk+2*PAGE_SIZE,disk+5*PAGE_SIZE};
    cells[0].file=cells[1].file=NULL;
    assert(sd_stream_ram(cells,ram));
    sd_stream_begin();
    assert(!sd_stream_need(PAGE_SIZE-1,2,false));
    assert(!sd_stream_need(2*MAP_CELL_BYTES,1,false));
    assert(sd_stream_need(MAP_CELL_BYTES,1,false));
    assert(sd_stream_prepare());
    assert(sd_stream_data(MAP_CELL_BYTES,1)==ram[1]);
    assert(sd_stream_data(PAGE_SIZE,1)==NULL);
    u64 rev=sd_stream_revision(MAP_CELL_BYTES,1);
    assert(rev);
    sd_stream_close();
    assert(!sd_stream_data(MAP_CELL_BYTES,1));
    assert(sd_stream_ram(cells,ram));
    sd_stream_begin();
    assert(sd_stream_need(MAP_CELL_BYTES,1,false));
    assert(sd_stream_prepare());
    assert(sd_stream_revision(MAP_CELL_BYTES,1)!=rev);
    sd_stream_close();
}

static void check_zip_validation(void)
{
    /* A border mount omits two rows before this chunk. The next mount
     * makes the same cell central and the source row moves to index 2. */
    u8 payload[PAGE_SIZE+3]={0}, other[PAGE_SIZE+3]={0};
    u8 records[3*32]={0}, passes[3]={0};
    u16 origin[3]={2,1,2};
    zip_rows=origin;
    validated=NULL;
    idx=records;
    draw_passes=passes;
    init_crc();
    memcpy(payload,"GEO2",4);
    payload[4]=1;
    payload[18]=5;
    idx[8]=1;
    idx[11]=1;
    put32(idx+20,MAP_CELL_BYTES);
    put32(idx+24,LENGTH);
    put32(idx+28,crc(payload,LENGTH));
    neighbours[0].size=neighbours[1].size=PAGE_SIZE;
    jp_data[0]=other;
    jp_data[1]=payload;
    assert(sd_stream_ram(neighbours,jp_data));
    sd_stream_begin();
    assert(sd_stream_prepare());
    assert(validate_selected(0) && passes[0]==16);
    assert(payload[PAGE_SIZE+2]==(128|16) && !payload[PAGE_SIZE]);
    sd_stream_close();
    jp_data[0]=payload;
    jp_data[1]=other;
    memcpy(idx+64,idx,32);
    idx[64+11]=0;
    put32(idx+64+20,0);
    assert(sd_stream_ram(neighbours,jp_data));
    sd_stream_begin();
    assert(!validate_selected(2)); /* no hits before the stream is ready */
    assert(sd_stream_prepare());
    assert(validate_selected(2) && passes[2]==16);
    assert(!validate_selected(0) && !other[PAGE_SIZE+2]);
    sd_stream_close();
    memset(neighbours,0,sizeof neighbours);
    jp_data[0]=jp_data[1]=NULL;
    zip_rows=NULL;
    draw_passes=idx=NULL;
}

static void check_visible_rows(void)
{
    u8 records[3*32]={0}, bounds[3*6]={0};
    idx=records;
    chunk_bounds=bounds;
    jp_data[0]=records;
    for (int i=0;i<3;i++) idx[32*i+8]=7;
    put32(bounds+6,1000);
    put32(bounds+12,300);
    cz_map_view.mpp=1;
    cz_map_point_t d={180,90};
    visible_prepare(3,(cz_map_point_t){0,0},d);
    assert(visible_count==2 && visible_index(0)==0 && visible_index(1)==2);
    visible_prepare(3,(cz_map_point_t){120,0},d);
    assert(visible_center.east==0 && visible_count==2);
    visible_prepare(3,(cz_map_point_t){1000,0},d);
    assert(visible_count==1 && visible_index(0)==1);
    visible_reset();
    put32(bounds+6,0);
    visible_prepare(3,(cz_map_point_t){1000,0},d);
    assert(!visible_count);
    jp_data[0]=NULL;
    visible_prepare(3,(cz_map_point_t){0,0},d);
    assert(visible_count==3 && visible_index(1)==1);
    visible_reset();
    idx=chunk_bounds=NULL;
}

static void check_mesh_edges(void)
{
    cz_map_view = (cz_map_view_t){.cosine=16384, .mpp=1};
    u8 xyz[18] = {0};
    assert(mesh_outside(xyz, 3, 8*163, 0));
    assert(!mesh_outside(xyz, 3, 8*162, 0));
    /* An elevated vertex brings the roof into view. */
    assert(mesh_outside(xyz, 3, 0, -8*90));
    xyz[16]=192;
    assert(!mesh_outside(xyz, 3, 0, -8*90));
    /* The edge spans the entire view even though both endpoints miss. */
    put32(xyz, (u16)(-8*200));
    put32(xyz+6, 8*200);
    assert(!mesh_outside(xyz, 2, 0, 0));
    cz_map_view.cosine=0;
    cz_map_view.sine=16384;
    assert(!mesh_outside(xyz, 2, 0, 0));
    assert(mesh_outside(xyz, 2, 0, 8*170));

    /* Differential check against the full pixel projection. */
    const int scales[] = {-2, -1, 1, 2, 8, 16};
    u32 seed = 99;
    for (unsigned k = 0; k < CZ_ARRAY_SIZE(scales); ++k) {
        cz_map_view = (cz_map_view_t){.mpp=scales[k], .cosine=13085, .sine=-9860};
        for (unsigned t = 0; t < 4096; ++t) {
            unsigned sides = 15, n = 1 + t % 3;
            for (unsigned j = 0; j < n; ++j) {
                for (int c = 0; c < 3; ++c) {
                    seed = seed * 1664525u + 1013904223u;
                    u16 v = (u16)((int)(seed >> 17) - 16384);
                    xyz[6*j+2*c] = (u8)v;
                    xyz[6*j+2*c+1] = v >> 8;
                }
                const u8 *a = xyz + 6*j;
                cz_map_pixel_t at = project_point(113 + (i16)r16(a), -79 + (i16)r16(a+2),
                                                  (i16)r16(a+4));
                sides &= (at.x < -2) | ((at.x > 322) << 1) |
                         ((at.y < CZ_MAP_TOP-2) << 2) | ((at.y > CZ_MAP_BOTTOM+2) << 3);
            }
            assert(mesh_outside(xyz,n,113,-79) == (sides != 0));
        }
    }
}

#if __has_include(<cz/smp.h>)
void cz_parallel_for(int n, cz_par_fn fn, void *arg)
{
    /* Complete items out of order to check the join before drawing. */
    while (n > 0) {
        --n;
        fn(arg, n, n % CZ_MAX_CORES);
    }
}
#endif

static unsigned expected;
bool map_mesh(const u8 *xyz, const u8 *faces, unsigned count, int east, int north)
{
    assert(faces == xyz + 18 && count == 1 && east == 0);
    assert(north == (int)expected);
    expected += 2;
    return true;
}

static void check_mesh_batches(void)
{
    static const u8 xyz[26] = {0};
    cz_map_view = (cz_map_view_t){.cosine=16384, .mpp=1};
    for (unsigned i = 0; i < MESH_BATCH; ++i)
        meshes[i] = (struct mesh_ref){xyz, i % 2 ? 2000 : 0, i, 3, 1};
    const unsigned sizes[] = {1, MESH_GROUP, MESH_GROUP + 1, MESH_BATCH};
    for (unsigned i = 0; i < CZ_ARRAY_SIZE(sizes); ++i) {
        expected = building_triangles = drawn_count = 0;
        assert(submit_meshes(sizes[i]));
        assert(expected == 2 * ((sizes[i]+1)/2));
        assert(drawn_count == expected/2 && building_triangles == drawn_count);
    }
}

static void check_headers(void)
{
    init_crc();
    int error;
    city_pack_t p={0};
    memcpy(disk,"CMP1",4);
    put32(disk+8,1);
    put32(disk+12,4096);
    put32(disk+60,1);
    put32(disk+64,1);
    put32(disk+68,9);
    memcpy(disk+72,"west",4);
    for (unsigned version=1;version<=2;version++) {
        mock_size=version==1 ? 96 : 128;
        put32(disk+4,version | (mock_size<<16));
        if (version==2) {
            put32(disk+92,5);
            put32(disk+96,crc((const u8 *)"abcde",5));
        }
        put32(disk+mock_size-4,crc(disk,mock_size-4));
        assert(read_pack(&p,"WEST",&error) && p.version==version && p.revision==9);
        disk[12]^=1;
        assert(!read_pack(&p,"west",&error) && error==1);
        disk[12]^=1;
    }
    disk[4]=3;
    assert(!read_pack(&p,"west",&error) && error==3);
    cz_file_t f={0};
    city_file=&f;
    pack=&p;
    mock_size=5;
    memcpy(disk,"abcde",5);
    assert(!strcmp(cz_map_optional("places.bin","fallback"),PACK_ROOT "/west/places.bin"));
    assert(!*cz_map_optional("graph.bin","fallback"));
    p.checked=p.valid=0;
    disk[0]='f';
    assert(!*cz_map_optional("places.bin","fallback"));
    city_file=NULL;
    pack=NULL;
    memset(disk,0,128);
    mock_size=sizeof disk;
}

int main(void)
{
    check_headers();
    pack = &packs[0];
    check_mesh_edges();
    check_mesh_batches();
    check_order(1);
    check_order(67);
    check_order(65535);
    check_validation();
    check_neighbours();
    /* The packed Morton byte has only 256 possible values. */
    city_pack_t temp={0};
    city_pack_t *saved=pack;
    pack=&temp;
    for (int code=0;code<256;code++) for(int axis=0;axis<2;axis++) {
        u8 row[32]={0};
        row[10]=code;
        int lane=0;
        for(int k=0;k<4;k++) lane|=((code>>(2*k+axis))&1)<<k;
        int shift=active==NATIONAL ? (axis?shift_y[0]:shift_x[0]) : 0;
        assert(chunk_origin(row,axis)==lane*2048+shift);
    }
    pack=saved;
    check_zip_validation();
    check_visible_rows();
    puts("Maps stable building order and page validation lifetime passed");
    return 0;
}
