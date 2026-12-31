#include "save_profiles.h"
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#define ROOT SP_TEST_ROOT
static bool ref_fail;
static int ref_calls;
static bool refs(const char*a,const char*b,const uint8_t h[32]){(void)a;(void)b;(void)h;ref_calls++;return !ref_fail;}
static bool cancel(void){return false;}
static void bytes(const char *path,unsigned char c,size_t n){FILE*f=fopen(path,"wb");assert(f);while(n--)fputc(c,f);fclose(f);}
int main(void){char a[256]=ROOT "/White.nds",b[256],c[256];uint8_t h[32],h2[32];char hex[65];
 bytes(a,'a',3);assert(sp_identity(a,h,NULL));sp_hex(h,hex);assert(!strcmp(hex,"4a08f8b663820afb1952ea31f4fd4332d4a1378cf299ae53f3e0cd46a9bde683"));
 bytes(ROOT "/White.sav",'A',524288);bytes(ROOT "/White.2.sav",'B',524288);bytes(ROOT "/Volt White.nds",'z',3);bytes(ROOT "/Volt White.sav",'V',524288);
 sp_save_t *v=NULL;int n;assert(sp_list(a,&v,&n)&&n==2&&v[0].id==1&&v[0].in_use&&v[1].id==2);free(v);
 assert(sp_activate(a,2,b,refs,NULL));assert(!strcmp(b,ROOT "/White.2.nds")&&access(a,F_OK)!=0&&access(b,F_OK)==0);assert(sp_identity(b,h2,NULL)&&!memcmp(h,h2,32));assert(sp_identity(ROOT "/Volt White.nds",h2,NULL)&&memcmp(h,h2,32));
 assert(sp_list(b,&v,&n)&&n==2&&!v[0].in_use&&v[1].in_use);free(v);
 assert(sp_current_rom(a,c)&&!strcmp(c,b));
 bytes(ROOT "/White.2.sav",'P',524288);assert(sp_activate(b,1,c,refs,NULL));assert(!strcmp(c,a));FILE*f=fopen(ROOT "/White.2.sav","rb");assert(fgetc(f)=='P');fclose(f);assert(sp_current_rom(b,c)&&!strcmp(c,a));
 unsigned id;assert(sp_next(a,&id,c)&&id==3);assert(sp_import(a,ROOT "/White.2.sav",&id,NULL)&&id==3);assert(sp_equal_files(ROOT "/White.3.sav",ROOT "/White.2.sav",NULL));
 bytes(ROOT "/White.4.nds",'x',3);bytes(ROOT "/White.4.sav",'C',524288);assert(!sp_activate(a,4,c,refs,NULL));assert(!sp_activate(a,2,c,refs,cancel));
 sp_forget_identity(a);assert(!sp_identity(a,h2,cancel));assert(access(a,F_OK)==0);
 ref_fail=true;assert(!sp_activate(a,2,b,refs,NULL));assert(access(ROOT "/profile-switch.pending",F_OK)==0);assert(access(b,F_OK)==0);ref_fail=false;
 f=fopen(ROOT "/profile-switch.pending","r+b");assert(f);uint32_t old_magic=0x31575053u,new_magic=0x32575053u;assert(fwrite(&old_magic,4,1,f)==1);fclose(f);
 assert(!sp_recover(refs)&&strstr(sp_error,"Older profile switch"));
 f=fopen(ROOT "/profile-switch.pending","r+b");assert(f);assert(fwrite(&new_magic,4,1,f)==1);fclose(f);assert(sp_recover(refs));assert(access(ROOT "/profile-switch.pending",F_OK)!=0);
 assert(sp_activate(b,1,c,refs,NULL));bytes(ROOT "/White.sav.pkv-0.bak",'D',524288);assert(sp_list(a,&v,&n));bool found=false;for(int i=0;i<n;i++)if(v[i].legacy)found=true;assert(found);free(v);
 bytes(ROOT "/White.5.sav",255,524288);assert(!sp_activate(a,5,c,refs,NULL));
 // A 256 MiB ROM must never cause a full scan. Test header-directed reads,
 // distributed samples, file size, and stable identity after an uncached rename.
 const char *large=ROOT "/Large.nds";f=fopen(large,"wb");assert(f);assert(!ftruncate(fileno(f),256*1024*1024));
 unsigned char header[4096]={0};header[0x20+1]=0x80;header[0x30+2]=1;header[0x68+1]=0x80;header[0x68+2]=1;
 assert(fwrite(header,1,sizeof(header),f)==sizeof(header));assert(!fclose(f));
 assert(sp_identity(large,h,NULL)&&sp_done==9728&&sp_total==9728);
 assert(!rename(large,ROOT "/Renamed.nds"));assert(sp_identity(ROOT "/Renamed.nds",h2,NULL)&&!memcmp(h,h2,32)&&sp_done<=9728);
 f=fopen(ROOT "/Renamed.nds","r+b");assert(f);assert(!fseek(f,32768,SEEK_SET));assert(fputc(1,f)==1);assert(!fclose(f));sp_forget_identity(ROOT "/Renamed.nds");
 assert(sp_identity(ROOT "/Renamed.nds",h2,NULL)&&memcmp(h,h2,32)&&sp_done<=9728);memcpy(h,h2,32);
 f=fopen(ROOT "/Renamed.nds","r+b");assert(f);assert(!ftruncate(fileno(f),256*1024*1024+512));assert(!fclose(f));sp_forget_identity(ROOT "/Renamed.nds");
 assert(sp_identity(ROOT "/Renamed.nds",h2,NULL)&&memcmp(h,h2,32)&&sp_done<=9728);
 sp_forget_identity(ROOT "/Renamed.nds");assert(!sp_identity(ROOT "/Renamed.nds",h2,cancel)&&sp_done<=4096);
 puts("PASS: bounded sampled ROM ID, hash stable across renames, different ROM separation, per-ROM save families, A-B-A progress, collision/cancellation safety, interrupted switch recovery, backup discovery, blank activation blocked");
}
