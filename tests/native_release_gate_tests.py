"""Prevent server release publication before native migration acceptance."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
workflow = (ROOT / ".github/workflows/build-server.yml").read_text(encoding="utf-8")

publish = re.search(r"(?ms)^      publish_release:\n(?P<body>.*?)(?=^      validate_only:)", workflow)
assert publish and re.search(r"(?m)^        default: false$", publish.group("body")), \
    "server release dispatch must default to validation-only"

release = re.search(r"(?ms)^  release:\n(?P<body>.*?)(?=^  [a-zA-Z0-9_-]+:|\Z)", workflow)
assert release and "vars.SERVER_NATIVE_MIGRATION_ACCEPTED == 'true'" in release.group("body"), \
    "server release job must require explicit migration acceptance"

print("server release gate: default-off and migration acceptance required")