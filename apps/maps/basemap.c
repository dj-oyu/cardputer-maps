/* Port Azure. All coordinates and artwork are fictional. */
#include <cz/gfx.h>
#include "atlas.h"

#include "polygon.h"

typedef cz_map_view_t view_t;

static void block(int e, int n, int w, int h, cz_color_t color)
{
    cz_map_pixel_t p[] = {cz_map_pixel(e,n),cz_map_pixel(e+w,n),
                          cz_map_pixel(e+w,n+h),cz_map_pixel(e,n+h)};
    cz_map_fill(p,4,color,255);
}

/* Minor streets are the spaces between lots. Keep the same street grid
 * when zooming in, adding individual building footprints at close range. */
static void lots(view_t v)
{
    cz_map_point_t d = cz_map_extent(160,CZ_MAP_HALF_H);
    cz_gfx_fill_rect(0, CZ_MAP_TOP, 320, CZ_MAP_HEIGHT, CZ_WHITE);
    for (int e = -3200; e < 3200; e += 160) {
        if (e+160 < v.center.east-d.east || e > v.center.east+d.east) continue;
        for (int n = -2040; n < 2040; n += 120) {
            if (n+120 < v.center.north-d.north || n > v.center.north+d.north) continue;
            unsigned k = (unsigned)(e / 160 * 13 + n / 120 * 7 + 500);
            block(e + 6, n + 6, 148, 108, k % 3 ? CZ_RGB(241,237,225) : CZ_RGB(234,231,222));
            if (v.mpp <= 4) {
                cz_color_t stone = CZ_RGB(222,218,207);
                int a = 30 + (int)(k % 4) * 12;
                block(e + 18, n + 18, a, 84, stone);
                block(e + 29 + a, n + 18, 112 - a, 30, stone);
                if (v.mpp <= 2)
                    block(e + 29 + a, n + 62, 112 - a, 40, stone);
            }
        }
    }
}

static void parks(view_t v)
{
    static const struct { int e, n, w, h; } areas[] = {
        {-480, -115, 196, 282}, {14, 19, 206, 154}, {328, -225, 302, 205},
        {350, 165, 235, 218}, {-860, 235, 418, 313}, {-100, -705, 405, 362},
        {785, 15, 303, 475}, {-1240, -567, 428, 531}, {150, 670, 712, 398}
    };
    for (unsigned i = 0; i < CZ_ARRAY_SIZE(areas); ++i) {
        int e = areas[i].e, n = areas[i].n, w = areas[i].w, h = areas[i].h;
        block(e, n, w, h, CZ_RGB(183,223,162));
        cz_map_pixel_t a = cz_map_pixel(e,n), b = cz_map_pixel(e+w,n+h);
        cz_gfx_line_w(a.x,a.y,b.x,b.y,1+16/cz_map_mpp4(v.mpp),CZ_RGB(241,243,208));
        for (int j = 25; j < w - 12; j += 37) {
            cz_map_pixel_t t = cz_map_pixel(e+j,n+h-20-j%19);
            cz_gfx_circle(t.x,t.y,1+40/cz_map_mpp4(v.mpp),CZ_RGB(139,200,139),true);
        }
    }
}

static void river(void)
{
    static const struct { int n, e; } bends[] = {
        {2100,-180}, {730,-125}, {450,-270}, {220,-215}, {80,-140},
        {20,-133}, {-60,-160}, {-180,-260}, {-300,-290}, {-480,-263},
        {-820,30}, {-2100,290}
    };
    cz_map_pixel_t bank[2*CZ_ARRAY_SIZE(bends)];
    for (unsigned i = 0; i < CZ_ARRAY_SIZE(bends); ++i) {
        bank[i] = cz_map_pixel(bends[i].e-50,bends[i].n);
        bank[CZ_ARRAY_SIZE(bank)-i-1] = cz_map_pixel(bends[i].e+50,bends[i].n);
    }
    cz_map_fill(bank,CZ_ARRAY_SIZE(bank),CZ_RGB(127,205,235),255);
}

static void road(int e0, int n0, int e1, int n1, int w, cz_color_t c)
{
    cz_map_pixel_t a = cz_map_pixel(e0,n0), b = cz_map_pixel(e1,n1);
    int x = a.x, y = a.y, x2 = b.x, y2 = b.y;
    int left = CZ_MIN(x, x2), top = CZ_MIN(y, y2);
    int right = CZ_MAX(x, x2), bottom = CZ_MAX(y, y2);
    if (right < -w || left >= 320 + w || bottom < CZ_MAP_TOP - w || top >= CZ_MAP_BOTTOM + w) return;
    if (y == y2) cz_gfx_fill_rect(left, y - (w-1)/2, right-left+1, w, c);
    else if (x == x2) cz_gfx_fill_rect(x - (w-1)/2, top, w, bottom-top+1, c);
    else cz_gfx_line_w(x, y, x2, y2, w, c);
}

static void avenues(view_t v)
{
    static const struct { int e0, n0, e1, n1; } roads[] = {
        {-3200,0,220,0}, {360,140,3200,140}, {-3200,400,3200,400},
        {-3200,-300,3200,-300}, {-500,-2040,-500,2040}, {600,-2040,600,2040},
        {0,-2040,0,0}, {0,180,0,2040}, {220,0,220,-300}, {-3200,180,-300,180},
        {600,-300,1460,560}, {-500,-300,-1110,310}
    };
    int width = 3 + 48 / cz_map_mpp4(v.mpp);
    for (int pass = 0; pass < 2; ++pass) {
        int w = width + (pass ? 0 : 2);
        for (unsigned i = 0; i < CZ_ARRAY_SIZE(roads); ++i) {
            cz_color_t c = pass ? (i < 4 ? CZ_RGB(255,211,112) : CZ_WHITE) : CZ_RGB(193,181,158);
            road(roads[i].e0, roads[i].n0, roads[i].e1, roads[i].n1, w, c);
        }
        for (unsigned i = 1; i < cz_map_route_count; ++i) {
            const cz_map_point_t *p = &cz_map_route[i-1];
            road(p[0].east, p[0].north, p[1].east, p[1].north, w,
                 pass ? CZ_RGB(255,211,112) : CZ_RGB(182,157,124));
        }
    }
}

/* The route is drawn over labels. Reject intersecting label boxes using
 * the box axes and each segment normal as separating axes. */
static bool crosses_route(int x, int y, int half_width)
{
    for (unsigned i = 1; i < cz_map_route_count; ++i) {
        cz_map_point_t a = cz_map_route[i-1], b = cz_map_route[i];
        cz_map_pixel_t u = cz_map_pixel(a.east,a.north), w = cz_map_pixel(b.east,b.north);
        int x0 = u.x-x, x1 = w.x-x, y0 = u.y-y, y1 = w.y-y;
        if (CZ_MIN(x0,x1) > half_width || CZ_MAX(x0,x1) < -half_width ||
            CZ_MIN(y0,y1) > 8 || CZ_MAX(y0,y1) < -8) continue;
        int dx = x1-x0, dy = y1-y0;
        int extent = half_width * (dy < 0 ? -dy : dy) + 8 * (dx < 0 ? -dx : dx);
        int d = x0*dy - y0*dx;
        if (d >= -extent && d <= extent) return true;
    }
    return false;
}

static void landmarks(view_t v)
{
    static const struct { int e, n, max_mpp; const char *name; } places[] = {
        {-352,46,4,"Park"}, {116,87,4,"Plaza"}, {453,-109,8,"Gardens"},
        {-380,-182,8,"Market"}, {466,268,8,"Hilltop"}, {-646,320,8,"Oak Hill"},
        {953,275,8,"Meadow"}, {91,-514,8,"Marina"}, {-96,-61,2,"Cafe"},
        {88,-77,2,"Library"}, {311,60,2,"Hall"}, {-325,-62,2,"Gate"}
    };
    for (unsigned i = 0; i < CZ_ARRAY_SIZE(places); ++i) {
        if (v.mpp > places[i].max_mpp) continue;
        int w = cz_gfx_text_width(places[i].name, &cz_font_6x8);
        cz_map_pixel_t q = cz_map_pixel(places[i].e,places[i].n);
        int x = q.x-(w+10)/2, y = q.y;
        if (x < 2 || x+w+12 > 320 || y < CZ_MAP_TOP+6 || y > CZ_MAP_BOTTOM-7) continue;
        if (y >= CZ_MAP_BOTTOM-15 || (x < 116 && y >= CZ_MAP_BOTTOM-28) ||
            (x+w+12 >= 240 && y < CZ_MAP_TOP+34) || (x < 145 && y < CZ_MAP_TOP+24)) continue;
        if (crosses_route(x+4+w/2, y, w/2+10)) continue;
        cz_gfx_round_rect(x-2, y-5, w+13, 11, 4, CZ_WHITE, true);
        cz_gfx_circle(x+3, y, 3, CZ_RGB(31,129,109), true);
        cz_gfx_text(x+9, y-4, places[i].name, &cz_font_6x8, CZ_RGB(39,73,78), CZ_WHITE);
    }
}

void cz_map_basemap(void)
{
    lots(cz_map_view);
    parks(cz_map_view);
    river();
    avenues(cz_map_view);
    landmarks(cz_map_view);
}
