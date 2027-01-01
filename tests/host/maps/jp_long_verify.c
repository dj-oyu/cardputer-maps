/* Optional real-extract test, no generated data is checked in.
 * cc -std=gnu11 -Iinclude -Iapps/maps tests/host/maps/jp_long_verify.c -lm -lz -o build/long
 * build/long build/region60/full   # combined Kanto + Hokkaido JWA2 directory */
#include <assert.h>
#include <stddef.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include <cz/mem.h>
#include <cz/kernel.h>
#include <cz/vfs.h>

static const char *root;
static unsigned opened, decoded, index_bytes, shard_bytes;
struct cz_file { FILE *f; bool index; };
/* Count requested heap bytes, excluding zlib, libc and allocator metadata. */
static size_t live_bytes, peak_bytes;
void *cz_malloc(size_t n)
{
    max_align_t *base=malloc(sizeof(*base)+n);
    if (!base) return NULL;
    memcpy(base,&n,sizeof n);
    live_bytes+=n;
    if (live_bytes>peak_bytes) peak_bytes=live_bytes;
    return base+1;
}
void *cz_calloc(size_t n,size_t width)
{
    void *p=cz_malloc(n*width);
    if (p) memset(p,0,n*width);
    return p;
}
void cz_free(void *p)
{
    if (!p) return;
    max_align_t *base=(max_align_t *)p-1;
    size_t n;
    memcpy(&n,base,sizeof n);
    assert(live_bytes>=n);
    live_bytes-=n;
    free(base);
}
void cz_yield(void) {}
u64 cz_time_us(void) { return 0; }
void cz_jp_walk_reset(void) {}
int cz_open(const char *path,int flags,cz_file_t **out)
{
    static struct cz_file f;
    assert(flags==CZ_O_RDONLY && !f.f);
    char name[1024];
    snprintf(name,sizeof name,"%s/%s",root,strrchr(path,'/')+1);
    f.f=fopen(name,"rb");
    if (!f.f) return -CZ_ENOENT;
    f.index=strstr(path,".idx")!=NULL;
    opened++;
    *out=&f;
    return 0;
}
int cz_close(cz_file_t *f) { fclose(f->f); f->f=NULL; return 0; }
i64 cz_fsize(cz_file_t *f)
{
    long pos=ftell(f->f);
    fseek(f->f,0,SEEK_END);
    long end=ftell(f->f);
    fseek(f->f,pos,SEEK_SET);
    return end;
}
ssize_t cz_read(cz_file_t *f,void *buf,size_t n)
{
    size_t got=fread(buf,1,n,f->f);
    if (f->index) index_bytes+=got;
    else shard_bytes+=got;
    return got;
}
i64 cz_seek(cz_file_t *f,i64 pos,int whence)
{
    return whence==CZ_SEEK_SET && !fseek(f->f,pos,SEEK_SET) ? pos : -1;
}
static u16 r16(const u8 *p) { return p[0]+p[1]*256; }
static u32 r32(const u8 *p) { return r16(p)+r16(p+2)*65536u; }
static u32 crc(const u8 *p,unsigned len) { return crc32(0,p,len); }
typedef struct {
    const u8 *src;
    u8 *meta, *data;
    unsigned left, split, written, limit;
    u32 crc, expected;
} zip_io_t;
static bool zip_decode(zip_io_t *z)
{
    decoded++;
    z_stream stream={.next_in=(u8 *)z->src,.avail_in=z->left,.next_out=z->data,.avail_out=z->limit};
    if (inflateInit2(&stream,-15)!=Z_OK) return false;
    bool ok=inflate(&stream,Z_FINISH)==Z_STREAM_END && !stream.avail_in && !stream.avail_out &&
            crc(z->data,z->limit)==z->expected;
    inflateEnd(&stream);
    return ok;
}

#define CZ_JP_READER_TEST
#include "../../../apps/maps/jp_nav.inc"

static double dist(cz_map_point_t a,cz_map_point_t b)
{
    return hypot(a.east-b.east,a.north-b.north);
}

static void verify(int lat,int lon,cz_map_point_t from,cz_map_point_t to)
{
    cz_map_point_t path[4096], again[4096];
    int m=-1,other;
    cz_jp_close();
    opened=index_bytes=shard_bytes=0;
    int n=cz_jp_long(lat,lon,from,to,path,4096,&m);
    printf("(%d,%d) -> (%d,%d) files %u points %d path %dm",from.east,from.north,
           to.east,to.north,opened,n,m);
    if (n>0) printf(" gaps %.1f %.1f",dist(from,path[0]),dist(to,path[n-1]));
    puts("");
    fflush(stdout);
    assert(n>1 && m>0 && dist(from,path[0])<=125 && dist(to,path[n-1])<=125);
    double d=0;
    for (int i=1;i<n;i++) d+=dist(path[i-1],path[i]);
    assert(fabs(d-m)<.51+.01*n);
    printf("index bytes %u, shard bytes %u, path CRC %08x\n",index_bytes,shard_bytes,
           crc((const u8 *)path,n*sizeof *path));
    if (walk_paged && walk_rows>1024) assert(index_bytes<walk_rows*36);
    unsigned cold=decoded, cold_bytes=shard_bytes;
    assert(cz_jp_long(lat,lon,from,to,again,n,&other)==n);
    assert(!memcmp(path,again,n*sizeof *path) && other==m);
    assert(cz_jp_long(lat,lon,from,to,again,n-1,&other)==-CZ_ENOSPC && !other);
    assert(cz_jp_long(lat,lon,to,from,again,4096,&other)>0 && other==m);
    assert(decoded==cold && cold_bytes==shard_bytes);
    /* Move the start within the same set of cells. Reusing topology must
     * not return the previous route or stale heap state. */
    from.east+=5;
    int changed=cz_jp_long(lat,lon,from,to,again,4096,&other);
    assert(changed>0 && decoded==cold);
    printf("cached cells %d vertices %u arcs %u, moved start %d m, warm decodes %u\n",
           jp_source_count,jp_cached.count,jp_cached.v[jp_cached.count].first,
           other,decoded-cold);
    jp_long_reset();
    assert(cz_jp_long(lat,lon,from,to,path,4096,&m)==changed);
    assert(m==other && !memcmp(path,again,changed*sizeof *path) && decoded>cold);
}

/* Two perpendicular, disconnected roads. The middle vertex of the
 * horizontal road must appear only when traversing its two segments. */
static void projections(void)
{
    jp_node_t v[]={{-500,0,0},{0,0,1},{500,0,3},{200,-500,4},{200,500,5},{0,0,6}};
    u32 arcs[]={1,0,2,1,4,3};
    jp_graph_t graph={.v=v,.arcs=arcs,.count=5,.radius=1125};
    jp_visit_t work[5];
    cz_map_point_t path[3],a={-250,8},b={350,-4},c={-150,-1},d={205,300};
    int m=0;
    assert(jp_astar(&graph,&(jp_queue_t){.visit=work},a,b,path,3,&m)==3);
    assert(m==600 && path[0].east==-250 && path[1].east==0 && path[2].east==350);
    assert(!path[0].north && !path[1].north && !path[2].north);
    assert(jp_astar(&graph,&(jp_queue_t){.visit=work},a,b,path,2,&m)==-CZ_ENOSPC);
    assert(jp_astar(&graph,&(jp_queue_t){.visit=work},a,c,path,2,&m)==2);
    assert(m==100 && path[0].east==-250 && path[1].east==-150);
    assert(jp_astar(&graph,&(jp_queue_t){.visit=work},a,c,path,1,&m)==-CZ_ENOSPC);
    assert(jp_astar(&graph,&(jp_queue_t){.visit=work},a,d,path,3,&m)==-CZ_EHOSTUNREACH);
    a.north=126;
    assert(jp_astar(&graph,&(jp_queue_t){.visit=work},a,c,path,3,&m)==-CZ_ENOENT);
}

/* Approximate station test points, same cell centre as the device. */
static void range_test(void)
{
    const struct {const char *name; double lat,lon;} ends[]={
        {"Shinjuku",35.6896,139.7006},{"Yokohama",35.4662,139.622},
        {"Odawara",35.2564,139.155},{"Shizuoka",34.9717,138.389},
        {"Osaka",34.7025,135.4959},{"Utsunomiya",36.559,139.898},
        {"Takasaki",36.322,139.012},{"Mito",36.371,140.477}};
    cz_map_point_t path[4096], from={416,-699};
    for (unsigned k=0;k<sizeof ends/sizeof *ends;k++) {
        cz_map_point_t to={round((ends[k].lon-139.7625)*111320*cos(35.6875*M_PI/180)),
                           round((ends[k].lat-35.6875)*110940)};
        cz_jp_close();
        assert(!live_bytes);
        peak_bytes=0;
        opened=index_bytes=shard_bytes=decoded=0;
        int m=0,n=cz_jp_long(356812000,1397671000,from,to,path,4096,&m);
        printf("%s result=%d m=%d direct=%.0f decodes=%u index=%u graph=%u peak=%zu gaps=%.1f/%.1f\n",
               ends[k].name,n,m,dist(from,to),decoded,index_bytes,shard_bytes,peak_bytes,
               n>0?dist(from,path[0]):-1,n>0?dist(to,path[n-1]):-1);
        assert(n!=-CZ_ENODEV);
        assert(decoded<=220);
        if (n>0) {
            assert(n>=2 && n<=4096 && m>0);
            assert(dist(from,path[0])<127 && dist(to,path[n-1])<127);
        } else assert(!m);
        fflush(stdout);
    }
    cz_jp_close();
    assert(!live_bytes);
}

int main(int argc,char **argv)
{
    if (argc==3 && !strcmp(argv[2],"bench")) {root=argv[1];range_test();return 0;}
    assert(argc==2);
    projections();
    root=argv[1];
    cz_map_point_t tokyo={416,-699}, sapporo={-952,688};
    verify(356812000,1397671000,tokyo,(cz_map_point_t){416-6144,-699});
    verify(430687000,1413508000,sapporo,(cz_map_point_t){-952+6144,688});
    verify(356812000,1397671000,tokyo,(cz_map_point_t){-5734,96});
    verify(430687000,1413508000,sapporo,(cz_map_point_t){8947,-2630});
    cz_jp_close();
    assert(!jp_source_count && !jp_cached.arcs && !jp_cached.v);
    return 0;
}
