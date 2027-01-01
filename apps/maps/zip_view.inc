/* Each neighbour can overhang the geographic cell boundary. The
 * optional sidecar bounds the exact rectangles used by in_view. For
 * older packs allow the measured national overhang (362 m) plus rounding. */
static unsigned zip_view_mask(const cz_map_grid_t *g)
{
    cz_map_point_t c=cz_map_view.center;
    cz_map_point_t d=cz_map_extent(168,CZ_MAP_HALF_H+8);
    unsigned mask=1;
    for (int y=-1;y<=1;y++) for (int x=-1;x<=1;x++) {
        if (!x && !y) continue;
        int mx=368,my=368;
        if (jp_edges) {
            const u8 *r=jp_find(g->lon_e7/250000+x,g->lat_e7/250000+y);
            if (!r) continue;
            const u8 *e=jp_edges+16+2*((r-jp_index)/32);
            mx=e[0]==255 ? 65536 : e[0]*4;
            my=e[1]==255 ? 65536 : e[1]*4;
        }
        if ((x<0 && c.east-d.east-mx>g->west) ||
            (x>0 && c.east+d.east+mx<g->east) ||
            (y<0 && c.north-d.north-my>g->south) ||
            (y>0 && c.north+d.north+my<g->north)) continue;
        mask|=1u<<jp_slot(x,y);
    }
    return mask;
}
