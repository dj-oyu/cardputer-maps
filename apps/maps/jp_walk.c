/* National walking graph. Each edge occurs once on SD. Build both directions
 * lazily in RAM, retaining just the active cell for subsequent GNSS fixes.
 * Only explicit OSM links connect vertices, never a crossing or equal XY. */
#include "jp_nav.h"
#include <cz/kernel.h>
#include <cz/mem.h>
#include <math.h>

enum { HALF = 8192, SNAP = 125, EXTRA = 15, PENALTY = 4, NONE = 65535, MAX_EDGES = 524288 };
typedef struct {
    u64 cost;
    u32 first;
    u16 component, parent, slot, heap;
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

/* Independent nearest snaps can pick two disconnected paths. Find the
 * anchor pair (by sum of squared snap gaps) sharing a component, requiring
 * each gap to be <=125 m. Reuse the Dijkstra fields for these candidates. */
static int snap_pair(cz_map_point_t a, cz_map_point_t b, unsigned *start, unsigned *end)
{
    if (!near_cell(a) || !near_cell(b)) return -CZ_ENOENT;
    unsigned n = source.nvertices;
    bool have_a = false, have_b = false;
    unsigned best = 2*SNAP*SNAP+1;
    for (unsigned i = 0; i < n; i++) nodes[i].cost = ~0u;
    for (unsigned i = 0; i < n; i++) {
        cooperate(i);
        if (nodes[i].component == NONE) continue;
        node_t *root = &nodes[nodes[i].component];
        cz_map_point_t p = point(i);
        unsigned x = squared(p,a), y = squared(p,b);
        unsigned ax = root->cost & 65535u, by = root->cost >> 16;
        if (x <= SNAP*SNAP && x < ax) {
            have_a = true;
            root->parent = i;
            ax = x;
        }
        if (y <= SNAP*SNAP && y < by) {
            have_b = true;
            root->slot = i;
            by = y;
        }
        root->cost = ax | (by << 16);
        if (ax + by < best) {
            best = ax + by;
            *start = root->parent;
            *end = root->slot;
        }
    }
    if (!have_a || !have_b) return -CZ_ENOENT;
    return best > 2*SNAP*SNAP ? -CZ_EHOSTUNREACH : 0;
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

/* Keep the nearest connected pair as a feasible upper bound on the gaps.
 * At most 15 extra metres can buy access to another path, with a 4:1
 * preference for mapped walking. Exact snaps stay fixed. An alternate may
 * not be the opposite anchor or be as close to the other endpoint, so a
 * single candidate cannot absorb both ends of a short walk. */
static unsigned limit(cz_map_point_t p, unsigned anchor)
{
    unsigned d = squared(p,point(anchor));
    if (!d) return 0;
    unsigned r = (unsigned)sqrt(d) + EXTRA;
    return r < SNAP ? r*r : SNAP*SNAP;
}

static unsigned gap_dm(unsigned id, cz_map_point_t p, cz_map_point_t other,
                       unsigned anchor, unsigned opposite, unsigned max2)
{
    cz_map_point_t v = point(id);
    unsigned d = squared(v,p);
    if (id != anchor && (id == opposite || !max2 || d > max2 ||
                         d >= (unsigned)squared(v,other))) return NONE;
    return (unsigned)(sqrt(d)*10 + .5);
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
    unsigned start = 0, end = 0;
    rc = snap_pair(from,to,&start,&end);
    if (rc) return rc;
    unsigned a2 = limit(from,start), b2 = limit(to,end);
    /* A sparse graph can put both anchors on one vertex. Outside the UI's
     * 5 m arrival tolerance reserve it for the nearer endpoint. The other
     * must reach a distinct vertex, or we have no mapped walk to show. */
    bool shared = start == end && squared(from,to) > 25;
    bool reserve_end = shared && squared(point(start),to) < squared(point(start),from);
    used = 0;
    for (unsigned i = 0; i < source.nvertices; i++) {
        cooperate(i);
        nodes[i].cost = ~0ull;
        nodes[i].slot = 0;
        if (nodes[i].component == NONE || (reserve_end && i == start)) continue;
        unsigned gap = gap_dm(i,from,to,start,end,a2);
        if (gap != NONE) {
            nodes[i].cost = PENALTY*gap;
            nodes[i].parent = NONE;
            decrease(i);
        }
    }
    /* Virtual source and sink, with no synthetic edges in the returned
     * polyline. The first destination popped need not have the best gap. */
    unsigned visited = 0, best = NONE;
    u64 score = ~0ull;
    while (used) {
        unsigned v = pop();
        if (nodes[v].cost >= score) break;
        unsigned gap = gap_dm(v,to,from,end,start,b2);
        if (gap != NONE && !(shared && !reserve_end && v == end) &&
            nodes[v].cost + PENALTY*gap < score) {
            best = v;
            score = nodes[v].cost + PENALTY*gap;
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
        }
    }
    if (best == NONE) return -CZ_EHOSTUNREACH;
    int count = 1;
    unsigned first = best;
    while (nodes[first].parent != NONE) {
        if (++count > cap) return -CZ_ENOSPC;
        first = nodes[first].parent;
    }
    unsigned v = best;
    for (int j = count; j; v = nodes[v].parent) path[--j] = point(v);
    *metres = (int)((nodes[best].cost - nodes[first].cost + 5) / 10);
    return count;
}
