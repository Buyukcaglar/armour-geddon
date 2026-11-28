/* Memory ARMOUR sets up differently for its two graphics modes (mode_map.c, generated
 * by tools/mode_map.py) */
#ifndef AG_MODE_MAP_H
#define AG_MODE_MAP_H

#include <stdint.h>

typedef struct { uint32_t lo, len; } ModeRange;     /* linear address, bytes */
extern const ModeRange mode_map[];
extern const unsigned mode_map_count;

#endif
