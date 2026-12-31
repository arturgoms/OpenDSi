// PKVault HTTP save sync. No Pokemon parsing: the server owns save interpretation.
#include "pkvault.h"
#include "slot1.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <ctype.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <arpa/inet.h>
#ifndef PKV_HOST
#include <nds.h>
#include "net.h"
#include "telemetry.h"
#include "crash.h"
#define COLD __attribute__((noinline, section(".latez")))
#define NOW tm_ms()
#define YIELD cothread_yield()
#else
#include <time.h>
#define COLD
#define NOW host_ms()
#define YIELD usleep(1000)
static uint32_t host_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000);
}
#endif
#ifndef PKV_DIR
#define PKV_DIR "/OpenDSi"
#endif
#ifndef PKV_ROMS
#define PKV_ROMS "/roms"
#endif
#define CFG PKV_DIR "/pkvault.cfg"
#define TMP PKV_DIR "/pkvault-download.part"
#define MAX_SAVE (2u * 1024 * 1024)
bool pkv_enabled;
char pkv_url[PKV_URL_N], pkv_error[96];
pkv_game_t *pkv_games;
pkv_remote_t *pkv_remotes;
int pkv_remote_count;
bool pkv_catalog_known;
pkv_profile_t *pkv_profiles;
int pkv_profile_count;
uint8_t pkv_rom_hash[32];
static bool profile_transfer;
static void profile_cache_refresh(void);
static void remote_cache_load(void);
static void remote_cache_save(void);
static bool reconcile_upload(int index);
int pkv_count;
uint32_t pkv_done;
volatile unsigned pkv_check_progress;
bool pkv_remote_cached;
static bool loaded;
static bool (*progress)(void);
static int fd = -1;
static char host[80], prefix[PKV_URL_N];
static int port;
static unsigned char rx[4096];
static size_t rx_at, rx_n;
static uint32_t last_io;
COLD static bool fail(const char *s)
{
    snprintf(pkv_error, sizeof(pkv_error), "%s", s);
    return false;
}
COLD static bool step(void)
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    YIELD;
#ifndef PKV_HOST
    crash_main_beat++;
#endif
    if (progress && !progress())
        return fail("Cancelled");
    return NOW - last_io < 30000 || fail("Server timed out");
}
COLD static uint32_t crc32(uint32_t crc, const void *data, size_t n)
{
    const unsigned char *p = data;
    crc = ~crc;
    while (n--)
    {
        crc ^= *p++;
        for (int i = 0; i < 8; i++)
            crc = (crc >> 1) ^ ((0u - (crc & 1)) & 0xedb88320u);
    }
    return ~crc;
}
COLD static bool url_parse(const char *url)
{
    if (strncmp(url, "http://", 7))
        return fail("Use http:// followed by a local IPv4 address");
    const char *p = url + 7, *end = p + strcspn(p, "/#?");
    size_t n = (size_t)(end - p);
    if (!n || n >= sizeof(host))
        return fail("Invalid server URL");
    memcpy(host, p, n);
    host[n] = 0;
    port = 80;
    char *colon = strchr(host, ':');
    if (colon)
    {
        *colon++ = 0;
        char *tail;
        long v = strtol(colon, &tail, 10);
        if (*tail || v < 1 || v > 65535)
            return fail("Invalid port");
        port = (int)v;
    }
    struct in_addr addr;
    if (inet_pton(AF_INET, host, &addr) != 1)
        return fail("Use the server IPv4 address");
    n = strcspn(end, "#?");
    if (n >= sizeof(prefix) - 1)
        return fail("URL too long");
    memcpy(prefix, end, n);
    prefix[n] = 0;
    while (n && prefix[n - 1] == '/')
        prefix[--n] = 0;
    return true;
}
COLD bool pkv_url_valid(const char *url) { return url_parse(url); }
COLD void pkv_config_load(void)
{
    if (loaded)
        return;
    loaded = true;
    FILE *f = fopen(CFG, "r");
    if (!f)
        return;
    char line[256];
    while (fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "enabled=", 8))
            pkv_enabled = atoi(line + 8) != 0;
        else if (!strncmp(line, "url=", 4))
            snprintf(pkv_url, sizeof(pkv_url), "%.*s", PKV_URL_N - 1, line + 4);
    }
    fclose(f);
}
COLD bool pkv_config_save(void)
{
    FILE *f = fopen(CFG, "w");
    if (!f)
        return fail("Could not save PKVault settings");
    bool ok = fprintf(f, "enabled=%d\nurl=%s\n", pkv_enabled, pkv_url) > 0;
    if (fflush(f) || fsync(fileno(f)))
        ok = false;
    if (fclose(f))
        ok = false;
    return ok || fail("Could not save settings");
}
// FAT rename cannot replace an existing destination. Keep the previous cache recoverable
// until the completed temporary file has been moved into place.
COLD static FILE *cache_open(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f)
        return f;
    char backup[300];
    snprintf(backup, sizeof(backup), "%s.old", path);
    return fopen(backup, "rb");
}
COLD static bool cache_commit(const char *temporary, const char *path)
{
    char backup[300];
    snprintf(backup, sizeof(backup), "%s.old", path);
    bool had = access(path, F_OK) == 0;
    if (had)
    {
        if (remove(backup) && errno != ENOENT)
            return false;
        if (rename(path, backup))
            return false;
    }
    if (rename(temporary, path))
    {
        if (had)
            rename(backup, path);
        return false;
    }
    remove(backup);
    return true;
}
COLD void pkv_forget(void)
{
    pkv_profiles_close();
    free(pkv_remotes);
    pkv_remotes = NULL;
    pkv_remote_count = 0;
    pkv_catalog_known = false;
    free(pkv_games);
    pkv_games = NULL;
    pkv_count = 0;
}
COLD bool pkv_slot1_set(const char *code)
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    if (!pkv_count || !pkv_games[0].slot1)
    {
        pkv_game_t *next = realloc(pkv_games, (pkv_count + 1) * sizeof(*next));
        if (!next)
            return fail("Not enough memory for Slot-1");
        pkv_games = next;
        memmove(next + 1, next, pkv_count * sizeof(*next));
        pkv_count++;
    }
    memset(pkv_games, 0, sizeof(*pkv_games));
    pkv_games[0].slot1 = true;
    pkv_games[0].generation = 4;
    strcpy(pkv_games[0].rom, "slot-1");
    snprintf(pkv_games[0].slot_code, sizeof(pkv_games[0].slot_code), "%.4s", code ? code : "");
    return true;
}
COLD static const char *basename0(const char *s)
{
    const char *p = strrchr(s, '/');
    return p ? p + 1 : s;
}
COLD static int rom_version(const char *path)
{
    const char *ext = strrchr(path, '.');
    if (!ext)
        return 0;
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    char code[4];
    bool ok = !fseek(f, !strcasecmp(ext, ".gba") ? 0xac : 0x0c, SEEK_SET) && fread(code, 1, 4, f) == 4;
    fclose(f);
    if (!ok)
        return 0;
    static const struct
    {
        char prefix[4];
        int version;
    } map[] = {{"AXV", 2},  {"AXP", 1}, {"BPE", 3}, {"BPR", 4},  {"BPG", 5},  {"ADA", 10}, {"APA", 11},
               {"CPU", 12}, {"IPK", 7}, {"IPG", 8}, {"IRA", 20}, {"IRB", 21}, {"IRD", 22}, {"IRE", 23}};
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); i++)
        if (!memcmp(code, map[i].prefix, 3))
            return map[i].version;
    return 0;
}
COLD static int rom_generation(const char *path)
{
    const char *ext = strrchr(path, '.');
    if (!ext)
        return 0;
    bool gba = !strcasecmp(ext, ".gba");
    if (!gba && strcasecmp(ext, ".nds") && strcasecmp(ext, ".dsi") && strcasecmp(ext, ".srl"))
        return 0;
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    char code[4];
    bool ok = !fseek(f, gba ? 0xac : 0x0c, SEEK_SET) && fread(code, 1, 4, f) == 4;
    fclose(f);
    if (!ok)
        return 0;
    if (gba)
        return !memcmp(code, "AXV", 3) || !memcmp(code, "AXP", 3) || !memcmp(code, "BPR", 3) ||
                       !memcmp(code, "BPG", 3) || !memcmp(code, "BPE", 3)
                   ? 3
                   : 0;
    if (!memcmp(code, "ADA", 3) || !memcmp(code, "APA", 3) || !memcmp(code, "CPU", 3) ||
        !memcmp(code, "IPK", 3) || !memcmp(code, "IPG", 3))
        return 4;
    return !memcmp(code, "IRB", 3) || !memcmp(code, "IRA", 3) || !memcmp(code, "IRE", 3) ||
                   !memcmp(code, "IRD", 3)
               ? 5
               : 0;
}
COLD static bool scan_dir(const char *dir, int depth)
{
    if (depth > 12)
        return true;
    DIR *d = opendir(dir);
    if (!d)
        return true;
    struct dirent *entry;
    bool ok = true;
    while ((entry = readdir(d)))
    {
        if (entry->d_name[0] == '.')
            continue;
        last_io = NOW;
        if (!step())
        {
            ok = false;
            break;
        }
        char path[256];
        if (snprintf(path, sizeof(path), "%s/%s", dir, entry->d_name) >= (int)sizeof(path))
            continue;
        struct stat st;
        if (stat(path, &st))
            continue;
        if (S_ISDIR(st.st_mode))
        {
            if (!scan_dir(path, depth + 1))
            {
                ok = false;
                break;
            }
            continue;
        }
        int generation = rom_generation(path);
        if (!generation)
            continue;
        if (pkv_count >= PKV_MAX)
        {
            ok = fail("Too many Pokemon ROMs (limit 160)");
            break;
        }
        pkv_game_t *v = realloc(pkv_games, (pkv_count + 1) * sizeof(*v));
        if (!v)
        {
            ok = fail("Not enough memory");
            break;
        }
        pkv_games = v;
        pkv_game_t *g = v + pkv_count++;
        memset(g, 0, sizeof(*g));
        g->generation = generation;
        g->version = rom_version(path);
        strcpy(g->rom, path);
        strcpy(g->save, path);
        char *dot = strrchr(g->save, '.');
        strcpy(dot, ".sav");
        g->local = !stat(g->save, &st) && S_ISREG(st.st_mode);
        g->state = PKV_UNKNOWN;
        last_io = NOW;
        if (!step())
        {
            ok = false;
            break;
        }
    }
    closedir(d);
    return ok;
}
// Remote snapshots are scoped to both server URL and exact local ROM path.
#define PKV_CACHE PKV_DIR "/pkvault-remote.v1"
typedef struct
{
    uint32_t magic, count;
    char url[PKV_URL_N];
} pkv_cache_header_t;
typedef struct
{
    char rom[256], cloud_name[256];
    uint32_t id, crc, size, cloud;
} pkv_cache_entry_t;
COLD static void cache_load(void)
{
    remote_cache_load();
    pkv_remote_cached = pkv_catalog_known;
    FILE *f = cache_open(PKV_CACHE);
    if (!f)
        return;
    pkv_cache_header_t h;
    if (fread(&h, sizeof(h), 1, f) != 1 || h.magic != 0x31564b50u || h.count > PKV_MAX ||
        !memchr(h.url, 0, sizeof(h.url)) || strcmp(h.url, pkv_url))
    {
        fclose(f);
        return;
    }
    pkv_cache_entry_t *entries = calloc(h.count ? h.count : 1, sizeof(*entries));
    if (!entries)
    {
        fclose(f);
        return;
    }
    bool ok = !h.count || fread(entries, sizeof(*entries), h.count, f) == h.count;
    if (fclose(f))
        ok = false;
    for (unsigned i = 0; i < h.count && ok; i++)
        ok = memchr(entries[i].rom, 0, sizeof(entries[i].rom)) &&
             memchr(entries[i].cloud_name, 0, sizeof(entries[i].cloud_name)) && entries[i].cloud <= 1;
    if (ok)
    {
        for (unsigned i = 0; i < h.count; i++)
            for (int j = 0; j < pkv_count; j++)
            {
                pkv_game_t *g = pkv_games + j;
                pkv_cache_entry_t *e = entries + i;
                if (strcmp(g->rom, e->rom))
                    continue;
                g->cloud = e->cloud;
                g->cloud_id = e->id;
                g->cloud_crc = e->crc;
                g->cloud_size = e->size;
                g->remote_known = true;
                snprintf(g->cloud_name, sizeof(g->cloud_name), "%s", e->cloud_name);
            }
        pkv_remote_cached = true;
    }
    free(entries);
}
COLD static pkv_cache_entry_t *cache_entries(unsigned *count)
{
    *count = 0;
    pkv_cache_entry_t *v = calloc(PKV_MAX, sizeof(*v));
    if (!v)
        return NULL;
    FILE *f = cache_open(PKV_CACHE);
    if (!f)
        return v;
    pkv_cache_header_t h;
    bool ok = fread(&h, sizeof(h), 1, f) == 1 && h.magic == 0x31564b50u && h.count <= PKV_MAX &&
              memchr(h.url, 0, sizeof(h.url)) && !strcmp(h.url, pkv_url);
    if (ok && h.count)
        ok = fread(v, sizeof(*v), h.count, f) == h.count;
    fclose(f);
    for (unsigned i = 0; ok && i < h.count; i++)
        ok = memchr(v[i].rom, 0, sizeof(v[i].rom)) && memchr(v[i].cloud_name, 0, sizeof(v[i].cloud_name));
    if (ok)
        *count = h.count;
    return v;
}
COLD static void cache_write_entries(const pkv_cache_entry_t *v, unsigned count)
{
    FILE *f = fopen(PKV_CACHE ".tmp", "wb");
    if (!f)
        return;
    pkv_cache_header_t h = {.magic = 0x31564b50u, .count = count};
    snprintf(h.url, sizeof(h.url), "%s", pkv_url);
    bool ok = fwrite(&h, sizeof(h), 1, f) == 1 && (!count || fwrite(v, sizeof(*v), count, f) == count);
    if (fflush(f) || fsync(fileno(f)))
        ok = false;
    if (fclose(f))
        ok = false;
    if (ok)
        cache_commit(PKV_CACHE ".tmp", PKV_CACHE);
    else
        remove(PKV_CACHE ".tmp");
}
COLD static void cache_put(pkv_cache_entry_t *v, unsigned *count, const pkv_cache_entry_t *entry)
{
    for (unsigned i = 0; i < *count; i++)
        if (!strcmp(v[i].rom, entry->rom))
        {
            v[i] = *entry;
            return;
        }
    if (*count == PKV_MAX)
    {
        memmove(v, v + 1, (PKV_MAX - 1) * sizeof(*v));
        (*count)--;
    }
    v[(*count)++] = *entry;
}
COLD static void cache_save(void)
{
    if (profile_transfer)
        return;
    unsigned count;
    pkv_cache_entry_t *v = cache_entries(&count);
    if (!v)
        return;
    for (int i = 0; i < pkv_count; i++)
    {
        pkv_game_t *g = pkv_games + i;
        if (g->slot1)
            continue;
        if (!g->remote_known || g->state == PKV_AMBIGUOUS)
        {
            for (unsigned j = 0; j < count; j++)
                if (!strcmp(v[j].rom, g->rom))
                {
                    memmove(v + j, v + j + 1, (count - j - 1) * sizeof(*v));
                    count--;
                    break;
                }
            continue;
        }
        pkv_cache_entry_t e = {
            .id = g->cloud_id, .crc = g->cloud_crc, .size = g->cloud_size, .cloud = g->cloud};
        snprintf(e.rom, sizeof(e.rom), "%s", g->rom);
        snprintf(e.cloud_name, sizeof(e.cloud_name), "%s", g->cloud_name);
        cache_put(v, &count, &e);
    }
    cache_write_entries(v, count);
    free(v);
}
// Persist discovery separately from remote metadata: reopening never traverses ROM folders.
#define PKV_LOCAL_CACHE PKV_DIR "/pkvault-local.v1"
typedef struct
{
    char rom[256];
    uint32_t generation;
} pkv_local_entry_t;
COLD bool pkv_rom_relocated(const char *old_path, const char *new_path)
{
    if (!pkv_enabled)
        return true; // Generic launcher references still follow ROM renames.

    if (!strcmp(old_path, new_path))
        return true;
    for (int i = 0; i < pkv_count; i++)
        if (!strcmp(pkv_games[i].rom, old_path))
        {
            snprintf(pkv_games[i].rom, sizeof(pkv_games[i].rom), "%s", new_path);
            snprintf(pkv_games[i].save, sizeof(pkv_games[i].save), "%s", new_path);
            char *dot = strrchr(pkv_games[i].save, '.');
            if (dot)
                strcpy(dot, ".sav");
        }
    // Discovery is disposable. A broken cache must never prevent journal recovery
    // or become the authority for ROM identity/profile selection.
    FILE *in = cache_open(PKV_LOCAL_CACHE);
    if (in)
    {
        uint32_t h[2];
        bool ok = fread(h, sizeof(h), 1, in) == 1 && h[0] == 0x314c4b50u && h[1] <= PKV_MAX;
        FILE *out = ok ? fopen(PKV_LOCAL_CACHE ".tmp", "wb") : NULL;
        if (!out)
            ok = false;
        else
            ok = fwrite(h, sizeof(h), 1, out) == 1;
        for (unsigned i = 0; ok && i < h[1]; i++)
        {
            pkv_local_entry_t e;
            ok = fread(&e, sizeof(e), 1, in) == 1 && memchr(e.rom, 0, sizeof(e.rom));
            if (ok)
            {
                if (!strcmp(e.rom, old_path))
                    snprintf(e.rom, sizeof(e.rom), "%s", new_path);
                ok = fwrite(&e, sizeof(e), 1, out) == 1;
            }
        }
        fclose(in);
        if (out)
        {
            if (fflush(out) || fsync(fileno(out)))
                ok = false;
            if (fclose(out))
                ok = false;
        }
        if (ok)
            ok = cache_commit(PKV_LOCAL_CACHE ".tmp", PKV_LOCAL_CACHE);
        if (!ok)
        {
            remove(PKV_LOCAL_CACHE);
            remove(PKV_LOCAL_CACHE ".old");
            remove(PKV_LOCAL_CACHE ".tmp");
        }
    }
    unsigned count;
    pkv_cache_entry_t *v = cache_entries(&count);
    if (v)
    {
        for (unsigned i = 0; i < count; i++)
            if (!strcmp(v[i].rom, old_path))
                snprintf(v[i].rom, sizeof(v[i].rom), "%s", new_path);
        cache_write_entries(v, count);
        free(v);
    }
    return true;
}
COLD static bool catalog_save(void)
{
    FILE *f = fopen(PKV_LOCAL_CACHE ".tmp", "wb");
    if (!f)
        return fail("Could not save local catalog");
    uint32_t h[2] = {0x314c4b50u, (uint32_t)pkv_count};
    bool ok = fwrite(h, sizeof(h), 1, f) == 1;
    for (int i = 0; i < pkv_count && ok; i++)
    {
        pkv_local_entry_t e = {.generation = pkv_games[i].generation};
        snprintf(e.rom, sizeof(e.rom), "%s", pkv_games[i].rom);
        ok = fwrite(&e, sizeof(e), 1, f) == 1;
    }
    if (fflush(f) || fsync(fileno(f)))
        ok = false;
    if (fclose(f))
        ok = false;
    if (ok)
        ok = cache_commit(PKV_LOCAL_CACHE ".tmp", PKV_LOCAL_CACHE);
    if (!ok)
        remove(PKV_LOCAL_CACHE ".tmp");
    return ok || fail("Could not save local catalog");
}
COLD bool pkv_catalog_open(bool (*tick)(void))
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    FILE *f = cache_open(PKV_LOCAL_CACHE);
    if (!f)
        return pkv_scan(tick);
    uint32_t h[2];
    bool ok = fread(h, sizeof(h), 1, f) == 1 && h[0] == 0x314c4b50u && h[1] <= PKV_MAX;
    pkv_game_t *next = ok ? calloc(h[1] ? h[1] : 1, sizeof(*next)) : NULL;
    if (!next)
        ok = false;
    for (unsigned i = 0; ok && i < h[1]; i++)
    {
        pkv_local_entry_t e;
        ok = fread(&e, sizeof(e), 1, f) == 1 && memchr(e.rom, 0, sizeof(e.rom)) && e.rom[0] == '/' &&
             e.generation >= 3 && e.generation <= 5;
        if (!ok)
            break;
        pkv_game_t *g = next + i;
        strcpy(g->rom, e.rom);
        g->version = rom_version(g->rom);
        if (!g->version)
        {
            char current[SP_PATH];
            if (sp_current_rom(g->rom, current) && strcmp(current, g->rom))
            {
                snprintf(g->rom, sizeof(g->rom), "%s", current);
                g->version = rom_version(g->rom);
            }
        }
        strcpy(g->save, g->rom);
        char *dot = strrchr(g->save, '.');
        if (!dot || dot - g->save > 251)
        {
            ok = false;
            break;
        }
        strcpy(dot, ".sav");
        g->generation = e.generation;
        g->state = PKV_UNKNOWN;
    }
    fclose(f);
    if (!ok)
    {
        free(next);
        return pkv_scan(tick);
    }
    pkv_forget();
    pkv_games = next;
    pkv_count = h[1];
    pkv_error[0] = 0;
    cache_load();
    return true;
}
COLD static int catalog_compare(const void *a, const void *b)
{
    const pkv_game_t *x = a, *y = b;
    int n = strcasecmp(basename0(x->rom), basename0(y->rom));
    return n ? n : strcmp(x->rom, y->rom);
}
COLD bool pkv_scan(bool (*tick)(void))
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    progress = tick;
    last_io = NOW;
    pkv_error[0] = 0;
    pkv_check_progress = 0;
#ifndef PKV_HOST
    // Only pause new joins during local IO; do not wait for or query the server.
    net_set_quiet(true);
#endif
    pkv_game_t *previous = pkv_games;
    int previous_count = pkv_count;
    pkv_games = NULL;
    pkv_count = 0;
    bool ok = scan_dir(PKV_ROMS "/nds", 0) && scan_dir(PKV_ROMS "/gba", 0);
    if (ok)
    {
        if (pkv_count > 1)
            qsort(pkv_games, pkv_count, sizeof(*pkv_games), catalog_compare);
        ok = catalog_save();
        if (ok)
            cache_load();
    }
    if (ok)
        free(previous);
    else
    {
        free(pkv_games);
        pkv_games = previous;
        pkv_count = previous_count;
    }
#ifndef PKV_HOST
    net_set_quiet(false);
#endif
    return ok;
}
COLD static bool send_all(const void *data, size_t n)
{
    const char *p = data;
    while (n)
    {
        int k = send(fd, p, n, 0);
        if (k > 0)
        {
            p += k;
            n -= k;
            last_io = NOW;
        }
        else if (k == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR))
            return fail("Connection lost");
        if (!step())
            return false;
    }
    return true;
}
COLD static int read_byte(void)
{
    while (rx_at == rx_n)
    {
        int n = recv(fd, rx, sizeof(rx), 0);
        if (n > 0)
        {
            rx_at = 0;
            rx_n = n;
            last_io = NOW;
            break;
        }
        if (!n)
            return -1;
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
        {
            fail("Connection lost");
            return -2;
        }
        if (!step())
            return -2;
    }
    return rx[rx_at++];
}
COLD static bool line_read(char *out, size_t size)
{
    size_t at = 0;
    for (;;)
    {
        int c = read_byte();
        if (c < 0)
            return fail("Incomplete HTTP response");
        if (c == '\n')
        {
            out[at] = 0;
            return true;
        }
        if (c == '\r')
            continue;
        if (at + 1 >= size)
            return fail("HTTP header too long");
        out[at++] = (char)c;
    }
}
COLD static bool connect_server(void)
{
    if (!url_parse(pkv_url))
        return false;
#ifndef PKV_HOST
    if (!net_online())
        return fail("Connect Wi-Fi first");
#endif
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return fail("Could not open connection");
    fcntl(fd, F_SETFL, O_NONBLOCK);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    inet_pton(AF_INET, host, &a.sin_addr);
    int rc = connect(fd, (struct sockaddr *)&a, sizeof(a));
    if (rc < 0 && errno != EINPROGRESS && errno != EWOULDBLOCK)
        return fail("Could not connect to PKVault");
    last_io = NOW;
    while (rc < 0)
    {
        fd_set wr;
        FD_ZERO(&wr);
        FD_SET(fd, &wr);
        struct timeval t = {0};
        int n = select(fd + 1, NULL, &wr, NULL, &t);
        if (n > 0)
        {
            int e = 0;
            socklen_t z = sizeof(e);
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &z) || e)
                return fail("PKVault connection refused");
            break;
        }
        if (!step())
            return false;
    }
    rx_at = rx_n = 0;
    return true;
}
COLD static void disconnect0(void)
{
    if (fd >= 0)
        close(fd);
    fd = -1;
}
// Stream decoded HTTP bodies to a file, bounded JSON buffer, or discard sink.
typedef struct
{
    FILE *file;
    char *json;
    size_t n, cap;
    uint32_t crc;
    bool metadata, save_data;
} sink_t;
COLD static bool sink_put(sink_t *s, const unsigned char *b, size_t n)
{
    if (s->n + n > (s->metadata ? 512u * 1024 : (s->file || s->save_data) ? MAX_SAVE : 64u * 1024 * 1024))
        return fail("Server response too large");
    if (s->file && fwrite(b, 1, n, s->file) != n)
        return fail("Could not write save to SD");
    if (s->metadata)
    {
        if (s->n + n + 1 > s->cap)
        {
            size_t cap = (s->n + n + 1 + 4095) & ~4095u;
            char *p = realloc(s->json, cap);
            if (!p)
                return fail("Not enough memory");
            s->json = p;
            s->cap = cap;
        }
        memcpy(s->json + s->n, b, n);
        s->json[s->n + n] = 0;
    }
    s->crc = crc32(s->crc, b, n);
    s->n += n;
    pkv_done = (uint32_t)s->n;
    return true;
}
COLD static bool body_bytes(sink_t *s, size_t n)
{
    unsigned char buf[4096];
    while (n)
    {
        size_t want = n < sizeof(buf) ? n : sizeof(buf);
        for (size_t i = 0; i < want; i++)
        {
            int c = read_byte();
            if (c < 0)
                return fail("Incomplete download");
            buf[i] = (unsigned char)c;
        }
        if (!sink_put(s, buf, want) || !step())
            return false;
        n -= want;
    }
    return true;
}
COLD static bool response(sink_t *s)
{
    char line[1024];
    if (!line_read(line, sizeof(line)))
        return false;
    int status = 0;
    if (sscanf(line, "HTTP/%*s %d", &status) != 1)
        return fail("Invalid HTTP response");
    long length = -1;
    bool chunked = false, binary = false;
    while (line_read(line, sizeof(line)) && line[0])
    {
        if (!strncasecmp(line, "Content-Type:", 13) && strstr(line + 13, "application/octet-stream"))
            binary = true;
        if (!strncasecmp(line, "Content-Length:", 15))
            length = strtol(line + 15, NULL, 10);
        if (!strncasecmp(line, "Transfer-Encoding:", 18) && strstr(line + 18, "chunked"))
            chunked = true;
    }
    if (pkv_error[0])
        return false;
    if (status < 200 || status >= 300)
    {
        if (status == 403)
            return fail("Finish pending edits in PKVault first");
        if (status == 400)
            return fail("PKVault rejected this save or filename");
        if (status == 404)
            return fail("Save or PKVault API not found");
        snprintf(pkv_error, sizeof(pkv_error), "PKVault HTTP error %d", status);
        return false;
    }
    if ((s->file || s->save_data) && !binary)
        return fail("Server did not return a save file");
    if (chunked)
    {
        for (;;)
        {
            if (!line_read(line, sizeof(line)))
                return false;
            char *tail;
            unsigned long n = strtoul(line, &tail, 16);
            if (tail == line || (*tail && *tail != ';') || n > 64u * 1024 * 1024)
                return fail("Invalid HTTP chunk");
            if (!n)
            {
                while (line_read(line, sizeof(line)) && line[0])
                {
                }
                return !pkv_error[0];
            }
            if (!body_bytes(s, n) || !line_read(line, sizeof(line)) || line[0])
                return false;
        }
    }
    if (length >= 0)
        return body_bytes(s, (size_t)length);
    unsigned char buf[4096];
    size_t n = 0;
    int c;
    while ((c = read_byte()) >= 0)
    {
        buf[n++] = (unsigned char)c;
        if (n == sizeof(buf))
        {
            if (!sink_put(s, buf, n) || !step())
                return false;
            n = 0;
        }
    }
    return c == -1 && (!n || sink_put(s, buf, n));
}
COLD static bool request(const char *method, const char *path, const char *save, const char *filename,
                         sink_t *sink)
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    pkv_error[0] = 0;
    pkv_done = 0;
    if (!connect_server())
    {
        disconnect0();
        return false;
    }
    char pre[256] = "", post[64] = "", header[1600];
    FILE *f = NULL;
    long bytes = 0;
    bool ok = true;
    if (save)
    {
        f = fopen(save, "rb");
        if (!f)
        {
            disconnect0();
            return fail("Local save not found");
        }
        if (fseek(f, 0, SEEK_END) || (bytes = ftell(f)) <= 0 || bytes > MAX_SAVE || fseek(f, 0, SEEK_SET))
        {
            fclose(f);
            disconnect0();
            return fail("Unsupported save size");
        }
        snprintf(pre, sizeof(pre),
                 "--OpenDSiPKVault27\r\nContent-Disposition: form-data; name=\"saveFiles\"; "
                 "filename=\"save.sav\"\r\nContent-Type: application/octet-stream\r\n\r\n");
        snprintf(post, sizeof(post), "\r\n--OpenDSiPKVault27--\r\n");
    }
    (void)filename;
    int n = snprintf(header, sizeof(header),
                     "%s %s%s HTTP/1.1\r\nHost: %s:%d\r\nConnection: close\r\nAccept-Encoding: "
                     "identity\r\n%sContent-Length: %lu\r\n\r\n",
                     method, prefix, path, host, port,
                     save ? "Content-Type: multipart/form-data; boundary=OpenDSiPKVault27\r\n" : "",
                     (unsigned long)(bytes + strlen(pre) + strlen(post)));
    ok = n > 0 && n < (int)sizeof(header) && send_all(header, (size_t)n);
    if (f && ok)
    {
        ok = send_all(pre, strlen(pre));
        unsigned char buf[4096];
        size_t got;
        while (ok && (got = fread(buf, 1, sizeof(buf), f)))
        {
            ok = send_all(buf, got);
            pkv_done += (uint32_t)got;
        }
        if (ferror(f))
            ok = false;
        if (ok)
            ok = send_all(post, strlen(post));
    }
    if (f)
        fclose(f);
    if (ok)
        ok = response(sink);
    disconnect0();
    return ok;
}
// Small bounded JSON reader: skip arbitrary values, decode UTF-8 paths and escapes.
COLD static const char *ws(const char *p)
{
    while (*p && isspace((unsigned char)*p))
        p++;
    return p;
}
COLD static const char *jstr(const char *p, char *out, size_t cap)
{
    size_t n = 0;
    if (*p++ != '"')
        return NULL;
    while (*p && *p != '"')
    {
        unsigned c = (unsigned char)*p++;
        if (c == '\\')
        {
            c = (unsigned char)*p++;
            if (c == 'u')
            {
                unsigned v = 0;
                for (int i = 0; i < 4; i++)
                {
                    int h = (unsigned char)*p++;
                    if (!isxdigit(h))
                        return NULL;
                    v = v * 16 + (h <= '9' ? h - '0' : tolower(h) - 'a' + 10);
                }
                if (v < 0x80)
                    c = v;
                else
                {
                    if (v < 0x800)
                    {
                        if (out && n + 1 < cap)
                            out[n] = (char)(0xc0 | (v >> 6));
                        n++;
                        c = 0x80 | (v & 63);
                    }
                    else
                    {
                        if (out && n + 1 < cap)
                            out[n] = (char)(0xe0 | (v >> 12));
                        n++;
                        if (out && n + 1 < cap)
                            out[n] = (char)(0x80 | ((v >> 6) & 63));
                        n++;
                        c = 0x80 | (v & 63);
                    }
                }
            }
            else if (c == 'n')
                c = '\n';
            else if (c == 'r')
                c = '\r';
            else if (c == 't')
                c = '\t';
        }
        if (out && n + 1 < cap)
            out[n] = (char)c;
        n++;
    }
    if (*p != '"')
        return NULL;
    if (out)
    {
        if (n >= cap)
            return NULL;
        out[n] = 0;
    }
    return p + 1;
}
COLD static const char *jskip(const char *p, int depth)
{
    p = ws(p);
    if (depth > 32)
        return NULL;
    if (*p == '"')
        return jstr(p, NULL, 0);
    if (*p == '{' || *p == '[')
    {
        char end = *p++ == '{' ? '}' : ']';
        for (;;)
        {
            p = ws(p);
            if (*p == end)
                return p + 1;
            if (*p == ',' || *p == ':')
            {
                p++;
                continue;
            }
            p = jskip(p, depth + 1);
            if (!p)
                return NULL;
        }
    }
    const char *a = p;
    while (*p && *p != ',' && *p != '}' && *p != ']' && !isspace((unsigned char)*p))
        p++;
    return p == a ? NULL : p;
}
#define REMOTE_CATALOG PKV_DIR "/pkvault-catalog.v1"
typedef struct
{
    uint32_t magic, count;
    char url[PKV_URL_N];
} remote_header_t;
COLD static void remote_cache_load(void)
{
    FILE *f = cache_open(REMOTE_CATALOG);
    if (!f)
        return;
    remote_header_t h;
    bool ok = fread(&h, sizeof(h), 1, f) == 1 && h.magic == 0x32434b50u && h.count <= PKV_MAX &&
              memchr(h.url, 0, sizeof(h.url)) && !strcmp(h.url, pkv_url);
    pkv_remote_t *next = ok ? calloc(h.count ? h.count : 1, sizeof(*next)) : NULL;
    if (!next)
        ok = false;
    if (ok && h.count)
        ok = fread(next, sizeof(*next), h.count, f) == h.count;
    fclose(f);
    for (unsigned i = 0; ok && i < h.count; i++)
        ok = next[i].id && memchr(next[i].path, 0, sizeof(next[i].path)) &&
             memchr(next[i].trainer, 0, sizeof(next[i].trainer)) &&
             memchr(next[i].modified, 0, sizeof(next[i].modified)) && next[i].generation >= 1 &&
             next[i].generation <= 9 && next[i].version >= 0 && next[i].version < 256;
    if (!ok)
    {
        free(next);
        return;
    }
    free(pkv_remotes);
    pkv_remotes = next;
    pkv_remote_count = h.count;
    pkv_catalog_known = true;
}
COLD static void remote_cache_save(void)
{
    FILE *f = fopen(REMOTE_CATALOG ".tmp", "wb");
    if (!f)
        return;
    remote_header_t h = {.magic = 0x32434b50u, .count = pkv_remote_count};
    snprintf(h.url, sizeof(h.url), "%s", pkv_url);
    bool ok = fwrite(&h, sizeof(h), 1, f) == 1 &&
              (!h.count || fwrite(pkv_remotes, sizeof(*pkv_remotes), h.count, f) == h.count);
    if (fflush(f) || fsync(fileno(f)))
        ok = false;
    if (fclose(f))
        ok = false;
    if (ok)
        cache_commit(REMOTE_CATALOG ".tmp", REMOTE_CATALOG);
    else
        remove(REMOTE_CATALOG ".tmp");
}
COLD static const char *remote_record(const char *p, pkv_remote_t *out, int *count, bool active,
                                      uint32_t fallback, int depth)
{
    if (depth > 8 || *(p = ws(p)) != '{')
        return NULL;
    p++;
    pkv_remote_t r = {.id = fallback, .active = active};
    const char *duplicates = NULL;
    int displayed = 0;
    while (*(p = ws(p)) != '}')
    {
        char key[64];
        p = jstr(p, key, sizeof(key));
        if (!p || *(p = ws(p)) != ':')
            return NULL;
        p = ws(p + 1);
        if (!strcmp(key, "id"))
            r.id = strtoul(p, NULL, 10);
        else if (!strcmp(key, "generation"))
            r.generation = atoi(p);
        else if (!strcmp(key, "version"))
            r.version = atoi(p);
        else if (!strcmp(key, "displayedVersion"))
            displayed = atoi(p);
        else if (!strcmp(key, "tid"))
            r.tid = strtoul(p, NULL, 10);
        else if (!strcmp(key, "playTimeInSeconds"))
            r.seconds = strtoul(p, NULL, 10);
        else if (!strcmp(key, "path"))
        {
            if (!jstr(p, r.path, sizeof(r.path)))
                return NULL;
        }
        else if (!strcmp(key, "trainerName"))
        {
            if (!jstr(p, r.trainer, sizeof(r.trainer)))
                return NULL;
        }
        else if (!strcmp(key, "lastWriteTime"))
        {
            if (!jstr(p, r.modified, sizeof(r.modified)))
                return NULL;
        }
        else if (!strcmp(key, "duplicates"))
            duplicates = p;
        p = jskip(p, 0);
        if (!p)
            return NULL;
        p = ws(p);
        if (*p == ',')
            p++;
        else if (*p != '}')
            return NULL;
    }
    const char *end = p + 1;
    if (!r.version)
        r.version = displayed;
    if (!r.id || !r.path[0] || r.generation < 1 || r.generation > 9 || r.version < 0 || r.version >= 256 ||
        *count >= PKV_MAX)
        return NULL;
    out[(*count)++] = r;
    if (duplicates)
    {
        p = ws(duplicates);
        if (*p++ != '[')
            return NULL;
        while (*(p = ws(p)) != ']')
        {
            p = remote_record(p, out, count, false, r.id, depth + 1);
            if (!p)
                return NULL;
            p = ws(p);
            if (*p == ',')
                p++;
            else if (*p != ']')
                return NULL;
        }
    }
    return end;
}
COLD static bool remote_parse(const char *json, pkv_remote_t *out, int *count)
{
    *count = 0;
    const char *p = ws(json);
    if (*p++ != '{')
        return fail("Invalid PKVault save catalog");
    while (*(p = ws(p)) != '}')
    {
        char key[32];
        p = jstr(p, key, sizeof(key));
        if (!p || *(p = ws(p)) != ':')
            return fail("Invalid save catalog key");
        p = remote_record(ws(p + 1), out, count, true, strtoul(key, NULL, 10), 0);
        if (!p)
            return fail("Invalid or too large save catalog");
        p = ws(p);
        if (*p == ',')
            p++;
        else if (*p != '}')
            return fail("Invalid save catalog");
    }
    for (int i = 0; i < *count; i++)
        for (int j = 0; j < i; j++)
            if (out[i].active && out[j].active && out[i].id == out[j].id)
                return fail("Duplicate active save IDs in catalog");
    return true;
}
COLD static void remote_preserve_hashes(pkv_remote_t *next, int count)
{
    for (int i = 0; i < count; i++)
        for (int j = 0; j < pkv_remote_count; j++)
            if (next[i].active && pkv_remotes[j].active && next[i].id == pkv_remotes[j].id &&
                !strcmp(next[i].path, pkv_remotes[j].path) &&
                !strcmp(next[i].modified, pkv_remotes[j].modified))
            {
                next[i].crc = pkv_remotes[j].crc;
                next[i].size = pkv_remotes[j].size;
                next[i].hashed = pkv_remotes[j].hashed;
                break;
            }
}
COLD static bool compatible(const pkv_game_t *g, const pkv_remote_t *r)
{
    if (g->slot1 || g->generation != r->generation)
        return false;
    return g->version && r->version && g->version == r->version;
}
COLD bool pkv_remote_compatible(int game, int remote)
{
    if (!pkv_enabled)
        return false;
    return game >= 0 && game < pkv_count && remote >= 0 && remote < pkv_remote_count &&
           compatible(pkv_games + game, pkv_remotes + remote);
}
COLD static int remote_match(pkv_game_t *g, const pkv_remote_t *list, int count)
{
    int exact = -1, same = -1, preferred = -1, exact_n = 0, same_n = 0;
    for (int i = 0; i < count; i++)
    {
        const pkv_remote_t *r = list + i;
        if (!r->active || !compatible(g, r))
            continue;
        // A prior association follows the server's selected active copy, not an inactive filename.
        if (g->cloud_id && g->cloud_id == r->id)
            preferred = i;
        same = i;
        same_n++;
        if (!strcasecmp(basename0(g->save), basename0(r->path)))
        {
            exact = i;
            exact_n++;
        }
    }
    if (exact_n > 1)
        return -2;
    if (preferred >= 0)
        return preferred;
    if (exact_n == 1)
        return exact;
    if (same_n > 1)
        return -2;
    int variants = 0;
    for (int i = 0; i < pkv_count; i++)
        if (!pkv_games[i].slot1 && g->version && pkv_games[i].version == g->version)
            variants++;
    return same_n == 1 ? (variants <= 1 ? same : -2) : -1;
}
COLD static bool cloud_list(const char *json, pkv_game_t *catalog, int count, bool strict)
{
    const char *p = ws(json);
    if (*p++ != '{')
        return fail("Invalid PKVault save list");
    while (*(p = ws(p)) != '}')
    {
        char key[32], name[256] = "";
        unsigned id = 0, gen = 0;
        p = jstr(p, key, sizeof(key));
        if (!p || *(p = ws(p)) != ':')
            return fail("Invalid save list");
        p = ws(p + 1);
        if (*p++ != '{')
            return fail("Invalid save record");
        while (*(p = ws(p)) != '}')
        {
            char field[64];
            p = jstr(p, field, sizeof(field));
            if (!p || *(p = ws(p)) != ':')
                return fail("Invalid save field");
            p = ws(p + 1);
            if (!strcmp(field, "id"))
                id = (unsigned)strtoul(p, NULL, 10);
            else if (!strcmp(field, "generation"))
                gen = (unsigned)strtoul(p, NULL, 10);
            else if (!strcmp(field, "path"))
            {
                if (!jstr(p, name, sizeof(name)))
                    return fail("Save path too long");
            }
            p = jskip(p, 0);
            if (!p)
                return fail("Invalid save metadata");
            p = ws(p);
            if (*p == ',')
                p++;
            else if (*p != '}')
                return fail("Invalid save metadata");
        }
        p++;
        if (!id)
            id = (unsigned)strtoul(key, NULL, 10);
        for (int i = 0; i < count; i++)
        {
            pkv_game_t *g = catalog + i;
            if (!g->slot1 && !strcasecmp(basename0(name), basename0(g->save)))
            {
                if (gen != (unsigned)g->generation)
                {
                    if (strict)
                        return fail("Cloud save generation differs");
                    continue;
                }
                if (g->cloud)
                {
                    g->state = PKV_AMBIGUOUS;
                    continue;
                }
                g->cloud = true;
                g->cloud_id = id;
                snprintf(g->cloud_name, sizeof(g->cloud_name), "%s", basename0(name));
            }
        }
        p = ws(p);
        if (*p == ',')
            p++;
        else if (*p != '}')
            return fail("Invalid save list");
    }
    return true;
}
COLD static bool file_hash(pkv_game_t *g)
{
    struct stat st;
    g->local = !stat(g->save, &st) && S_ISREG(st.st_mode);
    g->local_crc = g->local_size = 0;
    g->nonblank = false;
    if (!g->local)
        return true;
    if (st.st_size <= 0 || st.st_size > MAX_SAVE)
        return fail("Unsupported local save size");
    FILE *f = fopen(g->save, "rb");
    if (!f)
        return fail("Could not read local save");
    unsigned char b[4096];
    size_t n;
    bool ok = true, nonzero = false, nonff = false;
    while ((n = fread(b, 1, sizeof(b), f)))
    {
        for (size_t i = 0; i < n; i++)
        {
            nonzero |= b[i] != 0;
            nonff |= b[i] != 255;
        }
        g->local_crc = crc32(g->local_crc, b, n);
        g->local_size += (uint32_t)n;
        if (!step())
        {
            ok = false;
            break;
        }
    }
    if (ferror(f))
        ok = false;
    fclose(f);
    g->local_mtime = st.st_mtime;
    g->nonblank = nonzero && nonff;
    return ok;
}
COLD static void state_update(pkv_game_t *g)
{
    g->checked = g->remote_known;
    if (!g->remote_known)
    {
        g->state = PKV_UNKNOWN;
        return;
    }
    g->state =
        g->local
            ? (g->cloud ? (g->local_size == g->cloud_size && g->local_crc == g->cloud_crc ? PKV_SYNCED
                                                                                          : PKV_DIFFERENT)
                        : PKV_LOCAL_ONLY)
            : (g->cloud ? PKV_CLOUD_ONLY : PKV_EMPTY);
}
COLD bool pkv_check_local(bool (*tick)(void))
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    progress = tick;
    pkv_error[0] = 0;
    pkv_check_progress = 0;
    for (int i = 0; i < pkv_count; i++)
    {
        if (pkv_games[i].slot1)
            continue;
        last_io = NOW;
        if (!file_hash(pkv_games + i))
            return false;
        if (pkv_games[i].state != PKV_AMBIGUOUS)
            state_update(pkv_games + i);
        pkv_check_progress = (unsigned)(i + 1) * 100 / (unsigned)pkv_count;
    }
    pkv_check_progress = 100;
    return true;
}
COLD bool pkv_refresh(bool (*tick)(void))
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    progress = tick;
    pkv_error[0] = 0;
    last_io = NOW;
    pkv_check_progress = 0;
    pkv_game_t *next = calloc(pkv_count ? pkv_count : 1, sizeof(*next));
    pkv_remote_t *remotes = calloc(PKV_MAX, sizeof(*remotes));
    if (!next || !remotes)
    {
        free(next);
        free(remotes);
        return fail("Not enough memory");
    }
    if (pkv_count)
        memcpy(next, pkv_games, pkv_count * sizeof(*next));
    sink_t meta = {.metadata = true};
    int count = 0;
    bool ok = request("GET", "/api/save-infos", NULL, NULL, &meta);
    if (ok)
        ok = remote_parse(meta.json ? meta.json : "", remotes, &count);
    free(meta.json);
    pkv_check_progress = 10;
    for (int i = 0; i < count && ok; i++)
    {
        pkv_remote_t *r = remotes + i;
        bool wanted = false;
        for (int j = 0; j < pkv_count; j++)
            if (compatible(pkv_games + j, r))
                wanted = true;
        if (!r->active || !wanted)
            continue;
        char path[96];
        snprintf(path, sizeof(path), "/api/save-infos/%lu/download", (unsigned long)r->id);
        sink_t bytes = {.save_data = true};
        ok = request("GET", path, NULL, NULL, &bytes);
        if (ok && bytes.n != 65536 && bytes.n != 131072 && bytes.n != 524288 && bytes.n != 1048576)
            ok = fail("Unsupported cloud save size");
        if (ok)
        {
            r->crc = bytes.crc;
            r->size = bytes.n;
            r->hashed = true;
        }
        pkv_check_progress = 10 + (unsigned)(i + 1) * 70 / (unsigned)(count ? count : 1);
    }
    for (int i = 0; i < pkv_count && ok; i++)
    {
        pkv_game_t *g = next + i;
        if (g->slot1)
            continue;
        int match = remote_match(g, remotes, count);
        g->cloud = false;
        g->checked = false;
        g->remote_known = false;
        g->state = PKV_UNKNOWN;
        last_io = NOW;
        ok = file_hash(g);
        if (!ok)
            break;
        if (match == -2)
        {
            g->state = PKV_AMBIGUOUS;
            continue;
        }
        g->cloud_id = 0;
        g->cloud_name[0] = 0;
        if (match >= 0)
        {
            const pkv_remote_t *r = remotes + match;
            g->cloud = true;
            g->cloud_id = r->id;
            snprintf(g->cloud_name, sizeof(g->cloud_name), "%s", basename0(r->path));
            g->cloud_crc = r->crc;
            g->cloud_size = r->size;
            g->remote_known = r->hashed;
        }
        else
            g->remote_known = true;
        state_update(g);
        pkv_check_progress = 80 + (unsigned)(i + 1) * 20 / (unsigned)(pkv_count ? pkv_count : 1);
    }
    if (ok)
    {
        if (pkv_count)
            memcpy(pkv_games, next, pkv_count * sizeof(*next));
        free(pkv_remotes);
        pkv_remotes = remotes;
        remotes = NULL;
        pkv_remote_count = count;
        pkv_catalog_known = true;
        pkv_remote_cached = true;
        pkv_check_progress = 100;
        remote_cache_save();
        cache_save();
        profile_cache_refresh();
    }
    free(next);
    free(remotes);
    return ok;
}
COLD static bool encode(const char *s, char *out, size_t cap)
{
    static const char h[] = "0123456789ABCDEF";
    size_t n = 0;
    for (; *s; s++)
    {
        unsigned c = (unsigned char)*s;
        bool plain = isalnum(c) || c == '-' || c == '_' || c == '.';
        if (n + (plain ? 1 : 3) >= cap)
            return false;
        if (plain)
            out[n++] = (char)c;
        else
        {
            out[n++] = '%';
            out[n++] = h[c >> 4];
            out[n++] = h[c & 15];
        }
    }
    out[n] = 0;
    return true;
}
// File name derives from the cartridge banner, never from a fixed game name or backup counter.
COLD bool pkv_slot1_filename(const char *title, char *out, unsigned n)
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    if (!title || !out || n < 6)
        return fail("Cartridge title unavailable");
    size_t length = strlen(title);
    const char *publisher = strrchr(title, '\n');
    if (publisher)
        length = publisher - title;
    unsigned used = 0;
    for (size_t i = 0; i < length; i++)
    {
        unsigned char c = title[i];
        if (c == '\n' || c == '\r' || c == '\t')
            c = ' ';
        if (c < 32 || c > 126)
            return fail("Unsupported cartridge title");
        if (strchr("/\\:*?\"<>|", c))
            c = '-';
        if (c == ' ' && (!used || out[used - 1] == ' '))
            continue;
        if (used + 5 >= n)
            return fail("Cartridge title too long");
        out[used++] = c;
    }
    while (used && (out[used - 1] == ' ' || out[used - 1] == '.'))
        used--;
    if (!used || out[0] == '.')
        return fail("Cartridge title unavailable");
    memcpy(out + used, ".sav", 5);
    return true;
}
static bool (*slot_upload_tick)(void);
COLD static bool slot_upload_progress(unsigned done, unsigned total)
{
    (void)total;
    pkv_done = done;
    return !slot_upload_tick || slot_upload_tick();
}
COLD bool pkv_slot1_upload(const char *code, const char *title, bool overwrite, bool (*tick)(void))
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
#ifdef PKV_READ_ONLY
    (void)code;
    (void)title;
    (void)overwrite;
    (void)tick;
    return fail("Uploads disabled in this test build");
#else
    char filename[256], backup[160];
    pkv_error[0] = 0;
    if (!code || strlen(code) != 4 || strncmp(code, "IPK", 3))
        return fail("Only HeartGold upload is supported");
    if (!pkv_slot1_filename(title, filename, sizeof(filename)))
        return false;
    slot_upload_tick = tick;
    if (!slot1_backup_heartgold(code, backup, sizeof(backup), pkv_error, sizeof(pkv_error),
                                slot_upload_progress))
        return false;
    // Only the fresh, double-read verified backup can be sent. No arbitrary save path input.
    pkv_game_t target = {.generation = 4};
    snprintf(target.save, sizeof(target.save), "%s", filename);
    progress = tick;
    last_io = NOW;
    sink_t meta = {.metadata = true};
    bool ok = request("GET", "/api/save-infos", NULL, NULL, &meta);
    if (ok)
        ok = cloud_list(meta.json ? meta.json : "", &target, 1, true);
    free(meta.json);
    if (!ok)
        return false;
    if (target.state == PKV_AMBIGUOUS)
        return fail("Duplicate cloud names: upload blocked");
    if (target.cloud && !overwrite)
        return fail("Confirm replacement of the cloud save");
    snprintf(target.save, sizeof(target.save), "%s", backup);
    if (!file_hash(&target))
        return false;
    if (!target.local || target.local_size != 524288)
        return fail("Verified backup is missing or invalid");
    char encoded[768], endpoint[900];
    if (!encode(filename, encoded, sizeof(encoded)))
        return fail("Save name too long");
    snprintf(endpoint, sizeof(endpoint), "/api/save-infos?saveFilesNames=%s&overwrite=%s", encoded,
             overwrite ? "true" : "false");
    sink_t response = {0};
    pkv_done = 0;
    if (!request("POST", endpoint, backup, encoded, &response))
        return false;
    int peer = -1;
    for (int i = 0; i < pkv_count; i++)
    {
        pkv_game_t *g = pkv_games + i;
        if (g->slot1 || g->version != 7)
            continue;
        g->checked = false;
        g->remote_known = false;
        g->state = PKV_UNKNOWN;
        if (peer < 0)
            peer = i;
    }
    if (peer >= 0)
        reconcile_upload(peer);
    else
        cache_save();
    return true;
#endif
}
// A successful POST does not imply the uploaded copy became the server's active save.
COLD static bool reconcile_upload(int index)
{
    pkv_game_t *g = pkv_games + index;
    g->checked = false;
    g->remote_known = false;
    g->state = PKV_UNKNOWN;
    pkv_remote_t *next = calloc(PKV_MAX, sizeof(*next));
    sink_t meta = {.metadata = true};
    int count = 0;
    bool ok = next && request("GET", "/api/save-infos", NULL, NULL, &meta);
    if (ok)
        ok = remote_parse(meta.json ? meta.json : "", next, &count);
    free(meta.json);
    if (ok)
        remote_preserve_hashes(next, count);
    int match = ok ? remote_match(g, next, count) : -1;
    // The upload may have become an inactive duplicate. Follow its parent ID,
    // then inspect the parent's canonical bytes rather than the uploaded bytes.
    if (ok && match < 0)
    {
        uint32_t parent = 0;
        bool ambiguous = false;
        for (int i = 0; i < count; i++)
            if (compatible(g, next + i) && !strcasecmp(basename0(g->save), basename0(next[i].path)))
            {
                if (parent && parent != next[i].id)
                    ambiguous = true;
                parent = next[i].id;
            }
        if (parent && !ambiguous)
            for (int i = 0; i < count; i++)
                if (next[i].active && next[i].id == parent)
                    match = i;
    }
    if (ok && match >= 0)
    {
        char path[96];
        snprintf(path, sizeof(path), "/api/save-infos/%lu/download", (unsigned long)next[match].id);
        sink_t bytes = {.save_data = true};
        ok = request("GET", path, NULL, NULL, &bytes);
        if (ok && bytes.n != 65536 && bytes.n != 131072 && bytes.n != 524288 && bytes.n != 1048576)
            ok = false;
        if (ok)
        {
            g->cloud = true;
            g->cloud_id = next[match].id;
            snprintf(g->cloud_name, sizeof(g->cloud_name), "%s", basename0(next[match].path));
            g->cloud_crc = bytes.crc;
            g->cloud_size = bytes.n;
            g->remote_known = true;
            next[match].crc = bytes.crc;
            next[match].size = bytes.n;
            next[match].hashed = true;
            state_update(g);
        }
    }
    if (ok)
    {
        free(pkv_remotes);
        pkv_remotes = next;
        next = NULL;
        pkv_remote_count = count;
        pkv_catalog_known = true;
        remote_cache_save();
    }
    if (!ok)
    {
        for (int i = 0; i < pkv_remote_count; i++)
            if (compatible(g, pkv_remotes + i))
                pkv_remotes[i].hashed = false;
        remote_cache_save();
    }
    free(next);
    cache_save();
    // The save was uploaded. A follow-up check failure must not report a failed upload or invite retries.
    pkv_error[0] = 0;
    return true;
}
COLD bool pkv_transfer(int index, bool upload, bool (*tick)(void))
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
#ifdef PKV_READ_ONLY
    if (upload)
        return fail("Uploads disabled in this test build");
#endif
    if (index < 0 || index >= pkv_count)
        return fail("Select a game first");
    progress = tick;
    pkv_error[0] = 0;
    last_io = NOW;
    pkv_game_t *g = pkv_games + index;
    if (g->slot1)
        return fail("Slot-1 is backup only; sync is disabled");
    if (g->state == PKV_AMBIGUOUS)
        return fail("Duplicate cloud names: rename them in PKVault");
    uint32_t transferred_crc = 0, transferred_size = 0;
    if (upload)
    {
        if (!file_hash(g))
            return false;
        transferred_crc = g->local_crc;
        transferred_size = g->local_size;
        char name[768], path[900];
        if (!g->local)
            return fail("There is no local save");
        if (!g->nonblank || (g->local_size != 65536 && g->local_size != 131072 && g->local_size != 524288 &&
                             g->local_size != 1048576))
            return fail("Empty or unsupported local save; upload blocked");
        if (!encode(g->cloud ? g->cloud_name : basename0(g->save), name, sizeof(name)))
            return fail("Save name too long");
        snprintf(path, sizeof(path), "/api/save-infos?saveFilesNames=%s&overwrite=%s", name,
                 g->cloud ? "true" : "false");
        sink_t s = {0};
        if (!request("POST", path, g->save, name, &s))
            return false;
        return reconcile_upload(index);
    }
    else
    {
        if (!g->cloud)
            return fail("There is no cloud save");
        char path[96];
        snprintf(path, sizeof(path), "/api/save-infos/%lu/download", (unsigned long)g->cloud_id);
        FILE *f = fopen(TMP, "wb");
        if (!f)
            return fail("Could not create download file");
        sink_t s = {.file = f};
        bool ok = request("GET", path, NULL, NULL, &s);
        if (s.n != 65536 && s.n != 131072 && s.n != 524288 && s.n != 1048576)
            ok = false;
        if (fflush(f) || fsync(fileno(f)))
            ok = false;
        if (fclose(f))
            ok = false;
        if (!ok)
        {
            remove(TMP);
            return pkv_error[0] ? false : fail("Invalid or incomplete save");
        }
        transferred_crc = s.crc;
        transferred_size = (uint32_t)s.n;
        // Keep the original save until the complete replacement is durable.
        char backup[300];
        unsigned i;
        for (i = 0; i < 1000; i++)
        {
            snprintf(backup, sizeof(backup), "%s.pkv-%u.bak", g->save, i);
            if (access(backup, F_OK))
                break;
        }
        if (i == 1000)
        {
            remove(TMP);
            return fail("Too many save backups");
        }
        struct stat st;
        bool had = !stat(g->save, &st);
        if (profile_transfer && had)
        {
            remove(TMP);
            return fail("A profile already uses the download filename");
        }
        if (had && rename(g->save, backup))
        {
            remove(TMP);
            return fail("Could not back up local save");
        }
        if (rename(TMP, g->save))
        {
            if (had)
                rename(backup, g->save);
            remove(TMP);
            return fail("Could not install downloaded save");
        }
#ifndef PKV_HOST
        extern void up_save_changed(const char *);
        up_save_changed(g->save);
#endif
    }
    // Downloads provide the actual cloud bytes. An upload to a new remote save
    // has no returned cloud ID, so the next explicit remote refresh resolves it.
    if (g->cloud)
    {
        g->cloud_crc = transferred_crc;
        g->cloud_size = transferred_size;
        g->remote_known = true;
    }
    else
    {
        g->remote_known = false;
        g->state = PKV_UNKNOWN;
    }
    last_io = NOW;
    if (!file_hash(g))
        return false;
    state_update(g);
    cache_save();
    return true;
}
COLD bool pkv_download_remote(int game, int remote, bool (*tick)(void))
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    if (!pkv_remote_compatible(game, remote) || !pkv_remotes[remote].active)
        return fail("Only the active compatible save can be downloaded");
    pkv_remote_t chosen = pkv_remotes[remote];
    pkv_game_t previous = pkv_games[game];
    progress = tick;
    last_io = NOW;
    pkv_error[0] = 0;
    // Confirm that the selected copy is still the server's active copy before touching the local save.
    pkv_remote_t *fresh = calloc(PKV_MAX, sizeof(*fresh));
    if (!fresh)
        return fail("Not enough memory");
    sink_t meta = {.metadata = true};
    int count = 0;
    bool ok = request("GET", "/api/save-infos", NULL, NULL, &meta);
    if (ok)
        ok = remote_parse(meta.json ? meta.json : "", fresh, &count);
    free(meta.json);
    bool found = false;
    for (int i = 0; ok && i < count; i++)
        if (fresh[i].active && fresh[i].id == chosen.id && compatible(&previous, fresh + i) &&
            !strcmp(fresh[i].path, chosen.path) && !strcmp(fresh[i].modified, chosen.modified))
            found = true;
    free(fresh);
    if (!ok)
        return false;
    if (!found)
        return fail("Remote copy changed; Refresh and select again");
    pkv_game_t *g = pkv_games + game;
    g->cloud = true;
    g->cloud_id = chosen.id;
    g->state = PKV_UNKNOWN;
    snprintf(g->cloud_name, sizeof(g->cloud_name), "%s", basename0(chosen.path));
    ok = pkv_transfer(game, false, tick);
    if (!ok)
        pkv_games[game] = previous;
    return ok;
}
COLD bool pkv_upload_local(int game, bool (*tick)(void))
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
#ifdef PKV_READ_ONLY
    (void)game;
    (void)tick;
    return fail("Uploads disabled in this test build");
#else
    if (game < 0 || game >= pkv_count || pkv_games[game].slot1)
        return fail("Select an SD save");
    progress = tick;
    last_io = NOW;
    pkv_error[0] = 0;
    pkv_game_t *g = pkv_games + game, previous = *g;
    if (!file_hash(g) || !g->local)
        return fail("There is no valid local save");
    if (!g->nonblank || (g->local_size != 65536 && g->local_size != 131072 && g->local_size != 524288 &&
                         g->local_size != 1048576))
        return fail("Empty or unsupported local save; upload blocked");
    pkv_remote_t *fresh = calloc(PKV_MAX, sizeof(*fresh));
    if (!fresh)
        return fail("Not enough memory");
    sink_t meta = {.metadata = true};
    int count = 0;
    bool ok = request("GET", "/api/save-infos", NULL, NULL, &meta);
    if (ok)
        ok = remote_parse(meta.json ? meta.json : "", fresh, &count);
    free(meta.json);
    g->cloud = false;
    g->cloud_id = 0;
    g->cloud_name[0] = 0;
    g->state = PKV_UNKNOWN;
    int matches = 0;
    for (int i = 0; ok && i < count; i++)
        if (!strcasecmp(basename0(fresh[i].path), basename0(g->save)))
        {
            if (!compatible(g, fresh + i))
            {
                ok = fail("Cloud filename belongs to a different game");
                break;
            }
            if (++matches > 1)
            {
                ok = fail("Duplicate cloud filenames: upload blocked");
                break;
            }
            g->cloud = true;
            g->cloud_id = fresh[i].id;
            snprintf(g->cloud_name, sizeof(g->cloud_name), "%s", basename0(g->save));
        }
    free(fresh);
    if (ok)
        ok = pkv_transfer(game, true, tick);
    if (!ok)
        *g = previous;
    return ok;
#endif
}
COLD void pkv_profiles_close(void)
{
    free(pkv_profiles);
    pkv_profiles = NULL;
    pkv_profile_count = 0;
}
COLD static void profile_key(unsigned id, char out[256])
{
    char hash[65];
    sp_hex(pkv_rom_hash, hash);
    snprintf(out, 256, "@%s/%u", hash, id);
}
COLD static int active_remote(uint32_t id)
{
    for (int i = 0; i < pkv_remote_count; i++)
        if (pkv_remotes[i].active && pkv_remotes[i].id == id)
            return i;
    return -1;
}
COLD static void profile_bind(unsigned id, const pkv_game_t *info)
{
    unsigned count;
    pkv_cache_entry_t *v = cache_entries(&count);
    if (!v)
        return;
    pkv_cache_entry_t e = {
        .id = info->cloud_id, .crc = info->cloud_crc, .size = info->cloud_size, .cloud = info->cloud};
    profile_key(id, e.rom);
    snprintf(e.cloud_name, sizeof(e.cloud_name), "%s", info->cloud_name);
    cache_put(v, &count, &e);
    cache_write_entries(v, count);
    free(v);
}
COLD static void profile_cache_refresh(void)
{
    unsigned count;
    pkv_cache_entry_t *v = cache_entries(&count);
    if (!v)
        return;
    for (unsigned i = 0; i < count; i++)
        if (v[i].rom[0] == '@')
        {
            int r = active_remote(v[i].id);
            if (r >= 0 && pkv_remotes[r].hashed)
            {
                v[i].crc = pkv_remotes[r].crc;
                v[i].size = pkv_remotes[r].size;
                snprintf(v[i].cloud_name, sizeof(v[i].cloud_name), "%s", basename0(pkv_remotes[r].path));
            }
        }
    cache_write_entries(v, count);
    free(v);
}
// A ROM's profile list is a screen session. Navigation never reopens it.
// Completed mutations update only their affected entries and cached remote states.
COLD static bool profiles_reserve(void)
{
    if (pkv_profile_count >= SP_MAX)
        return fail("Too many save profiles");
    pkv_profile_t *next = realloc(pkv_profiles, (pkv_profile_count + 1) * sizeof(*next));
    if (!next)
        return fail("Not enough memory");
    pkv_profiles = next;
    return true;
}
COLD static int profile_order(const void *a, const void *b)
{
    const pkv_profile_t *x = a, *y = b;
    if (x->file.legacy != y->file.legacy)
        return x->file.legacy ? 1 : -1;
    if (x->file.id != y->file.id)
        return x->file.id < y->file.id ? -1 : 1;
    return strcmp(x->file.path, y->file.path);
}
COLD static void profiles_sync(int game)
{
    for (int i = 0; i < pkv_profile_count; i++)
    {
        pkv_profile_t *p = pkv_profiles + i;
        int r = active_remote(p->remote_id);
        p->checked = false;
        if (r < 0 && !p->remote_id && p->file.exists && !p->file.legacy)
        {
            int matches = 0;
            for (int j = 0; j < pkv_remote_count; j++)
                if (pkv_remote_compatible(game, j) && pkv_remotes[j].active && pkv_remotes[j].hashed &&
                    pkv_remotes[j].crc == p->crc && pkv_remotes[j].size == p->file.bytes)
                {
                    r = j;
                    matches++;
                }
            if (matches != 1)
                r = -1;
        }
        if (r >= 0 && pkv_remote_compatible(game, r))
        {
            p->remote_id = pkv_remotes[r].id;
            p->checked = pkv_remotes[r].hashed;
            p->state = !p->checked                                                            ? PKV_UNKNOWN
                       : !p->file.exists                                                      ? PKV_CLOUD_ONLY
                       : p->crc == pkv_remotes[r].crc && p->file.bytes == pkv_remotes[r].size ? PKV_SYNCED
                                                                                              : PKV_DIFFERENT;
        }
        else if (p->remote_id)
            p->state = PKV_UNKNOWN;
        else if (p->state != PKV_UNKNOWN)
            p->state = p->file.exists ? PKV_LOCAL_ONLY : PKV_EMPTY;
    }
}
COLD static void profiles_home(int game)
{
    pkv_game_t *g = pkv_games + game;
    for (int i = 0; i < pkv_profile_count; i++)
        if (pkv_profiles[i].file.in_use)
        {
            pkv_profile_t *p = pkv_profiles + i;
            g->local = p->file.exists;
            g->local_crc = p->crc;
            g->local_size = p->file.bytes;
            g->nonblank = p->nonblank;
            g->state = p->state;
            g->cloud = false;
            g->cloud_id = p->remote_id;
            g->checked = g->remote_known = p->checked;
            int r = active_remote(p->remote_id);
            if (r >= 0 && pkv_remote_compatible(game, r))
            {
                g->cloud = true;
                g->cloud_crc = pkv_remotes[r].crc;
                g->cloud_size = pkv_remotes[r].size;
                snprintf(g->cloud_name, sizeof(g->cloud_name), "%s", basename0(pkv_remotes[r].path));
            }
            else
                g->cloud_name[0] = 0;
        }
}
// Caller reserves one slot before creating a file, so this cannot fail after a
// successful transfer. Existing identical profiles retain their actual filename.
COLD static void profile_store(unsigned id, const char *path, uint32_t crc, uint32_t bytes, bool nonblank,
                               uint32_t remote_id)
{
    pkv_profile_t *p = NULL;
    for (int i = 0; i < pkv_profile_count; i++)
        if (!pkv_profiles[i].file.legacy && pkv_profiles[i].file.id == id)
        {
            p = pkv_profiles + i;
            break;
        }
    if (!p)
    {
        p = pkv_profiles + pkv_profile_count++;
        memset(p, 0, sizeof(*p));
        p->file.id = id;
        snprintf(p->file.path, sizeof(p->file.path), "%s", path);
    }
    p->file.exists = true;
    p->file.bytes = bytes;
    p->crc = crc;
    p->nonblank = nonblank;
    p->remote_id = remote_id;
    p->state = PKV_LOCAL_ONLY;
    qsort(pkv_profiles, pkv_profile_count, sizeof(*pkv_profiles), profile_order);
}
COLD int pkv_profile_for_remote(int game, int remote)
{
    if (!pkv_enabled)
        return -1;
    if (!pkv_remote_compatible(game, remote) || !pkv_remotes[remote].active || !pkv_remotes[remote].hashed)
        return -1;
    const pkv_remote_t *r = pkv_remotes + remote;
    int found = -1;
    for (int i = 0; i < pkv_profile_count; i++)
    {
        const pkv_profile_t *p = pkv_profiles + i;
        if (p->file.legacy || !p->file.exists || !p->nonblank || p->crc != r->crc || p->file.bytes != r->size)
            continue;
        if (p->file.in_use)
            return i;
        if (found < 0)
            found = i;
    }
    return found;
}
COLD static bool profile_tick(void)
{
    pkv_done = (uint32_t)sp_done;
    return !progress || progress();
}
COLD bool pkv_profiles_open(int game, bool (*tick)(void))
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    if (game < 0 || game >= pkv_count || pkv_games[game].slot1)
        return fail("Select an SD ROM");
    pkv_profiles_close();
    progress = tick;
    pkv_error[0] = 0;
#ifndef PKV_HOST
    if (pkv_games[game].generation == 3)
    {
        extern bool gba_profile_recover(void);
        if (!gba_profile_recover())
            return fail("Could not recover the pending GBA save");
    }
#endif
    if (!sp_identity(pkv_games[game].rom, pkv_rom_hash, profile_tick))
        return fail(sp_error);
    sp_save_t *files = NULL;
    int count;
    if (!sp_list(pkv_games[game].rom, &files, &count))
        return fail(sp_error);
    pkv_profiles = calloc(count ? count : 1, sizeof(*pkv_profiles));
    if (!pkv_profiles)
    {
        free(files);
        return fail("Not enough memory");
    }
    pkv_profile_count = count;
    unsigned cached;
    pkv_cache_entry_t *entries = cache_entries(&cached);
    bool bindings_changed = false;
    for (int i = 0; i < count; i++)
    {
        pkv_profile_t *p = pkv_profiles + i;
        p->file = files[i];
        p->state = p->file.exists ? PKV_LOCAL_ONLY : PKV_EMPTY;
        if (p->file.exists && !sp_crc_file(p->file.path, &p->crc, &p->file.bytes, &p->nonblank, profile_tick))
        {
            free(files);
            free(entries);
            pkv_profiles_close();
            return fail(sp_error);
        }
        char key[256];
        profile_key(p->file.id, key);
        if (entries && !p->file.legacy)
            for (unsigned j = 0; j < cached; j++)
                if (!strcmp(entries[j].rom, key))
                {
                    p->remote_id = entries[j].id;
                    break;
                }

        int r = active_remote(p->remote_id);
        if (r < 0 && !p->file.legacy && p->file.exists)
        {
            int matches = 0;
            for (int j = 0; j < pkv_remote_count; j++)
                if (pkv_remote_compatible(game, j) && pkv_remotes[j].active && pkv_remotes[j].hashed &&
                    pkv_remotes[j].crc == p->crc && pkv_remotes[j].size == p->file.bytes)
                {
                    r = j;
                    matches++;
                }
            if (matches != 1)
                r = -1;
        }
        if (r >= 0 && pkv_remote_compatible(game, r))
        {
            if (entries && !p->file.legacy && p->remote_id != pkv_remotes[r].id)
            {
                pkv_cache_entry_t binding = {.id = pkv_remotes[r].id,
                                             .crc = pkv_remotes[r].crc,
                                             .size = pkv_remotes[r].size,
                                             .cloud = true};
                snprintf(binding.rom, sizeof(binding.rom), "%s", key);
                snprintf(binding.cloud_name, sizeof(binding.cloud_name), "%s",
                         basename0(pkv_remotes[r].path));
                cache_put(entries, &cached, &binding);
                bindings_changed = true;
            }
            p->remote_id = pkv_remotes[r].id;
            p->checked = pkv_remotes[r].hashed;
            p->state = p->checked ? (p->crc == pkv_remotes[r].crc && p->file.bytes == pkv_remotes[r].size
                                         ? PKV_SYNCED
                                         : PKV_DIFFERENT)
                                  : PKV_UNKNOWN;
        }
        else if (p->remote_id)
            p->state = PKV_UNKNOWN;
    }
    profiles_home(game);
    free(files);
    if (bindings_changed)
        cache_write_entries(entries, cached);
    free(entries);
    return true;
}
COLD bool pkv_profile_download(int game, int remote, unsigned *profile, bool (*tick)(void))
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    if (!pkv_remote_compatible(game, remote) || !pkv_remotes[remote].active)
        return fail("Choose an active remote candidate");
    if (!profiles_reserve())
        return false;
    char path[256];
    if (!sp_next(pkv_games[game].rom, profile, path))
        return fail(sp_error);
    pkv_game_t previous = pkv_games[game];
    snprintf(pkv_games[game].save, sizeof(pkv_games[game].save), "%s", path);
    pkv_games[game].local = false;
    profile_transfer = true;
    bool ok = pkv_download_remote(game, remote, tick);
    pkv_game_t result = pkv_games[game];
    profile_transfer = false;
    pkv_games[game] = previous;
    if (!ok)
        return false;
    // Repeated downloads with identical bytes reuse an existing profile, never overwrite it.
    for (int i = 0; i < pkv_profile_count; i++)
    {
        pkv_profile_t *p = pkv_profiles + i;
        if (!p->file.legacy && p->file.exists && p->file.bytes == result.local_size &&
            p->crc == result.local_crc && sp_equal_files(p->file.path, path, tick))
        {
            remove(path);
            *profile = p->file.id;
            break;
        }
    }
    pkv_remotes[remote].crc = result.cloud_crc;
    pkv_remotes[remote].size = result.cloud_size;
    pkv_remotes[remote].hashed = true;
    remote_cache_save();
    profile_bind(*profile, &result);
    profile_store(*profile, path, result.local_crc, result.local_size, result.nonblank, result.cloud_id);
    profiles_sync(game);
    profiles_home(game);
    return true;
}
COLD bool pkv_profile_upload(int game, int profile, bool (*tick)(void))
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
#ifdef PKV_READ_ONLY
    (void)game;
    (void)profile;
    (void)tick;
    return fail("Uploads disabled in this test build");
#else
    if (game < 0 || game >= pkv_count || profile < 0 || profile >= pkv_profile_count ||
        pkv_profiles[profile].file.legacy || !pkv_profiles[profile].file.exists)
        return fail("Select an available profile");
    pkv_game_t previous = pkv_games[game];
    sp_save_t selected = pkv_profiles[profile].file;
    snprintf(pkv_games[game].save, sizeof(pkv_games[game].save), "%s", selected.path);
    profile_transfer = true;
    bool ok = pkv_upload_local(game, tick);
    pkv_game_t result = pkv_games[game];
    profile_transfer = false;
    pkv_games[game] = previous;
    if (ok)
    {
        profile_bind(selected.id, &result);
        pkv_profile_t *p = pkv_profiles + profile;
        p->crc = result.local_crc;
        p->file.bytes = result.local_size;
        p->nonblank = result.nonblank;
        p->remote_id = result.cloud_id;
        p->state = PKV_UNKNOWN;
        profile_cache_refresh();
        profiles_sync(game);
        profiles_home(game);
    }
    return ok;
#endif
}
COLD bool pkv_profile_activate(int game, int profile, sp_refs_fn refs, bool (*tick)(void))
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    if (game < 0 || game >= pkv_count || profile < 0 || profile >= pkv_profile_count ||
        pkv_profiles[profile].file.legacy)
        return fail("Select a local profile");
    char next[256];
    if (!sp_activate(pkv_games[game].rom, pkv_profiles[profile].file.id, next, refs, tick))
        return fail(sp_error);
    // The references hook updates both the runtime catalog and optional path caches.
    if (strcmp(pkv_games[game].rom, next))
        snprintf(pkv_games[game].rom, sizeof(pkv_games[game].rom), "%s", next);
    snprintf(pkv_games[game].save, sizeof(pkv_games[game].save), "%s", next);
    char *dot = strrchr(pkv_games[game].save, '.');
    if (dot)
        strcpy(dot, ".sav");
    for (int i = 0; i < pkv_profile_count; i++)
        pkv_profiles[i].file.in_use = i == profile;
    profiles_sync(game);
    profiles_home(game);
    cache_save();
    return true;
}
COLD bool pkv_profile_import(int game, int profile, unsigned *created, bool (*tick)(void))
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    if (game < 0 || game >= pkv_count || profile < 0 || profile >= pkv_profile_count ||
        !pkv_profiles[profile].file.legacy)
        return fail("Select a legacy backup");
    if (!profiles_reserve())
        return false;
    if (!sp_import(pkv_games[game].rom, pkv_profiles[profile].file.path, created, tick))
        return fail(sp_error);
    sp_family_t family;
    char path[256];
    uint32_t crc, bytes;
    bool nonblank;
    if (!sp_family(pkv_games[game].rom, &family) || !sp_save_path(&family, *created, path) ||
        !sp_crc_file(path, &crc, &bytes, &nonblank, tick))
        return fail(sp_error);
    profile_store(*created, path, crc, bytes, nonblank, 0);
    profiles_sync(game);
    profiles_home(game);
    return true;
}
COLD bool pkv_profile_delete(int game, int profile, char backup[256])
{
    if (!pkv_enabled)
        return fail("PKVault integration is disabled");
    if (game < 0 || game >= pkv_count || pkv_games[game].slot1 || profile < 0 ||
        profile >= pkv_profile_count || !backup)
        return fail("Select a local save");
    pkv_profile_t p = pkv_profiles[profile];
    sp_family_t family;
    if (!sp_family(pkv_games[game].rom, &family))
        return fail(sp_error);
    if (p.file.in_use || (!p.file.legacy && p.file.id == family.active))
        return fail("Activate another save before deleting this one");
    if (!p.file.exists)
        return fail("There is no local save to delete");
    if ((mkdir(PKV_DIR "/backups", 0777) && errno != EEXIST) ||
        (mkdir(PKV_DIR "/backups/pkvault", 0777) && errno != EEXIST))
        return fail("Could not create backup folder");
    char hash[65];
    sp_hex(pkv_rom_hash, hash);
    unsigned n;
    for (n = 0; n < 10000; n++)
    {
        snprintf(backup, 256, PKV_DIR "/backups/pkvault/%.32s-%u-%u.sav", hash, p.file.id, n);
        if (access(backup, F_OK))
            break;
    }
    if (n == 10000)
        return fail("Too many deleted-save backups");
    if (rename(p.file.path, backup))
        return fail("Could not move the save to backup");
    // Profile 1 remains a new-game placeholder; numbered profiles disappear.
    if (p.file.id == 1 && !p.file.legacy)
    {
        memset(pkv_profiles + profile, 0, sizeof(*pkv_profiles));
        pkv_profiles[profile].file = p.file;
        pkv_profiles[profile].file.exists = false;
        pkv_profiles[profile].file.bytes = 0;
        pkv_profiles[profile].state = PKV_EMPTY;
    }
    else
    {
        memmove(pkv_profiles + profile, pkv_profiles + profile + 1,
                (pkv_profile_count - profile - 1) * sizeof(*pkv_profiles));
        pkv_profile_count--;
    }
    if (!p.file.legacy)
    {
        char key[256];
        profile_key(p.file.id, key);
        unsigned count;
        pkv_cache_entry_t *v = cache_entries(&count);
        if (v)
        {
            for (unsigned i = 0; i < count; i++)
                if (!strcmp(v[i].rom, key))
                {
                    memmove(v + i, v + i + 1, (count - i - 1) * sizeof(*v));
                    count--;
                    break;
                }
            cache_write_entries(v, count);
            free(v);
        }
    }
    profiles_home(game);
    cache_save();
    return true;
}
COLD void pkv_local_check(void)
{
    if (!pkv_enabled)
        return;
    progress = NULL;
    for (int i = 0; i < pkv_count; i++)
    {
        pkv_game_t *g = pkv_games + i;
        if (g->slot1 || !g->checked)
            continue;
        last_io = NOW;
        if (!file_hash(g))
        {
            g->checked = false;
            g->state = PKV_UNKNOWN;
        }
        else if (g->state != PKV_AMBIGUOUS)
            state_update(g);
    }
}
COLD int pkv_state(const char *rom)
{
    if (!pkv_enabled)
        return -1;
    for (int i = 0; i < pkv_count; i++)
        if (!strcmp(rom, pkv_games[i].rom))
            return pkv_games[i].state;
    return -1;
}
COLD const char *pkv_state_name(int state)
{
    static const char *names[] = {"Not checked",     "Synced",      "Out of sync",       "Local save only",
                                  "Cloud save only", "No save yet", "Choose remote save"};
    return state >= 0 && state <= PKV_AMBIGUOUS ? names[state] : "Not checked";
}
