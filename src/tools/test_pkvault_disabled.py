from pathlib import Path
import tempfile,subprocess,os
src=Path(__file__).resolve().parents[1]/'arm9/source'
third=Path(__file__).resolve().parents[2]/'third_party/bearssl/inc'
with tempfile.TemporaryDirectory(prefix='pkv-disabled-') as d:
 root=Path(d);roms=root/'roms/nds';roms.mkdir(parents=True)
 rom=bytearray(512);rom[12:16]=b'IRAE';(roms/'White.nds').write_bytes(rom)
 (roms/'White.sav').write_bytes(b'L'*524288);(roms/'White.2.sav').write_bytes(b'B'*524288)
 exe=root/'test'
 args=[os.environ.get('CC','cc'),'-DPKV_HOST',f'-DPKV_TEST_ROOT="{d}"',f'-DPKV_DIR="{d}"',f'-DPKV_ROMS="{d}/roms"',f'-DSP_DIR="{d}"']
 for call in ['fopen','opendir','socket','access','rename','mkdir']:args.append(f'-D{call}=gate_{call}')
 args+=['-I',str(src),'-I',str(third),str(Path(__file__).with_name('pkvault_disabled_test.c')),str(src/'pkvault.c'),str(src/'save_profiles.c'),str(src/'rom_sha256.c'),'-o',str(exe),'-Wall','-Wextra']
 subprocess.run(args,check=True);subprocess.run([str(exe)],check=True)
