#pragma once
#ifdef CZ_MAP_SD_TRIAL
#include "atlas.h"

/* One consumer per session. Poll on an existing map tick. A failed poll
 * leaves the caller's point unchanged, including for out-of-area fixes. */
bool cap_gnss_open(void);
void cap_gnss_close(void);
bool cap_gnss_poll(cz_map_point_t *point);
enum { CAP_OFF, CAP_NO_FIX, CAP_OUTSIDE, CAP_INSIDE };
/* bytes, valid checksums, RMC, GGA, positive reports, dropped lines,
 * current CAP_* status, power restoration failure */
void cap_gnss_stats(unsigned v[8]);
bool cap_power_error(void);
bool cap_has_fix(void);
void cap_stats(unsigned v[6]);

/* IRQ hook for the trial kernel. */
void cz_map_cap_rx_byte(u8 byte);
#endif
