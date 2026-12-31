// Home screen art, drawn at integer pixel coordinates with no resampling.
#pragma once

static const u8 pixel_letters[26][7] = {
    {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30}, {14,17,16,16,16,17,14},
    {30,17,17,17,17,17,30}, {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16},
    {14,17,16,19,17,17,14}, {17,17,17,31,17,17,17}, {14,4,4,4,4,4,14},
    {7,2,2,2,18,18,12}, {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17}, {17,25,21,19,17,17,17}, {14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16}, {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30}, {31,4,4,4,4,4,4}, {17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4}, {17,17,17,21,21,27,17}, {17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4}, {31,1,2,4,8,16,31},
};
static const u8 pixel_digits[10][7] = {
    {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31},
    {30,1,1,14,1,1,30}, {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30},
    {14,16,16,30,17,17,14}, {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14},
    {14,17,17,15,1,1,14},
};
static const u8 *pixel_glyph(char c, bool mixed)
{
    static const u8 blank[7] = {0};
    static const u8 dot[7] = {0,0,0,0,0,4,4}, colon[7] = {0,4,4,0,4,4,0};
    static const u8 dash[7] = {0,0,0,31,0,0,0}, slash[7] = {1,1,2,4,8,16,16};
    static const u8 excl[7] = {4,4,4,4,4,0,4}, question[7] = {14,17,1,2,4,0,4};
    static const u8 little_p[7] = {0,30,17,17,30,16,16}, little_e[7] = {0,0,14,17,31,16,14};
    static const u8 little_n[7] = {0,0,30,17,17,17,17}, little_i[7] = {4,0,12,4,4,4,14};
    if (mixed) {
        if (c == 'p') return little_p;
        if (c == 'e') return little_e;
        if (c == 'n') return little_n;
        if (c == 'i') return little_i;
    }
    if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    if (c >= 'A' && c <= 'Z') return pixel_letters[c - 'A'];
    if (c >= '0' && c <= '9') return pixel_digits[c - '0'];
    switch (c) {
        case '.': return dot;
        case ':': return colon;
        case '-': return dash;
        case '/': return slash;
        case '!': return excl;
        case '?': return question;
        default: return blank;
    }
}
__attribute__((target("arm"), noinline)) static void pixel_rect(u16 *fb, int x, int y, int w, int h, u16 color)
{
    for (int row = y; row < y + h; row++) fill16(fb + row * 256 + x, (u32)w, color);
}
static int pixel_width(const char *s, int scale)
{
    int n = (int)strlen(s);
    return n ? (n * 6 - 1) * scale : 0;
}
static void pixel_text(u16 *fb, int x, int y, const char *s, int scale, u16 color, bool mixed)
{
    for (; *s; s++, x += 6 * scale) {
        if (x < 0 || x + 5 * scale > 256) continue;
        const u8 *glyph = pixel_glyph(*s, mixed);
        for (int row = 0; row < 7; row++)
            for (int col = 0; col < 5; col++)
                if (glyph[row] & (1 << (4 - col)))
                    pixel_rect(fb, x + col * scale, y + row * scale, scale, scale, color);
    }
}
static void pixel_center(u16 *fb, int center, int y, const char *s, int scale, u16 color)
{
    pixel_text(fb, center - pixel_width(s, scale) / 2, y, s, scale, color, false);
}

// These silhouettes use a 16x16 logical grid. No alpha or fractional pixels.
static const u16 pixel_symbols[10][16] = {
    // DS, GBA, SD card, upload, settings, feather, update, Slot-1, activity, vault.
    {0x1ff8,0x3ffc,0x300c,0x300c,0x300c,0x300c,0x3ffc,0x1ff8,0x0ff0,0x3ffc,0x381c,0x2814,0x381c,0x381c,0x3ffc,0x1ff8},
    {0x0000,0x0000,0x3ffc,0x7ffe,0xffff,0xd81f,0x881b,0xd815,0xf81f,0xf81f,0xffff,0x7ffe,0x3ffc,0x0000,0x0000,0x0000},
    {0x1ff0,0x1ff8,0x1ffc,0x1ffe,0x1b6e,0x1b6e,0x1b6e,0x1ffe,0x1ffe,0x1806,0x1806,0x1806,0x1806,0x1806,0x1ffe,0x1ffe},
    {0,0x0180,0x03c0,0x07e0,0x0ff0,0x0180,0x0180,0x0180,0x0180,0,0x2004,0x2004,0x2004,0x3ffc,0,0},
    {0,0x0180,0x3dbc,0x3ffc,0x1ff8,0x0e70,0x7c3e,0x782e,0x782e,0x7c3e,0x0e70,0x1ff8,0x3ffc,0x3dbc,0x0180,0},
    {0x0000,0x000e,0x003e,0x007e,0x00fc,0x01dc,0x03bc,0x0768,0x0ed0,0x1d20,0x3a40,0x7480,0x6900,0x3200,0x4000,0x8000},
    {0,0x0180,0x0180,0x0180,0x0180,0x0180,0x0ff0,0x07e0,0x03c0,0x0180,0x2004,0x2004,0x2004,0x3ffc,0,0},
    {0,0x3ff0,0x3ff8,0x3ffc,0x381c,0x381c,0x381c,0x381c,0x381c,0x3ffc,0x3ffc,0x300c,0x36cc,0x36cc,0x3ffc,0},
    {0,0x2000,0x2000,0x2038,0x2038,0x2038,0x2338,0x2338,0x2338,0x2338,0x3b38,0x3b38,0x3b38,0x3ffc,0,0},
    {0,0x7ffe,0x6006,0x6006,0x6006,0x6186,0x63c6,0x666e,0x666e,0x63c6,0x6186,0x6006,0x6006,0x6006,0x7ffe,0},
};
static void pixel_symbol(u16 *fb, int i, int x, int y, int scale, u16 color)
{
    for (int row = 0; row < 16; row++)
        for (int col = 0; col < 16; col++)
            if (pixel_symbols[i][row] & (1u << (15 - col)))
                pixel_rect(fb, x + col * scale, y + row * scale, scale, scale, color);
}
static u16 pixel_bg(void) { return (DARK || ui_accent) ? pal->bg1 : RGB(28,30,30); }
static u16 pixel_line(void) { return (DARK || ui_accent) ? C_LINE : RGB(20,25,26); }
static u16 pixel_accent(void) { return (DARK || ui_accent) ? C_CYAN : RGB(3,17,21); }
static void pixel_panel(u16 *fb, int x, int y, int w, int h, bool selected)
{
    pixel_rect(fb, x, y, w, h, selected ? C_CYAN : pixel_line());
    pixel_rect(fb, x + 1, y + 1, w - 2, h - 2, selected ? ((DARK || ui_accent) ? C_SEL_TOP : RGB(3,15,20)) : C_CARD);
    pixel_rect(fb, x + 1, y + 1, w - 2, 3, selected ? C_CYAN : pixel_line());
}
static void pixel_home_top(u16 *fb)
{
    u16 background = pixel_bg();
    pixel_rect(fb, 0, 0, 256, 192, background);
    // A subtle native-pixel dot grid frames the wordmark.
    u16 dot = (DARK || ui_accent) ? blend(pixel_bg(), C_LINE, 10) : RGB(25,28,29);
    for (int y = 31; y < 160; y += 8)
        for (int x = 7; x < 256; x += 8) pixel_rect(fb, x, y, 1, 1, dot);
    pixel_panel(fb, 12, 42, 232, 108, false);
    pixel_rect(fb, 13, 43, 230, 3, pixel_accent());
    pixel_symbol(fb, 5, 112, 51, 2, pixel_accent());
    const int scale = 4;
    int start = (256 - pixel_width("OpenDSi", scale)) / 2;
    pixel_text(fb, start, 91, "Open", scale, pixel_accent(), true);
    pixel_text(fb, start + 4 * 6 * scale, 91, "DSi", scale, C_TEXT, true);
    pixel_rect(fb, 100, 130, 56, 2, pixel_line());
    pixel_rect(fb, 116, 130, 24, 2, pixel_accent());
}
static void pixel_home_status(u16 *fb)
{
    net_look(st_net); st_browse = false;
    pixel_rect(fb, 0, 0, 256, 21, C_CARD);
    pixel_rect(fb, 0, 20, 256, 1, pixel_line());
    int level = batt & 15, bars = !(batt & 0x40) ? 4 : level >= 15 ? 4 : level >= 7 ? 3 : level >= 3 ? 2 : 1;
    u16 battery_color = batt & 0x80 ? RGB(8,24,10) : (batt & 0x40) && level <= 1 ? RGB(29,9,6) : pixel_accent();
    pixel_rect(fb, 8, 6, 21, 9, C_TEXT);
    pixel_rect(fb, 9, 7, 19, 7, C_CARD);
    pixel_rect(fb, 29, 8, 2, 5, C_TEXT);
    for (int i = 0; i < bars; i++) pixel_rect(fb, 10 + i * 4, 8, 3, 5, battery_color);
    if (batt & 0x80) pixel_text(fb, 36, 7, "CHARGING", 1, C_SOFT, false);
    pixel_text(fb, 248 - pixel_width(sd_txt, 1), 7, sd_txt, 1, C_SOFT, false);
    pixel_rect(fb, 0, 168, 256, 24, C_CARD);
    pixel_rect(fb, 0, 168, 256, 1, pixel_line());
    if (net_ui_state()) {
        char network[30]; snprintf(network, sizeof(network), "WIFI %.17s", net_ui_text());
        pixel_text(fb, 8, 177, network, 1, C_SOFT, false);
    }
    if (ui_hints) {
        const char *hint = net_dev() ? "Y TOOLS  A OPEN" : "A OPEN";
        pixel_text(fb, 248 - pixel_width(hint, 1), 177, hint, 1, pixel_accent(), false);
    }
}
