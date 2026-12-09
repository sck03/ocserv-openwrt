"""Serve the real management UI against the regression suite's in-memory backend."""
from pathlib import Path
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import base64
import json
import argparse
import re
from functools import wraps
from threading import RLock
from urllib.parse import parse_qs, urlsplit

ROOT=Path(__file__).resolve().parents[1]
makefile=(ROOT/'server/openwrt/luci-app-ocserv-easy/Makefile').read_text(encoding='utf-8')
preview_version=re.search(r'^PKG_VERSION:=(.+)$',makefile,re.M).group(1).strip()
from lupa.lua51 import LuaRuntime, lua_type
from lua_json import install
from lua_modules import install_modules
lua=LuaRuntime(unpack_returned_tuples=True)
install(lua)
install_modules(lua)
lua.globals().TEST_TEMPLATE=(ROOT/'server/openwrt/ocserv/files/ocserv.conf.template').read_text(encoding='utf-8')
lua.globals().TEST_BASE64=lambda value:base64.b64encode(value.encode()).decode()
lua.globals().TEST_KEEP_SANDBOX=True
fixture=lua.eval('require("test.server_fixture")')
fixture.reset()
backend=fixture.backend
safe_call=lua.eval('function(fn,...) local ok,result=pcall(fn,...);return ok,result end')
guard_lua=LuaRuntime(unpack_returned_tuples=True)
install(guard_lua)
install_modules(guard_lua)
guard_lua.globals().TEST_TEMPLATE=lua.globals().TEST_TEMPLATE
guard_lua.globals().TEST_GUARD=(ROOT/'server/openwrt/luci-app-ocserv-easy/root/usr/share/ocserv-easy/guard.nft.in').read_text(encoding='utf-8')
guard_fixture=guard_lua.eval('require("test.guard_fixture")')
guard_fixture.reset()
guard_fixture.state().preview=True
guard=guard_fixture.guard
guard_revision=0
guard_worker=None
operation_receipt=None
new_worker=guard_lua.eval('''function()
    local co=coroutine.create(function() require("luci.model.ocserv_easy.guard").work(false) end)
    return function() local ok,err=coroutine.resume(co); if not ok then error(err) end end
end''')

def to_lua(value):
    if isinstance(value,dict):return lua.table_from({k:to_lua(v) for k,v in value.items()})
    if isinstance(value,list):return lua.table_from([to_lua(v) for v in value])
    return value

def to_python(value):
    if lua_type(value)!='table':return value
    keys=list(value.keys())
    if keys and all(isinstance(k,(int,float)) for k in keys):return [to_python(value[i]) for i in range(1,len(keys)+1)]
    return {k:to_python(v) for k,v in value.items()}

resources=ROOT/'server/openwrt/luci-app-ocserv-easy/htdocs/luci-static/resources/ocserv-easy'
def data(status=False):
    value=to_python(backend.summary() if status else backend.data())
    if not status:value['ui_version']=preview_version
    value['guard']=to_python(guard.status('192.168.19.2',False))
    if not status:value['revision']+='-guard-'+str(guard_revision)
    return value

request_lock = RLock()
def serialized(handler):
    @wraps(handler)
    def invoke(*args, **kwargs):
        with request_lock:
            return handler(*args, **kwargs)
    return invoke

class Handler(BaseHTTPRequestHandler):
    def send(self,body,mime='application/json',status=200):
        raw=body if isinstance(body,bytes) else body.encode()
        self.send_response(status);self.send_header('Content-Type',mime);self.send_header('Content-Length',str(len(raw)));self.send_header('Cache-Control','no-store');self.end_headers();self.wfile.write(raw)
    @serialized
    def do_GET(self):
        parts=urlsplit(self.path)
        if parts.path in ('/drafts.js','/dialogs.js','/operations.js','/app.js','/accounts.js','/account_views.js','/settings.js','/guard.js','/export.js','/table.js','/maintenance.js','/dom.js','/messages.js','/api.js','/resources.js','/style.css'):
            self.send((resources/parts.path[1:]).read_bytes(),'text/javascript; charset=utf-8' if parts.path.endswith('.js') else 'text/css; charset=utf-8');return
        if parts.path in ('/easy/data','/easy/status'):
            self.send(json.dumps({'ok':True,'data':data(status=parts.path.endswith('/status'))}));return
        if parts.path=='/easy/client-status':
            value=to_python(backend.client_status())
            value['revision']+='-guard-'+str(guard_revision)
            self.send(json.dumps({'ok':True,'data':value}));return
        if parts.path=='/easy/guard-status':
            self.send(json.dumps({'ok':True,'data':to_python(guard.status('192.168.19.2'))}));return
        if parts.path=='/easy/online':
            self.send(json.dumps({'ok':True,'data':to_python(backend.status())}));return
        if parts.path=='/easy/operation':
            operation_id=parse_qs(parts.query).get('id',[''])[0]
            if not operation_receipt or operation_receipt['id']!=operation_id:
                self.send(json.dumps({'ok':False,'error':'operation_unknown'}),status=404);return
            self.send(json.dumps({'ok':True,'data':operation_receipt}));return
        if parts.path=='/easy/guard-log':
            logs=guard_lua.eval('require("luci.model.ocserv_easy.guard_log").read')()
            self.send(json.dumps({'ok':True,'data':to_python(logs)}));return
        if parts.path=='/easy/proxy-status':
            result=guard_lua.eval('require("luci.model.ocserv_easy.backend").proxy_status')()
            self.send(json.dumps({'ok':True,'data':to_python(result)}));return
        if parts.path!='/':self.send('{}',status=404);return
        lang=parse_qs(parts.query).get('lang',['zh-cn'])[0]
        opts=json.dumps({'base':'/easy','token':'local-preview-only','language':lang,'writable':True})
        self.send('''<!doctype html><html lang="zh"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>岚序 Lansyra 管理页预览</title>
<style>body{margin:0;background:#f5f7fa;font:15px/1.5 -apple-system,BlinkMacSystemFont,"Segoe UI",sans-serif;color:#24354b}nav{background:#243850;color:white;padding:15px 32px}main{padding:22px 32px}button{padding:6px 13px;border:1px solid #c8d2df;background:#fff;color:#294666;font:inherit}input,select,textarea{border:1px solid #c8d2df;border-radius:5px;padding:7px 9px;background:#fff;color:#24354b;font:inherit}.cbi-button-apply,.cbi-button-add{background:#275eaa;color:white;border-color:#275eaa}.cbi-button-remove{color:#a13929}.demo{float:right;color:#d4e4fb;font-size:13px}summary{cursor:pointer;margin:24px 0 18px;font-weight:600}</style>
<link rel="stylesheet" href="/style.css"><nav>OpenWrt · VPN / 岚序 Lansyra <span class="demo">界面预览 · 模拟数据 / Preview · Simulated data</span></nav><main><div id="ocserv-easy"></div></main>
<script id="ocserv-easy-options" type="application/json">'''+opts+'''</script><script src="/table.js" defer></script><script src="/maintenance.js" defer></script><script src="/dom.js" defer></script><script src="/messages.js" defer></script><script src="/api.js" defer></script><script src="/resources.js" defer></script><script src="/accounts.js" defer></script><script src="/account_views.js" defer></script><script src="/settings.js" defer></script><script src="/guard.js" defer></script><script src="/export.js" defer></script><script src="/drafts.js" defer></script><script src="/dialogs.js" defer></script><script src="/operations.js" defer></script><script src="/app.js" defer></script></html>''','text/html; charset=utf-8')
    @serialized
    def do_POST(self):
        global guard_revision,guard_worker,operation_receipt
        size=int(self.headers.get('Content-Length','0'))
        if size>65536:self.send('{}',status=400);return
        fields=parse_qs(self.rfile.read(size).decode())
        if fields.get('token')!=['local-preview-only']:self.send('{}',status=403);return
        if self.path=='/easy/download':
            try:
                content,filename=backend.export(fields.get('kind',[''])[0],fields.get('server',[''])[0],fields.get('platform',['windows'])[0])
                raw=content.encode()
                self.send_response(200)
                self.send_header('Content-Type','application/octet-stream')
                self.send_header('Content-Disposition','attachment; filename="'+filename+'"')
                self.send_header('Content-Length',str(len(raw)))
                self.send_header('Cache-Control','no-store')
                self.end_headers();self.wfile.write(raw)
            except Exception:
                self.send('Invalid export','text/plain',400)
            return
        if self.path!='/easy/action':self.send('{}',status=404);return
        payload=json.loads(fields.get('payload',['{}'])[0])
        if payload.get('revision')!=data()['revision']:
            self.send(json.dumps({'ok':False,'error':'stale_revision'}),status=409);return
        if payload.get('action')=='guard':
            command=payload.get('command')
            try:
                result=to_python(guard.begin(command,'192.168.19.2',payload.get('token')))
                if command in ('enable','disable'):
                    guard_worker=new_worker();guard_worker();guard_revision+=1
                elif command=='confirm' and guard_worker:
                    guard_worker();guard_worker=None
                self.send(json.dumps({'ok':True,'data':result}))
            except Exception:
                self.send(json.dumps({'ok':False,'error':'internal_error'}),status=400)
            return
        payload['revision']=backend.data()['revision']
        ok,result=safe_call(backend.action,to_lua(payload))
        result=to_python(result)
        if payload.get('background'):
            operation_receipt={'id':payload['operation_id'],'phase':'succeeded' if ok else 'failed'}
            operation_receipt['result' if ok else 'error']=result if ok else result.get('code','internal_error')
            self.send(json.dumps({'ok':True,'data':operation_receipt}));return
        self.send(json.dumps({'ok':True,'data':result} if ok else {'ok':False,'error':result.get('code','internal_error')}),status=200 if ok else 400)
    def log_message(self,*args):pass

parser=argparse.ArgumentParser()
parser.add_argument('--port',type=int,default=22881)
parser.add_argument('--proxy',choices=('openclash','nikki','momo'),default='openclash')
args=parser.parse_args()
if args.proxy!='openclash':guard_fixture.use_proxy(args.proxy)
ThreadingHTTPServer(('127.0.0.1',args.port),Handler).serve_forever()
