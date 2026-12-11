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
assert "!inputs.native_check_only" in release.group("body") and "pattern: openwrt-25.12-*" in release.group("body"), \
    "native diagnostic packages must never be published as production artifacts"
assert "name: native-check-${{ matrix.architecture }}" in workflow and "--native-check-only" in workflow

recipe = (ROOT / "server/openwrt/lansyra-native-check/Makefile").read_text(encoding="utf-8")
assert "$(PKG_INSTALL_DIR)/usr/libexec/lansyra-native-check $(1)/usr/libexec/" in recipe
assert "/etc/init.d/" not in recipe and "/usr/share/rpcd/" not in recipe and "/postinst" not in recipe
installer = (ROOT / "server/tools/install-native.sh").read_text(encoding="utf-8")
assert "lansyra-native-check" not in installer, "the native diagnostic must not enter the normal installer"

print("server release gate: default-off and migration acceptance required")
