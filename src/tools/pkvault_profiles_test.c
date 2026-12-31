#include "pkvault.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#undef rename
extern int rename(const char*,const char*);
int pkv_test_rename(const char*a,const char*b){if(!access(b,F_OK)){errno=EEXIST;return -1;}return rename(a,b);}
#define ROOT PKV_TEST_ROOT
bool slot1_backup_heartgold(const char*a,char*b,unsigned c,char*d,unsigned e,bool(*f)(unsigned,unsigned))
{(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;return false;}
static bool refs(const char*a,const char*b,const uint8_t*h){(void)h;return pkv_rom_relocated(a,b);}
static int game(const char*name){for(int i=0;i<pkv_count;i++)if(strstr(pkv_games[i].rom,name))return i;return -1;}
static int profile(unsigned id){for(int i=0;i<pkv_profile_count;i++)if(pkv_profiles[i].file.id==id&&!pkv_profiles[i].file.legacy)return i;return -1;}
static int active_profiles(void){int n=0;for(int i=0;i<pkv_profile_count;i++)n+=pkv_profiles[i].file.in_use;return n;}
static int remote(bool active){for(int i=0;i<pkv_remote_count;i++)if(pkv_remotes[i].id==20&&pkv_remotes[i].active==active)return i;return -1;}
static void put(const char*p,int c){FILE*f=fopen(p,"wb");assert(f);for(int i=0;i<524288;i++)fputc(c,f);assert(!fclose(f));}
static int first(const char*p){FILE*f=fopen(p,"rb");assert(f);int c=fgetc(f);fclose(f);return c;}
static bool cancel(void){return false;}
int main(int argc,char**argv)
{
 assert(argc==2);snprintf(pkv_url,sizeof(pkv_url),"http://127.0.0.1:%s",argv[1]);pkv_enabled=true;
 assert(pkv_catalog_open(NULL)&&pkv_count==2);assert(pkv_refresh(NULL));int g=game("Pokemon White");assert(g>=0);for(int i=0;i<pkv_remote_count;i++)if(pkv_remotes[i].id==99)assert(!pkv_remote_compatible(g,i));
 assert(pkv_profiles_open(g,NULL)&&pkv_profile_count==1);assert(pkv_profiles[0].file.in_use&&pkv_profiles[0].state==PKV_LOCAL_ONLY&&active_profiles()==1);
 uint8_t hash[32];memcpy(hash,pkv_rom_hash,32);unsigned id=0;
 assert(!pkv_profile_download(g,remote(false),&id,NULL));
 assert(pkv_profile_download(g,remote(true),&id,NULL)&&id==2);
 assert(active_profiles()==1&&pkv_profile_count==2&&pkv_profile_for_remote(g,remote(true))==profile(2)&&pkv_profiles[profile(2)].state==PKV_SYNCED);
 assert(first(ROOT "/roms/nds/Pokemon White Version.sav")=='L');assert(first(ROOT "/roms/nds/Pokemon White Version.2.sav")=='W');
 assert(!strcmp(pkv_games[g].rom,ROOT "/roms/nds/Pokemon White Version.nds"));
 assert(pkv_profiles_open(g,NULL)&&pkv_profile_count==2);assert(pkv_profiles[profile(1)].file.in_use);assert(!pkv_profiles[profile(2)].file.in_use&&pkv_profiles[profile(2)].state==PKV_SYNCED);
 // A repeated download reuses identical bytes without changing the active profile.
 assert(pkv_profile_download(g,remote(true),&id,NULL)&&id==2);assert(access(ROOT "/roms/nds/Pokemon White Version.3.sav",F_OK)!=0);
 assert(pkv_profile_activate(g,profile(2),refs,NULL));assert(!strcmp(pkv_games[g].rom,ROOT "/roms/nds/Pokemon White Version.2.nds"));assert(pkv_games[g].state==PKV_SYNCED);
 assert(active_profiles()==1);assert(!memcmp(hash,pkv_rom_hash,32));assert(first(ROOT "/roms/nds/Pokemon White Version.sav")=='L');
 pkv_forget();assert(pkv_catalog_open(NULL));g=game("Pokemon White");assert(g>=0&&!access(pkv_games[g].rom,F_OK));
 assert(pkv_profiles_open(g,NULL)&&pkv_profile_count==2&&pkv_profiles[profile(2)].file.in_use&&pkv_profiles[profile(2)].state==PKV_SYNCED);
 // Progress updates the selected save in place. Cloud comparison changes independently of activation.
 put(ROOT "/roms/nds/Pokemon White Version.2.sav",'P');assert(pkv_profiles_open(g,NULL));assert(pkv_profiles[profile(2)].state==PKV_DIFFERENT&&pkv_profiles[profile(2)].file.in_use);
 assert(!pkv_profile_upload(g,profile(1),NULL));FILE*allow=fopen(ROOT "/allow-upload","w");assert(allow);fclose(allow);
 assert(pkv_profile_upload(g,profile(1),NULL));assert(pkv_profiles[profile(1)].state==PKV_DIFFERENT);assert(!strcmp(pkv_games[g].rom,ROOT "/roms/nds/Pokemon White Version.2.nds"));
 assert(pkv_profiles_open(g,NULL));assert(pkv_profiles[profile(1)].state==PKV_DIFFERENT&&!pkv_profiles[profile(1)].file.in_use);
 assert(pkv_profile_download(g,remote(true),&id,NULL)&&id==3);assert(pkv_profile_count==3&&pkv_profile_for_remote(g,remote(true))==profile(3));
 assert(pkv_profile_activate(g,profile(3),refs,NULL)&&pkv_profiles[profile(3)].file.in_use&&active_profiles()==1);assert(first(ROOT "/roms/nds/Pokemon White Version.2.sav")=='P');
 assert(!pkv_profile_activate(g,profile(1),refs,cancel));
 FILE*broken=fopen(ROOT "/pkvault-local.v1","wb");assert(broken);fputs("broken cache",broken);fclose(broken);
 assert(pkv_profile_activate(g,profile(1),refs,NULL));assert(access(ROOT "/profile-switch.pending",F_OK)!=0);
 assert(first(ROOT "/roms/nds/Pokemon White Version.sav")=='L');assert(first(ROOT "/roms/nds/Pokemon White Version.2.sav")=='P');
 int v=game("Volt White");assert(v>=0&&pkv_profiles_open(v,NULL)&&pkv_profile_count==1&&memcmp(hash,pkv_rom_hash,32));
 assert(strstr(pkv_profiles[0].file.path,"Volt White.sav"));
 // Losing every PKVault cache never loses profiles, game identity or the currently selected ROM.
 pkv_forget();unlink(ROOT "/pkvault-local.v1");unlink(ROOT "/pkvault-remote.v1");unlink(ROOT "/pkvault-catalog.v1");assert(pkv_scan(NULL));g=game("Pokemon White");assert(pkv_profiles_open(g,NULL)&&pkv_profile_count==3&&!memcmp(hash,pkv_rom_hash,32));
 assert(pkv_profiles[profile(1)].file.in_use&&pkv_profiles[profile(2)].state==PKV_LOCAL_ONLY);
 assert(pkv_refresh(NULL)&&pkv_profiles_open(g,NULL)&&pkv_profiles[profile(3)].state==PKV_SYNCED);
 put(ROOT "/roms/nds/Pokemon White Version.3.sav",'Q');assert(pkv_profiles_open(g,NULL)&&pkv_profiles[profile(3)].state==PKV_DIFFERENT);
 char backup[256];int before=pkv_profile_count;
 pkv_profiles[profile(1)].file.in_use=false;
 assert(!pkv_profile_delete(g,profile(1),backup)&&pkv_profile_count==before&&first(ROOT "/roms/nds/Pokemon White Version.sav")=='L');pkv_profiles[profile(1)].file.in_use=true;
 FILE*blocked=fopen(ROOT "/backups","wb");assert(blocked);fputs("blocked",blocked);fclose(blocked);
 assert(!pkv_profile_delete(g,profile(3),backup)&&pkv_profile_count==before&&first(ROOT "/roms/nds/Pokemon White Version.3.sav")=='Q');assert(!unlink(ROOT "/backups"));
 assert(pkv_profile_delete(g,profile(3),backup)&&first(backup)=='Q'&&profile(3)<0&&pkv_profile_count==before-1);
 assert(access(ROOT "/roms/nds/Pokemon White Version.3.sav",F_OK)!=0&&pkv_profiles[profile(1)].file.in_use);
 pkv_profiles_close();assert(!pkv_profiles&&pkv_profile_count==0);assert(pkv_profiles_open(g,NULL)&&pkv_profile_count==2&&profile(3)<0);
 assert(pkv_profile_activate(g,profile(2),refs,NULL));
 assert(pkv_profile_delete(g,profile(1),backup)&&first(backup)=='L'&&!pkv_profiles[profile(1)].file.exists&&pkv_profiles[profile(1)].state==PKV_EMPTY);
 assert(pkv_profile_activate(g,profile(1),refs,NULL));
 put(ROOT "/roms/nds/Pokemon White Version.sav.pkv-0.bak",'X');assert(pkv_profiles_open(g,NULL));int legacy=-1;for(int i=0;i<pkv_profile_count;i++)if(pkv_profiles[i].file.legacy)legacy=i;assert(legacy>=0);
 assert(pkv_profile_import(g,legacy,&id,NULL)&&id==3&&pkv_profiles[profile(3)].file.exists&&pkv_profiles[profile(3)].state==PKV_LOCAL_ONLY);
 legacy=-1;for(int i=0;i<pkv_profile_count;i++)if(pkv_profiles[i].file.legacy)legacy=i;assert(pkv_profile_delete(g,legacy,backup)&&first(backup)=='X');
 assert(pkv_profiles_open(g,NULL)&&pkv_profiles[profile(3)].state==PKV_LOCAL_ONLY);pkv_forget();
 puts("PASS: inactive downloads, two independent states, byte deduplication, per-ROM isolation, A-B-A progress, persistent profile association, upload without activation, immediate in-session downloads/imports/statuses, remote-to-local matching, deletion with backups, active-save protection, session close/reopen, cancellation, disposable-cache recovery");
}
