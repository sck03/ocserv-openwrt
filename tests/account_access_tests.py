"""Account policy, OpenClash ACL ownership and session event regressions."""
import unittest
from lupa.lua51 import LuaRuntime
from lua_modules import install_modules


class AccountAccessTests(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        install_modules(self.lua)
        self.lua.execute('''
            logic=require "ocserv.logic"; access=require "ocserv.access"
            function settings()
                local s=logic.settings({},{{ip="10.78.0.1"}}, {})
                s.account_policy="1"; s.ipaddr="10.77.0.0"; s.home_network="192.168.19.0/24"
                s.direct_gateway="192.168.19.1"; s.direct_dns="192.168.19.1"
                return s
            end
            function fails(code,fn)
                local ok,err=pcall(fn)
                assert(not ok and type(err)=="table" and err.code==code, tostring(err))
            end
        ''')

    def test_pools_reject_overlap_ipv6_split_and_outside_gateway(self):
        self.lua.execute('''
            local s=settings(); local values=logic.validate_settings(s)
            assert(values.proxy_netmask=="255.255.255.0")
            for _,key in ipairs({"proxy_ipaddr","ipaddr"}) do
                s=settings(); s[key]="192.168.19.0"
                fails("access_pool_overlap",function()logic.validate_settings(s)end)
            end
            s=settings();s.proxy_ipaddr=s.ipaddr
            fails("access_pool_overlap",function()logic.validate_settings(s)end)
            s=settings();s.ip6addr="fd77::/64"
            fails("access_requires_ipv4_full_tunnel",function()logic.validate_settings(s)end)
            s=settings();s.route_mode="split";s.routes={"192.168.19.0/24"}
            fails("access_requires_ipv4_full_tunnel",function()logic.validate_settings(s)end)
            for _,value in ipairs({"192.168.18.1","192.168.19.0","192.168.19.255"}) do
                s=settings();s.direct_gateway=value
                fails("access_invalid_gateway_dns",function()logic.validate_settings(s)end)
            end
        ''')

    def test_accounts_keep_permissions_and_revoke_policy_changes(self):
        self.lua.execute('''
            local hash="$6$salt$"..string.rep("a",86)
            local users={{id="staff",name="employee@home",group="staff",access="proxy",password=hash}}
            local request={action="save_user",id="staff",name="employee@home",group="staff",enabled=true,password=""}
            local rows,revoke=logic.change_user(users,request,function()return hash end)
            assert(rows[1].access=="proxy" and revoke==nil)
            request.access="direct"
            rows,revoke=logic.change_user(users,request,function()return hash end)
            assert(revoke=="employee@home" and rows[1].group=="staff" and rows[1].access=="direct")
            request.access="arbitrary"
            fails("invalid_access_mode",function()logic.change_user(users,request,function()return hash end)end)
            assert(logic.public_users({{name="new",password=hash}})[1].access=="direct")
        ''')

    def test_per_user_config_contains_full_tunnel_home_route_and_separate_dns(self):
        self.lua.execute('''
            local s=settings()
            local direct=access.profile(s,{name="staff"},{{ip="10.78.0.1"}})
            local proxy=access.profile(s,{name="staff",access="proxy"},{{ip="10.78.0.1"}})
            assert(direct:find("ipv4-network = 10.77.0.0",1,true))
            assert(proxy:find("ipv4-network = 10.78.0.0",1,true))
            for _,text in ipairs({direct,proxy}) do
                assert(text:find("route = default",1,true) and text:find("route = 192.168.19.0/24",1,true))
                assert(not text:find("no-route",1,true))
            end
            assert(direct:find("dns = 192.168.19.1",1,true) and not direct:find("dns = 10.78",1,true))
            assert(proxy:find("dns = 10.78.0.1",1,true))
        ''')

    def test_direct_dns_is_local_and_never_inherits_public_proxy_dns(self):
        self.lua.execute('''
            local s=settings()
            s.home_network="192.168.18.0/23"
            s.direct_gateway="192.168.18.18"; s.direct_dns="192.168.18.18"
            local direct=access.profile(s,{access="direct"},{{ip="1.1.1.1"}})
            assert(direct:find("dns = 192.168.18.18",1,true))
            assert(not direct:find("1.1.1.1",1,true))
            assert(access.nft(s,"br-lan"):find("th dport 53 dnat ip to 192.168.18.18",1,true))
            s.direct_dns="1.1.1.1"
            fails("access_invalid_gateway_dns",function()access.validate(s,"all")end)
        ''')

    def acl(self, mode):
        self.lua.globals().acl_mode = mode
        self.lua.execute('''
            db={config={[".type"]="openclash",enable="1",lan_ac_mode=acl_mode,enable_redirect_dns="1",
                lan_ac_black_ips={"192.168.19.10"},lan_ac_white_ips={"192.168.19.20"},wan_ac_black_ips={"192.168.88.0/24"}}}
            c={get=function(_,_,id,key) return db[id] and (key and db[id][key] or db[id][".type"]) end,
                get_all=function(_,package,id) return package=="openclash" and db[id] or nil end,
                set=function(_,_,id,key,value) if value==nil then db[id]={[".type"]=key} else db[id][key]=value end return true end,
                delete=function(_,_,id,key) if key then db[id][key]=nil else db[id]=nil end return true end}
            adapter=require "ocserv.access_proxy"
        ''')

    def test_acl_roundtrip_and_repeated_apply_preserve_existing_lan_entries(self):
        for mode in ('0', '1'):
            with self.subTest(mode=mode):
                self.acl(mode)
                self.lua.execute('''
                    local original={}
                    for key,value in pairs(db.config) do
                        if type(value)=="table" then original[key]={unpack(value)} else original[key]=value end
                    end
                    local plan=adapter.plan(c,settings()); assert(not adapter.matches(c,plan))
                    adapter.apply(c,plan)
                    assert(adapter.matches(c,adapter.plan(c,settings())))
                    adapter.apply(c,adapter.plan(c,settings()))
                    assert(adapter.matches(c,adapter.plan(c,settings())))
                    adapter.apply(c,adapter.plan(c,{account_policy="0"}))
                    assert(logic.equal(original,db.config) and db.lansyra_accounts==nil)
                ''')

    def test_acl_rejects_broad_rules_that_grant_direct_pool_proxy_access(self):
        self.acl('1')
        self.lua.execute('''
            db.config.lan_ac_white_ips={"10.0.0.0/8"}
            fails("access_proxy_acl_conflict",function()adapter.plan(c,settings())end)
        ''')
        self.acl('0')
        self.lua.execute('''
            db.config.lan_ac_black_ips={"10.0.0.0-10.255.255.255"}
            fails("access_proxy_acl_conflict",function()adapter.plan(c,settings())end)
        ''')

    def events(self):
        self.lua.execute(r'''
            files={}; sets={direct={},proxy={}}; commands={}; config=settings()
            users={{name="staff",access="direct",password="$6$salt$"..string.rep("a",86)}}
            local function remove(path) files[path]=nil return true end
            package.loaded["nixio.fs"]={remove=remove,dir=function(root)
                local values={};for path in pairs(files) do if path:sub(1,#root+1)==root.."/" then values[#values+1]=path:sub(#root+2) end end
                local i=0;return function()i=i+1;return values[i]end end}
            package.loaded["nixio"]={open_flags=function()return 0 end,poll=function()end,
                open=function()return {lock=function()return true end,close=function()end}end}
            package.loaded["luci.jsonc"]={}
            package.loaded["ocserv.storage"]={directory=function()end,remove=remove,
                atomic=function(path,value)files[path]=value end,read=function(path)return files[path]end}
            package.loaded["ocserv.process"]={run=function(argv)
                commands[#commands+1]=table.concat(argv," ")
                if fail_nft then return 1,"failure" end
                if argv[2]=="-c" then return 0,"" end
                if argv[2]=="get" then return sets[argv[6]][argv[7]:sub(3,-3)] and 0 or 1,"" end
                if argv[2]=="-f" then
                    local text=files[argv[3]]
                    for operation,mode,entry in text:gmatch("(%w+) element inet lansyra_access (%w+) { ([%d. ]+) }") do
                        sets[mode][entry]=operation=="add" and true or nil
                    end
                    return 0,""
                end
                error("Unexpected command")
            end}
            runtime=require "ocserv.access_runtime"
            runtime.settings=function()return config,users,{{ip="10.78.0.1"}}end
            function event(id,device,ip,reason)
                return runtime.event({ID=id,DEVICE=device,IP_REMOTE=ip,USERNAME="staff",REASON=reason or "connect"})
            end
            files["/sys/class/net/vpns1/ifindex"]="10\n"
            files["/sys/class/net/vpns2/ifindex"]="11\n"
        ''')

    def test_unassigned_or_spoofed_addresses_and_disabled_users_fail_closed(self):
        self.events()
        self.lua.execute('''
            for _,address in ipairs({"10.78.0.5","192.168.19.3","10.77.0.0","10.77.0.255"}) do
                fails("access_denied",function()event("1","vpns1",address)end)
            end
            users[1].password="!"..users[1].password
            fails("access_denied",function()event("1","vpns1","10.77.0.5")end)
            assert(next(sets.direct)==nil and files[runtime.root.."/1.session"]==nil)
        ''')

    def test_prepare_isolates_bad_accounts_and_removes_their_old_profiles(self):
        self.events()
        self.lua.execute('''
            local hash=users[1].password
            users[2]={name="badpolicy",access="damaged",password=hash}
            users[3]={name="badgroup",group="invalid group",password=hash}
            users[4]={name="badpassword",password={"damaged"}}
            users[5]={name="disabled",password="!"..hash}
            local storage=require "ocserv.storage"
            storage.keep=storage.atomic
            runtime.topology=function()return "br-lan","192.168.19.254" end
            package.loaded["uci"]={cursor=function()return {} end}
            package.loaded["ocserv.access_proxy"]={plan=function()return {} end,matches=function()return true end}
            require("ocserv.access_routes").apply=function()end
            for _,user in ipairs(users) do files[access.directory.."/"..user.name]="stale" end
            runtime.prepare()
            assert(files[access.directory.."/staff"]:find("ipv4-network",1,true))
            for i=2,#users do assert(not files[access.directory.."/"..users[i].name]) end
            users[1].group="invalid group"
            fails("access_denied",function()event("1","vpns1","10.77.0.5")end)
        ''')

    def test_late_disconnect_does_not_remove_reconnected_interface(self):
        self.events()
        self.lua.execute('''
            event("1","vpns1","10.77.0.5")
            event("2","vpns2","10.77.0.5")
            event("1","vpns1","10.77.0.5","disconnect")
            assert(not sets.direct["10 . 10.77.0.5"] and sets.direct["11 . 10.77.0.5"])
            runtime.revoke("staff")
            assert(next(sets.direct)==nil and files[runtime.root.."/2.session"]==nil)
        ''')

    def test_shared_tunnel_binding_survives_superseded_session_disconnect(self):
        self.events()
        self.lua.execute('''
            event("1","vpns1","10.77.0.5");event("2","vpns1","10.77.0.5")
            event("1","vpns1","10.77.0.5","disconnect")
            assert(sets.direct["10 . 10.77.0.5"])
            runtime.revoke("staff");assert(next(sets.direct)==nil)
        ''')

    def test_nft_failure_rejects_connection_and_keeps_recoverable_record(self):
        self.events()
        self.lua.execute('''
            fail_nft=true
            fails("access_apply_failed",function()event("1","vpns1","10.77.0.5")end)
            assert(next(sets.direct)==nil and files[runtime.root.."/1.session"])
            fail_nft=false;event("1","vpns1","10.77.0.5","disconnect")
            assert(files[runtime.root.."/1.session"]==nil)
        ''')

    def test_generic_gateway_profiles_and_rules_are_independent_of_proxy_names(self):
        self.lua.execute('''
            local s=settings();s.proxy_mode="gateway";s.proxy_gateway="192.168.19.3";s.proxy_dns="192.168.19.4"
            assert(access.validate(s,"all"))
            local profile=access.profile(s,{name="staff",access="proxy"},{{ip="10.78.0.1"}})
            assert(profile:find("dns = 192.168.19.4",1,true))
            local rules=access.nft(s,"br-lan")
            assert(rules:find("@proxy meta mark set 0",1,true))
            assert(rules:find("@proxy meta l4proto { tcp, udp } th dport 53 dnat ip to 192.168.19.4",1,true))
            local adapter=require "ocserv.access_proxy"
            local c={get=function()return nil end,get_all=function()return nil end}
            assert(adapter.plan(c,s)==nil)
            s.proxy_gateway="10.78.0.10"
            fails("access_invalid_proxy_gateway",function()access.validate(s,"all")end)
            s.proxy_mode="unknown"
            fails("invalid_proxy_mode",function()access.validate(s,"all")end)
        ''')

    def test_batch_revocation_preserves_another_accounts_shared_binding(self):
        self.events()
        self.lua.execute('''
            for n=1,64 do event(tostring(n),"vpns1","10.77.0."..(n+1)) end
            event("65","vpns1","10.77.0.2")
            files[runtime.root.."/65.session"]=files[runtime.root.."/65.session"]:gsub("staff","other")
            local n=#commands
            runtime.revoke("staff")
            assert(#commands==n+1,"revocation must use one nft transaction")
            assert(sets.direct["10 . 10.77.0.2"])
            local count=0;for _ in pairs(sets.direct)do count=count+1 end;assert(count==1)
            assert(files[runtime.root.."/65.session"] and not files[runtime.root.."/1.session"])
        ''')

    def test_connect_and_missing_disconnect_do_not_read_other_session_files(self):
        self.events()
        self.lua.execute('''
            event("1","vpns1","10.77.0.5")
            local storage=require "ocserv.storage";local read=storage.read
            storage.read=function(path,...)
                assert(path~=runtime.root.."/1.session","unrelated session was read")
                return read(path,...)
            end
            event("2","vpns2","10.77.0.6")
            event("3","vpns2","10.77.0.7","disconnect")
        ''')

    def test_failed_revocation_retains_ownership_for_retry(self):
        self.events()
        self.lua.execute('''
            event("1","vpns1","10.77.0.5");fail_nft=true
            fails("access_apply_failed",function()runtime.revoke("staff")end)
            assert(sets.direct["10 . 10.77.0.5"] and files[runtime.root.."/1.session"])
            fail_nft=false;runtime.revoke("staff")
            assert(next(sets.direct)==nil and not files[runtime.root.."/1.session"])
        ''')


    def test_disconnect_reads_one_session_at_4096_sessions(self):
        self.events()
        self.lua.execute(r'''
            for n=1,4096 do
                local id=tostring(n)
                files[runtime.root.."/"..id..".session"]="staff "..id.." 10.77.0.5 direct\n"
                files[runtime.root.."/binding-direct-"..id.."-10.77.0.5.owners"]=id.."\n"
            end
            files[runtime.root.."/session-count"]="4096\n"
            local storage=require "ocserv.storage";local read=storage.read;local count=0
            storage.read=function(path,...)
                if path:match("%.session$") then count=count+1 end
                return read(path,...)
            end
            event("1","vpns1","10.77.0.5","disconnect")
            assert(count==1,"disconnect must read only its target session")
            for n=2,256 do event(tostring(n),"vpns1","10.77.0.5","disconnect") end
            assert(count==256,"disconnect bursts must have linear session reads")
        ''')

    def test_interrupted_index_updates_rebuild_without_authorizing_sessions(self):
        # Interrupt before and after every durable write/remove, across both add
        # and disconnect. The next hook repairs metadata under the same lock.
        for operation in ('connect', 'disconnect'):
            for step in range(1, 6):
                for after in (False, True):
                    with self.subTest(operation=operation, step=step, after=after):
                        self.setUp()
                        self.events()
                        self.lua.globals().FAULT_STEP = step
                        self.lua.globals().FAULT_AFTER = after
                        self.lua.globals().OPERATION = operation
                        self.lua.execute(r'''
                            event("1","vpns1","10.77.0.5")
                            if OPERATION=="disconnect" then event("2","vpns1","10.77.0.5") end
                            local storage=require "ocserv.storage"
                            local atomic,remove=storage.atomic,storage.remove;local count=0
                            local function inject(fn,...)
                                count=count+1
                                if count==FAULT_STEP and not FAULT_AFTER then logic.fail("write_failed") end
                                local result=fn(...)
                                if count==FAULT_STEP and FAULT_AFTER then logic.fail("write_failed") end
                                return result
                            end
                            storage.atomic=function(...)return inject(atomic,...)end
                            storage.remove=function(...)return inject(remove,...)end
                            fails("write_failed",function()event("2","vpns1","10.77.0.5",OPERATION)end)
                            storage.atomic,storage.remove=atomic,remove
                            local n=#commands
                            event("999","vpns1","10.77.0.5","disconnect")
                            assert(#commands==n,"index repair must not authorize traffic")
                            assert(not files[runtime.root.."/owners-dirty"])
                            assert(sets.direct["10 . 10.77.0.5"],"surviving session lost access")
                            event("2","vpns1","10.77.0.5","disconnect")
                            assert(sets.direct["10 . 10.77.0.5"])
                            event("1","vpns1","10.77.0.5","disconnect")
                            assert(next(sets.direct)==nil)
                        ''')

    def test_failed_disconnect_keeps_index_for_retry(self):
        self.events()
        self.lua.execute('''
            event("1","vpns1","10.77.0.5");fail_nft=true
            fails("access_apply_failed",function()event("1","vpns1","10.77.0.5","disconnect")end)
            assert(files[runtime.root.."/1.session"] and files[runtime.root.."/binding-direct-10-10.77.0.5.owners"])
            fail_nft=false;event("1","vpns1","10.77.0.5","disconnect")
            assert(next(sets.direct)==nil and not files[runtime.root.."/binding-direct-10-10.77.0.5.owners"])
        ''')

    def test_connect_burst_does_not_enumerate_sessions(self):
        self.events()
        self.lua.execute(r'''
            event("1","vpns1","10.77.0.5")
            local fs=require "nixio.fs";local dir=fs.dir;local scans=0
            fs.dir=function(path) if path==runtime.root then scans=scans+1 end;return dir(path) end
            for n=2,256 do event(tostring(n),"vpns1","10.77.0.5") end
            assert(scans==0,"normal additions must not enumerate the session directory")
            assert(files[runtime.root.."/session-count"]=="256\n")
            runtime.revoke("staff")
            assert(files[runtime.root.."/session-count"]=="0\n")
        ''')

    def test_missing_or_corrupt_count_is_rebuilt_from_authoritative_records(self):
        self.events()
        self.lua.execute(r'''
            event("1","vpns1","10.77.0.5")
            files[runtime.root.."/session-count"]=nil
            event("2","vpns1","10.77.0.5")
            assert(files[runtime.root.."/session-count"]=="2\n")
            files[runtime.root.."/session-count"]="invalid\n"
            event("1","vpns1","10.77.0.5","disconnect")
            assert(files[runtime.root.."/session-count"]=="1\n")
            files[runtime.root.."/session-count"]="8192\n"
            fails("access_state_invalid",function()event("3","vpns1","10.77.0.5")end)
        ''')


if __name__ == '__main__':
    unittest.main()
