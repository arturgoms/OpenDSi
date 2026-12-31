#include "pkvault.h"
#include <assert.h>
#include <stdio.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <unistd.h>
#include <string.h>
#include <stdlib.h>
#undef fopen
#undef opendir
#undef socket
#undef access
#undef rename
#undef mkdir
extern FILE*fopen(const char*,const char*);
extern DIR*opendir(const char*);
extern int socket(int,int,int);
extern int access(const char*,int);
extern int rename(const char*,const char*);
extern int mkdir(const char*,mode_t);
static int io,callbacks,cart_reads,reference_updates;
FILE*gate_fopen(const char*a,const char*b){io++;return fopen(a,b);}
DIR*gate_opendir(const char*a){io++;return opendir(a);}
int gate_socket(int a,int b,int c){io++;return socket(a,b,c);}
int gate_access(const char*a,int b){io++;return access(a,b);}
int gate_rename(const char*a,const char*b){io++;return rename(a,b);}
int gate_mkdir(const char*a,mode_t b){io++;return mkdir(a,b);}
static bool tick(void){callbacks++;return true;}
bool slot1_backup_heartgold(const char*a,char*b,unsigned c,char*d,unsigned e,bool(*f)(unsigned,unsigned))
{(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;cart_reads++;return false;}
static bool refs(const char*a,const char*b,const uint8_t*h){(void)a;(void)b;(void)h;reference_updates++;return true;}
#define ROOT PKV_TEST_ROOT
#define BLOCKED(call) do{pkv_error[0]=0;assert(!(call));assert(strstr(pkv_error,"disabled"));assert(io==0&&callbacks==0&&cart_reads==0&&reference_updates==0);}while(0)
int main(void)
{
 snprintf(pkv_url,sizeof(pkv_url),"http://127.0.0.1:1");pkv_enabled=true;
 assert(pkv_catalog_open(tick)&&pkv_count==1&&pkv_profiles_open(0,tick));
 assert(io>0&&callbacks>0&&pkv_profiles[0].file.exists);
 pkv_remotes=calloc(1,sizeof(*pkv_remotes));assert(pkv_remotes);pkv_remote_count=1;
 pkv_remotes[0]=(pkv_remote_t){.id=20,.generation=5,.version=20,.active=true,.hashed=true,.crc=pkv_profiles[0].crc,.size=pkv_profiles[0].file.bytes};
 pkv_games[0].checked=true;pkv_games[0].state=PKV_SYNCED;pkv_games[0].remote_known=true;
 pkv_game_t old=pkv_games[0];pkv_profile_t profiles[2];assert(pkv_profile_count==2);memcpy(profiles,pkv_profiles,sizeof(profiles));
 pkv_enabled=false;io=callbacks=cart_reads=reference_updates=0;pkv_done=91;unsigned selected=123;char backup[256]="KEEP";
 BLOCKED(pkv_catalog_open(tick));BLOCKED(pkv_scan(tick));BLOCKED(pkv_check_local(tick));BLOCKED(pkv_refresh(tick));
 BLOCKED(pkv_slot1_set("IPKE"));BLOCKED(pkv_slot1_filename("HeartGold",backup,sizeof(backup)));
 BLOCKED(pkv_slot1_upload("IPKE","HeartGold",true,tick));
 BLOCKED(pkv_transfer(0,false,tick));BLOCKED(pkv_transfer(0,true,tick));
 BLOCKED(pkv_download_remote(0,0,tick));BLOCKED(pkv_upload_local(0,tick));
 BLOCKED(pkv_profiles_open(0,tick));BLOCKED(pkv_profile_download(0,0,&selected,tick));BLOCKED(pkv_profile_upload(0,0,tick));
 BLOCKED(pkv_profile_activate(0,0,refs,tick));BLOCKED(pkv_profile_import(0,0,&selected,tick));BLOCKED(pkv_profile_delete(0,0,backup));
 assert(pkv_rom_relocated(ROOT "/roms/nds/White.nds",ROOT "/roms/nds/White.2.nds"));
 pkv_local_check();assert(pkv_state(old.rom)==-1&&!pkv_remote_compatible(0,0)&&pkv_profile_for_remote(0,0)==-1);
 assert(pkv_url_valid(pkv_url)); // Settings validation remains available without network IO.
 assert(io==0&&callbacks==0&&cart_reads==0&&reference_updates==0&&selected==123&&!strcmp(backup,"KEEP")&&pkv_done==91);
 assert(pkv_count==1&&pkv_profile_count==2&&!memcmp(&old,pkv_games,sizeof(old))&&!memcmp(profiles,pkv_profiles,sizeof(profiles)));
 // ROM identification is an independent launcher feature, explicitly retained while disabled.
 uint8_t hash[32];assert(sp_identity(old.rom,hash,NULL)&&sp_done<=9728);
 // Simulate a generic local rename/recovery while PKVault is off. Its advisory
 // discovery cache remains untouched, then resolves the new path only when enabled.
 assert(!rename(old.rom,ROOT "/roms/nds/White.2.nds"));io=0;
 assert(pkv_rom_relocated(old.rom,ROOT "/roms/nds/White.2.nds")&&io==0&&!strcmp(pkv_games[0].rom,old.rom));
 pkv_forget();assert(!pkv_games&&!pkv_profiles&&!pkv_remotes&&pkv_count==0&&io==0);
 pkv_enabled=true;assert(pkv_catalog_open(tick)&&pkv_count==1&&!strcmp(pkv_games[0].rom,ROOT "/roms/nds/White.2.nds")&&pkv_games[0].version==20);
 assert(pkv_profiles_open(0,tick)&&io>0&&pkv_profile_count==2&&pkv_profiles[1].file.in_use);pkv_forget();
 puts("PASS: disabled PKVault APIs perform zero file opens/directory scans/renames/mkdir/access checks/network socket operations/cart reads/callbacks; no state or output mutation; generic ROM ID remains available; cleanup and re-enable resolve stale hints");
}
