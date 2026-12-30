/* National walking graph. Each edge occurs once on SD. Build both directions
 * lazily in RAM, retaining just the active cell for subsequent GNSS fixes.
 * Only explicit OSM links connect vertices, never a crossing or equal XY. */
#include "jp_nav.h"
#include <cz/kernel.h>
#include <cz/mem.h>
#include <math.h>

enum { HALF = 8192, SNAP = 125, EXTRA = 15, PENALTY = 4, NONE = 65535, MAX_EDGES = 524288 };
/* a vertex (b == NONE) or a point in the interior of edge a--b */
typedef struct { u16 a, b; unsigned gap; } snap_t;
typedef struct {
    u32 first;
    u16 component, heap;
    union {
        snap_t nearest[2]; /* component roots, before heap initialization */
        struct { u64 cost; u16 parent, slot, via; };
    };
} node_t;
typedef struct { u16 to; u32 dm; } arc_t;

static cz_jp_cell_t source;
static node_t *nodes;
static arc_t *arcs;
static unsigned used;
static u64 deadline;

static void cooperate(unsigned i)
{
    if (!(i & 1023) && cz_time_us() >= deadline) {
        cz_yield();
        deadline = cz_time_us() + 4500;
    }
}

void cz_jp_walk_reset(void)
{
    cz_free(nodes);
    source = (cz_jp_cell_t){0};
    nodes = NULL;
    arcs = NULL;
    used = 0;
}

static unsigned word(const u8 *p)
{
    return p[0] | (p[1] << 8);
}

static cz_map_point_t point(unsigned id)
{
    const u8 *p = source.vertices + 4 * id;
    return (cz_map_point_t){(i16)word(p), (i16)word(p+2)};
}

/* Squared metre distance; callers bound the inputs before subtraction. */
static int squared(cz_map_point_t a, cz_map_point_t b)
{
    int x = a.east - b.east, y = a.north - b.north;
    return x*x + y*y;
}

static int prepare(const cz_jp_cell_t *cell)
{
    unsigned n = cell->nvertices, m = cell->nedges;
    if (nodes && source.vertices == cell->vertices && source.edges == cell->edges &&
        source.nvertices == n && source.nedges == m) return 0;

    cz_jp_walk_reset();
    if (!m) return -CZ_ENODEV;
    if (!cell->vertices || !cell->edges || n < 2 || n > NONE || m > MAX_EDGES)
        return -CZ_EINVAL;
    nodes = cz_calloc(1, (n+1)*sizeof(node_t) + 2*m*sizeof(arc_t));
    if (!nodes) return -CZ_ENOMEM;
    arcs = (arc_t *)(nodes+n+1);
    source = *cell;
    for (unsigned i = 0; i < n; i++) {
        cooperate(i);
        cz_map_point_t p = point(i);
        if (p.east < -HALF || p.east > HALF || p.north < -HALF || p.north > HALF)
            goto malformed;
        nodes[i].component = NONE;
    }

    /* Prefix sums become starting offsets as the arcs fill backwards. */
    for (unsigned i = 0; i < m; i++) {
        cooperate(i);
        unsigned a = word(cell->edges+4*i), b = word(cell->edges+4*i+2);
        if (a >= n || b >= n || a == b) goto malformed;
        nodes[a].first++;
        nodes[b].first++;
    }
    for (unsigned i = 1; i <= n; i++) nodes[i].first += nodes[i-1].first;
    for (unsigned i = 0; i < m; i++) {
        cooperate(i);
        unsigned a = word(cell->edges+4*i), b = word(cell->edges+4*i+2);
        /* Up to 231705 dm across merged cells. Preserve sub-metre
         * links rounded to coincident positions with a positive cost. */
        unsigned d = (unsigned)(sqrt(squared(point(a), point(b))) * 10 + .5);
        if (!d) d = 1;
        arcs[--nodes[a].first] = (arc_t){b,d};
        arcs[--nodes[b].first] = (arc_t){a,d};
    }

    /* The heap field is also the temporary flood-fill queue. Retain small
     * networks: the largest connected component need not serve a station. */
    for (unsigned i = 0; i < n; i++) {
        if (nodes[i].component != NONE || nodes[i].first == nodes[i+1].first) continue;
        nodes[i].component = i;
        nodes[0].heap = i;
        unsigned tail = 1;
        for (unsigned j = 0; j < tail; j++) {
            unsigned v = nodes[j].heap;
            for (unsigned k = nodes[v].first; k < nodes[v+1].first; k++) {
                cooperate(k);
                unsigned w = arcs[k].to;
                if (nodes[w].component == NONE) {
                    nodes[w].component = i;
                    nodes[tail++].heap = w;
                }
            }
        }
    }
    return 0;

malformed:
    cz_jp_walk_reset();
    return -CZ_EINVAL;
}

static bool near_cell(cz_map_point_t p)
{
    return p.east >= -HALF-SNAP && p.east <= HALF+SNAP &&
           p.north >= -HALF-SNAP && p.north <= HALF+SNAP;
}

/* Project onto the open segment, leaving endpoint handling to the vertex
 * pass. Keep the identity of the edge independently of the rounded XY:
 * two crossing ways must never share a temporary vertex. Distances in dm. */
typedef struct { cz_map_point_t pos; unsigned gap, along; } projection_t;

static bool project(cz_map_point_t p, cz_map_point_t a, cz_map_point_t b, projection_t *r)
{
    int x = p.east-a.east, y = p.north-a.north;
    int dx = b.east-a.east, dy = b.north-a.north;
    if ((x > SNAP && x-dx > SNAP) || (x < -SNAP && x-dx < -SNAP) ||
        (y > SNAP && y-dy > SNAP) || (y < -SNAP && y-dy < -SNAP)) return false;
    int len2 = dx*dx+dy*dy, dot = x*dx+y*dy;
    if (dot <= 0 || dot >= len2) return false; /* also zero-length edges */
    double len = sqrt(len2), gap = fabs((double)(x*dy-y*dx))/len;
    if (gap > SNAP) return false;
    double t = (double)dot/len2;
    r->pos = (cz_map_point_t){(int)round(a.east+t*dx),(int)round(a.north+t*dy)};
    if (!squared(r->pos,a) || !squared(r->pos,b)) return false;
    r->gap = (unsigned)(10*gap+.5);
    r->along = (unsigned)(10.0*dot/len+.5);
    return true;
}

static unsigned dm(unsigned d2)
{
    return (unsigned)(sqrt(d2)*10+.5);
}

/* Find the closest pair sharing an actual graph component. Vertices win
 * distance ties, preserving exact fixes even at grade-separated crossings. */
static int anchors(cz_map_point_t from, cz_map_point_t to, snap_t *start, snap_t *end)
{
    if (!near_cell(from) || !near_cell(to)) return -CZ_ENOENT;
    unsigned n = source.nvertices;
    bool have_a = false, have_b = false;
    const cz_map_point_t fixes[2] = {from,to};
    for (unsigned i = 0; i < n; i++)
        nodes[i].nearest[0].gap = nodes[i].nearest[1].gap = NONE;
    for (unsigned i = 0; i < n; i++) {
        cooperate(i);
        if (nodes[i].component == NONE) continue;
        snap_t *pair = nodes[nodes[i].component].nearest;
        cz_map_point_t v = point(i);
        for (unsigned j = 0; j < 2; j++) {
            unsigned d2 = squared(v,fixes[j]);
            if (d2 > SNAP*SNAP) continue;
            unsigned d = dm(d2);
            if (d < pair[j].gap) pair[j] = (snap_t){i,NONE,d};
        }
    }
    for (unsigned i = 0; i < source.nedges; i++) {
        cooperate(i);
        unsigned a = word(source.edges+4*i), b = word(source.edges+4*i+2);
        snap_t *pair = nodes[nodes[a].component].nearest;
        for (unsigned j = 0; j < 2; j++) {
            projection_t r;
            if (pair[j].gap && project(fixes[j],point(a),point(b),&r) && r.gap < pair[j].gap)
                pair[j] = (snap_t){a,b,r.gap};
        }
    }
    unsigned best = ~0u;
    for (unsigned i = 0; i < n; i++) {
        if (nodes[i].component != i) continue;
        snap_t a = nodes[i].nearest[0], b = nodes[i].nearest[1];
        have_a |= a.gap != NONE;
        have_b |= b.gap != NONE;
        if (a.gap == NONE || b.gap == NONE) continue;
        unsigned score = a.gap*a.gap + b.gap*b.gap;
        if (score < best) {
            best = score;
            *start = a;
            *end = b;
        }
    }
    if (!have_a || !have_b) return -CZ_ENOENT;
    return best == ~0u ? -CZ_EHOSTUNREACH : 0;
}

static void put(unsigned i, unsigned v)
{
    nodes[i].heap = v;
    nodes[v].slot = i+1;
}

static void decrease(unsigned v)
{
    unsigned i = nodes[v].slot ? (unsigned)nodes[v].slot-1 : used++;
    while (i) {
        unsigned parent = (i-1)/2, w = nodes[parent].heap;
        if (nodes[w].cost <= nodes[v].cost) break;
        put(i,w);
        i = parent;
    }
    put(i,v);
}

static unsigned pop(void)
{
    unsigned result = nodes[0].heap, v = nodes[--used].heap;
    nodes[result].slot = 0;
    if (used) {
        unsigned i = 0;
        while (2*i+1 < used) {
            unsigned j = 2*i+1;
            if (j+1 < used && nodes[nodes[j+1].heap].cost < nodes[nodes[j].heap].cost) ++j;
            unsigned w = nodes[j].heap;
            if (nodes[v].cost <= nodes[w].cost) break;
            put(i,w);
            i = j;
        }
        put(i,v);
    }
    return result;
}

/* Each gap costs four times the mapped length. A farther alternative
 * can cross a wall or leave a station, so charge an additional 8x for
 * the first 10 m beyond the connected anchor. Cap that preference at
 * 80 m per end to keep a long detour from eclipsing a usable shortcut.
 * All distances here are decimetres. Only mapped metres are displayed. */
static unsigned access_cost(snap_t anchor, unsigned gap)
{
    unsigned extra = gap > anchor.gap ? gap-anchor.gap : 0;
    return PENALTY*gap + 8*(extra < 100 ? extra : 100);
}

/* Allow another way within 15 m extra per end. */
static bool eligible(snap_t anchor, unsigned a, unsigned b, unsigned gap,
                     cz_map_point_t p, cz_map_point_t fix, cz_map_point_t other)
{
    if ((a == anchor.a && b == anchor.b) || (b == anchor.a && a == anchor.b)) return true;
    return anchor.gap && gap <= anchor.gap + 10*EXTRA && squared(p,fix) < squared(p,other);
}

static void seed(unsigned i, unsigned via, unsigned cost)
{
    if (cost < nodes[i].cost) {
        nodes[i].cost = cost;
        nodes[i].via = via;
        nodes[i].parent = NONE;
        decrease(i);
    }
}

int cz_jp_walk(const cz_jp_cell_t *cell, cz_map_point_t from, cz_map_point_t to,
               cz_map_point_t *path, int cap, int *metres)
{
    if (!metres) return -CZ_EINVAL;
    *metres = 0;
    if (!path || cap < 1) return -CZ_EINVAL;
    if (!cell) return -CZ_ENODEV;
    deadline = cz_time_us() + 4500;
    int rc = prepare(cell);
    if (rc) return rc;
    snap_t start = {0}, end = {0};
    rc = anchors(from,to,&start,&end);
    if (rc) return rc;
    bool apart = squared(from,to) > 25;
    bool shared = start.a == end.a && start.b == NONE && end.b == NONE && apart;
    bool reserve_end = shared && end.gap < start.gap;
    used = 0;
    for (unsigned i = 0; i < source.nvertices; i++) {
        cooperate(i);
        nodes[i].cost = ~0ull;
        nodes[i].slot = 0;
        if (nodes[i].component == NONE || (reserve_end && i == start.a)) continue;
        cz_map_point_t p = point(i);
        unsigned d2 = squared(p,from);
        if (d2 > SNAP*SNAP) continue;
        unsigned gap = dm(d2);
        if (eligible(start,i,NONE,gap,p,from,to)) seed(i,NONE,access_cost(start,gap));
    }

    unsigned visited = 0, best = NONE, extra = 0;
    u64 score = ~0ull;
    cz_map_point_t direct = {0}, finish = {0};
    /* A projected start can travel to either original endpoint. When both
     * fixes project onto this edge, also try the intervening segment. */
    for (unsigned i = 0; i < source.nedges && (start.gap || start.b != NONE); i++) {
        cooperate(i);
        unsigned a = word(source.edges+4*i), b = word(source.edges+4*i+2);
        cz_map_point_t p = point(a), q = point(b);
        projection_t r, s;
        if (!project(from,p,q,&r) || !eligible(start,a,b,r.gap,r.pos,from,to)) continue;
        seed(a,b,access_cost(start,r.gap)+r.along);
        seed(b,a,access_cost(start,r.gap)+dm(squared(p,q))-r.along);
        if (!project(to,p,q,&s) || !eligible(end,a,b,s.gap,s.pos,to,from)) continue;
        unsigned d = r.along > s.along ? r.along-s.along : s.along-r.along;
        if (apart && !squared(r.pos,s.pos)) continue;
        unsigned total = d + access_cost(start,r.gap) + access_cost(end,s.gap);
        if (total < score) {
            score = total;
            direct = r.pos;
            finish = s.pos;
            extra = d;
        }
    }
    while (used) {
        unsigned v = pop();
        if (nodes[v].cost >= score) break;
        cz_map_point_t p = point(v);
        unsigned d2 = squared(p,to);
        if (d2 <= SNAP*SNAP && !(shared && !reserve_end && v == end.a)) {
            unsigned gap = dm(d2);
            if (eligible(end,v,NONE,gap,p,to,from) &&
                !(apart && nodes[v].parent == NONE && nodes[v].via == NONE) &&
                nodes[v].cost + access_cost(end,gap) < score) {
                best = v;
                extra = 0;
                score = nodes[v].cost + access_cost(end,gap);
            }
        }
        for (unsigned i = nodes[v].first; i < nodes[v+1].first; i++) {
            cooperate(++visited);
            unsigned w = arcs[i].to;
            u64 d = nodes[v].cost + arcs[i].dm;
            if (d < nodes[w].cost) {
                nodes[w].parent = v;
                nodes[w].cost = d;
                decrease(w);
            }
            /* Enter a projected destination only from an endpoint of
             * its edge. Never double back along the start segment. */
            if ((!end.gap && end.b == NONE) ||
                (nodes[v].parent == NONE && nodes[v].via == w)) continue;
            projection_t r;
            if (!project(to,p,point(w),&r) || !eligible(end,v,w,r.gap,r.pos,to,from)) continue;
            u64 total = nodes[v].cost + r.along + access_cost(end,r.gap);
            if (total < score) {
                best = v;
                finish = r.pos;
                extra = r.along;
                score = total;
            }
        }
    }
    if (best == NONE) {
        if (score == ~0ull) return -CZ_EHOSTUNREACH;
        int n = squared(direct,finish) ? 2 : 1;
        if (n > cap) return -CZ_ENOSPC;
        path[0] = direct;
        path[n-1] = finish;
        *metres = (int)((extra + 5) / 10);
        return n;
    }
    int count = 1;
    unsigned first = best;
    while (nodes[first].parent != NONE) {
        if (++count > cap) return -CZ_ENOSPC;
        first = nodes[first].parent;
    }
    int offset = nodes[first].via != NONE;
    if (count + offset + (extra != 0) > cap) return -CZ_ENOSPC;
    u64 length = nodes[best].cost - nodes[first].cost + extra;
    if (offset) {
        projection_t r;
        if (!project(from,point(first),point(nodes[first].via),&r)) return -CZ_EINVAL;
        path[0] = r.pos;
        length += r.along;
    }
    unsigned v = best;
    for (int j = count; j; v = nodes[v].parent) path[offset + --j] = point(v);
    count += offset;
    if (extra) path[count++] = finish;
    *metres = (int)((length + 5) / 10);
    return count;
}
