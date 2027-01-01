// Activity Log: native pixel UI, backed by the persistent session records.
#define ACT_UI_FN __attribute__((noinline, section(".latez")))
#define ACT_ROWS 4
#define ACT_ROW_H 35
#define ACT_ROW_Y 21
#define ACT_DAILY_Y 47

typedef struct {
    char path[256], name[128], publisher[128];
    unsigned kind;
    bool valid;
    u16 pixels[ROM_ICON_SIZE * ROM_ICON_SIZE];
} act_art_t;

typedef struct {
    act_art_t art[ACT_ROWS + 1];
    unsigned next;
} act_art_cache_t;

ACT_UI_FN static void act_date(char *out, size_t size, uint32_t value, bool short_date)
{
    time_t tm_value = (time_t)value;
    struct tm *date = gmtime(&tm_value);
    if (!date) { snprintf(out, size, "--"); return; }
    if (short_date) snprintf(out, size, "%02d/%02d", date->tm_mday, date->tm_mon + 1);
    else snprintf(out, size, "%02d/%02d/%04d", date->tm_mday, date->tm_mon + 1, date->tm_year + 1900);
}

ACT_UI_FN static void act_duration(char *out, size_t size, uint64_t seconds)
{
    snprintf(out, size, "%llu:%02u:%02u", (unsigned long long)(seconds / 3600), (unsigned)(seconds / 60 % 60), (unsigned)(seconds % 60));
}

ACT_UI_FN static void act_name(char *out, size_t size, const activity_game_t *g)
{
    if (g->title[0]) { snprintf(out, size, "%s", g->title); return; }
    const char *name = strrchr(g->path, '/');
    snprintf(out, size, "%.*s", (int)size - 1, name ? name + 1 : g->path);
    char *dot = strrchr(out, '.');
    if (dot) *dot = 0;
}

ACT_UI_FN static act_art_t *act_art(act_art_cache_t *cache, const activity_game_t *g)
{
    for (size_t i = 0; i < sizeof(cache->art) / sizeof(cache->art[0]); i++) {
        act_art_t *a = cache->art + i;
        if (a->kind == g->kind && !strcmp(a->path, g->path)) return a;
    }
    act_art_t *a = cache->art + cache->next++ % (ACT_ROWS + 1);
    memset(a, 0, sizeof(*a));
    a->kind = g->kind;
    snprintf(a->path, sizeof(a->path), "%s", g->path);
    act_name(a->name, sizeof(a->name), g);
    char title[ROM_TITLE_SIZE] = "";
    if (g->kind == ACT_SLOT) {
        a->valid = activity_slot_icon_read(g->path, a->pixels);
        char key[16]; snprintf(key, sizeof(key), "slot1:%s", slot_code);
        if (!a->valid && slot_state == 2 && slot_code[0] && !strcmp(key, g->path)) {
            memcpy(a->pixels, slot_pixels, sizeof(a->pixels));
            a->valid = true;
        }
        snprintf(title, sizeof(title), "%s", g->title);
    } else if (g->kind == ACT_NDS || g->kind == ACT_EXTERNAL) {
        char current[SP_PATH];
        a->valid = sp_current_rom(g->path,current) && rom_banner_read(current, a->pixels, title);
    }
    if (title[0]) {
        char *last = strrchr(title, '\n');
        if (last) { snprintf(a->publisher, sizeof(a->publisher), "%s", last + 1); *last = 0; }
        if (title[0]) {
            for (char *p = title; *p; p++) if (*p == '\n') *p = ' ';
            snprintf(a->name, sizeof(a->name), "%.127s", title);
        }
    }
    return a;
}

ACT_UI_FN static void act_icon(u16 *fb, act_art_t *art, int x, int y, bool selected)
{
    if (art->valid) draw_rom_icon(fb, art->pixels, x, y);
    else pixel_symbol(fb, art->kind == ACT_SLOT ? 7 : art->kind == ACT_GBA ? 1 : 0, x, y, 2, selected ? C_WHITE : pixel_accent());
}

ACT_UI_FN static void act_button(u16 *fb, int x, int y, int w, int h, const char *label, bool selected)
{
    pixel_panel(fb, x, y, w, h, selected);
    text_mid(fb, &ui_font_s, x + w / 2, y + 3, h - 3, label, selected ? C_WHITE : C_TEXT);
}

ACT_UI_FN static void act_header(u16 *fb, const char *title, const char *right)
{
    pixel_rect(fb, 0, 0, 256, 19, C_CARD);
    pixel_rect(fb, 0, 18, 256, 1, pixel_line());
    draw_text(fb, &ui_font_s, 8, cap_y(&ui_font_s, 1, 17), title, C_TEXT, 31);
    if (right) draw_text(fb, &ui_font_xs, 248 - text_w(&ui_font_xs, right), cap_y(&ui_font_xs, 1, 17), right, C_SOFT, 31);
}

ACT_UI_FN static void act_stat(u16 *fb, int y, const char *label, const char *value)
{
    char shown[128];
    snprintf(shown, sizeof(shown), "%s", value);
    fit(&ui_font_s, shown, 111);
    pixel_rect(fb, 13, y + 18, 230, 1, pixel_line());
    draw_text(fb, &ui_font_s, 18, cap_y(&ui_font_s, y, 18), label, C_SOFT, 31);
    draw_text(fb, &ui_font_s, 237 - text_w(&ui_font_s, shown), cap_y(&ui_font_s, y, 18), shown, C_TEXT, 31);
}

ACT_UI_FN static void act_game_title(u16 *fb, act_art_t *art)
{
    act_icon(fb, art, 19, 28, false);
    char name[128], second[128] = "", publisher[128];
    snprintf(name, sizeof(name), "%s", art->name);
    snprintf(publisher, sizeof(publisher), "%s", art->publisher);
    if (text_w(&ui_font_s, name) > 181) {
        int cut = (int)strlen(name) - 1;
        while (cut > 0) {
            if (name[cut] == ' ') { name[cut] = 0; int w = text_w(&ui_font_s, name); name[cut] = ' '; if (w <= 181) break; }
            cut--;
        }
        if (cut > 0) { snprintf(second, sizeof(second), "%s", name + cut + 1); name[cut] = 0; }
    }
    fit(&ui_font_s, name, 181); fit(&ui_font_s, second, 181); fit(&ui_font_xs, publisher, 181);
    draw_text(fb, &ui_font_s, 60, cap_y(&ui_font_s, 25, 14), name, C_TEXT, 31);
    if (second[0]) draw_text(fb, &ui_font_s, 60, cap_y(&ui_font_s, 39, 14), second, C_TEXT, 31);
    if (publisher[0]) draw_text(fb, &ui_font_xs, 60, cap_y(&ui_font_xs, second[0] ? 53 : 43, 12), publisher, C_SOFT, 31);
}

ACT_UI_FN static void act_detail(const activity_view_t *view, int cursor, act_art_cache_t *cache)
{
    pixel_rect(top_buf, 0, 0, 256, 192, pixel_bg());
    act_header(top_buf, "Activity Log", "GAME DETAILS");
    if (!view->count) {
        text_mid(top_buf, &ui_font_s, 128, 82, 18, "No activity recorded yet", C_TEXT);
        text_mid(top_buf, &ui_font_xs, 128, 103, 13, "Start a game to fill your library.", C_SOFT);
    } else {
        const activity_game_t *g = view->games + cursor;
        pixel_panel(top_buf, 8, 22, 240, 163, false);
        act_game_title(top_buf, act_art(cache, g));
        pixel_rect(top_buf, 13, 65, 230, 1, pixel_line());
        char value[48];
        act_duration(value, sizeof(value), g->total); act_stat(top_buf, 69, "Play time", value);
        snprintf(value, sizeof(value), "%u", g->plays); act_stat(top_buf, 91, "Times played", value);
        act_duration(value, sizeof(value), g->plays ? g->total / g->plays : 0); act_stat(top_buf, 113, "Average play time", value);
        act_date(value, sizeof(value), g->first, false); act_stat(top_buf, 135, "First played", value);
        act_date(value, sizeof(value), g->last, false); act_stat(top_buf, 157, "Last played", value);
    }
    top_rows(0, 192);
}

ACT_UI_FN static void act_row(u16 *fb, int y, const activity_game_t *g, bool selected, bool daily, act_art_cache_t *cache)
{
    pixel_panel(fb, 7, y, 242, ACT_ROW_H - 1, selected);
    act_art_t *art = act_art(cache, g);
    act_icon(fb, art, 11, y + 1, selected);
    u16 text = selected ? C_WHITE : C_TEXT, soft = selected ? C_WHITE : C_SOFT;
    char name[128], date[32], duration[32];
    snprintf(name, sizeof(name), "%s", art->name);
    fit(&ui_font_s, name, 196);
    draw_text(fb, &ui_font_s, 49, cap_y(&ui_font_s, y + 16, 15), name, text, 31);
    act_duration(duration, sizeof(duration), g->total);
    if (!daily) {
        act_date(date, sizeof(date), g->last, false);
        draw_text(fb, &ui_font_xs, 49, cap_y(&ui_font_xs, y + 4, 12), date, soft, 31);
    } else {
        snprintf(date, sizeof(date), "%u %s", g->plays, g->plays == 1 ? "session" : "sessions");
        draw_text(fb, &ui_font_xs, 49, cap_y(&ui_font_xs, y + 4, 12), date, soft, 31);
    }
    draw_text(fb, &ui_font_xs, 243 - text_w(&ui_font_xs, duration), cap_y(&ui_font_xs, y + 4, 12), duration, soft, 31);
}

ACT_UI_FN static void act_library(const activity_view_t *view, int cursor, int scroll, int order, act_art_cache_t *cache)
{
    pixel_rect(bot_buf, 0, 0, 256, 192, pixel_bg());
    char count[32]; snprintf(count, sizeof(count), "%u / %u", view->count ? cursor + 1 : 0, (unsigned)view->count);
    act_header(bot_buf, activity_order_name(order), view->count ? "A REMOVE" : count);
    if (!view->count) text_mid(bot_buf, &ui_font_s, 128, 83, 18, "Your library is empty", C_SOFT);
    for (int i = 0; i < ACT_ROWS && scroll + i < (int)view->count; i++)
        act_row(bot_buf, ACT_ROW_Y + i * ACT_ROW_H, view->games + scroll + i, scroll + i == cursor, false, cache);
    act_button(bot_buf, 7, 165, 54, 25, "Back", false);
    act_button(bot_buf, 64, 165, 105, 25, "Change Order", false);
    act_button(bot_buf, 172, 165, 77, 25, "Daily View", false);
    bot_rows(0, 192);
}

ACT_UI_FN static void act_daily_top(const activity_view_t *view, int cursor, int scroll, uint32_t day, act_art_cache_t *cache)
{
    pixel_rect(top_buf, 0, 0, 256, 192, pixel_bg());
    char date[24], total[40], count[24];
    act_date(date, sizeof(date), day, false); act_duration(total, sizeof(total), view->total);
    snprintf(count, sizeof(count), "%u / %u", view->count ? cursor + 1 : 0, (unsigned)view->count);
    act_header(top_buf, date, count);
    pixel_panel(top_buf, 7, 22, 242, 21, false);
    draw_text(top_buf, &ui_font_s, 14, cap_y(&ui_font_s, 25, 16), "Play time", C_SOFT, 31);
    draw_text(top_buf, &ui_font_s, 242 - text_w(&ui_font_s, total), cap_y(&ui_font_s, 25, 16), total, C_TEXT, 31);
    if (!view->count) text_mid(top_buf, &ui_font_s, 128, 95, 18, "No games played this day", C_SOFT);
    for (int i = 0; i < ACT_ROWS && scroll + i < (int)view->count; i++)
        act_row(top_buf, ACT_DAILY_Y + i * ACT_ROW_H, view->games + scroll + i, cursor == scroll + i, true, cache);
    top_rows(0, 192);
}

ACT_UI_FN static void act_daily_bottom(const activity_view_t *view, uint32_t day, uint32_t today)
{
    pixel_rect(bot_buf, 0, 0, 256, 192, pixel_bg());
    act_header(bot_buf, "Daily activity", "7 DAYS");
    act_button(bot_buf, 7, 24, 29, 29, "<", false);
    act_button(bot_buf, 220, 24, 29, 29, ">", false);
    char date[24], total[32];
    act_date(date, sizeof(date), day, false);
    pixel_panel(bot_buf, 40, 24, 176, 29, false);
    text_mid(bot_buf, &ui_font_s, 128, 26, 14, date, C_TEXT);
    text_mid(bot_buf, &ui_font_xs, 128, 40, 12, day == today ? "Today" : "Tap for today", C_SOFT);
    pixel_panel(bot_buf, 7, 58, 242, 102, false);
    uint64_t max = 1;
    for (int i = 0; i < ACT_GRAPH_DAYS; i++) if (view->graph[i] > max) max = view->graph[i];
    act_duration(total, sizeof(total), max);
    draw_text(bot_buf, &ui_font_xs, 13, cap_y(&ui_font_xs, 61, 11), total, C_SOFT, 31);
    for (int y = 78; y <= 141; y += 21) pixel_rect(bot_buf, 12, y, 232, 1, pixel_line());
    uint32_t first = day >= 6 * ACT_DAY_SECONDS ? day - 6 * ACT_DAY_SECONDS : 0;
    for (int i = 0; i < ACT_GRAPH_DAYS; i++) {
        int x = 13 + i * 33;
        int h = (int)(view->graph[i] * 63 / max);
        if (view->graph[i] && !h) h = 1;
        if (i == ACT_GRAPH_DAYS - 1) pixel_rect(bot_buf, x, 76, 30, 78, C_PALE);
        if (h) pixel_rect(bot_buf, x + 6, 141 - h, 18, h, i == ACT_GRAPH_DAYS - 1 ? pixel_accent() : C_CYAN);
        act_date(date, sizeof(date), first + i * ACT_DAY_SECONDS, true);
        text_mid(bot_buf, &ui_font_xs, x + 15, 143, 10, date, C_TEXT);
    }
    act_button(bot_buf, 7, 165, 118, 25, "Back", false);
    act_button(bot_buf, 131, 165, 118, 25, "List View", false);
    bot_rows(0, 192);
}

ACT_UI_FN static void act_overview(const activity_view_t *library, act_art_cache_t *cache, int selected)
{
    pixel_rect(top_buf, 0, 0, 256, 192, pixel_bg());
    act_header(top_buf, "Activity Log", "OVERVIEW");
    pixel_panel(top_buf, 8, 25, 240, 160, false);
    const activity_game_t *last = NULL;
    for (size_t i = 0; i < library->count; i++) if (!last || library->games[i].last > last->last) last = library->games + i;
    char count[32], total[32], date[32];
    snprintf(count, sizeof(count), "%u", (unsigned)library->count);
    act_duration(total, sizeof(total), library->total);
    if (last) act_date(date, sizeof(date), last->last, false); else snprintf(date, sizeof(date), "--");
    act_stat(top_buf, 34, "Titles played", count);
    act_stat(top_buf, 61, "Total play time", total);
    act_stat(top_buf, 88, "Last played", date);
    draw_text(top_buf, &ui_font_s, 18, cap_y(&ui_font_s, 111, 18), "Last title played", C_SOFT, 31);
    if (last) {
        act_art_t *a = act_art(cache, last);
        act_icon(top_buf, a, 18, 141, false);
        char title[128]; snprintf(title, sizeof(title), "%s", a->name);
        fit(&ui_font_s, title, 177);
        draw_text(top_buf, &ui_font_s, 58, cap_y(&ui_font_s, 141, 32), title, C_TEXT, 31);
    } else text_mid(top_buf, &ui_font_s, 128, 140, 30, "--", C_TEXT);
    pixel_rect(bot_buf, 0, 0, 256, 192, pixel_bg());
    act_header(bot_buf, "Personal records", library->partial ? "PARTIAL" : NULL);
    pixel_panel(bot_buf, 8, 24, 240, 134, false);
    const activity_game_t *most = NULL;
    for (size_t i = 0; i < library->count; i++) {
        const activity_game_t *g = library->games + i;
        if (!most || g->total > most->total || (g->total == most->total && g->last > most->last)) most = g;
    }
    draw_text(bot_buf, &ui_font_xs, 16, 30, "Most played game", C_SOFT, 31);
    if (most) {
        act_art_t *art = act_art(cache, most);
        act_icon(bot_buf, art, 16, 47, false);
        char title[128]; snprintf(title, sizeof(title), "%s", art->name); fit(&ui_font_s, title, 180);
        draw_text(bot_buf, &ui_font_s, 56, 47, title, C_TEXT, 31);
        act_duration(total, sizeof(total), most->total);
        draw_text(bot_buf, &ui_font_xs, 56, 65, total, C_SOFT, 31);
    } else draw_text(bot_buf, &ui_font_s, 16, 51, "--", C_TEXT, 31);
    pixel_rect(bot_buf, 14, 86, 228, 1, pixel_line());
    draw_text(bot_buf, &ui_font_xs, 16, 94, "Most active day", C_SOFT, 31);
    if (library->count) {
        act_date(date, sizeof(date), library->best_day, false);
        act_duration(total, sizeof(total), library->best_day_seconds);
        draw_text(bot_buf, &ui_font_s, 16, 110, date, C_TEXT, 31);
        draw_text(bot_buf, &ui_font_s, 238 - text_w(&ui_font_s, total), 110, total, C_TEXT, 31);
    } else draw_text(bot_buf, &ui_font_s, 16, 110, "--", C_TEXT, 31);
    pixel_rect(bot_buf, 14, 130, 228, 1, pixel_line());
    char streak[32]; snprintf(streak, sizeof(streak), "%lu %s", (unsigned long)library->longest_streak, library->longest_streak == 1 ? "day" : "days");
    draw_text(bot_buf, &ui_font_xs, 16, 140, "Longest streak", C_SOFT, 31);
    draw_text(bot_buf, &ui_font_s, 238 - text_w(&ui_font_s, streak), 138, streak, C_TEXT, 31);
    static const char *const labels[] = {"Back", "Daily View", "List View"};
    for (int i = 0; i < 3; i++) act_button(bot_buf, 7 + i * 82, 165, 78, 25, labels[i], i == selected);
    top_rows(0, 192); bot_rows(0, 192);
}

ACT_UI_FN static void act_move(int *cursor, int *scroll, int count, int direction)
{
    if (!count) { *cursor = *scroll = 0; return; }
    *cursor += direction;
    if (*cursor < 0) *cursor = 0;
    if (*cursor >= count) *cursor = count - 1;
    if (*cursor < *scroll) *scroll = *cursor;
    if (*cursor >= *scroll + ACT_ROWS) *scroll = *cursor - ACT_ROWS + 1;
}

ACT_UI_FN static int ui_activity(void)
{
    activity_view_t library = {0}, daily = {0};
    act_art_cache_t *cache = calloc(1, sizeof(*cache));
    if (!cache) return UI_BACK;
    activity_view_load(&library, 0);
    int order = ACT_ORDER_TIME;
    activity_view_sort(&library, order);
    uint32_t today = (uint32_t)time(NULL) / ACT_DAY_SECONDS * ACT_DAY_SECONDS;
    uint32_t day = today;
    int mode = 0, menu = 2, cursor = 0, scroll = 0, dc = 0, ds = 0;
    bool redraw = true, daily_loaded = false;
    int result = UI_BACK;
    sel_box.h = 0; ui_where = 5;
    for (;;) {
        if (redraw) {
            if (!mode) act_overview(&library, cache, menu);
            else if (mode == 1) { act_detail(&library, cursor, cache); act_library(&library, cursor, scroll, order, cache); }
            else {
                if (!daily_loaded) { activity_view_load(&daily, day); activity_view_sort(&daily, ACT_ORDER_TIME); daily_loaded = true; dc = ds = 0; }
                act_daily_top(&daily, dc, ds, day, cache); act_daily_bottom(&daily, day, today);
            }
            redraw = false;
        }
        ui_idle(); vb_wait(); keys_read();
        if (polled) { result = UI_POLL; break; }
        touchPosition t = {0};
        bool touch = (kd & KEY_TOUCH) != 0;
        if (touch) touchRead(&t);
        bool back = (kd & KEY_B) || (touch && mode && t.py >= 165 && t.px < (mode == 1 ? 61 : 125));
        if (back) {
            if (!mode) break;
            menu = mode == 1 ? 2 : 1;
            mode = 0; redraw = true;
            continue;
        }
        if (!mode) {
            if ((kr & KEY_LEFT) && menu) { menu--; redraw = true; }
            if ((kr & KEY_RIGHT) && menu < 2) { menu++; redraw = true; }
            bool open = kd & KEY_A;
            if (touch && t.py >= 165 && t.py < 190 && t.px >= 7 && t.px < 249 && (t.px - 7) % 82 < 78) { menu = (t.px - 7) / 82; open = true; }
            if (open) { if (!menu) break; mode = menu == 1 ? 2 : 1; redraw = true; }
        } else if (mode == 1) {
            int prev = cursor;
            if (kr & KEY_UP) act_move(&cursor, &scroll, (int)library.count, -1);
            if (kr & KEY_DOWN) act_move(&cursor, &scroll, (int)library.count, 1);
            if (touch && t.py >= ACT_ROW_Y && t.py < ACT_ROW_Y + ACT_ROWS * ACT_ROW_H) {
                int row = scroll + (t.py - ACT_ROW_Y) / ACT_ROW_H;
                if (row < (int)library.count) cursor = row;
            }
            if (prev != cursor) redraw = true;
            if ((kd & KEY_A) && library.count) {
                activity_game_t *g = library.games + cursor;
                char name[128]; act_name(name, sizeof(name), g);
                fit(&ui_font_s, name, 220);
                const char *lines[] = { name, "Remove all activity for this game?", "Games and saves are kept." };
                int choice = ask("Remove activity?", lines, 3, "Cancel", "Remove");
                if (choice == -2) { result = UI_POLL; break; }
                if (choice == 1) {
                    if (activity_remove_game(g->kind, g->key, g->path)) {
                        activity_view_load(&library, 0); activity_view_sort(&library, order);
                        daily_loaded = false;
                        cursor = scroll = 0;
                    } else {
                        const char *error[] = { "Could not update the activity log.", "Please try again." };
                        if (ask("Activity Log", error, 2, "OK", NULL) == -2) { result = UI_POLL; break; }
                    }
                }
                sel_box.h = 0; ui_where = 5; redraw = true;
                continue;
            }
            if ((kd & KEY_Y) || (touch && t.py >= 165 && t.px >= 64 && t.px < 169)) {
                order = (order + 1) % ACT_ORDER_COUNT; activity_view_sort(&library, order); cursor = scroll = 0; redraw = true;
            }
            if ((kd & KEY_X) || (touch && t.py >= 165 && t.px >= 172)) { mode = 2; redraw = true; }
        } else {
            if ((kd & KEY_X) || (touch && t.py >= 165 && t.px >= 131)) { mode = 1; redraw = true; continue; }
            uint32_t old_day = day;
            int prev = dc;
            if ((kr & (KEY_LEFT | KEY_L)) || (touch && t.py >= 24 && t.py < 53 && t.px < 36)) { if (day >= ACT_DAY_SECONDS) day -= ACT_DAY_SECONDS; }
            if ((kr & (KEY_RIGHT | KEY_R)) || (touch && t.py >= 24 && t.py < 53 && t.px >= 220)) { if (day < today) day += ACT_DAY_SECONDS; }
            if ((kd & KEY_A) || (touch && t.py >= 24 && t.py < 53 && t.px >= 40 && t.px < 216)) day = today;
            if (touch && t.py >= 76 && t.py < 160 && t.px >= 13 && t.px < 244) {
                unsigned i = (t.px - 13) / 33;
                if (i < ACT_GRAPH_DAYS && day >= (6 - i) * ACT_DAY_SECONDS) day -= (6 - i) * ACT_DAY_SECONDS;
            }
            if (kr & KEY_UP) act_move(&dc, &ds, (int)daily.count, -1);
            if (kr & KEY_DOWN) act_move(&dc, &ds, (int)daily.count, 1);
            if (day != old_day) { daily_loaded = false; redraw = true; }
            else if (dc != prev) redraw = true;
        }
    }
    activity_view_free(&daily); activity_view_free(&library); free(cache);
    return result;
}
#undef ACT_UI_FN
