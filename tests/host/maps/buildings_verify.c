#include "buildings.h"
#include "map_gl.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

extern int frames, presents, vertices, ends, creates, destroys, pointers, elements, flushes;
extern bool fail_create, fail_present;
extern map_corner_t points[6];
extern unsigned color;

int main(void)
{
    fail_create = true;
    assert(!buildings_begin());
    fail_create = false;
    assert(buildings_begin());
    assert(buildings_flush() && frames == 0);
    assert(road_quad((cz_map_pixel_t){10, 34}, (cz_map_pixel_t){13, 38}, 2, true));
    assert(vertices == 6 && color == 0xffc059);
    assert(fabsf(points[0].x - 8.6f) < 0.00001f);
    assert(fabsf(points[0].y - 33.8f) < 0.00001f);
    assert(fabsf(points[2].x - 14.4f) < 0.00001f);
    assert(fabsf(points[2].y - 38.2f) < 0.00001f);
    assert(points[0].x == points[3].x && points[2].y == points[4].y);
    assert(road_quad((cz_map_pixel_t){10,34}, (cz_map_pixel_t){10,34}, 1, false));
    assert(color == 0xffffff);
    cz_map_pixel_t p[] = {{0,34},{320,34},{320,140},{0,140}};
    for (int i=0; i<4096; i++) assert(buildings_quad(p,1,2,3));
    assert(vertices == 12 + 4096*6 && color == 0x010203);
    assert(!presents && !ends && frames == 1);
    /* Offset the first face to test byte-addressed B3D2 records. */
    _Alignas(4) const u8 data[] = {0, 0,0, 1,0, 2,0, 60,0, 0,0, 2,0, 3,0, 120,0};
    assert(map_mesh(p,data+1,2) && pointers == 1 && elements == 2);
    assert(ends == 1 && !presents && color == 0x5a7488);
    assert(buildings_flush() && presents == 1 && ends == 1 && flushes == 1);
    assert(map_mesh(p,data+1,1));
    assert(points[0].y == 34 && points[2].y == 140 && vertices == 3);
    cz_map_pixel_t outside[3] = {{-1,-1},{-2,-2},{-3,-3}};
    assert(map_mesh(outside,data+1,1) && vertices == 6);
    assert(points[3].x == -1 && points[5].y == -3 && pointers == 3);
    fail_present = true;
    assert(!buildings_flush() && destroys == 1);
    fail_present = false;
    assert(buildings_quad(p,4,5,6) && buildings_flush());
    assert(creates == 2 && presents == 3 && ends == 2 && flushes == 2);
    buildings_close();
    assert(destroys == creates);
    puts("Maps GL layer OK");
}
