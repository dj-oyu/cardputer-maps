/* JWA2 keeps searchable names separate from the pedestrian network.
 * Neither layer is opened during normal rendering. JWA1 packs still work
 * when the optional new directory is absent. */
#include "jp_nav.h"
#include <stdio.h>

enum { WALK_LIMIT = 4*1024*1024, WALK_VERTICES = 65535, WALK_EDGES = 524288 };
static u8 *walk_index, *walk_data, *walk_names;
static unsigned walk_rows, walk_stride, walk_key;
static u8 walk_id[8];
static cz_jp_cell_t walk_cell, walk_pois;
static bool walk_split, walk_partial;
static u8 *walk_joined;
static cz_jp_cell_t walk_wide;
static unsigned walk_mask;

static void drop_walk_cell(void)
{
    cz_jp_walk_reset();
    cz_free(walk_data);
    cz_free(walk_names);
    walk_data=walk_names=NULL;
    walk_cell=walk_pois=(cz_jp_cell_t){0};
    walk_partial=false;
    cz_free(walk_joined);
    walk_joined=NULL;
    walk_wide=(cz_jp_cell_t){0};
    walk_mask=0;
}

void cz_jp_close(void)
{
    drop_walk_cell();
    cz_free(walk_index);
    walk_index=NULL;
    walk_rows=walk_key=0;
}

bool cz_jp_partial(void) { return walk_partial; }

static bool walk_directory(void)
{
    if (walk_index) return true;
    cz_file_t *f;
    walk_split=cz_open("/sd/maps/japan/walk2.idx",CZ_O_RDONLY,&f)==0;
    if (!walk_split && cz_open("/sd/maps/japan/walk.idx",CZ_O_RDONLY,&f)<0) return false;
    u8 h[32];
    unsigned len=walk_split ? 32 : 16;
    walk_stride=walk_split ? 36 : 20;
    bool valid=cz_read(f,h,len)==len && !memcmp(h,walk_split ? "JWA2" : "JWA1",4)
               && r32(h+8)==walk_stride && (!walk_split || (r32(h+16)==32 && !r32(h+20)));
    unsigned n=valid ? r32(h+4) : 0;
    unsigned bytes=n<=100000 ? n*walk_stride : 0;
    u8 *rows=bytes && cz_fsize(f)==len+bytes ? cz_malloc(bytes) : NULL;
    valid=rows && cz_read(f,rows,bytes)==bytes && crc(rows,bytes)==r32(h+12);
    cz_close(f);
    for (unsigned i=1;valid && i<n;i++) {
        valid=r32(rows+walk_stride*(i-1))<r32(rows+walk_stride*i);
        if (!(i&8191)) cz_yield();
    }
    if (!valid) { cz_free(rows); return false; }
    if (walk_split) memcpy(walk_id,h+24,8);
    walk_index=rows;
    walk_rows=n;
    return true;
}

static bool walk_select(int lat,int lon)
{
    if (lat<190000000 || lat>470000000 || lon<1200000000 || lon>1550000000 ||
        !walk_directory()) return false;
    unsigned key=((unsigned)(lat/250000)<<16) | (unsigned)(lon/250000);
    if (walk_key!=key) {
        drop_walk_cell();
        walk_key=key;
    }
    return true;
}

static const u8 *walk_row(unsigned key)
{
    unsigned lo=0,hi=walk_rows;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        if (r32(walk_index+walk_stride*mid)<key) lo=mid+1;
        else hi=mid;
    }
    const u8 *r=walk_index+walk_stride*lo;
    return lo<walk_rows && r32(r)==key ? r : NULL;
}

static u8 *walk_unpack(const u8 *desc)
{
#if __has_include("../../net/tls/inflate.h") || defined(CZ_JP_READER_TEST)
    unsigned pos=r32(desc), field=r32(desc+4), bytes=field&0x3fffff, shard=field>>22;
    unsigned size=r32(desc+8);
    if (!bytes || size<8 || size>WALK_LIMIT || shard>=1000 || (u64)pos+bytes>512u*1024*1024)
        return NULL;
    char filename[48];
    snprintf(filename,sizeof filename,"/sd/maps/japan/%c%03u.bin",walk_split?'v':'w',shard);
    cz_file_t *f;
    if (cz_open(filename,CZ_O_RDONLY,&f)<0) return NULL;
    u8 h[16];
    bool ok=cz_fsize(f)>=(i64)pos+bytes &&
            (!walk_split || (pos>=16 && cz_read(f,h,16)==16 && !memcmp(h,"JWS2",4) &&
                             r32(h+4)==shard && !memcmp(h+8,walk_id,8)));
    u8 *src=ok ? cz_malloc(bytes) : NULL;
    ok=src && cz_seek(f,pos,CZ_SEEK_SET)==pos && cz_read(f,src,bytes)==bytes;
    cz_close(f);
    u8 *dst=ok ? cz_malloc(size) : NULL;
    zip_io_t z={src,NULL,dst,bytes,0,0,size,~0u,r32(desc+12)};
    ok=dst && zip_decode(&z);
    cz_free(src);
    if (!ok) { cz_free(dst); return NULL; }
    return dst;
#else
    (void)desc;
    return NULL;
#endif
}

static u64 walk_node(const u8 *border)
{
    return r32(border+2) | ((u64)r32(border+6)<<32);
}

static bool walk_parse(const u8 *p,unsigned size,cz_jp_cell_t *cell)
{
    if (size<16 || memcmp(p,walk_split?"NET2":"WPC1",4)) return false;
    unsigned np=walk_split ? 0 : r32(p+4);
    unsigned nv=r32(p+(walk_split?4:8)), ne=r32(p+(walk_split?8:12));
    if (nv>WALK_VERTICES || ne>WALK_EDGES || nv>(size-16)/4 || ne>(size-16-4*nv)/4)
        return false;
    const u8 *v=p+16, *e=v+4*nv, *tail=e+4*ne;
    unsigned len=size-16-4*(nv+ne);
    int limit=walk_split ? 4200 : 2048;
    for (unsigned i=0;i<nv;i++) {
        int x=(i16)r16(v+4*i), y=(i16)r16(v+4*i+2);
        if (x < -limit || x>limit || y < -limit || y>limit) return false;
        if (i && !(i&8191)) cz_yield();
    }
    for (unsigned i=0;i<ne;i++) {
        unsigned a=r16(e+4*i), b=r16(e+4*i+2);
        if (a>=nv || b>=nv || a==b) return false;
        if (i && !(i&8191)) cz_yield();
    }
    if (walk_split) {
        unsigned nb=r32(p+12);
        if (nb>nv || 10*nb!=len) return false;
        for (unsigned i=0;i<nb;i++)
            if (r16(tail+10*i)>=nv || !walk_node(tail+10*i) ||
                (i && walk_node(tail+10*i)<=walk_node(tail+10*(i-1)))) return false;
        tail=NULL;
        len=0;
    } else {
        unsigned used=0;
        for (unsigned i=0;i<np;i++) {
            if (len-used<6) return false;
            unsigned n=tail[used+5];
            if (!n || n>len-used-6 || tail[used+4]>11) return false;
            used+=6+n;
            if (i && !(i&4095)) cz_yield();
        }
        if (used!=len) return false;
    }
    *cell=(cz_jp_cell_t){v,e,tail,nv,ne,np,len};
    return true;
}

/* CHN2 replaces adjacent edge pairs with chains of vertex IDs. Decode once
 * into NET2 layout so all saved bends and snap candidates survive routing. */
static u8 *walk_expand(const u8 *p,unsigned size,unsigned *expanded)
{
    if (size<16 || memcmp(p,"CHN2",4)) return NULL;
    unsigned nv=r32(p+4), ne=r32(p+8), nb=r32(p+12);
    if (!nv || !ne || nv>WALK_VERTICES || ne>WALK_EDGES || nb>nv ||
        size < 16+4*nv+10*nb+2*ne+4) return NULL;
    unsigned bytes=16+4*(nv+ne)+10*nb;
    u8 *dst=cz_malloc(bytes);
    if (!dst) return NULL;
    unsigned pos=16+4*nv, end=size-10*nb, written=0;
    memcpy(dst,p,pos);
    memcpy(dst,"NET2",4);
    u8 *edges=dst+pos;
    while (written<ne) {
        if (end-pos<6) goto invalid;
        unsigned count=r16(p+pos);
        pos+=2;
        if (!count || count>ne-written || 2*(count+1)>end-pos) goto invalid;
        for (unsigned i=0;i<count;i++) {
            memcpy(edges+4*written,p+pos,4);
            written++;
            pos+=2;
            if (!(written&8191)) cz_yield();
        }
        pos+=2;
    }
    if (pos!=end) goto invalid;
    memcpy(edges+4*ne,p+end,10*nb);
    *expanded=bytes;
    return dst;
invalid:
    cz_free(dst);
    return NULL;
}

static u8 *walk_read_graph(const u8 *d,cz_jp_cell_t *cell)
{
    unsigned size=r32(d+8);
    u8 *p=walk_unpack(d);
    if (walk_split && p && !memcmp(p,"CHN2",4)) {
        u8 *net=walk_expand(p,size,&size);
        cz_free(p);
        p=net;
    }
    if (!p || !walk_parse(p,size,cell)) { cz_free(p); return NULL; }
    return p;
}

const cz_jp_cell_t *cz_jp_load(int lat_e7,int lon_e7)
{
    if (!walk_select(lat_e7,lon_e7)) return NULL;
    if (walk_data) return &walk_cell;
    const u8 *r=walk_row(walk_key);
    if (!r) return NULL;
    const u8 *d=r+(walk_split?20:4);
    walk_data=walk_read_graph(d,&walk_cell);
    if (!walk_data) return NULL;
    return &walk_cell;
}

/* Centre first, then cardinal neighbors, then diagonals. */
static const int walk_dx[]={0,-1,1,0,0,-1,1,-1,1};
static const int walk_dy[]={0,0,0,-1,1,-1,-1,1,1};

static unsigned walk_neighbor(int i)
{
    return walk_key + walk_dy[i]*65536 + walk_dx[i];
}

static void walk_store(u8 *p,unsigned n)
{
    p[0]=(u8)n;
    p[1]=(u8)(n>>8);
}

typedef struct { double scale, x, y; } walk_frame_t;
static walk_frame_t walk_frame(int i)
{
    const double rad=3.141592653589793/180.0;
    double lat=((walk_key>>16)+.5)/40.0;
    double home=cos(lat*rad);
    return (walk_frame_t){home/cos((lat+walk_dy[i]/40.0)*rad),
                          111320*home*walk_dx[i]/40.0,110940*walk_dy[i]/40.0};
}

static bool walk_append_names(u8 *out,const u8 *p,unsigned size,int i)
{
    if (size<8 || memcmp(p,"POI2",4)) return false;
    unsigned np=r32(p+4), used=8;
    walk_frame_t frame=walk_frame(i);
    for (unsigned j=0;j<np;j++) {
        if (size-used<6) return false;
        const u8 *q=p+used;
        unsigned n=q[5];
        int x=(i16)r16(q), y=(i16)r16(q+2);
        if (!n || n>size-used-6 || q[4]>11 || x < -2048 || x>2048 || y < -2048 || y>2048 ||
            memchr(q+6,0,n)) return false;
        if (!i) memcpy(out,q,6+n);
        else {
            walk_store(out,(int)round(x*frame.scale+frame.x));
            walk_store(out+2,(int)round(y+frame.y));
            memcpy(out+4,q+4,n+2);
        }
        used+=6+n;
        out+=6+n;
        if (j && !(j&4095)) cz_yield();
    }
    return used==size;
}

/* Descriptors point into the directory until close. Reserve once so the
 * caller's best matches remain valid while adding the nearest cell. */
static const u8 *pending_names[9];

bool cz_jp_more(const cz_jp_cell_t *cell,cz_map_point_t from,u32 radius2)
{
    if (cell!=&walk_pois || !walk_names) return false;
    for (;;) {
        int nearest=-1;
        double best=radius2;
        for (int i=0;i<9;i++) {
            if (!pending_names[i]) continue;
            walk_frame_t f=walk_frame(i);
            /* Conservatively allow for both projections rounding to metres. */
            double half=111320*cos(((walk_key>>16)+.5)/40*(3.141592653589793/180))/80;
            double x=fabs(from.east-f.x)-half-3, y=fabs(from.north-f.y)-110940.0/80-3;
            double d=(x>0?x*x:0)+(y>0?y*y:0);
            if (d<=best && (nearest<0 || d<best)) { nearest=i; best=d; }
        }
        if (nearest<0) return false;
        const u8 *desc=pending_names[nearest];
        pending_names[nearest]=NULL;
        unsigned size=r32(desc+8);
        u8 *p=walk_unpack(desc);
        bool ok=p && walk_append_names(walk_names+walk_pois.place_bytes,p,size,nearest);
        if (ok) {
            walk_pois.nplaces+=r32(p+4);
            walk_pois.place_bytes+=size-8;
        } else walk_partial=true;
        cz_free(p);
        if (ok) return true;
    }
}

const cz_jp_cell_t *cz_jp_first(int lat_e7,int lon_e7)
{
    if (!walk_select(lat_e7,lon_e7)) return NULL;
    if (!walk_split) return cz_jp_load(lat_e7,lon_e7);
    if (walk_names) return &walk_pois;
    walk_partial=false;
    unsigned capacity=0;
    memset(pending_names,0,sizeof pending_names);
    for (int i=0;i<9;i++) {
        const u8 *r=walk_row(walk_neighbor(i));
        if (!r) { walk_partial=true; continue; }
        unsigned size=r32(r+12);
        if (!size && !r32(r+4) && !r32(r+8) && !r32(r+16)) continue;
        if (size<=8 || size-8>WALK_LIMIT-capacity) { walk_partial=true; continue; }
        capacity+=size-8;
        pending_names[i]=r+4;
    }
    if (!capacity || !(walk_names=cz_malloc(capacity))) return NULL;
    walk_pois.places=walk_names;
    if (cz_jp_more(&walk_pois,(cz_map_point_t){0},~0u)) return &walk_pois;
    cz_free(walk_names);
    walk_names=NULL;
    walk_pois=(cz_jp_cell_t){0};
    return NULL;
}

const cz_jp_cell_t *cz_jp_nearby(int lat_e7,int lon_e7)
{
    const cz_jp_cell_t *cell=cz_jp_first(lat_e7,lon_e7);
    while (cz_jp_more(cell,(cz_map_point_t){0},~0u)) { /* up to eight neighbors */ }
    return cell;
}

/* Only explicitly shared OSM IDs may join adjacent networks. In particular,
 * stairways and overlapping floors often quantize to the same XY. */
typedef struct {
    const u8 *raw;
    cz_jp_cell_t graph;
    u16 *ids;
} walk_part_t;

static unsigned walk_shared(const walk_part_t *part,u64 node)
{
    const u8 *b=part->graph.edges+4*part->graph.nedges;
    unsigned lo=0,hi=r32(part->raw+12);
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        u64 id=walk_node(b+10*mid);
        if (node==id) return part->ids[r16(b+10*mid)];
        if (node>id) lo=mid+1;
        else hi=mid;
    }
    return WALK_VERTICES;
}

static bool walk_merge(walk_part_t parts[9],unsigned total_v,unsigned total_e)
{
    unsigned cap_v=CZ_MIN(total_v,WALK_VERTICES), cap_e=CZ_MIN(total_e,WALK_EDGES);
    u8 *out=cz_malloc(4*(cap_v+cap_e));
    if (!out) return false;
    u8 *edges=out+4*cap_v;
    unsigned nv=0,ne=0;
    bool trim=total_v>cap_v || total_e>cap_e;
    for (int i=0;i<9;i++) {
        walk_part_t *p=&parts[i];
        if (!p->raw) continue;
        const cz_jp_cell_t *g=&p->graph;
        p->ids=cz_malloc(2*g->nvertices);
        if (!p->ids) goto fail;
        memset(p->ids,0xff,2*g->nvertices);
        const u8 *b=g->edges+4*g->nedges;
        for (unsigned j=0;j<r32(p->raw+12);j++,b+=10) {
            unsigned local=r16(b);
            for (int k=0;k<i;k++) {
                if (!parts[k].raw) continue;
                unsigned id=walk_shared(&parts[k],walk_node(b));
                if (id!=WALK_VERTICES) { p->ids[local]=(u16)id; break; }
            }
            if (j && !(j&1023)) cz_yield();
        }
        walk_frame_t frame=walk_frame(i);
        for (unsigned j=0;j<g->nvertices;j++) {
            if (j && !(j&4095)) cz_yield();
            const u8 *v=g->vertices+4*j;
            int x=(int)round((i16)r16(v)*frame.scale+frame.x);
            int y=(int)round((i16)r16(v+2)+frame.y);
            if (p->ids[j]!=WALK_VERTICES) {
                /* Reprojection from either side can differ by one metre. */
                const u8 *ref=out+4*p->ids[j];
                int dx=x-(i16)r16(ref), dy=y-(i16)r16(ref+2);
                if (dx < -2 || dx>2 || dy < -2 || dy>2) goto fail;
                continue;
            }
            if (trim && i && (x < -2048 || x>2048 || y < -2048 || y>2048)) continue;
            if (nv>=cap_v) goto fail;
            walk_store(out+4*nv,x);
            walk_store(out+4*nv+2,y);
            p->ids[j]=(u16)nv++;
        }
        for (unsigned j=0;j<g->nedges;j++) {
            if (j && !(j&8191)) cz_yield();
            unsigned a=p->ids[r16(g->edges+4*j)], b2=p->ids[r16(g->edges+4*j+2)];
            if (a==WALK_VERTICES || b2==WALK_VERTICES) continue;
            if (ne>=cap_e || a==b2) goto fail;
            walk_store(edges+4*ne,a);
            walk_store(edges+4*ne+2,b2);
            ne++;
        }
    }
    cz_jp_walk_reset();
    cz_free(walk_joined);
    walk_joined=out;
    walk_wide=(cz_jp_cell_t){.vertices=out,.edges=edges,.nvertices=nv,.nedges=ne};
    return true;
fail:
    cz_free(out);
    return false;
}

/* Keep the original NET2 record, including its border IDs, intact when
 * publishing a merged graph. A retry must never parse a merged edge span
 * as a NET2 record. Neither cached graph depends on the lifetime of POIs. */
static const cz_jp_cell_t *walk_join(unsigned requested)
{
    unsigned mask=0;
    const u8 *descs[9]={0};
    for (int i=1;i<9;i++) {
        if (!(requested & (1u<<i))) continue;
        const u8 *r=walk_row(walk_neighbor(i));
        if (!r || !r32(r+28)) continue;
        mask|=1u<<i;
        descs[i]=r+20;
    }
    if (!mask) return &walk_cell;
    /* A larger window may have trimmed its outer vertices to fit u16.
     * Rebuild narrower requests to restore their complete coverage. */
    if (walk_joined && walk_mask==mask) return &walk_wide;
    walk_part_t parts[9]={{.raw=walk_data,.graph=walk_cell}};
    unsigned nv=walk_cell.nvertices, ne=walk_cell.nedges, budget=2*WALK_LIMIT;
    unsigned loaded=0;
    for (int i=1;i<9;i++) {
        const u8 *d=descs[i];
        if (!d || r32(d+8)>budget) continue;
        u8 *p=walk_read_graph(d,&parts[i].graph);
        if (!p) continue;
        unsigned cost=16+4*(r32(p+4)+r32(p+8))+10*r32(p+12);
        if (cost>budget) { cz_free(p); continue; }
        parts[i].raw=p;
        loaded|=1u<<i;
        budget-=cost;
        nv+=parts[i].graph.nvertices;
        ne+=parts[i].graph.nedges;
    }
    bool merged=nv>walk_cell.nvertices && walk_merge(parts,nv,ne);
    if (merged) walk_mask=loaded;
    for (int i=0;i<9;i++) {
        cz_free(parts[i].ids);
        if (i) cz_free((void *)parts[i].raw);
    }
    return merged ? &walk_wide : &walk_cell;
}

const cz_jp_cell_t *cz_jp_corridor(int lat_e7,int lon_e7,cz_map_point_t a,cz_map_point_t b)
{
    const cz_jp_cell_t *home=cz_jp_load(lat_e7,lon_e7);
    if (!home || !walk_split) return home;
    /* A quarter kilometre leaves room for both snapping and short detours.
     * The caller may still request a 3x3 window on a disconnected route. */
    double east=111320*cos(((walk_key>>16)+.5)*(3.141592653589793/7200.0))/80.0;
    double north=110940.0/80.0;
    unsigned mask=0;
    for (int i=1;i<9;i++) {
        if ((walk_dx[i]<0 && CZ_MIN(a.east,b.east)>250-east) ||
            (walk_dx[i]>0 && CZ_MAX(a.east,b.east)<east-250) ||
            (walk_dy[i]<0 && CZ_MIN(a.north,b.north)>250-north) ||
            (walk_dy[i]>0 && CZ_MAX(a.north,b.north)<north-250)) continue;
        mask|=1u<<i;
    }
    return mask ? walk_join(mask) : home;
}

const cz_jp_cell_t *cz_jp_extended(int lat_e7,int lon_e7)
{
    const cz_jp_cell_t *home=cz_jp_load(lat_e7,lon_e7);
    return home && walk_split ? walk_join(0x1feu) : home;
}

#include "jp_long.inc"
