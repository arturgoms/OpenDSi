#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "rom_icon.h"

bool slot1_present(void);
bool slot1_banner(uint16_t *pixels, char *title);
