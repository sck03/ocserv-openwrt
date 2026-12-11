"""Exercise shared startup rendering with isolated UCI and file interfaces."""
from pathlib import Path
import re
import unittest

from lupa.lua51 import LuaRuntime
from lua_modules import install_modules

ROOT = Path(__file__).resolve().parents[1]
PACKAGE = ROOT / "server/openwrt/ocserv/files"


def directives(text):
    return [line.strip() for line in text.splitlines() if line.strip() and not line.lstrip().startswith("#")]


class ConfigTests(unittest.TestCase):
    def test_server_workflow_and_recipe_default_to_ocserv_161(self):
        import importlib.util
        import sys
        from unittest.mock import patch
        spec = importlib.util.spec_from_file_location('prepare_build', ROOT / 'scripts/prepare-build.py')
        prepare = importlib.util.module_from_spec(spec)
        with patch.object(sys, 'path', [str(ROOT / 'scripts')] + sys.path):
            spec.loader.exec_module(prepare)
        recipe = (ROOT / 'server/openwrt/ocserv/Makefile').read_text(encoding='utf-8')
        version = re.search(r'(?m)^PKG_VERSION:=(.+)$', recipe).group(1)
        checksum = re.search(r'(?m)^PKG_HASH:=(.+)$', recipe).group(1)
        workflow = (ROOT / '.github/workflows/build-server.yml').read_text(encoding='utf-8')
        default = re.search(r'ocserv_version:.*?default: "([^"]+)"', workflow, re.S).group(1)
        self.assertEqual(version, '1.6.1')
        self.assertEqual(default, version)
        with patch.object(prepare, 'official_checksum', side_effect=AssertionError('unexpected network')):
            for requested in ('', '  ', default):
                self.assertEqual(prepare.selected(version, checksum, requested, '', (1, 6, 1), 'server'), (version, checksum))
            with self.assertRaises(ValueError):
                prepare.selected(version, checksum, '1.6.0', '', (1, 6, 1), 'server')

    def test_management_versions_and_public_contract_document_agree(self):
        ui = ROOT / 'server/openwrt/luci-app-ocserv-easy'
        def read(path): return path.read_text(encoding='utf-8')
        api = re.search(r'api_version==(\d+)', read(ui / 'luasrc/controller/ocserv_easy.lua')).group(1)
        self.assertEqual(set(re.findall(r'api_version=(\d+)', read(ui / 'luasrc/model/ocserv_easy/state_reader.lua'))), {api})
        js = ui / 'htdocs/luci-static/resources/ocserv-easy'
        self.assertIn('options.apiVersion || ' + api, read(js / 'api.js'))
        for page in ('app.js', 'resources.js'):
            self.assertIn('data.api_version !== api.version', read(js / page))
        native_api = re.search(r'#define API_VERSION (\d+)', read(ROOT / 'server/native/backend.h')).group(1)
        self.assertIn('apiVersion: ' + native_api, read(ui / 'native/root/usr/share/ucode/luci/template/ocserv-easy/index.ut'))
        contract = re.search(r'settings_contract = (\d+)', read(ROOT / 'server/openwrt/ocserv/files/lua/logic.lua')).group(1)
        document = read(ROOT / 'docs/CONNECTION-PROFILE.md')
        self.assertEqual(set(re.findall(r'api_version: (\d+)', document)), {native_api})
        self.assertIn('settings_contract = ' + contract, document)

    @classmethod
    def setUpClass(cls):
        cls.lua = LuaRuntime(unpack_returned_tuples=True)
        install_modules(cls.lua)
        cls.logic = cls.lua.execute((ROOT / "server/openwrt/ocserv/files/lua/logic.lua").read_text(encoding="utf-8"))
        cls.template = (PACKAGE / "ocserv.conf.template").read_text(encoding="utf-8")
        install_modules(cls.lua)
        cls.lua.execute('''
            package.loaded["nixio.fs"] = {}
            package.loaded["ocserv.process"] = {}
            package.loaded["ocserv.storage"] = {read=function(path)
                if path:match("template$") then return TEMPLATE end
                return ""
            end}
        ''')
        cls.lua.globals().TEMPLATE = cls.template
        cls.runtime = cls.lua.eval('require("ocserv.runtime")')
        cls.cursor = cls.lua.eval('''function(config, dns, routes, domains)
            return {load=function() return true end,
                get_all=function() return config end,
                foreach=function(_, _, kind, visit)
                    local rows=kind=="dns" and dns or kind=="routes" and routes or kind=="dnsmasq" and domains or {}
                    for _, row in ipairs(rows) do if visit(row)==false then break end end
                end}
        end''')
        cls.defaults = dict(re.findall(r"option\s+(\w+)\s+'([^']*)'", (PACKAGE / "config").read_text()))
        cls.defaults.pop("ip", None)  # DNS belongs to a separate UCI section.

    def render(self, config, dns=("1.1.1.1",), routes=()):
        return self.logic.render(self.template, "", self.lua.table_from(config),
                                 self.lua.table_from([self.lua.table_from({"ip": value}) for value in dns]),
                                 self.lua.table_from([self.lua.table_from({"ip": ip, "netmask": mask}) for ip, mask in routes]),
                                 self.lua.table_from({"domain": "lan"}))

    def startup(self, configs, dns=("1.1.1.1",), routes=(), domains=("lan",)):
        dns_rows = self.lua.table_from([self.lua.table_from({"ip": value}) for value in dns])
        route_rows = self.lua.table_from([self.lua.table_from({"ip": ip, "netmask": mask}) for ip, mask in routes])
        domain_rows = self.lua.table_from([self.lua.table_from({"domain": value} if value is not None else {}) for value in domains])
        return [self.runtime.render(self.cursor(self.lua.table_from(config), dns_rows, route_rows, domain_rows))[0]
                for config in configs]

    def test_native_cursor_reads_only_the_first_dnsmasq_domain(self):
        actual, = self.startup([self.defaults], domains=("first.test", "ignored.test"))
        self.assertIn("default-domain = first.test", directives(actual))
        self.assertNotIn("ignored.test", actual)
        for domains in ((), (None, "ignored.test")):
            actual, = self.startup([self.defaults], domains=domains)
            self.assertFalse(any(line.startswith("default-domain =") for line in directives(actual)))

    def test_shipped_ipv4_defaults_match_luci(self):
        actual, = self.startup([self.defaults])
        self.assertEqual(directives(actual), directives(self.render(self.defaults)))
        for value in ("ipv4-network = 10.77.0.0", "ipv4-netmask = 255.255.255.0", "dns = 1.1.1.1", "tcp-port = 10443", "udp-port = 10443"):
            self.assertIn(value, directives(actual))
        self.assertFalse(any(line.startswith(("ipv6-network", "listen-host =")) for line in directives(actual)))

    def test_public_address_does_not_change_lan_configuration(self):
        self.assertEqual(directives(self.render({})), directives(self.render(self.defaults)))
        for key, value in self.defaults.items():
            if key in self.logic.defaults:
                self.assertEqual(value, self.logic.defaults[key], key)
        self.assertIn('udp-port = 24443', directives(self.render({'port': '18443', 'udp_port': '24443'})))
        self.assertIn('udp-port = 18443', directives(self.render({'port': '18443', 'udp_port': ''})))
        baseline = self.render(self.defaults)
        for endpoint in ("https://192.168.19.253:10443", "https://vpn.example.com:10443", "https://[2001:db8::10]:10443"):
            config = dict(self.defaults, easy_public_url=endpoint)
            self.assertEqual(self.render(config), baseline)
            self.assertEqual(directives(self.startup([config])[0]), directives(baseline))

    def test_mptcp_is_default_off_and_independent_of_dtls(self):
        for enabled in ("0", "1"):
            for udp in ("0", "1"):
                config = dict(self.defaults, listen_mptcp=enabled, udp=udp)
                rendered, = self.startup([config])
                self.assertIn("listen-mptcp = " + ("true" if enabled == "1" else "false"), directives(rendered))
                self.assertEqual(any(line.startswith("udp-port =") for line in directives(rendered)), udp == "1")
        status = self.lua.eval('require("ocserv.transport")').mptcp_kernel
        for raw, expected in (("1\n", "enabled"), ("0\n", "disabled"), (None, "unavailable"), ("invalid", "unavailable")):
            self.assertEqual(status(raw), expected)

    def test_ipv6_toggle_does_not_inherit_disabled_state(self):
        dual = dict(self.defaults, ip6addr="fd77::/64")
        configs = [self.defaults, dual, self.defaults, dual]
        for config, actual in zip(configs, self.startup(configs)):
            self.assertEqual(directives(actual), directives(self.render(config)))

    def test_dual_stack_preserves_custom_ipv4_dns_and_routes(self):
        config = dict(self.defaults, ipaddr="10.88.0.0", netmask="255.255.254.0", ip6addr="fd77::/64", udp_port="4444")
        dns = ("10.88.0.1", "fd77::1")
        routes = (("192.168.19.0", "255.255.255.0"), ("fd19::", "64"))
        actual, = self.startup([config], dns, routes)
        self.assertEqual(directives(actual), directives(self.render(config, dns, routes)))

    def test_startup_errors_reach_syslog_without_exception_secrets(self):
        for failure, expected in (("error('synthetic-secret')", 'internal_error'),
                                  ("error({code='write_failed',detail='synthetic-secret'})", 'write_failed')):
            lua = LuaRuntime()
            lua.execute('''
                LOG, STDERR, EXIT_CODE = '', '', nil
                package.preload['nixio']=function()return {syslog=function(_,message)LOG=message end}end
                io.stderr={write=function(_,...)STDERR=table.concat({...})end}
                os.exit=function(code)EXIT_CODE=code end
            ''')
            lua.execute("package.preload['ocserv.runtime']=function()return {start=function()"+failure+" end}end")
            lua.execute((PACKAGE/'ocserv-render').read_text(encoding='utf-8').split('\n',1)[1])
            self.assertEqual(lua.globals().EXIT_CODE, 1)
            self.assertIn(expected, lua.globals().STDERR)
            self.assertIn('ocserv: runtime preparation failed: '+expected, lua.globals().LOG)
            self.assertNotIn('synthetic-secret', lua.globals().LOG+lua.globals().STDERR)


if __name__ == "__main__":
    unittest.main()
