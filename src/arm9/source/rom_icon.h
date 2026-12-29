// Read the static 32x32 icon from an NDS/DSi ROM banner.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define ROM_ICON_SIZE 32

static inline bool rom_icon_read(const char *path, uint16_t pixels[1024])
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;

    uint8_t offset[4], banner[0x240];
    bool ok = fseek(file, 0x68, SEEK_SET) == 0 &&
              fread(offset, 1, sizeof(offset), file) == sizeof(offset);
    if (ok) {
        uint32_t pos = (uint32_t)offset[0] | (uint32_t)offset[1] << 8 |
                       (uint32_t)offset[2] << 16 | (uint32_t)offset[3] << 24;
        ok = pos >= 0x200 && pos <= 0x7fffffffu - sizeof(banner) &&
             fseek(file, (long)pos, SEEK_SET) == 0 &&
             fread(banner, 1, sizeof(banner), file) == sizeof(banner);
    }
    fclose(file);
    if (!ok) return false;

    unsigned version = banner[0] | (unsigned)banner[1] << 8;
    if (version != 1 && version != 2 && version != 3 && version != 0x103) return false;

    // 4-bit indexed pixels, stored in sixteen 8x8 tiles. Index 0 is transparent.
    for (unsigned y = 0; y < ROM_ICON_SIZE; y++) {
        for (unsigned x = 0; x < ROM_ICON_SIZE; x++) {
            unsigned tile = (y / 8) * 4 + x / 8;
            unsigned byte = 0x20 + tile * 32 + (y % 8) * 4 + (x % 8) / 2;
            unsigned index = (banner[byte] >> ((x & 1) * 4)) & 15;
            unsigned palette = 0x220 + index * 2;
            pixels[y * ROM_ICON_SIZE + x] = index ?
                (uint16_t)(0x8000 | banner[palette] | (unsigned)banner[palette + 1] << 8) : 0;
        }
    }
    return true;
}
