/* Validate compact place search and exercise the chooser without an SD card. */
#include <assert.h>
#include "../../../apps/maps/jp_find.c"

static int prompts, menus, messages, yields;
static bool cancel;
bool cz_jp_more(const cz_jp_cell_t *c,cz_map_point_t from,u32 r)
{ (void)c; (void)from; (void)r; return false; }
bool cz_jp_partial(void) { return false; }
u64 cz_time_us(void)
{
    static u64 t;
    return t+=5000;
}
void cz_yield(void) { ++yields; }
bool cz_ui_should_quit(void) { return false; }
void cz_ui_message(const char *title, const char *msg)
{
    assert(*title && *msg);
    ++messages;
}
int cz_ui_input(const char *title, const char *prompt, char *buf, size_t size, bool password)
{
    assert(*title && *prompt && !password);
    if (++prompts>2) return -1;
    return snprintf(buf,size,"%s",prompts==1?"absent":"cafe");
}
int cz_ui_menu_ex(const char *title, const char *const *items, const char *const *values,
                  int count, int initial)
{
    assert(*title && count==2 && !initial);
    assert(!strcmp(items[0],"北カフェ") && !strcmp(values[0],"5 m"));
    assert(!strcmp(items[1],"South Cafe") && !strcmp(values[1],"10 m"));
    ++menus;
    return cancel ? -1 : 0;
}

static u8 buf[4096];
static cz_jp_cell_t cell={.places=buf};
static void add(int x, int y, int kind, const char *name)
{
    size_t len=strlen(name);
    assert(len<256 && cell.place_bytes+6+len<=sizeof buf);
    u8 *p=buf+cell.place_bytes;
    p[0]=(u8)x; p[1]=(u16)x>>8;
    p[2]=(u8)y; p[3]=(u16)y>>8;
    p[4]=kind;
    p[5]=len;
    memcpy(p+6,name,len);
    cell.place_bytes+=6+len;
    ++cell.nplaces;
}

int main(void)
{
    cz_jp_hit_t hits[32];
    cz_map_point_t from={0,0};
#define FIND(q) cz_jp_find(&cell,from,(q),hits,32)
    assert(FIND("")==0);
    add(0,-10,2,"South Cafe");
    add(-3,4,2,"北カフェ\tNorth Cafe\tきた");
    add(0,1,1,"Station\t東京駅\tとうきょう");
    add(0,2,9,"七");
    assert(FIND("")==4 && hits[0].point.north==1);
    assert(FIND("  CaFE　NORTH  ")==1 && !strcmp(hits[0].name,"北カフェ"));
    assert(FIND("キタ かふぇ")==1 && hits[0].point.east==-3);
    assert(FIND("駅 トウキョウ")==1 && hits[0].point.north==1);
    assert(FIND("shop コンビニ")==1 && hits[0].point.north==2);
    assert(FIND("とうきょうえき")==1);
    assert(FIND("Ｎｏｒｔｈ　カフェ")==1);
    assert(FIND("absent")==0);
    assert(cz_jp_find(&cell,from,"cafe",hits,1)==1 && hits[0].point.east==-3);

    cz_map_point_t pin={9,9};
    char name[6]="";
    assert(cz_jp_choose(&cell,from,&pin,name,sizeof name));
    assert(pin.east==-3 && pin.north==4 && !strcmp(name,"北"));
    assert(messages==1 && menus==1);
    pin=from;
    prompts=1;
    cancel=true;
    assert(!cz_jp_choose(&cell,from,&pin,name,sizeof name));
    assert(!pin.east && !pin.north && menus==2);
    for (unsigned n=0, end=cell.place_bytes; n<end; ++n) {
        cell.place_bytes=n;
        assert(FIND("")<0);
        cell.place_bytes=end;
    }
    ++cell.place_bytes;
    assert(FIND("")<0);
    --cell.place_bytes;
    buf[4]=12; assert(FIND("")<0); buf[4]=2;
    buf[6]=0; assert(FIND("")<0); buf[6]='S';
    buf[6]='\t'; assert(FIND("")<0);
    cell.place_bytes=cell.nplaces=0;
    for (int i=42;i>0;i--) add(i,0,0,"Test");
    assert(FIND("")==32 && hits[0].point.east==1 && hits[31].point.east==32);
    assert(yields);
    char query[97];
    memset(query,'x',96);
    query[96]=0;
    assert(FIND(query)<0);
    cell.place_bytes=cell.nplaces=0;
    from=(cz_map_point_t){-20000, -20000};
    add(20000,20000,0,"Far");
    add(19000,19000,0,"Near");
    assert(FIND("")==2 && !strcmp(hits[0].name,"Near"));
    puts("National POI lookup, chooser and malformed records passed");
}
