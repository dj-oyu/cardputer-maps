#pragma once
#include <cz/types.h>

bool cz_map_tiles_open(void);
void cz_map_tiles_close(void);
/* Inclusive metre bounds. The pointer is valid only during visit().
 * On a false return, repaint with the unindexed layer. */
bool cz_map_tiles_draw(int west, int south, int east, int north,
                       void (*visit)(const u8 *record));
