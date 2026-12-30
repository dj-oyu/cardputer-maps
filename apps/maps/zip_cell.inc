/* JPZ1 contains independent, seekable ZIP entries. The SD index fixes the
 * exact member and its CRC. Never extract paths or write to the card. */
#if __has_include("../../net/tls/inflate.h")
#include "../../net/tls/inflate.h"
#if defined(__CARDPUTER_OS__) && __has_include(<cz/away.h>)
#include <cz/away.h>
#endif
typedef struct {
    const u8 *src;
    u8 *meta, *data;
    unsigned left, split, written, limit;
    u32 crc, expected;
} zip_io_t;

static ssize_t zip_read(void *arg, u8 *buf, size_t len)
{
    zip_io_t *io=arg;
    if (len>io->left) len=io->left;
    memcpy(buf,io->src,len);
    io->left-=len;
    io->src+=len;
    /* Let the inflater change cores at input refills as well as output
     * blocks. On core 0 the renderer can resume its V3D completion check. */
#if defined(__CARDPUTER_OS__) && __has_include(<cz/away.h>)
    cz_breathe();
#else
    if (cz_should_yield()) cz_yield();
#endif
    return len;
}

static int zip_write(void *arg, const u8 *buf, size_t len)
{
    zip_io_t *io=arg;
    if (len>io->limit-io->written) return -1;
    u32 sum=io->crc;
    for (size_t i=0;i<len;i++) sum=crc_table[(sum^buf[i])&255]^(sum>>8);
    io->crc=sum;
    if (io->written<io->split) {
        size_t n=CZ_MIN(len,io->split-io->written);
        memcpy(io->meta+io->written,buf,n);
        buf+=n;
        len-=n;
        io->written+=n;
    }
    if (len) memcpy(io->data+(io->written-io->split),buf,len);
    io->written+=len;
#if defined(__CARDPUTER_OS__) && __has_include(<cz/away.h>)
    cz_breathe();
#else
    cz_yield();
#endif
    return 0;
}

/* One job owns its compressed input and the pinned cache entry through
 * validation. SD access and publication of the result stay on core 0. */
static int zip_inflate(void *arg)
{
    zip_io_t *z=arg;
    inflate_io_t io={zip_read,zip_write,z};
    const char *why=NULL;
    return inflate_run(INFLATE_DEFLATE,&io,&why)==0 &&
           !z->left && z->written==z->limit && ~z->crc==z->expected;
}

static bool zip_decode(zip_io_t *z)
{
#if defined(__CARDPUTER_OS__) && __has_include(<cz/away.h>)
    /* A large entry can take hundreds of ms. cz_away also handles a
     * busy worker pool and stack allocation failure on the calling core. */
    return cz_away(zip_inflate,z,16u*1024)==1;
#else
    return zip_inflate(z)==1;
#endif
}

static bool zip_cell(cz_file_t *f,const u8 *r,u8 *meta,u8 *data)
{
    u8 h[39];
    char name[16];
    unsigned off=r32(r+8), split=38*r32(r+12), size=split+r32(r+16);
    unsigned compressed=r32(r+24);
    snprintf(name,sizeof name,"%04u-%04u",(unsigned)r16(r),(unsigned)r16(r+2));
    if (!compressed || compressed>20u*1024*1024 ||
        (i64)off+(i64)sizeof h+compressed>cz_fsize(f) ||
        cz_seek(f,off,CZ_SEEK_SET)!=off || cz_read(f,h,sizeof h)!=sizeof h ||
        r32(h)!=0x04034b50 || r16(h+6)!=0 || r16(h+8)!=8 ||
        r32(h+14)!=r32(r+20) || r32(h+18)!=compressed || r32(h+22)!=size ||
        r16(h+26)!=9 || r16(h+28)!=0 || memcmp(h+30,name,9)) return false;
    u8 *src=cz_malloc(compressed);
    if (!src) return false;
    zip_io_t z={src,meta,data,compressed,split,0,size,~0u,r32(r+20)};
    bool ok=cz_read(f,src,compressed)==compressed &&
            zip_decode(&z);
    cz_free(src);
    return ok;
}
#else
/* Standalone map SDK builds without the CardputerOS decompressor. */
static bool zip_cell(cz_file_t *f,const u8 *r,u8 *meta,u8 *data)
{
    (void)f; (void)r; (void)meta; (void)data;
    return false;
}
#endif
