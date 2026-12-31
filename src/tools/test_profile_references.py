"""Exercise the actual UI reference persistence helpers without the DS renderer."""
from pathlib import Path
import tempfile,subprocess,os,re
src=Path(__file__).resolve().parents[1]/'arm9/source'
third=Path(__file__).resolve().parents[2]/'third_party/bearssl/inc'
ui=(src/'ui.c').read_text();upload=(src/'ui_upload.h').read_text()
def function(source,signature):
 pattern=r'\s+'.join(re.escape(part) for part in signature.split())
 match=re.search(pattern,source);assert match,signature
 start=match.start();body=source.index('{',start);depth=1;end=body+1
 while depth:
  depth+=(source[end]=='{')-(source[end]=='}');end+=1
 return source[start:end]
functions='\n'.join(function(ui,s) for s in ['static bool ref_line(', 'static void lists_load(', 'static bool list_save(', 'bool ui_profile_references(', 'static const char *base(', 'static int name_cmp(', 'static void fav_sort(', 'void ui_note_played('])+function(upload,'void up_moved(')
with tempfile.TemporaryDirectory(prefix='profile-refs-') as d:
 root=Path(d);c=root/'test.c';exe=root/'test'
 c.write_text(r'''
#include "save_profiles.h"
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <assert.h>
#include <unistd.h>
#include <stdlib.h>
#define LMAX 16
#define FAV_FILE ROOT "/favorites.txt"
#define REC_FILE ROOT "/recent.txt"
static char favs[LMAX][256],recs[3][256],fav_hash[LMAX][65],rec_hash[3][65];
static int nfav=-1,nrec,linked;
static bool profile_browse_dirty;
static void pre_drop(void){}
static bool activity_link_rom(const char*p,const uint8_t*h){assert(p&&h);linked++;return true;}
static bool pkv_rom_relocated(const char*a,const char*b){assert(a&&b);return true;}
static int fav_find(const char*p){for(int i=0;i<nfav;i++)if(!strcmp(favs[i],p))return i;return -1;}
''' + functions + r'''
int main(void){
 char old[]=ROOT "/White.nds",next[]=ROOT "/White.2.nds",renamed[]=ROOT "/ZZ White.nds";
 FILE*f=fopen(old,"wb");assert(f);fputs("ROM",f);fclose(f);uint8_t hash[32];char hex[65];assert(sp_identity(old,hash,NULL));sp_hex(hash,hex);
 f=fopen(FAV_FILE,"w");assert(f);fprintf(f,"/Alpha.nds\n%s\n/Zelda.nds\n",old);fclose(f);
 f=fopen(REC_FILE,"w");assert(f);fprintf(f,"%s\n/Alpha.nds\n",old);fclose(f);
 assert(ui_profile_references(old,next,hash)&&profile_browse_dirty);int i=fav_find(next);assert(i>=0&&!strcmp(fav_hash[i],hex));assert(!strcmp(rec_hash[0],hex));
 nfav=-1;lists_load();assert(nfav==3&&nrec==2&&fav_find(next)>=0&&!strcmp(fav_hash[fav_find(next)],hex));
 up_moved(next,renamed);assert(!strcmp(fav_hash[fav_find(renamed)],hex));assert(!fav_hash[fav_find("/Alpha.nds")][0]&&!fav_hash[fav_find("/Zelda.nds")][0]);
 assert(!rename(old,renamed));assert(sp_identity(renamed,hash,NULL));ui_note_played(renamed);assert(nrec==2&&!strcmp(recs[0],renamed)&&!strcmp(rec_hash[0],hex));
 // Removal shifts the corresponding identities with the paths.
 up_moved("/Alpha.nds",NULL);assert(nfav==2&&nrec==1&&!strcmp(fav_hash[fav_find(renamed)],hex)&&!strcmp(rec_hash[0],hex));
 assert(!rename(FAV_FILE,FAV_FILE ".profile-old"));nfav=-1;lists_load();assert(nfav==2&&!access(FAV_FILE,F_OK)&&!strcmp(fav_hash[fav_find(renamed)],hex));
 puts("PASS: legacy favorites/recents upgrade, persistent hash and path pairing, rename sorting, recents identity deduplication, removal shifts, interrupted file replacement recovery");
}
''')
 subprocess.run([os.environ.get('CC','cc'),f'-DROOT="{d}"','-I',str(src),'-I',str(third),str(c),str(src/'save_profiles.c'),str(src/'rom_sha256.c'),'-o',str(exe),'-Wall','-Wextra'],check=True)
 subprocess.run([str(exe)],check=True)
