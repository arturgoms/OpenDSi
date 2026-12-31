#include "pkvault.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#undef rename
extern int rename(const char *,const char *);
int pkv_test_rename(const char *a,const char *b) { if(!access(b,F_OK)){errno=EEXIST;return -1;}return rename(a,b); }
#define ROOT PKV_TEST_ROOT
bool slot1_backup_heartgold(const char*a,char*b,unsigned c,char*d,unsigned e,bool(*f)(unsigned,unsigned))
{ (void)a;(void)b;(void)c;(void)d;(void)e;(void)f; return false; }
static void mode(const char*s){FILE*f=fopen(ROOT "/mode","w");assert(f);fputs(s,f);fclose(f);}
static void save(unsigned c){FILE*f=fopen(ROOT "/roms/nds/Pokemon White Version.sav","wb");assert(f);for(int i=0;i<524288;i++)fputc(c,f);fclose(f);}
static unsigned first(const char*p){FILE*f=fopen(p,"rb");assert(f);int v=fgetc(f);fclose(f);return v;}
static int requests(void){FILE*f=fopen(ROOT "/requests","r");if(!f)return 0;int n=0,c;while((c=fgetc(f))!=EOF)if(c=='\n')n++;fclose(f);return n;}
static int remote(uint32_t id,bool active){for(int i=0;i<pkv_remote_count;i++)if(pkv_remotes[i].id==id && pkv_remotes[i].active==active)return i;return -1;}
int main(int argc,char**argv)
{
 assert(argc==2);snprintf(pkv_url,sizeof(pkv_url),"http://127.0.0.1:%s",argv[1]);pkv_enabled=true;
 assert(pkv_catalog_open(NULL) && pkv_count==1 && pkv_games[0].version==20);
 assert(pkv_scan(NULL)); // refreshing an existing FAT cache must replace it safely
 assert(pkv_refresh(NULL) && pkv_games[0].cloud && pkv_games[0].cloud_id==20);
 assert(!strcmp(pkv_games[0].cloud_name,"Pokemon White.sav"));
 assert(pkv_remote_count==4 && pkv_catalog_known); // White parent + duplicate, Black and White2
 int r=remote(20,true),duplicate=remote(20,false),black=remote(21,true),white2=remote(22,true);
 assert(r>=0 && duplicate>=0 && black>=0 && white2>=0);
 assert(pkv_remote_compatible(0,r) && pkv_remote_compatible(0,duplicate));
 assert(!pkv_remote_compatible(0,black) && !pkv_remote_compatible(0,white2));
 int n=requests();
 assert(!pkv_download_remote(0,duplicate,NULL) && !pkv_download_remote(0,black,NULL) && !pkv_download_remote(0,white2,NULL));
 assert(requests()==n);
 assert(pkv_download_remote(0,r,NULL));
 assert(first(ROOT "/roms/nds/Pokemon White Version.sav")=='W');
 assert(first(ROOT "/roms/nds/Pokemon White Version.sav.pkv-0.bak")=='L');
 assert(access(ROOT "/roms/nds/Pokemon White.sav",F_OK)!=0); // only target ROM's .sav name is installed
 assert(pkv_games[0].state==PKV_SYNCED);
 n=requests();
 assert(!rename(ROOT "/pkvault-local.v1",ROOT "/pkvault-local.v1.old"));
 assert(!rename(ROOT "/pkvault-remote.v1",ROOT "/pkvault-remote.v1.old"));
 assert(!rename(ROOT "/pkvault-catalog.v1",ROOT "/pkvault-catalog.v1.old"));
 pkv_forget();assert(pkv_catalog_open(NULL) && pkv_catalog_known && pkv_remote_count==4); // interrupted FAT cache replacement recovers .old

 assert(pkv_check_local(NULL) && pkv_games[0].state==PKV_SYNCED && requests()==n);
 r=remote(20,true);mode("changed");
 assert(!pkv_download_remote(0,r,NULL) && strstr(pkv_error,"changed"));
 assert(first(ROOT "/roms/nds/Pokemon White Version.sav")=='W');
 mode("ambiguous");pkv_games[0].cloud_id=0;
 assert(pkv_refresh(NULL) && pkv_games[0].state==PKV_AMBIGUOUS);
 r=remote(20,true);assert(pkv_download_remote(0,r,NULL)); // explicit choice resolves ambiguity
 pkv_forget();assert(pkv_catalog_open(NULL));assert(pkv_refresh(NULL));
 assert(pkv_games[0].cloud_id==20 && pkv_games[0].state==PKV_SYNCED); // chosen association persists
 int old_count=pkv_remote_count;mode("badjson");
 assert(!pkv_refresh(NULL) && pkv_remote_count==old_count && pkv_games[0].state==PKV_SYNCED);
 mode("keepactive");save('L');
 assert(pkv_upload_local(0,NULL));
 assert(pkv_games[0].state==PKV_DIFFERENT && !strcmp(pkv_games[0].cloud_name,"Pokemon White.sav"));
 assert(first(ROOT "/roms/nds/Pokemon White Version.sav")=='L');
 assert(remote(20,false)>=0); // server keeps uploaded file as a duplicate; active data isn't assumed equal
 mode("postswitch");assert(pkv_upload_local(0,NULL));
 assert(pkv_games[0].state==PKV_SYNCED);
 assert(!strcmp(pkv_games[0].cloud_name,"Pokemon White Version.sav"));
 mode("postunavailable");assert(pkv_upload_local(0,NULL));
 assert(!pkv_games[0].checked && pkv_games[0].state==PKV_UNKNOWN); // successful upload, status requires manual Refresh
 mode("keepactive");save(255);n=requests();assert(!pkv_upload_local(0,NULL) && requests()==n);
 save(0);assert(!pkv_upload_local(0,NULL) && requests()==n);
 puts("PASS: version matching without renames, White/Black/White2 isolation, inactive duplicate blocking, target naming, backup, persistent explicit association, offline reopen, changed remote refusal, failed refresh preservation, server-selected active copy after upload, unknown status on follow-up failure, blank-upload blocking");
 pkv_forget();return 0;
}
