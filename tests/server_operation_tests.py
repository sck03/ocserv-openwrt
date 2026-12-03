'''Actual receipt code: deduplication, owner checks and interrupted workers.'''
import base64
from pathlib import Path
import unittest
from lupa.lua51 import LuaRuntime
from lua_json import install
from lua_modules import install_modules

ROOT = Path(__file__).resolve().parents[1]


class OperationTests(unittest.TestCase):
    def setUp(self):
        self.lua = LuaRuntime(unpack_returned_tuples=True)
        install(self.lua)
        install_modules(self.lua)
        self.lua.globals().TEST_TEMPLATE = (ROOT / 'server/openwrt/ocserv/files/ocserv.conf.template').read_text()
        self.lua.globals().TEST_BASE64 = lambda value: base64.b64encode(value.encode()).decode()
        self.lua.execute('''
            f=require "test.server_fixture"; f.reset();s=f.state()
            clock=100;require("nixio").sysinfo=function()return {uptime=clock}end
            s.files["/proc/42/stat"]="42 (lua worker) S "..string.rep("0 ",18).."1234 0"
            op=require "luci.model.ocserv_easy.operation"
            id=string.rep("a",32);other=string.rep("b",32)
            request={action="service",command="enable",revision=f.backend.data().revision,operation_id=id}
            function fails(code,fn)
                local ok,err=pcall(fn);assert(not ok and type(err)=="table" and err.code==code,tostring(err))
            end
        ''')

    def test_one_receipt_deduplicates_submission_and_execution(self):
        self.lua.execute('''
            assert(op.submit(request,"192.0.2.1","owner").phase=="queued")
            assert(op.submit(request,"192.0.2.1","owner").id==id)
            request.operation_id=other
            fails("busy",function()op.submit(request,"192.0.2.1","owner")end)
            local n=#s.commands
            op.work(id);op.work(id)
            assert(op.status(id,"owner").phase=="succeeded")
            local calls=0
            for i=n+1,#s.commands do if s.commands[i]=="/etc/init.d/ocserv enable" then calls=calls+1 end end
            assert(calls==1)
            local raw=s.files["/var/run/ocserv-easy/operation.json"]
            assert(not require("luci.jsonc").parse(raw).active.request)
        ''')

    def test_receipt_and_replay_are_bound_to_authenticated_owner(self):
        self.lua.execute('''
            op.submit(request,"192.0.2.1","owner")
            fails("operation_unknown",function()op.status(id,"another-session")end)
            fails("forbidden",function()op.submit(request,"192.0.2.1","another-session")end)
            fails("bad_request",function()op.status("../../etc/config/ocserv","owner")end)
            fails("operation_unknown",function()op.status(other,"owner")end)
        ''')

    def test_immediate_worker_starts_after_receipt_lock_is_released(self):
        self.lua.execute('''
            local lease=require "luci.model.ocserv_easy.lease"
            local acquire,release=lease.acquire,lease.release
            local held=false
            lease.acquire=function(...)local lock,err=acquire(...);held=lock~=nil;return lock,err end
            lease.release=function(lock)held=false;return release(lock)end
            local process=require "ocserv.process";local run=process.run
            process.run=function(args,...)
                if args[1]=="/etc/init.d/ocserv-easy-operation" then
                    assert(not held,"worker launched while receipt lock was held")
                    op.work(args[3]);return 0,""
                end
                return run(args,...)
            end
            package.loaded["luci.model.ocserv_easy.operation"]=nil
            op=require "luci.model.ocserv_easy.operation"
            op.submit(request,"192.0.2.1","owner")
            assert(op.status(id,"owner").phase=="succeeded")
        ''')

    def test_stale_revision_fails_without_executing_service(self):
        self.lua.execute('''
            request.revision="stale"
            op.submit(request,"192.0.2.1","owner");op.work(id)
            local state=op.status(id,"owner")
            assert(state.phase=="failed" and state.error=="stale_revision")
            for _,command in ipairs(s.commands) do assert(command~="/etc/init.d/ocserv enable") end
        ''')

    def test_expired_queue_is_never_replayed(self):
        self.lua.execute('''
            op.submit(request,"192.0.2.1","owner");clock=131
            assert(op.status(id,"owner").error=="operation_interrupted")
            op.work(id)
            for _,command in ipairs(s.commands) do assert(command~="/etc/init.d/ocserv enable") end
            request.operation_id=other
            assert(op.submit(request,"192.0.2.1","owner").id==other)
        ''')

    def test_dead_worker_and_reused_pid_are_not_reported_running(self):
        self.lua.execute('''
            op.submit(request,"192.0.2.1","owner")
            local json=require "luci.jsonc";local path="/var/run/ocserv-easy/operation.json"
            local ledger=json.parse(s.files[path]);local state=ledger.active
            state.phase="running";state.pid=42;state.identity="1234"
            s.files[path]=json.stringify(ledger)
            assert(op.status(id,"owner").phase=="running")
            s.files["/proc/42/stat"]="42 (lua) S "..string.rep("0 ",18).."5678 0"
            assert(op.status(id,"owner").error=="operation_interrupted")
            s.files["/proc/42/stat"]=nil
            assert(op.status(id,"owner").error=="operation_interrupted")
        ''')

    def test_completed_results_survive_another_owner_and_still_deduplicate(self):
        self.lua.execute('''
            op.submit(request,"192.0.2.1","first");op.work(id)
            request.operation_id=other;request.revision=f.backend.data().revision
            op.submit(request,"192.0.2.2","second")
            assert(op.status(id,"first").phase=="succeeded")
            fails("operation_unknown",function()op.status(id,"second")end)
            request.operation_id=id
            local n=#s.commands
            assert(op.submit(request,"192.0.2.1","first").phase=="succeeded")
            assert(#s.commands==n)
            fails("forbidden",function()op.submit(request,"192.0.2.2","second")end)
            op.work(other)
            assert(op.status(id,"first").phase=="succeeded")
            assert(op.status(other,"second").phase=="succeeded")
        ''')

    def test_completed_receipts_expire_and_are_count_bounded(self):
        self.lua.execute('''
            for n=1,36 do
                request.operation_id=string.format("%032x",n)
                request.revision=f.backend.data().revision
                op.submit(request,"192.0.2.1","owner");op.work(request.operation_id)
            end
            local ledger=require("luci.model.ocserv_easy.operation_store").read()
            assert(#ledger.completed==32)
            fails("operation_unknown",function()op.status(string.format("%032x",1),"owner")end)
            assert(op.status(string.format("%032x",35),"owner").phase=="succeeded")
            clock=1901
            fails("operation_unknown",function()op.status(string.format("%032x",35),"owner")end)
            fails("operation_unknown",function()op.status(string.format("%032x",36),"owner")end)
            request.operation_id=other;request.revision=f.backend.data().revision
            op.submit(request,"192.0.2.1","owner")
            assert(#require("luci.model.ocserv_easy.operation_store").read().completed==0)
        ''')

    def test_settings_plan_cannot_authorize_a_different_draft(self):
        self.lua.execute('''
            local data=f.backend.data();local settings=data.settings;local original_port=settings.port
            settings.port="4444"
            local plan=f.backend.action({action="settings_plan",settings=settings,revision=data.revision},"192.0.2.1")
            settings.port="4445"
            fails("stale_revision",function()
                f.backend.action({action="settings",settings=settings,revision=data.revision,
                    impact_token=plan.impact_token,allow_restart=true},"192.0.2.1")
            end)
            assert(f.backend.data().settings.port==original_port)
            settings.port="4444"
            f.backend.action({action="settings",settings=settings,revision=data.revision,
                impact_token=plan.impact_token,allow_restart=true},"192.0.2.1")
            assert(f.backend.data().settings.port=="4444")
        ''')

    def test_malformed_or_old_receipts_fail_before_execution(self):
        self.lua.execute('''
            for _,raw in ipairs({'{}','{"completed":{ "extra":1 }}','{"completed":[{}]}','{"completed":[],"active":{}}'}) do
                s.files["/var/run/ocserv-easy/operation.json"]=raw
                local n=#s.commands
                fails("operation_state_invalid",function()op.submit(request,"192.0.2.1","owner")end)
                assert(#s.commands==n)
            end
        ''')

    def test_account_secrets_cannot_be_queued(self):
        self.lua.execute('''
            request.action="save_user";request.password="never-persist"
            fails("bad_request",function()op.submit(request,"192.0.2.1","owner")end)
            assert(not s.files["/var/run/ocserv-easy/operation.json"])
        ''')

if __name__ == '__main__':
    unittest.main()
