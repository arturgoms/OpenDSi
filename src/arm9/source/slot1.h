#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "rom_icon.h"

bool slot1_present(void);
typedef struct { char gamecode[5], header_title[13]; } slot1_info_t;
bool slot1_banner(uint16_t *pixels, char *title, slot1_info_t *info);
