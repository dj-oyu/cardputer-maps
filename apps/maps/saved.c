#include "saved.h"
#include "tokyo.h"
#include <stdio.h>
#include <cz/ui.h>
#include <cz/vfs.h>
#include <string.h>

/* Local bookmark files contain a city tag and up to 24 little-endian
 * x/y pairs, each followed by a NUL-terminated name in a 32-byte field. */
enum { LIMIT=24, STRIDE=36 };
static int coord(const u8 *p) { return (i16)(p[0] | (p[1]<<8)); }

static int read_saved(const char *path, const char *tag, u8 *buf)
{
    memcpy(buf,tag,4);
    cz_stat_t st;
    int rc=cz_stat(path,&st);
    if (rc==-CZ_ENOENT) return 0;
    if (rc<0 || st.size<4 || st.size>4+LIMIT*STRIDE || (st.size-4)%STRIDE) return -1;
    cz_file_t *file;
    if (cz_open(path,CZ_O_RDONLY,&file)<0) return -1;
    ssize_t bytes=cz_read(file,buf,st.size);
    cz_close(file);
    if (bytes!=(ssize_t)st.size || memcmp(buf,tag,4)) return -1;
    for (int i=4; i<bytes; i+=STRIDE) {
        int x=coord(buf+i), y=coord(buf+i+2);
        if (x < -20000 || x > 20000 || y < -20000 || y > 20000 ||
            !buf[i+4] || buf[i+STRIDE-1]) return -1;
    }
    return (bytes-4)/STRIDE;
}

/* Only use an exact POI match. A nearby shop may be across the street. */
static bool address_for(bool sapporo, cz_map_point_t point, char *out)
{
    const char *path=sapporo ? "/sd/maps/jp/places.bin" :
        cz_map_optional("places.bin","/sd/maps/places.bin");
    cz_file_t *f;
    if (cz_open(path,CZ_O_RDONLY,&f)<0) return false;
    u8 records[1024];
    bool found=false;
    if (cz_read(f,records,4)==4 && !memcmp(records,"POI1",4)) {
        for (int block=0; block<256; ++block) {
            ssize_t n=cz_read(f,records,sizeof records);
            if (n<=0 || n%128) break;
            for (int i=0;i<n;i+=128) {
                const u8 *p=records+i;
                if (coord(p)!=point.east || coord(p+2)!=point.north || p[127]) continue;
                const char *addr=strchr((const char *)p+64,'\t');
                if (!addr || !addr[1] || strlen(addr+1)>31) continue;
                if (found && strcmp(out,addr+1)) {
                    cz_close(f);
                    return false;
                }
                strcpy(out,addr+1);
                found=true;
            }
        }
    }
    cz_close(f);
    return found;
}

bool cz_map_saved(bool sapporo, bool pinned, cz_map_point_t point, cz_map_point_t *selected)
{
    return cz_map_saved_named(sapporo,pinned,point,selected,NULL,0);
}

bool cz_map_saved_named(bool sapporo, bool pinned, cz_map_point_t point, cz_map_point_t *selected,
                         char *name, size_t capacity)
{
    const char *path=sapporo ? "/sd/maps/sapporo.fav" : "/sd/maps/tokyo.fav";
    const char *tmp=sapporo ? "/sd/maps/sapporo.tmp" : "/sd/maps/tokyo.tmp";
    const char *id=sapporo || cz_map_tokyo() ? NULL : cz_map_pack_name(cz_map_pack_active());
    char local[64], temp[64];
    if (id) {
        /* Keep user data outside the replaceable pack directory. */
        snprintf(local,sizeof local,"/sd/maps/local-%s.fav",id);
        snprintf(temp,sizeof temp,"/sd/maps/local-%s.tmp",id);
        path=local;
        tmp=temp;
    }
    u8 buf[4+LIMIT*STRIDE]={0};
    int count=read_saved(path,id ? "LOC1" : sapporo ? "SAP1" : "TYO1",buf);
    if (count<0) {
        cz_ui_message("Saved places","Cannot read bookmarks");
        return false;
    }
    const cz_map_grid_t *g=sapporo ? NULL : cz_map_grid(cz_map_pack_active());
    int west=g?g->west:-700, east=g?g->east:700;
    int south=g?g->south:-530, north=g?g->north:530;
    int cursor=0;
    while (!cz_ui_should_quit()) {
        const cz_color_t ink=CZ_RGB(18,42,62), mint=CZ_RGB(89,235,194);
        int top=CZ_MAX(0,cursor-4);
        cz_gfx_fill_rect(0,CZ_UI_APP_Y,320,CZ_UI_APP_H,ink);
        cz_gfx_text(9,18,"Bookmarks",&cz_font_8x16,mint,ink);
        char info[56];
        snprintf(info,sizeof info,"%d / %d",count,LIMIT);
        cz_gfx_text_right(310,22,info,&cz_font_6x8,CZ_WHITE,ink);
        if (!count) cz_gfx_text(10,70,"No bookmarks yet",&cz_font_8x16,CZ_WHITE,ink);
        for (int i=top; i<count && i<top+5; ++i) {
            int y=39+(i-top)*20;
            cz_color_t bg=i==cursor ? CZ_RGB(20,93,178) : ink;
            cz_gfx_fill_rect(4,y,312,19,bg);
            cz_gfx_text(10,y+1,(char *)buf+8+i*STRIDE,&cz_font_8x16,CZ_WHITE,bg);
        }
        bool can_add=count<LIMIT && point.east>=west && point.east<=east &&
                     point.north>=south && point.north<=north;
        cz_gfx_fill_rect(6,146,58,18,can_add?mint:CZ_RGB(115,134,148));
        cz_gfx_text(20,151,"A Add",&cz_font_6x8,ink,can_add?mint:CZ_RGB(115,134,148));
        cz_gfx_fill_rect(70,146,58,18,count?CZ_WHITE:CZ_RGB(115,134,148));
        cz_gfx_text(84,151,"D Del",&cz_font_6x8,ink,count?CZ_WHITE:CZ_RGB(115,134,148));
        cz_gfx_text(146,151,"Enter Go    Esc Back",&cz_font_6x8,CZ_WHITE,ink);
        cz_gfx_present();
        cz_ui_event_t ev;
        if (cz_ui_get_event(&ev,-1)==CZ_UI_EV_QUIT) break;
        if (!cz_ui_key_down(&ev)) continue;
        int k=ev.key.code;
        if (k==CZ_KEY_ESC || k==CZ_KEY_B) break;
        if (k==CZ_KEY_UP && cursor>0) --cursor;
        if (k==CZ_KEY_DOWN && cursor+1<count) ++cursor;
        u8 *p=buf+4+cursor*STRIDE;
        if (count && k==CZ_KEY_ENTER) {
            if (coord(p)<west || coord(p)>east || coord(p+2)<south || coord(p+2)>north) {
                cz_ui_message("Bookmarks","Outside current pack");
                continue;
            }
            *selected=(cz_map_point_t){coord(p),coord(p+2)};
            if (name && capacity) snprintf(name,capacity,"%s",(char *)p+4);
            return true;
        }
        if (k==CZ_KEY_A) {
            if (!can_add) {
                cz_ui_message("Bookmarks",count==LIMIT?"List full":"Outside local map");
                continue;
            }
            p=buf+4+count*STRIDE;
            memset(p,0,STRIDE);
            char suggestion[32];
            if (address_for(sapporo,point,suggestion)) {
                /* User input still takes precedence. */
            } else if (pinned && name && *name) {
                size_t n=CZ_MIN(strlen(name),sizeof suggestion-1);
                while (n && ((unsigned char)name[n]&0xc0)==0x80) --n;
                memcpy(suggestion,name,n);
                suggestion[n]=0;
            } else snprintf(suggestion,sizeof suggestion,"E%d N%d",point.east,point.north);
            snprintf(info,sizeof info,"Name (empty: %s)",suggestion);
            if (cz_ui_input(pinned?"Add destination":"Add map centre",info,
                            (char *)p+4,STRIDE-4,false)<0) continue;
            if (!p[4]) strcpy((char *)p+4,suggestion);
            p[0]=(u8)point.east; p[1]=(u8)((u16)point.east>>8);
            p[2]=(u8)point.north; p[3]=(u8)((u16)point.north>>8);
            cursor=count++;
        } else if (count && (k==CZ_KEY_D || k==CZ_KEY_DELETE || k==CZ_KEY_BACKSPACE)) {
            if (!cz_ui_confirm("Delete bookmark?",(char *)p+4)) continue;
            memmove(p,p+STRIDE,(count-cursor-1)*STRIDE);
            --count;
            if (cursor && cursor==count) --cursor;
        } else continue;
        if (cz_write_file(tmp,buf,4+count*STRIDE)<0 || cz_rename(tmp,path)<0) {
            cz_ui_message("Bookmarks","SD write failed");
            return false;
        }
    }
    return false;
}
