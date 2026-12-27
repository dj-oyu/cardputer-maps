#include "vector.h"
#include <math.h>
#include <string.h>

enum { ROW = CZ_MAP_DIM*sizeof(float), KEY = 48, WORD = KEY+ROW };

static u32 le32(const u8 *p)
{
    return p[0] | ((u32)p[1]<<8) | ((u32)p[2]<<16) | ((u32)p[3]<<24);
}

static bool unit(const float *row, bool allow_empty)
{
    float norm = 0;
    for (unsigned i = 0; i < CZ_MAP_DIM; ++i) {
        float x = row[i];
        if (!(x >= -1 && x <= 1)) return false;
        norm += x*x;
    }
    return (allow_empty && norm == 0) || fabsf(norm-1) < 0.001f;
}

int cz_map_vectors(cz_map_vectors_t *v, const u8 *data, size_t size,
                   const u8 *places, size_t bytes)
{
    if (!v) return -CZ_EINVAL;
    *v = (cz_map_vectors_t){0};
    if (!data || (uintptr_t)data % _Alignof(float) || size < 16 ||
        !places || bytes < 4 || memcmp(data,"VEC1",4) || memcmp(places,"POI1",4))
        return -CZ_EINVAL;
    unsigned count = le32(data+4), words = le32(data+8);
    if (!count || count > 2048 || !words || words > 1024 ||
        bytes != 4 + count*128 || size != 16 + count*ROW + words*WORD) return -CZ_EINVAL;
    u32 hash = 2166136261u;
    for (size_t i = 0; i < bytes; ++i) hash = (hash ^ places[i])*16777619u;
    if (hash != le32(data+12)) return -CZ_EINVAL;

    const float *rows = (const float *)(data+16);
    const u8 *dict = data+16+count*ROW;
    for (unsigned i = 0; i < count; ++i)
        if (!unit(rows+i*CZ_MAP_DIM,true)) return -CZ_EINVAL;
    for (unsigned i = 0; i < words; ++i) {
        const u8 *entry = dict+i*WORD;
        if (!entry[0] || entry[KEY-1] || !unit((const float *)(entry+KEY),false))
            return -CZ_EINVAL;
    }
    *v = (cz_map_vectors_t){rows,dict,count,words};
    return 0;
}

/* Fold full-width katakana to hiragana. Other UTF-8 bytes compare literally.
 * Kana occupy three bytes in both forms, so matching preserves byte offsets. */
static unsigned next(const u8 **cursor)
{
    const u8 *p = *cursor;
    if (*p == 0xe3 && (p[1]&0xc0) == 0x80 && (p[2]&0xc0) == 0x80) {
        unsigned cp = 0x3000 + ((p[1]&63)<<6) + (p[2]&63);
        *cursor += 3;
        return cp >= 0x30a1 && cp <= 0x30f6 ? cp-0x60 : cp;
    }
    ++*cursor;
    return *p;
}

static unsigned prefix(const u8 *text, const u8 *word)
{
    const u8 *p = text;
    while (*word) {
        if (!*p || next(&p) != next(&word)) return 0;
    }
    return (unsigned)(p-text);
}

static bool latin(u8 c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

static unsigned token_width(const u8 *p)
{
    if (latin(*p)) return 1;
    /* Include Latin-1 accents in words such as café. */
    return *p == 0xc3 && (p[1]&0xc0) == 0x80 ? 2 : 0;
}

int cz_map_query(const cz_map_vectors_t *v, const char *text, float *query)
{
    if (!query) return 0;
    memset(query,0,ROW);
    if (!v || !v->dict || !text) return 0;
    int matches = 0;
    const u8 *p = (const u8 *)text;
    while (*p) {
        const u8 *start = p;
        if (token_width(p)) {
            while (token_width(p)) p += token_width(p);
        } else if (*p < 128 || (*p&0xc0) == 0x80) {
            ++p;
            continue;
        }
        size_t length = (size_t)(p-start);
        unsigned best = 0;
        const float *row = NULL;
        for (unsigned i = 0; i < v->words; ++i) {
            const u8 *entry = v->dict+i*WORD;
            if (length) {
                if (length >= KEY || entry[length] ||
                    strncasecmp((const char *)start,(const char *)entry,length)) continue;
                row = (const float *)(entry+KEY);
                break;
            }
            if (entry[0] != *start) continue;
            unsigned bytes = prefix(start,entry);
            if (bytes > best) {
                best = bytes;
                row = (const float *)(entry+KEY);
            }
        }
        if (!length) p += best ? best : 1;
        if (row) {
            ++matches;
            for (int k = 0; k < CZ_MAP_DIM; ++k) query[k] += row[k];
        }
    }
    float norm = 0;
    for (int k = 0; k < CZ_MAP_DIM; ++k) norm += query[k]*query[k];
    if (!norm) return 0;
    float scale = 1.0f/sqrtf(norm);
    for (int k = 0; k < CZ_MAP_DIM; ++k) query[k] *= scale;
    return matches;
}

void cz_map_scalar(const float *rows, unsigned count, const float *query, float *scores)
{
    for (unsigned i = 0; i < count; ++i, rows += CZ_MAP_DIM) {
        float sum = 0;
        for (int k = 0; k < CZ_MAP_DIM; ++k) sum += rows[k]*query[k];
        scores[i] = sum;
    }
}

void cz_map_neon_distance(const float *xy, unsigned count, float *distance2)
{
    unsigned i=0;
#if defined(__aarch64__) && defined(__ARM_NEON)
    typedef float f4 __attribute__((vector_size(16)));
    for (; i+1<count; i+=2) {
        f4 pair;
        __builtin_memcpy(&pair,xy+2*i,sizeof pair);
        f4 squares=pair*pair;
        distance2[i]=squares[0]+squares[1];
        distance2[i+1]=squares[2]+squares[3];
    }
#endif
    for (; i<count; ++i)
        distance2[i]=xy[2*i]*xy[2*i]+xy[2*i+1]*xy[2*i+1];
}

void cz_map_neon(const float *rows, unsigned count, const float *query, float *scores)
{
#if defined(__aarch64__) && defined(__ARM_NEON)
    /* Four independent SIMD accumulators avoid a single dependency chain.
     * Byte copies allow 4-byte aligned input even when a row is not 16-aligned. */
    typedef float f4 __attribute__((vector_size(16)));
    f4 q[CZ_MAP_DIM/4];
    __builtin_memcpy(q,query,ROW);
    for (unsigned i = 0; i < count; ++i, rows += CZ_MAP_DIM) {
        f4 a = {0}, b = {0}, c = {0}, d = {0};
        for (int k = 0; k < CZ_MAP_DIM/4; k += 4) {
            f4 x[4];
            __builtin_memcpy(x,rows+4*k,sizeof x);
            a += x[0]*q[k];
            b += x[1]*q[k+1];
            c += x[2]*q[k+2];
            d += x[3]*q[k+3];
        }
        f4 sum = (a+b)+(c+d);
        scores[i] = (sum[0]+sum[1])+(sum[2]+sum[3]);
    }
#else
    cz_map_scalar(rows,count,query,scores);
#endif
}
