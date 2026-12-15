"""Serve shipped LuCI assets against native policy and simulated router I/O."""
import argparse
from html import escape
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import re
from threading import Lock
from urllib.parse import parse_qs, urlsplit

from server_preview_fixture import APP, PROXIES, TEMPLATE, TOKEN, VERSION, Fixture, FixtureError

ASSETS = APP / 'htdocs/luci-static/resources/ocserv-easy'
SCRIPTS = [name + '.js' for name in re.findall(r"'([a-z_]+)'",
           re.search(r'const assets = \[([^\]]+)\]', TEMPLATE.read_text(encoding='utf-8'))[1])]
MIME = {'style.css': 'text/css; charset=utf-8'} | dict.fromkeys(SCRIPTS, 'text/javascript; charset=utf-8')


def page(language):
    options = json.dumps({'base': '/easy', 'token': TOKEN, 'language': language, 'apiVersion': VERSION}).replace('<', '\u003c')
    scripts = ''.join(f'<script src="/{name}" defer></script>' for name in SCRIPTS)
    return f'''<!doctype html><html lang="{escape(language)}"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Lansyra · LuCI preview</title>
<style>body{{margin:0;background:#f5f7fa;font:15px/1.5 sans-serif;color:#24354b}}main{{padding:22px 32px}}
button,input,select,textarea{{padding:6px 10px;border:1px solid #c8d2df;background:#fff;color:#294666;font:inherit}}
.cbi-button-apply,.cbi-button-add{{background:#275eaa;color:white}}summary{{cursor:pointer;margin:24px 0 18px}}</style>
<link rel="stylesheet" href="/style.css"><main><div id="ocserv-easy"></div></main>
<script id="ocserv-easy-options" type="application/json">{options}</script>{scripts}</html>'''


class Handler(BaseHTTPRequestHandler):
    def send(self, body, mime, status=200, filename=None):
        raw = body.encode('utf-8') if isinstance(body, str) else body
        self.send_response(status)
        self.send_header('Content-Type', mime)
        self.send_header('Content-Length', str(len(raw)))
        self.send_header('Cache-Control', 'no-store')
        if filename:
            self.send_header('Content-Disposition', f'attachment; filename="{filename}"')
        try:
            self.end_headers()
            self.wfile.write(raw)
        except ConnectionError:
            pass  # Tests deliberately abort stale reads.

    def reply(self, fn):
        try:
            with self.server.state_lock:
                result = fn()
            self.send(json.dumps({'ok': True, 'data': result}), 'application/json')
        except FixtureError as error:
            code = str(error)
            status = {'operation_unknown': 404, 'forbidden': 403, 'stale_revision': 409}.get(code, 400)
            self.send(json.dumps({'ok': False, 'error': code}), 'application/json', status)

    def do_GET(self):
        parts = urlsplit(self.path)
        query = parse_qs(parts.query)
        if parts.path == '/':
            self.send(page(query.get('lang', ['zh-cn'])[0]), 'text/html; charset=utf-8')
        elif parts.path[1:] in MIME:
            asset = parts.path[1:]
            self.send((ASSETS / asset).read_bytes(), MIME[asset])
        elif parts.path.startswith('/easy/'):
            self.reply(lambda: self.server.fixture.query(parts.path[6:], query))
        else:
            self.send('{}', 'application/json', 404)

    def do_POST(self):
        try:
            size = int(self.headers.get('Content-Length', '0'))
            if not 0 < size <= 65536:
                raise ValueError
            fields = {key: value[0] for key, value in parse_qs(self.rfile.read(size).decode()).items()}
            if fields.get('token') != TOKEN:
                self.send('{"ok":false,"error":"forbidden"}', 'application/json', 403)
                return
            if self.path == '/easy/action':
                request = json.loads(fields['payload'])
                self.reply(lambda: self.server.fixture.action(request))
            elif self.path == '/easy/download':
                with self.server.state_lock:
                    raw, name = self.server.fixture.download(fields['kind'], fields.get('server', ''), fields.get('platform'))
                self.send(raw, 'application/octet-stream', filename=name)
            else:
                self.send('{}', 'application/json', 404)
        except (KeyError, ValueError, UnicodeError):
            self.send('{"ok":false,"error":"bad_request"}', 'application/json', 400)
        except FixtureError as error:
            self.send(json.dumps({'ok': False, 'error': str(error)}), 'application/json', 400)

    def log_message(self, *args):
        pass


class PreviewServer(ThreadingHTTPServer):
    # Parallel script loads can overflow the default five-connection backlog on Windows.
    request_queue_size = 64

    def __init__(self, port, probe, proxy):
        self.fixture = Fixture(probe, proxy)
        self.state_lock = Lock()
        super().__init__(('127.0.0.1', port), Handler)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--probe', type=Path, required=True)
    parser.add_argument('--port', type=int, default=22881)
    parser.add_argument('--proxy', choices=tuple(PROXIES), default='openclash')
    args = parser.parse_args()
    with PreviewServer(args.port, args.probe, args.proxy) as server:
        server.serve_forever()
