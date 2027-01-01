/* Exercise JPZ1 viewport selection without SD I/O. */
#include <assert.h>
#include <stdio.h>
#include "nmea.h"
#include "view.h"

static int jp_slot(int x,int y)
{
    if (!x && !y) return 0;
    int s=(y+1)*3+x+1;
    return s<4 ? s+1 : s;
}

static u8 rows[9*32], *jp_index=rows, *jp_edges;
static const u8 *jp_find(int x,int y) { return rows+32*jp_slot(x,y); }
#include "zip_view.inc"

static unsigned cell(int x,int y)
{
    return 1u<<jp_slot(x,y);
}

int main(void)
{
    const cz_map_grid_t tokyo={.west=-1131,.east=1131,.south=-1387,.north=1387};
    const cz_map_grid_t sapporo={.west=-1017,.east=1017,.south=-1387,.north=1387};
    cz_map_camera((cz_map_point_t){416,-699},2,0);
    assert(zip_view_mask(&tokyo)==cell(0,0));
    cz_map_camera((cz_map_point_t){-952,688},2,0);
    assert(zip_view_mask(&sapporo)==(cell(0,0)|cell(-1,0)));
    cz_map_camera((cz_map_point_t){0,0},8,45);
    assert(zip_view_mask(&tokyo)==511);
    cz_map_camera((cz_map_point_t){0,0},1,30);
    assert(zip_view_mask(&tokyo)==1);

    /* Touching an edge of the safety margin is inclusive. */
    cz_map_camera((cz_map_point_t){tokyo.east-336-368,0},2,0);
    assert(zip_view_mask(&tokyo)==(cell(0,0)|cell(1,0)));
    cz_map_camera((cz_map_point_t){tokyo.east-336-369,0},2,0);
    assert(zip_view_mask(&tokyo)==1);
    cz_map_camera((cz_map_point_t){0,tokyo.north-336-368},2,90);
    assert(zip_view_mask(&tokyo)==(cell(0,0)|cell(0,1)));

    /* Every visible point in a neighbouring cell must be covered,
     * including corners, diagonal pans and fractional zoom scales. */
    const int scales[]={-2,-1,1,2,4,8};
    for (unsigned i=0;i<sizeof scales/sizeof scales[0];++i)
        for (int a=0;a<360;a+=15)
            for (int x=-1;x<=1;++x)
                for (int y=-1;y<=1;++y) {
                    cz_map_camera((cz_map_point_t){x*1120,y*1376},scales[i],a);
                    unsigned mask=zip_view_mask(&tokyo);
                    assert((mask&1) && !(mask&~511u));
                    for (int u=-160;u<=160;u+=16)
                        for (int v=-79;v<=79;v+=2) {
                            cz_map_point_t p=cz_map_pan(u,v);
                            int dx=(p.east>tokyo.east)-(p.east<tokyo.west);
                            int dy=(p.north>tokyo.north)-(p.north<tokyo.south);
                            assert(mask&cell(dx,dy));
                        }
                }
    u8 edges[16+18]={0};
    jp_edges=edges;
    for (int k=16;k<34;k++) edges[k]=40;
    cz_map_camera((cz_map_point_t){608,-699},2,0);
    assert(zip_view_mask(&tokyo)==1);
    edges[16+2*jp_slot(1,0)]=255;
    assert(zip_view_mask(&tokyo)==(1|cell(1,0)));
    puts("Maps ZIP visible cells, margin and rotation passed");
    return 0;
}
