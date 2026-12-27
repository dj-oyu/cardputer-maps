#include "routing.h"
#include "steps.h"
#include <assert.h>
#include <stdio.h>

void test_routing(void)
{
    cz_map_step_t steps[6];
    cz_map_point_t bends[]={{0,0},{0,12},{0,12},{13,12},{13,24},{13,0}};
    assert(cz_map_steps(bends,6,steps,6)==5);
    assert(steps[1].action==MAP_RIGHT && steps[1].metres==12);
    assert(steps[2].action==MAP_LEFT && steps[2].metres==25);
    assert(steps[3].action==MAP_BACK && steps[4].metres==61);
    assert(cz_map_steps(bends,1,steps,2)==2 && steps[1].action==MAP_END);
    assert(cz_map_steps(bends,0,steps,6)==0);
    /* A 30 m direct link loses to two 10 m links, exercising decrease-key. */
    u8 g[] = {
        'W','R','K','1', 3,0, 6,0,
         0,0, 0,0, 0,0, 2,0,
        10,0, 0,0, 2,0, 2,0,
        20,0, 0,0, 4,0, 2,0,
        2,0,44,1, 1,0,100,0,
        0,0,100,0, 2,0,100,0,
        0,0,44,1, 1,0,100,0
    };
    cz_map_point_t p[3], a = {1,2}, b = {22,1}, far = {450,0};
    int m;
    assert(cz_map_graph(g,sizeof g));
    assert(cz_map_path(a,b,p,3,&m) == 3 && m == 20);
    assert(p[0].east == 0 && p[1].east == 10 && p[2].east == 20);
    assert(cz_map_preview(g,sizeof g,b,a,p,3,&m) == 3 && p[0].east == 20);
    assert(cz_map_preview(g,sizeof g-1,b,a,p,3,&m) == -CZ_EINVAL);
    assert(cz_map_path(a,b,p,3,&m) == 3 && m == 20);
    assert(cz_map_path(b,a,p,2,&m) == -CZ_ENOSPC);
    assert(cz_map_path(a,a,p,1,&m) == 1 && !m);
    assert(cz_map_path(far,a,p,3,&m) == -CZ_ENOENT);
    assert(cz_map_graph(NULL,0));
    assert(cz_map_path(a,b,p,3,&m) == -CZ_ENODEV);
    for (size_t i = 0; i < sizeof g; ++i) assert(!cz_map_graph(g,i));
    g[12] = 1;
    assert(!cz_map_graph(g,sizeof g));
    g[12] = 0;
    g[32] = 3;
    assert(!cz_map_graph(g,sizeof g));
    g[32] = 2;
    g[34] = g[35] = 0;
    assert(!cz_map_graph(g,sizeof g));
    g[34] = 30;
    g[32] = 1;
    g[44] = 0;
    assert(cz_map_graph(g,sizeof g));
    assert(cz_map_path(a,b,p,3,&m) == -CZ_EHOSTUNREACH);
    assert(cz_map_graph(NULL,0));
}

void test_graph_file(const char *path)
{
    static u8 data[512*1024];
    FILE *file = fopen(path,"rb");
    assert(file);
    size_t len = fread(data,1,sizeof data,file);
    assert(fgetc(file) == EOF && !ferror(file));
    fclose(file);
    assert(cz_map_graph(data,len));
    cz_map_point_t out[512];
    cz_map_point_t a = cz_map_route[0], b = cz_map_route[cz_map_route_count-1];
    if (!cz_map_tokyo()) {
        /* Use two vertices from the graph when no basemap was supplied. */
        a = (cz_map_point_t){(i16)(data[8] | data[9]<<8), (i16)(data[10] | data[11]<<8)};
        b = (cz_map_point_t){(i16)(data[16] | data[17]<<8), (i16)(data[18] | data[19]<<8)};
    }
    int fwd, rev;
    int n = cz_map_path(a,b,out,512,&fwd);
    assert(n > 1 && fwd > 0);
    assert(cz_map_path(b,a,out,512,&rev) > 1 && fwd == rev);
    printf("Tokyo walking graph: %d points, %d m\n",n,fwd);
    assert(cz_map_graph(NULL,0));
}
