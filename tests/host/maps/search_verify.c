/* Exercise the real device parser on a PC-generated page set. */
#include <stdio.h>
#include <assert.h>
#include <stdlib.h>
#include "../../../apps/maps/search_global.c"

static const char *data, *indexfile;
static int pages;

void *cz_malloc(size_t n) { return malloc(n); }
void cz_free(void *p) { free(p); }
void cz_yield(void) {}
int cz_open(const char *name, int flags, cz_file_t **out)
{
    assert(flags==CZ_O_RDONLY);
    const char *path=strstr(name,"walk") ? indexfile : data;
    if (!path) return -CZ_ENOENT;
    *out=(cz_file_t *)fopen(path,"rb");
    return *out ? 0 : -CZ_ENOENT;
}
int cz_close(cz_file_t *f) { return fclose((FILE *)f); }
i64 cz_fsize(cz_file_t *f)
{
    assert(!fseek((FILE *)f,0,SEEK_END));
    return ftell((FILE *)f);
}
i64 cz_seek(cz_file_t *f, i64 pos, int mode)
{
    assert(mode==CZ_SEEK_SET);
    return fseek((FILE *)f,pos,SEEK_SET)?-1:pos;
}
ssize_t cz_read(cz_file_t *f, void *buf, size_t n)
{
    if (n==PAGE) ++pages;
    return fread(buf,1,n,(FILE *)f);
}

int main(int argc, char **argv)
{
    assert(argc>=3);
    data=argv[1];
    cz_jp_global_hit_t hits[24];
    if (!strcmp(argv[2],"corrupt")) {
        assert(cz_jp_global_find("duplicate",hits,24)<0);
        return 0;
    }
    if (!strcmp(argv[2],"fixture")) {
        assert(cz_jp_global_find("東京都千代田区丸の内１丁目９番１号",hits,24)==1);
        assert(hits[0].lat_e7==356812000 && hits[0].lon_e7==1397640000);
        assert(cz_jp_global_find("さっぽろえき",hits,24)==1);
        assert(cz_jp_global_find("札幌",hits,24)==1);
        assert(cz_jp_global_find("ＳＡＰＰＯＲＯ",hits,24)==1);
        assert(cz_jp_global_find("duplicate",hits,24)==24);
        assert(hits[0].lat_e7==356800000);
        assert(cz_jp_global_find("z",hits,24)==0);
        assert(cz_jp_global_find("",hits,24)<0);
        return 0;
    }
    assert(cz_jp_global_find("tokyo",hits,24)<0);
    indexfile=argv[2];
    for (int i=3;i<argc;i++) {
        pages=0;
        int n=cz_jp_global_find(argv[i],hits,24);
        printf("%s: %d matches, %d pages",argv[i],n,pages);
        assert(n>0);
        printf(", %s %d %d\n",hits[0].name,hits[0].lat_e7,hits[0].lon_e7);
    }
    return 0;
}
