/* CMP1. A catalogue entry contains no SD pointers. Remount only between frames. */
#include <stdio.h>
#define PACK_ROOT "/sd/maps/packs"
typedef struct {
    char id[16];
    unsigned entries, bytes, index_crc, bounds_crc, trip_crc, trip_size, revision;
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

const char *cz_map_optional(const char *name, const char *fallback)
{
    cz_stat_t st;
    if (!city_file) return fallback;
    const char *path=pack_path(name);
    /* Legacy sidecars are in the Tokyo preview grid only. */
    return tokyo_origin() && cz_stat(path,&st)<0 ? fallback : path;
}

static bool read_pack(city_pack_t *p, const char *name)
{
    char path[96], id[16] = {0};
    u8 h[96];
    if (!name[0] || strlen(name)>15) return false;
    for (int i=0; name[i]; ++i) {
        char c=name[i];
        if (c>='A' && c<='Z') c+='a'-'A';
        if (!(c>='a' && c<='z') && !(c>='0' && c<='9') && c!='_' && c!='-') return false;
        id[i]=c;
    }
    snprintf(path,sizeof path,PACK_ROOT "/%s/pack.bin",id);
    if (!read_exact_file(path,h,96) || memcmp(h,"CMP1",4) || r16(h+4)!=1 ||
        r16(h+6)!=96 || crc(h,92)!=r32(h+92) || memcmp(id,h+72,16)) return false;
    *p=(city_pack_t){.entries=r32(h+8),.bytes=r32(h+12),.index_crc=r32(h+16),
        .bounds_crc=r32(h+20),.trip_crc=r32(h+28),.trip_size=r32(h+32),
        .x=(int)r32(h+36),.y=(int)r32(h+40),.revision=r32(h+68),
        .grid={.lat_e7=(int)r32(h+44),.lon_e7=(int)r32(h+48),
            .west=(int)r32(h+52),.south=(int)r32(h+56),
            .east=(int)r32(h+60),.north=(int)r32(h+64),.zone=(int)r32(h+88)}};
    memcpy(p->id,id,16);
    const cz_map_grid_t *g=&p->grid;
    return p->entries && p->entries<=65535 && p->revision && p->bytes &&
        p->bytes<=512u*1024*1024 && !(p->bytes%4096) &&
        p->x>=-100000000 && p->x<=100000000 && p->y>=-100000000 && p->y<=100000000 &&
        p->trip_size<=516 && (p->trip_size || !p->trip_crc) &&
        (g->zone==9 || g->zone==0) && g->lat_e7>=-850000000 && g->lat_e7<=850000000 &&
        g->lon_e7>=-1800000000 && g->lon_e7<=1800000000 &&
        g->west>=-20000 && g->east<=20000 && g->south>=-20000 && g->north<=20000 &&
        g->west<g->east && g->south<g->north;
}

static void discover(void)
{
    pack_count=0;
    cz_dir_t *dir;
    if (cz_opendir(PACK_ROOT,&dir)<0) return;
    cz_dirent_t entry;
    while (pack_count<32 && cz_readdir(dir,&entry)>0) {
        city_pack_t p;
        if (!entry.is_dir || !read_pack(&p,entry.name)) continue;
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
