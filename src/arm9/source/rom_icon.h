// Read the icon and localized title lines from an NDS/DSi ROM banner.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define ROM_ICON_SIZE 32
#define ROM_TITLE_SIZE 129

// The UI font contains printable ASCII. Preserve its punctuation and line breaks,
// using simple equivalents for Western European characters in localized banners.
static inline char rom_title_char(uint16_t c)
{
    if (c >= 32 && c <= 126) return (char)c;
    if (c == '\n' || c == '\r') return '\n';
    if (c == 0xa0 || c == '\t') return ' ';
    if (c == 0x2018 || c == 0x2019) return '\'';
    if (c == 0x201c || c == 0x201d) return '"';
    if (c == 0x2013 || c == 0x2014) return '-';
    if (c == 0x2022 || c == 0xb7) return '.';
    if (c >= 0xc0 && c <= 0xff) {
        static const char latin[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
        return latin[c - 0xc0];
    }
    return 0;
}

static inline bool rom_title_decode(const uint8_t *data, unsigned count, char *title)
{
    unsigned n = 0;
    bool words = false;
    for (unsigned i = 0; i < count; i++) {
        uint16_t code = (uint16_t)(data[i * 2] | (unsigned)data[i * 2 + 1] << 8);
        if (!code) break;
        // Trademark and copyright signs are optional in the ASCII font.
        if (code == 0x2122 || code == 0xae || code == 0xa9) continue;
        char c = rom_title_char(code);
        if (!c) { title[0] = 0; return false; }
        if (c == '\n') {
            while (n && title[n - 1] == ' ') n--;
            if (!n || title[n - 1] == '\n') continue;
        } else if (c == ' ' && (!n || title[n - 1] == '\n')) continue;
        if (c != ' ' && c != '\n') words = true;
        title[n++] = c;
    }
    while (n && (title[n - 1] == ' ' || title[n - 1] == '\n')) n--;
    title[n] = 0;
    return words;
}

static inline bool rom_banner_decode(const uint8_t *banner, size_t length, uint16_t pixels[1024], char title[ROM_TITLE_SIZE])
{
    title[0] = 0;
    if (length < 0x240) return false;

    unsigned version = banner[0] | (unsigned)banner[1] << 8;
    if (version != 1 && version != 2 && version != 3 && version != 0x103) return false;

    // Language blocks begin at 0x240, each with 128 UTF-16LE characters.
    // English first, with Western-language alternatives if it is missing.
    static const unsigned languages[] = { 1, 2, 3, 4, 5, 0 };
    for (unsigned i = 0; i < sizeof(languages) / sizeof(languages[0]); i++) {
        unsigned start = 0x240 + languages[i] * 0x100;
        if (length >= start + 0x100 && rom_title_decode(banner + start, 128, title)) break;
        title[0] = 0;
    }

    // If the UI cannot display the title's script, retain a readable final line
    // (typically the publisher) and let the browser use the filename as title.
    if (!title[0] && length >= 0x440) {
        const uint8_t *english = banner + 0x340;
        unsigned last = 0, end = 0;
        for (; end < 128; end++) {
            uint16_t c = (uint16_t)(english[end * 2] | (unsigned)english[end * 2 + 1] << 8);
            if (!c) break;
            if (c == '\n' || c == '\r') last = end + 1;
        }
        if (last && last < end && rom_title_decode(english + last * 2, end - last, title + 1))
            title[0] = '\n';
        else title[0] = 0;
    }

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

static inline bool rom_banner_read(const char *path, uint16_t pixels[1024], char title[ROM_TITLE_SIZE])
{
    title[0] = 0;
    FILE *file = fopen(path, "rb");
    if (!file) return false;

    uint8_t offset[4], banner[0x840];
    size_t length = 0;
    bool ok = fseek(file, 0x68, SEEK_SET) == 0 &&
              fread(offset, 1, sizeof(offset), file) == sizeof(offset);
    if (ok) {
        uint32_t pos = (uint32_t)offset[0] | (uint32_t)offset[1] << 8 |
                       (uint32_t)offset[2] << 16 | (uint32_t)offset[3] << 24;
        ok = pos >= 0x200 && pos <= 0x7fffffffu - sizeof(banner) &&
             fseek(file, (long)pos, SEEK_SET) == 0;
        if (ok) length = fread(banner, 1, sizeof(banner), file);
    }
    fclose(file);
    return ok && rom_banner_decode(banner, length, pixels, title);
}
