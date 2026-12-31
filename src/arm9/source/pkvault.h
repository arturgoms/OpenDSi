#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "save_profiles.h"
#define PKV_MAX 160
#define PKV_URL_N 192
// Unknown is distinct from out of sync: the server must have been checked.
enum
{
    PKV_UNKNOWN,
    PKV_SYNCED,
    PKV_DIFFERENT,
    PKV_LOCAL_ONLY,
    PKV_CLOUD_ONLY,
    PKV_EMPTY,
    PKV_AMBIGUOUS
};
typedef struct
{
    char rom[256], save[256], cloud_name[256];
    uint32_t cloud_id, local_crc, cloud_crc, local_size, cloud_size;
    long local_mtime;
    int generation, version, state;
    bool local, cloud, checked, remote_known, slot1, nonblank;
    char slot_code[5];
} pkv_game_t;
typedef struct
{
    char path[256], trainer[48], modified[48];
    uint32_t id, tid, seconds;
    int generation, version;
    bool active;
    uint32_t crc,size;
    bool hashed;
} pkv_remote_t;
typedef struct {
    sp_save_t file;
    uint32_t crc,remote_id;
    bool nonblank,checked;
    int state;
} pkv_profile_t;
extern pkv_profile_t *pkv_profiles;
extern int pkv_profile_count;
extern uint8_t pkv_rom_hash[32];
bool pkv_profiles_open(int game,bool (*tick)(void));
void pkv_profiles_close(void);
int pkv_profile_for_remote(int game,int remote);
bool pkv_profile_delete(int game,int profile,char backup[256]);
bool pkv_profile_download(int game,int remote,unsigned *profile,bool (*tick)(void));
bool pkv_profile_upload(int game,int profile,bool (*tick)(void));
bool pkv_profile_activate(int game,int profile,sp_refs_fn refs,bool (*tick)(void));
bool pkv_profile_import(int game,int profile,unsigned *created,bool (*tick)(void));
extern pkv_remote_t *pkv_remotes;
extern int pkv_remote_count;
extern bool pkv_catalog_known;
extern bool pkv_enabled;
extern char pkv_url[PKV_URL_N], pkv_error[96];
extern pkv_game_t *pkv_games;
extern int pkv_count;
extern uint32_t pkv_done;
extern volatile unsigned pkv_check_progress;
extern bool pkv_remote_cached;
void pkv_config_load(void);
bool pkv_config_save(void);
bool pkv_url_valid(const char *url);
bool pkv_rom_relocated(const char *old_path,const char *new_path);
bool pkv_slot1_set(const char *code);
bool pkv_catalog_open(bool (*tick)(void));
bool pkv_scan(bool (*tick)(void));
bool pkv_refresh(bool (*tick)(void));
bool pkv_check_local(bool (*tick)(void));
bool pkv_slot1_filename(const char *title, char *out, unsigned n);
bool pkv_slot1_upload(const char *code, const char *title, bool overwrite, bool (*tick)(void));
bool pkv_remote_compatible(int game, int remote);
bool pkv_download_remote(int game, int remote, bool (*tick)(void));
bool pkv_upload_local(int game, bool (*tick)(void));
bool pkv_transfer(int index, bool upload, bool (*tick)(void));
void pkv_local_check(void);
int pkv_state(const char *rom);
const char *pkv_state_name(int state);
void pkv_forget(void);
