/* Coarse, ordered subset of the mounted index. The ZIP cache owns neither
 * these entry numbers nor their translated positions. Invalidate them when
 * the mounted rows change, even if their count and addresses stay equal. */
static unsigned visible_count;
static u16 *visible_rows;
static unsigned visible_capacity;
static cz_map_point_t visible_center, visible_extent;
static int visible_mpp;

static void visible_reset(void)
{
    cz_free(visible_rows);
    visible_rows = NULL;
    visible_capacity = visible_count = 0;
}

static inline unsigned visible_index(unsigned k)
{
    return visible_rows ? visible_rows[k] : k;
}

static void visible_prepare(unsigned count, cz_map_point_t c, cz_map_point_t d)
{
    /* The file-backed paths also select speculative pages at a different
     * centre. Keep their full scan, and use it if the optional list fails. */
    if (!jp_data[0] || !count || count > 65535) {
        if (visible_rows) visible_reset();
        visible_count = count;
        return;
    }

    /* The final in_view test is still done per frame. Reuse only when its
     * rectangle fits, including after rotation. Label padding depends on
     * zoom, and buildings must remain candidates while 3D is hidden. */
    if (visible_rows && visible_capacity == count &&
        visible_mpp == cz_map_view.mpp &&
        c.east - d.east >= visible_center.east - visible_extent.east &&
        c.east + d.east <= visible_center.east + visible_extent.east &&
        c.north - d.north >= visible_center.north - visible_extent.north &&
        c.north + d.north <= visible_center.north + visible_extent.north)
        return;

    if (visible_capacity != count) {
        visible_reset();
        visible_rows = cz_malloc(count * sizeof(*visible_rows));
        if (!visible_rows) {
            visible_count = count;
            return;
        }
        visible_capacity = count;
    }
    visible_center = c;
    visible_extent = (cz_map_point_t){d.east + 128, d.north + 128};
    visible_mpp = cz_map_view.mpp;
    visible_count = 0;
    for (unsigned i = 0; i < count; ++i)
        if (in_view(i, true, c, visible_extent))
            visible_rows[visible_count++] = (u16)i;
}
