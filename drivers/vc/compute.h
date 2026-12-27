/* Private VC driver interface. Only trusted, built-in jobs may use it.
 * Control and all buffers must remain allocated on uncertain completion. */
#pragma once
#include <cz/types.h>
int cz_vc_launch_one(const u32 *control);
