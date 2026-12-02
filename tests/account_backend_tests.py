"""Shared CLI/LuCI account writes and recovery using the actual backend."""
import base64
from pathlib import Path
import unittest

from lupa.lua51 import LuaRuntime
from lua_json import install
from lua_modules import install_modules

ROOT = Path(__file__).resolve().parents[1]


class AccountBackendTests(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        install(self.lua)
        install_modules(self.lua)
        self.lua.globals().TEST_TEMPLATE = (ROOT / 'server/openwrt/ocserv/files/ocserv.conf.template').read_text(encoding='utf-8')
        self.lua.globals().TEST_BASE64 = lambda value: base64.b64encode(value.encode()).decode()
        self.lua.execute('''
            f=require "test.server_fixture"; f.reset(); b=f.backend; s=f.state()
            function save_fixture()
                s.files["/etc/config/ocserv"]=f.serialize(s.db)
                s.history[s.files["/etc/config/ocserv"]]=f.clone(s.db)
            end
            function fails(code,fn)
                local ok,err=pcall(fn);assert(not ok and type(err)=="table" and err.code==code,tostring(err))
            end
        ''')

    def test_cli_preserves_group_disabled_state_and_access(self):
        self.lua.execute('''
            s.db[2].group="staff";s.db[2].access="proxy";s.db[2].password="!"..f.old_hash;save_fixture()
            b.account_cli("employee01","NewPassword123")
            local user=b.data().users[1]
            assert(user.group=="staff" and user.access=="proxy" and user.enabled==false)
            assert(s.db[2].password=="!"..f.hasher())
            b.account_cli("new@home","NewPassword123","direct")
            local found=false
            for _,row in ipairs(b.data().users) do if row.name=="new@home" then found=true;assert(row.access=="direct") end end
            assert(found)
        ''')

    def test_cli_invalid_values_leave_config_untouched(self):
        self.lua.execute('''
            local before=s.files["/etc/config/ocserv"]
            fails("invalid_username",function()b.account_cli(".invalid","NewPassword123")end)
            fails("invalid_password",function()b.account_cli("employee01","short")end)
            fails("invalid_access_mode",function()b.account_cli("employee01","NewPassword123","admin")end)
            assert(s.files["/etc/config/ocserv"]==before)
        ''')

    def test_permission_change_writes_profile_before_revoking_and_terminating(self):
        self.lua.execute('''
            local cfg=s.db[1]
            cfg.account_policy="1";cfg.home_network="192.168.19.0/24"
            cfg.direct_gateway="192.168.19.1";cfg.direct_dns="192.168.19.1"
            cfg.proxy_ipaddr="10.78.0.0";cfg.proxy_netmask="255.255.255.0"
            cfg.ip6addr="";save_fixture()
            local revoked=false
            package.loaded["ocserv.access_runtime"]={revoke=function(name)
                assert(name=="employee01")
                assert(s.files["/var/etc/ocserv-users/employee01"]:find("ipv4-network = 10.78.0.0",1,true))
                revoked=true
            end}
            local result=b.account_cli("employee01","NewPassword123","proxy")
            assert(result.effect=="terminated" and revoked)
            assert(f.contains_command("terminate user employee01"))
            assert(not s.files["/etc/ocserv/easy-transaction/state.json"])
            for path in pairs(s.files) do assert(not path:find("easy-transaction/user_",1,true)) end
        ''')

    def test_failed_termination_restores_password_and_invalidates_online_cache(self):
        self.lua.execute('''
            b.status();local old=s.files["/var/etc/ocpasswd"]
            s.fail_command="/usr/bin/occtl terminate user employee01"
            s.sessions={{Username="employee01",State="connected"}}
            local ok=pcall(b.account_cli,"employee01","NewPassword123")
            assert(not ok and s.files["/var/etc/ocpasswd"]==old)
            assert(f.contains_command("/etc/init.d/ocserv restart"))
        ''')

    def managed_settings(self):
        self.lua.execute('''
            s.openclash={config={[".name"]="config",[".type"]="openclash",enable="1",lan_ac_mode="0",enable_redirect_dns="1"}}
            s.files["/etc/config/openclash"]=f.serialize(s.openclash)
            s.history[s.files["/etc/config/openclash"]]=f.clone(s.openclash)
            package.loaded["luci.model.ocserv_easy.proxy"].ready=function()return true end
            prepared=0
            package.loaded["ocserv.access_runtime"]={topology=function()return "br-lan","192.168.19.2"end,
                prepare=function()prepared=prepared+1;assert(not s.running)end}
            settings=b.data().settings;settings.account_policy="1";settings.route_mode="all";settings.routes={}
            settings.home_network="192.168.19.0/24";settings.direct_gateway="192.168.19.1";settings.direct_dns="192.168.19.1"
        ''')

    def test_settings_acl_firewall_and_service_commit_and_restore(self):
        self.managed_settings()
        self.lua.execute('''
            f.request({action="settings",settings=settings,allow_restart=true})
            assert(prepared==1 and s.running and s.db[1].account_policy=="1")
            assert(s.openclash.config.enable_redirect_dns=="2" and s.openclash.lansyra_accounts)
            assert(s.firewall.ocserv_account_policy.path=="/var/etc/ocserv-access.nft")
            settings=b.data().settings;settings.account_policy="0"
            f.request({action="settings",settings=settings,allow_restart=true})
            assert(prepared==2 and s.running and not s.openclash.lansyra_accounts)
            assert(s.openclash.config.enable_redirect_dns=="1" and not s.firewall.ocserv_account_policy)
        ''')

    def test_failed_proxy_restart_recovers_acl_and_starts_restored_service_last(self):
        self.managed_settings()
        self.lua.execute('''
            local before=s.files["/etc/config/openclash"]
            s.fail_command="/etc/init.d/openclash restart"
            fails("guard_proxy_failed",function()f.request({action="settings",settings=settings,allow_restart=true})end)
            assert(s.running and s.db[1].account_policy=="0")
            assert(s.files["/etc/config/openclash"]==before and prepared==2)
            local vpn,proxy=0,0
            for i,command in ipairs(s.commands) do
                if command=="/etc/init.d/ocserv restart" then vpn=i end
                if command=="/etc/init.d/openclash restart" then proxy=i end
            end
            assert(proxy>0 and vpn>proxy)
        ''')


if __name__ == '__main__':
    unittest.main()
