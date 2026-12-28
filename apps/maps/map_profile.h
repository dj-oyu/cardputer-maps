#pragma once
#include <cz/types.h>

#if defined(CZ_MAP_BENCH) && defined(CZ_V3D_STALL_BENCH)
#include <cz/kernel.h>
enum { MP_ROAD, MP_TOWER, MP_SUBMIT, MP_BLIT, MP_YIELD, MP_LABEL, MP_CITY, MP_COUNT };
typedef struct {
    u32 us[MP_COUNT], bin, render, batches, copy_us;
    u16 *scratch;
} map_profile_t;
extern map_profile_t *map_profile;
extern bool map_profile_busy;
#define MP_START(name) u64 name = map_profile ? cz_time_us() : 0
#define MP_END(name, field) do { if (map_profile) map_profile->us[field] += cz_time_us() - (name); } while (0)
void map_profile_submit(u64 start);
const u16 *map_profile_source(const u16 *pixels);
void map_profile_reset(void);
void map_profile_draw(bool boxes, unsigned k);
#else
#define MP_START(name) ((void)0)
#define MP_END(name, field) ((void)0)
#define map_profile_submit(start) ((void)0)
#define map_profile_source(pixels) (pixels)
#endif
