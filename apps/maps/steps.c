#include "steps.h"
#include <math.h>
#ifndef CZ_MAP_PLACES_HOST
#include <cz/ui.h>
#include <cz/mem.h>
#include <stdio.h>
#endif

static double gap(cz_map_point_t a, cz_map_point_t b)
{
    return hypot(a.east-b.east,a.north-b.north);
}

/* Describe bends in the mapped path. Smooth very short edges by looking
 * at least four metres either side. Never bridge the gaps to the pins. */
int cz_map_steps(const cz_map_point_t *p, int n, cz_map_step_t *steps, int cap)
{
    if (!p || !steps || n<1 || n>CZ_MAP_WALK_POINTS || cap<2) return 0;
    int used=0, last=0;
    double d=0;
    steps[used++]=(cz_map_step_t){0,0,MAP_START};
    for (int i=1; i<n; ++i) {
        d+=gap(p[i-1],p[i]);
        if (i==n-1 || d-last<6 || used>=cap-1) continue;
        int l=i-1, r=i+1;
        while (l>0 && gap(p[i],p[l])<4) --l;
        while (r<n-1 && gap(p[i],p[r])<4) ++r;
        i64 x=p[i].east-p[l].east, y=p[i].north-p[l].north;
        int u=p[r].east-p[i].east, v=p[r].north-p[i].north;
        i64 dot=x*u+y*v, cross=x*v-y*u;
        if ((!x && !y) || (!u && !v) || (dot>=0 && cross<dot && -cross<dot)) continue;
        int action=dot<0 && cross*2 < -dot && -cross*2 < -dot ?
                   MAP_BACK : cross>0 ? MAP_LEFT : MAP_RIGHT;
        last=(int)round(d);
        steps[used++]=(cz_map_step_t){i,last,action};
    }
    steps[used++]=(cz_map_step_t){n-1,(int)round(d),MAP_END};
    return used;
}

#ifndef CZ_MAP_PLACES_HOST
bool cz_map_inspect(const cz_map_point_t *p, int n, int metres,
                    cz_map_point_t from, cz_map_point_t to, cz_map_point_t *focus)
{
    if (n<1 || n>CZ_MAP_WALK_POINTS) {
        cz_ui_toast("Choose a walking route first",1600);
        return false;
    }
    static const char *const labels[]={"Path start","Left bend","Right bend","Turn back","Path end"};
    int cap=n+1;
    cz_map_step_t *steps=cz_malloc(cap*sizeof(*steps));
    const char **items=cz_malloc(2*cap*sizeof(*items));
    char (*values)[28]=cz_malloc(cap*sizeof(*values));
    int choice=-1;
    if (items && steps && values) {
        int count=cz_map_steps(p,n,steps,cap);
        for (int i=0; i<count; ++i) {
            items[i]=labels[steps[i].action];
            items[cap+i]=values[i];
            if (!i || i==count-1)
                snprintf(values[i],28,"%d m gap",(int)round(gap(i ? to : from,p[steps[i].index])));
            else
                snprintf(values[i],28,"at %d m",steps[i].metres);
        }
        char title[42];
        snprintf(title,sizeof title,"Path %d m  ~%d min",metres,(metres+79)/80);
        choice=cz_ui_menu_ex(title,items,items+cap,count,0);
        if (choice>=0) *focus=p[steps[choice].index];
    } else cz_ui_toast("Not enough memory",1500);
    if (steps) cz_free(steps);
    if (items) cz_free(items);
    if (values) cz_free(values);
    return choice>=0;
}
#endif
