#include "places.h"
#include "vector.h"
#include <assert.h>
#include <string.h>

void test_places(void)
{
    u8 data[4 + 2*128] = "POI1";
    data[4] = 40;
    data[132] = 9;
    strcpy((char *)data+8, "South Wharf");
    strcpy((char *)data+68, "cafe bakery");
    strcpy((char *)data+136, "North Wharf");
    strcpy((char *)data+196, "shop");
    cz_map_place_t hits[2];
    cz_map_point_t origin = {0,0};
    assert(cz_map_places(data,sizeof data,"",origin,hits,1) == 1);
    assert(hits[0].pos.east == 9);
    float xy[]={40,0,9,0,3,4}, d[3];
    cz_map_neon_distance(xy,3,d);
    assert(d[0]==1600 && d[1]==81 && d[2]==25);
    assert(cz_map_rank_distances(data,sizeof data,"",origin,NULL,d,hits,2)==2);
    assert(hits[0].pos.east==9 && hits[1].distance2==1600);
    assert(cz_map_places(data,sizeof data,"WHARF",origin,hits,2) == 2);
    assert(hits[1].distance2 == 1600);
    assert(cz_map_places(data,sizeof data," cafe   wharf",origin,hits,2) == 1);
    assert(!strcmp(hits[0].name,"South Wharf"));
    assert(!cz_map_places(data,sizeof data,"hotel",origin,hits,2));
    assert(cz_map_places(data,sizeof data-1,"",origin,hits,2) < 0);
    float scores[] = {.95f,.33f};
    assert(cz_map_rank(data,sizeof data,"snack",origin,scores,hits,2) == 2);
    assert(hits[0].pos.east == 40);
    assert(cz_map_rank(data,sizeof data,"shop",origin,scores,hits,2) == 2);
    assert(hits[0].pos.east == 9);
    scores[0] = 0;
    assert(cz_map_rank(data,sizeof data,"snack",origin,scores,hits,2) == 1);
    /* Opposite corners exceed signed 32-bit squared distance. */
    data[4] = data[6] = 0x20;
    data[5] = data[7] = 0x4e;
    cz_map_point_t far = {-20000,-20000};
    assert(cz_map_places(data,sizeof data,"",far,hits,2)==2);
    assert(hits[1].distance2==3200000000u);
    data[67] = 1;
    assert(cz_map_places(data,sizeof data,"",origin,hits,2) < 0);
}
