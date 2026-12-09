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

    def test_cli_repairs_missing_password(self):
        self.lua.execute('''
            s.db[2].password=nil;save_fixture()
            b.account_cli("employee01","NewPassword123")
            assert(b.data().users[1].enabled and not b.data().users[1].needs_password)
        ''')

    def test_password_utf8_byte_contract(self):
        self.lua.execute('''
            local logic=require "ocserv.logic"
            assert(logic.password("中文密"))
            assert(not logic.password("中文"))
            assert(logic.password(string.rep("中",42)))
            assert(not logic.password(string.rep("中",43)))
            assert(logic.password(string.rep("a",128)))
            assert(not logic.password(string.rep("a",129)))
            assert(not logic.password("password"..string.char(10)))
        ''')

    def test_non_string_password_can_be_reset_through_the_real_backend(self):
        self.lua.execute('''
            s.db[2].password={"damaged"};save_fixture()
            local user=b.data().users[1]
            assert(user.needs_password and not user.enabled)
            f.request({action="save_user",id=user.id,name=user.name,group="*",
                password="NewPassword123",enabled=true,access="direct"})
            assert(b.data().users[1].enabled and not b.data().users[1].needs_password)
        ''')

    def test_multiple_invalid_groups_can_be_repaired_and_deleted_independently(self):
        self.lua.execute('''
            s.db[2].group="invalid group"
            local other=f.clone(s.db[2]);other[".name"]="badgroup2";other.name="other";other.group={"damaged"}
            table.insert(s.db,other);save_fixture()
            for _,user in ipairs(b.data().users) do assert(user.invalid_group and not user.enabled) end
            f.request({action="save_user",id=b.data().users[1].id,name="employee01",group="*",
                password="NewPassword123",enabled=true,access="direct"})
            assert(b.data().users[1].enabled and b.data().users[2].invalid_group)
            assert(s.files["/var/etc/ocpasswd"]:find("other:*:!",1,true))
            f.request({action="delete_user",id="badgroup2"})
            assert(#b.data().users==1)
        ''')

    def test_invalid_access_is_readable_and_can_be_repaired_or_deleted(self):
        self.lua.execute('''
            s.db[2].access="damaged";save_fixture()
            local user=b.data().users[1]
            assert(user.invalid_access and not user.enabled and user.access=="invalid")
            fails("invalid_access_mode",function()b.account_cli("employee01","NewPassword123")end)
            b.account_cli("employee01","NewPassword123","proxy")
            user=b.data().users[1]
            assert(not user.invalid_access and user.access=="proxy" and user.enabled)
            s.db[2].access="damaged";save_fixture()
            f.request({action="delete_user",id=user.id})
            assert(#b.data().users==0)
        ''')

    def test_other_invalid_accounts_survive_a_targeted_repair_without_authentication(self):
        self.lua.execute('''
            s.db[2].access="damaged"
            local other=f.clone(s.db[2]);other[".name"]="broken2";other.name="other"
            table.insert(s.db,other);save_fixture()
            b.account_cli("employee01","NewPassword123","direct")
            local damaged=false
            for _,row in ipairs(s.db) do if row.name=="other" then damaged=row.access=="damaged" end end
            assert(damaged)
            assert(s.files["/var/etc/ocpasswd"]:find("other:*:!",1,true))
            assert(b.data().users[2].invalid_access)
        ''')

    def test_certificate_health_rejects_mismatch_and_key_rotation_invalidates_cache(self):
        self.lua.execute('''
            assert(b.client_status().certificates_ready)
            s.files["/etc/ocserv/server-key.pem"]="ROTATED PRIVATE KEY"
            s.cert_pair_code=1
            local status=b.client_status()
            assert(not status.certificates_ready and not status.client_trust.pin.available)
            fails("certificate_pair_invalid",function()b.export("pin","vpn.example.test:10443","windows")end)
            s.cert_pair_code=0
            assert(b.client_status().certificates_ready,"failed probes must not remain cached")
        ''')

    def test_unnamed_and_invalid_accounts_are_visible_isolated_and_repairable(self):
        for name in (None, "", "../broken"):
            with self.subTest(name=name):
                self.setUp()
                self.lua.globals().BROKEN_NAME = name
                self.lua.execute('''
                    local other=f.clone(s.db[2]);other[".name"]="broken_no_name";other.name=BROKEN_NAME
                    table.insert(s.db,other);save_fixture()
                    local user=b.data().users[2]
                    assert(user.id=="broken_no_name" and user.invalid_name and not user.enabled)
                    b.account_cli("employee01","NewPassword123","direct")
                    assert(s.db[4].name==BROKEN_NAME)
                    assert(not s.files["/var/etc/ocpasswd"]:find("broken",1,true))
                    f.request({action="save_user",id=user.id,name="repaired",group="*",
                        password="NewPassword123",enabled=true,access="direct"})
                    assert(not b.data().users[2].invalid_name and b.data().users[2].enabled)
                    s.db[4].name=nil;save_fixture()
                    f.request({action="delete_user",id=user.id})
                    assert(#b.data().users==1)
                ''')

    def test_failed_ca_probe_does_not_repeat_successful_pair_check(self):
        self.lua.execute(r'''
            s.files["/etc/ocserv/ca.pem"]=nil
            assert(b.client_status().client_trust.pin.available)
            local commands=#s.commands
            assert(b.client_status().client_trust.pin.available)
            for i=commands+1,#s.commands do
                assert(not s.commands[i]:find("ocserv-certcheck",1,true))
            end
            s.files["/etc/ocserv/ca.pem"]="-----BEGIN CERTIFICATE-----\n"..string.rep("A",800).."\n-----END CERTIFICATE-----\n"
            assert(b.client_status().client_trust.profile.available)
        ''')

    def test_rename_delete_profiles_and_deletion_rollback(self):
        self.managed_settings()
        self.lua.execute('''
            f.request({action="settings",settings=settings,allow_restart=true})
            package.loaded["ocserv.access_runtime"].revoke=function()end
            b.account_cli("employee01","NewPassword123","proxy")
            local before=s.files["/var/etc/ocserv-users/employee01"]
            assert(before)
            local user=b.data().users[1]
            f.request({action="save_user",id=user.id,name="renamed",group=user.group,
                enabled=true,password="",access=user.access})
            assert(not s.files["/var/etc/ocserv-users/employee01"])
            assert(s.files["/var/etc/ocserv-users/renamed"]==before)
            user=b.data().users[1]
            s.fail_command="/usr/bin/occtl terminate user renamed"
            s.sessions={{Username="renamed",State="connected"}}
            fails("terminate_failed",function() f.request({action="delete_user",id=user.id}) end)
            assert(s.files["/var/etc/ocserv-users/renamed"]==before)
            assert(#b.data().users==1)
            s.sessions={}
            f.request({action="delete_user",id=b.data().users[1].id})
            assert(not s.files["/var/etc/ocserv-users/renamed"])
            assert(#b.data().users==0)
        ''')

    def test_stopped_vpn_plan_exposes_proxy_and_firewall_effects(self):
        self.managed_settings()
        self.lua.execute('''
            s.running=false
            local before=s.files["/etc/config/ocserv"]
            local plan=f.request({action="settings_plan",settings=settings})
            assert(plan.impact.proxy_restart=="openclash" and plan.impact.firewall_reload)
            assert(plan.impact.account_rules and plan.impact.next_start and not plan.impact.vpn_restart)
            assert(s.files["/etc/config/ocserv"]==before and prepared==0)
            local result=f.request({action="settings",settings=settings,impact_token=plan.impact_token})
            assert(result.effect=="saved" and result.impact.proxy_restart=="openclash")
            assert(not s.running and prepared==1)
        ''')

    def test_gateway_settings_do_not_change_or_restart_any_proxy(self):
        self.managed_settings()
        self.lua.execute('''
            s.running=false
            settings.proxy_mode="gateway";settings.proxy_gateway="192.168.19.3";settings.proxy_dns="192.168.19.4"
            local original=s.files["/etc/config/openclash"]
            local plan=f.request({action="settings_plan",settings=settings})
            assert(not plan.impact.proxy_restart and plan.impact.firewall_reload)
            f.request({action="settings",settings=settings,impact_token=plan.impact_token})
            assert(s.files["/etc/config/openclash"]==original)
            assert(not f.contains_command("/etc/init.d/openclash restart"))
            assert(b.proxy_status().mode=="gateway")
        ''')

    def test_confirmation_rejects_changed_service_state(self):
        self.managed_settings()
        self.lua.execute('''
            s.running=false
            local plan=f.request({action="settings_plan",settings=settings})
            s.running=true
            fails("stale_revision",function()f.request({action="settings",settings=settings,
                impact_token=plan.impact_token,allow_restart=true})end)
            assert(prepared==0)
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

    def ucode_settings(self, name):
        self.managed_settings()
        self.lua.globals().engine = name
        self.lua.execute('''
            s.openclash=nil;s.files["/etc/config/openclash"]=nil
            s[engine]={config={[".name"]="config",[".type"]="config",enabled="1"},
                proxy={[".name"]="proxy",[".type"]="proxy",enabled="0",lan_proxy="1",ipv4_proxy="1",ipv4_dns_hijack="0",
                    tcp_mode="redirect",udp_mode="tun",reserved_ip={"192.168.0.0/16"}},
                catchall={[".name"]="catchall",[".type"]="lan_access_control",enabled="1",dns="1",proxy="1"},
                lansyra_vpn={[".name"]="lansyra_vpn",[".type"]="lan_access_control",enabled="1",ip={"192.168.100.0/24"},dns="1",proxy="1"}}
            s.files["/etc/config/"..engine]=f.serialize(s[engine])
            s.history[s.files["/etc/config/"..engine]]=f.clone(s[engine])
            template_path="/etc/"..engine.."/ucode/hijack.ut"
            s.files[template_path]="const lan_inbound_device = [];"
        ''')

    def test_ucode_policy_orders_pools_and_preserves_existing_lan_and_legacy_rules(self):
        for name in ('nikki', 'momo'):
            with self.subTest(name=name):
                self.setUp()
                self.ucode_settings(name)
                self.lua.execute('''
                    local original=f.clone(s[engine]);local template=s.files[template_path]
                    f.request({action="settings",settings=settings,allow_restart=true})
                    local db=s[engine]
                    assert(db.lansyra_accounts_direct.proxy=="0" and db.lansyra_accounts_direct.dns=="0")
                    assert(db.lansyra_accounts_proxy.proxy=="1" and db.lansyra_accounts_proxy.dns=="1")
                    assert(db.lansyra_accounts_direct[".index"]<db.lansyra_accounts_proxy[".index"])
                    assert(db.lansyra_accounts_proxy[".index"]<db.catchall[".index"])
                    assert(db.catchall.proxy=="1" and db.lansyra_vpn.proxy=="1")
                    local a=require "ocserv.access_proxy"
                    assert(a.matches(f.cursor(),a.plan(f.cursor(),settings)))
                    assert(b.sync_proxy().effect=="unchanged")
                    assert(f.request({action="settings",settings=settings,allow_restart=true}).effect=="unchanged")
                    settings=b.data().settings;settings.account_policy="0"
                    f.request({action="settings",settings=settings,allow_restart=true})
                    assert(not s[engine].lansyra_accounts and not s[engine].lansyra_accounts_direct)
                    assert(s[engine].proxy.enabled=="0" and s[engine].proxy.ipv4_dns_hijack=="0")
                    assert(#s[engine].proxy.reserved_ip==1 and s.files[template_path]==template)
                ''')

    def test_ucode_restart_failure_restores_template_acl_and_service(self):
        self.ucode_settings('momo')
        self.lua.execute('''
            local before=s.files["/etc/config/momo"];local template=s.files[template_path]
            s.fail_command="/etc/init.d/momo restart"
            fails("guard_proxy_failed",function()f.request({action="settings",settings=settings,allow_restart=true})end)
            assert(s.running and s.db[1].account_policy=="0" and s.files[template_path]==template)
            assert(s.files["/etc/config/momo"]==before and not s.files["/etc/ocserv/easy-transaction/state.json"])
        ''')

    def test_ucode_conflicts_and_engine_switch_leave_live_state_untouched(self):
        self.ucode_settings('nikki')
        self.lua.execute('''
            f.request({action="settings",settings=settings,allow_restart=true})
            s.nikki.lansyra_accounts_direct.mac={"aa:bb:cc:dd:ee:ff"}
            s.files["/etc/config/nikki"]=f.serialize(s.nikki)
            s.history[s.files["/etc/config/nikki"]]=f.clone(s.nikki)
            fails("access_proxy_acl_conflict",function()f.request({action="settings",settings=settings,allow_restart=true})end)
            s.nikki.lansyra_accounts_direct.mac=nil;s.nikki.config.enabled="0"
            s.momo={config={[".name"]="config",[".type"]="config",enabled="1"}}
            for _,name in ipairs({"nikki","momo"}) do
                s.files["/etc/config/"..name]=f.serialize(s[name]);s.history[s.files["/etc/config/"..name]]=f.clone(s[name])
            end
            fails("access_proxy_changed",function()f.request({action="settings",settings=settings,allow_restart=true})end)
            assert(not s.files["/etc/ocserv/easy-transaction/state.json"])
        ''')


if __name__ == '__main__':
    unittest.main()
