/* CMP1. A catalogue entry contains no SD pointers. Remount only between frames. */
#include <stdio.h>
#define PACK_ROOT "/sd/maps/packs"
typedef struct {
    char id[16];
    unsigned entries, bytes, index_crc, bounds_crc, trip_crc, trip_size, revision;
    int x, y;
    cz_map_grid_t grid;
} city_pack_t;
static city_pack_t packs[32];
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
const char *cz_map_pack_name(int i) { return i>=0 && i<pack_count ? packs[i].id : NULL; }
const cz_map_grid_t *cz_map_grid(int i) { return i>=0 && i<pack_count ? &packs[i].grid : NULL; }
static bool tokyo_origin(void)
{
    return pack->grid.zone==9 && pack->grid.lat_e7==356812000 && pack->grid.lon_e7==1397640000 &&
        pack->x==-50206 && pack->y==-282936;
}
