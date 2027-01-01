/* Bounded multi-cell pedestrian routes. Keep the normal single-cell and
 * 3x3 caches alive. Only the wider search uses 32-bit vertex IDs. */
enum { JP_LONG_CELLS=32, JP_LONG_NODES=300000, JP_LONG_EDGES=450000 };
#define JP_UNSET (~0u)

/* A single immutable corridor. The index reader may recycle its page on
 * each lookup, so remember keys and copies of the descriptors, never row
 * pointers. The graph is released on grid changes, close or replacement.
 * The search heap, parents and costs are allocated only during A*. */
typedef struct {
    u32 key;
    u8 desc[16];
} jp_source_t;

typedef struct {
    int x,y;
    u8 *raw;
    cz_jp_cell_t cell;
    u32 *ids;
} jp_part_t;

typedef struct {
    i16 x,y;
    u32 first;
} jp_node_t;

typedef struct {
    u32 cost,estimate,parent,slot,heap;
} jp_visit_t;

typedef struct {
    jp_node_t *v;
    u32 *arcs;
    unsigned count;
    int radius;
    u64 deadline;
} jp_graph_t;

typedef struct {
    jp_visit_t *visit;
    unsigned used;
} jp_queue_t;

static jp_graph_t jp_cached;
static jp_source_t jp_sources[JP_LONG_CELLS];
static int jp_source_count;
static unsigned jp_origin;

static void jp_long_reset(void)
{
    cz_free(jp_cached.arcs);
    cz_free(jp_cached.v);
    jp_cached=(jp_graph_t){0};
    jp_source_count=0;
    jp_origin=0;
}

static void jp_breathe(jp_graph_t *s,unsigned i)
{
    if (!(i&1023) && cz_time_us()>=s->deadline) {
        cz_yield();
        s->deadline=cz_time_us()+4000;
    }
}

/* A segment against cell boxes inflated by margin. Check separation on
 * the two grid axes and on the segment normal. */
static int jp_strip(jp_source_t *sources,cz_map_point_t a,cz_map_point_t b,int margin)
{
    double lat=((walk_key>>16)+.5)/40;
    double w=111320*cos(lat*(3.141592653589793/180))/40, h=110940.0/40;
    double dx=b.east-a.east, dy=b.north-a.north;
    double pad=fabs(dx)*(h/2+margin)+fabs(dy)*(w/2+margin);
    int left=(int)ceil((CZ_MIN(a.east,b.east)-margin)/w-.5);
    int right=(int)floor((CZ_MAX(a.east,b.east)+margin)/w+.5);
    int bottom=(int)ceil((CZ_MIN(a.north,b.north)-margin)/h-.5);
    int top=(int)floor((CZ_MAX(a.north,b.north)+margin)/h+.5);
    int count=0;
    for (int y=bottom;y<=top;y++) for (int x=left;x<=right;x++) {
        if (fabs((x*w-a.east)*dy-(y*h-a.north)*dx)>pad) continue;
        unsigned key=walk_key+y*65536+x;
        const u8 *r=walk_row(key);
        if (!r || !r32(r+28)) continue;
        if (count==JP_LONG_CELLS) return -CZ_ENOSPC;
        sources[count].key=key;
        memcpy(sources[count].desc,r+20,16);
        count++;
    }
    return count;
}

static int jp_load_strip(jp_part_t *parts,const jp_source_t *sources,int count)
{
    unsigned nv=0,ne=0;
    for (int i=0;i<count;i++) {
        jp_part_t *p=&parts[i];
        unsigned key=sources[i].key;
        p->x=(int)(key&65535)-(int)(walk_key&65535);
        p->y=(int)(key>>16)-(int)(walk_key>>16);
        if (key==walk_key && walk_data) {
            p->raw=walk_data;
            p->cell=walk_cell;
        } else p->raw=walk_read_graph(sources[i].desc,&p->cell);
        if (!p->raw) return -CZ_EIO;
        nv+=p->cell.nvertices;
        ne+=p->cell.nedges;
        if (nv>JP_LONG_NODES || ne>JP_LONG_EDGES) return -CZ_ENOSPC;
    }
    return 0;
}

/* Join two sorted sparse border tables without a global coordinate hash.
 * Crossing vertices can be present in up to nine cells. */
static bool jp_link(jp_graph_t *s,jp_part_t *p,const jp_part_t *prev)
{
    const u8 *a=p->cell.edges+4*p->cell.nedges;
    const u8 *b=prev->cell.edges+4*prev->cell.nedges;
    unsigned na=r32(p->raw+12), nb=r32(prev->raw+12);
    while (na && nb) {
        jp_breathe(s,na+nb);
        u64 x=walk_node(a), y=walk_node(b);
        if (x==y) {
            unsigned v=r16(a), id=prev->ids[r16(b)];
            if (p->ids[v]!=JP_UNSET && p->ids[v]!=id) return false;
            p->ids[v]=id;
        }
        if (x<=y) { a+=10; na--; }
        if (x>=y) { b+=10; nb--; }
    }
    return true;
}

static int jp_build(jp_graph_t *s,jp_part_t *parts,int count)
{
    unsigned nv=0, ne=0;
    for (int i=0;i<count;i++) {
        nv+=parts[i].cell.nvertices;
        ne+=parts[i].cell.nedges;
    }
    if (!nv || !ne) return -CZ_ENOENT;
    s->v=cz_calloc(nv+1,sizeof *s->v);
    s->arcs=cz_malloc(2*ne*sizeof *s->arcs);
    if (!s->v || !s->arcs) return -CZ_ENOMEM;
    const double rad=3.141592653589793/180;
    double lat=((walk_key>>16)+.5)/40, base=cos(lat*rad);
    for (int i=0;i<count;i++) {
        jp_part_t *p=&parts[i];
        const cz_jp_cell_t *g=&p->cell;
        p->ids=cz_malloc(g->nvertices*sizeof *p->ids);
        if (!p->ids) return -CZ_ENOMEM;
        memset(p->ids,0xff,g->nvertices*sizeof *p->ids);
        for (int j=0;j<i;j++) {
            int dx=p->x-parts[j].x,dy=p->y-parts[j].y;
            if (dx>=-2 && dx<=2 && dy>=-2 && dy<=2 && !jp_link(s,p,&parts[j]))
                return -CZ_EINVAL;
        }
        double scale=base/cos((lat+p->y/40.0)*rad);
        double east=111320*base*p->x/40, north=110940.0*p->y/40;
        for (unsigned j=0;j<g->nvertices;j++) {
            jp_breathe(s,j);
            const u8 *v=g->vertices+4*j;
            int x=(int)round(east+(i16)r16(v)*scale);
            int y=(int)round(north+(i16)r16(v+2));
            if (x < -32768 || x>32767 || y < -32768 || y>32767) return -CZ_EINVAL;
            if (p->ids[j]!=JP_UNSET) {
                const jp_node_t *q=s->v+p->ids[j];
                if (x-q->x < -2 || x-q->x>2 || y-q->y < -2 || y-q->y>2)
                    return -CZ_EINVAL;
            } else {
                p->ids[j]=s->count;
                jp_node_t *q=&s->v[s->count++];
                q->x=x;
                q->y=y;
            }
        }
        for (unsigned j=0;j<g->nedges;j++) {
            jp_breathe(s,j);
            unsigned a=p->ids[r16(g->edges+4*j)],b=p->ids[r16(g->edges+4*j+2)];
            if (a==b) return -CZ_EINVAL;
            s->v[a].first++;
            s->v[b].first++;
        }
    }
    for (unsigned i=1;i<=s->count;i++) {
        jp_breathe(s,i);
        s->v[i].first+=s->v[i-1].first;
    }
    for (int i=0;i<count;i++) {
        const jp_part_t *p=&parts[i];
        for (unsigned j=0;j<p->cell.nedges;j++) {
            jp_breathe(s,j);
            unsigned a=p->ids[r16(p->cell.edges+4*j)],b=p->ids[r16(p->cell.edges+4*j+2)];
            int dx=s->v[a].x-s->v[b].x,dy=s->v[a].y-s->v[b].y;
            int span=CZ_MAX(dx<0?-dx:dx,dy<0?-dy:dy);
            s->radius=CZ_MAX(s->radius,span+125);
            s->arcs[--s->v[a].first]=b;
            s->arcs[--s->v[b].first]=a;
        }
    }
    return 0;
}

/* Integer centimetres. Round edge weights up and the remaining straight
 * distance down to keep the A* estimate admissible. */
static unsigned jp_cm(int x,int y,bool up)
{
    double cm=sqrt((double)x*x+(double)y*y)*100;
    return up ? CZ_MAX(1u,(unsigned)ceil(cm)) : (unsigned)cm;
}

/* One metre off the mapped network costs six metres on it. Bound the
 * visible gap independently at each end, and exclude it from road length. */
static unsigned jp_gap(int x,int y)
{
    if (x < -125 || x>125 || y < -125 || y>125 || x*x+y*y>125*125) return JP_UNSET;
    return 6*jp_cm(x,y,false);
}

/* Only interior projections: exact endpoints are already vertex candidates.
 * A projected location cannot bridge disconnected roads at a crossing. */
static unsigned jp_project(const jp_node_t *v,const jp_node_t *w,cz_map_point_t p,
                           cz_map_point_t *out)
{
    int x=p.east-v->x,y=p.north-v->y,dx=w->x-v->x,dy=w->y-v->y;
    if (x<CZ_MIN(0,dx)-125 || x>CZ_MAX(0,dx)+125 ||
        y<CZ_MIN(0,dy)-125 || y>CZ_MAX(0,dy)+125) return JP_UNSET;
    i64 dot=(i64)x*dx+(i64)y*dy,len=(i64)dx*dx+(i64)dy*dy;
    if (dot<=0 || dot>=len) return JP_UNSET;
    double t=(double)dot/len;
    out->east=(int)round(v->x+t*dx);
    out->north=(int)round(v->y+t*dy);
    return jp_gap(p.east-out->east,p.north-out->north);
}

typedef struct {
    cz_map_point_t to,a,b;
    unsigned score,cm;
} jp_direct_t;

/* Consider each incident edge from both directions. Recompute just the
 * winning anchors at reconstruction, leaving the cached graph immutable. */
static unsigned jp_access(const jp_graph_t *s,unsigned id,cz_map_point_t point,
                          cz_map_point_t *anchor,unsigned *along,jp_direct_t *direct)
{
    const jp_node_t *v=s->v+id;
    int x=point.east-v->x,y=point.north-v->y;
    int r=s->radius;
    if (x < -r || x>r || y < -r || y>r) return JP_UNSET;
    unsigned best=jp_gap(x,y);
    *anchor=(cz_map_point_t){v->x,v->y};
    *along=0;
    for (unsigned i=v->first;i<v[1].first;i++) {
        const jp_node_t *w=s->v+s->arcs[i];
        cz_map_point_t a,b;
        unsigned gap=jp_project(v,w,point,&a);
        if (gap==JP_UNSET) continue;
        unsigned d=jp_cm(a.east-v->x,a.north-v->y,true);
        if (gap+d<best) {
            *anchor=a;
            *along=d;
            best=gap+d;
        }
        /* Two fixes on one segment need no excursion to its endpoints. */
        if (direct && id<s->arcs[i]) {
            unsigned end=jp_project(v,w,direct->to,&b);
            if (end==JP_UNSET) continue;
            unsigned cm=jp_cm(a.east-b.east,a.north-b.north,true);
            if (gap+cm+end<direct->score)
                *direct=(jp_direct_t){direct->to,a,b,gap+cm+end,cm};
        }
    }
    return best;
}

static void jp_insert(jp_queue_t *s,unsigned id,unsigned parent,unsigned cost,const jp_node_t *p,cz_map_point_t to)
{
    jp_visit_t *n=s->visit+id;
    n->parent=parent;
    n->cost=cost;
    n->estimate=cost+jp_cm(p->x-to.east,p->y-to.north,false);
    unsigned pos=n->slot ? n->slot-1 : s->used++;
    while (pos) {
        unsigned prev=(pos-1)/2, w=s->visit[prev].heap;
        if (s->visit[w].estimate<=n->estimate) break;
        s->visit[pos].heap=w;
        s->visit[w].slot=pos+1;
        pos=prev;
    }
    s->visit[pos].heap=id;
    n->slot=pos+1;
}

static unsigned jp_pop(jp_queue_t *s)
{
    jp_visit_t *v=s->visit;
    unsigned id=v[0].heap, last=v[--s->used].heap;
    v[id].slot=0;
    if (s->used) {
        unsigned pos=0;
        while (pos*2+1<s->used) {
            unsigned k=pos*2+1;
            if (k+1<s->used && v[v[k+1].heap].estimate<v[v[k].heap].estimate) k++;
            unsigned w=v[k].heap;
            if (v[last].estimate<=v[w].estimate) break;
            v[pos].heap=w;
            v[w].slot=pos+1;
            pos=k;
        }
        v[pos].heap=last;
        v[last].slot=pos+1;
    }
    return id;
}

static int jp_astar(jp_graph_t *s,jp_queue_t *q,cz_map_point_t from,cz_map_point_t to,
                    cz_map_point_t *path,int cap,int *metres)
{
    bool target=false;
    jp_direct_t direct={.to=to,.score=JP_UNSET};
    cz_map_point_t head={0},tail={0};
    unsigned first=0,last=0;
    for (unsigned i=0;i<s->count;i++) {
        jp_breathe(s,i);
        q->visit[i].cost=JP_UNSET;
        q->visit[i].slot=0;
        if (s->v[i].first==s->v[i+1].first) continue;
        unsigned gap=jp_access(s,i,from,&head,&first,&direct);
        if (gap!=JP_UNSET) jp_insert(q,i,JP_UNSET,gap,&s->v[i],to);
        if (!target && jp_access(s,i,to,&tail,&last,NULL)!=JP_UNSET) target=true;
    }
    if (!target || !q->used) return -CZ_ENOENT;
    unsigned best=JP_UNSET,score=direct.score,visits=0;
    while (q->used) {
        unsigned id=jp_pop(q);
        jp_node_t *v=s->v+id;
        jp_visit_t *state=q->visit+id;
        if (state->estimate>=score) break;
        unsigned gap=jp_access(s,id,to,&tail,&last,NULL);
        if (gap!=JP_UNSET && state->cost+gap<score) {
            best=id;
            score=state->cost+gap;
        }
        for (unsigned k=v->first;k<s->v[id+1].first;k++) {
            jp_breathe(s,++visits);
            unsigned dest=s->arcs[k];
            jp_node_t *w=s->v+dest;
            if (q->visit[dest].cost<=state->cost) continue;
            unsigned d=state->cost+jp_cm(w->x-v->x,w->y-v->y,true);
            /* Bound distances to 1000 km even on malformed graphs. */
            if (d<q->visit[dest].cost && d<100000000) jp_insert(q,dest,id,d,w,to);
        }
    }
    if (best==JP_UNSET) {
        if (direct.score==JP_UNSET) return -CZ_EHOSTUNREACH;
        if (cap<2) return -CZ_ENOSPC;
        path[0]=direct.a;
        path[1]=direct.b;
        *metres=(int)((direct.cm+50)/100);
        return 2;
    }
    int n=1;
    unsigned start=best;
    while (q->visit[start].parent!=JP_UNSET) {
        if (++n>cap) return -CZ_ENOSPC;
        start=q->visit[start].parent;
    }
    jp_access(s,start,from,&head,&first,NULL);
    jp_access(s,best,to,&tail,&last,NULL);
    if (n+(first!=0)+(last!=0)>cap) return -CZ_ENOSPC;
    if (first) *path++=head;
    if (last) path[n]=tail;
    *metres=(int)((q->visit[best].cost-q->visit[start].cost+first+last+50)/100);
    for (int i=n;i;i--) {
        path[i-1]=(cz_map_point_t){s->v[best].x,s->v[best].y};
        best=q->visit[best].parent;
    }
    return n+(first!=0)+(last!=0);
}

static int jp_prepare(const jp_source_t *sources,int count)
{
    if (count<=0) return count<0 ? count : -CZ_ENOENT;
    if (jp_origin==walk_key && count==jp_source_count &&
        !memcmp(sources,jp_sources,count*sizeof *sources)) return 0;

    jp_long_reset();
    jp_part_t *parts=cz_calloc(count,sizeof *parts);
    if (!parts) return -CZ_ENOMEM;
    int rc=jp_load_strip(parts,sources,count);
    if (!rc) rc=jp_build(&jp_cached,parts,count);
    for (int i=0;i<count;i++) {
        if (parts[i].raw!=walk_data) cz_free(parts[i].raw);
        cz_free(parts[i].ids);
    }
    cz_free(parts);
    if (rc) jp_long_reset();
    else {
        memcpy(jp_sources,sources,count*sizeof *sources);
        jp_source_count=count;
        jp_origin=walk_key;
    }
    return rc;
}

#include "jp_far.inc"

int cz_jp_long(int lat_e7,int lon_e7,cz_map_point_t from,cz_map_point_t to,
               cz_map_point_t *path,int cap,int *metres)
{
    if (!metres || !path || cap<1) return -CZ_EINVAL;
    *metres=0;
    if (!walk_select(lat_e7,lon_e7) || !walk_split) return -CZ_ENODEV;
    if (fabs((double)from.east)>CZ_JP_ROUTE_EXTENT || fabs((double)from.north)>CZ_JP_ROUTE_EXTENT ||
        fabs((double)to.east)>CZ_JP_ROUTE_EXTENT || fabs((double)to.north)>CZ_JP_ROUTE_EXTENT) return -CZ_ENOSPC;
    if (fabs((double)from.east)>20000 || fabs((double)from.north)>20000 ||
        fabs((double)to.east)>20000 || fabs((double)to.north)>20000)
        return jp_far(from,to,path,cap,metres);
    jp_source_t sources[JP_LONG_CELLS];
    int rc=-CZ_ENOENT;
    for (int pass=0;pass<2;pass++) {
        int n=jp_strip(sources,from,to,pass?2100:750);
        rc=jp_prepare(sources,n);
        if (rc==-CZ_ENOSPC && cap>=4096) return jp_far(from,to,path,cap,metres);
        if (rc) break;
        jp_queue_t q={.visit=cz_malloc(jp_cached.count*sizeof *q.visit)};
        if (!q.visit) { jp_long_reset(); return -CZ_ENOMEM; }
        rc=jp_astar(&jp_cached,&q,from,to,path,cap,metres);
        cz_free(q.visit);
        if (rc!=-CZ_EHOSTUNREACH) break;
    }
    return rc;
}
#undef JP_UNSET
