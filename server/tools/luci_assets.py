"""Stamp the staged LuCI template with one reproducible key for all browser assets."""
import hashlib
from pathlib import Path
import sys

TEMPLATE = Path('usr/share/ucode/luci/template/ocserv-easy/index.ut')
ASSETS = 'luci-static/resources/ocserv-easy'


def render_template(app):
    template = (app / 'native/root' / TEMPLATE).read_bytes()
    marker = b'@LANSYRA_ASSETS@'
    if template.count(marker) != 1:
        raise ValueError('Missing or repeated LuCI asset marker')
    digest = hashlib.sha256()
    for asset in sorted((app / 'htdocs' / ASSETS).iterdir()):
        if asset.is_file():
            digest.update(asset.name.encode() + b'\0' + hashlib.sha256(asset.read_bytes()).digest())
    return template.replace(marker, digest.hexdigest()[:20].encode())


if __name__ == '__main__':
    app, stage = map(Path, sys.argv[1:])
    (stage / TEMPLATE).write_bytes(render_template(app))
