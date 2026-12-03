# Exercise routing ownership/recovery with the real Lua planner and an ip fixture.
import copy
import json
import unittest
from lupa.lua51 import LuaRuntime
from lua_json import install
from lua_modules import install_modules


class AccountRoutesTests(unittest.TestCase):
    def setUp(self):
        self.rules = [{'priority': 0, 'src': 'all', 'table': 'local'},
                      {'priority': 1888, 'src': 'all', 'fwmark': 354, 'table': 178}]
        self.routes, self.files, self.writes = [], {}, []
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        install(self.lua)
        install_modules(self.lua)
        self.lua.globals().IP = self.command
        self.lua.globals().READ = lambda path, *args: self.files.get(path)
        self.lua.globals().SAVE = lambda path, data: self.files.__setitem__(path, data)
        self.lua.globals().REMOVE = lambda path: self.files.pop(path, None)
        self.lua.globals().GATE = lambda: self.writes.append(['gate'])
        self.lua.execute('''
            package.loaded["luci.jsonc"]={parse=TEST_JSON_DECODE,stringify=TEST_JSON_ENCODE}
            package.loaded["ocserv.storage"]={read=READ,atomic=SAVE,remove=REMOVE}
            package.loaded["ocserv.process"]={run=function(args)return IP(args)end}
            routing=require "ocserv.access_routes"
            s=require("ocserv.logic").settings({},{{ip="10.78.0.1"}}, {})
            s.account_policy="1";s.ipaddr="10.77.0.0";s.home_network="192.168.19.0/24"
            s.direct_gateway="192.168.19.1";s.direct_dns="192.168.19.1"
            s.proxy_mode="gateway";s.proxy_gateway="192.168.19.3";s.proxy_dns="192.168.19.3"
            function apply() routing.apply(s,"br-lan","192.168.19.2",GATE) end
            function failure()
                local ok,err=pcall(apply);return ok and "success" or err.code
            end
        ''')

    def command(self, args):
        args = [args[i] for i in range(1, len(args) + 1)]
        if '-j' in args:
            if 'rule' in args:
                return 0, json.dumps(self.rules)
            table = int(args[-1])
            return 0, json.dumps([row for row in self.routes if row['table'] == table])
        self.writes.append(args)
        kind, operation = args[2:4]
        row, tail = {}, args[4:]
        if kind == 'route':
            if tail[0] == 'unreachable':
                row['type'] = tail.pop(0)
            row['dst'] = tail.pop(0)
        fields = {'priority': 'priority', 'from': 'src', 'to': 'dst',
                  'via': 'gateway', 'dev': 'dev', 'src': 'prefsrc', 'metric': 'metric', 'table': 'table'}
        for key, value in zip(tail[::2], tail[1::2]):
            row[fields[key]] = int(value) if key in ('priority', 'metric', 'table') else value
        target = self.rules if kind == 'rule' else self.routes
        if operation == 'add':
            self.assertNotIn(row, target)
            target.append(row)
        else:
            target.remove(row)
        return 0, ''

    def test_gateway_is_idempotent_and_cleanup_preserves_foreign_rules(self):
        original = copy.deepcopy(self.rules)
        self.lua.eval('apply')()
        self.assertEqual(self.writes[0], ['gate'])
        self.assertEqual(len(self.routes), 6)
        self.assertEqual(len(self.rules), len(original) + 4)
        self.assertIn({'dst': 'default', 'gateway': '192.168.19.3', 'dev': 'br-lan',
                       'metric': 10, 'table': 187}, self.routes)
        count = len(self.writes)
        self.lua.eval('apply')()
        self.assertEqual(len(self.writes), count)
        self.lua.eval('routing.clear')()
        self.assertEqual(self.rules, original)
        self.assertEqual(self.routes, [])

    def test_reserved_table_conflict_never_modifies_foreign_entries(self):
        for kind, foreign in [('route', {'dst': 'default', 'gateway': '192.168.19.9', 'table': 187}),
                              ('rule', {'priority': 1800, 'src': 'all', 'table': 187})]:
            target = self.routes if kind == 'route' else self.rules
            target.append(foreign)
            self.assertEqual(self.lua.eval('failure')(), 'access_route_conflict')
            self.assertFalse(self.writes)
            self.assertIn(foreign, target)
            target.remove(foreign)

    def test_missing_owned_route_is_rebuilt_with_traffic_gated(self):
        self.lua.eval('apply')()
        missing = next(row for row in self.routes if row.get('gateway') == '192.168.19.3')
        self.routes.remove(missing)
        self.writes.clear()
        self.lua.eval('apply')()
        self.assertEqual(self.writes[0], ['gate'])
        self.assertEqual(len(self.writes), 2)
        self.assertIn(missing, self.routes)

    def test_switching_to_local_adapter_removes_only_gateway_routing(self):
        self.lua.eval('apply')()
        self.lua.execute('s.proxy_mode="auto";apply()')
        self.assertEqual(len(self.routes), 3)
        self.assertTrue(all(row['table'] == 177 for row in self.routes))
        self.assertFalse(any(row.get('table') == 187 for row in self.rules))

    def test_changed_owned_route_fails_closed_without_erasing_evidence(self):
        self.lua.eval('apply')()
        self.routes[-1]['gateway'] = '192.168.19.9'
        self.writes.clear()
        self.assertEqual(self.lua.eval('failure')(), 'access_route_conflict')
        self.assertFalse(self.writes)
        self.assertTrue(self.files)


if __name__ == '__main__':
    unittest.main()
