/* Exercise the WPC1 walk reader on byte-aligned spans. */
#include "detour.h"
#include <assert.h>
#include <cz/kernel.h>
#include <cz/mem.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int allocations, yields;
static bool fail;
void *cz_calloc(size_t n, size_t width)
{
    if (fail) return NULL;
    ++allocations;
    return calloc(n,width);
}
void cz_free(void *p)
{
    if (p) --allocations;
    free(p);
}
u64 cz_time_us(void)
{
    static u64 t;
    return t += 500;
}
void cz_yield(void) { ++yields; }

static void write_pair(u8 *p, unsigned id, int x, int y)
{
    p[4*id] = (u8)x;
    p[4*id+1] = (u8)((u16)x >> 8);
    p[4*id+2] = (u8)y;
    p[4*id+3] = (u8)((u16)y >> 8);
}

static cz_map_point_t route[512];
static int metres;
#define P(x,y) ((cz_map_point_t){(x),(y)})
#define PLAN(g,a,b) cz_jp_walk(g,a,b,route,512,&metres)

static void example(void)
{
    u8 data[65];
    u8 *v = data+1, *e = data+33;
    cz_jp_cell_t g = {.vertices=v, .edges=e, .nvertices=8, .nedges=7};
    /* The first two vertices belong to a tiny separate path which lies
     * closer to the pin at (0,0). The larger path serves both points. */
    write_pair(v,0,0,0);
    write_pair(v,1,0,20);
    write_pair(v,2,0,-10);
    write_pair(v,3,100,90);
    write_pair(v,4,200,-10);
    write_pair(v,5,300,-10);
    write_pair(v,6,150,-10);
    write_pair(v,7,300,-10);
    write_pair(e,0,0,1);
    write_pair(e,1,2,3);
    write_pair(e,2,3,4);
    write_pair(e,3,4,5);
    write_pair(e,4,2,6);
    write_pair(e,5,6,4);
    write_pair(e,6,5,7);
    fail = true;
    assert(PLAN(&g,P(0,0),P(300,0)) == -CZ_ENOMEM);
    fail = false;
    assert(PLAN(&g,P(0,0),P(300,0)) == 5 && metres == 307);
    assert(route[0].north == -5 && route[2].east == 150 && route[4].east == 300);
    assert(allocations == 1);
    fail = true; /* GNSS update reuses the adjacency and work space. */
    assert(PLAN(&g,P(300,0),P(0,0)) == 5 && metres == 307);
    assert(route[0].east == 300 && route[2].east == 150 && route[4].north == -5);
    assert(PLAN(&g,P(0,0),P(0,20)) == 2 && metres == 20);
    assert(PLAN(&g,P(0,0),P(0,0)) == 1 && !metres);
    assert(PLAN(&g,P(0,-135),P(300,-10)) == 4);
    assert(PLAN(&g,P(0,-136),P(300,-10)) == -CZ_ENOENT && !metres);
    assert(PLAN(&g,P(INT_MIN,INT_MAX),P(0,0)) == -CZ_ENOENT);
    route[0].east = 5000;
    assert(cz_jp_walk(&g,P(0,0),P(300,0),route,3,&metres) == -CZ_ENOSPC);
    assert(route[0].east == 5000 && !metres);
    assert(cz_jp_walk(&g,P(0,0),P(0,0),NULL,3,&metres) == -CZ_EINVAL);
    assert(cz_jp_walk(&g,P(0,0),P(0,0),route,3,NULL) == -CZ_EINVAL);
    fail = false;
    cz_jp_walk_reset();
    assert(allocations == 0);

    /* Equal positions at a bridge crossing are not a graph junction. */
    g.nvertices=4;
    g.nedges=2;
    write_pair(v,0,-300,0);
    write_pair(v,1,0,0);
    write_pair(v,2,0,0);
    write_pair(v,3,0,300);
    assert(PLAN(&g,P(-300,0),P(0,300)) == -CZ_EHOSTUNREACH);
    cz_jp_walk_reset();
    write_pair(e,1,2,4);
    assert(PLAN(&g,P(0,0),P(0,300)) == -CZ_EINVAL);
    write_pair(e,1,2,2);
    assert(PLAN(&g,P(0,0),P(0,300)) == -CZ_EINVAL);
    write_pair(e,1,2,3);
    write_pair(v,0,-8193,0);
    assert(PLAN(&g,P(0,0),P(0,300)) == -CZ_EINVAL);
    assert(!allocations);
    g.nedges=0;
    assert(PLAN(&g,P(0,0),P(0,300)) == -CZ_ENODEV);
    assert(PLAN(NULL,P(0,0),P(0,300)) == -CZ_ENODEV);
}

/* Compare all endpoint pairs against an independent all-pairs solver.
 * The chain guarantees reachability. Extra links create competing paths. */
static void pairs(void)
{
    enum { N=32 };
    u8 v[4*N], e[4*N*N];
    int dist[N][N];
    cz_map_point_t p[N];
    unsigned m=0;
    for (int i=0;i<N;i++) {
        p[i]=P((i*733)%1201-600,(i*919)%1601-800);
        write_pair(v,i,p[i].east,p[i].north);
        dist[i][i]=0;
        for (int j=0;j<i;j++) {
            int d=100000000;
            if (j==i-1 || (i*7+j*17)%11<2) {
                write_pair(e,m++,i,j);
                d=(int)round(10*hypot(p[i].east-p[j].east,p[i].north-p[j].north));
            }
            dist[i][j]=dist[j][i]=d;
        }
    }
    for (int k=0;k<N;k++)
        for (int i=0;i<N;i++)
            for (int j=0;j<N;j++)
                if (dist[i][k]+dist[k][j]<dist[i][j]) dist[i][j]=dist[i][k]+dist[k][j];
    cz_jp_cell_t g={.vertices=v,.edges=e,.nvertices=N,.nedges=m};
    for (int i=0;i<N;i++) {
        for (int j=0;j<N;j++) {
            int n=PLAN(&g,p[i],p[j]);
            assert(n>0 && n<=N && metres==(dist[i][j]+5)/10);
            assert(route[0].east==p[i].east && route[0].north==p[i].north);
            assert(route[n-1].east==p[j].east && route[n-1].north==p[j].north);
        }
    }
    cz_jp_walk_reset();
}

static void alternatives(void)
{
    u8 v[24], e[16];
    cz_jp_cell_t g={.vertices=v,.edges=e,.nvertices=6,.nedges=4};
    /* Nearest snaps imply a 700 m detour. Two slightly farther snaps
     * provide a 100 m mapped path, without adding gaps to path length. */
    write_pair(v,0,0,5);
    write_pair(v,1,0,305);
    write_pair(v,2,100,305);
    write_pair(v,3,100,5);
    write_pair(v,4,0,-11);
    write_pair(v,5,100,-11);
    write_pair(e,0,0,1);
    write_pair(e,1,1,2);
    write_pair(e,2,2,3);
    write_pair(e,3,4,5);
    assert(PLAN(&g,P(0,0),P(100,0)) == 2 && metres == 100);
    assert(route[0].north == -11 && route[1].north == -11);
    assert(PLAN(&g,P(100,0),P(0,0)) == 2 && metres == 100);
    assert(PLAN(&g,P(0,5),P(100,5)) == 4 && metres == 700);
    cz_jp_walk_reset();
    /* Do not trade excessive unsupported gaps for a short path. */
    write_pair(v,4,0,-21);
    assert(PLAN(&g,P(0,0),P(100,0)) == 4 && metres == 700);
    cz_jp_walk_reset();
    /* A 20 m saving cannot justify 12 extra metres off the graph. */
    write_pair(v,4,0,-11);
    write_pair(v,1,0,15);
    write_pair(v,2,100,15);
    assert(PLAN(&g,P(0,0),P(100,0)) == 4 && metres == 120);
    cz_jp_walk_reset();
    /* At a station prefer extending the mapped route by 100 m to
     * skipping 12 m off-network. The preference has a finite cap. */
    write_pair(v,1,0,55);
    write_pair(v,2,100,55);
    assert(PLAN(&g,P(0,0),P(100,0)) == 4 && metres == 200);
    assert(route[0].north == 5 && route[3].north == 5);
    assert(PLAN(&g,P(100,0),P(0,0)) == 4 && metres == 200);
    cz_jp_walk_reset();
    write_pair(v,1,0,155);
    write_pair(v,2,100,155);
    assert(PLAN(&g,P(0,0),P(100,0)) == 2 && metres == 100);
    cz_jp_walk_reset();
    /* An isolated path around the midpoint must not consume both gaps. */
    write_pair(v,1,0,305);
    write_pair(v,2,20,305);
    write_pair(v,3,20,5);
    write_pair(v,4,10,0);
    write_pair(v,5,10,-10);
    assert(PLAN(&g,P(0,0),P(20,0)) == 4 && metres == 620);
    cz_jp_walk_reset();
    g.nvertices = 2;
    g.nedges = 1;
    /* On one edge the path runs directly between the projections. */
    write_pair(v,0,0,0);
    write_pair(v,1,100,0);
    assert(PLAN(&g,P(0,0),P(20,0)) == 2 && metres == 20);
    assert(PLAN(&g,P(20,0),P(0,0)) == 2 && metres == 20);
    assert(PLAN(&g,P(3,4),P(0,0)) == 2 && metres == 3);
    assert(PLAN(&g,P(0,0),P(48,0)) == 2 && metres == 48);
    assert(PLAN(&g,P(48,0),P(0,0)) == 2 && metres == 48);
    assert(PLAN(&g,P(37,2),P(78,5)) == 2 && metres == 41);
    assert(route[0].east == 37 && route[1].east == 78);
    assert(!route[0].north && !route[1].north);
    assert(PLAN(&g,P(78,5),P(37,2)) == 2 && metres == 41);
    assert(PLAN(&g,P(-15,0),P(0,0)) == -CZ_EHOSTUNREACH && !metres);
    assert(PLAN(&g,P(0,0),P(-15,0)) == -CZ_EHOSTUNREACH && !metres);
    assert(PLAN(&g,P(-3,4),P(0,0)) == 1 && !metres);
    cz_jp_walk_reset();
    /* Coordinates in neighboring cells may span more than 65535 dm. */
    write_pair(v,0,-8192,-8192);
    write_pair(v,1,8192,8192);
    assert(PLAN(&g,P(-8192,-8192),P(8192,8192)) == 2 && metres == 23171);
    cz_jp_walk_reset();
}

static void projection(void)
{
    u8 v[16], e[12];
    cz_jp_cell_t g={.vertices=v,.edges=e,.nvertices=4,.nedges=2};
    write_pair(v,0,-400,0);
    write_pair(v,1,400,0);
    write_pair(v,2,0,-400);
    write_pair(v,3,0,400);
    write_pair(e,0,0,1);
    write_pair(e,1,2,3);
    /* Long ways can be used without being near a vertex. A geometric
     * crossing does not make the two ways connected. */
    assert(PLAN(&g,P(-180,7),P(0,180)) == -CZ_EHOSTUNREACH);
    assert(PLAN(&g,P(-180,7),P(180,2)) == 2 && metres == 360);
    assert(PLAN(&g,P(-180,126),P(180,2)) == -CZ_ENOENT);
    cz_jp_walk_reset();
    g.nedges=3;
    write_pair(e,2,1,3);
    assert(PLAN(&g,P(-180,7),P(0,180)) == 4 && metres == 1366);
    assert(route[0].east == -180 && route[1].east == 400);
    assert(route[2].north == 400 && route[3].north == 180);
    assert(PLAN(&g,P(0,180),P(-180,7)) == 4 && metres == 1366);
    route[0].east = 5000;
    assert(cz_jp_walk(&g,P(0,180),P(-180,7),route,3,&metres) == -CZ_ENOSPC);
    assert(route[0].east == 5000 && !metres);
    cz_jp_walk_reset();
    g.nedges=1;
    g.nvertices=2;
    write_pair(v,0,-8192,-8192);
    write_pair(v,1,8192,8192);
    assert(PLAN(&g,P(-5000,-5000),P(5000,5000)) == 2 && metres == 14142);
    cz_jp_walk_reset();
}

static void large(void)
{
    /* Largest representable vertex id and large aggregate distance, with
     * different hub spokes competing for decrease-key heap positions. */
    enum { N=65535 };
    u8 *v=malloc(4*N), *e=malloc(4*N);
    assert(v && e);
    cz_jp_cell_t g = {.vertices=v, .edges=e, .nvertices=N, .nedges=N-1};
    write_pair(v,0,-2048,-2048);
    write_pair(v,N-1,2048,2048);
    for (int i=1;i<N-1;i++) write_pair(v,i,(i%4095)-2047,-1800);
    for (int i=1;i<N;i++) write_pair(e,i-1,0,i);
    assert(PLAN(&g,P(-2048,-2048),P(2048,2048)) == 2 && metres == 5793);
    assert(yields>0);
    cz_jp_walk_reset();
    for (int i=1;i<N;i++) write_pair(e,i-1,i-1,i);
    assert(PLAN(&g,P(-2048,-2048),P(2048,2048)) == -CZ_ENOSPC && !metres);
    cz_jp_walk_reset();
    assert(!allocations);
    free(v);
    free(e);
}

static cz_jp_cell_t expanded;
static int expansions;
const cz_jp_cell_t *cz_jp_extended(int lat,int lon)
{
    assert(lat==1 && lon==2);
    expansions++;
    return &expanded;
}

static void detours(void)
{
    /* Two station entrances, connected on the north side of a barrier.
     * The wider graph adds a mapped southern passage via explicit links. */
    u8 vertices[24], edges[24], narrow[16];
    write_pair(vertices,0,0,0);
    write_pair(vertices,1,0,750);
    write_pair(vertices,2,100,750);
    write_pair(vertices,3,100,0);
    write_pair(vertices,4,0,-300);
    write_pair(vertices,5,100,-300);
    memcpy(narrow,vertices,sizeof narrow);
    write_pair(edges,0,0,1);
    write_pair(edges,1,1,2);
    write_pair(edges,2,2,3);
    write_pair(edges,3,0,4);
    write_pair(edges,4,4,5);
    write_pair(edges,5,5,3);
    cz_jp_cell_t home={.vertices=narrow,.edges=edges,.nvertices=4,.nedges=3};
    expanded=(cz_jp_cell_t){.vertices=vertices,.edges=edges,.nvertices=6,.nedges=6};
    assert(PLAN(&home,P(0,0),P(100,0))==4 && metres==1600);
    assert(walk_with_detour(&home,1,2,P(0,0),P(100,0),route,512,&metres)==4);
    assert(metres==700 && route[1].north==-300 && expansions==1);
    assert(walk_with_detour(&home,1,2,P(0,0),P(0,750),route,512,&metres)==2);
    assert(metres==750 && expansions==1);
    /* Clipped entrance in a larger window must not extend the start gap. */
    cz_jp_walk_reset();
    write_pair(vertices,0,12,0);
    assert(walk_with_detour(&home,1,2,P(0,0),P(100,0),route,512,&metres)==4);
    assert(metres==1600 && route[0].east==0 && route[1].north==750 && expansions==2);
    cz_jp_walk_reset();
    assert(!allocations);
}

int main(void)
{
    detours();
    example();
    pairs();
    alternatives();
    projection();
    large();
    puts("National walk: disconnected snaps, shortest paths, cache, malformed and large cells passed");
}
