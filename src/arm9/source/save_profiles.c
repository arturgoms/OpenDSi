// Stateless save families and content-derived ROM identities. No persistent ID catalog.
#include "save_profiles.h"
#include "../../../third_party/bearssl/inc/bearssl_hash.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef SP_DIR
#define SP_DIR "/OpenDSi"
#endif
#ifdef __arm__
#include <nds.h>
#include "crash.h"
#include "telemetry.h"
#define COLD __attribute__((noinline, section(".latez")))
#define SP_YIELD()                                                                                           \
    do                                                                                                       \
    {                                                                                                        \
        crash_main_beat++;                                                                                   \
        cothread_yield();                                                                                    \
    } while (0)
#else
#define COLD
#define SP_YIELD() ((void)0)
#endif
char sp_error[128];
uint64_t sp_done, sp_total;
static struct
{
    char path[SP_PATH];
    uint8_t hash[32];
    int64_t size, mtime;
} hashes[8];
static unsigned hash_next;
COLD static bool fail(const char *s)
{
    snprintf(sp_error, sizeof(sp_error), "%s", s);
    return false;
}
COLD static bool step(bool (*tick)(void))
{
    SP_YIELD();
    return !tick || tick() || fail("Cancelled");
}
COLD static const char *base(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}
COLD static uint32_t crc_more(uint32_t crc, const void *buf, size_t n)
{
    const unsigned char *p = buf;
    crc = ~crc;
    while (n--)
    {
        crc ^= *p++;
        for (int i = 0; i < 8; i++)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
    }
    return ~crc;
}
COLD FILE *sp_open_read(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f)
        return f;
    char old[300];
    snprintf(old, sizeof(old), "%s.profile-old", path);
    if (access(old, F_OK))
        return NULL;
    if (rename(old, path))
        return NULL;
    return fopen(path, "rb");
}
COLD bool sp_replace(const char *tmp, const char *path)
{
    char old[300];
    snprintf(old, sizeof(old), "%s.profile-old", path);
    bool had = access(path, F_OK) == 0;
    if (had)
    {
        if (remove(old) && errno != ENOENT)
            return false;
        if (rename(path, old))
            return false;
    }
    if (rename(tmp, path))
    {
        if (had)
            rename(old, path);
        return false;
    }
    remove(old);
    return true;
}
COLD static bool number(const char *p, const char **end, unsigned *v)
{
    if (*p < '1' || *p > '9')
        return false;
    uint32_t n = 0;
    while (isdigit((unsigned char)*p))
    {
        unsigned d = *p++ - '0';
        if (n > (UINT32_MAX - d) / 10)
            return false;
        n = n * 10 + d;
    }
    *end = p;
    *v = n;
    return true;
}
COLD bool sp_family(const char *rom, sp_family_t *f)
{
    memset(f, 0, sizeof(*f));
    const char *e = strrchr(rom, '.');
    if (rom[0] != '/' || !e || strlen(rom) >= SP_PATH ||
        (strcasecmp(e, ".nds") && strcasecmp(e, ".gba") && strcasecmp(e, ".dsi") && strcasecmp(e, ".srl")))
        return fail("Unsupported ROM path");
    snprintf(f->stem, sizeof(f->stem), "%.*s", (int)(e - rom), rom);
    strcpy(f->ext, e);
    f->active = 1;
    char *d = strrchr(f->stem, '.');
    if (d)
    {
        unsigned id;
        const char *end;
        if (number(d + 1, &end, &id) && !*end && id >= 2)
        {
            char other[SP_PATH];
            int n = snprintf(other, sizeof(other), "%.*s%s", (int)(d - f->stem), f->stem, f->ext);
            if (n < (int)sizeof(other) && (access(rom, F_OK) != 0 || access(other, F_OK) != 0))
            {
                *d = 0;
                f->active = id;
            }
        }
    }
    return true;
}
COLD static bool family_path(const sp_family_t *f, unsigned id, const char *ext, char out[SP_PATH])
{
    if (!id)
        return fail("Invalid profile number");
    int n = id == 1 ? snprintf(out, SP_PATH, "%s%s", f->stem, ext)
                    : snprintf(out, SP_PATH, "%s.%u%s", f->stem, id, ext);
    return n < SP_PATH || fail("Profile filename is too long");
}
COLD bool sp_save_path(const sp_family_t *f, unsigned id, char out[SP_PATH])
{
    return family_path(f, id, ".sav", out);
}
COLD bool sp_rom_path(const sp_family_t *f, unsigned id, char out[SP_PATH])
{
    return family_path(f, id, f->ext, out);
}
COLD static int save_cmp(const void *a, const void *b)
{
    const sp_save_t *x = a, *y = b;
    if (x->legacy != y->legacy)
        return x->legacy ? 1 : -1;
    if (x->id != y->id)
        return x->id < y->id ? -1 : 1;
    return strcmp(x->path, y->path);
}
COLD bool sp_list(const char *rom, sp_save_t **out, int *count)
{
    *out = NULL;
    *count = 0;
    sp_family_t f;
    if (!sp_family(rom, &f))
        return false;
    char dir[SP_PATH];
    snprintf(dir, sizeof(dir), "%s", f.stem);
    char *slash = strrchr(dir, '/');
    if (!slash)
        return fail("ROM must have an absolute path");
    if (slash == dir)
        slash[1] = 0;
    else
        *slash = 0;
    DIR *d = opendir(dir);
    if (!d)
        return fail("Could not read save folder");
    const char *prefix = base(f.stem);
    size_t len = strlen(prefix);
    struct dirent *e;
    bool ok = true;
    while ((e = readdir(d)))
    {
        const char *p = e->d_name;
        if (strncasecmp(p, prefix, len))
            continue;
        p += len;
        unsigned id = 1;
        bool legacy = false;
        if (!strcasecmp(p, ".sav"))
        {
        }
        else
        {
            if (*p++ != '.')
                continue;
            if (!strncasecmp(p, "sav.pkv-", 8))
            {
                legacy = true;
                id = 0;
            }
            else
            {
                const char *end;
                if (!number(p, &end, &id) || id < 2)
                    continue;
                p = end;
                if (!strcasecmp(p, ".sav"))
                {
                }
                else if (!strncasecmp(p, ".sav.pkv-", 9))
                {
                    legacy = true;
                    id = 0;
                }
                else
                    continue;
            }
            if (legacy)
            {
                const char *tail = strrchr(e->d_name, '.');
                if (!tail || strcasecmp(tail, ".bak"))
                    continue;
            }
        }
        char path[SP_PATH];
        if (snprintf(path, sizeof(path), "%s%s%s", dir, strcmp(dir, "/") ? "/" : "", e->d_name) >= SP_PATH)
            continue;
        struct stat st;
        if (stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 || st.st_size > 4 * 1024 * 1024)
            continue;
        if (!legacy && id != f.active)
        {
            char owner[SP_PATH];
            if (!sp_rom_path(&f, id, owner))
            {
                ok = false;
                break;
            }
            if (!access(owner, F_OK))
                continue;
        }
        if (*count >= SP_MAX)
        {
            ok = fail("Too many save profiles in this folder");
            break;
        }
        sp_save_t *v = realloc(*out, (*count + 1) * sizeof(*v));
        if (!v)
        {
            ok = fail("Not enough memory");
            break;
        }
        *out = v;
        sp_save_t *r = v + (*count)++;
        memset(r, 0, sizeof(*r));
        snprintf(r->path, sizeof(r->path), "%s", path);
        r->id = id;
        r->bytes = st.st_size;
        r->legacy = legacy;
        r->exists = true;
        r->in_use = !legacy && id == f.active;
    }
    closedir(d);
    if (ok)
    {
        unsigned defaults[2] = {1, f.active};
        for (int k = 0; k < 2; k++)
        {
            bool found = false;
            for (int i = 0; i < *count; i++)
                if (!(*out)[i].legacy && (*out)[i].id == defaults[k])
                    found = true;
            if (!found)
            {
                sp_save_t *v = realloc(*out, (*count + 1) * sizeof(*v));
                if (!v)
                {
                    ok = fail("Not enough memory");
                    break;
                }
                *out = v;
                sp_save_t *r = v + (*count)++;
                memset(r, 0, sizeof(*r));
                r->id = defaults[k];
                r->in_use = defaults[k] == f.active;
                if (!sp_save_path(&f, r->id, r->path))
                {
                    ok = false;
                    break;
                }
            }
        }
    }
    if (!ok)
    {
        free(*out);
        *out = NULL;
        *count = 0;
        return false;
    }
    if (*count > 1)
        qsort(*out, *count, sizeof(**out), save_cmp);
    return true;
}
COLD bool sp_next(const char *rom, unsigned *id, char out[SP_PATH])
{
    sp_family_t f;
    sp_save_t *v = NULL;
    int n;
    if (!sp_family(rom, &f) || !sp_list(rom, &v, &n))
        return false;
    unsigned max = 1;
    for (int i = 0; i < n; i++)
        if (!v[i].legacy && v[i].id > max)
            max = v[i].id;
    free(v);
    for (;;)
    {
        if (max == UINT32_MAX)
            return fail("Profile number limit reached");
        max++;
        char rp[SP_PATH];
        if (!sp_save_path(&f, max, out) || !sp_rom_path(&f, max, rp))
            return false;
        if (access(out, F_OK) && access(rp, F_OK))
        {
            *id = max;
            return true;
        }
    }
}
COLD void sp_hex(const uint8_t hash[32], char out[65])
{
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++)
    {
        out[i * 2] = hex[hash[i] >> 4];
        out[i * 2 + 1] = hex[hash[i] & 15];
    }
    out[64] = 0;
}
COLD void sp_forget_identity(const char *rom)
{
    for (unsigned i = 0; i < 8; i++)
        if (!strcmp(hashes[i].path, rom))
            hashes[i].path[0] = 0;
}
COLD bool sp_cached_identity(const char *rom, uint8_t out[32])
{
    struct stat st;
    if (stat(rom, &st))
        return false;
    for (unsigned i = 0; i < 8; i++)
        if (!strcmp(hashes[i].path, rom) && hashes[i].size == st.st_size && hashes[i].mtime == st.st_mtime)
        {
            memcpy(out, hashes[i].hash, 32);
            return true;
        }
    return false;
}
// Domain and byte encoding are part of the sampled-ID format. Never mix this
// value with the former full-file SHA-256 IDs or use it as proof of equality.
COLD static void identity_u64(br_sha256_context *sha, uint64_t value)
{
    uint8_t le[8];
    for (unsigned i = 0; i < sizeof(le); i++)
    {
        le[i] = value & 255;
        value >>= 8;
    }
    br_sha256_update(sha, le, sizeof(le));
}
COLD static uint32_t identity_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
COLD bool sp_identity(const char *rom, uint8_t out[32], bool (*tick)(void))
{
    sp_error[0] = 0;
    if (sp_cached_identity(rom, out))
        return true;
    FILE *f = fopen(rom, "rb");
    if (!f)
        return fail("ROM is missing");
    struct stat st;
    if (fstat(fileno(f), &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > INT32_MAX)
    {
        fclose(f);
        return fail("Could not read ROM size");
    }
    uint8_t *buf = malloc(4096);
    if (!buf)
    {
        fclose(f);
        return fail("Not enough memory");
    }
    // One header read, eight distributed sectors, and up to three header-directed
    // sectors (NDS ARM9, ARM7, banner). At most 9,728 bytes, even for a 512 MiB ROM.
    // Sort the offsets so the FAT driver can advance along the cluster chain.
#ifdef __arm__
    uint32_t started = tm_ms();
#endif
    uint32_t positions[11];
    unsigned count = 0;
    size_t header = st.st_size < 4096 ? (size_t)st.st_size : 4096;
    sp_done = 0;
    sp_total = header;
    bool ok = fread(buf, 1, header, f) == header;
    if (ok && st.st_size > 4096)
    {
        for (unsigned i = 1; i <= 8; i++)
        {
            uint32_t offset = ((uint64_t)(st.st_size - 512) * i) / 8;
            if (offset >= header)
                positions[count++] = offset;
        }
        const unsigned fields[] = {0x20, 0x30, 0x68};
        for (unsigned i = 0; i < 3; i++)
        {
            uint32_t offset = identity_le32(buf + fields[i]);
            if (offset >= header && offset <= (uint64_t)st.st_size - 512 && !(offset & 511))
                positions[count++] = offset;
        }
        for (unsigned i = 1; i < count; i++)
            for (unsigned j = i; j && positions[j] < positions[j - 1]; j--)
            {
                uint32_t tmp = positions[j];
                positions[j] = positions[j - 1];
                positions[j - 1] = tmp;
            }
        unsigned unique = 0;
        for (unsigned i = 0; i < count; i++)
            if (!i || positions[i] != positions[i - 1])
                positions[unique++] = positions[i];
        count = unique;
        sp_total += count * 512;
    }
    br_sha256_context sha;
    br_sha256_init(&sha);
    static const char domain[] = "OpenDSi ROM quick ID v1";
    br_sha256_update(&sha, domain, sizeof(domain) - 1);
    identity_u64(&sha, st.st_size);
    identity_u64(&sha, 0);
    identity_u64(&sha, header);
    if (ok)
    {
        br_sha256_update(&sha, buf, header);
        sp_done = header;
        ok = step(tick);
    }
    for (unsigned i = 0; ok && i < count; i++)
    {
        if (fseek(f, (long)positions[i], SEEK_SET) || fread(buf, 1, 512, f) != 512)
        {
            ok = false;
            break;
        }
        identity_u64(&sha, positions[i]);
        identity_u64(&sha, 512);
        br_sha256_update(&sha, buf, 512);
        sp_done += 512;
        ok = step(tick);
    }
    if (ferror(f) || sp_done != sp_total)
        ok = false;
    struct stat after;
    if (fstat(fileno(f), &after) || after.st_size != st.st_size || after.st_mtime != st.st_mtime)
        ok = false;
    fclose(f);
    free(buf);
    if (!ok)
        return sp_error[0] ? false : fail("ROM changed or samples could not be read");
    br_sha256_out(&sha, out);
    unsigned i = hash_next++ % 8;
    snprintf(hashes[i].path, SP_PATH, "%s", rom);
    memcpy(hashes[i].hash, out, 32);
    hashes[i].size = st.st_size;
    hashes[i].mtime = st.st_mtime;
#ifdef __arm__
    BOOTLOG("ROM_ID", "method=sample-v1 bytes=%lu file=%llu ms=%lu", (unsigned long)sp_done,
            (unsigned long long)st.st_size, (unsigned long)(tm_ms() - started));
#endif
    return true;
}
COLD bool sp_crc_file(const char *path, uint32_t *crc, uint32_t *bytes, bool *nonblank, bool (*tick)(void))
{
    *crc = *bytes = 0;
    *nonblank = false;
    FILE *f = fopen(path, "rb");
    if (!f)
        return fail("Save is missing");
    unsigned char *b = malloc(4096);
    if (!b)
    {
        fclose(f);
        return fail("Not enough memory");
    }
    bool nz = false, nf = false, ok = true;
    size_t n;
    while ((n = fread(b, 1, 4096, f)))
    {
        if (*bytes > 4 * 1024 * 1024 - n)
        {
            ok = false;
            break;
        }
        *bytes += n;
        *crc = crc_more(*crc, b, n);
        for (size_t i = 0; i < n; i++)
        {
            nz |= b[i] != 0;
            nf |= b[i] != 255;
        }
        if (!step(tick))
        {
            ok = false;
            break;
        }
    }
    if (ferror(f))
        ok = false;
    fclose(f);
    free(b);
    *nonblank = nz && nf;
    return ok || fail("Could not read save");
}
COLD bool sp_equal_files(const char *a, const char *b, bool (*tick)(void))
{
    FILE *x = fopen(a, "rb"), *y = fopen(b, "rb");
    if (!x || !y)
    {
        if (x)
            fclose(x);
        if (y)
            fclose(y);
        return false;
    }
    unsigned char *p = malloc(4096);
    if (!p)
    {
        fclose(x);
        fclose(y);
        return fail("Not enough memory");
    }
    unsigned char *q = p + 2048;
    bool same = true;
    for (;;)
    {
        size_t n = fread(p, 1, 2048, x), m = fread(q, 1, 2048, y);
        if (n != m || memcmp(p, q, n) || ferror(x) || ferror(y))
        {
            same = false;
            break;
        }
        if (!n)
            break;
        if (!step(tick))
        {
            same = false;
            break;
        }
    }
    fclose(x);
    fclose(y);
    free(p);
    return same;
}
COLD bool sp_import(const char *rom, const char *source, unsigned *id, bool (*tick)(void))
{
    char dest[SP_PATH], tmp[300];
    uint32_t crc, size;
    bool nonblank;
    if (!sp_crc_file(source, &crc, &size, &nonblank, tick) || !nonblank ||
        (size != 65536 && size != 131072 && size != 524288 && size != 1048576))
        return fail("Empty or unsupported save");
    if (!sp_next(rom, id, dest))
        return false;
    snprintf(tmp, sizeof(tmp), "%s.import-part", dest);
    FILE *in = fopen(source, "rb"), *out = fopen(tmp, "wb");
    if (!in || !out)
    {
        if (in)
            fclose(in);
        if (out)
            fclose(out);
        remove(tmp);
        return fail("Could not create profile copy");
    }
    unsigned char *buf = malloc(4096);
    if (!buf)
    {
        fclose(in);
        fclose(out);
        remove(tmp);
        return fail("Not enough memory");
    }
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, 4096, in)))
    {
        if (fwrite(buf, 1, n, out) != n || !step(tick))
        {
            ok = false;
            break;
        }
    }
    if (ferror(in))
        ok = false;
    fclose(in);
    free(buf);
    if (fflush(out) || fsync(fileno(out)))
        ok = false;
    if (fclose(out))
        ok = false;
    if (ok)
        ok = sp_equal_files(source, tmp, tick);
    if (ok)
        ok = access(dest, F_OK) != 0 && rename(tmp, dest) == 0;
    if (!ok)
    {
        remove(tmp);
        return fail("Could not import profile safely");
    }
    return true;
}
#define PENDING SP_DIR "/profile-switch.pending"
typedef struct
{
    uint32_t magic, crc;
    char from[SP_PATH], to[SP_PATH], save[SP_PATH];
    uint8_t hash[32];
    uint32_t bytes, save_crc;
    bool empty;
} switch_t;
COLD static bool valid_switch(const switch_t *j)
{
    return j->magic == 0x32575053u && j->crc == crc_more(0, (const char *)j + 8, sizeof(*j) - 8) &&
           memchr(j->from, 0, SP_PATH) && memchr(j->to, 0, SP_PATH) && memchr(j->save, 0, SP_PATH) &&
           j->from[0] == '/' && j->to[0] == '/' && j->save[0] == '/';
}
COLD bool sp_recover(sp_refs_fn refs)
{
    FILE *f = fopen(PENDING, "rb");
    if (!f)
        return errno == ENOENT || fail("Could not read profile recovery record");
    switch_t j;
    bool read = fread(&j, sizeof(j), 1, f) == 1;
    bool ok = read && valid_switch(&j);
    fclose(f);
    if (read && j.magic == 0x31575053u)
        return fail("Older profile switch pending; recovery required");
    if (!ok)
        return fail("Invalid profile recovery record; launch blocked");
    bool from = access(j.from, F_OK) == 0, to = access(j.to, F_OK) == 0;
    if (from == to)
        return fail("Profile switch paths are ambiguous; launch blocked");
    uint8_t hash[32];
    if (!sp_identity(from ? j.from : j.to, hash, NULL) || memcmp(hash, j.hash, 32))
        return fail("ROM identity differs; launch blocked");
    uint32_t crc, size;
    bool nonblank;
    if (!j.empty &&
        (!sp_crc_file(j.save, &crc, &size, &nonblank, NULL) || crc != j.save_crc || size != j.bytes))
        return fail("Selected save changed during recovery");
    if (j.empty && access(j.save, F_OK) == 0)
        return fail("A save appeared during profile recovery");
    if (from && rename(j.from, j.to))
        return fail("Could not activate profile");
    sp_forget_identity(j.from);
    sp_forget_identity(j.to);
    {
        struct stat st;
        if (!stat(j.to, &st))
        {
            unsigned k = hash_next++ % 8;
            snprintf(hashes[k].path, SP_PATH, "%s", j.to);
            memcpy(hashes[k].hash, j.hash, 32);
            hashes[k].size = st.st_size;
            hashes[k].mtime = st.st_mtime;
        }
    }
    if (refs && !refs(j.from, j.to, j.hash))
        return fail("ROM renamed; references need recovery before launch");
    if (remove(PENDING))
        return fail("Could not finish profile switch");
    return true;
}
COLD bool sp_activate(const char *rom, unsigned id, char out[SP_PATH], sp_refs_fn refs, bool (*tick)(void))
{
    char source[SP_PATH];
    if (strlen(rom) >= SP_PATH)
        return fail("ROM path is too long");
    strcpy(source, rom);
    rom = source;
    sp_error[0] = 0;
    if (!sp_recover(refs))
        return false;
    sp_family_t family;
    if (!sp_family(rom, &family) || !sp_rom_path(&family, id, out))
        return false;
    if (family.active == id)
        return true;
#ifdef __arm__
    if (!strcasecmp(family.ext, ".gba"))
    {
        extern bool gba_profile_recover(void);
        if (!gba_profile_recover())
            return fail("Recover the pending GBA save before switching");
    }
#endif
    if (!access(out, F_OK))
        return fail("Another ROM already uses that filename");
    switch_t j;
    memset(&j, 0, sizeof(j));
    j.magic = 0x32575053u;
    snprintf(j.from, SP_PATH, "%s", rom);
    snprintf(j.to, SP_PATH, "%s", out);
    if (!sp_save_path(&family, id, j.save) || !sp_identity(rom, j.hash, tick))
        return false;
    bool nonblank;
    if (access(j.save, F_OK))
    {
        if (id != 1)
            return fail("Selected save is missing");
        j.empty = true;
    }
    else if (!sp_crc_file(j.save, &j.save_crc, &j.bytes, &nonblank, tick) || !nonblank ||
             (j.bytes != 65536 && j.bytes != 131072 && j.bytes != 524288 && j.bytes != 1048576))
        return fail("Empty or unsupported save; activation blocked");
    j.crc = crc_more(0, (const char *)&j + 8, sizeof(j) - 8);
    FILE *f = fopen(PENDING ".tmp", "wb");
    if (!f)
        return fail("Could not create profile recovery record");
    bool ok = fwrite(&j, sizeof(j), 1, f) == 1;
    if (fflush(f) || fsync(fileno(f)))
        ok = false;
    if (fclose(f))
        ok = false;
    if (!ok || rename(PENDING ".tmp", PENDING))
    {
        remove(PENDING ".tmp");
        return fail("Could not commit profile recovery record");
    }
    return sp_recover(refs);
}
COLD bool sp_current_rom(const char *old, char out[SP_PATH])
{
    if (!access(old, F_OK))
    {
        snprintf(out, SP_PATH, "%s", old);
        return true;
    }
    sp_family_t f;
    if (!sp_family(old, &f))
        return false;
    char dir[SP_PATH];
    snprintf(dir, sizeof(dir), "%s", f.stem);
    char *s = strrchr(dir, '/');
    if (!s)
        return false;
    if (s == dir)
        s[1] = 0;
    else
        *s = 0;
    DIR *d = opendir(dir);
    if (!d)
        return false;
    bool found = false;
    const char *prefix = base(f.stem);
    size_t n = strlen(prefix);
    struct dirent *e;
    while ((e = readdir(d)))
    {
        if (strncasecmp(e->d_name, prefix, n))
            continue;
        const char *p = e->d_name + n;
        if (strcasecmp(p, f.ext))
        {
            if (*p++ != '.')
                continue;
            unsigned id;
            const char *end;
            if (!number(p, &end, &id) || id < 2 || strcasecmp(end, f.ext))
                continue;
        }
        if (found)
        {
            found = false;
            break;
        }
        if (snprintf(out, SP_PATH, "%s%s%s", dir, strcmp(dir, "/") ? "/" : "", e->d_name) >= SP_PATH)
            continue;
        found = true;
    }
    closedir(d);
    return found;
}
