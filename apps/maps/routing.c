#include "routing.h"
#include <string.h>

/* All offsets are validated at install time. No alignment requirements. */
enum { MAX_VERTICES = 8192, SNAP_M = 125 };
static const u8 *vertices, *arcs;
static unsigned count;
static u32 cost[MAX_VERTICES];
static u16 parent[MAX_VERTICES], heap[MAX_VERTICES], slot[MAX_VERTICES];
static unsigned used;

static u16 read16(const u8 *p)
{
    return p[0] | (p[1] << 8);
}

static cz_map_point_t point(const u8 *p)
{
    return (cz_map_point_t){(i16)read16(p), (i16)read16(p+2)};
}

bool cz_map_graph(const u8 *data, size_t size)
{
    vertices = arcs = NULL;
    count = 0;
    if (!data) return size == 0;
    if (size < 8 || memcmp(data, "WRK1", 4)) return false;
    unsigned n = read16(data+4), m = read16(data+6);
    if (n < 2 || n > MAX_VERTICES || size != 8 + 8*n + 4*m) return false;
    const u8 *v = data+8, *links = v+8*n;
    unsigned next = 0;
    for (unsigned i = 0; i < n; ++i) {
        const u8 *record = v+8*i;
        cz_map_point_t p = point(record);
        unsigned degree = read16(record+6);
        if (p.east < -20000 || p.east > 20000 || p.north < -20000 || p.north > 20000 ||
            read16(record+4) != next || !degree || degree > m-next) return false;
        next += degree;
    }
    if (next != m) return false;
    for (unsigned i = 0; i < m; ++i)
        if (read16(links+4*i) >= n || !read16(links+4*i+2)) return false;
    vertices = v;
    arcs = links;
    count = n;
    return true;
}

int cz_map_preview(const u8 *data, size_t size, cz_map_point_t from, cz_map_point_t to,
                   cz_map_point_t *path, int cap, int *metres)
{
    const u8 *saved_v = vertices, *saved_a = arcs;
    unsigned saved_n = count;
    int n = cz_map_graph(data,size) ? cz_map_path(from,to,path,cap,metres) : -CZ_EINVAL;
    vertices = saved_v;
    arcs = saved_a;
    count = saved_n;
    return n;
}

static int nearest(cz_map_point_t p)
{
    if (p.east < -20000 || p.east > 20000 || p.north < -20000 || p.north > 20000)
        return -1;
    int best = SNAP_M * SNAP_M + 1, id = -1;
    for (unsigned i = 0; i < count; ++i) {
        cz_map_point_t q = point(vertices+8*i);
        int x = p.east-q.east, y = p.north-q.north;
        if (x < -SNAP_M || x > SNAP_M || y < -SNAP_M || y > SNAP_M) continue;
        int d = x*x + y*y;
        if (d < best) {
            best = d;
            id = (int)i;
        }
    }
    return id;
}

/* Indexed min-heap. Each vertex has at most one pending entry.
 * slot[v] is one-based, zero if v is outside the heap. */
static void place(unsigned i, u16 v)
{
    heap[i] = v;
    slot[v] = i+1;
}

static void decrease(u16 v)
{
    unsigned i = slot[v] ? (unsigned)slot[v]-1 : used++;
    while (i && cost[heap[(i-1)/2]] > cost[v]) {
        place(i, heap[(i-1)/2]);
        i = (i-1)/2;
    }
    place(i,v);
}

static u16 pop_min(void)
{
    u16 result = heap[0], v = heap[--used];
    slot[result] = 0;
    if (!used) return result;
    unsigned i = 0;
    while (2*i+1 < used) {
        unsigned child = 2*i+1;
        if (child+1 < used && cost[heap[child+1]] < cost[heap[child]]) ++child;
        if (cost[v] <= cost[heap[child]]) break;
        place(i,heap[child]);
        i = child;
    }
    place(i,v);
    return result;
}

int cz_map_path(cz_map_point_t start, cz_map_point_t end,
                cz_map_point_t *out, int cap, int *metres)
{
    if (!out || !metres || cap < 1) return -CZ_EINVAL;
    *metres = 0;
    if (!count) return -CZ_ENODEV;
    int from = nearest(start), to = nearest(end);
    if (from < 0 || to < 0) return -CZ_ENOENT;
    memset(cost, 0xff, count*sizeof(cost[0]));
    memset(slot, 0, count*sizeof(slot[0]));
    used = 0;
    cost[from] = 0;
    decrease(from);
    while (used) {
        u16 v = pop_min();
        if (v == to) {
            int n = 1;
            for (int i = to; i != from; i = parent[i])
                if (++n > cap) return -CZ_ENOSPC;
            int j = n;
            for (;;) {
                out[--j] = point(vertices+8*v);
                if (v == from) break;
                v = parent[v];
            }
            *metres = (int)((cost[to]+5)/10);
            return n;
        }
        const u8 *record = vertices+8*v;
        unsigned first = read16(record+4), degree = read16(record+6);
        for (unsigned i = 0; i < degree; ++i) {
            const u8 *link = arcs + 4*(first+i);
            u16 w = read16(link);
            /* Any simple path has at most 8191 positive u16 costs. */
            u32 d = cost[v] + read16(link+2);
            if (d < cost[w]) {
                parent[w] = v;
                cost[w] = d;
                decrease(w);
            }
        }
    }
    return -CZ_EHOSTUNREACH;
}
