"""Run each browser suite against a fresh isolated backend and reap its server."""
import argparse
from contextlib import contextmanager
from pathlib import Path
import subprocess
import sys
import os
from threading import Thread

from server_preview import PreviewServer

ROOT = Path(__file__).resolve().parents[1]
ENVIRONMENT = dict(os.environ, PYTHONUTF8='1', PYTHONDONTWRITEBYTECODE='1')

@contextmanager
def preview(proxy, probe):
    with PreviewServer(0, probe, proxy.lower()) as server:
        worker = Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            yield f'http://127.0.0.1:{server.server_port}/'
        finally:
            server.shutdown()
            worker.join()

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--browser-channel', default='chrome')
    parser.add_argument('--all-proxies', action='store_true')
    parser.add_argument('--probe', type=Path, required=True)
    args = parser.parse_args()
    for proxy in (('OpenClash', 'Nikki', 'Momo') if args.all_proxies else ('OpenClash',)):
        suites = ['server_ui_tests']
        if proxy == 'OpenClash': suites += ['server_table_tests', 'server_polling_tests', 'server_online_tests']
        for suite in suites:
            with preview(proxy, args.probe.resolve()) as url:
                command = [sys.executable, '-B', str(ROOT / 'tests' / (suite + '.py')), '--url', url, '--browser-channel', args.browser_channel]
                if suite == 'server_ui_tests': command += ['--proxy', proxy, '--output', str(ROOT / 'test-results/server-ui' / proxy)]
                subprocess.run(command, cwd=ROOT, env=ENVIRONMENT, check=True, timeout=180)

if __name__ == '__main__': main()
