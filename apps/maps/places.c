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

enum { MAX_BYTES = 256*1024, RESULTS = 32 };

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
                  int x, int y, const char *name, int relevance)
{
    int dx = origin.east-x, dy = origin.north-y;
    int d = dx*dx + dy*dy;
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
    if (!data || !query || !out || capacity <= 0 || size < 132 || size > MAX_BYTES ||
        origin.east < -2048 || origin.east > 2048 || origin.north < -2048 || origin.north > 2048 ||
        (size-4)%128 || memcmp(data,"POI1",4)) return -CZ_EINVAL;
    int used = 0;
    for (size_t i = 4; i < size; i += 128) {
#ifndef CZ_MAP_PLACES_HOST
        if ((i-4) % (128*64) == 0) cz_yield();
#endif
        const u8 *p = data+i;
        int x = (i16)(p[0] | (p[1]<<8)), y = (i16)(p[2] | (p[3]<<8));
        const char *name = (const char *)p+4, *tags = (const char *)p+64;
        if (x < -700 || x > 700 || y < -530 || y > 530 ||
            !name[0] || name[59] || tags[63]) return -CZ_EINVAL;
        bool literal = matches(name,tags,query);
        float sim = scores ? scores[(i-4)/128] : 0;
        if (!(sim >= -1.01f && sim <= 1.01f)) return -CZ_EIO;
        if (literal || sim >= 0.30f) {
            /* Keep literal matches first, then cosine bands, nearest within each band. */
            int relevance = literal ? 101 : (int)(sim*100+0.5f);
            used = insert(out,used,capacity,origin,x,y,name,relevance);
        }
    }
    return used;
}

#ifndef CZ_MAP_PLACES_HOST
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
            used = insert(out,used,RESULTS,origin,places[i].x,places[i].y,places[i].name,0);
    return used;
}

bool cz_map_choose(cz_map_point_t origin, cz_map_point_t *selected, int backend)
{
    const char *path = cz_map_sapporo() ? "/sd/maps/jp/places.bin" : "/sd/maps/places.bin";
    char *data = NULL;
    size_t size = 0;
    if (cz_map_tokyo() || cz_map_sapporo()) {
        cz_stat_t st;
        if (cz_stat(path,&st) < 0 || !st.size || st.size > MAX_BYTES ||
            cz_read_file(path,&data,&size) < 0) {
            cz_ui_message("Places","Missing or unreadable /sd/maps/places.bin");
            return false;
        }
    }
    bool ok = false;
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
        int n = data ? cz_map_rank((u8 *)data,size,query,origin,scores,hits,RESULTS)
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
            ok = true;
            break;
        }
    }
    cz_map_search_close(&search);
    if (data) cz_free(data);
    return ok;
}
#endif
