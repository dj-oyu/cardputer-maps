#pragma once
#include "nmea.h"

/* One consumer per session. Poll on an existing map tick. A failed poll
 * leaves the caller's point unchanged, including for out-of-area fixes. */
/* Configured extension output, not a voltage measurement. */
enum { CAP_EXT_UNKNOWN, CAP_EXT_OFF, CAP_EXT_ON };
int cap_ext_state(void);
bool cap_ext_disable(void);
bool cap_gnss_open(void);
void cap_gnss_close(void);
bool cap_gnss_poll(cz_map_point_t *point);
enum { CAP_OFF, CAP_NO_FIX, CAP_OUTSIDE, CAP_INSIDE, CAP_NO_DEVICE, CAP_LOST };
/* Read on a one-second tick. Only CAP_INSIDE changes point. CAP_OUTSIDE
 * also supplies a fresh geographic fix for coverage selection. End the
 * session on CAP_NO_DEVICE to release the extension rail. */
unsigned cap_gnss_read(cz_map_gnss_t *fix, cz_map_point_t *point, const cz_map_grid_t *grid);
/* bytes, valid checksums, RMC, GGA, positive reports, dropped lines,
 * current CAP_* status, power restoration failure */
void cap_gnss_stats(unsigned v[8]);
bool cap_power_error(void);
bool cap_has_fix(void);
void cap_stats(unsigned v[6]);

/* IRQ hook for the kernel. */
void cz_map_cap_rx_byte(u8 byte);
