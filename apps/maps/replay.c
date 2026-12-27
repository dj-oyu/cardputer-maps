#include "replay.h"
#include "atlas.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { METRES_PER_DEGREE = 111320 };

void cz_map_project(i32 lat_e7, i32 lon_e7, int *east, int *north)
{
    if (cz_map_tokyo()) {
        *east = (int)round((lon_e7 - 1397640000.0) * (90400 / 1e7));
        *north = (int)round((lat_e7 - 356812000.0) * (110940 / 1e7));
        return;
    }
    *east = (int)round(lon_e7 * (METRES_PER_DEGREE / 1e7));
    *north = (int)round(lat_e7 * (METRES_PER_DEGREE / 1e7));
}

/* Round each leg to whole seconds so every turn gets its own fix. */
static unsigned leg_seconds(double distance)
{
    unsigned seconds = (unsigned)round(distance / (cz_map_tokyo() ? 1.5 : 8.0));
    if (distance > 0 && !seconds) return 1;
    return seconds;
}

static double leg_length(double dx, double dy)
{
    return sqrt(dx * dx + dy * dy);
}

static cz_map_point_t trip[512];
static unsigned trip_count, trip_seconds;
static unsigned at[512];

void cz_map_trip_clear(void) { trip_count=0; }
bool cz_map_trip_active(void) { return trip_count!=0; }

bool cz_map_trip(const cz_map_point_t *path, int count, unsigned limit)
{
    if (!cz_map_tokyo() || !path || count<2 || count>(int)CZ_ARRAY_SIZE(trip)) return false;
    unsigned duration=0;
    for (int i=0; i<count; ++i) {
        if (path[i].east < -700 || path[i].east > 700 ||
            path[i].north < -530 || path[i].north > 530) return false;
        if (i) duration+=leg_seconds(leg_length(path[i].east-path[i-1].east,
                                                path[i].north-path[i-1].north));
    }
    if (!duration || duration>=limit) return false;
    memcpy(trip,path,count*sizeof(*trip));
    trip_count=count;
    trip_seconds=duration;
    at[0]=0;
    for (int i=1; i<count; ++i)
        at[i]=at[i-1]+leg_seconds(leg_length(trip[i].east-trip[i-1].east,
                                              trip[i].north-trip[i-1].north));
    return true;
}

int cz_map_remaining(unsigned second, cz_map_point_t fix, cz_map_point_t *path,
                     unsigned cap, int *metres)
{
    if (!trip_count || !path || !metres || cap<trip_count) return 0;
    unsigned i=1, n=1;
    while (i<trip_count && at[i]<=second) ++i;
    path[0]=fix;
    double total=0;
    for (; i<trip_count; ++i) {
        double d=leg_length(trip[i].east-path[n-1].east,trip[i].north-path[n-1].north);
        if (d>0) {
            total+=d;
            path[n++]=trip[i];
        }
    }
    *metres=(int)round(total);
    return (int)n;
}

unsigned cz_map_duration(void)
{
    if (trip_count) return trip_seconds;
    unsigned duration = 0;
    for (unsigned i = 1; i < cz_map_route_count; i++) {
        cz_map_point_t a = cz_map_route[i - 1], b = cz_map_route[i];
        duration += leg_seconds(leg_length(b.east - a.east, b.north - a.north));
    }
    return duration;
}

static int sentence(char *out, size_t cap, const char *fmt, ...)
{
    if (cap < 7) return -CZ_ENOSPC;
    out[0] = '$';
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(out + 1, cap - 1, fmt, args);
    va_end(args);
    if (n < 0 || (size_t)n + 7 > cap) return -CZ_ENOSPC;
    unsigned checksum = 0;
    for (int i = 1; i <= n; i++) checksum ^= (u8)out[i];
    snprintf(out + n + 1, 6, "*%02X\r\n", checksum);
    return n + 6;
}

/* Pack degree and minute fields with five fractional minute digits. */
static unsigned coordinate(double degrees)
{
    unsigned minutes = (unsigned)round(fabs(degrees) * 6000000);
    return minutes / 6000000 * 10000000 + minutes % 6000000;
}

int cz_map_replay(unsigned second, char *out, size_t cap)
{
    if (!out || !cz_map_route_count) return -CZ_EINVAL;
    const cz_map_point_t *route=trip_count ? trip : cz_map_route;
    unsigned count=trip_count ? trip_count : cz_map_route_count;
    cz_map_point_t end = route[count - 1];
    double east = end.east, north = end.north;
    unsigned elapsed = 0, knots100 = 0, course = 0;
    for (unsigned i = 1; i < count; i++) {
        cz_map_point_t a = route[i - 1], b = route[i];
        double dx = b.east - a.east, dy = b.north - a.north;
        double distance = leg_length(dx, dy);
        unsigned seconds = leg_seconds(distance);
        if (second < elapsed + seconds) {
            double t = (double)(second - elapsed) / seconds;
            east = a.east + t * dx;
            north = a.north + t * dy;
            knots100 = (unsigned)round(distance / seconds * 360000 / 1852);
            course = (unsigned)round(360 + atan2(dx, dy) * (180 / 3.141592653589793)) % 360;
            elapsed = second;
            break;
        }
        elapsed += seconds;
    }
    unsigned utc = (12 + elapsed / 3600) % 24 * 10000 + elapsed / 60 % 60 * 100 + elapsed % 60;
    double latitude = cz_map_tokyo() ? 35.6812 + north/110940 : north/METRES_PER_DEGREE;
    double longitude = cz_map_tokyo() ? 139.764 + east/90400 : east/METRES_PER_DEGREE;
    unsigned lat = coordinate(latitude), lon = coordinate(longitude);
    char pos[40];
    snprintf(pos, sizeof(pos), "%04u.%05u,%c,%05u.%05u,%c",
             lat / 100000, lat % 100000, latitude < 0 ? 'S' : 'N',
             lon / 100000, lon % 100000, longitude < 0 ? 'W' : 'E');
    int n = sentence(out, cap, "GNRMC,%06u,A,%s,%u.%02u,%u.0,010126,,,A",
                     utc, pos, knots100 / 100, knots100 % 100, course);
    if (n < 0) return n;
    int m = sentence(out + n, cap - n, "GNGGA,%06u,%s,1,09,0.9,22.0,M,0.0,M,,", utc, pos);
    return m < 0 ? m : n + m;
}
