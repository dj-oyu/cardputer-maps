#pragma once
#include "jp_nav.h"
#include <math.h>
#include <cz/mem.h>
#include <string.h>

/* The normal corridor includes 250 m of padding. A path leaving that
 * corridor to get around a barrier and coming back spans at least 500 m.
 * Only reconsider severe detours. Keep the original if memory, graph
 * coverage or the mapped endpoint positions would suffer. */
static int walk_with_detour(const cz_jp_cell_t *cell,int lat,int lon,
                            cz_map_point_t from,cz_map_point_t to,
                            cz_map_point_t *out,int cap,int *metres)
{
    int n=cz_jp_walk(cell,from,to,out,cap,metres);
    if (n>0 && (*metres<500 || *metres<=2.5*hypot(from.east-to.east,from.north-to.north)+50))
        return n;
    uintptr_t before=(uintptr_t)cell->vertices;
    const cz_jp_cell_t *joined=cz_jp_extended(lat,lon);
    if (!joined || (uintptr_t)joined->vertices==before) return n;
    if (n<=0) return cz_jp_walk(joined,from,to,out,cap,metres);

    cz_map_point_t *candidate=cz_calloc((size_t)cap,sizeof(*candidate));
    if (!candidate) return n;
    int length=0;
    int count=cz_jp_walk(joined,from,to,candidate,cap,&length);
    if (count>1 && length<*metres &&
        candidate[0].east==out[0].east && candidate[0].north==out[0].north &&
        candidate[count-1].east==out[n-1].east && candidate[count-1].north==out[n-1].north) {
        memcpy(out,candidate,(size_t)count*sizeof(*candidate));
        *metres=length;
        n=count;
    }
    cz_free(candidate);
    return n;
}
