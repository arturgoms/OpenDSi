#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "rom_icon.h"

bool slot1_present(void);
typedef struct { char gamecode[5], header_title[13]; } slot1_info_t;
bool slot1_banner(uint16_t *pixels, char *title, slot1_info_t *info);
// Reads only: no EEPROM write/erase commands. Saves a new, verified 512 KiB file.
bool slot1_backup_heartgold(const char *expected, char *path, unsigned path_n,
                           char *error, unsigned error_n,
                           bool (*tick)(unsigned done, unsigned total));
