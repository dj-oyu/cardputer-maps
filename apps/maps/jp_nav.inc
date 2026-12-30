/* JWA1 is optional. Never open a navigation shard during normal rendering.
 * The shared DEFLATE worker verifies the uncompressed WPC1 record CRC. */
#include "jp_nav.h"
#include <stdio.h>

static u8 *walk_index, *walk_data;
static unsigned walk_rows, walk_key;
static cz_jp_cell_t walk_cell;

static void drop_walk_cell(void)
{
    cz_jp_walk_reset();
    cz_free(walk_data);
    walk_data=NULL;
    walk_cell=(cz_jp_cell_t){0};
}

void cz_jp_close(void)
{
    drop_walk_cell();
    cz_free(walk_index);
    walk_index=NULL;
    walk_rows=0;
}

static bool walk_directory(void)
{
    if (walk_index) return true;
    cz_file_t *f;
    if (cz_open("/sd/maps/japan/walk.idx",CZ_O_RDONLY,&f)<0) return false;
    u8 header[16];
    bool valid=cz_read(f,header,16)==16 && !memcmp(header,"JWA1",4) && r32(header+8)==20;
    unsigned n=valid ? r32(header+4) : 0;
    u8 *rows=n && n<=100000 && cz_fsize(f)==16+20*n ? cz_malloc(20*n) : NULL;
    valid=rows && cz_read(f,rows,20*n)==20*n && crc(rows,20*n)==r32(header+12);
    cz_close(f);
    for (unsigned i=1;valid && i<n;i++)
        valid=r32(rows+20*(i-1))<r32(rows+20*i);
    if (!valid) { cz_free(rows); return false; }
    walk_index=rows;
    walk_rows=n;
    return true;
}

static bool walk_unpack(const u8 *r,u8 *dst,unsigned size)
{
#if __has_include("../../net/tls/inflate.h")
    unsigned pos=r32(r+4), field=r32(r+8), bytes=field&0x3fffff, shard=field>>22;
    if (!bytes || shard>=1000 || (u64)pos+bytes>512u*1024*1024) return false;
    char filename[48];
    snprintf(filename,sizeof filename,"/sd/maps/japan/w%03u.bin",shard);
    cz_file_t *f;
    if (cz_open(filename,CZ_O_RDONLY,&f)<0) return false;
    u8 *src=cz_malloc(bytes);
    bool ok=src && cz_fsize(f)>=(i64)pos+bytes &&
            cz_seek(f,pos,CZ_SEEK_SET)==pos && cz_read(f,src,bytes)==bytes;
    cz_close(f);
    zip_io_t z={src,NULL,dst,bytes,0,0,size,~0u,r32(r+16)};
    ok=ok && zip_decode(&z);
    cz_free(src);
    return ok;
#else
    (void)r; (void)dst; (void)size;
    return false;
#endif
}

static bool walk_parse(const u8 *p,unsigned size,cz_jp_cell_t *cell)
{
    if (size<16 || memcmp(p,"WPC1",4)) return false;
    unsigned np=r32(p+4), nv=r32(p+8), ne=r32(p+12);
    if (nv>65535 || ne>524288 || nv>(size-16)/4 || ne>(size-16-4*nv)/4) return false;
    const u8 *v=p+16, *e=v+4*nv, *places=e+4*ne;
    unsigned len=size-16-4*(nv+ne), used=0;
    for (unsigned i=0;i<ne;i++) {
        if (r16(e+4*i)>=nv || r16(e+4*i+2)>=nv) return false;
        if (i && !(i&8191)) cz_yield();
    }
    for (unsigned i=0;i<np;i++) {
        if (len-used<6) return false;
        unsigned n=places[used+5];
        if (!n || n>len-used-6 || places[used+4]>11) return false;
        used+=6+n;
        if (i && !(i&4095)) cz_yield();
    }
    if (used!=len) return false;
    *cell=(cz_jp_cell_t){v,e,places,nv,ne,np,len};
    return true;
}

const cz_jp_cell_t *cz_jp_load(int lat_e7,int lon_e7)
{
    if (lat_e7<190000000 || lat_e7>470000000 || lon_e7<1200000000 ||
        lon_e7>1550000000 || !walk_directory()) return NULL;
    unsigned key=((unsigned)(lat_e7/250000)<<16) | (unsigned)(lon_e7/250000);
    if (walk_data && walk_key==key) return &walk_cell;
    drop_walk_cell();
    unsigned lo=0,hi=walk_rows;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        if (r32(walk_index+20*mid)<key) lo=mid+1;
        else hi=mid;
    }
    if (lo==walk_rows) return NULL;
    const u8 *r=walk_index+20*lo;
    unsigned size=r32(r+12);
    if (r32(r)!=key || size<16 || size>4u*1024*1024) return NULL;
    u8 *dst=cz_malloc(size);
    if (!dst || !walk_unpack(r,dst,size) || !walk_parse(dst,size,&walk_cell)) {
        cz_free(dst);
        return NULL;
    }
    walk_data=dst;
    walk_key=key;
    return &walk_cell;
}
