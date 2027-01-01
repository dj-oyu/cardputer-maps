/* Drive the bookmark menu with an in-memory FAT-like file and key events. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <cz/ui.h>
#include <cz/vfs.h>
#include "saved.h"
#include "tokyo.h"

static u8 file[1024], temp[1024];
static size_t length, pending;
static int key, alerts;
static const char *input;
static bool japan=true;
static const char *path(void) { return japan?"/sd/maps/japan.fav":"/sd/maps/local-jp-5590-1427.fav"; }
int cz_stat(const char *s, cz_stat_t *st)
{
    assert(!strcmp(s,path()));
    st->size=length;
    return length ? 0 : -CZ_ENOENT;
}
int cz_open(const char *s,int flags,cz_file_t **f)
{
    if (strcmp(s,path())) return -CZ_ENOENT;
    *f=(cz_file_t *)file;
    return 0;
}
ssize_t cz_read(cz_file_t *f,void *buf,size_t n)
{
    assert(n==length);
    memcpy(buf,file,n);
    return n;
}
int cz_close(cz_file_t *f) { return 0; }
int cz_write_file(const char *s,const void *buf,size_t n)
{
    assert(strstr(s,".tmp") && n<=sizeof temp);
    memcpy(temp,buf,n);
    pending=n;
    return 0;
}
int cz_rename(const char *a,const char *b)
{
    assert(!strcmp(b,path()));
    memcpy(file,temp,pending);
    length=pending;
    return 0;
}
bool cz_map_tokyo(void) { return false; }
int cz_map_pack_active(void) { return 32; }
const char *cz_map_pack_name(int i) { return "jp-5590-1427"; }
const char *cz_map_optional(const char *n,const char *fallback) { return fallback; }
const cz_map_grid_t *cz_map_grid(int i) { return NULL; }
const cz_font_t cz_font_6x8={0}, cz_font_8x16={0};
void cz_gfx_present(void) {}
void cz_gfx_fill_rect(int x,int y,int w,int h,cz_color_t c) {}
int cz_gfx_text(int x,int y,const char *s,const cz_font_t *f,cz_color_t fg,cz_color_t bg) { return 0; }
int cz_gfx_text_right(int x,int y,const char *s,const cz_font_t *f,cz_color_t fg,cz_color_t bg) { return 0; }
void cz_ui_message(const char *a,const char *b) { alerts++; }
bool cz_ui_confirm(const char *a,const char *b) { return true; }
bool cz_ui_should_quit(void) { return !key; }
int cz_ui_get_event(cz_ui_event_t *ev,int delay)
{
    ev->type=CZ_UI_EV_KEY;
    ev->key.code=key;
    ev->key.action=CZ_KEY_PRESSED;
    key=0;
    return ev->type;
}
int cz_ui_input(const char *a,const char *b,char *buf,size_t n,bool hidden)
{
    return snprintf(buf,n,"%s",input);
}

int main(void)
{
    cz_map_bookmark_t t={356812000,1397671000}, s={430687000,1413508000}, out;
    char name[40]={0};
#define MENU(at) cz_map_saved_japan(false,at,&out,name,sizeof name)
    key=CZ_KEY_A; input="Tokyo";
    assert(!MENU(t) && length==44 && !memcmp(file,"JPF1",4));
    key=CZ_KEY_A; input="";
    assert(!MENU(s) && length==84);
    key=CZ_KEY_ENTER;
    assert(MENU(s) && out.lat_e7==t.lat_e7 && out.lon_e7==t.lon_e7 && !strcmp(name,"Tokyo"));
    key=CZ_KEY_D;
    assert(!MENU(s) && length==44);
    key=CZ_KEY_ENTER;
    assert(MENU(t) && out.lat_e7==s.lat_e7 && out.lon_e7==s.lon_e7 && !strcmp(name,"43.06870, 141.35080"));
    assert(!alerts);
    file[7]=255;
    key=CZ_KEY_A;
    assert(!MENU(t) && alerts==1 && length==44 && file[7]==255);
    japan=false; length=0;
    cz_map_point_t local={-80,93}, pin;
    key=CZ_KEY_A; input="old";
    assert(!cz_map_saved(false,false,local,&pin) && length==40 && !memcmp(file,"LOC1",4));
    key=CZ_KEY_ENTER;
    assert(cz_map_saved(false,false,local,&pin) && pin.east==-80 && pin.north==93);
    puts("Japan and local bookmarks passed");
}
