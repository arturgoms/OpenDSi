"""Run the actual save-list control loop with scripted input and counted IO entry points."""
from pathlib import Path
import subprocess,tempfile,os
src=Path(__file__).resolve().parents[1]/'arm9/source'
s=(src/'ui_pkvault.h').read_text();a=s.index('static int pkv_game_screen(');b=s.index('#define PKV_ROWS',a);function=s[a:b]
with tempfile.TemporaryDirectory(prefix='pkv-session-ui-') as d:
 root=Path(d);c=root/'test.c';exe=root/'test'
 c.write_text(r'''
#include "pkvault.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#define KEY_UP 1
#define KEY_DOWN 2
#define KEY_A 4
#define KEY_B 8
#define KEY_TOUCH 16
static bool polled,pkv_job_running;
bool pkv_enabled=true;
static unsigned kd,kr,events[128],event_count,event_pos;
typedef struct {int px,py;} touchPosition;
typedef struct {bool remote;int index;} pkv_save_item_t;
static int opens,closes,identifies,actions,downloads,work,chosen,last_cursor,last_scroll;
static int remote_available,match=-1,confirm,action_error,initial_profiles=2,last_count,ghost_default,bind_match=1,last_profile;
pkv_profile_t *pkv_profiles;int pkv_profile_count;
static pkv_game_t game;pkv_game_t *pkv_games=&game;
static pkv_remote_t remote;pkv_remote_t *pkv_remotes=&remote;int pkv_remote_count;
char pkv_error[96];
static int pkv_slot_screen(void){assert(0);return 0;}
static int pkv_message(const char*s){(void)s;return 0;}
static bool ui_prepare_game(char*p,int n){(void)p;(void)n;identifies++;return true;}
static void pkv_work(const char*s){(void)s;work++;}
static bool pkv_ui_tick(void){return true;}
bool pkv_profiles_open(int g,bool(*tick)(void)){(void)g;(void)tick;opens++;assert(!pkv_profiles);pkv_profile_count=initial_profiles;pkv_profiles=calloc(initial_profiles,sizeof(*pkv_profiles));assert(pkv_profiles);for(int i=0;i<initial_profiles;i++){pkv_profiles[i].file.id=i+1;pkv_profiles[i].file.exists=true;}pkv_profiles[0].file.in_use=true;
 if(ghost_default){pkv_profiles[0].file.exists=false;if(ghost_default==1){assert(initial_profiles>=2);pkv_profiles[0].file.in_use=false;pkv_profiles[1].file.in_use=true;}}pkv_remote_count=remote_available;remote.active=true;remote.id=20;if(bind_match&&match>=0&&match<initial_profiles){pkv_profiles[match].state=PKV_SYNCED;pkv_profiles[match].remote_id=20;}return true;}
void pkv_profiles_close(void){closes++;free(pkv_profiles);pkv_profiles=NULL;pkv_profile_count=0;}
bool pkv_remote_compatible(int g,int r){(void)g;return r==0;}
int pkv_profile_for_remote(int g,int r){(void)g;(void)r;return match;}
static void pkv_saves_draw(int g,const pkv_save_item_t*i,int n,int cursor,int scroll){(void)g;int merged=match>=0&&match<pkv_profile_count&&pkv_profiles[match].state==PKV_SYNCED&&pkv_profiles[match].remote_id==remote.id;int visible=0;for(int k=0;k<pkv_profile_count;k++)visible+=pkv_profiles[k].file.exists||pkv_profiles[k].file.in_use;assert(n==visible+(pkv_remote_count&&!merged));last_count=n;assert(cursor>=0&&cursor<n);assert(cursor>=scroll&&cursor<scroll+3);last_cursor=cursor;last_scroll=scroll;last_profile=i[cursor].remote?-1:i[cursor].index;}
static int pkv_local_action(int g,int index,unsigned*id){(void)g;(void)id;assert(index<pkv_profile_count);actions++;chosen=index;return action_error;}
static void ui_idle(void){}
static void vb_wait(void){}
static void keys_read(void){assert(event_pos<event_count);kd=kr=events[event_pos++];}
static void touchRead(touchPosition*p){(void)p;assert(0);}
static int ask(const char*t,const char*const*l,int n,const char*a,const char*b){(void)t;(void)l;(void)n;(void)a;(void)b;return confirm;}
bool pkv_profile_download(int g,int r,unsigned*id,bool(*tick)(void)){(void)g;(void)r;(void)tick;downloads++;*id=3;pkv_profiles=realloc(pkv_profiles,3*sizeof(*pkv_profiles));assert(pkv_profiles);memset(pkv_profiles+2,0,sizeof(*pkv_profiles));pkv_profiles[2].file.id=3;pkv_profiles[2].file.exists=true;pkv_profiles[2].state=PKV_SYNCED;pkv_profiles[2].remote_id=20;pkv_profile_count=3;match=2;return true;}
static void input(const unsigned*v,unsigned n){memcpy(events,v,n*sizeof(*v));event_count=n;event_pos=0;}
''' +function+r'''
int main(void){
 strcpy(game.rom,"/roms/White.nds");unsigned keys[32];for(int i=0;i<20;i++)keys[i]=KEY_A;keys[20]=KEY_B;input(keys,21);
 assert(pkv_game_screen(0)==0&&opens==1&&closes==1&&identifies==1&&actions==20&&work==1&&downloads==0&&!pkv_profiles);
 // Reproduce White: one active local file plus its synced remote must be ONE row.
 remote_available=1;initial_profiles=1;match=0;unsigned merged_copy[]={KEY_A,KEY_B};input(merged_copy,2);
 assert(pkv_game_screen(0)==0&&opens==2&&closes==2&&identifies==2&&actions==21&&chosen==0&&downloads==0&&work==2&&last_count==1);
 // Cancelling the download confirmation does not reload or lose selection.
 initial_profiles=2;unsigned select_remote[]={KEY_DOWN,KEY_DOWN,KEY_A,KEY_B};match=-1;confirm=0;input(select_remote,4);assert(pkv_game_screen(0)==0&&opens==3&&closes==3&&work==3&&downloads==0&&last_cursor==2);
 // A download selects the new local profile and merges its duplicate remote row.
 match=-1;confirm=1;unsigned download_then_remote[]={KEY_DOWN,KEY_DOWN,KEY_A,KEY_A,KEY_B};input(download_then_remote,5);
 assert(pkv_game_screen(0)==0&&opens==4&&closes==4&&identifies==4&&downloads==1&&actions==22&&chosen==2&&work==5&&!pkv_profiles&&last_count==3);
 match=1;action_error=-3;unsigned failure[]={KEY_A};input(failure,1);assert(pkv_game_screen(0)==-3&&opens==5&&closes==5&&!pkv_profiles);
 // FireRed: backend keeps the absent default slot, but it must not be a UI save.
 action_error=0;ghost_default=1;initial_profiles=2;remote_available=1;bind_match=1;match=1;unsigned current_only[]={KEY_A,KEY_B};input(current_only,2);
 assert(pkv_game_screen(0)==0&&opens==6&&closes==6&&last_count==1&&chosen==1&&last_profile==1&&last_cursor==0);
 // Missing CURRENT default still explains that the first save does not exist yet.
 ghost_default=2;initial_profiles=1;remote_available=0;match=-1;input(current_only,2);
 assert(pkv_game_screen(0)==0&&opens==7&&closes==7&&last_count==1&&last_profile==0);
 // An unassociated remote can still route to an existing local copy after a
 // hidden default shifted the visible row index away from its backend index.
 ghost_default=1;initial_profiles=2;remote_available=1;bind_match=0;match=1;unsigned mirrored_actions[]={KEY_DOWN,KEY_A,KEY_B};input(mirrored_actions,3);
 assert(pkv_game_screen(0)==0&&opens==8&&closes==8&&last_count==2&&chosen==1&&last_cursor==0&&last_profile==1&&downloads==1);
 pkv_enabled=false;int old_opens=opens,old_actions=actions,old_identifies=identifies,old_work=work;event_count=event_pos=0;
 assert(pkv_game_screen(9999)==0&&opens==old_opens&&actions==old_actions&&identifies==old_identifies&&work==old_work&&!pkv_profiles);
 puts("PASS: 20 save-menu returns with one read, cache released on ROM-list exit, fresh next session, cancel preserves selection, immediate downloaded-profile selection, one row for synced SD/cloud copy, distinct local profiles retained, unmatched remote remains selectable, no duplicate download, inactive missing defaults hidden, missing current profile retained, filtered row-to-profile indices correct, disabled private entry does no work");
}
''')
 subprocess.run([os.environ.get('CC','cc'),'-I',str(src),str(c),'-o',str(exe),'-Wall','-Wextra'],check=True)
 subprocess.run([str(exe)],check=True)
