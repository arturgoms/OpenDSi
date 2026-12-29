#include <nds.h>
#include <nds/disc_io.h>
#include "activity.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "telemetry.h"

#define COLD __attribute__((noinline, section(".latez")))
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
    snprintf(r.title, sizeof(r.title), "%s", title ? title : "");
    last_checkpoint = 0;
    active = write_pending(&r);
    return active;
}
COLD bool activity_begin_slot(const char *self_path)
{
    if (!activity_begin(ACT_SLOT, "slot1", "Slot-1")) return false;
    activity_record_t r;
    if (!activity_pending(&r)) return false;
    if (self_path[0] == '/' && strlen(self_path) + 6 < sizeof(r.reserved))
        snprintf((char *)r.reserved, sizeof(r.reserved), "sdmc:%s", self_path);
    return write_pending(&r);
}
// Slot-1 is one activity entry. Retain the icon of its last recorded session.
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

COLD bool activity_slot_icon_read(uint16_t pixels[1024])
{
    if (!slot_art_read(SLOT_ART, &cached_art)) return false;
    memcpy(pixels, cached_art.pixels, sizeof(cached_art.pixels));
    return true;
}

COLD static void slot_art_commit(const activity_record_t *r)
{
    if (r->kind == ACT_SLOT && slot_art_read(SLOT_ART_PENDING, &cached_art) && cached_art.id == r->id && cached_art.started == r->started && slot_art_write(SLOT_ART, &cached_art))
        remove(SLOT_ART_PENDING);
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
