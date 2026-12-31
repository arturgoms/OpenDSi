from pathlib import Path
import tempfile,subprocess,os
src=Path(__file__).resolve().parents[1]/'arm9/source'
third=Path(__file__).resolve().parents[2]/'third_party/bearssl/inc'
with tempfile.TemporaryDirectory(prefix='activity-profiles-') as d:
 root=Path(d);(root/'nds').mkdir();(root/'nds.h').write_text('#include <stdint.h>\ntypedef uint32_t u32;\nstatic inline void cothread_yield(void){}\n')
 (root/'nds/disc_io.h').write_text('#include <stdint.h>\n#include <stdbool.h>\ntypedef struct {bool(*readSectors)(uint32_t,uint32_t,void*);} DISC_INTERFACE;\nstatic inline DISC_INTERFACE*get_io_dsisd(void){return 0;}\n')
 main=(src/'main.c').read_text();a=main.index('static bool prepare_launch_identity(');b=main.index('static void run_file(',a)
 (root/'launch_identity_test.h').write_text(main[a:b])
 exe=root/'test'
 subprocess.run([os.environ.get('CC','cc'),f'-DACTIVITY_LOG="{d}/activity.v1"',f'-DACTIVITY_PENDING="{d}/activity.pending"',f'-DSP_TEST_ROOT="{d}"',f'-DSP_DIR="{d}"','-I',str(root),'-I',str(src),'-I',str(third),str(Path(__file__).with_name('activity_profiles_test.c')),str(src/'activity.c'),str(src/'activity_view.c'),str(src/'save_profiles.c'),str(src/'rom_sha256.c'),'-o',str(exe),'-Wall','-Wextra'],check=True)
 subprocess.run([str(exe)],check=True)
