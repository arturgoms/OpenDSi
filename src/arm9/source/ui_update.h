// OpenDSi UI, fourth part (included by ui.c): the update button of the home screen and the update screen. The work: update.c.
static void upd_icon(u16 *fb, box_t b, bool sel, u16 c)               // an arrow down into a tray, and a red mark
{
    pixel_panel(fb, b.x, b.y, b.w, b.h, sel);
    pixel_symbol(fb, 6, b.x + 8, b.y + 5, 1, c);
    pixel_rect(fb, b.x + b.w - 7, b.y + 4, 4, 4, RGB(29,5,5));
}
static void upd_page(const char *l)
{
    const char *ln[] = { l, "", "", "Do not turn the DSi off." };
    msg_page("Update", ln, 4);
}
static const char *const upd_errors[] = { "", "No Wi-Fi connection. Try again.", "HTTPS connection failed.", "The file is not there. Try again later.", "The SD card did not take the file.", "The file is damaged. Try again.", "The update signature is invalid.", "You stopped it." };
static int ui_update(bool test)                                          // -2: work for the caller, else 0
{
    char a[48], b[48]; const char *l[] = { a, b, "Your games and saves stay." };
    snprintf(a, sizeof(a), "Version %s is available.", upd_ver); snprintf(b, sizeof(b), "You have version %s.", OPENUI_VERSION);
    if (!test) { int r = ask("Update", l, 3, "Update now", "Later"); if (r) return r == -2 ? -2 : 0; }
    snprintf(a, sizeof(a), "Loading version %s...", upd_ver);
    upd_page("Connecting to Wi-Fi..."); u_button("Cancel"); upd_install();
    for (int was = -1, st = UPS_CONNECT; upd_state != UPS_DONE && upd_state != UPS_FAIL;) {
        for (int i = 0; i < 8; i++) cothread_yield();
        vb_wait(); top_tick(); crash_poll(); keys_read();
        if ((st == UPS_CONNECT || st == UPS_LOAD) && u_pressed()) { upd_stop(); continue; }
        if (upd_state != st) {
            st = upd_state;
            if (st == UPS_LOAD) { upd_page(a); u_button("Cancel"); was = -1; }
            if (st == UPS_CHECK) { upd_page("Checking the file..."); was = -1; }
        }
        if (st == UPS_CONNECT) continue;
        int p = st == UPS_CHECK ? 180 : upd_size ? (int)(upd_got / 256 * 180 / (upd_size / 256 + 1)) : 0;
        if (p != was) { was = p; rfill(bot_buf, 38, 84, 180, 10, 5, C_PALE, 31); if (p > 9) rfill(bot_buf, 38, 84, p, 10, 5, C_CYAN, 31); bot_rows(82, 96); }
    }
    if (upd_state == UPS_DONE) {
        static const char *const ok[] = { "The new version is installed.", "The DSi restarts now." };
        msg_page("Update", ok, 2); for (int i = 0; i < 60; i++) { vb_wait(); crash_poll(); }
        BOOTLOG("UPDATE", "restart version=%s", upd_ver); tm_flush();
        ui_restart_self(); systemReboot(); for (;;) { crash_main_beat++; swiWaitForVBlank(); }
    }
    const char *f[] = { "OpenDSi is not changed.", upd_errors[upd_err & 7] };
    return test ? 0 : ask("Update", f, 2, "OK", NULL) == -2 ? -2 : 0;
}
__attribute__((noinline, section(".latez"))) static int ui_check_updates(void)
{
    if (upd_busy()) {
        const char *const l[] = { "Already checking for updates.", "Try again in a moment." };
        return ask("Update", l, 2, "OK", NULL) == -2 ? -2 : 0;
    }
    if (!upd_check_now(self_path)) {
        const char *const l[] = { "Update check could not start." };
        return ask("Update", l, 1, "OK", NULL) == -2 ? -2 : 0;
    }
    const char *const checking[] = { "Checking for updates..." };
    msg_page("Update", checking, 1);
    u_button("Cancel");
    while (upd_busy()) {
        vb_wait(); top_tick(); crash_poll(); keys_read();
        if (u_pressed()) { upd_stop(); return 0; }
    }
    if (upd_err) {
        const char *const l[] = { "Could not check for updates.", upd_errors[upd_err & 7] };
        return ask("Update", l, 2, "OK", NULL) == -2 ? -2 : 0;
    }
    if (upd_state == UPS_NEW) return ui_update(false);
    const char *const current[] = { "You are up to date.", "OpenUI " OPENUI_VERSION };
    return ask("Update", current, 2, "OK", NULL) == -2 ? -2 : 0;
}
static void test_update(void)                                         // UITEST 4: as if the player presses the button
{
    ui_video(); polled = false; top_home(); clock_start(); upd_check(self_path); home_bot(0);
    for (u32 t = tm_ms(); upd_state != UPS_NEW && tm_ms() - t < 60000;) { ui_idle(); vb_wait(); top_tick(); }
    BOOTLOG("UITEST", "update state=%d version=%s", upd_state, upd_ver); tm_flush();
    if (upd_state == UPS_NEW) { home_bot(0); for (int i = 0; i < 90; i++) { ui_idle(); vb_wait(); } ui_update(true); BOOTLOG("UITEST", "update error=%d", upd_err); tm_flush(); }
    ui_close();
}
