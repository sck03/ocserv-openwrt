"""Differential contract checks while moving the router's policies into C."""
import argparse
import copy
import json
import os
from pathlib import Path
import random
import subprocess
from lupa.lua51 import LuaRuntime
from lua_modules import install_modules

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--probe', type=Path, required=True)
args = parser.parse_args()
lua = LuaRuntime(unpack_returned_tuples=True)
install_modules(lua)
for name in ('logic', 'access', 'capacity', 'bandwidth'):
    lua.execute('package.preload[...] = assert(loadstring(select(2,...)))', 'ocserv.' + name,
                (ROOT / 'server/openwrt/ocserv/files/lua' / (name + '.lua')).read_text(encoding='utf8'))
logic = lua.eval('require("ocserv.logic")')
lua.execute('package.preload[...] = assert(loadstring(select(2,...)))', 'luci.model.ocserv_easy.firewall',
            (ROOT / 'server/openwrt/luci-app-ocserv-easy/luasrc/model/ocserv_easy/firewall.lua').read_text(encoding='utf8'))
oracle = lua.eval('''function(method,input)
    local logic=require "ocserv.logic"
    local ok,result=pcall(function()
        if method=="settings" then
            local settings,dns,routes=logic.validate_settings(input)
            return {settings=settings,dns=dns,routes=routes}
        elseif method=="users" then return logic.public_users(input)
        elseif method=="passwd" then return logic.passwd(input)
        elseif method=="defaults" then return logic.defaults
        elseif method=="capacity" then return require("ocserv.capacity").describe(input)
        elseif method=="bandwidth" then return require("ocserv.bandwidth").plan(input)
        elseif method=="revision" then return logic.revision(unpack(input))
        elseif method=="render" then return logic.render(input.template,input.extra,input.config,input.dns,input.routes,{domain=input.domain})
        elseif method=="profile" then return require("ocserv.access").profile(input.settings,input.user,input.dns)
        elseif method=="nft" then return require("ocserv.access").nft(input.settings,input.device)
        elseif method=="firewall" then return require("luci.model.ocserv_easy.firewall").sections(input)
        elseif method=="standard_auth" then return logic.standard_auth(input.runtime)
        elseif method=="change_user" then
            local users,revoke=logic.change_user(input.users,input.request,function() return "$6$fixtureSalt$"..string.rep("a",86) end)
            return {users=users,revoke=revoke or false}
        elseif method=="url" then
            logic.require(logic.text(input,512),"invalid_url")
            if not input:find("://",1,true) then input="https://"..input end
            local url,host=logic.url(input);logic.require(url,"invalid_url")
            return {url,host}
        end
    end)
    return ok,result
end''')

def py(value, array=False):
    if hasattr(value, 'items'):
        keys = list(value.keys())
        if array or (keys and all(isinstance(k, int) for k in keys)):
            return [py(value[i], array=False) for i in range(1, len(keys)+1)]
        return {key: py(item, key in ('dns', 'routes', 'users', 'device')) for key, item in value.items()}
    return value

def lu(value):
    if isinstance(value, dict): return lua.table_from({key: lu(item) for key,item in value.items()})
    if isinstance(value, list): return lua.table_from([lu(item) for item in value])
    return value

cases=[]
def add(method, value): cases.append((method, copy.deepcopy(value)))
defaults=py(logic.defaults)
baseline=dict(defaults,dns=['10.77.0.1'],routes=[],route_mode='all')
add('defaults',{})
add('settings',baseline)
bad_values=['','0','1','-1','999999999999999999999999','00','01',1,False,[],{},'a\nb']
for field in defaults:
    for value in bad_values:
        candidate=dict(baseline);candidate[field]=value;add('settings',candidate)
for field, values in {
    'ip6addr':['fd77::/64','fd77::1/64','fe80::/64','::/64','2001:db8::/112'],
    'dns':[['::1'],['fd77::1'],['::ffff:192.0.2.1'],['10.77.0.1','010.77.0.1'],['fd77::1','fd77:0:0:0:0:0:0:1'],[],{}],
    'easy_public_url':['https://10.77.0.1','https://[fd77::1]','https://a.example:65536','https://a.example/path'],
}.items():
    for value in values:
        candidate=dict(baseline);candidate[field]=value;add('settings',candidate)
for route in ['0.0.0.0/0','0.0.0.0/32','10.0.0.0/8','10.0.0.1/8','::/0','fd77::/64','fd77::1/128','fd77::1/64','bad','10.0.0.0/33']:
    add('settings',dict(baseline,route_mode='split',routes=[route,route],ip6addr='fd77::/64'))
rng=random.Random(20261209)
for _ in range(1000):
    candidate=dict(baseline,max_clients=str(rng.randrange(1,4097)),max_same='1')
    candidate['netmask']=str(rng.randrange(8,31))
    candidate['ipaddr']=rng.choice(['10.0.0.0','10.77.0.0','192.168.19.0'])
    candidate['download_kbps']=str(rng.randrange(0,1000001))
    candidate['budget_download_kbps']=str(rng.randrange(0,1000001))
    add('settings',candidate)
    add('bandwidth',candidate)
for mode in ['auto','gateway','invalid']:
    for gateway in ['192.168.19.1','192.168.19.0','192.168.20.1','']:
        add('settings',dict(baseline,account_policy='1',home_network='192.168.19.0/24',direct_gateway=gateway,
                            direct_dns='192.168.19.1',proxy_mode=mode,proxy_gateway='192.168.19.2',proxy_dns='192.168.19.2'))
hashed='$6$fixtureSalt$'+'a'*86
for field,values in {'name':['employee','','bad:name',{},False], 'group':['*','','bad:group','a,,b,',{},False],
                     'access':['direct','proxy','invalid',{},False], 'password':[hashed,'!'+hashed,'!!'+hashed,'plain',{},False,'$6$a$bad tail']}.items():
    for value in values:
        user=dict(id='fixture',name='employee',group='*',access='direct',password=hashed);user[field]=value
        add('users',[user]);add('passwd',[user])
add('passwd',[dict(name='employee',password=hashed)]*2)
for value in ['vpn.example','https://VPN.example:443/','https://[2001:db8::1]:10443','https://a.example/path',
              'http://a.example','https://01.2.3.4','https://a.example:','https://a.example:000443','https://a.example//','https://[::1]/']:
    add('url',value)
for values in [[],[''],['\0'],['abc','\0','def'],['a'*65537,'xyz'],['中文']]: add('revision',values)
add('revision',['0123456789abcdef01234567','false','true','false','1:a','1:x','3:dns','1:1','7:1.1.1.1','6:routes','1:0'])
template=(ROOT/'server/openwrt/ocserv/files/ocserv.conf.template').read_text(encoding='utf8')
render=dict(template=template,extra='',config=defaults,dns=[{'ip':'10.77.0.1'}],routes=[],domain='lan')
add('render',render)
for directive in ['auth','server-cert','split-dns','tunnel-all-dns','rx-data-per-sec','tx-data-per-sec','max-clients','config-per-user','[vhost:test]','device','default-domain']:
    for limited in ['0','1000']:
        for accounts in ['0','1']:
            candidate=dict(render,extra=directive+' = x',config=dict(defaults,budget_upload_kbps=limited,account_policy=accounts))
            add('render',candidate)
for domain in ['','lan','bad domain','bad\nname']:
    add('render',dict(render,domain=domain))
for text in ['auth = "plain[passwd=/var/etc/ocpasswd]"','auth = "plain[passwd=/other]"','',
             'auth = "plain[passwd=/var/etc/ocpasswd]"\nauth = "plain[passwd=/var/etc/ocpasswd]"',
             '#auth = "plain[passwd=/var/etc/ocpasswd]"',' auth = "plain[passwd=/var/etc/ocpasswd]" \n']:
    add('standard_auth',dict(runtime=text))
for gateway in ['auto','gateway']:
    for account_policy in ['0','1']:
        for udp in ['0','1']:
            settings=dict(defaults,account_policy=account_policy,home_network='192.168.19.0/24',direct_gateway='192.168.19.1',direct_dns='192.168.19.1',proxy_mode=gateway,proxy_gateway='192.168.19.2',proxy_dns='192.168.19.2',udp=udp)
            add('firewall',settings)
            for mode in ['direct','proxy']:
                add('profile',dict(settings=settings,user={'access':mode},dns=[{'ip':'10.77.0.1'}]))
            if account_policy=='1':
                for device in ['br-lan','eth0.1','vpns0','x;bad','', 'a'*16]: add('nft',dict(settings=settings,device=device))
user=dict(id='cfg123',name='alice',group='*',password=hashed,access='direct')
request=dict(action='save_user',id='cfg123',name='alice',group='*',enabled=True,password='',access='direct')
for field,values in {'name':['alice','bob','bad:name',False], 'group':['*','group','bad:group'], 'enabled':[True,False,1], 'password':['','short','longpassword',False], 'access':['direct','proxy','invalid']}.items():
    for value in values: add('change_user',dict(users=[user],request=dict(request,**{field:value})))
add('change_user',dict(users=[user],request=dict(action='delete_user',id='cfg123')))
add('change_user',dict(users=[],request=dict(request,id='',password='longpassword')))

payload=''.join(json.dumps(dict(method=method,input=value),ensure_ascii=True)+'\n' for method,value in cases)
process=subprocess.run([str(args.probe.resolve())],input=payload,text=True,encoding='utf8',capture_output=True,check=True)
actual=[json.loads(line) for line in process.stdout.splitlines()]
assert len(actual)==len(cases)
errors=[]
for index,((method,value),result) in enumerate(zip(cases,actual)):
    ok,expected=oracle(method,lu(value))
    expected={'ok':True,'data':py(expected,method in ('users','url'))} if ok else {'ok':False,'error':expected['code']}
    if result!=expected: errors.append({'case':index,'method':method,'input':value,'expected':expected,'actual':result})
if errors:
    print(json.dumps(errors[:12],indent=2,ensure_ascii=False))
    raise SystemExit(f'{len(errors)} contract differences')
print(json.dumps({'passed':len(cases),'boundary':'Native C policy executable compared against current Lua policy; no router writes'}))
