from pathlib import Path
import os, subprocess, tempfile
source = Path(__file__).resolve().parent
with tempfile.TemporaryDirectory(prefix='slot1-backup-test-') as tmp:
    exe = Path(tmp) / 'test'
    subprocess.run([os.environ.get('CC', 'cc'), '-DSLOT1_SAVE_HOST',
                    f'-DBACKUP_ROOT="{tmp}/backups"', '-I', str(source),
                    str(source/'slot1_save_test_host.c'), '-o', str(exe), '-Wall', '-Wextra'], check=True)
    subprocess.run([str(exe)], check=True)
