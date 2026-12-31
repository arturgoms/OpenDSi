#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#define SP_PATH 256
#define SP_MAX 512
// File names are the source of profile membership; ROM bytes are the source of game identity.
typedef struct
{
    char stem[SP_PATH], ext[5];
    unsigned active;
} sp_family_t;
typedef struct
{
    char path[SP_PATH];
    unsigned id;
    uint32_t bytes;
    bool in_use, legacy, exists;
} sp_save_t;
extern char sp_error[128];
extern uint64_t sp_done, sp_total;
bool sp_family(const char *rom, sp_family_t *family);
bool sp_save_path(const sp_family_t *family, unsigned id, char out[SP_PATH]);
bool sp_rom_path(const sp_family_t *family, unsigned id, char out[SP_PATH]);
bool sp_list(const char *rom, sp_save_t **saves, int *count);
bool sp_next(const char *rom, unsigned *id, char out[SP_PATH]);
// Sampled fingerprint: header + size + bounded samples (at most 9,728 bytes).
// Stable across renames; not proof that all ROM bytes are equal.
bool sp_identity(const char *rom, uint8_t hash[32], bool (*tick)(void));
bool sp_cached_identity(const char *rom, uint8_t hash[32]);
void sp_forget_identity(const char *rom);
void sp_hex(const uint8_t hash[32], char out[65]);
bool sp_crc_file(const char *path, uint32_t *crc, uint32_t *bytes, bool *nonblank, bool (*tick)(void));
bool sp_equal_files(const char *a, const char *b, bool (*tick)(void));
bool sp_import(const char *rom, const char *source, unsigned *id, bool (*tick)(void));
// Metadata hooks are idempotent. They migrate existing favorites/history, not a game-ID registry.
typedef bool (*sp_refs_fn)(const char *old_path, const char *new_path, const uint8_t hash[32]);
bool sp_activate(const char *rom, unsigned id, char out[SP_PATH], sp_refs_fn refs, bool (*tick)(void));
bool sp_recover(sp_refs_fn refs);
bool sp_current_rom(const char *old_path, char out[SP_PATH]);
FILE *sp_open_read(const char *path);
bool sp_replace(const char *temporary, const char *path);
