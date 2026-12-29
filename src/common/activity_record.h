#pragma once
#include <stdint.h>
#define ACTIVITY_MAGIC 0x31544341u /* ACT1 */
// The legacy Slot-1 launcher requires path == "slot1". Keep the game code
// in the last eight reserved bytes, after the NUL-terminated reboot path.
#define ACT_SLOT_TAG_OFFSET 92
#define ACT_SLOT_TAG "CID1"
enum { ACT_GBA = 1, ACT_NDS = 2, ACT_SLOT = 3, ACT_EXTERNAL = 4 };
enum { ACT_PENDING = 0, ACT_MEASURED = 1, ACT_CHECKPOINT = 2, ACT_CONFIRMED = 3 };
typedef struct {
    uint32_t magic, id, started, seconds, kind, state, seconds_check;
    char path[256], title[128];
    uint8_t reserved[100];
} activity_record_t;
_Static_assert(sizeof(activity_record_t) == 512, "Activity record must fit one SD sector");
