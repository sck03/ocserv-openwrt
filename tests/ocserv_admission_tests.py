"""Compile pinned ocserv listener control after applying the packaged patches."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from build_common import download_verified


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, help='Directory containing verified ocserv src/main.c')
    parser.add_argument('--cc', default=os.environ.get('CC', 'gcc'))
    parser.add_argument('--patch', default='patch')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='lansyra-admission-') as directory:
        work = Path(directory)
        if args.source:
            source = work / 'ocserv'
            (source / 'src').mkdir(parents=True)
            shutil.copyfile(args.source / 'src/main.c', source / 'src/main.c')
        else:
            archive = work / 'ocserv.tar.xz'
            download_verified(archive, 'https://www.infradead.org/ocserv/download/ocserv-1.6.1.tar.xz',
                              'a4d9952852e6db7b2607af9187d34ce5559a4bf21873826a876a1c71ba6fa2af')
            with tarfile.open(archive) as package:
                package.extractall(work, filter='data')
            source = work / 'ocserv-1.6.1'
        subprocess.run([args.patch, '--batch', '--forward', '--fuzz=0', '-p1', '-i',
                        str(ROOT / 'server/openwrt/ocserv/patches/020-admission-resume.patch')],
                       cwd=source, check=True)
        code = (source / 'src/main.c').read_text()
        start = code.index('static void resume_accept_cb(EV_P_ ev_timer *w, int revents)\n{')
        resume = code[start:code.index('static void listen_watcher_cb(', start)]
        start = code.index('\t\t/* connection on UDP port */')
        end = code.index('\nstatic void sec_mod_watcher_cb(', start)
        # Retain the real UDP branch and all admission-tail decisions, with
        # heavyweight socket/fork work outside this extracted control surface.
        tail = code[start:end]
        fixture = (ROOT / 'tests/ocserv_admission_fixture.c').read_text()
        fixture = fixture.replace('/* @RESUME@ */', resume)
        fixture = fixture.replace('/* @ADMISSION_TAIL@ */', tail)
        target = work / 'test.c'
        target.write_text(fixture)
        executable = work / ('admission.exe' if os.name == 'nt' else 'admission')
        subprocess.run([args.cc, '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                        str(target), '-o', str(executable)], check=True, timeout=60)
        subprocess.run([str(executable)], check=True, timeout=10)


if __name__ == '__main__':
    main()
