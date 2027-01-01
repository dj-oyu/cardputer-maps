#include "jp_nav.h"
#include <cz/kernel.h>
#include <cz/ui.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { RESULTS=32, QUERY=96 };

/* The kind is a single byte on disk. Keep common search terms here, not
 * in every POI record. Kana and ASCII are already folded in this table. */
static const char *const kinds[]={
    "", "station train railway 駅 えき",
    "cafe café coffee かふぇ 喫茶店 きっさてん こーひー",
    "restaurant food dining 食事 飲食店 れすとらん",
    "shop store 店 みせ", "park 公園 こうえん",
    "hotel lodging 宿 ほてる", "toilets restroom wc といれ お手洗い",
    "hospital clinic 病院 びょういん",
    "convenience store shop こんびに", "bus stop ばす 停留所",
    "attraction tourism 観光 かんこう"
};

/* Keep display labels intact. Normalized bytes are no longer than the input. */
static void fold(char *s)
{
    u8 *out=(u8 *)s;
    for (u8 *p=(u8 *)s; *p;) {
        unsigned c=*p++;
        if (c==0xc5 && (*p==0x8c || *p==0x8d || *p==0xaa || *p==0xab))
            c=*p++<0x90?'o':'u';
        else if ((c==0xe3 || c==0xef) && (p[0]&192)==128 && (p[1]&192)==128) {
            unsigned cp=((c&15)<<12)|((p[0]&63)<<6)|(p[1]&63);
            if (cp>=0xff01 && cp<=0xff5e) { c=cp-0xfee0; p+=2; }
            else if (cp==0x3000) { c=' '; p+=2; }
            else if (cp>=0x30a1 && cp<=0x30f6) {
                cp-=96;
                *out++=0xe3; *out++=0x80|((cp>>6)&63); *out++=0x80|(cp&63);
                p+=2;
                continue;
            }
        }
        *out++=c>='A' && c<='Z' ? c+32 : c;
    }
    *out=0;
}

static u32 distance2(cz_map_point_t from, cz_map_point_t to)
{
    /* Each coordinate is bounded to ±20 km, so the sum fits in u32. */
    i64 dx=from.east-to.east, dy=from.north-to.north;
    return (u32)(dx*dx+dy*dy);
}

static bool in_range(cz_map_point_t p)
{
    return p.east>=-20000 && p.east<=20000 && p.north>=-20000 && p.north<=20000;
}

static void copy_label(char *dst, size_t capacity, const char *src, size_t len)
{
    if (!dst || !capacity) return;
    if (len>=capacity) {
        len=capacity-1;
        while (len && ((u8)src[len]&0xc0)==0x80) --len;
    }
    memcpy(dst,src,len);
    dst[len]=0;
}

/* Keep only spans of the nearest matches during the scan. Decode the
 * display names once, before returning ownership to the caller. */
int cz_jp_find(const cz_jp_cell_t *cell, cz_map_point_t from, const char *query,
               cz_jp_hit_t *hits, int cap)
{
    if (!cell || !query || !hits || cap<=0 || !in_range(from) ||
        (!cell->places && cell->place_bytes) || cell->nplaces>cell->place_bytes/7)
        return -CZ_EINVAL;
    cap=CZ_MIN(cap,RESULTS);
    char text[QUERY];
    size_t len=strnlen(query,sizeof text);
    if (len==sizeof text) return -CZ_EINVAL;
    memcpy(text,query,len+1);
    fold(text);
    char *terms[QUERY/2], *cursor=text;
    unsigned nt=0;
    while (*cursor) {
        if (*cursor==' ' || *cursor=='\t') { ++cursor; continue; }
        terms[nt++]=cursor;
        while (*cursor && *cursor!=' ' && *cursor!='\t') ++cursor;
        if (*cursor) *cursor++=0;
    }

    /* Test common category aliases once per term, even in dense cells. */
    u16 category[QUERY/2]={0};
    for (unsigned j=0;j<nt;j++)
        for (unsigned k=1;k<CZ_ARRAY_SIZE(kinds);k++)
            if (strstr(kinds[k],terms[j])) category[j]|=1u<<k;

    /* Station names often omit the suffix in one of the aliases. */
    char station[QUERY];
    unsigned last=nt ? nt-1 : 0;
    station[0]=0;
    if (nt) {
        size_t n=strlen(terms[last]);
        size_t suffix=n>6 && !strcmp(terms[last]+n-6,"えき") ? 6 :
                      n>3 && !strcmp(terms[last]+n-3,"駅") ? 3 : 0;
        if (suffix) {
            memcpy(station,terms[last],n-suffix);
            station[n-suffix]=0;
        }
    }

    struct match { const char *name; cz_map_point_t pos; u32 d; unsigned len; } top[RESULTS];
    int used=0;
    const u8 *p=cell->places;
    unsigned left=cell->place_bytes;
    u64 deadline=cz_time_us()+4000;
    unsigned i=0;
    for (;;) {
        for (;i<cell->nplaces;i++) {
            if (!(i%32) && cz_time_us()>=deadline) {
                cz_yield();
                deadline=cz_time_us()+4000;
            }
            if (left<6) return -CZ_EINVAL;
            cz_map_point_t pos={(i16)(p[0]|(p[1]<<8)),(i16)(p[2]|(p[3]<<8))};
            unsigned kind=p[4], bytes=p[5];
            const char *name=(const char *)p+6;
            if (!in_range(pos) || kind>=CZ_ARRAY_SIZE(kinds) || !bytes ||
                bytes>left-6 || memchr(name,0,bytes)) return -CZ_EINVAL;
            p+=6+bytes;
            left-=6+bytes;
            const char *tab=memchr(name,'\t',bytes);
            unsigned size=tab?(unsigned)(tab-name):bytes;
            if (!size) return -CZ_EINVAL;

            u32 d=distance2(from,pos);
            if (used==cap && top[used-1].d<=d) continue;
            if (nt) {
                char record[256];
                memcpy(record,name,bytes);
                record[bytes]=0;
                fold(record);
                unsigned j=0;
                while (j<nt && ((category[j]&(1u<<kind)) || strstr(record,terms[j]))) ++j;
                if (j!=nt && !(j==last && kind==1 && station[0] && strstr(record,station)))
                    continue;
            }
            int at=used;
            while (at && top[at-1].d>d) --at;
            if (used<cap) ++used;
            memmove(top+at+1,top+at,(used-at-1)*sizeof(*top));
            top[at]=(struct match){name,pos,d,size};
        }
        if (left) return -CZ_EINVAL;
        unsigned consumed=cell->place_bytes;
        if (!cz_jp_more(cell,from,used==cap?top[used-1].d:~0u)) break;
        left=cell->place_bytes-consumed;
    }
    for (int i=0;i<used;++i) {
        hits[i].point=top[i].pos;
        copy_label(hits[i].name,sizeof hits[i].name,top[i].name,top[i].len);
    }
    return used;
}

bool cz_jp_choose(const cz_jp_cell_t *cell, cz_map_point_t from, cz_map_point_t *pin,
                  char *name, size_t capacity)
{
    if (!pin) return false;
    if (!cell || !cell->nplaces) {
        cz_ui_message("Places","No place data in this area");
        return false;
    }
    char query[QUERY]="";
    while (!cz_ui_should_quit() && cz_ui_input("Find in area",
           "Name or type (cafe, park, shop)\nEnter empty for nearby",query,sizeof query,false)>=0) {
        cz_jp_hit_t hits[RESULTS];
        int n=cz_jp_find(cell,from,query,hits,RESULTS);
        if (n<0) {
            cz_ui_message("Places","Cannot read place data");
            return false;
        }
        if (!n) {
            cz_ui_message("Places","No matching places");
            continue;
        }
        const char *names[RESULTS], *distances[RESULTS];
        char values[RESULTS][12];
        for (int i=0;i<n;i++) {
            names[i]=hits[i].name;
            snprintf(values[i],sizeof values[i],"%d m",(int)round(sqrt(distance2(from,hits[i].point))));
            distances[i]=values[i];
        }
        int choice=cz_ui_menu_ex(cz_jp_partial()?"Nearby (partial)":"Nearest places",names,distances,n,0);
        if (choice>=0 && choice<n) {
            *pin=hits[choice].point;
            copy_label(name,capacity,names[choice],strlen(names[choice]));
            return true;
        }
    }
    return false;
}
