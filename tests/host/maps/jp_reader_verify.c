/* Simulated SD. Feed uncompressed records to the reader; the same ZIP
 * worker used for maps handles real DEFLATE streams on the device. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cz/mem.h>
#include <cz/kernel.h>
#include <cz/vfs.h>

enum { X=5590,Y=1427,LAT=Y*250000+125000,LON=X*250000+125000 };
static u8 directory[104], shard[512];
static unsigned nbytes, pois, graphs;
static bool legacy, paged;
enum { PAGE_ROWS=128, PAGE_COUNT=9, ROWS=(PAGE_COUNT-1)*PAGE_ROWS+1, BODY=512 };
static u8 paged_index[BODY+ROWS*36];
static unsigned idx_read;
struct cz_file { const u8 *bytes; unsigned size, offset; };
void *cz_malloc(size_t n) { return malloc(n); }
void *cz_calloc(size_t n,size_t width) { return calloc(n,width); }
void cz_free(void *p) { free(p); }
void cz_yield(void) {}
u64 cz_time_us(void) { return 0; }
int cz_open(const char *path,int flags,cz_file_t **out)
{
    static struct cz_file f;
    assert(flags==CZ_O_RDONLY);
    if (paged && !strcmp(path,"/sd/maps/japan/walk3.idx"))
        f=(struct cz_file){paged_index,sizeof paged_index,0};
    else if (paged && !strcmp(path,"/sd/maps/japan/u000.bin"))
        f=(struct cz_file){shard,nbytes,0};
    else if (!strcmp(path,legacy?"/sd/maps/japan/walk.idx":"/sd/maps/japan/walk2.idx"))
        f=(struct cz_file){directory,legacy?36:104,0};
    else if (!strcmp(path,legacy?"/sd/maps/japan/w000.bin":"/sd/maps/japan/v000.bin"))
        f=(struct cz_file){shard,nbytes,0};
    else return -CZ_ENOENT;
    *out=&f;
    return 0;
}
int cz_close(cz_file_t *f) { (void)f; return 0; }
i64 cz_fsize(cz_file_t *f) { return f->size; }
ssize_t cz_read(cz_file_t *f,void *buf,size_t n)
{
    assert(n<=f->size-f->offset);
    if (f->bytes==paged_index) idx_read+=n;
    memcpy(buf,f->bytes+f->offset,n);
    f->offset+=n;
    return n;
}
i64 cz_seek(cz_file_t *f,i64 pos,int whence)
{
    assert(pos>=0 && pos<=f->size && whence==CZ_SEEK_SET);
    return f->offset=pos;
}

static u16 r16(const u8 *p) { return p[0]+p[1]*256; }
static u32 r32(const u8 *p) { return r16(p)+r16(p+2)*65536u; }
static u32 crc(const u8 *p,unsigned len)
{
    u32 v=~0u;
    while (len--) {
        v^=*p++;
        for (int i=0;i<8;i++) v=(v>>1)^((v&1)?0xedb88320u:0);
    }
    return ~v;
}
typedef struct {
    const u8 *src;
    u8 *meta, *data;
    unsigned left, split, written, limit;
    u32 crc, expected;
} zip_io_t;
static bool zip_decode(zip_io_t *z)
{
    if (z->left!=z->limit || crc(z->src,z->left)!=z->expected) return false;
    if (!memcmp(z->src,"POI2",4)) pois++;
    else graphs++;
    memcpy(z->data,z->src,z->left);
    return true;
}
#define CZ_JP_READER_TEST
#include "../../../apps/maps/jp_nav.inc"

static void put(u8 *p,u32 n)
{
    walk_store(p,n);
    walk_store(p+2,n>>16);
}
static void entry(u8 *desc,unsigned bytes)
{
    put(desc,nbytes);
    put(desc+4,bytes);
    put(desc+8,bytes);
    put(desc+12,crc(shard+nbytes,bytes));
    nbytes+=bytes;
}
static void setup(void)
{
    memcpy(directory,"JWA2",4);
    put(directory+4,2);
    put(directory+8,36);
    put(directory+16,32);
    put(directory+24,771);
    memcpy(shard,"JWS2",4);
    put(shard+8,771);
    nbytes=16;
    int width=(int)round(111320*cos(LAT*3.141592653589793/1800000000.0)/40);
    for (int i=0;i<2;i++) {
        u8 *row=directory+32+36*i;
        put(row,(Y<<16)+X+i);
        u8 *p=shard+nbytes;
        memcpy(p,"POI2",4);
        put(p+4,1);
        walk_store(p+8,(i?1500-width:700));
        p[12]=2;
        p[13]=1;
        p[14]='A'+i;
        entry(row+4,15);
        p=shard+nbytes;
        memcpy(p,"NET2",4);
        put(p+4,3);
        put(p+8,2);
        put(p+12,2);
        for (unsigned j=0;j<3;j++) walk_store(p+16+4*j,900+(i+j)*150-width*i);
        put(p+28,1u<<16);
        put(p+32,(2u<<16)+1);
        for (int j=0;j<2;j++) {
            u8 *q=p+36+10*j;
            walk_store(q,j+1-i);
            put(q+2,44);
            put(q+6,j+1);
        }
        entry(row+20,56);
    }
    put(directory+12,crc(directory+32,72));
}

static void check_chains(void)
{
    /* A chain and an isolated edge share a vertex. The high bits of OSM
     * identity at the tail must survive expansion unchanged. */
    u8 buf[60]={0};
    memcpy(buf,"CHN2",4);
    put(buf+4,5);
    put(buf+8,3);
    put(buf+12,1);
    const u8 chains[]={2,0, 1,0, 2,0, 3,0, 1,0, 2,0, 4,0};
    const u8 edges[]={1,0,2,0, 2,0,3,0, 2,0,4,0};
    memcpy(buf+36,chains,sizeof chains);
    walk_store(buf+50,4);
    put(buf+56,42);
    unsigned size=0;
    u8 *p=walk_expand(buf,sizeof buf,&size);
    cz_jp_cell_t cell;
    assert(p && size==58 && walk_parse(p,size,&cell));
    assert(!memcmp(cell.edges,edges,sizeof edges));
    assert(!memcmp(cell.edges+sizeof edges,buf+50,10));
    free(p);
    for (unsigned i=0;i<sizeof buf;i++) assert(!walk_expand(buf,i,&size));
    buf[36]=0;
    assert(!walk_expand(buf,sizeof buf,&size));
    buf[36]=4;
    assert(!walk_expand(buf,sizeof buf,&size));
    buf[36]=3;
    assert(!walk_expand(buf,sizeof buf,&size));
    buf[36]=2;
    buf[38]=5;
    p=walk_expand(buf,sizeof buf,&size);
    assert(p && !walk_parse(p,size,&cell));
    free(p);
    put(buf+8,0xffffffff);
    assert(!walk_expand(buf,sizeof buf,&size));
}

static void check_paged(void)
{
    /* Deliberately put the two populated cells across a page boundary. */
    const u32 key=(Y<<16)+X;
    paged=true;
    memcpy(shard,"JWS3",4);
    memcpy(paged_index,"JWA3",4);
    put(paged_index+4,ROWS);
    put(paged_index+8,36);
    put(paged_index+16,32);
    put(paged_index+20,PAGE_ROWS);
    put(paged_index+24,771);
    u8 *rows=paged_index+BODY;
    for (unsigned i=0;i<ROWS;i++) put(rows+36*i,key+1-PAGE_ROWS+i);
    memcpy(rows+36*(PAGE_ROWS-1),directory+32,72);
    for (unsigned i=0;i<PAGE_COUNT;i++) {
        u8 *first=rows+i*PAGE_ROWS*36;
        u8 *entry=paged_index+32+8*i;
        put(entry,r32(first));
        put(entry+4,crc(first,36*(i+1==PAGE_COUNT?1:PAGE_ROWS)));
    }
    put(paged_index+12,crc(paged_index+32,PAGE_COUNT*8));
    assert(walk_directory() && walk_paged);
    assert(idx_read==32+8*PAGE_COUNT);
    assert(!walk_row(key-PAGE_ROWS));
    assert(walk_row(key) && walk_row(key-1));
    assert(idx_read==32+8*PAGE_COUNT+36*PAGE_ROWS);
    const cz_jp_cell_t *places=cz_jp_first(LAT,LON);
    assert(places && places->nplaces==1 && places->places[6]=='A');
    /* Evict every initial page before consuming a deferred POI descriptor. */
    for (unsigned i=2;i<PAGE_COUNT;i++) assert(walk_row(r32(paged_index+32+8*i)));
    assert(!walk_row(key+2+(PAGE_COUNT-2)*PAGE_ROWS));
    assert(cz_jp_more(places,(cz_map_point_t){980,0},500*500));
    assert(places->nplaces==2 && places->places[13]=='B');
    const cz_jp_cell_t *both=cz_jp_extended(LAT,LON);
    assert(both && both->nvertices==4);
    cz_jp_close();
    /* Reject a bad directory even with an older index present. Page faults
     * are local and a retry must re-read the failed page. */
    paged_index[12]^=1;
    assert(!walk_directory());
    paged_index[12]^=1;
    assert(walk_directory());
    rows[10]^=1;
    assert(!walk_row(key));
    assert(walk_row(key+1));
    rows[10]^=1;
    assert(walk_row(key));
    cz_jp_close();
    /* Correct checksums alone cannot legitimize duplicate keys. */
    put(rows+36,r32(rows));
    put(paged_index+36,crc(rows,36*PAGE_ROWS));
    put(paged_index+12,crc(paged_index+32,PAGE_COUNT*8));
    assert(walk_directory() && !walk_row(key));
    cz_jp_close();
    paged=false;
}

int main(void)
{
    /* Two signed coordinate deltas, including wrap and a block crossing. */
    u8 delta[16+4*129]={0};
    memcpy(delta,"DNT2",4);
    delta[4]=129;
    delta[16]=255;
    delta[16+256]=255;
    delta[17]=3;
    delta[16+512]=2;
    assert(!walk_undelta(delta,sizeof delta-1));
    assert(walk_undelta(delta,sizeof delta) && !memcmp(delta,"NET2",4));
    assert((i16)r16(delta+16)==-1 && r16(delta+18)==3);
    assert(r16(delta+16+512)==1 && r16(delta+18+512)==3);
    setup();
    assert(!cz_jp_load(0,0));
    const cz_jp_cell_t *names=cz_jp_first(LAT,LON);
    assert(names && names->nplaces==1 && pois==1);
    assert(!cz_jp_more(names,(cz_map_point_t){0,0},500*500));
    assert(pois==1 && cz_jp_more(names,(cz_map_point_t){980,0},500*500));
    assert(!cz_jp_more(names,(cz_map_point_t){980,0},~0u));
    assert(names && names->nplaces==2 && cz_jp_partial());
    assert(pois==2 && !graphs && (i16)r16(names->places+7)==1500);
    const cz_jp_cell_t *graph=cz_jp_load(LAT,LON);
    assert(graph && graphs==1 && graph->nvertices==3);
    const cz_jp_cell_t *central=graph;
    cz_map_point_t origin={0,0}, east={980,0};
    assert(cz_jp_corridor(LAT,LON,origin,origin)==central && graphs==1);
    graph=cz_jp_corridor(LAT,LON,origin,east);
    assert(graph && graph->nvertices==4 && graphs==2);
    assert(central==cz_jp_load(LAT,LON) && central->nvertices==3);
    assert(cz_jp_corridor(LAT,LON,origin,east)==graph && graphs==2);
    assert(cz_jp_corridor(LAT,LON,origin,origin)==central && graphs==2);
    assert(names==cz_jp_nearby(LAT,LON) && pois==2 && names->places[6]=='A');
    assert(graph==cz_jp_extended(LAT,LON) && graphs==2);
    cz_map_point_t path[8];
    int m;
    assert(cz_jp_walk(graph,(cz_map_point_t){900,0},(cz_map_point_t){1350,0},
                      path,8,&m)==4 && m==450);
    names=cz_jp_nearby(LAT,LON+250000);
    assert(names && names->places[6]=='B' && pois==4);
    check_chains();
    cz_jp_close();
    directory[12]^=1;
    assert(!cz_jp_load(LAT,LON));
    directory[12]^=1;
    shard[8]^=1;
    assert(!cz_jp_load(LAT,LON));
    shard[8]^=1;
    shard[31]^=1;
    assert(!cz_jp_load(LAT,LON));
    shard[31]^=1;
    assert(cz_jp_load(LAT,LON));
    cz_jp_close();
    check_paged();
    legacy=true;
    memset(directory,0,sizeof directory);
    memset(shard,0,sizeof shard);
    memcpy(directory,"JWA1",4);
    put(directory+4,1);
    put(directory+8,20);
    put(directory+16,(Y<<16)+X);
    memcpy(shard,"WPC1",4);
    put(shard+8,2);
    put(shard+12,1);
    put(shard+20,100);
    put(shard+24,1u<<16);
    nbytes=0;
    entry(directory+20,28);
    put(directory+12,crc(directory+16,20));
    graph=cz_jp_load(LAT,LON);
    assert(graph && graph->nvertices==2 && graph==cz_jp_nearby(LAT,LON));
    assert(graph==cz_jp_extended(LAT,LON));
    cz_jp_close();
    puts("JWA3 paging, eviction, JWA2 split streams, cross-cell route, cache, bad CRC, dataset mismatch and JWA1 passed");
}
