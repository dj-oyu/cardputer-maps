/* JSI1 prefix search. A page CRC covers the count, entries and padding.
 * Keys sort by UTF-8 bytes. Look up the first eligible page by its last
 * key, so a run of duplicates may cross any number of page boundaries. */
#include "jp_nav.h"
#include <cz/kernel.h>
#include <cz/mem.h>
#include <cz/ui.h>
#include <cz/vfs.h>
#include <stdio.h>
#include <string.h>

enum { PAGE=4096, LIMIT=24, KEY=96 };
static unsigned word(const u8 *p)
{
    return p[0] | (u32)p[1]<<8 | (u32)p[2]<<16 | (u32)p[3]<<24;
}

static int fetch(cz_file_t *f, unsigned index, u8 *page)
{
    i64 off=(i64)index*PAGE;
    if (cz_seek(f,off,CZ_SEEK_SET)!=off || cz_read(f,page,PAGE)!=PAGE) return -CZ_EIO;
    u32 crc=~0u;
    for (int i=0;i<PAGE-4;++i) {
        crc^=page[i];
        for (int b=0;b<8;++b) crc=(crc>>1)^(0xedb88320u & (0u-(crc&1u)));
    }
    return ~crc==word(page+PAGE-4) ? 0 : -CZ_EINVAL;
}

/* See normalize() in search_index.py. Transformations never grow the key. */
static bool make_key(char *dst, const char *src)
{
    size_t n=strnlen(src,KEY);
    if (n>=KEY) return false;
    const u8 *p=(const u8 *)src, *end=p+n;
    u8 *out=(u8 *)dst;
    while (p<end) {
        if (end-p>=6 && (!memcmp(p,"丁目",6) || !memcmp(p,"番地",6))) {
            *out++='-'; p+=6; continue;
        }
        if (end-p>=3 && !memcmp(p,"番",3)) {
            *out++='-'; p+=3; continue;
        }
        if (end-p==3 && !memcmp(p,"号",3)) break;
        unsigned c=*p++;
        if (c==0xc5 && p<end && (*p==0x8c || *p==0x8d || *p==0xaa || *p==0xab)) {
            c=*p++<0x90?'o':'u';
        } else if ((c==0xe3 || c==0xef) && end-p>=2 && (p[0]&192)==128 && (p[1]&192)==128) {
            unsigned cp=((c&15)<<12)|((p[0]&63)<<6)|(p[1]&63);
            if (cp>=0xff01 && cp<=0xff5e) { c=cp-0xfee0; p+=2; }
            else if (cp==0x3000 || cp==0x30fb) { p+=2; continue; }
            else if (cp>=0x30a1 && cp<=0x30f6) {
                cp-=96;
                *out++=0xe3; *out++=0x80|((cp>>6)&63); *out++=0x80|(cp&63);
                p+=2;
                continue;
            }
        }
        if (c==' ' || c=='\t') continue;
        *out++=c>='A' && c<='Z' ? c+32 : c;
    }
    *out=0;
    return out!=(u8 *)dst;
}

static int page_rows(cz_file_t *f, unsigned page, u8 *buf, const u8 **last)
{
    int rc=fetch(f,page+1,buf);
    if (rc<0) return rc;
    unsigned n=word(buf+4);
    if (word(buf)!=page || !n || n>(PAGE-12)/13) return -CZ_EINVAL;
    const u8 *p=buf+8, *end=buf+PAGE-4;
    for (unsigned i=0;i<n;i++) {
        if (end-p<11 || !p[8] || !p[9] || p[8]>=KEY || p[9]>=KEY || p[10]>11 ||
            word(p)<190000000 || word(p)>470000000 ||
            word(p+4)<1200000000 || word(p+4)>1550000000 ||
            end-p<11+p[8]+p[9] || memchr(p+11,0,p[8]+p[9])) return -CZ_EINVAL;
        *last=p;
        p+=11+p[8]+p[9];
    }
    return (int)n;
}

static int compare(const u8 *row, const char *key, unsigned len)
{
    int delta=memcmp(row+11,key,CZ_MIN(row[8],len));
    if (delta) return delta;
    return row[8]<len ? -1 : 0;
}

static int lookup(cz_file_t *f, u8 *buf, const char *key, bool station,
                  cz_jp_global_hit_t *hits, int cap, int count)
{
    int rc=fetch(f,0,buf);
    if (rc<0) return rc;
    unsigned pages=word(buf+8), version=word(buf+24), len=strlen(key);
    if (memcmp(buf,"JSI1",4) || word(buf+4)!=PAGE || !pages || pages>524286 ||
        word(buf+12)<pages || cz_fsize(f)!=(i64)(pages+1)*PAGE) return -CZ_EINVAL;
    if (version) {
        if (version!=2 && version!=3) return -CZ_EINVAL;
        cz_file_t *walk;
        const char *path=version==3?"/sd/maps/japan/walk3.idx":"/sd/maps/japan/walk2.idx";
        if (cz_open(path,CZ_O_RDONLY,&walk)<0) return -CZ_EINVAL;
        u8 h[32];
        bool ok=cz_read(walk,h,sizeof h)==sizeof h && !memcmp(h,version==3?"JWA3":"JWA2",4) &&
                !memcmp(h+24,buf+16,8);
        cz_close(walk);
        if (!ok) return -CZ_EINVAL;
    }
    unsigned lo=0, hi=pages;
    const u8 *last=NULL;
    while (lo<hi) {
        unsigned mid=lo+(hi-lo)/2;
        int n=page_rows(f,mid,buf,&last);
        if (n<0) return n;
        if (compare(last,key,len)<0) lo=mid+1;
        else hi=mid;
    }
    for (unsigned page=lo;page<pages;page++) {
        int n=page_rows(f,page,buf,&last);
        if (n<0) return n;
        const u8 *p=buf+8;
        for (int i=0;i<n;i++,p+=11+p[8]+p[9]) {
            int cmp=compare(p,key,len);
            if (cmp>0 || (station && !cmp && p[8]!=len)) return count;
            if (cmp<0 || (station && p[10]!=1)) continue;
            int lat=(int)word(p), lon=(int)word(p+4);
            int j=0;
            while (j<count && (lat!=hits[j].lat_e7 || lon!=hits[j].lon_e7)) ++j;
            if (j<count) continue;
            hits[count].lat_e7=lat;
            hits[count].lon_e7=lon;
            memcpy(hits[count].name,p+11+p[8],p[9]);
            hits[count].name[p[9]]=0;
            if (++count==cap) return count;
        }
        cz_yield();
    }
    return count;
}

int cz_jp_global_find(const char *query, cz_jp_global_hit_t *hits, int cap)
{
    char key[KEY];
    if (!query || !hits || cap<=0 || !make_key(key,query)) return -CZ_EINVAL;
    cz_file_t *f;
    int rc=cz_open("/sd/maps/japan/search.idx",CZ_O_RDONLY,&f);
    if (rc<0) return rc;
    u8 *buf=cz_malloc(PAGE);
    if (!buf) { cz_close(f); return -CZ_ENOMEM; }
    cap=CZ_MIN(cap,LIMIT);
    rc=0;
    /* A station may have only the base name recorded in POI2. */
    static const char *const endings[]={"駅","えき","station"};
    for (unsigned i=0;!rc && i<CZ_ARRAY_SIZE(endings);i++) {
        size_t a=strlen(key), b=strlen(endings[i]);
        if (a>b && !strcmp(key+a-b,endings[i])) {
            char saved=key[a-b];
            key[a-b]=0;
            rc=lookup(f,buf,key,true,hits,cap,0);
            key[a-b]=saved;
            break;
        }
    }
    if (rc>=0 && rc<cap) rc=lookup(f,buf,key,false,hits,cap,rc);
    cz_free(buf);
    cz_close(f);
    return rc;
}

bool cz_jp_choose_global(int *lat_e7,int *lon_e7,char *name,size_t capacity)
{
    if (!lat_e7 || !lon_e7 || !name || !capacity) return false;
    char query[KEY]="";
    while (!cz_ui_should_quit() && cz_ui_input("Search Japan","Start of name or address",
                                                 query,sizeof query,false)>=0) {
        if (!query[0]) continue;
        cz_jp_global_hit_t hits[LIMIT];
        int n=cz_jp_global_find(query,hits,LIMIT);
        if (n<0) {
            cz_ui_message("Search Japan",n==-CZ_ENOENT?"Install japan/search.idx":
                          n==-CZ_ENOMEM?"Low memory":"Check search and walk data");
            return false;
        }
        if (!n) {
            cz_ui_message("Search Japan","No match. Try a shorter prefix.");
            continue;
        }
        const char *names[LIMIT], *values[LIMIT];
        char coords[LIMIT][20];
        for (int i=0;i<n;i++) {
            names[i]=hits[i].name;
            int y=hits[i].lat_e7/10000, x=hits[i].lon_e7/10000;
            snprintf(coords[i],sizeof coords[i],"%d.%03d %d.%03d",y/1000,y%1000,x/1000,x%1000);
            values[i]=coords[i];
        }
        int i=cz_ui_menu_ex(n==LIMIT?"First 24 (refine)":"Japan",names,values,n,0);
        if (i<0 || i>=n) continue;
        *lat_e7=hits[i].lat_e7;
        *lon_e7=hits[i].lon_e7;
        size_t len=strlen(hits[i].name);
        if (len>=capacity) {
            len=capacity-1;
            while (len && ((u8)hits[i].name[len]&0xc0)==0x80) --len;
        }
        memcpy(name,hits[i].name,len);
        name[len]=0;
        return true;
    }
    return false;
}
