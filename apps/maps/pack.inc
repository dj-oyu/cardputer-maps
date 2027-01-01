/* CMP1. A catalogue entry contains no SD pointers. Remount only between frames. */
#include <stdio.h>
#define PACK_ROOT "/sd/maps/packs"
typedef struct {
    char id[16];
    unsigned entries, bytes, index_crc, bounds_crc, trip_crc, trip_size, revision;
    unsigned version, lengths[3], checksums[3], checked, valid;
    int x, y;
    cz_map_grid_t grid;
} city_pack_t;
enum { NATIONAL = 32 };
static city_pack_t packs[NATIONAL+1]; /* one transient national cell */
static u32 jp_mask;
static u8 *jp_index;
static unsigned jp_cells;
static bool jp_zip;
static u8 *jp_edges;

/* JPE1 is optional and bound to the exact JPZ1 catalogue, including
 * member checksums. A stale or missing file must not hide geometry. */
static void jp_load_edges(unsigned n, u32 catalog_crc)
{
    u8 *p=cz_malloc(16+2*n);
    if (p && read_exact_file("/sd/maps/japan/japan.edg",p,16+2*n) &&
        !memcmp(p,"JPE1",4) && r32(p+4)==n && r32(p+8)==catalog_crc &&
        r32(p+12)==crc(p+16,2*n))
        jp_edges=p;
    else cz_free(p);
}
static bool jp_load(void)
{
    if (jp_index) return true;
    cz_file_t *f;
    if (cz_open("/sd/maps/japan/japan.idx",CZ_O_RDONLY,&f)<0) return false;
    u8 h[16];
    if (cz_read(f,h,sizeof h)==sizeof h && (!memcmp(h,"JPN1",4) || !memcmp(h,"JPZ1",4)) && r32(h+8)==32) {
        unsigned n=r32(h+4);
        if (n && n<=100000 && cz_fsize(f)==16+32*n) {
            u8 *p=cz_malloc(32*n);
            if (p && cz_read(f,p,32*n)==32*n && crc(p,32*n)==r32(h+12)) {
                jp_index=p;
                jp_cells=n;
                jp_zip=!memcmp(h,"JPZ1",4);
                if (jp_zip) jp_load_edges(n,r32(h+12));
            } else cz_free(p);
        }
    }
    cz_close(f);
    return jp_index!=NULL;
}

void cz_map_japan_close(void)
{
    zip_stop();
    zip_clear();
    cz_free(jp_edges);
    jp_edges=NULL;
    cz_free(jp_index);
    jp_index=NULL;
    jp_cells=0;
    jp_zip=false;
}

bool cz_map_japan_available(void)
{
    cz_stat_t st;
    return cz_stat("/sd/maps/japan/japan.idx",&st)==0 && st.size>=48;
}

static const u8 *jp_find(unsigned x, unsigned y)
{
    if (!jp_load()) return NULL;
    unsigned lo=0, hi=jp_cells;
    u32 want=x+(y<<16);
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        const u8 *r=jp_index+32*mid;
        if (r32(r)==want) return r;
        if (r32(r)<want) lo=mid+1;
        else hi=mid;
    }
    return NULL;
}

bool cz_map_japan_contains(int lat, int lon)
{
    return lat>=190000000 && lat<=470000000 && lon>=1200000000 && lon<=1550000000 &&
           jp_find(lon/250000,lat/250000)!=NULL;
}

const char *cz_map_japan_area(void)
{
    static const char *const area[]={"Hokkaido","Tohoku","Kanto","Chubu","Kansai",
                                     "Chugoku","Shikoku","Kyushu/Okinawa"};
    for (unsigned i=0;i<8;i++) if (jp_mask & (1u<<i)) return area[i];
    return "Japan";
}
static int pack_count, active = -1;
static city_pack_t *pack;
static char city_path[96];
static const char *pack_path(const char *file)
{
    snprintf(city_path,sizeof city_path,PACK_ROOT "/%s/%s",pack->id,file);
    return city_path;
}

static bool tokyo_origin(void);

/* A mounted pack is immutable. Verify optional data once per mount,
 * without keeping another copy of the file in RAM. */
static bool sidecar_valid(const char *path, unsigned length, u32 sum)
{
    cz_file_t *f;
    if (!length || cz_open(path,CZ_O_RDONLY,&f)<0) return false;
    u8 *block=cz_malloc(4096);
    bool ok=block && cz_fsize(f)==length;
    u32 v=~0u;
    while (ok && length) {
        unsigned n=CZ_MIN(4096u,length);
        ok=cz_read(f,block,n)==(ssize_t)n;
        if (ok) for (unsigned j=0;j<n;j++) v=crc_table[(v^block[j])&255]^(v>>8);
        length-=n;
        if (!(length%65536)) cz_yield();
    }
    cz_free(block);
    cz_close(f);
    return ok && ~v==sum;
}

const char *cz_map_optional(const char *name, const char *fallback)
{
    cz_stat_t st;
    if (!city_file) return fallback;
    const char *path=pack_path(name);
    if (pack && pack->version==2) {
        static const char *const names[]={"places.bin","vectors.bin","graph.bin"};
        for (unsigned i=0;i<3;i++) if (!strcmp(name,names[i])) {
            unsigned bit=1u<<i;
            if (!(pack->checked&bit)) {
                if (sidecar_valid(path,pack->lengths[i],pack->checksums[i])) pack->valid|=bit;
                else if (pack->lengths[i]) {
                    static const char *const errors[]={"Check places.bin","Check vectors.bin","Check graph.bin"};
                    cz_ui_toast(errors[i],1500);
                }
                pack->checked|=bit;
            }
            return (pack->valid&bit) ? path : "";
        }
        return "";
    }
    /* Legacy sidecars are in the Tokyo preview grid only. */
    return tokyo_origin() && cz_stat(path,&st)<0 ? fallback : path;
}

static unsigned local_missing, local_corrupt, local_unsupported;
static bool read_pack(city_pack_t *p, const char *name, int *error)
{
    char path[96], id[16] = {0};
    u8 h[128];
    cz_stat_t st;
    *error=1;
    if (!name[0] || strlen(name)>15) return false;
    for (int i=0; name[i]; ++i) {
        char c=name[i];
        if (c>='A' && c<='Z') c+='a'-'A';
        if (!(c>='a' && c<='z') && !(c>='0' && c<='9') && c!='_' && c!='-') return false;
        id[i]=c;
    }
    if (!strcmp(id,"con") || !strcmp(id,"aux") || !strcmp(id,"nul") || !strcmp(id,"prn") ||
        (strlen(id)==4 && id[3]>='1' && id[3]<='9' &&
         (!memcmp(id,"com",3) || !memcmp(id,"lpt",3)))) return false;
    snprintf(path,sizeof path,PACK_ROOT "/%s/pack.bin",id);
    int rc=cz_stat(path,&st);
    if (rc<0) {
        if (rc==-CZ_ENOENT) *error=2;
        return false;
    }
    if (st.size!=96 && st.size!=128) {
        cz_file_t *f;
        if (st.size>=8 && cz_open(path,CZ_O_RDONLY,&f)==0) {
            if (cz_read(f,h,8)==8 && !memcmp(h,"CMP1",4) && r16(h+4)!=1 && r16(h+4)!=2)
                *error=3;
            cz_close(f);
        }
        return false;
    }
    unsigned n=st.size;
    if (!read_exact_file(path,h,n) || memcmp(h,"CMP1",4)) return false;
    if (r16(h+4)!=1 && r16(h+4)!=2) { *error=3; return false; }
    if (r16(h+4)!=(n==96?1:2) ||
        r16(h+6)!=n || crc(h,n-4)!=r32(h+n-4) || memcmp(id,h+72,16)) return false;
    *p=(city_pack_t){.entries=r32(h+8),.bytes=r32(h+12),.index_crc=r32(h+16),
        .bounds_crc=r32(h+20),.trip_crc=r32(h+28),.trip_size=r32(h+32),
        .x=(int)r32(h+36),.y=(int)r32(h+40),.revision=r32(h+68),
        .grid={.lat_e7=(int)r32(h+44),.lon_e7=(int)r32(h+48),
            .west=(int)r32(h+52),.south=(int)r32(h+56),
            .east=(int)r32(h+60),.north=(int)r32(h+64),.zone=(int)r32(h+88)}};
    p->version=r16(h+4);
    if (p->version==2) {
        static const unsigned limit[]={262148,1048576,524288};
        if (r32(h+116) || r32(h+120)) { *error=3; return false; }
        for (unsigned i=0;i<3;i++) {
            p->lengths[i]=r32(h+92+8*i);
            p->checksums[i]=r32(h+96+8*i);
            if (p->lengths[i]>limit[i] || (!p->lengths[i] && p->checksums[i])) return false;
        }
        if (!p->lengths[0] && p->lengths[1]) return false;
    }
    memcpy(p->id,id,16);
    const cz_map_grid_t *g=&p->grid;
    return p->entries && p->entries<=65535 && p->revision && p->bytes &&
        p->bytes<=512u*1024*1024 && !(p->bytes%4096) &&
        p->x>=-100000000 && p->x<=100000000 && p->y>=-100000000 && p->y<=100000000 &&
        (p->trip_size ? p->trip_size>=12 && p->trip_size<=516 && !(p->trip_size%4) : !p->trip_crc) &&
        (g->zone==9 || g->zone==0) && g->lat_e7>=-850000000 && g->lat_e7<=850000000 &&
        g->lon_e7>=-1800000000 && g->lon_e7<=1800000000 &&
        g->west>=-20000 && g->east<=20000 && g->south>=-20000 && g->north<=20000 &&
        g->west<g->east && g->south<g->north;
}

static void discover(void)
{
    pack_count=0;
    local_missing=local_corrupt=local_unsupported=0;
    cz_dir_t *dir;
    if (cz_opendir(PACK_ROOT,&dir)<0) return;
    cz_dirent_t entry;
    while (pack_count<32 && cz_readdir(dir,&entry)>0) {
        city_pack_t p;
        if (!entry.is_dir || entry.name[0]=='.') continue;
        int error;
        if (!read_pack(&p,entry.name,&error)) {
            if (error==2) local_missing++;
            else if (error==3) local_unsupported++;
            else local_corrupt++;
            continue;
        }
        int j=pack_count++;
        while (j && strcmp(p.id,packs[j-1].id)<0) {
            packs[j]=packs[j-1];
            --j;
        }
        packs[j]=p;
    }
    cz_closedir(dir);
}

int cz_map_pack_count(void) { return pack_count; }
int cz_map_pack_active(void) { return active; }
const char *cz_map_pack_name(int i) { return (i>=0 && i<pack_count) || (i==NATIONAL && active==i) ? packs[i].id : NULL; }
const cz_map_grid_t *cz_map_grid(int i) { return (i>=0 && i<pack_count) || (i==NATIONAL && active==i) ? &packs[i].grid : NULL; }
static bool tokyo_origin(void)
{
    return pack->grid.zone==9 && pack->grid.lat_e7==356812000 && pack->grid.lon_e7==1397640000 &&
        pack->x==-50206 && pack->y==-282936;
}
