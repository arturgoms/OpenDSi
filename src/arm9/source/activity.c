#include <nds.h>
#include <nds/disc_io.h>
#include "activity.h"
#include "save_profiles.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include "telemetry.h"

#ifdef __arm__
#define COLD __attribute__((noinline, section(".latez")))
#else
#define COLD
#endif
static bool active;
static uint32_t last_checkpoint;
bool activity_track_nds;

COLD bool activity_valid(const activity_record_t *r)
{
    return r->magic == ACTIVITY_MAGIC && r->kind >= ACT_GBA && r->kind <= ACT_EXTERNAL &&
        r->state <= ACT_CONFIRMED && r->seconds_check == ~r->seconds &&
        memchr(r->path, 0, sizeof(r->path)) && memchr(r->title, 0, sizeof(r->title)) && r->path[0];
}
COLD bool activity_pending(activity_record_t *r)
{
    FILE *f = fopen(ACTIVITY_PENDING, "rb");
    if (!f) return false;
    bool ok = fread(r, sizeof(*r), 1, f) == 1 && activity_valid(r);
    fclose(f);
    return ok;
}
COLD static bool write_pending(const activity_record_t *r)
{
    FILE *f = fopen(ACTIVITY_PENDING, "r+b");
    if (!f) f = fopen(ACTIVITY_PENDING, "wb");
    if (!f) return false;
    bool ok = fwrite(r, sizeof(*r), 1, f) == 1 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (fclose(f)) ok = false;
    return ok;
}
COLD static bool append_record(const activity_record_t *r)
{
    FILE *f = fopen(ACTIVITY_LOG, "r+b");
    if (!f) f = fopen(ACTIVITY_LOG, "w+b");
    if (!f) return false;
    bool ok = fseek(f, 0, SEEK_END) == 0;
    long end = ok ? ftell(f) : -1;
    if (end < 0) ok = false;
    if (ok) {
        long pos = end - end % (long)sizeof(*r);
        activity_record_t last;
        // A reset between appending and removing the pending file must not double count.
        if (pos >= (long)sizeof(*r) && !fseek(f, pos - sizeof(*r), SEEK_SET) &&
            fread(&last, sizeof(last), 1, f) == 1 && activity_valid(&last) &&
            last.id == r->id && last.started == r->started && !strcmp(last.path, r->path)) {
            fclose(f); return true;
        }
        ok = fseek(f, pos, SEEK_SET) == 0 && fwrite(r, sizeof(*r), 1, f) == 1 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    }
    if (fclose(f)) ok = false;
    return ok;
}
COLD bool activity_begin(unsigned kind, const char *path, const char *title)
{
    activity_record_t r;
    if (activity_pending(&r)) return false;
    memset(&r, 0, sizeof(r));
    r.magic = ACTIVITY_MAGIC; r.kind = kind; r.started = (uint32_t)time(NULL);
    r.id = (uint32_t)rand() ^ tm_us(); r.seconds_check = ~0u;
    snprintf(r.path, sizeof(r.path), "%s", path);
    if(kind!=ACT_SLOT){uint8_t hash[32];if(sp_cached_identity(path,hash)){memcpy(r.reserved,"RID2",4);memcpy(r.reserved+4,hash,32);}}
    snprintf(r.title, sizeof(r.title), "%s", title ? title : "");
    last_checkpoint = 0;
    active = write_pending(&r);
    return active;
}
COLD static bool valid_gamecode(const char *code)
{
    for (int i = 0; i < 4; i++) if (!((code[i] >= 'A' && code[i] <= 'Z') || (code[i] >= '0' && code[i] <= '9'))) return false;
    return true;
}

COLD static bool pico_name(const char *s)
{
    for (; *s; s++) if (!strncasecmp(s, "dspico", 6) || !strncasecmp(s, "ds pico", 7)) return true;
    return false;
}

COLD void activity_slot_code(const char *gamecode, const char *header, const char *banner, char code[5])
{
    code[0] = 0;
    // DSPI is the upstream hybrid bootloader's code; WRFU is the exploited
    // tester title used by the alternate DSpico firmware.
    if (!memcmp(gamecode, "DSPI", 4) || !memcmp(gamecode, "WRFU", 4) || pico_name(header) || pico_name(banner)) memcpy(code, "DSPI", 5);
    else if (valid_gamecode(gamecode)) { memcpy(code, gamecode, 4); code[4] = 0; }
}

COLD void activity_game_key(const activity_record_t *r, char *out, size_t size)
{
    const char *code = (const char *)r->reserved + ACT_SLOT_TAG_OFFSET + 4;
    if (r->kind == ACT_SLOT && !memcmp(r->reserved + ACT_SLOT_TAG_OFFSET, ACT_SLOT_TAG, 4) &&
        valid_gamecode(code))
        snprintf(out, size, "slot1:%.4s", code);
    else if (r->kind != ACT_SLOT && (!memcmp(r->reserved, "RID1", 4) || !memcmp(r->reserved, "RID2", 4)))
    {
        char hex[65];
        sp_hex(r->reserved + 4, hex);
        snprintf(out, size, !memcmp(r->reserved, "RID2", 4) ? "romq1:%s" : "sha256:%s", hex);
    }
    else
        snprintf(out, size, "%s", r->path);
}

// Upgrade path-based and old full-hash records for the selected filename family.
// Preserve current sampled-ID records, including records of a replaced ROM.
COLD static bool activity_needs_identity(const activity_record_t *r, const char *path,
                                         const sp_family_t *family)
{
    if (!activity_valid(r) || r->kind == ACT_SLOT || !memcmp(r->reserved, "RID2", 4))
        return false;
    if (!strcmp(r->path, path))
        return true;
    if (!family)
        return false;
    size_t n = strlen(family->stem);
    if (strncasecmp(r->path, family->stem, n) || r->path[n] != '.')
        return false;
    sp_family_t a;
    return sp_family(r->path, &a) && !strcasecmp(a.stem, family->stem) && !strcasecmp(a.ext, family->ext);
}
COLD bool activity_link_rom(const char *path, const uint8_t hash[32])
{
    FILE *in = sp_open_read(ACTIVITY_LOG);
    if (!in)
        return errno == ENOENT;
    activity_record_t r;
    sp_family_t family;
    bool have_family = sp_family(path, &family);
    bool needed = false;
    while (fread(&r, sizeof(r), 1, in) == 1)
    {
        if (activity_needs_identity(&r, path, have_family ? &family : NULL))
        {
            needed = true;
            break;
        }
        cothread_yield();
    }
    if (ferror(in))
    {
        fclose(in);
        return false;
    }
    if (!needed)
    {
        fclose(in);
        return true;
    }
    rewind(in);
    FILE *out = fopen(ACTIVITY_LOG ".profile-tmp", "wb");
    if (!out)
    {
        fclose(in);
        return false;
    }
    size_t n;
    bool ok = true;
    while ((n = fread(&r, 1, sizeof(r), in)))
    {
        if (n == sizeof(r) && activity_needs_identity(&r, path, have_family ? &family : NULL))
        {
            memcpy(r.reserved, "RID2", 4);
            memcpy(r.reserved + 4, hash, 32);
        }
        if (fwrite(&r, 1, n, out) != n)
        {
            ok = false;
            break;
        }
        cothread_yield();
    }
    if (ferror(in))
        ok = false;
    fclose(in);
    if (fflush(out) || fsync(fileno(out)))
        ok = false;
    if (fclose(out))
        ok = false;
    if (ok)
        ok = sp_replace(ACTIVITY_LOG ".profile-tmp", ACTIVITY_LOG);
    if (!ok)
        remove(ACTIVITY_LOG ".profile-tmp");
    return ok;
}

// Rewrite whole sectors; keep a backup and restore it if the final rename fails.
COLD bool activity_remove_game(unsigned kind, const char *key, const char *path)
{
    if (!key || !key[0] || active)
        return false;
    char backup[128];
    unsigned i;
    for (i = 0; i < 100; i++) {
        snprintf(backup, sizeof(backup), ACTIVITY_LOG ".before-remove-%u", i);
        if (access(backup, F_OK) != 0) break;
    }
    if (i == 100) return false;
    FILE *in = fopen(ACTIVITY_LOG, "rb");
    if (!in) return false;
    FILE *out = fopen(ACTIVITY_LOG ".remove-tmp", "wb");
    if (!out) { fclose(in); return false; }
    activity_record_t r;
    char record_key[256];
    size_t n;
    bool ok = true;
    while ((n = fread(&r, 1, sizeof(r), in)) != 0) {
        if (n == sizeof(r) && activity_valid(&r)) {
            bool nds_family = kind == ACT_NDS || kind == ACT_EXTERNAL;
            bool kind_match = nds_family
                ? (r.kind == ACT_NDS || r.kind == ACT_EXTERNAL)
                : r.kind == kind;
            if (kind_match) {
                activity_game_key(&r, record_key, sizeof(record_key));
                if (!strcmp(record_key, key) ||
                    (r.kind != ACT_SLOT && path && !strcmp(r.path, path))) continue;
            }
        }
        if (fwrite(&r, 1, n, out) != n) { ok = false; break; }
        cothread_yield();
    }
    if (ferror(in)) ok = false;
    if (fclose(in)) ok = false;
    if (fflush(out) || fsync(fileno(out))) ok = false;
    if (fclose(out)) ok = false;
    if (!ok) { remove(ACTIVITY_LOG ".remove-tmp"); return false; }
    if (rename(ACTIVITY_LOG, backup)) { remove(ACTIVITY_LOG ".remove-tmp"); return false; }
    if (rename(ACTIVITY_LOG ".remove-tmp", ACTIVITY_LOG)) {
        rename(backup, ACTIVITY_LOG);
        return false;
    }
    return true;
}

COLD bool activity_begin_slot(const char *self_path, const char code[5], const char *title)
{
    const char *name = !strcmp(code, "DSPI") ? "DSpico" : code[0] && title[0] ? title : "Slot-1";
    if (!activity_begin(ACT_SLOT, "slot1", name)) return false;
    activity_record_t r;
    if (!activity_pending(&r)) return false;
    if (self_path[0] == '/' && strlen(self_path) + 6 <= ACT_SLOT_TAG_OFFSET)
        snprintf((char *)r.reserved, ACT_SLOT_TAG_OFFSET, "sdmc:%s", self_path);
    if (code[0] && valid_gamecode(code)) {
        memcpy(r.reserved + ACT_SLOT_TAG_OFFSET, ACT_SLOT_TAG, 4);
        memcpy(r.reserved + ACT_SLOT_TAG_OFFSET + 4, code, 4);
    }
    return write_pending(&r);
}
// Retain a separate icon for each physical game or the DSpico identity.
#define SLOT_ART "/OpenDSi/activity-slot1.icon"
#define SLOT_ART_PENDING "/OpenDSi/activity-slot1.pending"
#define SLOT_ART_MAGIC 0x31494341u

typedef struct {
    uint32_t magic, id, started;
    uint16_t pixels[1024];
} slot_art_t;
static slot_art_t cached_art;

COLD static bool slot_art_read(const char *path, slot_art_t *art)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(art, sizeof(*art), 1, f) == 1 && art->magic == SLOT_ART_MAGIC;
    fclose(f);
    return ok;
}

COLD static bool slot_art_write(const char *path, const slot_art_t *art)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(art, sizeof(*art), 1, f) == 1 && fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (fclose(f)) ok = false;
    return ok;
}

COLD bool activity_slot_icon_stage(const uint16_t pixels[1024])
{
    activity_record_t r;
    if (!activity_pending(&r) || r.kind != ACT_SLOT) return false;
    cached_art.magic = SLOT_ART_MAGIC; cached_art.id = r.id; cached_art.started = r.started;
    memcpy(cached_art.pixels, pixels, sizeof(cached_art.pixels));
    return slot_art_write(SLOT_ART_PENDING, &cached_art);
}

COLD static bool slot_art_path(const char *key, char *out, size_t size)
{
    if (!strcmp(key, "slot1")) { snprintf(out, size, "%s", SLOT_ART); return true; }
    if (strlen(key) != 10 || strncmp(key, "slot1:", 6) || !valid_gamecode(key + 6)) return false;
    snprintf(out, size, "/OpenDSi/activity-slot1-%.4s.icon", key + 6);
    return true;
}

COLD bool activity_slot_icon_read(const char *key, uint16_t pixels[1024])
{
    char path[64];
    if (!slot_art_path(key, path, sizeof(path)) || !slot_art_read(path, &cached_art)) return false;
    memcpy(pixels, cached_art.pixels, sizeof(cached_art.pixels));
    return true;
}

COLD static void slot_art_commit(const activity_record_t *r)
{
    if (r->kind != ACT_SLOT || !slot_art_read(SLOT_ART_PENDING, &cached_art) || cached_art.id != r->id || cached_art.started != r->started) return;
    char key[16], path[64];
    activity_game_key(r, key, sizeof(key));
    if (slot_art_path(key, path, sizeof(path)) && slot_art_write(path, &cached_art)) remove(SLOT_ART_PENDING);
}

COLD void activity_cancel(void)
{
    if (active) remove(ACTIVITY_PENDING);
    active = false;
}
COLD static bool commit(activity_record_t *r)
{
    if (!append_record(r)) return false;
    slot_art_commit(r);
    BOOTLOG("ACTIVITY", "kind=%lu state=%lu start=%lu seconds=%lu path=%s", (unsigned long)r->kind, (unsigned long)r->state, (unsigned long)r->started, (unsigned long)r->seconds, r->path);
    remove(ACTIVITY_PENDING);
    active = false;
    return true;
}
COLD void activity_checkpoint(uint32_t seconds)
{
    if (!active || seconds < 1 || (last_checkpoint && seconds - last_checkpoint < 60)) return;
    static activity_record_t r;
    if (!activity_pending(&r) || r.kind != ACT_GBA) return;
    r.seconds = seconds; r.seconds_check = ~seconds; r.state = ACT_CHECKPOINT;
    if (write_pending(&r)) last_checkpoint = seconds;
}
COLD void activity_finish(uint32_t seconds)
{
    activity_record_t r;
    if (!active || !activity_pending(&r)) return;
    r.seconds = seconds; r.seconds_check = ~seconds; r.state = ACT_MEASURED;
    if (write_pending(&r)) commit(&r);
    active = false;
}
COLD void activity_recover(void)
{
    activity_record_t r;
    if (!activity_pending(&r)) return;
    if (r.state != ACT_PENDING) commit(&r);
    else { remove(ACTIVITY_PENDING); if (r.kind == ACT_SLOT) remove(SLOT_ART_PENDING); }
}
COLD uint32_t activity_nds_begin(const char *path, bool card_engine, void *buffer)
{
    if (!activity_track_nds || !activity_begin(card_engine ? ACT_NDS : ACT_EXTERNAL, path, NULL)) return 0;
    if (!card_engine) return 0;
    FILE *f = fopen(ACTIVITY_PENDING, "rb");
    extern uint32_t file_sector0(FILE *f);
    uint32_t sector = f && fread(buffer, 512, 1, f) == 1 ? file_sector0(f) : 0;
    if (f) fclose(f);
    static uint8_t check[512] __attribute__((aligned(32)));
    if (sector && (!get_io_dsisd()->readSectors(sector, 1, check) || memcmp(check, buffer, 512))) sector = 0;
    if (!sector) {
        activity_cancel();
        activity_begin(ACT_EXTERNAL, path, NULL);
    }
    return sector;
}
