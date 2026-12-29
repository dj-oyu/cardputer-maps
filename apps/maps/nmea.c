#include "nmea.h"
#include <string.h>
#include <math.h>

#define UNIT 10000000LL

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

/* Unsigned decimal scaled by UNIT. Bound the integral part before multiplying. */
static bool decimal(const char *s, i64 *out)
{
    i64 n = 0;
    if (!digit(*s)) return false;
    while (digit(*s)) {
        n = n * 10 + (*s++ - '0');
        if (n > 999999) return false;
    }
    n *= UNIT;
    if (*s == '.') {
        if (!digit(*++s)) return false;
        i64 place = UNIT;
        while (digit(*s)) {
            place /= 10;
            n += (*s++ - '0') * place;
        }
    }
    *out = n;
    return !*s;
}

static bool coordinate(const char *s, const char *hem, bool lat, i32 *out)
{
    unsigned width = lat ? 4 : 5;
    for (unsigned i = 0; i < width; ++i)
        if (!digit(s[i])) return false;
    if (digit(s[width]) || !*hem || hem[1]) return false;
    if (*hem != (lat ? 'N' : 'E') && *hem != (lat ? 'S' : 'W')) return false;

    i64 raw;
    if (!decimal(s, &raw)) return false;
    i64 degrees = raw / (100 * UNIT), minutes = raw % (100 * UNIT);
    int limit = lat ? 90 : 180;
    if (minutes >= 60 * UNIT || degrees > limit || (degrees == limit && minutes))
        return false;
    i32 value = (i32)(degrees * UNIT + (minutes + 30) / 60);
    *out = (*hem == 'S' || *hem == 'W') ? -value : value;
    return true;
}

static int hex_digit(char c)
{
    if (digit(c)) return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static bool report(cz_map_gnss_t *g, u64 now_ms)
{
    char *body = g->line + 1;
    char *star = strchr(body, '*');
    if (!star || strlen(star) != 3) return false;
    int hi = hex_digit(star[1]), lo = hex_digit(star[2]);
    unsigned sum = 0;
    for (char *p = body; p < star; ++p) sum ^= (unsigned char)*p;
    if (hi < 0 || lo < 0 || sum != (unsigned)(hi * 16 + lo)) return false;
    *star = 0;

    /* Split in place and preserve empty fields, particularly on no-fix reports. */
    char *f[20] = {body};
    unsigned count = 1;
    for (char *p = body; *p; ++p) {
        if (*p != ',') continue;
        if (count == CZ_ARRAY_SIZE(f)) return false;
        *p = 0;
        f[count++] = p + 1;
    }
    if (strlen(body) != 5 || body[0] < 'A' || body[0] > 'Z' ||
        body[1] < 'A' || body[1] > 'Z') return false;
    bool rmc = !strcmp(body + 2, "RMC");
    if (rmc ? count < 9 : (strcmp(body + 2, "GGA") || count < 11)) return false;
    if ((rmc && !strcmp(f[2], "V")) || (!rmc && *f[6] && !f[6][1] &&
        (*f[6] == '0' || (*f[6] >= '6' && *f[6] <= '8')))) {
        g->valid = false;
        g->speed_dkph = g->course_deg = g->alt_m = 0;
        g->sats = g->quality = g->hdop10 = 0;
        g->course_valid = false;
        return true;
    }

    unsigned i = rmc ? 3 : 2;
    i32 lat, lon;
    if (!coordinate(f[i], f[i + 1], true, &lat) ||
        !coordinate(f[i + 2], f[i + 3], false, &lon)) return false;

    if (rmc) {
        i64 knots = 0, course = 0;
        if (strcmp(f[2], "A") || (*f[7] && !decimal(f[7], &knots)) ||
            (*f[8] && !decimal(f[8], &course)) || course > 360 * UNIT) return false;
        g->rmc_ms = now_ms;
        g->course_valid = *f[8] != 0;
        g->speed_dkph = (i32)((knots * 1852 + 50 * UNIT) / (100 * UNIT));
        g->course_deg = (i32)((course + UNIT / 2) / UNIT) % 360;
    } else {
        if (*f[6] < '1' || *f[6] > '8' || f[6][1]) return false;
        unsigned sats = 0;
        for (char *p = f[7]; *p; ++p) {
            if (!digit(*p)) return false;
            sats = sats * 10 + (*p - '0');
            if (sats > 99) return false;
        }
        bool neg = *f[9] == '-';
        i64 alt = 0;
        if (*f[9] && (strcmp(f[10], "M") || !decimal(f[9] + neg, &alt))) return false;
        i64 hdop = 0;
        if (*f[8] && (!decimal(f[8], &hdop) || hdop > 999 * UNIT)) return false;
        g->quality = *f[6] - '0';
        g->hdop10 = (unsigned)((hdop + UNIT / 20) / (UNIT / 10));
        g->gga_ms = now_ms;
        g->alt_m = (neg ? -1 : 1) * (i32)((alt + UNIT / 2) / UNIT);
        g->sats = sats;
    }
    g->lat_e7 = lat;
    g->lon_e7 = lon;
    g->last_ms = now_ms;
    g->valid = true;
    return true;
}

bool cz_map_feed(cz_map_gnss_t *g, char byte, u64 now_ms)
{
    if (byte == '$') {
        g->len = 0;
    } else if (!g->len) {
        return false;
    } else if (byte == '\r' || byte == '\n') {
        g->line[g->len] = 0;
        g->len = 0;
        return report(g, now_ms);
    } else if (byte < ' ' || byte > '~' || g->len >= sizeof(g->line) - 1) {
        g->len = 0;
        return false;
    }
    g->line[g->len++] = byte;
    return false;
}

bool cz_map_fresh(const cz_map_gnss_t *g, u64 now_ms)
{
    return g->valid && now_ms >= g->last_ms && now_ms - g->last_ms < 3000;
}

/* The original station previews use the coefficients in tools/maps/osm.py. */
const cz_map_grid_t cap_tokyo_grid =
    {356812000, 1397640000, 0, -723, 814, -577, 643, 90400, 110940};
const cz_map_grid_t cap_sapporo_grid =
    {430686000, 1413509000, 0, -806, 741, -732, 599, 81460, 110940};
const cz_map_grid_t cap_station_grid =
    {356812000, 1397640000, 9, -700, 3100, -530, 530, 0, 0};

static const double rad = 0.017453292519943295;
static const double eccentricity2 = 0.0066943800229;

static double arc(double p)
{
    const double e = eccentricity2;
    return 6378137 * ((1-e/4-3*e*e/64-5*e*e*e/256)*p
                      -(3*e/8+3*e*e/32+45*e*e*e/1024)*sin(2*p)
                      +(15*e*e/256+45*e*e*e/1024)*sin(4*p)
                      -35*e*e*e/3072*sin(6*p));
}

/* Match the Zone IX series and eighth-metre grid in pack_tokyo.proj. */
static void zone9(double lat, double lon, double *east, double *north)
{
    double p = lat*rad, s = sin(p), co = cos(p), tangent = s/co;
    double n = 6378137/sqrt(1-eccentricity2*s*s);
    double t = tangent*tangent, c = eccentricity2/(1-eccentricity2)*co*co;
    double d = (lon-(139+50.0/60))*rad*co, dd = d*d;
    *east = round(8*.9999*n*(d+(1-t+c)*d*dd/6));
    *north = round(8*.9999*(arc(p)-arc(36*rad)+n*tangent*(dd/2+(5-t+9*c+4*c*c)*dd*dd/24)));
}

bool cz_map_grid_project(const cz_map_grid_t *grid, i32 lat_e7, i32 lon_e7,
                         cz_map_point_t *out)
{
    if (!grid || grid->lat_e7 < -850000000 || grid->lat_e7 > 850000000 ||
        grid->lon_e7 < -1800000000 || grid->lon_e7 > 1800000000 ||
        lat_e7 < -900000000 || lat_e7 > 900000000 ||
        lon_e7 < -1800000000 || lon_e7 > 1800000000) return false;
    double lat0 = grid->lat_e7 / 1e7, lon0 = grid->lon_e7 / 1e7;
    double lat = lat_e7 / 1e7, lon = lon_e7 / 1e7;
    double x, y;
    if (grid->zone == 9) {
        if (fabs(lat-lat0) > 1 || fabs(lon-lon0) > 3) return false;
        double ox, oy;
        zone9(lat0, lon0, &ox, &oy);
        zone9(lat, lon, &x, &y);
        x = round((x-ox)/8);
        y = round((y-oy)/8);
    } else if (grid->zone == 0) {
        if (grid->dx < 0 || grid->dy < 0) return false;
        double delta = lon-lon0;
        if (delta > 180) delta -= 360;
        if (delta < -180) delta += 360;
        x = round(delta*(grid->dx ? grid->dx : 111320*cos(lat0*rad)));
        y = round((lat-lat0)*(grid->dy ? grid->dy : 110940));
    } else return false;
    if (fabs(x) > 20000 || fabs(y) > 20000) return false;
    if ((grid->west || grid->east || grid->south || grid->north) &&
        (x < grid->west || x > grid->east || y < grid->south || y > grid->north))
        return false;
    if (out) *out = (cz_map_point_t){(int)x, (int)y};
    return true;
}
