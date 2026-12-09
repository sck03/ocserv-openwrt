/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "route_runtime.h"
#include <stdlib.h>
#include <string.h>

typedef struct { J *spec,*entries,*rules,*routes,*found; } Routing;
static const char *state_path(RouteRuntime *runtime) { return runtime->state_path ? runtime->state_path : "/var/run/ocserv-access/routes.json"; }
static int execute(RouteRuntime *runtime,const char *const args[],unsigned timeout,Text *output) {
    if(runtime->execute) return runtime->execute(args,timeout,output,runtime->context);
    CommandOptions options={.timeout_ms=timeout,.limit=1024*1024}; return command_run(args,&options,output);
}
static J *read_rows(RouteRuntime *runtime,const char *kind,const char *table,Error *error) {
    const char *args[]={"/sbin/ip","-N","-j","-4",kind,"show",table ? "table" : NULL,table,NULL}; Text output={0};
    int code=execute(runtime,args,3000,&output);
    if(code && table) {
        text_free(&output); args[7]="all"; code=execute(runtime,args,3000,&output);
        Error parse={0}; J *all=code==0 ? parse_json(output.data,output.length,false,&parse) : NULL; text_free(&output);
        bool absent=array_limit(all,8192); uint64_t selected=0; (void)decimal(table,UINT32_MAX,&selected);
        for(size_t i=0;absent && i<json_object_array_length(all);i++) {
            J *row=json_object_array_get_idx(all,i),*value=member(row,"table"); uint64_t number=0;
            if(!json_object_is_type(row,json_type_object)) absent=false;
            else if(json_object_is_type(value,json_type_int)) number=json_object_get_uint64(value);
            else if(string_value(value)) {
                if(!decimal(string_value(value),UINT32_MAX,&number) && !field_eq(row,"table","main") && !field_eq(row,"table","local") && !field_eq(row,"table","default")) absent=false;
            } else if(value) absent=false;
            if(number==selected) absent=false;
        }
        json_object_put(all);
        if(absent) return json_object_new_array();
        fail(error,"access_route_conflict"); return NULL;
    }
    Error parse={0}; J *rows=code==0 ? parse_json(output.data,output.length,false,&parse) : NULL; text_free(&output);
    if(!array_limit(rows,8192)) { json_object_put(rows); fail(error,"access_route_conflict"); return NULL; }
    return rows;
}
static void routing_free(Routing *routing) {
    json_object_put(routing->spec); json_object_put(routing->entries); json_object_put(routing->rules); json_object_put(routing->routes); json_object_put(routing->found); memset(routing,0,sizeof(*routing));
}
static bool routing_read(RouteRuntime *runtime,Routing *routing,Error *error) {
    memset(routing,0,sizeof(*routing)); File file={0};
    if(!file_read(state_path(runtime),4096,&file,error)) return false;
    if(file.exists) {
        Error parse={0}; routing->spec=parse_json(file.data,file.length,false,&parse);
        if(!routing->spec) { file_free(&file); return fail(error,"access_state_invalid"); }
        routing->entries=route_entries(routing->spec,error);
    } else routing->entries=json_tokener_parse("{\"rules\":[],\"routes\":[]}");
    file_free(&file); if(!routing->entries) goto failed;
    routing->rules=read_rows(runtime,"rule",NULL,error); if(!routing->rules) goto failed;
    routing->routes=json_object_new_array();
    const char *tables[]={"177","187"};
    for(size_t i=0;i<2;i++) {
        J *rows=read_rows(runtime,"route",tables[i],error); if(!rows) goto failed;
        for(size_t j=0;j<json_object_array_length(rows);j++) {
            J *row=json_object_array_get_idx(rows,j),*table=member(row,"table");
            bool valid=json_object_is_type(row,json_type_object) && (!table || str_eq(json_object_get_string(table),tables[i]));
            if(!valid) { json_object_put(rows); fail(error,"access_route_conflict"); goto failed; }
            put_int(row,"table",i ? 187 : 177); json_object_array_add(routing->routes,json_object_get(row));
        }
        json_object_put(rows);
    }
    routing->found=routes_owned(routing->spec,routing->rules,routing->routes,error);
    if(!routing->found) goto failed;
    return true;
failed:
    routing_free(routing); return false;
}
static bool found_row(J *found,J *row,bool rule) {
    char *key=route_key(row,rule); bool found_value=member(member(found,rule ? "rule" : "route"),key)!=NULL; free(key); return found_value;
}
static const char *value(J *row,const char *key) { return json_object_get_string(member(row,key)); }
static bool command(RouteRuntime *runtime,const char *kind,const char *operation,J *row,Error *error) {
    const char *args[24]={"/sbin/ip","-4",kind,operation}; size_t count=4;
    if(!strcmp(kind,"rule")) {
        args[count++]="priority"; args[count++]=value(row,"priority"); args[count++]="from"; args[count++]=value(row,"src");
        if(member(row,"dst")) { args[count++]="to"; args[count++]=value(row,"dst"); }
    } else {
        if(member(row,"type")) args[count++]=value(row,"type");
        args[count++]=value(row,"dst");
        const char *fields[]={"gateway","dev","prefsrc","metric"},*names[]={"via","dev","src","metric"};
        for(size_t i=0;i<4;i++) if(member(row,fields[i])) { args[count++]=names[i]; args[count++]=value(row,fields[i]); }
    }
    args[count++]="table"; args[count++]=member(row,"table") ? value(row,"table") : "177"; args[count]=NULL;
    return execute(runtime,args,8000,NULL)==0 || fail(error,"access_apply_failed");
}
bool routes_clear(RouteRuntime *runtime,Error *error) {
    File source={0}; if(!file_read(state_path(runtime),4096,&source,error)) return false;
    bool exists=source.exists; file_free(&source); if(!exists) return true;
    Routing routing={0}; if(!routing_read(runtime,&routing,error)) return false;
    bool ok=true;
    for(size_t kind=0;ok && kind<2;kind++) {
        J *rows=member(routing.entries,kind ? "routes" : "rules");
        for(size_t i=0;ok && i<json_object_array_length(rows);i++) {
            J *row=json_object_array_get_idx(rows,i);
            if(found_row(routing.found,row,kind==0)) ok=command(runtime,kind ? "route" : "rule","del",row,error);
        }
    }
    if(ok) ok=file_remove(state_path(runtime),false,error);
    routing_free(&routing); return ok;
}
bool routes_apply(RouteRuntime *runtime,J *settings,const char *device,const char *address,Error *error) {
    Routing routing={0}; if(!routing_read(runtime,&routing,error)) return false;
    bool ok=routes_preemptions(routing.rules,error); J *spec=ok ? route_spec(settings,device,address,error) : NULL;
    J *entries=spec ? route_entries(spec,error) : NULL;
    if(!entries) { json_object_put(spec); routing_free(&routing); return false; }
    bool same=json_object_equal(spec,routing.spec),complete=same;
    for(size_t kind=0;kind<2;kind++) {
        J *rows=member(entries,kind ? "routes" : "rules");
        for(size_t i=0;i<json_object_array_length(rows);i++) if(!found_row(routing.found,json_object_array_get_idx(rows,i),kind==0)) complete=false;
    }
    if(!complete) {
        ok=runtime->gate && runtime->gate(runtime->context,error);
        if(!ok) fail(error,"access_apply_failed");
        if(ok && routing.spec && !same) {
            ok=routes_clear(runtime,error);
            if(ok) { json_object_put(routing.found); routing.found=json_tokener_parse("{\"rule\":{},\"route\":{}}"); }
        }
        if(ok) ok=file_json_write(state_path(runtime),spec,4096,error);
        /* Routes precede source rules; no partially installed rule can redirect
         * an authorized binding while the caller's gate is closed. */
        for(size_t kind=0;ok && kind<2;kind++) {
            J *rows=member(entries,kind ? "rules" : "routes");
            for(size_t i=0;ok && i<json_object_array_length(rows);i++) {
                J *row=json_object_array_get_idx(rows,i);
                if(!found_row(routing.found,row,kind!=0)) ok=command(runtime,kind ? "rule" : "route","add",row,error);
            }
        }
    }
    json_object_put(spec); json_object_put(entries); routing_free(&routing); return ok;
}
