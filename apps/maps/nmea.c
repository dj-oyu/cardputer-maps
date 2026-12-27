#include "nmea.h"
#include <string.h>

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
    if ((rmc && !strcmp(f[2], "V")) || (!rmc && !strcmp(f[6], "0"))) {
        g->valid = false;
        g->speed_dkph = g->course_deg = g->alt_m = 0;
        g->sats = 0;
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
