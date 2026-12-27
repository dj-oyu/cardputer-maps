#include "vector.h"
#include "places.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void put32(u8 *p, u32 n)
{
    for (int i = 0; i < 4; ++i) p[i] = (u8)(n >> (8*i));
}

static void compare(const float *rows, unsigned count, const float *query)
{
    static float expected[2049], got[2049];
    expected[count] = got[count] = -42;
    cz_map_scalar(rows,count,query,expected);
    cz_map_neon(rows,count,query,got);
    for (unsigned i = 0; i < count; ++i)
        assert(fabsf(expected[i]-got[i]) < 0.00001f);
    assert(expected[count] == -42 && got[count] == -42);
}

void test_cpu(void)
{
    u8 places[132] = "POI1";
    _Alignas(float) u8 data[16+256+3*304] = "VEC1";
    put32(data+4,1);
    put32(data+8,3);
    u32 hash = 2166136261u;
    for (unsigned i = 0; i < sizeof places; ++i) hash = (hash^places[i])*16777619u;
    put32(data+12,hash);
    const char *keys[] = {"coffee","こーひー","こーひーや"};
    for (int i = 0; i < 3; ++i) {
        u8 *entry = data+16+256+i*304;
        strcpy((char *)entry,keys[i]);
        put32(entry+48+i*4,0x3f800000);
    }
    cz_map_vectors_t v;
    float q[64];
    assert(cz_map_vectors(&v,data,sizeof data,places,sizeof places) == 0);
    assert(cz_map_query(&v,"coffeehouse",q) == 0 && q[0] == 0);
    assert(cz_map_query(&v,"COFFEE! コーヒー",q) == 2);
    assert(fabsf(q[0]-sqrtf(.5f)) < 1e-6f && q[1] == q[0]);
    assert(cz_map_query(&v,"こーひーやにいきたい",q) == 1 && q[2] == 1);
    assert(cz_map_query(&v,"\xe3\x82",q) == 0);
    assert(cz_map_vectors(&v,data,sizeof data-1,places,sizeof places) < 0 && !v.rows);
    places[8]++;
    assert(cz_map_vectors(&v,data,sizeof data,places,sizeof places) < 0);
    places[8]--;
    data[16+256+47] = 'X';
    assert(cz_map_vectors(&v,data,sizeof data,places,sizeof places) < 0);
    data[16+256+47] = 0;
    put32(data+16,0x7fc00000);
    assert(cz_map_vectors(&v,data,sizeof data,places,sizeof places) < 0);
    put32(data+16,0x3f000000);
    assert(cz_map_vectors(&v,data,sizeof data,places,sizeof places) < 0);
    float rows[17*64+1];
    for (int i = 0; i < 17*64; ++i) rows[i+1] = (i%19-9)/48.0f;
    for (int k = 0; k < 64; ++k) q[k] = (k%13-6)/32.0f;
    compare(rows+1,17,q);
}

static size_t read_all(const char *path, u8 *buffer, size_t capacity)
{
    FILE *f = fopen(path,"rb");
    assert(f);
    size_t n = fread(buffer,1,capacity,f);
    assert(feof(f) && !ferror(f));
    fclose(f);
    return n;
}

void test_vector_files(const char *places_path, const char *vectors_path)
{
    static u8 places[262149];
    static _Alignas(float) u8 data[1024*1024];
    size_t bytes = read_all(places_path,places,sizeof places);
    size_t size = read_all(vectors_path,data,sizeof data);
    cz_map_vectors_t v;
    assert(cz_map_vectors(&v,data,size,places,bytes) == 0);
    float q[64], ref[64];
    assert(cz_map_query(&v,"coffee",ref) == 1);
    const char *inputs[] = {"こーひーがのみたい","コーヒー","きっさてん","かふぇ"};
    for (unsigned i = 0; i < CZ_ARRAY_SIZE(inputs); ++i) {
        assert(cz_map_query(&v,inputs[i],q) == 1);
        for (int k = 0; k < 64; ++k) assert(q[k] == ref[k]);
    }
    assert(cz_map_query(&v,"ひとやすみ",q) == 1);
    assert(cz_map_query(&v,"こーひーでひとやすみ",q) == 2);
    compare(v.rows,v.count,q);
    static float scores[2048];
    cz_map_place_t hits[5];
    const char *requests[] = {"こーひーがのみたい", "こーひーでひとやすみ",
                              "おなかすいた", "おみやげ", "きっさてん"};
    for (unsigned i = 0; i < CZ_ARRAY_SIZE(requests); ++i) {
        assert(cz_map_query(&v,requests[i],q) > 0);
        cz_map_neon(v.rows,v.count,q,scores);
        int n = cz_map_rank(places,bytes,requests[i],(cz_map_point_t){0,0},
                            scores,hits,CZ_ARRAY_SIZE(hits));
        assert(n > 0);
        printf("Maps kana %s: %d hits (limit 5), relevance %d\n",
               requests[i],n,hits[0].relevance);
    }
    printf("Maps vectors: %u rows, %u terms, kana queries passed\n",v.count,v.words);
}
