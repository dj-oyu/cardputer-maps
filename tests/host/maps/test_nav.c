#include "nav.h"
#include "replay.h"
#include <assert.h>
#include <stdio.h>

void test_nmea(void);
void test_cpu(void);
void test_vector_files(const char *places, const char *vectors);
void test_places(void);
void test_view(void);
void test_routing(void);
void test_graph_file(const char *path);
void test_replay(void);

int main(int argc, char **argv)
{
    assert(!cz_map_route && !cz_map_route_count && !cz_map_duration());
    static const cz_map_point_t fixture[]={{0,0},{160,0},{160,80},{0,0}};
    cz_map_route=fixture;
    cz_map_route_count=CZ_ARRAY_SIZE(fixture);
    test_places();
    test_view();
    test_routing();
    test_cpu();
    if (argc > 4) test_vector_files(argv[3],argv[4]);
    test_nmea();
    test_replay();
    cz_map_nav_t n;
    cz_map_reset(&n);
    assert(n.end < CZ_ARRAY_SIZE(n.trail) && cz_map_live(&n));
    cz_map_advance(&n, 8);
    int x = n.center.east;
    assert(x > 50 && x == n.position.east);
    cz_map_signal(&n);
    cz_map_advance(&n, 2);
    assert(cz_map_live(&n));
    cz_map_advance(&n, 1);
    assert(!cz_map_live(&n) && n.position.east == x);
    cz_map_signal(&n);
    assert(cz_map_live(&n) && n.center.east > x);
    assert(!n.trail[10].received && n.trail[11].received);
    n.follow = false;
    x = n.center.east;
    cz_map_advance(&n, 1000);
    assert(n.second == n.end && n.center.east == x && n.position.east == 0);
    cz_map_reset(&n);
    assert(n.follow && !n.trail[11].received);
    const u8 route[] = {7,0,2,0, 0,0,0,0, 30,0,15,0};
    assert(!cz_map_load_route(route,sizeof route-1,false));
    assert(!cz_map_load_route(route,sizeof route,true));
    assert(!cz_map_tokyo());
    assert(cz_map_load_route(route,sizeof route,false));
    cz_map_reset(&n);
    assert(n.gnss.lat_e7 == 356812000 && n.gnss.lon_e7 == 1397640000);
    cz_map_advance(&n,n.end);
    assert(n.position.east == 30 && n.position.north == 15);
    cz_map_point_t trip[]={{10,10},{10,25},{25,25}};
    assert(!cz_map_trip(trip,3,20));
    assert(cz_map_trip(trip,3,CZ_ARRAY_SIZE(n.trail)));
    trip[1].north=0;
    cz_map_reset(&n);
    assert(n.end==20 && n.position.east==10);
    cz_map_advance(&n,10);
    assert(n.position.east==10 && n.position.north==25);
    cz_map_point_t remaining[3];
    int metres;
    cz_map_advance(&n,6);
    assert(cz_map_remaining(n.second,n.position,remaining,3,&metres)==2);
    assert(metres==6 && remaining[0].east==19 && remaining[1].east==25);
    cz_map_advance(&n,4);
    assert(cz_map_remaining(n.second,n.position,remaining,3,&metres)==1 && !metres);
    assert(n.position.east==25 && n.position.north==25);
    cz_map_trip_clear();
    cz_map_reset(&n);
    assert(n.position.east==0 && !cz_map_trip_active());
    cz_map_default();
    if (argc >= 2) {
        static u8 bytes[192*1024];
        FILE *f = fopen(argv[1], "rb");
        assert(f);
        size_t len = fread(bytes,1,sizeof bytes,f);
        assert(fgetc(f) == EOF && !ferror(f));
        fclose(f);
        assert(cz_map_load_route(bytes,len,false));
        if (argc > 2) test_graph_file(argv[2]);
        cz_map_reset(&n);
        assert(n.end > 0 && n.end < CZ_ARRAY_SIZE(n.trail));
        cz_map_advance(&n,n.end);
        for (unsigned i = 0; i <= n.end; ++i) assert(n.trail[i].received);
        cz_map_point_t end = cz_map_route[cz_map_route_count-1];
        assert(n.position.east == end.east && n.position.north == end.north);
        printf("Tokyo: %u valid samples including arrival\n", n.end+1);
    }
    puts("maps: NMEA, replay and navigation passed");
}
