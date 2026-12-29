#include "tokyo.h"
#include "places.h"
#include <string.h>
#ifndef CZ_MAP_PLACES_HOST
#include "search.h"
#include "regions.h"
#include <cz/kernel.h>
#include <cz/mem.h>
#include <cz/ui.h>
#include <cz/vfs.h>
#include <math.h>
#include <stdio.h>
#endif

enum { MAX_BYTES = 4+2048*128, RESULTS = 32 };

static bool contains(const char *text, const char *term, size_t n)
{
    for (; *text; ++text)
        if (!strncasecmp(text, term, n)) return true;
    return false;
}

static bool matches(const char *name, const char *tags, const char *q)
{
    while (*q) {
        while (*q == ' ') ++q;
        const char *start = q;
        while (*q && *q != ' ') ++q;
        size_t n = q - start;
        if (n && !contains(name,start,n) && !contains(tags,start,n)) return false;
    }
    return true;
}

static int insert(cz_map_place_t *out, int used, int cap, cz_map_point_t origin,
                  int x, int y, const char *name, int relevance, i64 d)
{
    if (d<0) {
        i64 dx = origin.east-x, dy = origin.north-y;
        d = dx*dx + dy*dy;
    }
    int at = used;
    while (at > 0 && (out[at-1].relevance < relevance ||
            (out[at-1].relevance == relevance && out[at-1].distance2 > d))) --at;
    if (at == cap) return used;
    if (used < cap) ++used;
    for (int i = used-1; i > at; --i) out[i] = out[i-1];
    out[at] = (cz_map_place_t){{x,y},name,d,relevance};
    return used;
}

int cz_map_places(const u8 *data, size_t size, const char *query, cz_map_point_t origin,
                  cz_map_place_t *out, int capacity)
{
    return cz_map_rank(data,size,query,origin,NULL,out,capacity);
}

int cz_map_rank(const u8 *data, size_t size, const char *query, cz_map_point_t origin,
                const float *scores, cz_map_place_t *out, int capacity)
{
    return cz_map_rank_distances(data,size,query,origin,scores,NULL,out,capacity);
}

int cz_map_rank_distances(const u8 *data, size_t size, const char *query, cz_map_point_t origin,
                          const float *scores, const float *distances, cz_map_place_t *out, int capacity)
{
    if (!data || !query || !out || capacity <= 0 || size < 132 || size > MAX_BYTES ||
        origin.east < -20000 || origin.east > 20000 || origin.north < -20000 || origin.north > 20000 ||
        (size-4)%128 || memcmp(data,"POI1",4)) return -CZ_EINVAL;
    int used = 0;
    for (size_t i = 4; i < size; i += 128) {
#ifndef CZ_MAP_PLACES_HOST
        if ((i-4) % (128*64) == 0) cz_yield();
#endif
        const u8 *p = data+i;
        int x = (i16)(p[0] | (p[1]<<8)), y = (i16)(p[2] | (p[3]<<8));
        const char *name = (const char *)p+4, *tags = (const char *)p+64;
        if (x < -20000 || x > 20000 || y < -20000 || y > 20000 ||
            !name[0] || name[59] || tags[63]) return -CZ_EINVAL;
        bool literal = matches(name,tags,query);
        float sim = scores ? scores[(i-4)/128] : 0;
        if (!(sim >= -1.01f && sim <= 1.01f)) return -CZ_EIO;
        if (literal || sim >= 0.30f) {
            /* Keep literal matches first, then cosine bands, nearest within each band. */
            int relevance = literal ? 101 : (int)(sim*100+0.5f);
            float d=distances ? distances[(i-4)/128] : -1;
            if (distances && !(d>=0 && d<=3200000000.0f)) return -CZ_EIO;
            used = insert(out,used,capacity,origin,x,y,name,relevance,(i64)d);
        }
    }
    return used;
}

#ifndef CZ_MAP_PLACES_HOST
/* Leave the compass and the map attribution unobstructed. The box wraps
 * at word or glyph boundaries, including names without ASCII spaces. */
void cz_map_pin_detail(const char *name, cz_map_point_t pin, cz_map_point_t from,
                       const char *origin)
{
    if (!name[0]) return;
    const cz_color_t ink=CZ_RGB(18,42,62), mint=CZ_RGB(89,235,194);
    const cz_font_t *font=&cz_font_6x8;
    const cz_rect_t box={CZ_MAP_PANE_X+6,65,310,125};
    int lines=cz_gfx_text_box(&box,name,font,CZ_WHITE,ink,CZ_ALIGN_LEFT,10,false);
    int bottom=box.y0+10*CZ_CLAMP(lines,1,6);
    cz_gfx_round_rect(CZ_MAP_PANE_X,46,108,bottom+23-46,6,ink,true);
    cz_gfx_circle(box.x0+3,55,3,CZ_RGB(255,106,106),true);
    cz_gfx_text(box.x0+11,52,"PIN",font,mint,ink);
    cz_gfx_text_right(box.x1,52,"W Clear",font,CZ_WHITE,ink);
    cz_gfx_text_box(&box,name,font,CZ_WHITE,ink,CZ_ALIGN_LEFT,10,true);
    cz_gfx_hline(box.x0,bottom+3,box.x1-box.x0,CZ_RGB(53,81,99));
    char buf[24];
    if (origin) {
        int d=(int)round(hypot(pin.east-from.east,pin.north-from.north));
        snprintf(buf,sizeof buf,"%s  %d m",origin,d);
    } else snprintf(buf,sizeof buf,"No fix");
    cz_gfx_text(box.x0,bottom+9,buf,font,mint,ink);
}

static int town(const char *query, cz_map_point_t origin, cz_map_place_t *out)
{
    static const struct { int x,y; const char *name, *tags; } places[] = {
        {-352,46,"Park","leisure"}, {116,87,"Plaza","square"}, {453,-109,"Gardens","park"},
        {-380,-182,"Market","shop"}, {466,268,"Hilltop","view"}, {-646,320,"Oak Hill","park"},
        {953,275,"Meadow","park"}, {91,-514,"Marina","boat"}, {-96,-61,"Cafe","food coffee"},
        {88,-77,"Library","books"}, {311,60,"Hall","civic"}, {-325,-62,"Gate","historic"}
    };
    int used = 0;
    for (unsigned i = 0; i < CZ_ARRAY_SIZE(places); ++i)
        if (matches(places[i].name,places[i].tags,query))
            used = insert(out,used,RESULTS,origin,places[i].x,places[i].y,places[i].name,0,-1);
    return used;
}

/* The view is paused in this dialog. Reuse distances until the user closes it. */
static float *nearby(const u8 *data, size_t size, cz_map_point_t origin, int backend)
{
    if (size<132 || size>MAX_BYTES || (size-4)%128 || memcmp(data,"POI1",4)) return NULL;
    unsigned count=(size-4)/128;
    float *d=cz_malloc(3*count*sizeof(float));
    if (!d) return NULL;
    float *xy=d+count;
    for (unsigned i=0; i<count; ++i) {
        const u8 *p=data+4+128*i;
        xy[2*i]=(i16)(p[0]|p[1]<<8)-origin.east;
        xy[2*i+1]=(i16)(p[2]|p[3]<<8)-origin.north;
    }
    if (backend==MAP_QPU) {
        if (cz_map_qpu_distance(xy,count,d)) {
            cz_free(d);
            return NULL;
        }
    } else cz_map_neon_distance(xy,count,d);
    return d;
}

bool cz_map_choose(cz_map_point_t origin, cz_map_point_t *selected, int backend)
{
    return cz_map_choose_named(origin,selected,backend,NULL,0);
}

bool cz_map_choose_named(cz_map_point_t origin, cz_map_point_t *selected, int backend,
                         char *name, size_t capacity)
{
    const char *path = cz_map_sapporo() ? "/sd/maps/jp/places.bin" : cz_map_optional("places.bin","/sd/maps/places.bin");
    char *data = NULL;
    size_t size = 0;
    if (cz_map_pack_active()>=0 || cz_map_tokyo() || cz_map_sapporo()) {
        cz_stat_t st;
        if (cz_stat(path,&st) < 0 || !st.size || st.size > MAX_BYTES ||
            cz_read_file(path,&data,&size) < 0) {
            cz_ui_message("Places","No readable places in this map");
            return false;
        }
    }
    bool ok = false;
    float *distance2=NULL;
    char query[96] = "";
    cz_map_search_t search = {0};
    bool ready = data && backend != MAP_LITERAL && cz_map_search_open(&search,(u8 *)data,size,cz_map_sapporo());
    if (data && backend == MAP_QPU && !ready) {
        cz_ui_message("QPU search","Missing or outdated vectors.bin");
        cz_free(data);
        return false;
    }
    const char *title = !ready ? "Find / text" : backend == MAP_NEON ? "Find / NEON" : "Find / QPU";
    while (!cz_ui_should_quit() && cz_ui_input(title,
           "Name or type (cafe, park, shop)\nEnter empty for nearby",query,sizeof query,false) >= 0) {
        cz_map_place_t hits[RESULTS];
        const float *scores = NULL;
        if (ready && cz_map_query(&search.index,query,search.query)) {
            u64 launch = 0;
            if (cz_map_score(&search,backend,&launch) < 0) {
                cz_ui_message("Search failed","QPU unavailable or job failed. Use V for NEON.");
                break;
            }
            scores = search.scores;
        }
        if (!query[0] && data && backend!=MAP_LITERAL && !distance2) {
            distance2=nearby((const u8 *)data,size,origin,backend);
            if (!distance2 && backend==MAP_QPU) {
                cz_ui_message("Nearby","QPU unavailable. Use V for NEON.");
                break;
            }
        }
        int n = data ? cz_map_rank_distances((u8 *)data,size,query,origin,scores,distance2,hits,RESULTS)
                     : town(query,origin,hits);
        if (n <= 0) {
            cz_ui_message("Places",n ? "Invalid places.bin" : "No matching places");
            if (n < 0) break;
            continue;
        }
        const char *names[RESULTS], *distances[RESULTS];
        char values[RESULTS][12];
        for (int i = 0; i < n; ++i) {
            names[i] = hits[i].name;
            snprintf(values[i],sizeof values[i],"%d m",(int)round(sqrt(hits[i].distance2)));
            distances[i] = values[i];
        }
        int choice = cz_ui_menu_ex(scores ? "Best matches" : "Nearest places",names,distances,n,0);
        if (choice >= 0 && choice < n) {
            *selected = hits[choice].pos;
            if (name && capacity) snprintf(name,capacity,"%s",names[choice]);
            ok = true;
            break;
        }
    }
    if (distance2) cz_free(distance2);
    cz_map_search_close(&search);
    if (data) cz_free(data);
    return ok;
}
#endif
