/* PC-only connectivity check on a complete JWA3 snapshot. Union graph
 * components by OSM seam ID. Never connect distinct components via an
 * endpoint candidate. This ignores seam rounding checks and route budgets. */
#define main jp_range_main
#include "jp_long_verify.c"
#undef main
static unsigned par[2000000], total;
static u64 keys[4194304];
static unsigned ids[4194304];
static unsigned rootid(unsigned a) {while(par[a]!=a) {par[a]=par[par[a]];a=par[a];}return a;}
static unsigned node(u64 key) {
    unsigned k=(key*11400714819323198485ull)>>42;
    while(keys[k]&&keys[k]!=key) k=(k+1)&4194303;
    if(!keys[k]) {keys[k]=key;assert(total+1<2000000);ids[k]=++total;par[total]=total;}
    return ids[k];
}
static void join(unsigned a,unsigned b){par[rootid(a)]=rootid(b);}
static unsigned region[65536],owner[65536];
static unsigned anchors[10][65536],counts[10];
static unsigned rt(unsigned a){while(a!=region[a]) {region[a]=region[region[a]];a=region[a];}return a;}
int main(int argc,char **argv) {
    assert(argc==2);
    root=argv[1];assert(walk_select(356812000,1397671000));
    const double xy[][2]={{35.6812,139.7671},{35.2564,139.155},{34.9717,138.389},{34.7025,135.4959},{36.559,139.898},{36.371,140.477},{36.322,139.012},{35.613,140.113},{36.083,140.111},{36.14,139.39}};

    for(unsigned page=0;page<walk_pages;page++){
        unsigned count=CZ_MIN(128u,walk_rows-128*page);
        const u8 *rows=walk_page(page,count);
        for(unsigned r=0;r<count;r++){
            const u8 *row=rows+r*36;
            if(!r32(row+28))continue;
            unsigned k=r32(row);
            cz_jp_cell_t c;
            u8 *data=walk_read_graph(row+20,&c);assert(data);
            memset(owner,0,c.nvertices*4);
            for(unsigned j=0;j<c.nvertices;j++)region[j]=j;
            for(unsigned j=0;j<c.nedges;j++){
                const u8 *b=c.edges+4*j;
                region[rt(r16(b))]=rt(r16(b+2));
            }
            for(unsigned j=0;j<r32(data+12);j++){
                const u8 *b=c.edges+4*c.nedges+10*j;
                unsigned a=rt(r16(b)),id=node(walk_node(b));
                if(owner[a])join(owner[a],id);else owner[a]=id;
            }
            for(int j=0;j<10;j++){
                if(k!=(((unsigned)(xy[j][0]*40)<<16)|(unsigned)(xy[j][1]*40)))continue;

                double lat=((k>>16)+.5)/40;
                double x=(xy[j][1]-((k&65535)+.5)/40)*111320*cos(lat*M_PI/180),y=(xy[j][0]-lat)*110940;
                jp_part_t part={.cell=c,.raw=data};
                jp_graph_t g={0};
                assert(!jp_build(&g,&part,1));
                for(unsigned a=0;a<c.nvertices;a++) if(owner[rt(a)]) {
                    cz_map_point_t projected;
                    unsigned along;
                    if(jp_access(&g,a,(cz_map_point_t){round(x),round(y)},&projected,&along,NULL)!=~0u)
                        anchors[j][counts[j]++]=owner[rt(a)];
                }
                cz_free(g.v);
                cz_free(g.arcs);
                cz_free(part.ids);
            }
            cz_free(data);
        }
    }
    printf("seams %u\n",total);
    for(int j=0;j<10;j++) {
        int connected=0;
        for(unsigned i=0;i<counts[0];i++)
            for(unsigned k=0;k<counts[j];k++)
                if(rootid(anchors[0][i])==rootid(anchors[j][k]))connected=1;
        printf("%.5f,%.5f anchors=%u Tokyo=%d\n",xy[j][0],xy[j][1],counts[j],connected);
    }
    cz_jp_close();
    assert(!live_bytes);
}
