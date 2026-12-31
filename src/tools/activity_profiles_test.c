#include "activity.h"
#include "activity_view.h"
#include "save_profiles.h"
#include <assert.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#define ROOT SP_TEST_ROOT
unsigned int tm_us(void){return 42;}
void tm_log(const char*p,const char*t,const char*f,...){(void)p;(void)t;(void)f;}
uint32_t file_sector0(FILE*f){(void)f;return 0;}
static char message[256];
static void set_msg(const char*s){(void)s;}
static void draw_top(void){}
#include "launch_identity_test.h"
static bool refs(const char*a,const char*b,const uint8_t*h){(void)b;return activity_link_rom(a,h);}
int main(void)
{
 char rom[]=ROOT "/White.nds",path[256];uint8_t hash[32];FILE*f=fopen(rom,"wb");assert(f);fputs("ROM",f);fclose(f);assert(sp_identity(rom,hash,NULL));
 f=fopen(ROOT "/White.2.sav","wb");assert(f);for(int i=0;i<524288;i++)fputc('W',f);fclose(f);
 activity_record_t r={.magic=ACTIVITY_MAGIC,.id=1,.started=1798502400,.seconds=120,.kind=ACT_NDS,.state=ACT_MEASURED,.seconds_check=~120u};strcpy(r.path,rom);strcpy(r.title,"White");
 f=fopen(ACTIVITY_LOG,"wb");assert(f);assert(fwrite(&r,sizeof(r),1,f)==1);r.id=2;r.seconds=60;r.seconds_check=~60u;strcpy(r.path,ROOT "/White.3.nds");memcpy(r.reserved,"RID1",4);memset(r.reserved+4,0x42,32);assert(fwrite(&r,sizeof(r),1,f)==1);fclose(f);assert(activity_link_rom(rom,hash));
 assert(sp_activate(rom,2,path,refs,NULL));
 sp_forget_identity(path);assert(prepare_launch_identity(path));
 assert(activity_begin(ACT_NDS,path,"White"));activity_finish(180);
 activity_view_t view={0};activity_view_load(&view,0);assert(view.count==1&&view.total==360&&view.games[0].plays==3&&strstr(view.games[0].key,"romq1:"));activity_view_free(&view);
 // Idempotent recovery, and all history remains readable if power was cut during replacement.
 assert(!rename(ACTIVITY_LOG,ACTIVITY_LOG ".profile-old"));assert(activity_link_rom(rom,hash));assert(!access(ACTIVITY_LOG,F_OK));
 assert(sp_activate(path,1,path,refs,NULL));activity_view_load(&view,0);assert(view.count==1&&view.games[0].plays==3&&view.total==360);
 assert(activity_remove_game(ACT_NDS,view.games[0].key));activity_view_free(&view);activity_view_load(&view,0);assert(view.count==0);activity_view_free(&view);
 puts("PASS: legacy Activity Log upgrade, one identity across profile switches, total time preserved, interrupted replacement recovery, hash-based history removal");
}
