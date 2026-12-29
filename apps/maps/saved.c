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
    const char *names[LIMIT+1];
    names[0]=pinned ? "+ Save destination" : "+ Save map centre";
    for (int i=0; i<count; ++i) names[i+1]=(const char *)buf+8+i*STRIDE;
    int choice=cz_ui_menu(id ? "Saved / Local" : sapporo ? "Saved / Sapporo" : "Saved / Tokyo",names,count+1,0);
    if (choice<0) return false;
    if (!choice) {
        if (count==LIMIT) {
            cz_ui_message("Saved places","Remove a place to free space");
            return false;
        }
        u8 *p=buf+4+count*STRIDE;
        if (cz_ui_input("Save place","Name",(char *)p+4,STRIDE-4,false)<0 || !p[4]) return false;
        p[0]=(u8)point.east; p[1]=(u8)((u16)point.east>>8);
        p[2]=(u8)point.north; p[3]=(u8)((u16)point.north>>8);
        ++count;
    } else {
        static const char *const actions[]={"Set destination","Remove"};
        int action=cz_ui_menu(names[choice],actions,2,0);
        u8 *p=buf+4+(choice-1)*STRIDE;
        if (!action) {
            *selected=(cz_map_point_t){coord(p),coord(p+2)};
            if (name && capacity) snprintf(name,capacity,"%s",names[choice]);
            return true;
        }
        if (action!=1 || !cz_ui_confirm("Remove place?",names[choice])) return false;
        memmove(p,p+STRIDE,(count-choice)*STRIDE);
        --count;
    }
    if (cz_write_file(tmp,buf,4+count*STRIDE)<0 || cz_rename(tmp,path)<0)
        cz_ui_message("Saved places","SD write failed");
    else cz_ui_toast(choice ? "Place removed" : "Place saved",1000);
    return false;
}
