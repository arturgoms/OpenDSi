// OpenDSi UI: white, airy, cyan accents (logo colors), a light Frutiger Aero touch.
// Home: logo (animates in once at boot, with its jingle), corners (battery, SD use, Wi-Fi, button hints); bottom: NDS / GBA / SD card
// and Settings. Browser: star tab (3 recent games, then favorites) and A-Z tabs (L / R), sorted icon grid. Settings, first setup: ui_setup.h.
// One rule on every screen: white = normal, solid cyan with white content = selected.
// 60 fps: each item has two looks in RAM (bot_buf: normal, sel_buf: selected). A key press only mixes the two boxes that change, straight
// into VRAM in the same VBlank; larger parts are drawn in RAM and copied in the next VBlank (bottom first, then top). ui_stat counts missed frames.
#include <nds.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include "update.h"
#include "../../updater/upd.h"
#include "ui.h"
#include <time.h>
#include <unistd.h>
#include "ui_gfx.h"
#include "rom_icon.h"
#include "slot1.h"
#include "activity.h"
#include "activity_view.h"
#include "pkvault.h"
#include "save_profiles.h"
#include "net.h"
#include "crash.h"
#include "telemetry.h"
#include "clock.h"
#include "../../common/openui_version.h"

#define RGB(r, g, b) ((u16)((r) | ((g) << 5) | ((b) << 10) | 0x8000))
// The colors: light and dark (Settings, Dark mode). C_WHITE: text and icons on cyan. C_CARD: the area of a card, a list or a panel.
typedef struct { u16 text, soft, gray, cyan, glow, card, line, pale, shade, ver, gba, bg0, bg1, bub, wave; } pal_t;
static const pal_t pals[2] = {
    { RGB(7, 7, 8), RGB(13, 15, 17), RGB(20, 22, 24), RGB(6, 22, 27), RGB(16, 27, 31), RGB(31, 31, 31), RGB(24, 28, 30), RGB(27, 30, 31), RGB(20, 25, 28), RGB(19, 22, 24), RGB(9, 17, 25),
      RGB(31, 31, 31), RGB(28, 30, 31), RGB(20, 28, 31), RGB(18, 27, 31) },       // logo charcoal #3C3C3C, logo cyan #33B1D8
    { RGB(30, 30, 30), RGB(24, 24, 24), RGB(18, 18, 18), RGB(22, 22, 22), RGB(27, 27, 27), RGB(3, 3, 3), RGB(7, 7, 7), RGB(5, 5, 5), RGB(0, 0, 0), RGB(18, 18, 18), RGB(20, 20, 20),
      RGB(1, 1, 1), RGB(0, 0, 0), RGB(2, 2, 2), RGB(1, 1, 1) },              // matte black
};
static pal_t active_palette;
static const pal_t *pal = &pals[0];
static bool dark_palette;
int ui_accent;
typedef struct { const char *name, *model; u16 shell, light, dark; } accent_t;
// Shell swatches approximate the original retail hardware; UI shades are tuned for contrast.
static const accent_t accents[UI_ACCENT_COUNT] = {
    { "Default",       "",       0,                 0,                0 },
    { "Matte Black",   "DSi",    RGB(4,4,4),        RGB(9,9,9),       RGB(20,20,20) },
    { "Matte White",   "DSi",    RGB(30,30,30),     RGB(13,13,13),    RGB(30,30,30) },
    { "Light Blue",    "DSi",    RGB(4,23,28),      RGB(1,13,18),     RGB(7,24,29) },
    { "Metallic Blue", "DSi",    RGB(6,11,20),      RGB(5,10,19),     RGB(13,19,30) },
    { "Red",           "DSi",    RGB(26,3,5),       RGB(21,3,5),      RGB(31,12,12) },
    { "Pink",          "DSi",    RGB(29,14,22),     RGB(21,6,14),     RGB(31,17,25) },
    { "Lime Green",    "DSi",    RGB(22,28,5),      RGB(10,14,1),     RGB(24,29,8) },
    { "Dark Brown",    "DSi XL", RGB(8,5,4),        RGB(15,8,4),      RGB(27,18,10) },
    { "Wine Red",      "DSi XL", RGB(12,3,7),       RGB(15,4,8),      RGB(26,11,16) },
    { "Natural White", "DSi XL", RGB(30,29,26),     RGB(14,12,9),     RGB(31,29,24) },
    { "Yellow",        "DSi XL", RGB(31,26,3),      RGB(15,10,1),     RGB(31,27,7) },
    { "Green",         "DSi XL", RGB(5,24,10),      RGB(2,14,6),      RGB(10,28,14) },
    { "Midnight Blue", "DSi XL", RGB(5,10,23),      RGB(4,7,14),      RGB(12,16,26) },
    { "Metallic Rose", "DSi XL", RGB(26,17,20),     RGB(18,9,12),     RGB(29,21,23) },
};
static u16 select_border, select_top, select_bottom, select_ink, accent_ink;
#define DARK dark_palette
#define C_TEXT  pal->text
#define C_SOFT  pal->soft
#define C_GRAY  pal->gray
#define C_CYAN  pal->cyan
#define C_GLOW  pal->glow
#define C_CARD  pal->card
#define C_LINE  pal->line
#define C_PALE  pal->pale
#define C_WHITE RGB(31, 31, 31)
#define C_SEL_BORDER select_border
#define C_SEL_TOP select_top
#define C_SEL_BOTTOM select_bottom
#define C_SEL_INK select_ink
#define C_ACCENT_INK accent_ink

bool (*ui_poll_hook)(void);
bool ui_grid; // Opt-in game browser view.
static u16 bg_top[256 * 192], bg_bot[256 * 192], bot_buf[256 * 192];
static int page, bg3_top, bg3_bot;
static u16 *sel_buf, *top_buf, *home_top;   // 96 KB each, only while the UI runs (ui_close: a game gets the memory)
static bool ui_own;                          // from the heap

// ------------------------------------------------------------ drawing ----
// x / 31 without a divide (the ARM9 has none): exact for x = 0..961 (31 * 31).
#define AINL static inline __attribute__((always_inline))
AINL u32 d31(u32 x) { return (x * 1058) >> 15; }
AINL u16 blend(u16 d, u16 s, u32 a)   // a 0..31
{
    if (a >= 31) return s;
    if (!a) return d;
    u32 ia = 31 - a;
    u32 r = d31((s & 31) * a + (d & 31) * ia);
    u32 g = d31(((s >> 5) & 31) * a + ((d >> 5) & 31) * ia);
    u32 b = d31(((s >> 10) & 31) * a + ((d >> 10) & 31) * ia);
    return (u16)(r | g << 5 | b << 10 | 0x8000);
}

__attribute__((noinline, section(".latez"))) static void palette_apply(bool dark)
{
    dark_palette = dark;
    active_palette = pals[dark];
    pal = &active_palette;
    select_border = dark ? RGB(15,15,15) : RGB(4,19,24);
    select_top = dark ? RGB(8,8,8) : RGB(9,24,29);
    select_bottom = dark ? RGB(5,5,5) : RGB(5,20,26);
    select_ink = dark ? RGB(2,2,2) : RGB(4,18,23);
    accent_ink = dark ? RGB(0,0,0) : C_WHITE;
    if (!ui_accent) return;

    const accent_t *a = &accents[ui_accent];
    const u16 black = RGB(0,0,0), white = C_WHITE;
    u16 color = dark ? a->dark : a->light;
    active_palette.cyan = color;
    active_palette.glow = dark ? blend(color, white, 8) : blend(color, white, 12);
    select_ink = blend(black, a->light, 14);
    select_border = dark ? blend(black, color, 23) : blend(black, color, 26);
    select_top = dark ? blend(black, color, 15) : color;
    select_bottom = blend(black, select_top, 23);
    if (dark) {
        active_palette.card = blend(RGB(3,3,3), color, 6);
        active_palette.line = blend(RGB(5,5,5), color, 11);
        active_palette.pale = blend(RGB(3,3,3), color, 9);
        active_palette.bg0 = RGB(3,3,3);
        active_palette.bg1 = RGB(1,1,1);
        active_palette.bub = blend(black, color, 6);
        active_palette.wave = blend(black, color, 5);
        active_palette.text = RGB(30,30,30);
        active_palette.soft = RGB(24,24,24);
        active_palette.gray = RGB(17,17,17);
        active_palette.ver = RGB(18,18,18);
        active_palette.gba = color;
        accent_ink = black;
    } else {
        active_palette.line = blend(white, color, 9);
        active_palette.pale = blend(white, color, 4);
        active_palette.shade = blend(white, color, 13);
        active_palette.bg0 = white;
        active_palette.bg1 = blend(white, color, 5);
        active_palette.bub = blend(white, color, 10);
        active_palette.wave = blend(white, color, 12);
        active_palette.gba = color;
        active_palette.text = RGB(7,7,7);
        active_palette.soft = RGB(12,12,12);
        active_palette.gray = RGB(15,15,15);
        active_palette.ver = RGB(15,15,15);
    }
}
static u16 accent_swatch(int i) { return i ? accents[i].shell : pals[DARK].cyan; }

// Image with a vertical offset and an alpha per column (dy / ca: NULL = 0 / 31).
static u16 logo_ink(const ui_img_t *im)
{
    if (!DARK && !ui_accent) return 0;
    if (im == &ui_logo_dsi || im == &ui_logo_spark) return DARK ? C_TEXT : 0;
    if (im == &ui_logo_open) return C_CYAN;
    if (im == &ui_logo_feather) return C_GLOW;
    return 0;
}
__attribute__((target("arm"))) static void draw_img_c(u16 *fb, const ui_img_t *im, int x0, int y0, u32 ga, const s8 *dy, const u8 *ca)
{
    if (!ga) return;
    const u16 ink = logo_ink(im);
    for (int x = 0; x < im->w; x++) {
        int xx = x0 + x;
        u32 a0 = ca ? ga * ca[x] / 31 : ga;
        if ((unsigned)xx >= 256 || !a0) continue;
        int oy = y0 + (dy ? dy[x] : 0);
        for (int y = 0; y < im->h; y++) {
            int yy = oy + y; u32 a = im->a[y * im->w + x];
            if ((unsigned)yy < 192 && a) fb[yy * 256 + xx] = blend(fb[yy * 256 + xx], ink ? ink : im->c[y * im->w + x], d31(a * a0));
        }
    }
}
static void draw_img(u16 *fb, const ui_img_t *im, int x0, int y0, u32 ga) { draw_img_c(fb, im, x0, y0, ga, NULL, NULL); }

// One color through a mask (alpha 0..31), clipped. The three color parts are mixed in one multiplication.
__attribute__((target("arm"), optimize("O2"))) static void mask(u16 *fb, const u8 *d, int x, int y, int w, int h, u16 col, u32 ga)
{
    const u32 M = 0x03E07C1F, cs = (col | (u32)col << 16) & M;
    int x0 = x < 0 ? -x : 0, x1 = x + w > 256 ? 256 - x : w;
    for (int j = 0; j < h; j++, d += w) {
        if ((unsigned)(y + j) >= 192) continue;
        u16 *p = fb + (y + j) * 256 + x + x0;
        const u8 *s = d + x0, *e = d + x1;
        for (; s < e; s++, p++) {
            u32 a = *s;
            if (!a) continue;
            if (ga < 31) a = d31(a * ga);
            if (a >= 31) { *p = col; continue; }
            u32 q = (*p | (u32)*p << 16) & M;
            q = (q + (((cs - q) * (a + (a >> 4))) >> 5)) & M;
            *p = (u16)(q | q >> 16 | 0x8000);
        }
    }
}
static void draw_tint(u16 *fb, const ui_img_t *im, int x0, int y0, u16 col, u32 ga) { mask(fb, im->a, x0, y0, im->w, im->h, col, ga); }

static int text_w(const ui_font_t *f, const char *s)
{
    int w = 0;
    for (; *s; s++) if (*s >= 32 && *s < 127) w += f->g[*s - 32].adv;
    return w;
}
// The y that puts the capital letters (H) in the middle of a box (descenders ignored).
static int cap_y(const ui_font_t *f, int box_y, int box_h)
{
    const ui_glyph_t *h = &f->g['H' - 32];
    return box_y + (box_h - h->h + 1) / 2 - h->y;
}

static int draw_text(u16 *fb, const ui_font_t *f, int x, int y, const char *s, u16 col, u32 ga)
{
    for (; *s; s++) {
        if (*s < 32 || *s >= 127) continue;
        const ui_glyph_t *g = &f->g[*s - 32];
        mask(fb, f->d + g->off, x + g->x, y + g->y, g->w, g->h, col, ga);
        x += g->adv;
    }
    return x;
}
// One character, its ink centered in a box (both axes).
static void draw_char_c(u16 *fb, const ui_font_t *f, int bx, int by, int bw, int bh, char c, u16 col, u32 ga)
{
    const ui_glyph_t *g = &f->g[c - 32];
    char s[2] = { c, 0 };
    draw_text(fb, f, bx + (bw - g->w + 1) / 2 - g->x, by + (bh - g->h + 1) / 2 - g->y, s, col, ga);
}
// Text cut to max_w pixels, "..." at the end.
static void fit(const ui_font_t *f, char *s, int max_w)
{
    if (text_w(f, s) <= max_w) return;
    int dots = text_w(f, "...");
    int n = (int)strlen(s);
    while (n > 0) {
        s[--n] = 0;
        if (text_w(f, s) + dots <= max_w) break;
    }
    strcat(s, "...");
}

// Rounded rectangle, 1-pixel antialiased edge. ring > 0: only a border that wide.
__attribute__((target("arm"))) static void rrect(u16 *fb, int x0, int y0, int w, int h, int r, int ring, u16 col, u32 ga)
{
    if (!ga) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int y = 0; y < h; y++) {
        int yy = y0 + y;
        if ((unsigned)yy >= 192) continue;
        for (int x = 0; x < w; x++) {
            int xx = x0 + x;
            if ((unsigned)xx >= 256) continue;
            int cx = x < r ? r - x : x >= w - r ? x - (w - r - 1) : 0;
            int cy = y < r ? r - y : y >= h - r ? y - (h - r - 1) : 0;
            int d2 = cx * cx + cy * cy, out16 = 0;
            if (cx && cy) {
                int rr = r * r, ro = (r + 1) * (r + 1);
                if (d2 >= ro) continue;
                if (ring) { int ri = r - ring - 1; if (ri > 0 && d2 < ri * ri) continue; }   // inside the ring
                if (d2 > rr) out16 = (d2 - rr) * 16 / (ro - rr);
            }
            u32 a = ga * (16 - out16) / 16;
            if (ring) {
                int e = x < y ? x : y;
                if (w - 1 - x < e) e = w - 1 - x;
                if (h - 1 - y < e) e = h - 1 - y;
                if (cx && cy) { int dd = r - (int)__builtin_sqrtf((float)d2); if (dd < e) e = dd; }
                if (e >= ring) continue;
            }
            fb[yy * 256 + xx] = blend(fb[yy * 256 + xx], col, a);
        }
    }
}
// A run of one color, 16 bytes at a time (the cache does not collect single writes).
AINL void fill16(u16 *p, u32 n, u16 c)
{
    if (n && ((u32)(uintptr_t)p & 2)) { *p++ = c; n--; }
    u32 w = c | (u32)c << 16, k = n >> 3;
    if (k) __asm__ volatile("mov r4, %2\n mov r5, %2\n mov r6, %2\n mov r8, %2\n1: stmia %0!, {r4-r6, r8}\n subs %1, %1, #1\n bne 1b" : "+r"(p), "+r"(k) : "r"(w) : "r4", "r5", "r6", "r8", "cc", "memory");
    for (n &= 7; n; n--) *p++ = c;
}
static int rf_from;                      // rfill: draw from this row only (shadows)
// Filled rounded rectangle, color c0 (top) to c1 (bottom): whole spans, antialiased corners.
__attribute__((target("arm"), optimize("O2"))) static void rfill2(u16 *fb, int x0, int y0, int w, int h, int r, u16 c0, u16 c1, u32 ga)
{
    int rr = r * r, dr = 2 * r + 1;
    for (int y = rf_from; y < h; y++) {
        int yy = y0 + y;
        if ((unsigned)yy >= 192) continue;
        u16 col = c0 == c1 ? c0 : blend(c0, c1, (u32)(31 * y / (h - 1)));
        u16 *p = fb + yy * 256 + x0;
        int cy = y < r ? r - y : y >= h - r ? y - (h - r - 1) : 0, x = 0;
        if (cy) for (; x < r; x++) {
            int cx = r - x, d2 = cx * cx + cy * cy;
            if (d2 <= rr) break;
            if (d2 >= rr + dr) continue;
            u32 a = ga * (u32)(dr - (d2 - rr)) / (u32)dr;
            p[x] = blend(p[x], col, a); p[w - 1 - x] = blend(p[w - 1 - x], col, a);
        }
        u16 *e = p + w - x; p += x;
        if (e <= p) continue;
        if (ga >= 31) fill16(p, (u32)(e - p), col);
        else for (; p < e; p++) *p = blend(*p, col, ga);
    }
}
static void rfill(u16 *fb, int x, int y, int w, int h, int r, u16 c, u32 a) { rfill2(fb, x, y, w, h, r, c, c, a); }
// A card or button: white with a thin line, or (selected) cyan. Both have a small shadow.
static void card(u16 *fb, int x, int y, int w, int h, int r, bool sel)
{
    rf_from = h - r - 1; rfill(fb, x, y + 2, w, h, r, sel && !DARK && !ui_accent ? RGB(8, 21, 26) : pal->shade, DARK ? 20 : 9); rf_from = 0;   // only its lower edge shows
    if (sel) { rfill(fb, x, y, w, h, r, C_SEL_BORDER, 31); rfill2(fb, x + 1, y + 1, w - 2, h - 2, r - 1, C_SEL_TOP, C_SEL_BOTTOM, 31); }
    else { rfill(fb, x, y, w, h, r, C_LINE, 31); rfill(fb, x + 1, y + 1, w - 2, h - 2, r - 1, C_CARD, 31); }
}
static void text_mid(u16 *fb, const ui_font_t *f, int cx, int by, int bh, const char *s, u16 c) { draw_text(fb, f, cx - text_w(f, s) / 2, cap_y(f, by, bh), s, c, 31); }
static void key_cap(u16 *fb, int x, int y, char k, bool gray, u32 ga)   // button label
{
    bool lr = k == 'L' || k == 'R';
    int w = lr ? 14 : 13;
    rfill(fb, x, y, w, 13, 0, gray ? C_GRAY : C_CYAN, ga);
    draw_char_c(fb, &ui_font_xs, x, y, w, 13, k, C_ACCENT_INK, ga);
}

// Airy background: white to pale aqua, soft light bubbles, a gentle wave band.
static void make_bg(u16 *b, int bottom)
{
    static const struct { s16 x, y, r; u8 a; } bub[] = {
        { 30, 40, 26, 3 }, { 228, 30, 34, 2 }, { 210, 150, 22, 3 }, { 52, 162, 30, 2 }, { 140, 96, 60, 1 },
    };
    for (int y = 0; y < 192; y++) {
        int t = bottom ? 192 + y : y;
        u16 c = (DARK || ui_accent) ? blend(pal->bg0, pal->bg1, (u32)(31 * t / 384)) : RGB(31 - t * 3 / 384, 31 - t / 384, 31);
        for (int x = 0; x < 256; x++) b[y * 256 + x] = c;
    }
    for (unsigned k = 0; k < sizeof(bub) / sizeof(bub[0]); k++) {
        int bx = bottom ? 256 - bub[k].x : bub[k].x, by = bub[k].y, r = bub[k].r;
        for (int y = by - r; y < by + r; y++) for (int x = bx - r; x < bx + r; x++) {
            if ((unsigned)x >= 256 || (unsigned)y >= 192) continue;
            int d2 = (x - bx) * (x - bx) + (y - by) * (y - by);
            if (d2 >= r * r) continue;
            b[y * 256 + x] = blend(b[y * 256 + x], pal->bub, bub[k].a * (r * r - d2) / (r * r) + 1);
        }
    }
    for (int x = 0; x < 256; x++) {
        int s = (int)(10.0f * __builtin_sinf(x * 0.025f + (bottom ? 2.0f : 0.0f)));
        int y0 = (bottom ? 176 : 170) + s;
        for (int y = y0; y < y0 + 26 && y < 192; y++)
            if (y >= 0) b[y * 256 + x] = blend(b[y * 256 + x], pal->wave, (u32)(5 - (y - y0) / 6));
    }
}

static u16 *top_fb(int p) { return (u16 *)(p ? 0x06020000 : 0x06000000); }
static void top_flip(void) { bgSetMapBase(bg3_top, page ? 8 : 0); page ^= 1; }

// ------------------------------------------------------- frame / input ----
static bool polled;
static int bot_y0 = 192, bot_y1, top_y0 = 192, top_y1;    // rows to copy in the next VBlank
static struct { u32 last, frames, missed, worst, at; } ui_stat;
static u32 ui_open_us, ui_open0;                              // from the call to the first picture
static u32 fr_t, fr_p; static struct { u32 us, part, part_us, yield_us, frame; } ui_bad[8];      // the longest part of this picture; the worst pictures
static u32 ui_pm[12], ui_pn[12];                            // UITEST: longest time and count of each part
#define PT(i, x) do { if (demo_n) { u32 pt0 = tm_us(); x; pt0 = tm_us() - pt0; ui_pn[i]++; if (pt0 > ui_pm[i]) ui_pm[i] = pt0; if (pt0 > fr_t) { fr_t = pt0; fr_p = i; } } else { x; } } while (0)
static u32 demo_n, demo_i, kd, kr;
static bool ui_nonet;                    // UITEST: no work for the link to a computer
static u32 ui_where;                                       // screen number (log of missed frames)
static void bot_rows(int y0, int y1) { if (y0 < bot_y0) bot_y0 = y0; if (y1 > bot_y1) bot_y1 = y1; }
static void top_rows(int y0, int y1) { if (y0 < top_y0) top_y0 = y0; if (y1 > top_y1) top_y1 = y1; }
static void copy_rows(const u16 *b, u16 *v, int y0, int y1)
{
    DC_FlushRange(b + y0 * 256, (size_t)(y1 - y0) * 512);
    dmaCopyWords(3, b + y0 * 256, v + y0 * 256, (size_t)(y1 - y0) * 512);
}
typedef struct { int x, y, w, h; } box_t;
static box_t sel_box;                  // lists: the selected row, put over a copied picture (bot_buf has the normal look only)
static void box_mix(box_t b, u32 a);
static void vb_wait(void)              // the next VBlank; copies what was drawn
{
    u32 y0 = tm_us();
    cothread_yield_irq(IRQ_VBLANK);    // the Wi-Fi (and SD size) threads run meanwhile
    y0 = tm_us() - y0;
    u32 c0 = tm_us(), dy = bot_y0 < bot_y1 ? 10 : top_y0 < top_y1 ? 11 : 0;
    if (bot_y0 < bot_y1) { copy_rows(bot_buf, (u16 *)0x06200000, bot_y0, bot_y1); bot_y0 = 192; bot_y1 = 0; if (sel_box.h) box_mix(sel_box, 32); }
    else if (top_y0 < top_y1 && top_buf) { copy_rows(top_buf, top_fb(page ^ 1), top_y0, top_y1); top_y0 = 192; top_y1 = 0; }
    u32 t = tm_us(), d = t - ui_stat.last;
    if (demo_n && dy) { ui_pn[dy]++; if (t - c0 > ui_pm[dy]) ui_pm[dy] = t - c0; }
    ui_stat.last = t; ui_stat.frames++;
    if (ui_open0) { ui_open_us = t - ui_open0; ui_open0 = 0; }
    if (demo_n && d > 25000 && ui_stat.frames > 1) {
        int m = 0; for (int i = 1; i < 8; i++) if (ui_bad[i].us < ui_bad[m].us) m = i;
        if (d > ui_bad[m].us) { ui_bad[m].us = d; ui_bad[m].part = fr_p; ui_bad[m].part_us = fr_t; ui_bad[m].yield_us = y0; ui_bad[m].frame = ui_stat.frames; }
    }
    fr_t = fr_p = 0;
    if (d > 25000 && ui_stat.frames > 1) { ui_stat.missed += (d - 8000) / 16743; if (d > ui_stat.worst) { ui_stat.worst = d; ui_stat.at = ui_where; } }
}
static void ui_idle(void)              // after the drawing of a frame: the rest of the work
{
    PT(0, crash_poll(); if (!ui_nonet) net_poll());
    if (ui_poll_hook && ui_poll_hook()) polled = true;
}
static void frame_wait(void) { vb_wait(); ui_idle(); }

// Mix of the two looks of a box, straight into the picture. a: 0 (normal) .. 32 (selected).
__attribute__((target("arm"), optimize("O2"))) static void box_mix(box_t b, u32 a)
{
    const u32 M = 0x03E07C1F;
    for (int y = b.y; y < b.y + b.h; y++) {
        const u16 *n = bot_buf + y * 256 + b.x, *s = sel_buf + y * 256 + b.x, *e = n + b.w;
        vu16 *v = (vu16 *)0x06200000 + y * 256 + b.x;
        if (!a) while (n < e) *v++ = *n++;
        else if (a >= 32) while (n < e) { *v++ = *s++; n++; }
        else for (; n < e; n++, s++) {
            u32 p = *n, q = *s;
            if (p != q) { p = (p | p << 16) & M; q = (q | q << 16) & M; p = ((p * (32 - a) + q * a) >> 5) & M; p = (p | p >> 16) & 0x7FFF; p |= 0x8000; }
            *v++ = (u16)p;
        }
    }
}
// The highlight: the new item is mostly there in the first picture after the key press, complete in the third (50 ms).
#define FADE 3
static const u8 ease[FADE + 1] = { 0, 22, 29, 32 };
typedef struct { int sel, old, t; } fade_t;
typedef box_t (*box_fn)(int i);
static void fade_show(const fade_t *f, box_fn box)
{
    if (f->old != f->sel) box_mix(box(f->old), 32u - ease[f->t]);
    box_mix(box(f->sel), ease[f->t]);
}
static void fade_go(fade_t *f, int n, box_fn box)          // call in VBlank, right after the keys
{
    if (n != f->sel) {
        if (f->t < FADE && f->old != f->sel && f->old != n) box_mix(box(f->old), 0);
        f->old = f->sel; f->sel = n; f->t = 0;
    }
    if (f->t < FADE) { f->t++; fade_show(f, box); }
}

// Keys. UITEST: a fixed pattern in place of the player (test of the speed of the UI).
static void keys_read(void)
{
    scanKeys(); kd = keysDown(); kr = keysDownRepeat();
    if (demo_i < demo_n) {
        static const u16 seq[] = { KEY_RIGHT, KEY_RIGHT, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_DOWN, KEY_UP, KEY_RIGHT };
        u32 i = demo_i++; kd = kr = 0;
        if (ui_where == 2) { if (i % 4 == 0) kr = i % 256 < 128 ? KEY_DOWN : i % 256 < 160 ? KEY_R : i % 256 < 224 ? KEY_UP : KEY_RIGHT; }
        else if (i % 7 == 0) kd = kr = seq[i / 7 % 8];
        if (demo_i == demo_n) polled = true;
    }
}

// ------------------------------------------------------------ SD size ----
static char sd_txt[32] = "";
static volatile bool sd_new, sd_started;
static int sd_thread(void *arg)
{
    (void)arg;
    struct statvfs v;
    char t[32];
    if (statvfs("/", &v) == 0 && v.f_blocks) {
        u64 tot = (u64)v.f_blocks * v.f_frsize, fre = (u64)v.f_bfree * v.f_frsize;
        u32 ut = (u32)((tot - fre) / 104857600u), tt = (u32)(tot / 104857600u);   // 0.1 GiB
        snprintf(t, sizeof(t), "%lu.%lu / %lu.%lu GB", (unsigned long)(ut / 10), (unsigned long)(ut % 10),
                 (unsigned long)(tt / 10), (unsigned long)(tt % 10));
    } else snprintf(t, sizeof(t), "No SD card");
    strcpy(sd_txt, t);
    sd_new = true;
    return 0;
}

// ------------------------------------------------------------ battery ----
static u8 batt;                      // mailbox hw.batt: bit 6 read, bits 0-3 level, bit 7 charging
static u32 batt_tick;
static bool batt_poll(void)          // every 2 s: ask the ARM7, read the last answer; true: changed
{
    if (batt_tick++ % 120) return false;
    odsi_mbox_t *m = ODSI_MBOX;
    DC_InvalidateRange((void *)&m->hw, 32);
    u8 b = m->hw.batt, old = batt;
    if (b & 0x40) batt = b;
    fifoSendValue32(ODSI_FIFO, ODSI_CMD_HW_GET);
    return batt != old;
}
static void draw_batt(u16 *fb, int x, int y, u32 ga)   // 22 x 11 body, a cap, 4 bars
{
    int lv = batt & 15, bars = !(batt & 0x40) ? 4 : lv >= 15 ? 4 : lv >= 7 ? 3 : lv >= 3 ? 2 : 1;
    bool low = (batt & 0x40) && lv <= 1 && !(batt & 0x80);
    u16 c = low ? RGB(29, 9, 6) : (batt & 0x80) ? RGB(8, 24, 10) : C_CYAN;
    rrect(fb, x, y, 22, 11, 3, 1, C_SOFT, ga);
    rrect(fb, x + 22, y + 3, 2, 5, 1, 0, C_SOFT, ga);
    for (int i = 0; i < bars; i++) rrect(fb, x + 2 + i * 5, y + 2, 4, 7, 1, 0, c, ga);
    if (batt & 0x80) draw_text(fb, &ui_font_xs, x + 28, cap_y(&ui_font_xs, y, 11), "Charging", C_SOFT, ga);
}

// --------------------------------------------------------------- top ----
static int ui_hints = 1;                // 0: no button hints (questions: the buttons are on the bottom screen)
static char st_net[40];                 // what the last draw_status showed for Wi-Fi
static bool st_browse;
static bool recent_tab_hint;
static void net_look(char *s) { snprintf(s, sizeof(st_net), "%d%.36s", net_ui_state(), net_ui_text()); }
static void draw_status(u16 *fb, u32 ga, bool browse)   // the four corners
{
    net_look(st_net); st_browse = browse;
    draw_batt(fb, 8, 5, ga);
    int w = text_w(&ui_font_s, sd_txt);
    if (w) draw_tint(fb, &ui_sdg, 256 - 8 - w - 13, 4, C_CYAN, ga);
    draw_text(fb, &ui_font_s, 256 - 8 - w, cap_y(&ui_font_s, 4, 12), sd_txt, C_SOFT, ga);
    struct { char k; const char *t; } h2[3] = { { 'A', "Open" }, { browse ? 'X' : 'Y', browse ? "Favorite" : "Tools" }, { 'Y', browse && recent_tab_hint ? "Remove" : "Delete" } };
    int n = ui_hints == 0 ? 0 : browse ? 3 : net_dev() ? 2 : 1, x = 250;                                  // Tools: development consoles only
    for (int i = n - 1; i >= 0; i--) {                                                // right-aligned
        x -= text_w(&ui_font_s, h2[i].t);
        draw_text(fb, &ui_font_s, x, cap_y(&ui_font_s, 174, 13), h2[i].t, C_SOFT, ga);
        x -= 16;
        key_cap(fb, x, 174, h2[i].k, false, ga);
        x -= 7;
    }
    int ns = net_ui_state();
    if (!ns) return;                                                                   // Wi-Fi is off: nothing there
    rrect(fb, 6, 173, 16, 16, 8, 0, ns == 2 ? C_CYAN : C_GRAY, ga);                  // Wi-Fi: a circle,
    draw_tint(fb, &ui_wifi, 7, 174, C_ACCENT_INK, ga);                                     // icon 14 in 16
    char s[40];
    snprintf(s, sizeof(s), "%.36s", net_ui_text());
    fit(&ui_font_s, s, x - 27);                                                       // up to the hints
    draw_text(fb, &ui_font_s, 27, cap_y(&ui_font_s, 173, 16), s, C_SOFT, ga);
}

#include "ui_home_pixels.h"

#define LOGO_X ((256 - 216) / 2)
#define LOGO_Y 50
#define INTRO_END 88
#define ST_IN 64                      // status and bottom screen fade in: ST_IN .. ST_IN + 16
static inline u32 ramp(int t, int t0, int n) { return t <= t0 ? 0 : t >= t0 + n ? 31 : (u32)(31 * (t - t0) / n); }

// Image at a sub-pixel place (x16, y16: 1/16 px), per-column offsets dy16 (1/16 px) and
// alpha ca (NULL: none). Bilinear coverage: motion glides instead of stepping whole pixels.
// Per column: the first and last row with ink (made once per image; the logo layers).
// Also a column-major copy (ta, tc), so a column is read in order (cache lines), made for the intro.
typedef struct { const ui_img_t *im; u8 lo[256], hi[256]; u8 *ta; u16 *tc; } span_t;
static span_t sp_tab[4];
static const span_t *spans_of(const ui_img_t *im)
{
    span_t *sp = sp_tab;
    for (int i = 0; i < 4; i++) {
        if (sp[i].im == im) return &sp[i];
        if (!sp[i].im) {
            sp[i].im = im;
            for (int x = 0; x < im->w; x++) {
                int lo = 255, hi = 0;
                for (int y = 0; y < im->h; y++) if (im->a[y * im->w + x]) { if (y < lo) lo = y; hi = y; }
                sp[i].lo[x] = (u8)lo; sp[i].hi[x] = (u8)hi;
            }
            sp[i].ta = malloc((size_t)im->w * im->h);
            sp[i].tc = malloc((size_t)im->w * im->h * 2);
            const u16 ink = logo_ink(im);
            if (sp[i].ta && sp[i].tc)
                for (int x = 0; x < im->w; x++) for (int y = 0; y < im->h; y++) {
                    sp[i].ta[x * im->h + y] = im->a[y * im->w + x]; sp[i].tc[x * im->h + y] = ink ? ink : im->c[y * im->w + x];
                }
            else { free(sp[i].ta); free(sp[i].tc); sp[i].ta = NULL; sp[i].tc = NULL; }
            return &sp[i];
        }
    }
    return NULL;
}
static void spans_free(void)
{
    for (int i = 0; i < 4; i++) { free(sp_tab[i].ta); free(sp_tab[i].tc); }
    memset(sp_tab, 0, sizeof(sp_tab));
}
__attribute__((target("arm"))) static void draw_img_f(u16 *fb, const ui_img_t *im, int x16, int y16, u32 ga, const s16 *dy16, const u8 *ca)
{
    if (!ga) return;
    static u8 w0s[260], w1s[260];
    static s16 y0s[260], y1s[260];
    const span_t *sp = spans_of(im);
    int fx = x16 & 15, X0 = x16 >> 4, W = im->w, H = im->h, ymin = 32767, ymax = -32768;
    for (int ox = 0; ox <= W; ox++) {                 // per output column X0 + ox: source columns ox-1 (fx), ox (16-fx)
        int c0 = ox - 1, c1 = ox;
        int w0 = c0 >= 0 ? fx : 0, w1 = c1 < W ? 16 - fx : 0;
        if (ca) { if (w0) w0 = w0 * ca[c0] / 31; if (w1) w1 = w1 * ca[c1] / 31; }
        if ((unsigned)(X0 + ox) >= 256) w0 = w1 = 0;
        if (sp) { if (w0 && sp->lo[c0] > sp->hi[c0]) w0 = 0; if (w1 && sp->lo[c1] > sp->hi[c1]) w1 = 0; }   // empty column
        w0s[ox] = (u8)w0; w1s[ox] = (u8)w1;
        int y0 = y16 + (dy16 && c0 >= 0 ? dy16[c0] : 0), y1 = y16 + (dy16 && c1 < W ? dy16[c1] : 0);
        y0s[ox] = (s16)y0; y1s[ox] = (s16)y1;
        if (w0 || w1) { int lo = y0 < y1 ? y0 : y1, hi = y0 > y1 ? y0 : y1; if (lo < ymin) ymin = lo; if (hi > ymax) ymax = hi; }
    }
    if (ymin > ymax) return;
    for (int ox = 0; ox <= W; ox++) {                 // per column: only the rows near its ink
        u32 w0 = w0s[ox], w1 = w1s[ox];
        if (!(w0 | w1)) continue;
        int X = X0 + ox;
        int ya = 32767, yb = -32768;
        if (w0) { int lo = sp ? sp->lo[ox - 1] : 0, hi = sp ? sp->hi[ox - 1] : H - 1; int a0 = (y0s[ox] + lo * 16) >> 4, b0 = ((y0s[ox] + hi * 16) >> 4) + 1; if (a0 < ya) ya = a0; if (b0 > yb) yb = b0; }
        if (w1) { int lo = sp ? sp->lo[ox] : 0, hi = sp ? sp->hi[ox] : H - 1; int a1 = (y1s[ox] + lo * 16) >> 4, b1 = ((y1s[ox] + hi * 16) >> 4) + 1; if (a1 < ya) ya = a1; if (b1 > yb) yb = b1; }
        if (ya < 0) ya = 0;
        if (yb > 191) yb = 191;
        int st = sp && sp->ta ? 1 : W;                // row step in the source
        const u8 *a0p = st == 1 ? sp->ta + (ox - 1) * H : im->a + (ox - 1), *a1p = st == 1 ? sp->ta + ox * H : im->a + ox;
        const u16 *c0p = st == 1 ? sp->tc + (ox - 1) * H : im->c + (ox - 1), *c1p = st == 1 ? sp->tc + ox * H : im->c + ox;
        for (int Y = ya; Y <= yb; Y++) {
            u32 acc = 0, best = 0; u16 col = 0;
            if (w0) {
                int sy = Y * 16 - y0s[ox], r = sy >> 4, fy = sy & 15;
                if ((unsigned)r < (unsigned)H) { u32 v = a0p[r * st] * (w0 * (16 - fy)); acc += v; if (v > best) { best = v; col = c0p[r * st]; } }
                if (fy && (unsigned)(r + 1) < (unsigned)H) { u32 v = a0p[(r + 1) * st] * (w0 * fy); acc += v; if (v > best) { best = v; col = c0p[(r + 1) * st]; } }
            }
            if (w1) {
                int sy = Y * 16 - y1s[ox], r = sy >> 4, fy = sy & 15;
                if ((unsigned)r < (unsigned)H) { u32 v = a1p[r * st] * (w1 * (16 - fy)); acc += v; if (v > best) { best = v; col = c1p[r * st]; } }
                if (fy && (unsigned)(r + 1) < (unsigned)H) { u32 v = a1p[(r + 1) * st] * (w1 * fy); acc += v; if (v > best) { best = v; col = c1p[(r + 1) * st]; } }
            }
            if (acc) { u16 *d = fb + Y * 256 + X; u32 al = d31((acc * ga) >> 8); if (al) *d = blend(*d, col, al > 31 ? 31 : al); }
        }
    }
}

// Tables (made once): a damped spring (1/16 px, per quarter frame) and a sine (Q12).
#define SPR_N 200
static s16 spring16[SPR_N];
static s16 sin12[256];
static void intro_tables(void)
{
    static bool made;
    if (made) return;
    made = true;
    for (int i = 0; i < SPR_N; i++) {                 // from +22 px below: rises, overshoots softly, settles
        float t = i / 4.0f;
        spring16[i] = (s16)(16.0f * 22.0f * __builtin_expf(-t / 5.5f) * __builtin_cosf(t * 0.36f));
    }
    for (int i = 0; i < 256; i++) sin12[i] = (s16)(4096.0f * __builtin_sinf(i * 6.2831853f / 256));
}
static inline int spr(int q) { return q <= 0 ? spring16[0] : q >= SPR_N ? 0 : spring16[q]; }

// One intro frame (f: 0..INTRO_END).
#ifdef UI_PROF
u32 ui_prof[6];
static u32 prof_t;
#define PROF(i) do { u32 _n = tm_ms(); if (i) ui_prof[i] += _n - prof_t; prof_t = _n; } while (0)
#else
#define PROF(i) do { } while (0)
#endif
static void top_intro(u16 *fb, int f)
{
    static s16 dy[256];
    static u8 ca[256];
    intro_tables();
    // bases (made before the intro): the background plus the layers that have come to rest, so
    // a layer at rest costs nothing per frame. base[0]: feathers; [1]: + "Open"; [2]: + "DSi".
    static u16 *base[3];
    static u8 rest;                                        // bit 0 feathers, 1 "Open", 2 "DSi"
    static int nd;                                         // frames drawn: the first two fill both pages
    if (f == 0) {
        nd = 0; rest = 0;
        for (int k = 0; k < 3; k++) {
            if (!base[k]) base[k] = malloc(sizeof(bg_top));
            if (!base[k]) break;
            memcpy(base[k], k ? base[k - 1] : bg_top, sizeof(bg_top));
            const ui_img_t *im = k == 0 ? &ui_logo_feather : k == 1 ? &ui_logo_open : &ui_logo_dsi;
            draw_img(base[k], im, LOGO_X + ui_logo_off[k][0], LOGO_Y + ui_logo_off[k][1], 31);
        }
    }
    rest = 0;
    if (base[2]) rest = (f >= 40 ? 1 : 0) | (f >= 40 && f >= 30 + 34 ? 2 : 0) | (f >= 40 && f >= 36 + 34 ? 4 : 0);
    const u16 *src = rest & 4 ? base[2] : rest & 2 ? base[1] : rest & 1 ? base[0] : bg_top;
    if (++nd > 2 && f <= ST_IN) memcpy(fb + 14 * 256, src + 14 * 256, (166 - 14) * 256 * 2);   // only rows that change
    else memcpy(fb, src, sizeof(bg_top));
    PROF(0);
    if (f < 26) {                                          // a soft streak of light glides through
        static const u8 prof[9] = { 1, 3, 6, 9, 11, 9, 6, 3, 1 };
        int hx = -30 + f * 13, yc = LOGO_Y + 58;
        u32 fade = f < 18 ? 31 : (u32)(26 - f) * 31 / 8;
        for (int x = hx - 110; x < hx; x++) {
            if ((unsigned)x >= 256) continue;
            u32 a = (u32)(x - (hx - 110)) * fade / 110;   // tail to head
            for (int j = 0; j < 9; j++) { int y = yc + j - 4; u32 al = a * prof[j] / 31; if (al) fb[y * 256 + x] = blend(fb[y * 256 + x], C_GLOW, al); }
        }
    }
    PROF(1);
    if (!(rest & 1)) {   // feathers: glide in from the left (ease-out), a soft wave runs along them, then calms
        const ui_img_t *im = &ui_logo_feather;
        int amp = f < 40 ? (40 - f) * 90 / 40 : 0;                 // 1/16 px (about 5.6 px at the start)
        for (int x = 0; x < im->w; x++) dy[x] = (s16)(amp * sin12[(x * 367 / 100 - f * 15) & 255] / 4096);
        int u = f < 30 ? 30 - f : 0;
        int off16 = -130 * 16 * u * u * u / (30 * 30 * 30);
        draw_img_f(fb, im, (LOGO_X + ui_logo_off[0][0]) * 16 + off16, (LOGO_Y + ui_logo_off[0][1]) * 16, ramp(f, 0, 14), dy, NULL);
    }
    PROF(2);
    // "Open", then "DSi": rise on a spring; each column a little after the one to its left (a soft wave)
    for (int L = 1; L <= 2; L++) {
        if (rest & (1 << L)) continue;
        const ui_img_t *im = L == 1 ? &ui_logo_open : &ui_logo_dsi;
        int t0 = L == 1 ? 30 : 36;
        for (int x = 0; x < im->w; x++) {
            int q = (f - t0) * 4 - x * 28 / im->w;          // quarter frames since this column started
            dy[x] = (s16)spr(q);
            ca[x] = q <= 0 ? 0 : q >= 32 ? 31 : (u8)(q * 31 / 32);
        }
        if (f > t0) draw_img_f(fb, im, (LOGO_X + ui_logo_off[L][0]) * 16, (LOGO_Y + ui_logo_off[L][1]) * 16, 31, dy, ca);
    }
    PROF(3);
    if (f >= 54) {   // the spark pops with a little hop; a light ring and bubbles float out
        int t = f - 54;
        int hop = t < 10 ? -(int)(96.0f * __builtin_sinf(3.14159f * t / 10)) : 0;   // 1/16 px
        draw_img_f(fb, &ui_logo_spark, (LOGO_X + ui_logo_off[3][0]) * 16, (LOGO_Y + ui_logo_off[3][1]) * 16 + hop, ramp(t, 0, 4), NULL, NULL);
        int cx = LOGO_X + 202, cy = LOGO_Y + 12;
        if (t < 18) { int r = 5 + t * 2; rrect(fb, cx - r, cy - r, 2 * r, 2 * r, r, 1, C_CYAN, (u32)(18 - t) * 16 / 18); }
        if (t < 32)
            for (int k = 0; k < 7; k++) {
                float an = -2.6f + k * 0.55f, d = t * (1.4f + (k & 1) * 0.6f);
                int bx = cx + (int)(d * __builtin_cosf(an)), by = cy + (int)(d * __builtin_sinf(an)) - t / 3;
                int r = 2 + (k % 3);
                rrect(fb, bx - r, by - r, 2 * r, 2 * r, r, 1, C_CYAN, (u32)(32 - t) * 24 / 32);
            }
    }
    PROF(4);
    draw_status(fb, ramp(f, ST_IN, 16), false);
    PROF(5);
    if (f >= INTRO_END) for (int k = 0; k < 3; k++) { free(base[k]); base[k] = NULL; }   // RAM back (games need it)
}

// Top for the browser: the item's tile, its name, the folder.
static int ti_look = -1; static uint32_t ti_dir_hash;
__attribute__((noinline, section(".latez"))) static uint32_t top_path_hash(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }
#define TOP_H 22                        // status strips: rows 0-21 and 168-191
static void top_status(bool browse)     // the corners only
{
    if (!browse) { pixel_home_status(top_buf); top_rows(0, 192); return; }
    if (ti_look < 0) memcpy(top_buf + TOP_H * 256, bg_top + TOP_H * 256, (168 - TOP_H) * 512);
    memcpy(top_buf, bg_top, TOP_H * 512); memcpy(top_buf + 168 * 256, bg_top + 168 * 256, 24 * 512);
    draw_status(top_buf, 31, browse);
    top_rows(0, 192);
}
static u8 tt_n;
static void top_tick(void)              // once per picture: battery, SD card or Wi-Fi: the corners again, only on a change
{
    char s[sizeof(st_net)];
    bool n = batt_poll();
    if (!(++tt_n & 15)) { net_look(s); n |= strcmp(s, st_net) != 0; }
    if (n || sd_new) { sd_new = false; PT(8, top_status(st_browse)); }
}
static void folder_mark(u16 *fb, int x, int y, int w, int h, u16 color)
{
    int radius = w < 12 ? 0 : 2;
    rfill(fb, x + 1, y, w / 2, h / 3 + 1, radius, color, 31);
    rfill(fb, x, y + h / 3, w, h - h / 3, radius, color, 31);
}
static void draw_rom_icon(u16 *fb, const u16 *pixels, int x, int y)
{
    for (int row = 0; row < ROM_ICON_SIZE; row++)
        for (int col = 0; col < ROM_ICON_SIZE; col++) {
            u16 color = pixels[row * ROM_ICON_SIZE + col];
            if (color) fb[(y + row) * 256 + x + col] = color;
        }
}
// The banner carries several display lines, often ending in the publisher's name.
// Keep them in order; the format does not have a separate publisher field.
static void top_banner_text(u16 *fb, const char *title)
{
    const int x = 61, width = 181, line_h = 15;
    char text[260];
    snprintf(text, sizeof(text), "%s", title);
    char *line = text;
    for (int row = 0; line && row < 4; row++) {
        char *next = strchr(line, '\n');
        if (next) *next++ = 0;
        const ui_font_t *font = text_w(&ui_font_s, line) <= width ? &ui_font_s : &ui_font_xs;
        char shown[ROM_TITLE_SIZE + 4];
        snprintf(shown, sizeof(shown), "%.128s", line);
        fit(font, shown, width);
        draw_text(fb, font, x, cap_y(font, 76 + row * line_h, line_h), shown, row ? C_SOFT : C_TEXT, 31);
        line = next;
    }
}

static void top_item(const char *folder, const char *name, int kind, bool fav, const u16 *icon, const char *banner_title)
{
    u16 *fb = top_buf;
    char path[256];
    snprintf(path, sizeof(path), "%s", folder);
    memcpy(fb + TOP_H * 256, bg_top + TOP_H * 256, (168 - TOP_H) * 512);
    ti_look = 0;
    top_rows(TOP_H, 168);
    fit(&ui_font_s, path, 230);
    text_mid(fb, &ui_font_s, 128, 24, 14, path, C_GRAY);
    if (!name) return;

    // A compact game banner near the lower edge of the upper display.
    card(fb, 8, 68, 240, 94, 8, false);
    rfill(fb, 14, 78, 40, 40, 5, C_PALE, 31);
    if (icon) draw_rom_icon(fb, icon, 18, 82);
    else if (!kind) folder_mark(fb, 19, 86, 30, 23, RGB(28, 19, 5));
    else text_mid(fb, &ui_font_xs, 34, 78, 40, kind == 1 ? "NDS" : kind == 2 ? "GBA" : "DIR", C_TEXT);
    if (fav) draw_img(fb, &ui_star, 28, 124, 31);

    char filename[260];
    if (!kind) snprintf(filename, sizeof(filename), "%s/%s", !strcmp(folder, "/") ? "" : folder, name);
    else snprintf(filename, sizeof(filename), "%s", name);
    fit(&ui_font_xs, filename, 222);
    if (!kind) {
        char title[ROM_TITLE_SIZE + 8];
        snprintf(title, sizeof(title), "%.127s\nFolder", name);
        top_banner_text(fb, title);
    } else if (banner_title && banner_title[0] && banner_title[0] != '\n') top_banner_text(fb, banner_title);
    else {
        char title[260];
        snprintf(title, sizeof(title), "%.127s", name);
        char *dot = strrchr(title, '.'); if (dot && kind) *dot = 0;
        if (text_w(&ui_font_s, title) > 181) {
            int cut = (int)strlen(title) - 1;
            while (cut > 0) {
                if (title[cut] == ' ') { title[cut] = 0; int w = text_w(&ui_font_s, title); title[cut] = ' '; if (w <= 181) break; }
                cut--;
            }
            if (cut > 0) title[cut] = '\n';
        }
        if (banner_title && banner_title[0] == '\n')
            snprintf(title + strlen(title), sizeof(title) - strlen(title), "%s", banner_title);
        top_banner_text(fb, title);
    }
    rfill(fb, 16, 141, 224, 1, 0, C_LINE, 31);
    draw_text(fb, &ui_font_xs, 17, cap_y(&ui_font_xs, 144, 13), filename, C_GRAY, 31);
}
#define LIST_NAME_Y 116
static int slot_state = -1; // unknown, empty, present without banner, banner available
static u16 slot_pixels[ROM_ICON_SIZE * ROM_ICON_SIZE];
static char slot_title[ROM_TITLE_SIZE];
static char slot_code[5];
static activity_view_t browser_activity;
static bool browser_activity_loaded, browser_activity_found, browser_activity_ready;
static bool browser_activity_running, browser_activity_cancel, browser_activity_drawn;
static uint32_t browser_activity_generation, browser_worker_generation;
static int browser_activity_request_kind;
static char browser_activity_path[256], browser_activity_request[256], browser_art_path[256];
static activity_game_t browser_activity_game;
static bool browser_art_checked, browser_art_valid;
static u16 browser_art[ROM_ICON_SIZE * ROM_ICON_SIZE];
static char browser_art_title[ROM_TITLE_SIZE];

__attribute__((noinline, section(".latez"))) static void browser_activity_clear(void)
{
    browser_activity_cancel = true;
    browser_activity_generation++;
    while (browser_activity_running) cothread_yield();
    if (browser_activity_loaded) activity_view_free(&browser_activity);
    browser_activity_loaded = browser_activity_found = browser_activity_ready = false;
    browser_activity_running = browser_activity_cancel = browser_activity_drawn = false;
    browser_activity_path[0] = browser_activity_request[0] = browser_art_path[0] = 0;
    browser_art_checked = browser_art_valid = false;
    browser_art_title[0] = 0;
}

__attribute__((noinline, section(".latez"))) static bool browser_activity_load_tick(void)
{
    while (net_joining() && !browser_activity_cancel) cothread_yield();
    cothread_yield();
    return !browser_activity_cancel;
}

__attribute__((noinline, section(".latez"))) static bool browser_activity_identity_tick(void)
{
    while (net_joining() && !browser_activity_cancel) cothread_yield();
    cothread_yield();
    return !browser_activity_cancel && browser_worker_generation == browser_activity_generation;
}

__attribute__((noinline, section(".latez"))) static void browser_activity_lookup(const char *path, int kind, uint32_t generation)
{
    activity_game_t result;
    memset(&result, 0, sizeof(result));
    bool found = false;
    if (kind == ACT_SLOT) {
        for (size_t i = 0; i < browser_activity.count; i++) {
            const activity_game_t *g = browser_activity.games + i;
            if (g->kind == ACT_SLOT && !strcmp(g->key, path)) { result = *g; found = true; break; }
        }
    } else {
        char current[SP_PATH];
        if (!sp_current_rom(path, current)) snprintf(current, sizeof(current), "%s", path);
        uint8_t hash[32]; char wanted[80] = "";
        if (sp_identity(current, hash, browser_activity_identity_tick)) {
            char hex[65]; sp_hex(hash, hex);
            snprintf(wanted, sizeof(wanted), "romq1:%s", hex);
        }
        if (browser_activity_cancel || generation != browser_activity_generation) return;
        unsigned expected = kind == 2 ? ACT_GBA : ACT_NDS;
        for (size_t i = 0; i < browser_activity.count; i++) {
            const activity_game_t *g = browser_activity.games + i;
            bool type_match = expected == ACT_GBA ? g->kind == ACT_GBA : (g->kind == ACT_NDS || g->kind == ACT_EXTERNAL);
            if (!type_match || !wanted[0] || strcmp(g->key, wanted)) continue;
            if (!found) { result = *g; found = true; }
            else {
                result.total += g->total; result.plays += g->plays;
                if (g->first && (!result.first || g->first < result.first)) result.first = g->first;
                if (g->last > result.last) result.last = g->last;
            }
        }
        // The sampled identity can differ after a card read failure or a ROM
        // replacement at the same path. If exact identity matching missed,
        // prefer the latest sampled-identity record for this exact path over
        // legacy path-only history so the card cannot revive stale totals.
        if (!found) {
            const activity_game_t *path_identity = NULL;
            for (size_t i = 0; i < browser_activity.count; i++) {
                const activity_game_t *g = browser_activity.games + i;
                bool type_match = expected == ACT_GBA ? g->kind == ACT_GBA : (g->kind == ACT_NDS || g->kind == ACT_EXTERNAL);
                if (!type_match || strcmp(g->path, current) || strncmp(g->key, "romq1:", 6)) continue;
                if (!path_identity || g->last > path_identity->last) path_identity = g;
            }
            if (path_identity) { result = *path_identity; found = true; }
        }
        // Older sessions may use the file path or a full-ROM SHA as their key.
        if (!found) for (size_t i = 0; i < browser_activity.count; i++) {
            const activity_game_t *g = browser_activity.games + i;
            bool type_match = expected == ACT_GBA ? g->kind == ACT_GBA : (g->kind == ACT_NDS || g->kind == ACT_EXTERNAL);
            if (!type_match || strcmp(g->path, current) || !strncmp(g->key, "romq1:", 6)) continue;
            if (!found) { result = *g; found = true; }
            else {
                result.total += g->total; result.plays += g->plays;
                if (g->first && (!result.first || g->first < result.first)) result.first = g->first;
                if (g->last > result.last) result.last = g->last;
            }
        }
    }
    if (browser_activity_cancel || generation != browser_activity_generation) return;
    browser_activity_game = result;
    browser_activity_found = found;
    snprintf(browser_activity_path, sizeof(browser_activity_path), "%s", path);
    browser_activity_ready = true;
    browser_activity_drawn = false;
}

__attribute__((noinline, section(".latez"))) static int browser_activity_worker(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t generation = browser_activity_generation;
        browser_worker_generation = generation;
        char path[256]; snprintf(path, sizeof(path), "%s", browser_activity_request);
        int kind = browser_activity_request_kind;
        if (browser_activity_cancel) break;
        if (!browser_activity_loaded) {
            memset(&browser_activity, 0, sizeof(browser_activity));
            activity_view_load_tick(&browser_activity, 0, browser_activity_load_tick);
            if (browser_activity_cancel) { activity_view_free(&browser_activity); break; }
            browser_activity_loaded = true;
        }
        if (generation != browser_activity_generation) continue;
        browser_activity_lookup(path, kind, generation);
        if (browser_activity_cancel || generation == browser_activity_generation) break;
    }
    browser_activity_running = false;
    return 0;
}

__attribute__((noinline, section(".latez"))) static void browser_activity_select(const char *path, int kind)
{
    if ((browser_activity_ready && !strcmp(browser_activity_path, path)) ||
        (browser_activity_running && !strcmp(browser_activity_request, path) && browser_activity_request_kind == kind)) return;
    snprintf(browser_activity_request, sizeof(browser_activity_request), "%s", path);
    browser_activity_request_kind = kind;
    browser_activity_generation++;
    browser_activity_ready = false;
    browser_activity_drawn = false;
    if (browser_activity_running) return;
    browser_activity_cancel = false;
    browser_activity_running = true;
    if (cothread_create(browser_activity_worker, NULL, 12288, COTHREAD_DETACHED) < 0) {
        browser_activity_running = false;
        browser_activity_ready = true;
        browser_activity_found = false;
        snprintf(browser_activity_path, sizeof(browser_activity_path), "%s", path);
    }
}

__attribute__((noinline, section(".latez"))) static void browser_art_load(const char *path, int kind)
{
    if (browser_art_checked && !strcmp(browser_art_path, path)) return;
    snprintf(browser_art_path, sizeof(browser_art_path), "%s", path);
    browser_art_checked = true; browser_art_valid = false; browser_art_title[0] = 0;
    if (kind == 1) browser_art_valid = rom_banner_read(path, browser_art, browser_art_title);
}

__attribute__((noinline, section(".latez"))) static void browser_activity_row(u16 *fb, int x, int width, int y, const char *label, const char *value)
{
    char shown[48]; snprintf(shown, sizeof(shown), "%s", value); fit(&ui_font_xs, shown, 58);
    draw_text(fb, &ui_font_xs, x, cap_y(&ui_font_xs, y, 12), label, C_SOFT, 31);
    draw_text(fb, &ui_font_xs, x + width - text_w(&ui_font_xs, shown), cap_y(&ui_font_xs, y, 12), shown, C_TEXT, 31);
}

__attribute__((noinline, section(".latez"))) static void browser_activity_stats(u16 *fb, const activity_game_t *g, bool ready, bool found)
{
    if (!ready) {
        text_mid(fb, &ui_font_xs, 128, 115, 16, "Loading activity...", C_SOFT);
        return;
    }
    if (!found) {
        text_mid(fb, &ui_font_xs, 128, 115, 16, "No play history recorded", C_SOFT);
        return;
    }
    char value[48];
    snprintf(value, sizeof(value), "%llu:%02u:%02u", (unsigned long long)(g->total / 3600), (unsigned)(g->total / 60 % 60), (unsigned)(g->total % 60));
    browser_activity_row(fb, 17, 108, 94, "Play time", value);
    time_t t = (time_t)g->first; struct tm *tmv = gmtime(&t);
    if (tmv) snprintf(value, sizeof(value), "%02d/%02d/%04d", tmv->tm_mday, tmv->tm_mon + 1, tmv->tm_year + 1900); else snprintf(value, sizeof(value), "--");
    browser_activity_row(fb, 132, 108, 94, "First", value);
    uint64_t avg = g->plays ? g->total / g->plays : 0;
    snprintf(value, sizeof(value), "%llu:%02u:%02u", (unsigned long long)(avg / 3600), (unsigned)(avg / 60 % 60), (unsigned)(avg % 60));
    browser_activity_row(fb, 17, 108, 112, "Average", value);
    t = (time_t)g->last; tmv = gmtime(&t);
    if (tmv) snprintf(value, sizeof(value), "%02d/%02d/%04d", tmv->tm_mday, tmv->tm_mon + 1, tmv->tm_year + 1900); else snprintf(value, sizeof(value), "--");
    browser_activity_row(fb, 132, 108, 112, "Last", value);
    snprintf(value, sizeof(value), "%u", g->plays);
    browser_activity_row(fb, 17, 224, 130, "Times played", value);
}

__attribute__((noinline, section(".latez"))) static void top_list_game(const char *folder, const char *name, int kind, bool fav)
{
    u16 *fb = top_buf;
    memcpy(fb + TOP_H * 256, bg_top + TOP_H * 256, (168 - TOP_H) * 512);
    top_rows(TOP_H, 168);
    char path_text[240], path[256];
    snprintf(path_text, sizeof(path_text), "%s", folder); fit(&ui_font_s, path_text, 232);
    text_mid(fb, &ui_font_s, 128, 22, 14, path_text, C_GRAY);
    snprintf(path, sizeof(path), "%s/%s", !strcmp(folder, "/") ? "" : folder, name);
    char current[SP_PATH];
    if (!sp_current_rom(path, current)) snprintf(current, sizeof(current), "%s", path);
    browser_art_load(current, kind);
    browser_activity_select(path, kind);
    bool ready = browser_activity_ready && !strcmp(browser_activity_path, path);

    card(fb, 8, 42, 240, 116, 8, false);
    rfill(fb, 15, 50, 40, 40, 4, C_PALE, 31);
    if (browser_art_valid) draw_rom_icon(fb, browser_art, 19, 54);
    else draw_tint(fb, kind == 1 ? &ui_icon_nds : &ui_icon_gba, 19, 54, C_TEXT, 31);
    if (fav) { rfill(fb, 43, 78, 17, 17, 8, C_CARD, 31); draw_img(fb, &ui_star, 46, 81, 31); }

    char title[ROM_TITLE_SIZE + 4];
    if (browser_art_title[0] && browser_art_title[0] != '\n') snprintf(title, sizeof(title), "%.127s", browser_art_title);
    else {
        snprintf(title, sizeof(title), "%.127s", name);
        char *dot = strrchr(title, '.'); if (dot) *dot = 0;
    }
    char *publisher = strchr(title, '\n');
    if (publisher) *publisher++ = 0;
    fit(&ui_font_s, title, 181);
    draw_text(fb, &ui_font_s, 62, cap_y(&ui_font_s, 49, 14), title, C_TEXT, 31);
    char filename[132]; snprintf(filename, sizeof(filename), "%.127s", name); fit(&ui_font_xs, filename, 181);
    draw_text(fb, &ui_font_xs, 62, cap_y(&ui_font_xs, 65, 12), filename, C_SOFT, 31);
    if (publisher && *publisher) { fit(&ui_font_xs, publisher, 181); draw_text(fb, &ui_font_xs, 62, cap_y(&ui_font_xs, 78, 11), publisher, C_GRAY, 31); }
    rfill(fb, 15, 91, 226, 1, 0, C_LINE, 31);
    browser_activity_stats(fb, &browser_activity_game, ready, ready && browser_activity_found);
    draw_status(fb, 31, true);
    top_rows(168, 192);
}

__attribute__((noinline, section(".latez"))) static void top_slot_activity(void)
{
    u16 *fb = top_buf;
    memcpy(fb + TOP_H * 256, bg_top + TOP_H * 256, (168 - TOP_H) * 512);
    top_rows(TOP_H, 168);
    char key[16]; snprintf(key, sizeof(key), "slot1:%s", slot_code[0] ? slot_code : "????");
    browser_activity_select(key, ACT_SLOT);
    bool ready = browser_activity_ready && !strcmp(browser_activity_path, key);
    text_mid(fb, &ui_font_s, 128, 22, 14, "Slot-1", C_GRAY);
    card(fb, 8, 42, 240, 116, 8, false);
    rfill(fb, 15, 50, 40, 40, 4, C_PALE, 31);
    draw_rom_icon(fb, slot_pixels, 19, 54);
    char title[ROM_TITLE_SIZE + 4]; snprintf(title, sizeof(title), "%.127s", slot_title);
    char *publisher = strchr(title, '\n');
    if (publisher) *publisher++ = 0;
    fit(&ui_font_s, title, 181);
    draw_text(fb, &ui_font_s, 62, cap_y(&ui_font_s, 49, 14), title, C_TEXT, 31);
    char label[40]; snprintf(label, sizeof(label), "Slot-1 / %.4s", slot_code[0] ? slot_code : "????"); fit(&ui_font_xs, label, 181);
    draw_text(fb, &ui_font_xs, 62, cap_y(&ui_font_xs, 65, 12), label, C_SOFT, 31);
    if (publisher && *publisher) { fit(&ui_font_xs, publisher, 181); draw_text(fb, &ui_font_xs, 62, cap_y(&ui_font_xs, 78, 11), publisher, C_GRAY, 31); }
    rfill(fb, 15, 91, 226, 1, 0, C_LINE, 31);
    browser_activity_stats(fb, &browser_activity_game, ready, ready && browser_activity_found);
}

static void top_list_item(const char *folder, const char *name, int kind, bool fav)     // rows 22-167
{
    u16 *fb = top_buf;
    char s[256];
    snprintf(s, sizeof(s), "%s", folder);
    int look = !name ? 0 : 1 + kind * 2 + fav;
    uint32_t dh = top_path_hash(s);
    if (look != ti_look || dh != ti_dir_hash) {            // folder and icon: seldom new
        ti_look = look; ti_dir_hash = dh;
        memcpy(fb + TOP_H * 256, bg_top + TOP_H * 256, (LIST_NAME_Y - TOP_H) * 512);
        top_rows(TOP_H, LIST_NAME_Y);
        fit(&ui_font_s, s, 230);
        draw_text(fb, &ui_font_s, 128 - text_w(&ui_font_s, s) / 2, cap_y(&ui_font_s, 24, 12), s, C_GRAY, 31);
        if (name) {
            card(fb, 92, 44, 72, 64, 14, true);
            draw_tint(fb, kind == 1 ? &ui_icon_nds : kind == 2 ? &ui_icon_gba : &ui_icon_sd, 102, 52, C_WHITE, 31);
            if (fav) { rfill(fb, 153, 38, 18, 18, 9, C_CARD, 31); draw_img(fb, &ui_star, 156, 41, 31); }
        }
    }
    memcpy(fb + LIST_NAME_Y * 256, bg_top + LIST_NAME_Y * 256, 44 * 512);
    top_rows(LIST_NAME_Y, LIST_NAME_Y + 44);
    if (!name) return;
    if (kind) { top_list_game(folder, name, kind, fav); return; }
    char a[128], b[128] = "";
    snprintf(a, sizeof(a), "%s", name);
    char *dot = strrchr(a, '.'); if (dot && kind) *dot = 0;
    if (text_w(&ui_font_m, a) > 236) {                     // two lines: split at a space
        int cut = (int)strlen(a) - 1;
        while (cut > 0) { if (a[cut] == ' ') { a[cut] = 0; int w = text_w(&ui_font_m, a); a[cut] = ' '; if (w <= 236) break; } cut--; }
        if (cut > 0) { snprintf(b, sizeof(b), "%s", a + cut + 1); a[cut] = 0; }
        fit(&ui_font_m, a, 236); fit(&ui_font_m, b, 236);
    }
    text_mid(fb, &ui_font_m, 128, 120, 16, a, C_TEXT);
    if (b[0]) text_mid(fb, &ui_font_m, 128, 140, 16, b, C_TEXT);
}
static void top_home(void) { memcpy(top_buf, home_top, 256 * 192 * 2); top_status(false); ti_look = -1; }

// ------------------------------------------------------- video setup ----
bool ui_dark_now(void) { int h = (int)(time(NULL) / 3600 % 24); return ui_dark == 1 || (ui_dark == 2 && (h >= 19 || h < 7)); }
static void ui_video(void)
{
    static int made = -1;
    bool again = false, dark = ui_dark_now();
    int theme = ui_accent * 2 + dark;
    if (made != theme) {
        again = made >= 0;
        palette_apply(dark);
        spans_free(); make_bg(bg_top, 0); make_bg(bg_bot, 1);
        made = theme;
    }
    if (isDSiMode()) setCpuClock(true);   // 134 MHz: the UI draws in software (gba_run keeps it)
    videoSetMode(MODE_5_2D);
    videoSetModeSub(MODE_5_2D);
    vramSetBankA(VRAM_A_MAIN_BG_0x06000000);
    vramSetBankB(VRAM_B_MAIN_BG_0x06020000);
    vramSetBankC(VRAM_C_SUB_BG_0x06200000);
    bg3_top = bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    bg3_bot = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    bgSetMapBase(bg3_top, 0); page = 1;
    sel_box.h = 0;
    if (!sel_buf) {
        extern u8 *gba_idle_mem(int i);
        u8 *m = gba_idle_mem(0), *h = gba_idle_mem(1);                     // after a game: its memory (the heap is full of ROM then)
        ui_own = !m || !h;
        if (ui_own) { m = malloc(2 * sizeof(bot_buf)); h = malloc(sizeof(bot_buf)); }
        if (!m || !h) libndsCrash("UI: no memory");
        sel_buf = (u16 *)m; top_buf = sel_buf + 256 * 192; home_top = (u16 *)h;
        again = true;
    }
    if (again) { pixel_home_top(home_top); spans_free(); ti_look = -1; }
    bot_y0 = top_y0 = 192; bot_y1 = top_y1 = 0; ui_stat.last = tm_us();
}
static void pre_drop(void);
void ui_close(void)                     // before a game or the text console: all memory back
{
    if (ui_stat.frames > 60) BOOTLOG("UI", "frames=%lu missed=%lu worst_us=%lu screen=%lu", (unsigned long)ui_stat.frames, (unsigned long)ui_stat.missed, (unsigned long)ui_stat.worst, (unsigned long)ui_stat.at);
    memset(&ui_stat, 0, sizeof(ui_stat));
    upd_stop();
    pre_drop();
    pkv_forget();
    if (ui_own) { free(sel_buf); free(home_top); }
    sel_buf = top_buf = home_top = NULL;
}

static void jingle(void)
{
    odsi_mbox_t *m = ODSI_MBOX;
    m->snd_src[0] = (u32)(uintptr_t)ui_jingle;
    m->snd_words = ui_jingle_len / 4;
    m->snd_timer = 0x10000u - 16756991u / ui_jingle_rate;
    m->snd_vol[0] = 110;
    m->snd_pan[0] = 64;
    DC_FlushRange(m, sizeof(*m));
    fifoSendValue32(ODSI_FIFO, ODSI_CMD_JINGLE);
}

// ------------------------------------------------------------- home ----
static const char *const tile_name[3] = { "NDS", "GBA", "SD CARD" };
#define HN 9                            // game tiles, PKVault, Upload, Activity, Settings, update
static bool home_new;                   // the update button is shown
static box_t home_box(int i) {
    if (i == 8) return (box_t){191,80,60,48};
    if (i == 2 && pkv_enabled) return (box_t){191,30,60,48};
    return i == 5 ? (box_t){217,3,32,25} : (i < 3 || i == 6) ? (box_t){5+(i==6?2:i==2?3:i)*62,30,60,98} : (box_t){i==3?8:i==7?90:172,138,76,34};
}
static char clk[32];
static void upd_icon(u16 *fb, box_t b, bool sel, u16 c);
__attribute__((noinline, section(".latez"))) static void home_item(u16 *fb, int i, bool sel)
{
    box_t b = home_box(i);
    u16 ic = sel ? C_WHITE : pixel_accent(), tc = sel ? C_WHITE : C_TEXT;
    if (i == 8) {
        if (pkv_enabled) {
            pixel_panel(fb,b.x,b.y,b.w,b.h,sel);
            pixel_symbol(fb,9,b.x+(b.w-16)/2,b.y+6,1,ic);
            pixel_center(fb,b.x+b.w/2,b.y+33,"PKVAULT",1,tc);
        }
        return;
    }
    if (i == 5) { if (home_new) upd_icon(fb, b, sel, ic); return; }
    pixel_panel(fb, b.x, b.y, b.w, b.h, sel);
    if (i == 2 && pkv_enabled) {
        pixel_symbol(fb,2,b.x+(b.w-16)/2,b.y+6,1,ic);
        pixel_center(fb,b.x+b.w/2,b.y+33,"SD CARD",1,tc);
        return;
    }
    if (i < 3 || i == 6) {
        if (i == 6 && slot_state == 2) draw_rom_icon(fb, slot_pixels, b.x + (b.w - 32) / 2, b.y + 20);
        else pixel_symbol(fb, i == 6 ? 7 : i, b.x + (b.w - 48) / 2, b.y + 12, 3, i == 6 && slot_state == 0 ? C_SOFT : ic);
        if (i == 2) {
            pixel_center(fb, b.x + b.w / 2, b.y + 65, "SD", 2, tc);
            pixel_center(fb, b.x + b.w / 2, b.y + 83, "CARD", 1, tc);
        } else if (i == 6) {
            pixel_center(fb, b.x + b.w / 2, b.y + 65, "SLOT-1", 1, tc);
            char label[ROM_TITLE_SIZE];
            snprintf(label, sizeof(label), "%s", slot_state == 2 ? slot_title : slot_state == 0 ? "Empty" : "Card");
            label[strcspn(label, "\n")] = 0;
            fit(&ui_font_xs, label, b.w - 6);
            text_mid(fb, &ui_font_xs, b.x + b.w / 2, b.y + 79, 12, label, tc);
        } else pixel_center(fb, b.x + b.w / 2, b.y + 73, tile_name[i], 2, tc);
    } else {
        const char *title = i == 3 ? "UPLOAD" : i == 7 ? "ACTIVITY" : "SETTINGS";
        int width = 16 + 7 + pixel_width(title, 1);
        int x = b.x + (b.w - width) / 2;
        pixel_symbol(fb, i == 7 ? 8 : i, x, b.y + 9, 1, ic);
        pixel_text(fb, x + 23, b.y + 14, title, 1, tc, false);
    }
}
static u32 home_rdy;                    // the selected looks that are drawn (bits)
static void home_sel(int i)
{
    if (home_rdy >> i & 1) return;
    home_rdy |= 1u << i;
    box_t b = home_box(i);
    for (int y = b.y; y < b.y + b.h; y++) memcpy(sel_buf + y * 256 + b.x, bot_buf + y * 256 + b.x, (size_t)b.w * 2);
    home_item(sel_buf, i, true);
}
__attribute__((noinline, section(".latez"))) static void home_slot_refresh(void)
{
    bool present = slot1_present();
    if (slot_state >= 0 && present == (slot_state > 0)) return;
    slot_state = present ? 1 : 0;
    slot_title[0] = slot_code[0] = 0;
    if (present) {
        slot1_info_t info;
        if (slot1_banner(slot_pixels, slot_title, &info)) slot_state = 2;
        if (!slot_title[0]) snprintf(slot_title, sizeof(slot_title), "%s", info.header_title);
        activity_slot_code(info.gamecode, info.header_title, slot_title, slot_code);
    }
    if (slot_state == 2 && !slot_title[0]) snprintf(slot_title, sizeof(slot_title), "Game card");
    home_item(bot_buf, 6, false);
    home_rdy &= ~(1u << 6);
    home_sel(6);
    box_t b = home_box(6);
    bot_rows(b.y, b.y + b.h);
}

static void top_slot_activity(void);
static void browser_activity_clear(void);
__attribute__((noinline, section(".latez"))) static void home_slot_top(int selected)
{
    top_home();
    if (selected == 6 && slot_state == 2) {
        top_slot_activity();
    } else browser_activity_clear();
}

__attribute__((noinline, section(".latez"))) static void home_clock(void)
{
    pixel_rect(bot_buf, 0, 0, 256, 28, pixel_bg());
    pixel_rect(bot_buf, 8, 5, 240, 18, C_CARD);
    pixel_rect(bot_buf, 8, 22, 240, 1, pixel_line());
    clock_text(clk, sizeof(clk));
    if (home_new) home_item(bot_buf, 5, false);
    pixel_center(bot_buf,home_new?110:128,11,clk,1,C_SOFT);
    bot_rows(0, 28);
}
static void home_bot(int sel)
{
    pixel_rect(bot_buf, 0, 0, 256, 192, pixel_bg());
    home_new = upd_state == UPS_NEW || upd_state == UPS_FAIL;
    home_clock();
    for (int i = 0; i < HN; i++) home_item(bot_buf, i, false);
    home_rdy = 0; home_sel(sel);
    char v[56];
    snprintf(v, sizeof(v), home_new ? "OpenDSi %s / Update %s" : "OpenDSi %s", OPENUI_VERSION, upd_ver);     // quiet, light gray
    pixel_rect(bot_buf, 8, 177, 240, 1, pixel_line());
    pixel_center(bot_buf, 128, 182, v, 1, home_new ? pixel_accent() : C_SOFT);
    sel_box = home_box(sel); bot_rows(0, 192);                                       // on the screen in the next VBlank
}

static int home_touch(void)
{
    touchPosition t; touchRead(&t);
    for (int i = 0; i < HN; i++) { if ((i == 5 && !home_new)||(i == 8 && !pkv_enabled)) continue; box_t b = home_box(i); if (t.px >= b.x && t.px < b.x + b.w && t.py >= b.y && t.py < b.y + b.h) return i; }
    return -1;
}

__attribute__((noinline, section(".latez"))) static int home_navigate(int s, u32 k, int *was)
{
    int n = s;
    bool tile = s < 3 || s == 6;
    if (tile) {
        static const int left[] = { 2, 0, 6, 0, 0, 0, 1 };
        static const int right[] = { 1, 6, 0, 0, 0, 0, 2 };
        if (k & KEY_LEFT) n = left[s];
        if (k & KEY_RIGHT) n = right[s];
        if ((k & KEY_UP) && home_new) n=5;
        if (k & KEY_DOWN) { *was = s; n = s == 0 ? 3 : s == 2 ? (pkv_enabled ? 8 : 4) : 7; }
    } else if (s == 8) {
        if (k & KEY_UP) n=2;
        if (k & KEY_DOWN) n=4;
        if (k & KEY_LEFT) n=6;
        if (k & KEY_RIGHT) n=0;
    } else if (s == 5) {
        if (k & KEY_DOWN) n=2;
        if (k & KEY_LEFT) n=2;
    } else {
        if (k & KEY_LEFT) n = s == 4 ? 7 : 3;
        if (k & KEY_RIGHT) n = s == 3 ? 7 : 4;
        if (k & KEY_UP) n = s == 3 ? 0 : s == 4 ? (pkv_enabled ? 8 : 2) : *was == 6 ? 6 : 1;
    }
    return n;
}

static char self_path[200];
static int ui_update(bool test);
static int ui_slot1(void);
static int ui_activity(void);
static int ui_pkvault(void);
static int pkv_settings(void);
static int ui_check_updates(void);
static bool setup_needed(void);
static void pre_begin(void);
static int ui_setup(void);
static bool rep_ask(void);
int ui_home(bool intro)
{
    ui_open0 = tm_us();
    if (intro) setBrightness(3, ui_dark_now() ? -16 : 16);   // no picture until the first one is drawn
    ui_video();
    static fade_t fd = { 0, 0, FADE };
    polled = false;
    if (intro) {
        spans_of(&ui_logo_feather); spans_of(&ui_logo_open); spans_of(&ui_logo_dsi); spans_of(&ui_logo_spark);
        top_intro(top_fb(0), 0);
        setBrightness(1, 0);
        home_bot(fd.sel);
        jingle();
        u32 dmax = 0, dmax_f = 0, nslow = 0;                  // slowest frame draw (ms): above 16 = a dropped frame
        u32 t_start = tm_ms();
        for (int f = 1, fl = 0; fl < INTRO_END; fl = f, f = (int)((tm_ms() - t_start) * 60 / 1000) + 1) {   // from the clock: a slow frame skips, never slows
            if (f <= fl) f = fl + 1;
            if (f > INTRO_END) f = INTRO_END;
            u32 d0 = tm_ms();
            top_intro(top_fb(page), f);
            u32 dd = tm_ms() - d0;
            if (dd > dmax) { dmax = dd; dmax_f = f; }
            if (dd > 15) nslow++;
#ifdef UI_FREEZE                       // screenshot builds only: hold one intro frame
            if (f == UI_FREEZE) { top_flip(); for (;;) frame_wait(); }
#endif
            frame_wait();
            top_flip();
            if (f >= ST_IN) setBrightness(2, f >= ST_IN + 16 ? 0 : (16 - (f - ST_IN)) * (DARK ? -1 : 1));
            scanKeys();
            if (keysDown() & (KEY_A | KEY_B | KEY_START | KEY_TOUCH)) {
                if (f < INTRO_END) top_intro(top_fb(page), INTRO_END); // release intro buffers
                break;
            }
        }
        setBrightness(2, 0);
        spans_free();
        BOOTLOG("UI", "intro_draw_max_ms=%lu at_f=%lu frames_over_15ms=%lu of %d", (unsigned long)dmax, (unsigned long)dmax_f, (unsigned long)nslow, INTRO_END);
#ifdef UI_PROF
        {   // loop speed: 1M steps over a cached array (134 MHz, cached: about 8-15 ms)
            static volatile u8 arr[256]; u32 t0 = tm_ms(), z = 0;
            for (u32 i = 0; i < 1000000; i++) z += arr[i & 255];
            BOOTLOG("UI", "bench_1M_ms=%lu z=%lu scfg_clk=%x", (unsigned long)(tm_ms() - t0), (unsigned long)z, isDSiMode() ? (unsigned)REG_SCFG_CLK : 0u);
        }
        BOOTLOG("UI", "prof_avg_us streak=%lu feather=%lu letters=%lu spark=%lu status=%lu", (unsigned long)(ui_prof[1] * 1000 / INTRO_END), (unsigned long)(ui_prof[2] * 1000 / INTRO_END), (unsigned long)(ui_prof[3] * 1000 / INTRO_END), (unsigned long)(ui_prof[4] * 1000 / INTRO_END), (unsigned long)(ui_prof[5] * 1000 / INTRO_END));
#endif
    }
#ifdef UI_SHOT                        // screenshot builds only: open one screen directly
    if (intro) return UI_SHOT;
#endif
    if (!sd_started) { sd_started = true; cothread_create(sd_thread, NULL, 8192, COTHREAD_DETACHED); }
    if (intro && setup_needed()) { ui_hints = 0; int r = ui_setup(); ui_hints = 1; if (r == UI_POLL) return UI_POLL; }
    if (intro && rep_ask()) return UI_POLL;
    clock_start();                     // internet clock: background, once per boot
    upd_check(self_path);
    pkv_config_load();
    // Catalog scanning belongs to the explicit PKVault screen, never the home boot path.
    if (fd.sel == 5 || (fd.sel==8&&!pkv_enabled)) fd.sel = 0;
    pre_begin();
    ui_where = 1; sel_box.h = 0;
    home_bot(fd.sel);
    home_slot_refresh();
    fd.t = FADE; fd.old = fd.sel;
    home_slot_top(fd.sel);
    int was = 0;
    for (u32 tick = 0;; tick++) {
        vb_wait();
        keys_read();
        u32 k = kd;
        int s = fd.sel, n = s;
        n = home_navigate(s, k, &was);
        int hit = (k & KEY_TOUCH) ? home_touch() : -1;
        if (hit >= 0) n = hit;
        if (n == 2 && !pkv_enabled && s != 2) {
            // The expanded SD tile occupies the former SD + PKVault slots.
            // Rebuild its selected buffer on entry so a stale small-tile
            // selection rectangle cannot survive in the cached home frame.
            fd.sel = fd.old = 2; fd.t = FADE;
            home_bot(2); top_home();
        } else {
            home_sel(n); sel_box = home_box(n);
            PT(7, fade_go(&fd, n, home_box));
        }
        if (hit >= 0 || (k & KEY_A)) { while (fd.t < FADE) { vb_wait(); fade_go(&fd, n, home_box); }
            if (n == 8) {
                if (ui_pkvault() == UI_POLL) return UI_POLL;
                // Turning PKVault off removes its small tile. Keep focus on
                // the expanded SD tile instead of the now-hidden PKVault box.
                int resume_sel = pkv_enabled ? 8 : 2;
                fd.sel = fd.old = resume_sel; fd.t = FADE; sel_box.h = 0; ui_where = 1;
                home_bot(resume_sel); top_home(); continue;
            }
            if (n == 7) { if (ui_activity() == UI_POLL) return UI_POLL; fd.sel = fd.old = 7; fd.t = FADE; sel_box.h = 0; ui_where = 1; home_bot(7); top_home(); continue; }
            if (n == 6) { if (ui_slot1() == -2) return UI_POLL; fd.sel = fd.old = 6; fd.t = FADE; sel_box.h = 0; ui_where = 1; home_bot(6); home_slot_top(6); continue; }
            if (n == 5) { if (ui_update(false) == -2) return UI_POLL; fd.sel = fd.old = 0; fd.t = FADE; sel_box.h = 0; ui_where = 1; home_bot(0); top_home(); continue; }
            return n == 3 ? UI_UPLOAD : n == 4 ? UI_SETTINGS : n; }   // one touch opens
        if (k & KEY_START) return UI_SETTINGS;
        if (!home_new && upd_state == UPS_NEW) { home_bot(n); continue; }            // an update was found: its button appears
        if (home_rdy != (1u << HN) - 1 && fd.t >= FADE) for (int i = 0; i < HN; i++) if (!(home_rdy >> i & 1)) { home_sel(i); break; }   // the others, one per picture
        if ((k & KEY_Y) && net_dev()) return UI_TOOLS;
        if (tick % 30 == 0) {
            int previous = slot_state;
            home_slot_refresh();
            if (n == 6 && previous != slot_state) home_slot_top(n);
        }
        if (s != n && (s == 6 || n == 6)) home_slot_top(n);
        if (tick % 30 == 15) { char c[32]; clock_text(c, sizeof(c)); if (strcmp(c, clk)) PT(9, home_clock()); }   // the minute changed
        top_tick();
        if (n == 6 && browser_activity_ready && !browser_activity_drawn) {
            browser_activity_drawn = true;
            home_slot_top(n);
        }
        static int still; still = keysHeld() ? 0 : still + 1;
        if (still == 90 && !upd_busy()) net_user_idle();
        if (still > 200) still = 0;
        ui_idle();
        if (polled) return UI_POLL;
    }
}

// ----------------------------------------------- favorites and recent ----
#define FAV_FILE ODSI_DIR "/favorites.txt"
#define REC_FILE ODSI_DIR "/recent.txt"
#define LMAX 64
static char favs[LMAX][256], recs[3][256];
static char fav_hash[LMAX][65],rec_hash[3][65];
static bool profile_browse_dirty;
static int nfav = -1, nrec;
static int ask(const char *,const char *const *,int,const char *,const char *);
__attribute__((noinline, section(".latez"))) static bool ref_line(char *line, char path[256], char hash[65])
{
    line[strcspn(line, "\r\n")] = 0;
    hash[0] = 0;
    const char *p = line;
    if (strlen(line) > 65 && line[64] == '\t')
    {
        bool valid = true;
        for (int i = 0; i < 64; i++)
            valid &= isxdigit((unsigned char)line[i]) != 0;
        if (valid)
        {
            memcpy(hash, line, 64);
            hash[64] = 0;
            p = line + 65;
        }
    }
    if (!*p || strlen(p) >= 256)
        return false;
    strcpy(path, p);
    return true;
}
__attribute__((noinline, section(".latez"))) static void lists_load(void)
{
    if (nfav >= 0)
        return;
    nfav = nrec = 0;
    char line[384];
    FILE *f = sp_open_read(FAV_FILE);
    if (f)
    {
        while (nfav < LMAX && fgets(line, sizeof(line), f))
            if (ref_line(line, favs[nfav], fav_hash[nfav]))
                nfav++;
        fclose(f);
    }
    f = sp_open_read(REC_FILE);
    if (f)
    {
        while (nrec < 3 && fgets(line, sizeof(line), f))
            if (ref_line(line, recs[nrec], rec_hash[nrec]))
                nrec++;
        fclose(f);
    }
}
__attribute__((noinline, section(".latez"))) static bool list_save(const char *fn, char (*v)[256], int n)
{
    char tmp[300];
    snprintf(tmp, sizeof(tmp), "%s.profile-tmp", fn);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return false;
    char (*hash)[65] = v == favs ? fav_hash : rec_hash;
    bool ok = true;
    for (int i = 0; i < n; i++)
        if ((hash[i][0] ? fprintf(f, "%s\t%s\n", hash[i], v[i]) : fprintf(f, "%s\n", v[i])) < 0)
            ok = false;
    if (fflush(f) || fsync(fileno(f)))
        ok = false;
    if (fclose(f))
        ok = false;
    if (ok)
        ok = sp_replace(tmp, fn);
    if (!ok)
        remove(tmp);
    return ok;
}
static u32 profile_paint;
__attribute__((noinline, section(".latez"))) static bool profile_hash_tick(void)
{
    ui_idle();
    vb_wait();
    keys_read();
    if (polled || (kd & KEY_B))
        return false;
    if (tm_ms() - profile_paint >= 150)
    {
        pixel_rect(bot_buf, 12, 75, 232, 58, C_CARD);
        char line[64];
        snprintf(line, sizeof(line), "%lu / %lu KiB", (unsigned long)((sp_done + 1023) >> 10),
                 (unsigned long)((sp_total + 1023) >> 10));
        text_mid(bot_buf, &ui_font_s, 128, 82, 18, line, C_TEXT);
        text_mid(bot_buf, &ui_font_xs, 128, 113, 12, "B: cancel", C_SOFT);
        bot_rows(75, 133);
        profile_paint = tm_ms();
    }
    return true;
}
__attribute__((noinline, section(".latez"))) bool ui_prepare_game(char *path, int path_n)
{
    if (!sp_recover(ui_profile_references))
    {
        const char *lines[] = {sp_error};
        ask("Profile recovery", lines, 1, "OK", NULL);
        return false;
    }
    if (access(path, F_OK))
    {
        char resolved[SP_PATH];
        if (!sp_current_rom(path, resolved))
        {
            const char *lines[] = {"Game file is missing."};
            ask("Open game", lines, 1, "OK", NULL);
            return false;
        }
        if ((int)strlen(resolved) >= path_n)
            return false;
        snprintf(path, path_n, "%s", resolved);
    }
    uint8_t hash[32];
    if (sp_cached_identity(path, hash))
        return true;
    sel_box.h = 0;
    ui_where = 5;
    pixel_rect(bot_buf, 0, 0, 256, 192, pixel_bg());
    pixel_panel(bot_buf, 8, 28, 240, 116, false);
    text_mid(bot_buf, &ui_font_s, 128, 45, 22, "Reading ROM ID...", C_TEXT);
    text_mid(bot_buf, &ui_font_xs, 128, 113, 12, "B: cancel", C_SOFT);
    bot_rows(0, 192);
    profile_paint = 0;
    bool ok = sp_identity(path, hash, profile_hash_tick);
    if (ok && !ui_profile_references(path, path, hash))
    {
        snprintf(sp_error, sizeof(sp_error), "Could not preserve game references");
        ok = false;
    }
    if (!ok && !polled && strcmp(sp_error, "Cancelled"))
    {
        const char *lines[] = {sp_error};
        ask("Identify game", lines, 1, "OK", NULL);
    }
    return ok;
}
__attribute__((noinline, section(".latez"))) bool
ui_profile_references(const char *old_path, const char *new_path, const unsigned char hash[32])
{
    lists_load();
    char hex[65];
    sp_hex(hash, hex);
    bool fav = false, rec = false;
    for (int i = 0; i < nfav; i++)
        if (!strcmp(favs[i], old_path) || (!strcmp(favs[i], new_path) && !fav_hash[i][0]))
        {
            snprintf(favs[i], 256, "%s", new_path);
            strcpy(fav_hash[i], hex);
            fav = true;
        }
    for (int i = 0; i < nrec; i++)
        if (!strcmp(recs[i], old_path) || (!strcmp(recs[i], new_path) && !rec_hash[i][0]))
        {
            snprintf(recs[i], 256, "%s", new_path);
            strcpy(rec_hash[i], hex);
            rec = true;
        }
    if ((fav && !list_save(FAV_FILE, favs, nfav)) || (rec && !list_save(REC_FILE, recs, nrec)))
    {
        nfav = -1;
        return false;
    }
    if (!activity_link_rom(old_path, hash))
        return false;
    if (!pkv_rom_relocated(old_path, new_path))
        return false;
    pre_drop();
    if(strcmp(old_path,new_path))profile_browse_dirty=true;
    return true;
}
static int fav_find(const char *p)
{
    for (int i = 0; i < nfav; i++)
        if (!strcmp(favs[i], p))
            return i;
    return -1;
}
static const char *base(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}
static int name_cmp(const void *a, const void *b)
{
    return strcasecmp(base((const char *)a), base((const char *)b));
}
__attribute__((noinline, section(".latez"))) static void fav_sort(void)
{
    for (int a = 1; a < nfav; a++)
        for (int b = a; b > 0 && name_cmp(favs[b - 1], favs[b]) > 0; b--)
        {
            char path[256], hash[65];
            memcpy(path, favs[b], 256);
            memcpy(favs[b], favs[b - 1], 256);
            memcpy(favs[b - 1], path, 256);
            memcpy(hash, fav_hash[b], 65);
            memcpy(fav_hash[b], fav_hash[b - 1], 65);
            memcpy(fav_hash[b - 1], hash, 65);
        } // favorites: alphabetical
}
__attribute__((noinline, section(".latez"))) static void fav_toggle(const char *p)
{
    lists_load();
    int i = fav_find(p);
    if (i >= 0)
    {
        memmove(favs[i], favs[i + 1], (size_t)(nfav - i - 1) * 256);
        memmove(fav_hash[i], fav_hash[i + 1], (size_t)(nfav - i - 1) * 65);
        nfav--;
    }
    else if (nfav < LMAX)
    {
        char path[256];
        snprintf(path, sizeof(path), "%s", p);
        if (!ui_prepare_game(path, sizeof(path)))
            return;
        uint8_t h[32];
        strcpy(favs[nfav], path);
        if (sp_cached_identity(path, h))
            sp_hex(h, fav_hash[nfav]);
        else
            fav_hash[nfav][0] = 0;
        nfav++;
    }
    fav_sort();
    list_save(FAV_FILE, favs, nfav);
}
__attribute__((noinline, section(".latez"))) void ui_note_played(const char *path)
{
    lists_load();
    static char n[3][256], h[3][65];
    uint8_t digest[32];
    char key[65] = "";
    if (sp_cached_identity(path, digest))
        sp_hex(digest, key);
    int j = 0;
    snprintf(n[j], 256, "%s", path);
    strcpy(h[j++], key);
    for (int i = 0; i < nrec && j < 3; i++)
        if (strcmp(recs[i], path) && (!key[0] || strcmp(rec_hash[i], key)))
        {
            strcpy(n[j], recs[i]);
            strcpy(h[j++], rec_hash[i]);
        }
    memcpy(recs, n, sizeof(n));
    memcpy(rec_hash, h, sizeof(h));
    nrec = j;
    list_save(REC_FILE, recs, nrec);
}

// ----------------------------------------------------------- browser ----
#define EMAX 1500
static char *ent[EMAX];
static u8 ent_isdir[EMAX];
static int nent;
static char pool[96 * 1024];
static char bdir[256];
static int kind_of(const char *n)
{
    const char *e = strrchr(n, '.');
    if (!e) return 0;
    if (!strcasecmp(e, ".nds") || !strcasecmp(e, ".dsi") || !strcasecmp(e, ".srl")) return 1;
    if (!strcasecmp(e, ".gba")) return 2;
    return 0;
}
// The byte before each name records whether the entry is a directory.
static int ent_name_cmp(const char *a, const char *b)
{
    if (a[-1] != b[-1]) return b[-1] - a[-1];
    return strcasecmp(a, b);
}
static int ent_cmp(const void *a, const void *b) { return ent_name_cmp(*(char *const *)a, *(char *const *)b); }
static void tabs_make(void);
static void dir_read(void)
{
    nent = 0;
    size_t used = 0;
    DIR *d = opendir(bdir);
    if (!d) { tabs_make(); return; }
    struct dirent *e;
    while ((e = readdir(d)) && nent < EMAX) {
        if (e->d_name[0] == '.') continue;
        bool isd = e->d_type == DT_DIR;
        if (!isd && !kind_of(e->d_name)) continue;
        size_t l = strlen(e->d_name) + 2;
        if (used + l > sizeof(pool)) break;
        char *p = pool + used; used += l;
        p[0] = isd ? 1 : 0; strcpy(p + 1, e->d_name);       // the byte before the name: folder flag
        ent[nent++] = p + 1;
    }
    closedir(d);
    qsort(ent, (size_t)nent, sizeof(ent[0]), ent_cmp);      // directories first, then games, both alphabetical
    for (int i = 0; i < nent; i++) ent_isdir[i] = (u8)ent[i][-1];
    tabs_make();
}
// The lists of /roms/nds and /roms/gba are read in the background while the home screen is shown (about 1.5 ms per game): the browser
// opens at once. ui_close stops the thread and drops the lists (a game or a computer can change the card).
static struct { char *pool; u32 *off; int n; bool ready; } pre_l[2];
static volatile bool pre_run, pre_stop;
static const char *const pre_dir[2] = { "/roms/nds", "/roms/gba" };
static int pre_thread(void *arg)
{
    (void)arg;
    for (u32 t = tm_ms(); !pre_stop && (net_joining() || tm_ms() - t < 300);) cothread_yield();       // not next to a Wi-Fi join
    for (int k = 0; k < 2 && !pre_stop; k++) {
        if (pre_l[k].ready) continue;
        size_t used = 0, cap = 0; int n = 0; char *po = NULL; u32 *of = NULL;
        DIR *d = opendir(pre_dir[k]);
        struct dirent *e;
        bool ok = d != NULL;
        while (ok && !pre_stop && (e = readdir(d)) && n < EMAX) {
            cothread_yield();
            bool isd = e->d_type == DT_DIR;
            if (e->d_name[0] == '.' || (!isd && !kind_of(e->d_name))) continue;
            size_t l = strlen(e->d_name) + 2;
            if (used + l > sizeof(pool)) break;
            if (used + l > cap || !of) {
                char *q = realloc(po, cap += 16384); if (q) po = q;
                if (!of) of = malloc(EMAX * sizeof(*of));
                if (!q || !of) { ok = false; break; }
            }
            po[used] = isd; strcpy(po + used + 1, e->d_name);
            int a = 0, b = n;                                    // sorted while it grows (no long step at the end)
            while (a < b) { int m = (a + b) / 2; if (ent_name_cmp(po + of[m] + 1, po + used + 1) <= 0) a = m + 1; else b = m; }
            memmove(of + a + 1, of + a, (size_t)(n - a) * sizeof(*of)); of[a] = used; n++; used += l;
        }
        if (d) closedir(d);
        if (!ok || pre_stop) { free(po); free(of); continue; }
        pre_l[k].pool = po; pre_l[k].off = of; pre_l[k].n = n; pre_l[k].ready = true;
    }
    pre_run = false;
    return 0;
}
static void pre_end(void) { pre_stop = true; while (pre_run) cothread_yield(); pre_stop = false; }
static void pre_drop(void) { pre_end(); for (int k = 0; k < 2; k++) { free(pre_l[k].pool); free(pre_l[k].off); memset(&pre_l[k], 0, sizeof(pre_l[k])); } }
static void pre_begin(void)
{
    if (pre_run || (pre_l[0].ready && pre_l[1].ready)) return;
    pre_run = true;
    if (cothread_create(pre_thread, NULL, 8192, COTHREAD_DETACHED) < 0) pre_run = false;
}
static void dir_get(int k)                                          // the list from memory, or from the card
{
    if (k < 0 || strcmp(bdir, pre_dir[k]) || !pre_l[k].ready) { pre_end(); dir_read(); return; }
    int n = pre_l[k].n; size_t used = 0;
    for (int i = 0; i < n; i++) {
        const char *s = pre_l[k].pool + pre_l[k].off[i]; size_t l = strlen(s + 1) + 2;
        memcpy(pool + used, s, l); ent[i] = pool + used + 1; ent_isdir[i] = (u8)s[0]; used += l;
    }
    nent = n;
    tabs_make();
}
static void ent_path(char *p, int i) { snprintf(p, 256, "%s/%s", strcmp(bdir, "/") ? bdir : "", ent[i]); }
// Tabs: recent, favorites, optional folders, then first letters of games.
static char tabc[30];
static int ntab = 1;
static char key_of(const char *n) { int c = toupper((unsigned char)n[0]); return c >= 'A' && c <= 'Z' ? (char)c : '#'; }
static void tabs_make(void)
{
    bool has[27] = { 0 }, folders = !nent;
    for (int i = 0; i < nent; i++) {
        if (ent_isdir[i]) { folders = true; continue; }
        char c = key_of(ent[i]); has[c == '#' ? 0 : c - 'A' + 1] = true;
    }
    ntab = 2;
    tabc[0] = 'R'; tabc[1] = '*';
    if (folders) tabc[ntab++] = '/';
    for (int k = 0; k < 27; k++) if (has[k]) tabc[ntab++] = k ? (char)('A' + k - 1) : '#';
}
static int tab_of(int i)                                     // the tab of entry i
{
    char c = ent_isdir[i] ? '/' : key_of(ent[i]);
    for (int t = 2; t < ntab; t++) if (tabc[t] == c) return t;
    return 2;
}
static int tab_first(int t)                                  // the first entry of a tab
{
    if (t < 2) return 0;
    for (int i = 0; i < nent; i++) if (tab_of(i) == t) return i;
    return 0;
}

static int bro_top, bro_cnt; static int bro_star; // 0: folder, 1: recent, 2: favorites
// Recent games and favorites have separate tabs, so a favorite that was just
// played appears once in each view rather than twice in one combined list.
static int star_n(void) { return bro_star == 1 ? nrec : nfav; }
static const char *star_path(int i) { return bro_star == 1 ? recs[i] : favs[i]; }

#define TAB_Y 3
#define TAB_H 15
#define GRID_X 5
#define GRID_Y 23
#define GRID_COLS 5
#define GRID_ROWS 3
#define GRID_COUNT (GRID_COLS * GRID_ROWS)
#define CELL_W 49
#define CELL_H 53
#define ROW_Y 23
#define ROW_H 21
#define ROWS 8
#define ROW_X 9
#define ROW_W 236
static int tab_pitch(void) { int p = 216 / ntab; return p > 16 ? 16 : p; }
static int tab_start(void) { return 21 + (216 - ntab * tab_pitch()) / 2; }
static int tab_x(int t) { int p = tab_pitch(); return tab_start() + t * p + (p - 9) / 2; }
static struct { bool checked, valid; u16 pixels[ROM_ICON_SIZE * ROM_ICON_SIZE]; char title[ROM_TITLE_SIZE]; } grid_icons[GRID_COUNT];
static box_t grid_box(int i)
{
    int slot = i - bro_top;
    return (box_t){ GRID_X + slot % GRID_COLS * CELL_W, GRID_Y + slot / GRID_COLS * CELL_H, CELL_W, CELL_H };
}
static const char *grid_title(int i)
{
    int slot = i - bro_top;
    return slot >= 0 && slot < GRID_COUNT && grid_icons[slot].valid ? grid_icons[slot].title : NULL;
}
static const u16 *grid_icon(int i)
{
    int slot = i - bro_top;
    return slot >= 0 && slot < GRID_COUNT && grid_icons[slot].valid ? grid_icons[slot].pixels : NULL;
}

static void bro_tabs(int tab)
{
    u16 *fb = bot_buf;
    memcpy(fb, bg_bot, 21 * 512);
    rfill(fb, 1, TAB_Y - 1, 254, TAB_H + 2, 8, C_CARD, 31);                       // the tab strip
    key_cap(fb, 3, TAB_Y + 1, 'L', true, 31);
    key_cap(fb, 240, TAB_Y + 1, 'R', true, 31);
    int pitch = tab_pitch(), highlight = pitch < 12 ? pitch : 12;
    rfill(fb, tab_start() + tab * pitch + (pitch - highlight) / 2, TAB_Y + 1, highlight, 13, highlight / 2, tab ? C_CYAN : RGB(31, 27, 14), 31);
    draw_char_c(fb, &ui_font_tab, tab_x(0) - 1, TAB_Y + 1, 10, 13, 'R', tab ? C_TEXT : C_ACCENT_INK, 31);
    draw_img(fb, &ui_star_s, tab_x(1), TAB_Y + 3, 31);
    for (int t = 2; t < ntab; t++) {
        u16 color = t == tab ? C_ACCENT_INK : C_TEXT;
        if (tabc[t] == '/') folder_mark(fb, tab_x(t) + 1, TAB_Y + 4, 7, 7, color);
        else draw_char_c(fb, &ui_font_tab, tab_x(t) - 1, TAB_Y + 1, 10, 13, tabc[t], color, 31);
    }
    bot_rows(0, 21);
}
static void grid_cell(u16 *fb, int i, bool sel)
{
    box_t b = grid_box(i);
    for (int y = b.y; y < b.y + b.h; y++)
        memcpy(fb + y * 256 + b.x, bg_bot + y * 256 + b.x, b.w * sizeof(u16));
    if (i >= bro_cnt) return;

    char path[256];
    if (bro_star) snprintf(path, sizeof(path), "%s", star_path(i));
    else ent_path(path, i);
    bool folder = !bro_star && ent_isdir[i];
    int kind = folder ? 0 : kind_of(path);
    card(fb, b.x + 2, b.y + 2, b.w - 4, b.h - 6, 7, sel);
    const u16 *icon = grid_icon(i);
    if (folder) {
        folder_mark(fb, b.x + 10, b.y + 8, 29, 22, sel ? C_WHITE : RGB(28, 19, 5));
        char label[260]; snprintf(label, sizeof(label), "%s", base(path));
        const ui_font_t *font = text_w(&ui_font_xs, label) <= b.w - 8 ? &ui_font_xs : &ui_font_tab;
        fit(font, label, b.w - 8);
        text_mid(fb, font, b.x + b.w / 2, b.y + 32, 12, label, sel ? C_WHITE : C_TEXT);
    } else if (icon) draw_rom_icon(fb, icon, b.x + (b.w - 32) / 2, b.y + 8);
    else {
        const char *label = kind == 1 ? "NDS" : kind == 2 ? "GBA" : "FILE";
        rfill(fb, b.x + 8, b.y + 9, 33, 30, 5, sel ? C_WHITE : C_PALE, 31);
        text_mid(fb, &ui_font_xs, b.x + b.w / 2, b.y + 9, 30, label, sel ? C_SEL_INK : C_TEXT);
    }
    if (fav_find(path) >= 0) draw_img(fb, &ui_star_s, b.x + b.w - 12, b.y + 3, 31);
    int sync=folder?-1:pkv_state(path);
    if(sync>=0){
        u16 color=sync==PKV_SYNCED?RGB(6,23,10):sync==PKV_UNKNOWN?C_GRAY:RGB(27,16,3);
        int x=b.x+4,y=b.y+b.h-18;rfill(fb,x,y,12,12,0,color,31);
        if(sync==PKV_SYNCED){pixel_rect(fb,x+2,y+5,2,3,C_WHITE);pixel_rect(fb,x+4,y+7,2,2,C_WHITE);pixel_rect(fb,x+6,y+5,2,2,C_WHITE);pixel_rect(fb,x+8,y+3,2,2,C_WHITE);}
        else draw_char_c(fb,&ui_font_xs,x,y,12,12,sync==PKV_UNKNOWN?'?':sync==PKV_LOCAL_ONLY?'L':sync==PKV_CLOUD_ONLY?'C':sync==PKV_EMPTY?'-':'!',C_WHITE,31);
    }

}

static void grid_page(int part)
{
    if (!part) {
        memcpy(bot_buf + 21 * 256, bg_bot + 21 * 256, 171 * 512);
    }
    for (int slot = part ? 10 : 0; slot < (part ? GRID_COUNT : 10); slot++)
        grid_cell(bot_buf, bro_top + slot, false);
    if (!part) return;
    if (!bro_cnt) {
        text_mid(bot_buf, &ui_font_s, 128, 92, 16, bro_star ? (bro_star == 1 ? "No recent games yet" : "No favorite games yet") : "No games here", C_SOFT);
        text_mid(bot_buf, &ui_font_xs, 128, 110, 12, bro_star ? "X on a game adds a favorite" : "Copy your games to the SD card: /roms", C_GRAY);
    } else {
        char pages[32];
        snprintf(pages, sizeof(pages), "%d / %d", bro_top / GRID_COUNT + 1, (bro_cnt + GRID_COUNT - 1) / GRID_COUNT);
        text_mid(bot_buf, &ui_font_xs, 128, 181, 11, pages, C_TEXT);
    }
    bot_rows(21, 192);
}

static box_t row_box(int i) { return (box_t){ ROW_X, ROW_Y + (i - bro_top) * ROW_H, ROW_W, ROW_H }; }

static void list_row(u16 *fb, int i, bool sel)
{
    box_t b = row_box(i); int y = b.y;
    rfill(fb, ROW_X, y, ROW_W, ROW_H, 0, C_CARD, 31);
    if (i >= bro_cnt) return;
    if (sel) rfill2(fb, ROW_X, y + 1, ROW_W, ROW_H - 2, 7, (DARK || ui_accent) ? C_SEL_TOP : RGB(8, 23, 28), C_SEL_BOTTOM, 31);
    else if (i - bro_top < ROWS - 1 && i + 1 < bro_cnt) rfill(fb, ROW_X + 6, y + ROW_H - 1, ROW_W - 12, 1, 0, C_PALE, 31);
    const char *nm; bool isd = false, fav, rec = false;
    if (bro_star) { nm = base(star_path(i)); rec = bro_star == 1; fav = bro_star == 2; }
    else { nm = ent[i]; isd = ent_isdir[i]; char p[256]; ent_path(p, i); fav = fav_find(p) >= 0; }
    int k = isd ? 0 : kind_of(nm);
    const char *tag = isd ? "DIR" : k == 1 ? "NDS" : "GBA";
    u16 tc = isd ? C_GRAY : k == 1 ? C_CYAN : pal->gba;
    rfill(fb, ROW_X + 5, y + 4, 32, 13, 6, sel ? C_WHITE : tc, 31);
    text_mid(fb, &ui_font_xs, ROW_X + 21, y + 4, 13, tag, sel ? C_SEL_INK : C_ACCENT_INK);
    char s[160];
    snprintf(s, sizeof(s), "%s", nm);
    char *dot = strrchr(s, '.'); if (dot && k) *dot = 0;
    int right = ROW_X + ROW_W - 6;
    if(pkv_enabled&&!isd){
        char path[256];if(bro_star)snprintf(path,sizeof(path),"%s",star_path(i));else ent_path(path,i);
        int sync=pkv_state(path);
        if(sync>=0){right-=13;u16 col=sync==PKV_SYNCED?RGB(6,23,10):sync==PKV_UNKNOWN?C_GRAY:RGB(27,16,3);rfill(fb,right,y+4,12,12,0,col,31);draw_char_c(fb,&ui_font_xs,right,y+4,12,12,sync==PKV_SYNCED?'=':sync==PKV_UNKNOWN?'?':'!',C_WHITE,31);right-=4;}
    }
    if (fav) { right -= 13; draw_img(fb, &ui_star, right, y + 4, 31); right -= 4; }
    if (rec) { right -= text_w(&ui_font_xs, "recent"); draw_text(fb, &ui_font_xs, right, cap_y(&ui_font_xs, y, ROW_H), "recent", sel ? C_WHITE : C_CYAN, 31); right -= 6; }
    fit(&ui_font_s, s, right - (ROW_X + 43));
    draw_text(fb, &ui_font_s, ROW_X + 43, cap_y(&ui_font_s, y, ROW_H), s, sel ? C_WHITE : C_TEXT, 31);
}
static void list_bar(void)                                                          // scroll bar
{
    for (int y = 21; y < 192; y++) memcpy(bot_buf + y * 256 + 250, bg_bot + y * 256 + 250, 12);
    if (bro_cnt <= ROWS) return;
    int h = 166 * ROWS / bro_cnt; if (h < 10) h = 10;
    rfill(bot_buf, 251, 23 + (166 - h) * bro_top / (bro_cnt - ROWS), 3, h, 1, C_CYAN, 31);
}
static void list_page(int part)                                                     // all rows: part 0, 1
{
    u16 *fb = bot_buf;
    if (!part) {
        memcpy(fb + 21 * 256, bg_bot + 21 * 256, 171 * 512);
        rfill(fb, 4, 21, 245, 171, 4, C_LINE, 31); rfill(fb, 5, 22, 243, 169, 4, C_CARD, 31);
    }
    for (int r = part * ROWS / 2; r < (part + 1) * ROWS / 2; r++) list_row(fb, bro_top + r, false);
    if (!part) return;
    if (!bro_cnt) {
        text_mid(fb, &ui_font_s, 128, 92, 16, bro_star ? (bro_star == 1 ? "No recent games yet" : "No favorite games yet") : "No games here", C_SOFT);
        text_mid(fb, &ui_font_xs, 128, 110, 12, bro_star ? "X on a game adds a favorite" : "Copy your games to the SD card: /roms", C_GRAY);
    }
    list_bar();
    bot_rows(21, 192);
}
static void list_scroll(int top)                                                    // one row up or down: move, draw one
{
    int d = top - bro_top; bro_top = top;
    size_t w = ROW_W * 2, n = (ROWS - 1) * ROW_H;
    u16 *a = bot_buf + ROW_Y * 256 + ROW_X, *b = a + ROW_H * 256;
    if (d > 0) for (size_t y = 0; y < n; y++) memcpy(a + y * 256, b + y * 256, w);
    else for (size_t y = n; y--;) memcpy(b + y * 256, a + y * 256, w);
    int nw = d > 0 ? top + ROWS - 1 : top;
    list_row(bot_buf, nw, false);
    if (d > 0) list_row(bot_buf, nw - 1, false);                                     // its line below was missing
    else list_row(bot_buf, top + ROWS - 1, false);                                    // the last row has no line
    list_bar();
    bot_rows(21, 192);
}

// Load at most one banner between idle frames, prioritizing the selected game.
static bool grid_load_icon(int selected)
{
    for (int offset = 0; offset < GRID_COUNT; offset++) {
        int slot = (selected - bro_top + offset) % GRID_COUNT;
        int i = bro_top + slot;
        if (i >= bro_cnt || grid_icons[slot].checked) continue;
        grid_icons[slot].checked = true;
        if (!bro_star && ent_isdir[i]) continue;
        char path[256];
        if (bro_star) snprintf(path, sizeof(path), "%s", star_path(i));
        else ent_path(path, i);
        if (kind_of(path) != 1) continue;
        grid_icons[slot].valid = rom_banner_read(path, grid_icons[slot].pixels, grid_icons[slot].title);
        if (grid_icons[slot].valid) {
            grid_cell(bot_buf, i, false);
            if (i == selected) grid_cell(sel_buf, i, true);
            box_t b = grid_box(i);
            bot_rows(b.y, b.y + b.h);
        }
        return grid_icons[slot].valid && i == selected;
    }
    return false;
}

__attribute__((noinline, section(".latez"))) static void path_parent(char *out, size_t n, const char *path)
{
    snprintf(out, n, "%s", path);
    char *slash = strrchr(out, '/');
    if (!slash) { snprintf(out, n, "/"); return; }
    if (slash == out) slash[1] = 0;
    else *slash = 0;
}

static int game_delete(int cur);                                                   // ui_upload.h
static int ask(const char *title, const char *const *ln, int n, const char *b0, const char *b1);
__attribute__((noinline, section(".latez"))) static int recent_remove(int index)
{
    char name[256]; snprintf(name, sizeof(name), "%s", base(recs[index]));
    fit(&ui_font_s, name, 218);
    const char *lines[] = { name, "Remove from recent games?", "The game and save are kept." };
    int answer = ask("Recent games", lines, 3, "Cancel", "Remove");
    if (answer == 1) {
        memmove(recs[index], recs[index + 1], (size_t)(nrec - index - 1) * sizeof(recs[0]));
        memmove(rec_hash[index],rec_hash[index+1],(size_t)(nrec-index-1)*sizeof(rec_hash[0]));
        nrec--; memset(recs[nrec], 0, sizeof(recs[0]));
        list_save(REC_FILE, recs, nrec);
    }
    return answer;
}
int ui_browse(int what, char *out, int out_n)
{
    ui_open0 = tm_us();
    static int last_what = -1, tab = 2, cur, top;
    static char root[256];
    ui_video();
    lists_load();
    // Sync badges use the last PKVault snapshot. Never read save bodies here;
    // PKVault updates them in its own background/local-profile checks.
    polled = false;
    if(profile_browse_dirty){if(what==last_what&&bdir[0])dir_read();profile_browse_dirty=false;}
    if (what != last_what || !bdir[0]) {
        const char *d = what == UI_NDS ? "/roms/nds" : what == UI_GBA ? "/roms/gba" : "/";
        struct stat st;
        if (stat(d, &st) != 0) d = (what != UI_SD && stat("/roms", &st) == 0) ? "/roms" : "/";
        snprintf(root, sizeof(root), "%s", d); snprintf(bdir, sizeof(bdir), "%s", d);
        last_what = what; tab = 2; cur = 0; top = 0;
        dir_get(what == UI_NDS ? 0 : what == UI_GBA ? 1 : -1);
    }
    if (tab >= ntab) tab = ntab > 2 ? 2 : 0;
    ui_where = 2;
    box_fn item_box = ui_grid ? grid_box : row_box;
    void (*draw_item)(u16 *, int, bool) = ui_grid ? grid_cell : list_row;
    void (*draw_page)(int) = ui_grid ? grid_page : list_page;
    fade_t rf = { cur, cur, FADE };
    bool all = true, redraw_top = true, redraw_tabs = true, fresh = false; int part = 0;
    ti_look = -1; recent_tab_hint = tab == 0; top_status(true);
    for (;;) {
        if (browser_activity_ready && !browser_activity_drawn) { redraw_top = true; browser_activity_drawn = true; }
        bro_star = tab < 2 ? tab + 1 : 0; bro_cnt = bro_star ? star_n() : nent;
        if (cur >= bro_cnt) cur = bro_cnt ? bro_cnt - 1 : 0;
        if (ui_grid) top = cur / GRID_COUNT * GRID_COUNT;
        else {
            if (cur < top) top = cur;
            if (cur >= top + ROWS) top = cur - ROWS + 1;
        }
        bool star = bro_star; int cnt = bro_cnt;
        if (all || top != bro_top || part) {
            if (!ui_grid && !all && !part && (top == bro_top + 1 || top == bro_top - 1)) {
                PT(1, list_scroll(top)); fresh = true;
            } else {
                if (all || top != bro_top) {
                    part = 0;
                    if (ui_grid) memset(grid_icons, 0, sizeof(grid_icons));
                    sel_box.h = 0;
                }
                bro_top = top; all = false;
                PT(2, draw_page(part)); fresh = part; part = !part;
            }
        }
        if (part) { }
        else if (fresh) {                                                       // new rows: the selected one
            fresh = false;
            rf.sel = rf.old = cur; rf.t = FADE;
            if (cnt) { PT(4, draw_item(sel_buf, cur, true)); sel_box = item_box(cur); } else sel_box.h = 0;
        } else if (cnt && (cur != rf.sel || rf.t < FADE)) {
            if (cur != rf.sel) { draw_item(sel_buf, cur, true); sel_box = item_box(cur); }
            PT(5, fade_go(&rf, cur, item_box));
        }
        if (redraw_tabs && !part) { PT(6, bro_tabs(tab)); redraw_tabs = false; }
        else if (redraw_top && !part && bot_y0 >= bot_y1) {                                    // the top picture follows one frame later
            char p[256] = "";
            const char *nm = NULL; int k = 0; bool fav = false;
            if (cnt) {
                if (star) snprintf(p, sizeof(p), "%s", star_path(cur));
                else ent_path(p, cur);
                nm = base(p); k = (!star && ent_isdir[cur]) ? 0 : kind_of(nm); fav = fav_find(p) >= 0;
            }
            char parent[256];
            if (star && cnt) path_parent(parent, sizeof(parent), p);
            const char *folder = star ? (cnt ? parent : (bro_star == 1 ? "Recent" : "Favorites")) : bdir;
            if (ui_grid && cnt && k) { PT(3, top_list_game(folder, nm, k, fav)); }
            else if (ui_grid) { PT(3, top_item(folder, nm, k, fav, cnt ? grid_icon(cur) : NULL, cnt ? grid_title(cur) : NULL)); }
            else { PT(3, top_list_item(folder, nm, k, fav)); }
            redraw_top = false;
        } else {
            top_tick();
            if (ui_grid && !part && !fresh && cnt && rf.t == FADE && top_y0 >= top_y1 && bot_y0 >= bot_y1)
                redraw_top |= grid_load_icon(cur);
        }
        ui_idle();
        vb_wait();
        keys_read();
        if (polled) { browser_activity_clear(); return UI_POLL; }
        u32 k = kr, d = kd;
        int ocur = cur, otab = tab;
        bool jump = false;
        if (ui_grid) {
            if ((k & KEY_UP) && cur >= GRID_COLS) cur -= GRID_COLS;
            if ((k & KEY_DOWN) && cur + GRID_COLS < cnt) cur += GRID_COLS;
            if ((k & KEY_LEFT) && cnt) cur = (cur + cnt - 1) % cnt;
            if ((k & KEY_RIGHT) && cnt) cur = (cur + 1) % cnt;
        } else {
            if ((k & KEY_UP) && cnt) cur = (cur + cnt - 1) % cnt;
            if ((k & KEY_DOWN) && cnt) cur = (cur + 1) % cnt;
            if (k & KEY_LEFT) cur = cur > ROWS ? cur - ROWS : 0;
            if ((k & KEY_RIGHT) && cnt) cur = cur + ROWS < cnt ? cur + ROWS : cnt - 1;
        }
        if (k & (KEY_L | KEY_R)) { tab = (k & KEY_L) ? (tab ? tab - 1 : ntab - 1) : (tab + 1) % ntab; jump = true; }
        if (d & KEY_TOUCH) {
            touchPosition t; touchRead(&t);
            if (t.py < GRID_Y) {
                int x = t.px - tab_start();
                if (x >= 0 && x < ntab * tab_pitch()) { tab = x / tab_pitch(); jump = tab != otab; }
            } else if (!ui_grid) {
                int r = top + (t.py - ROW_Y) / ROW_H;
                if (r < cnt && r < top + ROWS && t.px < 250) { if (r == cur) d |= KEY_A; else cur = r; }
            } else if (t.px >= GRID_X && t.px < GRID_X + GRID_COLS * CELL_W && t.py < GRID_Y + GRID_ROWS * CELL_H) {
                int r = top + (t.py - GRID_Y) / CELL_H * GRID_COLS + (t.px - GRID_X) / CELL_W;
                if (r < cnt) { if (r == cur) d |= KEY_A; else cur = r; }
            }
        }
        if (jump) { cur = tab < 2 ? 0 : tab_first(tab); top = ui_grid ? cur / GRID_COUNT * GRID_COUNT : cur > 2 ? cur - 2 : 0; }
        else if (!star && cur != ocur && nent) {             // the tab follows the selection
            tab = tab_of(cur);
        }
        bro_star = tab < 2 ? tab + 1 : 0;
        star = bro_star != 0; cnt = star ? star_n() : nent;
        if ((d & KEY_A) && cnt) {
            char p[256];
            if (star) snprintf(p, sizeof(p), "%s", star_path(cur)); else ent_path(p, cur);
            if (!star && ent_isdir[cur]) {
                snprintf(bdir, sizeof(bdir), "%s", p); dir_read();
                cur = top = 0; tab = ntab > 2 ? 2 : 0;
                all = redraw_top = redraw_tabs = true; continue;
            }
            if(!ui_prepare_game(p,sizeof(p))){if(polled){browser_activity_clear();return UI_POLL;}sel_box.h=0;ui_where=2;all=redraw_top=redraw_tabs=true;continue;}
            snprintf(out, (size_t)out_n, "%s", p);
            browser_activity_clear();
            return UI_RUN;
        }
        if ((d & KEY_X) && cnt && (star || !ent_isdir[cur])) {
            char p[256];
            if (star) snprintf(p, sizeof(p), "%s", star_path(cur)); else ent_path(p, cur);
            fav_toggle(p); sel_box.h=0;ui_where=2;all = redraw_top = redraw_tabs = true;
        }
        if ((d & KEY_Y) && cnt && (star || !ent_isdir[cur])) {
            if (bro_star == 1) {
                if (recent_remove(cur) == -2) { browser_activity_clear(); return UI_POLL; }
                sel_box.h = 0; ui_where = 2;
            } else if ((tab = game_delete(cur)) < 0) { browser_activity_clear(); return UI_POLL; }
            all = redraw_top = redraw_tabs = true;                                  // part is 0 or 1: "all" starts again
            continue;
        }
        if (d & KEY_B) {
            if (!strcmp(bdir, root)) { browser_activity_clear(); return UI_BACK; }
            char *s = strrchr(bdir, '/');
            if (s == bdir) bdir[1] = 0; else *s = 0;
            dir_read(); cur = top = 0; tab = ntab > 2 ? 2 : 0;
            all = redraw_top = redraw_tabs = true;
            continue;
        }
        if (d & KEY_SELECT) { browser_activity_clear(); return UI_BACK; }
        if (d & KEY_START) { browser_activity_clear(); return UI_SETTINGS; }
        if (cur != ocur || tab != otab) redraw_top = true;
        if (tab != otab) { redraw_tabs = true; if (tab < 2 || otab < 2) all = true; recent_tab_hint = tab == 0; top_status(true); }
    }
}

// SD cards below these limits: "slow" in the test
#define SD_SLOW_KBS 1500
#define SD_SLOW_US 6000
#include "ui_setup.h"
#include "ui_upload.h"
#include "ui_update.h"

#include "ui_activity.h"
#include "ui_pkvault.h"
