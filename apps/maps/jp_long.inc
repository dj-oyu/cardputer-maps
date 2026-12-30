/* Bounded multi-cell pedestrian routes. Keep the normal single-cell and
 * 3x3 caches alive. Only the wider search uses 32-bit vertex IDs. */
enum { JP_LONG_CELLS=32, JP_LONG_NODES=300000, JP_LONG_EDGES=450000 };
#define JP_UNSET (~0u)

typedef struct {
    int x,y;
    u8 *raw;
    cz_jp_cell_t cell;
    u32 *ids;
} jp_part_t;

typedef struct {
    i16 x,y;
    u32 first,cost,estimate,parent,slot,heap;
} jp_node_t;

typedef struct {
    jp_node_t *v;
    u32 *arcs;
    unsigned count,used;
    u64 deadline;
} jp_search_t;

static void jp_breathe(jp_search_t *s,unsigned i)
{
    if (!(i&1023) && cz_time_us()>=s->deadline) {
        cz_yield();
        s->deadline=cz_time_us()+4000;
    }
}

/* A segment against cell boxes inflated by margin. Check separation on
 * the two grid axes and on the segment normal. */
static int jp_strip(jp_part_t *parts,cz_map_point_t a,cz_map_point_t b,int margin)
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
    unsigned nv=0,ne=0;
    for (int y=bottom;y<=top;y++) for (int x=left;x<=right;x++) {
        if (fabs((x*w-a.east)*dy-(y*h-a.north)*dx)>pad) continue;
        const u8 *r=walk_row(walk_key+y*65536+x);
        if (!r || !r32(r+28)) continue;
        if (count==JP_LONG_CELLS) return -CZ_ENOSPC;
        jp_part_t *p=&parts[count++];
        p->x=x;
        p->y=y;
        if (!x && !y && walk_data) {
            p->raw=walk_data;
            p->cell=walk_cell;
        } else p->raw=walk_read_graph(r+20,&p->cell);
        if (!p->raw) return -CZ_EIO;
        nv+=p->cell.nvertices;
        ne+=p->cell.nedges;
        if (nv>JP_LONG_NODES || ne>JP_LONG_EDGES) return -CZ_ENOSPC;
    }
    return count;
}

/* Join two sorted sparse border tables without a global coordinate hash.
 * Crossing vertices can be present in up to nine cells. */
static bool jp_link(jp_search_t *s,jp_part_t *p,const jp_part_t *prev)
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

static int jp_build(jp_search_t *s,jp_part_t *parts,int count)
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
                q->cost=JP_UNSET;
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

static unsigned jp_gap(const jp_node_t *v,cz_map_point_t point)
{
    int x=v->x-point.east,y=v->y-point.north;
    if (x < -125 || x>125 || y < -125 || y>125 || x*x+y*y>125*125) return JP_UNSET;
    return 4*jp_cm(x,y,false);
}

static void jp_insert(jp_search_t *s,unsigned id,unsigned parent,unsigned cost,cz_map_point_t to)
{
    jp_node_t *n=s->v+id;
    n->parent=parent;
    n->cost=cost;
    n->estimate=cost+jp_cm(n->x-to.east,n->y-to.north,false);
    unsigned pos=n->slot ? n->slot-1 : s->used++;
    while (pos) {
        unsigned prev=(pos-1)/2, w=s->v[prev].heap;
        if (s->v[w].estimate<=n->estimate) break;
        s->v[pos].heap=w;
        s->v[w].slot=pos+1;
        pos=prev;
    }
    s->v[pos].heap=id;
    n->slot=pos+1;
}

static unsigned jp_pop(jp_search_t *s)
{
    jp_node_t *v=s->v;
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

static int jp_astar(jp_search_t *s,cz_map_point_t from,cz_map_point_t to,
                    cz_map_point_t *path,int cap,int *metres)
{
    bool target=false;
    for (unsigned i=0;i<s->count;i++) {
        jp_breathe(s,i);
        if (s->v[i].first==s->v[i+1].first) continue;
        unsigned gap=jp_gap(&s->v[i],from);
        if (gap!=JP_UNSET) jp_insert(s,i,JP_UNSET,gap,to);
        if (!target && jp_gap(&s->v[i],to)!=JP_UNSET) target=true;
    }
    if (!target || !s->used) return -CZ_ENOENT;
    unsigned best=JP_UNSET,score=JP_UNSET,visits=0;
    while (s->used) {
        unsigned id=jp_pop(s);
        jp_node_t *v=s->v+id;
        if (v->estimate>=score) break;
        unsigned gap=jp_gap(v,to);
        if (gap!=JP_UNSET && v->cost+gap<score) {
            best=id;
            score=v->cost+gap;
        }
        for (unsigned k=v->first;k<s->v[id+1].first;k++) {
            jp_breathe(s,++visits);
            unsigned dest=s->arcs[k];
            jp_node_t *w=s->v+dest;
            if (w->cost<=v->cost) continue;
            unsigned d=v->cost+jp_cm(w->x-v->x,w->y-v->y,true);
            /* Bound distances to 1000 km even on malformed graphs. */
            if (d<w->cost && d<100000000) jp_insert(s,dest,id,d,to);
        }
    }
    if (best==JP_UNSET) return -CZ_EHOSTUNREACH;
    int n=1;
    unsigned start=best;
    while (s->v[start].parent!=JP_UNSET) {
        if (++n>cap) return -CZ_ENOSPC;
        start=s->v[start].parent;
    }
    *metres=(int)((s->v[best].cost-s->v[start].cost+50)/100);
    for (int i=n;i;i--) {
        path[i-1]=(cz_map_point_t){s->v[best].x,s->v[best].y};
        best=s->v[best].parent;
    }
    return n;
}

int cz_jp_long(int lat_e7,int lon_e7,cz_map_point_t from,cz_map_point_t to,
               cz_map_point_t *path,int cap,int *metres)
{
    if (!metres || !path || cap<1) return -CZ_EINVAL;
    *metres=0;
    if (from.east < -20000 || from.east>20000 || from.north < -20000 || from.north>20000 ||
        to.east < -20000 || to.east>20000 || to.north < -20000 || to.north>20000)
        return -CZ_ENOSPC;
    if (!walk_select(lat_e7,lon_e7) || !walk_split) return -CZ_ENODEV;
    jp_part_t *parts=cz_malloc(JP_LONG_CELLS*sizeof *parts);
    if (!parts) return -CZ_ENOMEM;
    int rc=-CZ_ENOENT;
    for (int pass=0;pass<2;pass++) {
        memset(parts,0,JP_LONG_CELLS*sizeof *parts);
        jp_search_t s={0};
        int n=jp_strip(parts,from,to,pass?2100:750);
        rc=n<0 ? n : jp_build(&s,parts,n);
        for (int i=0;i<JP_LONG_CELLS;i++) {
            if (parts[i].raw!=walk_data) cz_free(parts[i].raw);
            cz_free(parts[i].ids);
        }
        if (!rc) rc=jp_astar(&s,from,to,path,cap,metres);
        cz_free(s.arcs);
        cz_free(s.v);
        if (rc!=-CZ_EHOSTUNREACH) break;
    }
    cz_free(parts);
    return rc;
}
#undef JP_UNSET
