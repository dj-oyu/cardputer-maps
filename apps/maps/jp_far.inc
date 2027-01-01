/* For very long routes a straight line can point both searches into
 * different valleys. Estimate remaining cost from the existing raw graph
 * lengths in the paged index. This only orders candidate cells. It never
 * admits an edge or joins two components. */
typedef struct { int x,y,w,h; u32 *field[2]; u8 *cost; } far_guide_t;
static int guide_index(const far_guide_t *g,u32 key)
{
    int x=(int)(key&65535)-g->x,y=(int)(key>>16)-g->y;
    return x<0 || y<0 || x>=g->w || y>=g->h?-1:y*g->w+x;
}
static void guide_build(far_guide_t *g,u32 a,u32 b)
{
    int x=a&65535,y=a>>16,dx=(int)(b&65535)-x,dy=(int)(b>>16)-y;
    /* Allow 24 extra cells around the endpoint box. At most 630 kB. */
    g->x=x+CZ_MIN(0,dx)-24;g->y=y+CZ_MIN(0,dy)-24;
    g->w=(int)fabs((double)dx)+49;g->h=(int)fabs((double)dy)+49;
    int n=g->w*g->h;
    if (n>70000) return;
    u32 *mem=cz_malloc(9*n);
    if (!mem) return;
    g->field[0]=mem;g->field[1]=mem+n;g->cost=(u8 *)(mem+2*n);
    for (int i=0;i<n;i++) {
        const u8 *r=walk_row((g->y+i/g->w)*65536+g->x+i%g->w);
        u32 len=r?r32(r+28):0;
        g->cost[i]=!len?200:10+CZ_MIN(100u,65536u/(len+32u));
        if (!(i&511)) cz_yield();
    }
    /* Eight alternating sweeps, approximate horizontal, vertical and
     * diagonal lengths in the Japanese grid. Keep the outside rim infinite. */
    for (int d=0;d<2;d++) {
        u32 *f=g->field[d];
        for (int i=0;i<n;i++) f[i]=10000000;
        f[guide_index(g,d?a:b)]=0;
        for (int pass=0;pass<8;pass++) {
            int step=(pass&1)?-1:1;
            for (int j=0;j<n;j++) {
                int i=step==1?j:n-1-j;
                if (i<g->w || i>=n-g->w || !(i%g->w) || i%g->w==g->w-1) continue;
                int k=i-step*g->w;
                u32 w=g->cost[i];
                u32 next=CZ_MIN(f[i-step]+w*10,f[k]+w*12);
                next=CZ_MIN(next,CZ_MIN(f[k-1],f[k+1])+w*16);
                if (next<f[i]) f[i]=next;
            }
            cz_yield();
        }
    }
}
/* Streaming fallback for walks beyond the cached corridor. Expand one cell at
 * a time on alternate sides. Revisit only for a new incoming seam on an unreached
 * component. Only matching border IDs can cross a cell boundary. */
enum { FAR_TASKS=2048, FAR_HASH=65536, FAR_CHUNK=4096, FAR_BLOCKS=128 };
typedef struct { cz_map_point_t p; u32 parent; } far_step_t;
typedef struct { u64 osm; u32 cost,step; } far_edge_t;
typedef struct {
    u32 key,rank;
    /* Bloom filter of seams outside all reached components last time.
     * Collisions can only cause an extra read. */
    u64 pending;
    unsigned visits;
} far_task_t;
typedef struct {
    far_edge_t *table;
    unsigned entries,used;
    far_task_t task[FAR_TASKS];
    cz_map_point_t start,goal;
} far_side_t;
typedef struct {
    far_side_t side[2];
    far_step_t *blocks[FAR_BLOCKS];
    unsigned count,join[2];
    double w,h,lat;
    far_guide_t guide;
} far_plan_t;

static far_step_t *far_at(far_plan_t *p,unsigned id)
{
    return &p->blocks[id/FAR_CHUNK][id%FAR_CHUNK];
}

static int far_append(far_plan_t *p,cz_map_point_t point,u32 parent)
{
    unsigned id=p->count;
    if (id==FAR_BLOCKS*FAR_CHUNK) return -CZ_ENOSPC;
    if (!(id%FAR_CHUNK)) {
        p->blocks[id/FAR_CHUNK]=cz_malloc(FAR_CHUNK*sizeof(far_step_t));
        if (!p->blocks[id/FAR_CHUNK]) return -CZ_ENOMEM;
    }
    *far_at(p,id)=(far_step_t){point,parent};
    return p->count++;
}

static far_edge_t *far_border(far_side_t *s,u64 osm)
{
    /* Multiplicative hashing into 2^16 slots. */
    unsigned i=(osm*11400714819323198485ull)>>48;
    while (s->table[i].osm && s->table[i].osm!=osm) i=(i+1)%FAR_HASH;
    return &s->table[i];
}

static u64 far_bit(u64 osm)
{
    return 1ull<<((osm*11400714819323198485ull)>>58);
}

static bool far_offer(far_side_t *s,unsigned key,unsigned rank,u64 incoming)
{
    for (unsigned i=0;i<s->used;i++) if (s->task[i].key==key) {
        far_task_t *t=&s->task[i];
        if (rank<t->rank && (!t->visits ||
            (incoming && t->visits<3 && (t->pending&far_bit(incoming)))))
            t->rank=rank;
        return true;
    }
    if (s->used==FAR_TASKS) return false;
    s->task[s->used++]=(far_task_t){.key=key,.rank=rank};
    return true;
}

static u32 far_key(const far_plan_t *p,cz_map_point_t pt)
{
    int x=(int)floor(pt.east/p->w+.5), y=(int)floor(pt.north/p->h+.5);
    return walk_key+y*65536+x;
}

static bool far_close(cz_map_point_t a,cz_map_point_t b)
{
    return fabs((double)a.east-b.east)<=2 && fabs((double)a.north-b.north)<=2;
}

static cz_map_point_t far_point(jp_node_t v,double x,double y,double scale)
{
    return (cz_map_point_t){round(x+scale*v.x),round(y+v.y)};
}

/* Retain only predecessor chains needed by a reachable exit. The queue
 * is drained, so heap and slot can now hold trace IDs and a reverse chain. */
static int far_trace(far_plan_t *p,jp_graph_t *g,jp_visit_t *v,unsigned id,
                     double x,double y,double scale)
{
    unsigned next=JP_UNSET;
    while (v[id].heap==JP_UNSET) {
        v[id].slot=next;
        next=id;
        if (v[id].parent==JP_UNSET) break;
        id=v[id].parent;
    }
    unsigned parent=v[id].heap;
    if (parent==JP_UNSET) return -CZ_EINVAL;
    while (next!=JP_UNSET) {
        id=next;
        next=v[id].slot;
        int ref=far_append(p,far_point(g->v[id],x,y,scale),parent);
        if (ref<0) return ref;
        v[id].heap=parent=ref;
    }
    return parent;
}

static int far_expand(far_plan_t *p,int dir,far_task_t *task,jp_part_t *part,jp_graph_t *g,jp_visit_t *v)
{
    far_side_t *s=&p->side[dir], *other=&p->side[1-dir];
    unsigned key=task->key;
    task->pending=0;
    int col=(int)(key&65535)-(int)(walk_key&65535);
    int row=(int)(key>>16)-(int)(walk_key>>16);
    double x=col*p->w,y=row*p->h;
    double scale=cos(p->lat)/cos(p->lat+row*(3.141592653589793/7200));
    const u8 *border=part->cell.edges+4*part->cell.nedges;
    unsigned nb=r32(part->raw+12);
    jp_queue_t q={.visit=v};
    cz_map_point_t zero={0};
    bool first=task->visits==1 && key==far_key(p,s->start);
    cz_map_point_t local={round((s->start.east-x)/scale),round(s->start.north-y)};
    for (unsigned i=0;i<g->count;i++) {
        jp_breathe(g,i);
        v[i].cost=JP_UNSET;
        if (!first || g->v[i].first==g->v[i+1].first) continue;
        cz_map_point_t anchor;
        unsigned along,cost=jp_access(g,i,local,&anchor,&along,NULL);
        if (cost!=JP_UNSET) jp_insert(&q,i,JP_UNSET,cost,g->v+i,zero);
    }
    if (!first) for (unsigned i=0;i<nb;i++) {
        const u8 *b=border+10*i;
        unsigned id=r16(b);
        far_edge_t *a=far_border(s,walk_node(b));
        if (!a->osm || a->cost>=v[id].cost ||
            !far_close(far_at(p,a->step)->p,far_point(g->v[id],x,y,scale))) continue;
        jp_insert(&q,id,JP_UNSET,a->cost,g->v+id,zero);
    }
    /* An empty incoming set can mean we reached the wrong component.
     * Still collect pending border IDs below so a later exit can reopen it. */
    if (first && !q.used) return -CZ_ENOENT;
    unsigned work=0;
    while (q.used) {
        unsigned id=jp_pop(&q);
        jp_node_t *a=g->v+id;
        for (unsigned j=a->first;j<a[1].first;j++) {
            jp_breathe(g,++work);
            unsigned k=g->arcs[j];
            jp_node_t *b=g->v+k;
            u64 cost=(u64)v[id].cost+jp_cm(a->x-b->x,a->y-b->y,true);
            if (cost<1000000000u && cost<v[k].cost) jp_insert(&q,k,id,cost,b,zero);
        }
    }
    for (unsigned i=0;i<g->count;i++) v[i].heap=JP_UNSET;
    /* Anchor the roots before publishing any of this cell's exits. */
    for (unsigned i=0;i<(first?g->count:nb);i++) {
        unsigned id=first?i:r16(border+10*i);
        if (v[id].cost==JP_UNSET || v[id].parent!=JP_UNSET) continue;
        if (first) {
            cz_map_point_t a;
            unsigned along;
            jp_access(g,id,local,&a,&along,NULL);
            int root=far_append(p,(cz_map_point_t){round(x+scale*a.east),round(y+a.north)},JP_UNSET);
            if (root<0) return root;
            int step=far_append(p,far_point(g->v[id],x,y,scale),root);
            if (step<0) return step;
            v[id].heap=step;
        } else {
            far_edge_t *a=far_border(s,walk_node(border+10*i));
            if (a->osm && a->cost==v[id].cost &&
                far_close(far_at(p,a->step)->p,far_point(g->v[id],x,y,scale))) v[id].heap=a->step;
        }
    }
    unsigned best=JP_UNSET;
    for (unsigned i=0;i<nb;i++) {
        jp_breathe(g,i);
        const u8 *b=border+10*i;
        unsigned id=r16(b);
        u64 osm=walk_node(b);
        if (v[id].cost==JP_UNSET) {
            task->pending|=far_bit(osm);
            continue;
        }
        far_edge_t *a=far_border(s,osm), *z=far_border(other,osm);
        if (a->osm && a->cost<=v[id].cost) continue;
        int step=far_trace(p,g,v,id,x,y,scale);
        if (step<0) return step;
        /* A cheaper route through a known component can relax queued
         * neighbors. Reopening a settled cell requires a new seam. */
        bool fresh=!a->osm;
        if (fresh && ++s->entries>FAR_HASH*3/4) return -CZ_ENOSPC;
        *a=(far_edge_t){osm,v[id].cost,step};
        cz_map_point_t pt=far_at(p,step)->p;
        if (z->osm && a->cost+z->cost<best && far_close(pt,far_at(p,z->step)->p)) {
            p->join[dir]=step;
            p->join[1-dir]=z->step;
            best=a->cost+z->cost;
        }
        /* Both endpoints of a crossing edge are replicated. The external
         * endpoint identifies the next cell, allowing for metre rounding. */
        double dx=pt.east-x,dy=pt.north-y;
        int sx=dx>p->w/2-2?1:dx<2-p->w/2?-1:0;
        int sy=dy>p->h/2-2?1:dy<2-p->h/2?-1:0;
        if (sx || sy) {
            u32 rank=a->cost+4*jp_cm(pt.east-s->goal.east,pt.north-s->goal.north,false);
            far_guide_t *g=&p->guide;
            if (g->field[0]) {
                int at=guide_index(g,key+sy*65536+sx);
                /* 100 units per dense E/W cell (~2250 m), weighted 4x.
                 * Keep the straight-line estimate outside the window. */
                if (at>=0 && g->field[dir][at]<300000)
                    rank=a->cost+g->field[dir][at]*9000u;
            }
            if (!far_offer(s,key+sy*65536+sx,rank,fresh?osm:0)) return -CZ_ENOSPC;
        }
    }
    return best!=JP_UNSET;
}
/* Bound display error on short runs. Length always uses the full path. */
static int far_output(far_plan_t *p,cz_map_point_t *out,int cap,int *metres)
{
    unsigned n=0,left=0;
    for (int d=0;d<2;d++) {
        for (u32 i=p->join[d];i!=JP_UNSET;i=far_at(p,i)->parent) n++;
        if (!d) left=n;
    }
    cz_map_point_t *raw=cz_malloc(n*sizeof *raw);
    if (!raw) return -CZ_ENOMEM;
    unsigned k=left;
    for (u32 i=p->join[0];i!=JP_UNSET;i=far_at(p,i)->parent) raw[--k]=far_at(p,i)->p;
    k=left;
    for (u32 i=far_at(p,p->join[1])->parent;i!=JP_UNSET;i=far_at(p,i)->parent)
        raw[k++]=far_at(p,i)->p;
    n=k;
    double length=0;
    k=1;
    for (unsigned i=1;i<n;i++) {
        double d=hypot(raw[i].east-raw[k-1].east,raw[i].north-raw[k-1].north);
        if (d>0) {length+=d;raw[k++]=raw[i];}
    }
    n=k;
    for (unsigned tol=0;tol<=16;tol=tol?tol*2:1) {
        int count=1;
        out[0]=raw[0];
        for (unsigned i=0;i+1<n && count<cap;) {
            if (!(count%256)) cz_yield();
            unsigned end=i+1;
            while (tol && end+1<n && end-i<64) {
                double dx=raw[end+1].east-raw[i].east, dy=raw[end+1].north-raw[i].north;
                double len=dx*dx+dy*dy;
                unsigned j=i+1;
                for (;j<=end;j++) {
                    double x=raw[j].east-raw[i].east,y=raw[j].north-raw[i].north;
                    double dot=x*dx+y*dy, cross=x*dy-y*dx;
                    if (!len || dot<0 || dot>len || cross*cross>tol*tol*len) break;
                }
                if (j<=end) break;
                end++;
            }
            out[count++]=raw[end];
            i=end;
            if (i+1==n) {
                *metres=(int)round(length);
                cz_free(raw);
                return count;
            }
        }
    }
    cz_free(raw);
    return -CZ_ENOSPC;
}

static int jp_far(cz_map_point_t from,cz_map_point_t to,cz_map_point_t *out,int cap,int *metres)
{
    jp_long_reset();
    far_plan_t *p=cz_calloc(1,sizeof *p);
    if (!p) return -CZ_ENOMEM;
    p->lat=((walk_key>>16)+.5)*(3.141592653589793/7200);
    p->w=111320*cos(p->lat)/40;
    p->h=110940.0/40;
    int rc=-CZ_ENOMEM;
    if (far_key(p,from)==far_key(p,to)) {rc=-CZ_ENOSPC;goto done;}
    for (int d=0;d<2;d++) {
        far_side_t *s=&p->side[d];
        s->table=cz_calloc(FAR_HASH,sizeof *s->table);
        if (!s->table) goto done;
        s->start=d?to:from;
        s->goal=d?from:to;
        far_offer(s,far_key(p,s->start),0,0);
    }
    /* Limit random reads even when the national graph is disconnected. */
    double direct=hypot(from.east-to.east,from.north-to.north);
    int limit=CZ_CLAMP((int)(direct/750)+50,80,600);
    if (direct>200000) guide_build(&p->guide,far_key(p,from),far_key(p,to));
    double remain[2]={1e10,1e10};
    int last_progress=0;
    for (int turn=0;turn<limit;turn++) {
        int d=turn%2;
        far_task_t *next=NULL;
        far_side_t *s=&p->side[d];
        for (unsigned i=0;i<s->used;i++)
            if (s->task[i].rank!=JP_UNSET && (!next || s->task[i].rank<next->rank))
                next=&s->task[i];
        /* A sealed frontier has already published all reachable exits.
         * Advancing only the opposite side wastes the remaining I/O. */
        if (!next) {rc=-CZ_EHOSTUNREACH;break;}
        /* A long walk can require more than 220 cells even without side
         * trips. Allow the larger budget only while one side keeps closing
         * the gap by at least half a cell within 64 selections. */
        int col=(int)(next->key&65535)-(int)(walk_key&65535);
        int row=(int)(next->key>>16)-(int)(walk_key>>16);
        double left=hypot(col*p->w-s->goal.east,row*p->h-s->goal.north);
        if (left+p->w/2<remain[d]) {
            remain[d]=left;
            last_progress=turn;
        } else if (turn-last_progress>=64) {
            rc=-CZ_ENOSPC;
            break;
        }
        next->visits++;
        next->rank=JP_UNSET;
        const u8 *r=walk_row(next->key);
        if (!r || !r32(r+28)) {
            if (turn<2) {rc=-CZ_ENOENT;break;}
            rc=-CZ_EHOSTUNREACH;
            continue;
        }
        jp_part_t part={0};
        part.raw=walk_read_graph(r+20,&part.cell);
        if (!part.raw) {rc=-CZ_EIO;break;}
        jp_graph_t g={0};
        rc=jp_build(&g,&part,1);
        if (!rc) {
            jp_visit_t *v=cz_calloc(g.count,sizeof *v);
            rc=v?far_expand(p,d,next,&part,&g,v):-CZ_ENOMEM;
            cz_free(v);
        }
        cz_free(g.arcs);
        cz_free(g.v);
        cz_free(part.ids);
        cz_free(part.raw);
        if (!rc && !p->side[d].entries) {rc=-CZ_EHOSTUNREACH;break;}
        if (rc>0) {rc=far_output(p,out,cap,metres);break;}
        if (rc<0) break;
        rc=-CZ_ENOSPC;
        cz_yield();
    }
done:
    for (unsigned i=0;i<FAR_BLOCKS;i++) cz_free(p->blocks[i]);
    for (int d=0;d<2;d++) cz_free(p->side[d].table);
    cz_free(p->guide.field[0]);
    cz_free(p);
    return rc;
}
