"""Exercise actual controller ACL decisions before privileged backend actions."""
import json
from pathlib import Path
from lua_modules import install_modules
from lupa.lua51 import LuaRuntime

ROOT = Path(__file__).resolve().parents[1]
lua = LuaRuntime(unpack_returned_tuples=True)
install_modules(lua)
model = ROOT / "server/openwrt/luci-app-ocserv-easy/luasrc/model/ocserv_easy"
lua.execute('package.preload[...] = assert(loadstring(select(2,...)))',
            "ocserv.logic", (ROOT / "server/openwrt/ocserv/files/lua/logic.lua").read_text(encoding="utf-8"))
lua.execute('package.preload[...] = assert(loadstring(select(2,...)))',
            "ocserv.proxy_registry", (ROOT / "server/openwrt/ocserv/files/lua/proxy_registry.lua").read_text(encoding="utf-8"))
lua.execute('''
permissions={ocserv=true}; payload={action="settings",api_version=9}; raw="fixture"; calls=0
package.loaded["luci.dispatcher"]={context={authsession="fixture"}}
package.loaded["luci.util"]={ubus=function(_,_,request)return {access=permissions[request.object]==true}end}
package.loaded["luci.http"]={
    header=function()end, prepare_content=function()end,
    formvalue=function()return raw end, getenv=function()return "192.168.19.2"end,
    status=function(code)response_code=code end,write_json=function(value)reply=value end
}
package.loaded["luci.jsonc"]={parse=function()return payload end}
package.loaded["luci.model.ocserv_easy.backend"]={action=function()calls=calls+1;return {effect="checked"}end}
''')
controller = ROOT / "server/openwrt/luci-app-ocserv-easy/luasrc/controller/ocserv_easy.lua"
lua.execute(controller.read_text(encoding="utf-8"))
lua.execute('''
local action=package.loaded["luci.controller.ocserv_easy"].action
action();assert(response_code==403 and reply.error=="forbidden" and calls==0)
permissions.firewall=true;action();assert(reply.error=="forbidden" and calls==0)
permissions.openclash=true;action();assert(reply.error=="forbidden" and calls==0)
permissions.nikki=true;action();assert(reply.error=="forbidden" and calls==0)
permissions.momo=true;action();assert(reply.ok and calls==1)
permissions.nikki=false;permissions.momo=false
payload.action="guard";action();assert(reply.error=="forbidden" and calls==1)
permissions.dhcp=true;action();assert(reply.error=="forbidden" and calls==1)
permissions.openclash=true;action();assert(reply.error=="forbidden" and calls==1)
permissions.nikki=true;action();assert(reply.error=="forbidden" and calls==1)
permissions.momo=true;action();assert(reply.ok and calls==2)
permissions.ocserv=false;action();assert(reply.error=="forbidden" and calls==2)
permissions.ocserv=true;payload.action="settings"
raw='{"settings":{"dns":["1.1.1.1",null]}}'
action();assert(reply.error=="bad_request" and calls==2)
raw='{"settings":{"routes":["192.168.19.0/24",null]}}'
action();assert(reply.error=="bad_request" and calls==2)
raw='{"password":"null","enabled":false}'
action();assert(reply.ok and calls==3)
payload.api_version=1;action();assert(reply.error=="interface_mismatch" and calls==3)
payload.api_version=2;action();assert(reply.error=="interface_mismatch" and calls==3)
payload.api_version=3;action();assert(reply.error=="interface_mismatch" and calls==3)
payload.api_version=4;action();assert(reply.error=="interface_mismatch" and calls==3)
payload.api_version=nil;action();assert(reply.error=="interface_mismatch" and calls==3)
''')
lua.execute("""
local backend=package.loaded["luci.model.ocserv_easy.backend"]
backend.export=function()error({code="ca_certificate_mismatch"})end
package.loaded["luci.controller.ocserv_easy"].download()
assert(response_code==400 and reply.ok==false and reply.error=="ca_certificate_mismatch")
backend.export=function()error("sensitive raw failure")end
package.loaded["luci.controller.ocserv_easy"].download()
assert(reply.error=="internal_error")
""")
lua.execute('''
package.loaded["luci.model.ocserv_easy.backend"]=nil
package.preload["luci.model.ocserv_easy.backend"]=function()error("read loaded write backend")end
local reads=0
local function projection()reads=reads+1;return {}end
package.loaded["luci.model.ocserv_easy.state_reader"]={data=projection,client_status=projection,status=projection,summary=projection}
package.loaded["luci.model.ocserv_easy.guard"]={status=function()return {}end}
local controller=package.loaded["luci.controller.ocserv_easy"]
for _,name in ipairs({"data","client_status","online","status"}) do
    controller[name]();assert(reply.ok and not package.loaded["luci.model.ocserv_easy.backend"])
end
assert(reads==4)
''')
print(json.dumps({"passed": 25, "boundary": "Actual LuCI controller; simulated session ACL and backend"}))
