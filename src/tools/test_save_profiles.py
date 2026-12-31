from pathlib import Path
import subprocess,tempfile,os
src=Path(__file__).resolve().parents[1]/'arm9/source'
third=Path(__file__).resolve().parents[2]/'third_party/bearssl'
with tempfile.TemporaryDirectory(prefix='odsi-profiles-') as d:
 exe=Path(d)/'test'
 subprocess.run([os.environ.get('CC','cc'),f'-DSP_DIR="{d}"',f'-DSP_TEST_ROOT="{d}"','-I',str(src),'-I',str(third/'inc'),str(Path(__file__).with_name('save_profiles_test.c')),str(src/'save_profiles.c'),str(src/'rom_sha256.c'),'-o',str(exe),'-Wall','-Wextra'],check=True)
 subprocess.run([str(exe)],check=True)
