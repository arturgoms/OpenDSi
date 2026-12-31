// Included after the shared keyboard, dialogs and Activity Log drawing helpers.
#define PKUI __attribute__((noinline, section(".latez")))
static uint32_t pkv_frame;
PKUI static bool pkv_ui_tick(void)
{
    ui_idle();
    vb_wait();
    keys_read();
    if (polled || (kd & KEY_B))
        return false;
    if (tm_ms() - pkv_frame >= 150)
    {
        char status[64];
        snprintf(status, sizeof(status), "%lu KB transferred", (unsigned long)(pkv_done / 1024));
        pixel_rect(bot_buf, 16, 86, 224, 38, C_CARD);
        text_mid(bot_buf, &ui_font_s, 128, 86, 18, status, C_TEXT);
        text_mid(bot_buf, &ui_font_xs, 128, 108, 12, "B: cancel", C_SOFT);
        bot_rows(86, 124);
        pkv_frame = tm_ms();
    }
    return true;
}
PKUI static void pkv_work(const char *label)
{
    pkv_frame = tm_ms();
    pkv_done = 0;
    sel_box.h = 0;
    ui_where = 5;
    top_home();
    pixel_rect(bot_buf, 0, 0, 256, 192, pixel_bg());
    act_header(bot_buf, "PKVault", NULL);
    pixel_panel(bot_buf, 8, 28, 240, 116, false);
    text_mid(bot_buf, &ui_font_s, 128, 48, 24, label, C_TEXT);
    text_mid(bot_buf, &ui_font_xs, 128, 112, 12, "B: cancel", C_SOFT);
    bot_rows(0, 192);
    vb_wait();
}
PKUI static int pkv_message(const char *text)
{
    char line[96];
    snprintf(line, sizeof(line), "%s", text);
    fit(&ui_font_s, line, 218);
    const char *lines[] = {line};
    return ask("PKVault", lines, 1, "OK", NULL);
}
PKUI static void pkv_job_stop(void);
PKUI static int pkv_settings(void)
{
    for (;;)
    {
        row_t rows[2] = {0};
        strcpy(rows[0].label, "Integration");
        strcpy(rows[0].val, pkv_enabled ? "On" : "Off");
        strcpy(rows[1].label, "Server URL");
        snprintf(rows[1].val, sizeof(rows[1].val), "%.35s",
                 pkv_url[0] ? (!strncmp(pkv_url, "http://", 7) ? pkv_url + 7 : pkv_url) : "Not configured");
        int count = 2, hit = list_run("PKVault", "A: change    B: back", rows, &count, 0, NULL);
        if (hit < 0)
            return hit;
        if (!hit)
        {
            if (pkv_enabled)
                pkv_job_stop();
            pkv_enabled = !pkv_enabled;
            if (!pkv_enabled)
                pkv_forget();
            if (!pkv_config_save() && pkv_message(pkv_error) == -2)
                return -2;
            continue;
        }
        char value[PKV_URL_N];
        snprintf(value, sizeof(value), "%s", pkv_url);
        int result = keyboard("PKVault HTTP server URL", value, sizeof(value) - 1);
        if (result == -2)
            return -2;
        if (result && value[0])
        {
            if (!pkv_url_valid(value))
            {
                if (pkv_message(pkv_error) == -2)
                    return -2;
                continue;
            }
            // A browser URL may include #/storage. Store the server URL only.
            char *hash = strchr(value, '#');
            if (hash)
                *hash = 0;
            size_t n = strlen(value);
            while (n && value[n - 1] == '/')
                value[--n] = 0;
            strcpy(pkv_url, value);
            pkv_forget();
            if (!pkv_config_save() && pkv_message(pkv_error) == -2)
                return -2;
        }
    }
}
PKUI static void pkv_filename_title(char *out, size_t n, const pkv_game_t *g)
{
    snprintf(out, n, "%s", g->slot1 ? "slot-1" : base(g->rom));
    char *dot = strrchr(out, '.');
    if (dot)
        *dot = 0;
}
// The worker never reads keys or draws: the list remains responsive during IO.
static volatile bool pkv_job_running, pkv_job_cancel;
static bool pkv_job_remote;
static volatile bool pkv_job_ok;
static unsigned pkv_art_next;
static struct
{
    char path[256], name[256];
    bool loaded;
    u16 pixels[1024];
} pkv_art_cache[4];
static char pkv_slot_code[5], pkv_slot_title[ROM_TITLE_SIZE];
static u16 pkv_slot_pixels[1024];
static int pkv_slot_state;
static bool pkv_slot_present;
PKUI static bool pkv_slot_update(void)
{
    if (!pkv_enabled)
        return false;
    pkv_slot_present = slot1_present();
    pkv_slot_code[0] = 0;
    pkv_slot_title[0] = 0;
    pkv_slot_state = pkv_slot_present ? 1 : 0;
    if (pkv_slot_present)
    {
        slot1_info_t info;
        if (slot1_banner(pkv_slot_pixels, pkv_slot_title, &info))
            pkv_slot_state = 2;
        snprintf(pkv_slot_code, sizeof(pkv_slot_code), "%.4s", info.gamecode);
    }
    return pkv_slot1_set(pkv_slot_code);
}
PKUI static const char *pkv_list_status(const pkv_game_t *g)
{
    if (!g->slot1)
        return pkv_state_name(pkv_state(g->rom));
    return !pkv_slot_present                  ? "No cartridge inserted"
           : !strncmp(g->slot_code, "IPK", 3) ? "Read-only save backup"
                                              : "Backup not supported yet";
}
PKUI static const u16 *pkv_art(const pkv_game_t *g)
{
    if (g->slot1)
        return pkv_slot_state == 2 ? pkv_slot_pixels : NULL;
    for (unsigned i = 0; i < 4; i++)
        if (!strcmp(pkv_art_cache[i].path, g->rom))
            return pkv_art_cache[i].loaded ? pkv_art_cache[i].pixels : NULL;
    unsigned i = pkv_art_next++ % 4;
    snprintf(pkv_art_cache[i].path, 256, "%s", g->rom);
    char title[ROM_TITLE_SIZE];
    pkv_art_cache[i].loaded = g->generation >= 4 && rom_banner_read(g->rom, pkv_art_cache[i].pixels, title);
    pkv_filename_title(pkv_art_cache[i].name, sizeof(pkv_art_cache[i].name), g);
    if (pkv_art_cache[i].loaded && title[0])
    {
        char *publisher = strrchr(title, '\n');
        if (publisher)
            *publisher = 0;
        for (char *c = title; *c; c++)
            if (*c == '\n' || *c == '\r')
                *c = ' ';
        if (title[0])
            snprintf(pkv_art_cache[i].name, sizeof(pkv_art_cache[i].name), "%s", title);
    }
    else if (g->generation == 3)
    {
        FILE *f = fopen(g->rom, "rb");
        char header[13] = {0};
        bool ok = f && !fseek(f, 0xa0, SEEK_SET) && fread(header, 1, 12, f) == 12;
        if (f)
            fclose(f);
        if (ok && header[0])
        {
            for (int c = 0; c < 12 && header[c]; c++)
                if ((unsigned char)header[c] < 32 || (unsigned char)header[c] > 126)
                    ok = false;
            if (ok)
                snprintf(pkv_art_cache[i].name, sizeof(pkv_art_cache[i].name), "%s", header);
        }
    }
    return pkv_art_cache[i].loaded ? pkv_art_cache[i].pixels : NULL;
}
PKUI static void pkv_game_name(char *out, size_t n, const pkv_game_t *g)
{
    if (g->slot1)
    {
        snprintf(out, n, "%s", pkv_slot_title[0] ? pkv_slot_title : "Slot-1");
        char *publisher = strrchr(out, '\n');
        if (publisher)
            *publisher = 0;
        for (char *c = out; *c; c++)
            if (*c == '\n' || *c == '\r')
                *c = ' ';
        return;
    }
    pkv_art(g);
    for (unsigned i = 0; i < 4; i++)
        if (!strcmp(pkv_art_cache[i].path, g->rom))
        {
            snprintf(out, n, "%s", pkv_art_cache[i].name);
            return;
        }
    pkv_filename_title(out, n, g);
}
PKUI static bool pkv_job_tick(void) { return pkv_enabled && !pkv_job_cancel; }
PKUI static int pkv_job_thread(void *arg)
{
    (void)arg;
    pkv_job_ok = pkv_job_remote ? pkv_refresh(pkv_job_tick) : pkv_check_local(pkv_job_tick);
    pkv_job_running = false;
    return 0;
}
PKUI static void pkv_job_start(bool remote)
{
    if (!pkv_enabled)
        return;
    if (pkv_job_running)
        return;
    pkv_job_remote = remote;
    pkv_job_cancel = false;
    pkv_job_ok = true;
    pkv_check_progress = 0;
    pkv_error[0] = 0;
    pkv_job_running = true;
    if (cothread_create(pkv_job_thread, NULL, 16384, COTHREAD_DETACHED) < 0)
    {
        pkv_job_running = false;
        pkv_job_ok = false;
        snprintf(pkv_error, sizeof(pkv_error), "Could not start background check");
    }
}
PKUI static void pkv_job_stop(void)
{
    pkv_job_cancel = true;
    while (pkv_job_running)
    {
        ui_idle();
        vb_wait();
    }
}
PKUI static void pkv_cloud_progress(int y)
{
    const char *label = pkv_job_running
                            ? (pkv_job_remote ? "Checking remote saves..." : "Checking local saves...")
                        : !pkv_job_ok                             ? "Check failed - Y to retry"
                        : pkv_remote_cached && !pkv_catalog_known ? "Refresh to list compatible saves"
                        : pkv_remote_cached                       ? "Remote snapshot cached"
                                                                  : "Remote not checked";
    text_mid(top_buf, &ui_font_xs, 128, y, 12, label, C_SOFT);
    if (pkv_job_running)
    {
        pixel_rect(top_buf, 16, y + 15, 224, 7, C_LINE);
        unsigned w = 224 * (pkv_check_progress > 100 ? 100 : pkv_check_progress) / 100;
        if (w)
            pixel_rect(top_buf, 16, y + 15, w, 7, pixel_accent());
        else
            pixel_rect(top_buf, 16 + (tm_ms() / 12) % 208, y + 15, 16, 7, pixel_accent());
    }
}
PKUI static bool pkv_backup_tick(unsigned done, unsigned total)
{
    (void)total;
    pkv_done = done;
    return pkv_ui_tick();
}
PKUI static int pkv_slot_screen(void)
{
    if (!pkv_enabled)
        return 0;
    char name[256];
    pkv_game_name(name, sizeof(name), pkv_games);
    fit(&ui_font_s, name, 220);
    sel_box.h = 0;
    pixel_rect(top_buf, 0, 0, 256, 192, pixel_bg());
    act_header(top_buf, "Slot-1", "READ ONLY");
    text_mid(top_buf, &ui_font_s, 128, 36, 20, name, C_TEXT);
    if (pkv_slot_state == 2)
        draw_rom_icon(top_buf, pkv_slot_pixels, 112, 65);
    text_mid(top_buf, &ui_font_s, 128, 106, 18, "Cartridge backup and upload", C_TEXT);
    text_mid(top_buf, &ui_font_xs, 128, 132, 12, "Cartridge writes are disabled", C_SOFT);
    top_rows(0, 192);
    if (pkv_job_running)
        return pkv_message("Wait for the save check to finish");
    if (!pkv_slot_present || strncmp(pkv_slot_code, "IPK", 3))
        return pkv_message(pkv_slot_present ? "Only HeartGold backup is supported" : "No cartridge inserted");
    row_t rows[2] = {0};
    strcpy(rows[0].label, "Read + backup to SD");
    strcpy(rows[1].label, "Upload to PKVault");
    int count = 2;
    int action = list_run("HeartGold Slot-1", "A: select    B: back", rows, &count, 0, NULL);
    if (action == -2)
        return -2;
    if (action < 0)
        return 0;
    if (action == 1)
    {
#ifdef PKV_READ_ONLY
        return pkv_message("Uploads disabled for this test");
#else
        char filename[256];
        if (!pkv_slot1_filename(pkv_slot_title, filename, sizeof(filename)))
            return pkv_message(pkv_error);
        if (!pkv_url[0])
            return pkv_message("Configure the PKVault server first");
        const char *upload_lines[] = {"Read cartridge and upload as:", filename,
                                      "An existing cloud save will be replaced.",
                                      "A verified SD backup will be kept."};
        int answer = ask("Upload Slot-1 save?", upload_lines, 4, "Cancel", "Upload");
        if (answer == -2)
            return -2;
        if (answer != 1)
            return 0;
        pkv_work("Reading + uploading save...");
        bool ok = pkv_slot1_upload(pkv_slot_code, pkv_slot_title, true, pkv_ui_tick);
        if (polled)
            return -2;
        if (!ok)
            return pkv_message(pkv_error);
        return pkv_message("Upload complete; SD backup kept");
#endif
    }
    const char *lines[] = {"Read HeartGold save twice", "and create a new backup on SD?",
                           "The cartridge will not be modified."};
    int answer = ask("Slot-1 backup", lines, 3, "Back", "Read + backup");
    if (answer == -2)
        return -2;
    if (answer != 1)
        return 0;
    pkv_work("Reading HeartGold save...");
    char path[160];
    bool ok = slot1_backup_heartgold(pkv_slot_code, path, sizeof(path), pkv_error, sizeof(pkv_error),
                                     pkv_backup_tick);
    if (polled)
        return -2;
    if (!ok)
        return pkv_message(pkv_error);
    const char *result[] = {"512 KiB backup verified", "OpenDSi/backups/slot1/", base(path)};
    return ask("Backup complete", result, 3, "OK", NULL);
}
typedef struct
{
    bool remote;
    int index;
} pkv_save_item_t;
PKUI static void pkv_full_path(const char *path);
PKUI static const char *pkv_profile_use(const pkv_profile_t *p)
{
    if (p->file.legacy)
        return "Backup (import first)";
    if (!p->file.exists)
        return p->file.in_use ? (p->file.id == 1 ? "NEW GAME - no save yet" : "ACTIVE SAVE IS MISSING")
                              : "No save file";
    return p->file.in_use ? "IN USE FOR THIS ROM" : "Available on SD";
}
PKUI static const char *pkv_profile_sync(const pkv_profile_t *p)
{
    if (!p->file.exists)
        return "No save yet";
    if (!p->nonblank)
        return "Empty save - upload blocked";
    return pkv_state_name(p->state);
}
PKUI static void pkv_saves_draw(int game, const pkv_save_item_t *items, int count, int cursor, int scroll)
{
    sel_box.h = 0;
    ui_where = 5;
    pkv_game_t *g = pkv_games + game;
    const pkv_save_item_t *item = items + cursor;
    const pkv_remote_t *r = item->remote ? pkv_remotes + item->index : NULL;
    const pkv_profile_t *p = item->remote ? NULL : pkv_profiles + item->index;
    const pkv_remote_t *mirror = NULL;
    if (p && p->state == PKV_SYNCED && p->file.exists)
        for (int i = 0; i < pkv_remote_count; i++)
            if (pkv_remote_compatible(game, i) && pkv_remotes[i].active && pkv_remotes[i].hashed &&
                pkv_remotes[i].id == p->remote_id && pkv_remotes[i].crc == p->crc &&
                pkv_remotes[i].size == p->file.bytes)
            {
                mirror = pkv_remotes + i;
                break;
            }

    pixel_rect(top_buf, 0, 0, 256, 192, pixel_bg());
    act_header(top_buf, "Save details",
               r                      ? "PKVAULT"
               : mirror               ? "SD + PKVAULT"
               : p && !p->file.exists ? "NO SAVE FILE"
                                      : "SD CARD");
    const u16 *icon = pkv_art(g);
    if (icon)
        draw_rom_icon(top_buf, icon, 16, 26);
    char text[256];
    pkv_game_name(text, sizeof(text), g);
    fit(&ui_font_s, text, 178);
    draw_text(top_buf, &ui_font_s, 58, 30, text, C_TEXT, 31);
    draw_text(top_buf, &ui_font_xs, 58, 47,
              r        ? "Candidate for this base game"
              : mirror ? "Same save on SD and PKVault"
                       : "Save profile for this ROM",
              C_SOFT, 31);
    pkv_full_path(r ? r->path : p->file.path);
    if (r)
    {
        snprintf(text, sizeof(text), "OT %s / TID %lu", r->trainer[0] ? r->trainer : "?",
                 (unsigned long)r->tid);
        fit(&ui_font_xs, text, 232);
        text_mid(top_buf, &ui_font_xs, 128, 137, 12, text, C_SOFT);
        snprintf(text, sizeof(text), "%lu:%02lu played / %.10s", (unsigned long)(r->seconds / 3600),
                 (unsigned long)(r->seconds / 60 % 60), r->modified);
        text_mid(top_buf, &ui_font_xs, 128, 153, 12, text, C_SOFT);
        int local = pkv_profile_for_remote(game, item->index);
        text_mid(top_buf, &ui_font_xs, 128, 175, 12,
                 local >= 0  ? "Copy on SD - A: local save actions"
                 : r->active ? "Download keeps the current save active"
                             : "Activate this copy in PKVault first",
                 C_SOFT);
    }
    else
    {
        text_mid(top_buf, &ui_font_xs, 128, 137, 12, pkv_profile_use(p),
                 p->file.in_use ? pixel_accent() : C_TEXT);
        text_mid(top_buf, &ui_font_xs, 128, 153, 12, pkv_profile_sync(p), C_SOFT);
        snprintf(text, sizeof(text), "%lu KiB / profile %u", (unsigned long)(p->file.bytes / 1024),
                 p->file.id);
        if (mirror)
        {
            snprintf(text, sizeof(text), "WEB: %s", base(mirror->path));
            fit(&ui_font_xs, text, 232);
        }
        text_mid(top_buf, &ui_font_xs, 128, 175, 12, p->file.legacy ? "Original backup will be kept" : text,
                 C_SOFT);
    }
    pixel_rect(bot_buf, 0, 0, 256, 192, pixel_bg());
    act_header(bot_buf, "Compatible saves", NULL);
    for (int row = 0; row < 3 && scroll + row < count; row++)
    {
        int i = scroll + row, y = 25 + 44 * row;
        bool selected = i == cursor;
        const pkv_save_item_t *v = items + i;
        const pkv_remote_t *remote = v->remote ? pkv_remotes + v->index : NULL;
        const pkv_profile_t *l = v->remote ? NULL : pkv_profiles + v->index;
        u16 c = selected ? C_WHITE : C_TEXT, soft = selected ? C_WHITE : C_SOFT;
        pixel_panel(bot_buf, 8, y, 240, 42, selected);
        snprintf(text, sizeof(text), "%s", base(remote ? remote->path : l->file.path));
        fit(&ui_font_s, text, 226);
        draw_text(bot_buf, &ui_font_s, 14, y + 3, text, c, 31);
        if (remote)
        {
            snprintf(text, sizeof(text), "WEB %s / %s / %lu", remote->active ? "active" : "duplicate",
                     remote->trainer, (unsigned long)remote->tid);
            fit(&ui_font_xs, text, 226);
            draw_text(bot_buf, &ui_font_xs, 14, y + 17, text, soft, 31);
            int local = pkv_profile_for_remote(game, v->index);
            if (local >= 0)
                snprintf(text, sizeof(text), "ON SD: profile %u / %s", pkv_profiles[local].file.id,
                         pkv_profiles[local].file.in_use ? "in use" : "available");
            else
                snprintf(text, sizeof(text), "%lu:%02lu played / %.10s",
                         (unsigned long)(remote->seconds / 3600), (unsigned long)(remote->seconds / 60 % 60),
                         remote->modified);
        }
        else
        {
            snprintf(text, sizeof(text), "%s / %s", l->state == PKV_SYNCED ? "SD+WEB" : "SD",
                     pkv_profile_use(l));
            fit(&ui_font_xs, text, 226);
            draw_text(bot_buf, &ui_font_xs, 14, y + 17, text, soft, 31);
            snprintf(text, sizeof(text), "SYNC: %s", pkv_profile_sync(l));
        }
        fit(&ui_font_xs, text, 226);
        draw_text(bot_buf, &ui_font_xs, 14, y + 30, text, soft, 31);
    }
    act_button(bot_buf, 7, 165, 86, 25, "Back", false);
    act_button(bot_buf, 99, 165, 150, 25, "Choose save", false);
    top_rows(0, 192);
    bot_rows(0, 192);
}
PKUI static int pkv_local_action(int game, int index, unsigned *select_id)
{
    pkv_profile_t p = pkv_profiles[index];
    if (!p.file.exists)
        return pkv_message(p.file.id == 1 ? "No save yet. Play to create one."
                                          : "Active save is missing on SD");
    row_t rows[3] = {0};
    snprintf(rows[0].label, sizeof(rows[0].label), "%s",
             p.file.legacy   ? "Import backup"
             : p.file.in_use ? "Already in use"
                             : "Use in this ROM");
    strcpy(rows[1].label, p.file.legacy ? "Delete local backup" : "Upload to PKVault");
    strcpy(rows[2].label, "Delete local save");
    int count = p.file.legacy ? 2 : 3;
    int action = list_run("Save actions", "A: select    B: back", rows, &count, 0, NULL);
    if (action == -2)
        return -2;
    if (action < 0)
        return 0;
    if (action == (p.file.legacy ? 1 : 2))
    {
        if (p.file.in_use)
            return pkv_message("Activate another save before deleting");
        if (!p.file.exists)
            return pkv_message("There is no local save to delete");
        char filename[256];
        snprintf(filename, sizeof(filename), "%s", base(p.file.path));
        fit(&ui_font_s, filename, 222);
        const char *lines[] = {filename, "Remove this local save?",
                               "A backup will be kept in:", "OpenDSi/backups/pkvault/"};
        int answer = ask("Delete local save?", lines, 4, "Cancel", "Delete");
        if (answer == -2)
            return -2;
        if (answer != 1)
            return 0;
        pkv_work("Removing local save...");
        char backup[256];
        bool ok = pkv_profile_delete(game, index, backup);
        if (polled)
            return -2;
        return pkv_message(ok ? "Removed; a backup was kept on SD" : pkv_error);
    }
    if (p.file.legacy)
    {
        const char *lines[] = {"Import a copy as a numbered save?", "The original backup will be kept.",
                               "The current save stays active."};
        int answer = ask("Import backup?", lines, 3, "Cancel", "Import");
        if (answer == -2)
            return -2;
        if (answer != 1)
            return 0;
        pkv_work("Importing backup...");
        bool ok = pkv_profile_import(game, index, select_id, pkv_ui_tick);
        if (polled)
            return -2;
        int message = pkv_message(ok ? "Imported; choose it to activate" : pkv_error);
        return !ok && message != -2 ? -3 : message;
    }
    if (!action)
    {
        if (p.file.in_use)
            return pkv_message("This is the save used to play");
        char filename[256];
        snprintf(filename, sizeof(filename), "%s", base(p.file.path));
        fit(&ui_font_s, filename, 222);
        const char *lines[] = {"Use this save to play:", filename,
                               p.file.exists ? "Only the ROM filename will change."
                                             : "A new game will start on next launch.",
                               "Other saves stay in place."};
        int answer = ask("Activate save?", lines, 4, "Cancel", "Use save");
        if (answer == -2)
            return -2;
        if (answer != 1)
            return 0;
        char previous[256];
        snprintf(previous, sizeof(previous), "%s", pkv_games[game].rom);
        pkv_work("Activating save...");
        bool ok = pkv_profile_activate(game, index, ui_profile_references, pkv_ui_tick);
        // Renaming the ROM cannot change its banner. Keep the existing art too.
        if (ok)
            for (unsigned i = 0; i < 4; i++)
                if (!strcmp(pkv_art_cache[i].path, previous))
                    snprintf(pkv_art_cache[i].path, 256, "%s", pkv_games[game].rom);
        if (polled)
            return -2;
        // A failed switch may have a recovery journal. Leave this session so
        // the next entry recovers and reads the actual active filename.
        int message = pkv_message(ok ? "Selected save is now in use" : pkv_error);
        return !ok && message != -2 ? -3 : message;
    }
#ifdef PKV_READ_ONLY
    return pkv_message("Uploads disabled for this test");
#else
    if (!p.file.exists || !p.nonblank)
        return pkv_message("There is no valid save to upload");
    char name[256];
    snprintf(name, sizeof(name), "%s", base(p.file.path));
    fit(&ui_font_s, name, 222);
    const char *lines[] = {"Upload local save as:", name, "PKVault chooses its active copy.",
                           "The save used to play stays unchanged."};
    int answer = ask("Upload save?", lines, 4, "Cancel", "Upload");
    if (answer == -2)
        return -2;
    if (answer != 1)
        return 0;
    pkv_work("Uploading selected save...");
    bool ok = pkv_profile_upload(game, index, pkv_ui_tick);
    if (polled)
        return -2;
    return pkv_message(ok ? "Uploaded; active ROM save unchanged" : pkv_error);
#endif
}
PKUI static int pkv_game_screen(int game)
{
    if (!pkv_enabled)
        return 0;
    if (pkv_games[game].slot1)
        return pkv_slot_screen();
    if (pkv_job_running)
        return pkv_message("Wait for the save check to finish");
    char path[256];
    snprintf(path, sizeof(path), "%s", pkv_games[game].rom);
    if (!ui_prepare_game(path, sizeof(path)))
        return polled ? -2 : 0;
    pkv_work("Reading save profiles...");
    if (!pkv_profiles_open(game, pkv_ui_tick))
    {
        int result = polled ? -2 : pkv_message(pkv_error);
        pkv_profiles_close();
        return result;
    }
    int cursor = 0, scroll = 0, result = 0, count = 0;
    bool rebuild = true, redraw = true;
    unsigned select_id = 0;
    pkv_save_item_t *items = NULL;
    for (;;)
    {
        if (rebuild)
        {
            free(items);
            items = calloc(pkv_profile_count + pkv_remote_count + 1, sizeof(*items));
            if (!items)
            {
                result = pkv_message("Not enough memory");
                break;
            }
            count = 0;
            for (int i = 0; i < pkv_profile_count; i++)
            {
                // The unsuffixed default can exist as metadata without a file.
                // Keep a missing CURRENT profile visible, never an inactive ghost.
                if (!pkv_profiles[i].file.exists && !pkv_profiles[i].file.in_use)
                    continue;
                items[count++] = (pkv_save_item_t){false, i};
                if (select_id && pkv_profiles[i].file.id == select_id && !pkv_profiles[i].file.legacy)
                    cursor = count - 1;
            }
            for (int i = 0; i < pkv_remote_count; i++)
                if (pkv_remote_compatible(game, i))
                {
                    int local = pkv_profile_for_remote(game, i);
                    if (local >= 0 && pkv_profiles[local].state == PKV_SYNCED &&
                        pkv_profiles[local].remote_id == pkv_remotes[i].id)
                        continue; // One save, two locations; never display a second active profile.
                    items[count++] = (pkv_save_item_t){true, i};
                }
            if (cursor >= count)
                cursor = count - 1;
            if (cursor < 0)
                cursor = 0;
            if (cursor < scroll)
                scroll = cursor;
            if (cursor >= scroll + 3)
                scroll = cursor - 2;
            select_id = 0;
            rebuild = false;
            redraw = true;
        }
        if (redraw)
        {
            pkv_saves_draw(game, items, count, cursor, scroll);
            redraw = false;
        }
        ui_idle();
        vb_wait();
        keys_read();
        if (polled)
        {
            result = -2;
            break;
        }
        if (kd & KEY_B)
            break;
        int old = cursor;
        if (kr & KEY_UP)
            cursor = (cursor + count - 1) % count;
        if (kr & KEY_DOWN)
            cursor = (cursor + 1) % count;
        bool open = kd & KEY_A;
        if (kd & KEY_TOUCH)
        {
            touchPosition t;
            touchRead(&t);
            if (t.py >= 165)
            {
                if (t.px < 93)
                    break;
                open = true;
            }
            else if (t.py >= 25 && t.py < 157)
            {
                int row = scroll + (t.py - 25) / 44;
                if (row < count)
                {
                    open = row == cursor;
                    cursor = row;
                }
            }
        }
        if (cursor < scroll)
            scroll = cursor;
        if (cursor >= scroll + 3)
            scroll = cursor - 2;
        if (cursor != old)
            redraw = true;
        if (!open)
            continue;
        pkv_save_item_t item = items[cursor];
        if (item.remote)
        {
            if (!pkv_remotes[item.index].active)
            {
                result = pkv_message("Activate this copy in PKVault.");
                if (result == -2)
                    break;
                redraw = true;
                continue;
            }
            int local = pkv_profile_for_remote(game, item.index);
            if (local >= 0)
            {
                // A visible row index can differ from the backend profile index
                // after filtering nonexistent inactive defaults.
                for (int row = 0; row < count; row++)
                    if (!items[row].remote && items[row].index == local)
                    {
                        cursor = row;
                        break;
                    }
                if (cursor < scroll)
                    scroll = cursor;
                if (cursor >= scroll + 3)
                    scroll = cursor - 2;
                pkv_saves_draw(game, items, count, cursor, scroll);
                result = pkv_local_action(game, local, &select_id);
                if (result == -2 || result == -3)
                    break;
                rebuild = true;
                continue;
            }
            const char *lines[] = {"Download as an available local save?", "It will not be activated.",
                                   "Base-game match; check hacks carefully."};
            int answer = ask("Download candidate?", lines, 3, "Cancel", "Download");
            if (answer == -2)
            {
                result = -2;
                break;
            }
            if (answer != 1)
            {
                redraw = true;
                continue;
            }
            pkv_work("Downloading selected save...");
            bool ok = pkv_profile_download(game, item.index, &select_id, pkv_ui_tick);
            if (polled)
            {
                result = -2;
                break;
            }
            result = pkv_message(ok ? "Downloaded; choose it to activate" : pkv_error);
            if (!ok && result != -2)
                result = -3;
        }
        else
            result = pkv_local_action(game, item.index, &select_id);
        if (result == -2 || result == -3)
            break;
        rebuild = true;
    }
    pkv_profiles_close();
    free(items);
    return result;
}
#define PKV_ROWS 3
#define PKV_ROW_H 44
// Wrap the full path, preserving every character instead of applying ellipsis.
PKUI static void pkv_full_path(const char *path)
{
    char line[256];
    int row = 0;
    while (*path && row < 7)
    {
        unsigned n = 0;
        line[0] = 0;
        while (path[n] && n < sizeof(line) - 1)
        {
            line[n] = path[n];
            line[n + 1] = 0;
            if (n && text_w(&ui_font_xs, line) > 232)
            {
                line[n] = 0;
                break;
            }
            n++;
        }
        draw_text(top_buf, &ui_font_xs, 12, cap_y(&ui_font_xs, 63 + row * 10, 10), line, C_SOFT, 31);
        path += n;
        row++;
    }
}
PKUI static void pkv_list_draw(int cursor, int scroll)
{
    sel_box.h = 0;
    ui_where = 5;
    pixel_rect(top_buf, 0, 0, 256, 192, pixel_bg());
    act_header(top_buf, "PKVault", "SAVE SYNC");
    if (pkv_count)
    {
        pkv_game_t *g = pkv_games + cursor;
        const u16 *icon = pkv_art(g);
        if (icon)
            draw_rom_icon(top_buf, icon, 16, 26);
        else
            text_mid(top_buf, &ui_font_xs, 32, 26, 32, g->slot1 ? "SLOT1" : "GBA", C_SOFT);
        char name[256];
        pkv_game_name(name, sizeof(name), g);
        fit(&ui_font_s, name, 178);
        draw_text(top_buf, &ui_font_s, 58, 30, name, C_TEXT, 31);
        pkv_full_path(g->slot1 ? "slot-1" : g->rom);
        text_mid(top_buf, &ui_font_s, 128, 136, 18, pkv_list_status(g), C_TEXT);
    }
    else
        text_mid(top_buf, &ui_font_s, 128, 65, 20, "No Pokemon games found", C_SOFT);
    pkv_cloud_progress(156);
    pixel_rect(bot_buf, 0, 0, 256, 192, pixel_bg());
    act_header(bot_buf, "Local games", NULL);
    for (int row = 0; row < PKV_ROWS && scroll + row < pkv_count; row++)
    {
        int i = scroll + row, y = 25 + row * PKV_ROW_H;
        pkv_game_t *g = pkv_games + i;
        bool selected = i == cursor;
        pixel_panel(bot_buf, 8, y, 240, 42, selected);
        const u16 *icon = pkv_art(g);
        if (icon)
            draw_rom_icon(bot_buf, icon, 14, y + 5);
        else
            text_mid(bot_buf, &ui_font_xs, 30, y + 5, 32, g->slot1 ? "SLOT1" : "GBA",
                     selected ? C_WHITE : C_SOFT);
        char name[256];
        pkv_game_name(name, sizeof(name), g);
        fit(&ui_font_s, name, 181);
        draw_text(bot_buf, &ui_font_s, 55, y + 3, name, selected ? C_WHITE : C_TEXT, 31);
        char filename[256];
        snprintf(filename, sizeof(filename), "%s", g->slot1 ? "slot-1" : base(g->rom));
        fit(&ui_font_xs, filename, 181);
        draw_text(bot_buf, &ui_font_xs, 55, y + 17, filename, selected ? C_WHITE : C_SOFT, 31);
        draw_text(bot_buf, &ui_font_xs, 55, y + 30, pkv_list_status(g), selected ? C_WHITE : C_SOFT, 31);
    }
    act_button(bot_buf, 7, 165, 86, 25, "Back", false);
    act_button(bot_buf, 99, 165, 150, 25, "Y: Refresh", false);
    top_rows(0, 192);
    bot_rows(0, 192);
}
PKUI static int ui_pkvault(void)
{
    if (!pkv_enabled)
        return UI_BACK;
    // This phase uses the SD only. Even with no URL or no Wi-Fi, local games are visible.
    memset(pkv_art_cache, 0, sizeof(pkv_art_cache));
    pkv_art_next = 0;
    pkv_work("Finding local Pokemon games...");
    if (!pkv_catalog_open(pkv_ui_tick))
    {
        if (polled)
            return UI_POLL;
        pkv_message(pkv_error);
        return UI_BACK;
    }
    if (!pkv_slot_update())
    {
        pkv_message(pkv_error);
        return UI_BACK;
    }
    int cursor = 0, scroll = 0;
    pkv_job_ok = true;
    pkv_list_draw(cursor, scroll);
    vb_wait();
    vb_wait();
    // One automatic cloud snapshot per configured server. All subsequent refreshes are explicit.
    if (!pkv_remote_cached && pkv_url[0])
        pkv_job_start(true);
    else
        pkv_job_start(false);
    bool redraw = true;
    uint32_t repaint = 0;
    for (;;)
    {
        if (!pkv_job_running && pkv_slot_present != slot1_present())
        {
            pkv_slot_update();
            redraw = true;
        }
        if (redraw || tm_ms() - repaint >= 150)
        {
            pkv_list_draw(cursor, scroll);
            redraw = false;
            repaint = tm_ms();
        }
        ui_idle();
        vb_wait();
        keys_read();
        if (polled)
        {
            pkv_job_stop();
            return UI_POLL;
        }
        bool refresh = kd & KEY_Y, open = kd & KEY_A;
        if (kd & KEY_B)
        {
            pkv_job_stop();
            return UI_BACK;
        }
        int old = cursor;
        if (pkv_count && (kr & KEY_UP))
            cursor = (cursor + pkv_count - 1) % pkv_count;
        if (pkv_count && (kr & KEY_DOWN))
            cursor = (cursor + 1) % pkv_count;
        if (kd & KEY_TOUCH)
        {
            touchPosition t;
            touchRead(&t);
            if (t.py >= 165)
            {
                if (t.px < 93)
                {
                    pkv_job_stop();
                    return UI_BACK;
                }
                refresh = true;
            }
            else if (t.py >= 25 && t.py < 25 + PKV_ROWS * PKV_ROW_H)
            {
                int row = scroll + (t.py - 25) / PKV_ROW_H;
                if (row < pkv_count)
                {
                    open = row == cursor;
                    cursor = row;
                }
            }
        }
        if (cursor < scroll)
            scroll = cursor;
        if (cursor >= scroll + PKV_ROWS)
            scroll = cursor - PKV_ROWS + 1;
        if (old != cursor)
            redraw = true;
        if (refresh && !pkv_job_running)
        {
            pkv_work("Refreshing local games...");
            if (pkv_scan(pkv_ui_tick))
            {
                memset(pkv_art_cache, 0, sizeof(pkv_art_cache));
                pkv_art_next = 0;
                if (!pkv_slot_update())
                {
                    pkv_message(pkv_error);
                    return UI_BACK;
                }
                cursor = scroll = 0;
                pkv_list_draw(cursor, scroll);
                pkv_job_start(true);
            }
            else if (!polled)
                pkv_message(pkv_error);
            redraw = true;
            open = false;
        }
        if (open && pkv_count)
        {
            if (pkv_game_screen(cursor) == -2)
            {
                pkv_job_stop();
                return UI_POLL;
            }
            redraw = true;
        }
    }
}
#undef PKUI
