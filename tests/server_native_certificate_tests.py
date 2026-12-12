"""Verify the native public profile and certificate contracts with ephemeral keys."""
import base64
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
import textwrap
import unittest


PROBE = Path(sys.argv.pop(1)).resolve() if __name__ == "__main__" else None
BACKEND = Path(sys.argv.pop(2)).resolve() if __name__ == "__main__" and sys.argv[1:2] == ["--certcheck"] else None
if BACKEND:
    sys.argv.pop(1)


class Certificates(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        store = TemporaryDirectory(prefix="lansyra-certificates-")
        cls.addClassCleanup(store.cleanup)
        cls.root = Path(store.name)
        for name in ("a", "b"):
            cls.openssl("req", "-new", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2",
                        "-subj", "/CN=" + name + "-test-ca", "-addext", "basicConstraints=critical,CA:TRUE",
                        "-addext", "keyUsage=critical,keyCertSign,cRLSign", "-keyout", name + "-ca.key", "-out", name + "-ca.pem")
        cls.openssl("req", "-new", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes",
                    "-subj", "/CN=vpn.example.test", "-keyout", "server.key", "-out", "server.csr")
        for name, use in (("server", "serverAuth"), ("client", "clientAuth")):
            (cls.root / "extensions").write_text(
                "basicConstraints=critical,CA:FALSE\nsubjectAltName=DNS:vpn.example.test,IP:192.0.2.1,IP:2001:db8::1\n"
                f"extendedKeyUsage={use}\n", encoding="ascii")
            cls.openssl("x509", "-req", "-days", "2", "-in", "server.csr", "-CA", "a-ca.pem", "-CAkey", "a-ca.key",
                        "-CAcreateserial", "-extfile", "extensions", "-out", name + ".pem")

    @classmethod
    def openssl(cls, *args, data=None):
        return subprocess.run(["openssl", *args], cwd=cls.root, check=True, capture_output=True, input=data, timeout=20).stdout

    def probe(self, *args, error=None):
        result = subprocess.run([str(PROBE), *args], cwd=self.root, capture_output=True, text=True, timeout=8)
        self.assertEqual(result.returncode, 1 if error else 0, result.stderr)
        if error:
            self.assertEqual(result.stderr.strip(), error)
            self.assertEqual(result.stdout, "")
        return result.stdout

    def test_pin_is_spki_and_private_key_must_match(self):
        public_key = self.openssl("x509", "-in", "server.pem", "-pubkey", "-noout")
        der = self.openssl("pkey", "-pubin", "-outform", "DER", data=public_key)
        pin = "pin-sha256:" + base64.b64encode(hashlib.sha256(der).digest()).decode()
        self.assertEqual(self.probe("pin", "server.pem", "server.key").strip(), pin)
        self.probe("pin", "server.pem", "b-ca.key", error="certificate_pair_invalid")
        self.assertRegex(self.probe("pin", "a-ca.pem", "a-ca.key"), r"^pin-sha256:[A-Za-z0-9+/]{43}=\n$")

    @unittest.skipUnless(BACKEND, "requires the production CLI in a privileged Linux fixture")
    def test_service_certcheck_resolves_managed_certificate_links(self):
        links = self.root / 'live'
        links.mkdir()
        (links / 'cert').symlink_to('../server.pem')
        (links / 'key').symlink_to('../server.key')
        (links / 'dangling').symlink_to('../absent')
        os.mkfifo(links / 'fifo')
        (links / 'oversized').write_bytes(b' ' * 65537)
        for cert, key, expected in (('cert', 'key', 0), ('cert', '../b-ca.key', 1),
                                     ('cert', 'dangling', 1), ('fifo', 'key', 1), ('oversized', 'key', 1)):
            checked = subprocess.run([str(BACKEND), 'certcheck', cert, key], cwd=links, capture_output=True, timeout=8)
            self.assertEqual(checked.returncode, expected, checked.stderr)

    def test_trust_anchor_purpose_and_subject_alt_names(self):
        for host in ((), ("vpn.example.test",), ("192.0.2.1",), ("2001:db8::1",)):
            self.assertEqual(self.probe("verify", "server.pem", "a-ca.pem", *host), "verified\n")
        for cert, ca, host in (("client.pem", "a-ca.pem", "vpn.example.test"), ("server.pem", "b-ca.pem", "vpn.example.test"),
                              ("server.pem", "a-ca.pem", "other.example.test"), ("server.pem", "a-ca.pem", "192.0.2.2")):
            self.probe("verify", cert, ca, host, error="ca_certificate_mismatch")

    def test_export_refuses_noncertificate_payload(self):
        clean = (self.root / "a-ca.pem").read_bytes()
        der = self.openssl("x509", "-in", "a-ca.pem", "-outform", "DER")
        extra_der = base64.b64encode(der + b"trailing bytes inside PEM envelope").decode()
        noncanonical_body = "-----BEGIN CERTIFICATE-----\n" + "\n".join(textwrap.wrap(extra_der, 64)) + "\n-----END CERTIFICATE-----\n"
        for bad in (clean + b"trailing bytes", clean + (self.root / "server.key").read_bytes(),
                    clean.replace(b"-----END", b"QUJD\n-----END"), noncanonical_body.encode("ascii"),
                    clean.replace(b"-----END", b"\0\n-----END"), b" " * 65537):
            (self.root / "invalid.pem").write_bytes(bad)
            self.probe("verify", "server.pem", "invalid.pem", error="ca_unavailable")
        self.assertEqual(self.probe("base64", "a-ca.pem").strip(), base64.b64encode(clean).decode())
        (self.root / "anchors.pem").write_bytes(clean + (self.root / "b-ca.pem").read_bytes())
        self.probe("verify", "server.pem", "anchors.pem")

    def test_unambiguous_effective_certificate_paths(self):
        template = '  server-cert = "/etc/test cert.pem"\r\nserver-key=/etc/test.key\n'
        (self.root / "config").write_bytes(template.encode())
        self.assertEqual(self.probe("paths", "config"), "/etc/test cert.pem\n/etc/test.key\n")
        for bad in (template + "server-cert=/etc/other.pem", template + "[vhost:example.test]",
                    template.replace("/etc/test.key", "relative.key"), "server-cert=/etc/test.pem"):
            (self.root / "config").write_bytes(bad.encode())
            self.probe("paths", "config", error="pin_unavailable")

    def test_vpn_file_and_platform_modes(self):
        base = "[VPN]\nVersion=1\nServer=https://vpn.example.test:10443\nProtocol=anyconnect\n"
        for mode, platform, suffix in (("pin", "macos", "pin\nServerPin=test-data\n"),
                                      ("profile", "linux", "ca\nCABase64=test-data\n"), ("address", "windows", "prompt\n")):
            self.assertEqual(self.probe("profile", "vpn.example.test:10443/", mode, platform, "1.1.1.1", "test-data"), base + "Trust=" + suffix)
        self.probe("profile", "vpn.example.test", "pin", "linux", "1.1.1.1", "ignored", error="unsupported_client_profile")
        self.probe("profile", "https://1.1.1.1", "pin", "windows", "1.1.1.1", "ignored", error="dns_is_endpoint")
        self.probe("profile", "http://vpn.example.test", "pin", "windows", "1.1.1.1", "ignored", error="invalid_url")
        targets = {target["id"]: target["modes"] for target in json.loads(self.probe("targets"))}
        self.assertEqual(targets, {"windows": ["pin", "profile", "address"], "android": ["pin", "profile", "address"],
                                   "macos": ["pin"], "ios": ["pin"], "linux": ["profile", "address"]})


if __name__ == "__main__":
    unittest.main(verbosity=2)
