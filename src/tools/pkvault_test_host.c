#include "pkvault.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#define ROOT PKV_TEST_ROOT
static int slot_backup_fail, slot_backup_calls;
bool slot1_backup_heartgold(const char *code, char *path, unsigned n, char *error, unsigned en,
                           bool (*tick)(unsigned, unsigned))
{
    (void)code;
    slot_backup_calls++;
    if (slot_backup_fail == 1 || (tick && !tick(4096, 1048576)))
    {
        snprintf(error, en, "Simulated backup failure");
        return false;
    }
    snprintf(path, n, ROOT "/verified-slot1.sav");
    FILE *f = fopen(path, "wb"); assert(f);
    if (slot_backup_fail != 2)
        for (unsigned i = 0; i < 524288; i++) fputc(0x44, f);
    fclose(f);
    return true;
}
static void save(unsigned c)
{
    FILE *f = fopen(ROOT "/roms/nds/Pokemon HeartGold Version.sav", "wb");
    assert(f);
    for (unsigned i = 0; i < 524288; i++)
        fputc(c, f);
    fclose(f);
}
static unsigned first(const char *p)
{
    FILE *f = fopen(p, "rb");
    assert(f);
    int c = fgetc(f);
    fclose(f);
    return c;
}
static void mode(const char *s)
{
    FILE *f = fopen(ROOT "/mode", "w");
    assert(f);
    fputs(s, f);
    fclose(f);
}
static int request_count(void)
{
    FILE *f = fopen(ROOT "/requests.log", "r");
    if (!f)
        return 0;
    int n = 0, c;
    while ((c = fgetc(f)) != EOF)
        if (c == '\n')
            n++;
    fclose(f);
    return n;
}
static bool cancel(void) { return false; }
int main(int argc, char **argv)
{
    assert(argc == 2);
    snprintf(pkv_url, sizeof(pkv_url), "http://127.0.0.1:%s/pv/#/storage", argv[1]);
    pkv_enabled = true;
    assert(!pkv_url_valid("https://127.0.0.1") && !pkv_url_valid("http://127.0.0.1:0"));
    assert(pkv_url_valid(pkv_url));
    assert(pkv_scan(NULL) && pkv_count == 1);
    // Discovery is persisted even across frees/restarts. A changed folder is ignored until refresh.
    assert(rename(ROOT "/roms/nds/Pokemon HeartGold Version.nds", ROOT "/hidden.nds") == 0);
    pkv_forget();
    assert(pkv_catalog_open(NULL) && pkv_count == 1);
    assert(pkv_scan(NULL) && pkv_count == 0);
    pkv_forget();
    assert(pkv_catalog_open(NULL) && pkv_count == 0); // empty catalog is valid
    assert(rename(ROOT "/hidden.nds", ROOT "/roms/nds/Pokemon HeartGold Version.nds") == 0);
    assert(pkv_catalog_open(NULL) && pkv_count == 0);
    assert(pkv_scan(NULL) && pkv_count == 1);
    assert(!pkv_scan(cancel) && pkv_count == 1); // cancellation preserves previous discovery
    assert(pkv_refresh(NULL));
    assert(pkv_games[0].state == PKV_SYNCED);
    assert(pkv_remote_cached);
    int requests = request_count();
    pkv_forget();
    assert(pkv_catalog_open(NULL));
    assert(pkv_remote_cached);
    assert(pkv_check_local(NULL));
    assert(pkv_games[0].state == PKV_SYNCED);
    assert(request_count() == requests); // persistent cache and local comparison issue no HTTP requests
    save(0x44);
    pkv_local_check();
    assert(pkv_state(pkv_games[0].rom) == PKV_DIFFERENT);
    assert(pkv_transfer(0, true, NULL));
    assert(pkv_games[0].state == PKV_SYNCED);
    save(0x33);
    pkv_local_check();
    assert(pkv_transfer(0, false, NULL));
    assert(first(ROOT "/roms/nds/Pokemon HeartGold Version.sav") == 0x44);
    assert(first(ROOT "/roms/nds/Pokemon HeartGold Version.sav.pkv-0.bak") == 0x33);
    assert(pkv_games[0].state == PKV_SYNCED);
    const char *failures[] = {"truncated", "html", "wrongsize", "busy"};
    for (unsigned i = 0; i < 4; i++)
    {
        mode(failures[i]);
        assert(!pkv_transfer(0, false, NULL));
        assert(first(ROOT "/roms/nds/Pokemon HeartGold Version.sav") == 0x44);
        assert(access(ROOT "/pkvault-download.part", F_OK) != 0);
    }
    mode("normal");
    assert(!pkv_transfer(0, false, cancel));
    assert(first(ROOT "/roms/nds/Pokemon HeartGold Version.sav") == 0x44);
    mode("duplicate");
    assert(pkv_refresh(NULL));
    assert(pkv_games[0].state == PKV_AMBIGUOUS);
    assert(!pkv_transfer(0, true, NULL));
    mode("missing");
    assert(pkv_refresh(NULL) && pkv_games[0].state == PKV_LOCAL_ONLY);
    assert(pkv_transfer(0, true, NULL));
    assert(pkv_games[0].state == PKV_SYNCED); // upload rechecks the server-selected active copy
    assert(pkv_refresh(NULL));
    assert(pkv_games[0].state == PKV_SYNCED);
    mode("normal");
    unlink(ROOT "/roms/nds/Pokemon HeartGold Version.sav");
    assert(pkv_refresh(NULL) && pkv_games[0].state == PKV_CLOUD_ONLY);
    assert(pkv_transfer(0, false, NULL));
    assert(pkv_slot1_set("IPKE") && pkv_count == 2 && pkv_games[0].slot1);
    assert(pkv_slot1_set("IPKE") && pkv_count == 2);
    requests = request_count();
    assert(!pkv_transfer(0, true, NULL) && !pkv_transfer(0, false, NULL));
    assert(request_count() == requests); // Slot-1 cannot upload/download, even through the client API.
    assert(pkv_check_local(NULL) && pkv_refresh(NULL));
    assert(pkv_games[0].slot1 && !pkv_games[0].cloud && !pkv_games[0].remote_known);
    char filename[256];
    assert(pkv_slot1_filename("Pokemon\nHeartGold Version\nNintendo", filename, sizeof(filename)));
    assert(!strcmp(filename, "Pokemon HeartGold Version.sav"));
    assert(pkv_slot1_filename("Different Game\nPublisher", filename, sizeof(filename)));
    assert(!strcmp(filename, "Different Game.sav")); // never a hardcoded HeartGold filename
    assert(!pkv_slot1_filename("", filename, sizeof(filename)));
    requests = request_count();
    slot_backup_fail = 1;
    assert(!pkv_slot1_upload("IPKE", "Pokemon HeartGold Version\nNintendo", true, NULL));
    assert(request_count() == requests); // failed fresh read never reaches network
    slot_backup_fail = 0;
    assert(!pkv_slot1_upload("IPKE", "Pokemon HeartGold Version\nNintendo", true, cancel));
    assert(request_count() == requests);
    assert(!pkv_slot1_upload("IPGE", "Different Game", true, NULL));
    assert(!pkv_slot1_upload("IPKE", "Pokemon HeartGold Version\nNintendo", false, NULL));
    assert(strstr(pkv_error, "Confirm replacement"));
    mode("duplicate");
    assert(!pkv_slot1_upload("IPKE", "Pokemon HeartGold Version\nNintendo", true, NULL));
    assert(strstr(pkv_error, "Duplicate"));
    mode("wronggen");
    assert(!pkv_slot1_upload("IPKE", "Pokemon HeartGold Version\nNintendo", true, NULL));
    assert(strstr(pkv_error, "generation"));
    mode("normal");
    slot_backup_fail = 2;
    assert(!pkv_slot1_upload("IPKE", "Pokemon HeartGold Version\nNintendo", true, NULL));
    slot_backup_fail = 0;
    assert(pkv_slot1_upload("IPKE", "Pokemon\nHeartGold Version\nNintendo", true, NULL));
    assert(first(ROOT "/verified-slot1.sav") == 0x44); // backup retained after upload
    assert(pkv_games[0].slot1 && !pkv_games[0].cloud); // cartridge restore remains blocked
    pkv_forget();
    assert(pkv_catalog_open(NULL) && pkv_count == 1 && !pkv_games[0].slot1);
    strcpy(pkv_url, "http://127.0.0.1:4321");
    assert(pkv_config_save());
    pkv_forget();
    puts("PASS: persistent remote cache, zero-request local reopen, manual refresh, chunked API, byte-exact "
         "sync, multipart upload, backup, missing copies, cancellation, bad "
         "content, truncation, HTTP 403, duplicate names and URL validation");
    return 0;
}
