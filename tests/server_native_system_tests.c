/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "journal.h"
#include "config.h"
#include "occtl.h"
#include "session_store.h"
#include "route_runtime.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static char workspace[512]; static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"check failed at %s:%d: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
static char *resolve(const char *name,void *context) {
    if(strcmp(name,"first") && strcmp(name,"second")) return NULL;
    Text path={0}; text_format(&path,"%s/%s",(const char *)context,name); return text_take(&path);
}
static bool reject(const char *data,size_t size,void *context) { (void)data; (void)size; (void)context; return false; }
static bool accept_row(J *row,void *context) { size_t *count=context; (*count)++; return json_object_is_type(row,json_type_object); }
static bool expect_occtl_row(J *row,void *context) {
    size_t *count=context;
    (*count)++;
    return json_object_get_int(member(row,"ID"))==7 && field_eq(row,"Username","test-user") && !member(row,"Routes");
}
static void test_stream(void) {
    const char *input=" [ {\"x\":\"escape \\\" braces } ]\"}, {\"y\":[{\"z\":1}]} ] \n";
    for(size_t chunk=1;chunk<=strlen(input);chunk++) {
        size_t count=0; RowStream stream={.limit=2,.consume=accept_row,.context=&count};
        for(size_t offset=0;offset<strlen(input);offset+=chunk) {
            size_t remaining=strlen(input)-offset; CHECK(rows_write(input+offset,remaining<chunk ? remaining : chunk,&stream));
        }
        CHECK(rows_finish(&stream) && count==2); rows_free(&stream);
    }
    const char *occtl_rows[]={
        "{\"ID\":7,\"Username\":\"test-user\",\"Routes\":[],\"Routes\":\"defaultroute\",\"No-routes\":[]}",
        "{\"ID\":7,\"Username\":\"test-user\",\"Routes\":[\"192.0.2.0/24\"]}"
    };
    Error error={0};
    CHECK(!parse_json(occtl_rows[0],strlen(occtl_rows[0]),false,&error) && error.code);
    for(size_t i=0;i<sizeof(occtl_rows)/sizeof(occtl_rows[0]);i++) {
        size_t count=0; RowStream stream={.limit=1,.consume=expect_occtl_row,.context=&count};
        CHECK(rows_write("[",1,&stream));
        for(const char *p=occtl_rows[i];*p;p++) CHECK(rows_write(p,1,&stream));
        CHECK(rows_write("]",1,&stream) && rows_finish(&stream) && count==1);
        rows_free(&stream);
    }
    const char *invalid[]={"[{},]","[null]","[{}]x","[{\"x\":null}]","[{\"x\":1,\"x\":2}]","[{}","[{},{}]",
        "[{\"Routes\":[],\"ID\":7,\"ID\":8,\"Routes\":\"defaultroute\"}]",
        "[{\"Username\":\"a\",\"\\u0055sername\":\"b\",\"Routes\":[]}]",
        "[{\"extra\":{\"Routes\":[],\"Routes\":\"defaultroute\"}}]",
        "[{\"Routes\":[,],\"Routes\":\"defaultroute\"}]",
        "[{\"Routes\":null,\"Routes\":\"defaultroute\"}]"};
    for(size_t i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++) {
        size_t count=0; RowStream stream={.limit=1,.consume=accept_row,.context=&count};
        CHECK(!rows_write(invalid[i],strlen(invalid[i]),&stream) || !rows_finish(&stream)); rows_free(&stream);
    }
}
static int helper(const char *name) {
    if(!strcmp(name,"echo")) { fputs("native command\n",stdout); return 0; }
    if(!strcmp(name,"closed")) { close(1); close(2); delay_ms(600); return 7; }
    if(!strcmp(name,"flood")) { char data[4096]; memset(data,'x',sizeof(data)); for(;;) if(write(1,data,sizeof(data))<0) return 0; }
    if(!strcmp(name,"descendant")) { if(!fork()) { delay_ms(1000); _exit(0); } return 0; }
    return 3;
}
static int inherited_fd_closed(void *context) {
    int fd=*(const int *)context; errno=0;
    return fcntl(fd,F_GETFD)<0 && errno==EBADF ? 0 : 1;
}
static void test_json(void) {
    const char *invalid[]={"{\"x\":1,\"x\":2}","{\"x\":1,\"\\u0078\":2}","{\"x\\u0000y\":1}","{\"a\":[null]}","{\"a\":NaN}","{\"a\":Infinity}","{\"a\":1}garbage","{\"a\":\"\\u0000\"}","[1,]","{\"x\":1,}",
        "01","-01","+1",".1","1.","1e","1e+","--1","1x","truex","True","FALSE","nullx","1e9999","-1e9999","/*comment*/{}","{\"x\":/*comment*/1}",
        "\"\\v\"","\"\\x41\"","\"\\uD800\"","\"\\uDC00\"","\"\\uD800\\u0041\"","\"\xc0\xaf\"","\"\xe0\x80\xaf\"","\"\xed\xa0\x80\"","\"\xf4\x90\x80\x80\"","\"\x80\""};
    for(size_t i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++) { Error error={0}; J *j=parse_json(invalid[i],strlen(invalid[i]),false,&error); CHECK(!j && error.code); }
    const char *valid[]={"{}","[]","true","false","123","\"test\"","{\"x\":1,\"a\":{\"x\":2}}","[\"null\",{\"ключ\":3}]",
        "\"中文\"","{\"中文\":\"\\uD83D\\uDE00\"}","\"\xf0\x9f\x98\x80\"","-0","-12.3e+4","1E-20","0.0"};
    for(size_t i=0;i<sizeof(valid)/sizeof(valid[0]);i++) {
        Error error={0}; J *j=parse_json(valid[i],strlen(valid[i]),false,&error);
        if(!j || error.code) fprintf(stderr,"valid JSON case %zu (%s), json-c %s: %s\n",i,valid[i],json_c_version(),error.code ? error.code : "no result");
        CHECK(j && !error.code); json_object_put(j);
    }
}
static void test_storage(void) {
    Error error={0}; File value={0}; char *path=resolve("first",workspace);
    CHECK(file_read(path,32,&value,&error) && !value.exists);
    CHECK(file_write(path,"",0,32,&error)); CHECK(file_read(path,32,&value,&error) && value.exists && value.length==0); file_free(&value);
    CHECK(file_write(path,"1234",4,32,&error)); CHECK(file_read(path,4,&value,&error) && value.length==4); file_free(&value);
    CHECK(!file_read(path,3,&value,&error) && str_eq(error.code,"file_too_large")); error.code=NULL;
    CHECK(file_remove(path,false,&error));
    CHECK(!file_remove(path,false,&error)); error.code=NULL;
    CHECK(file_remove(path,true,&error));
    CHECK(symlink("missing",path)==0); CHECK(!file_read(path,32,&value,&error)); CHECK(unlink(path)==0); error.code=NULL;
    CHECK(mkfifo(path,0600)==0); CHECK(!file_read(path,32,&value,&error)); CHECK(unlink(path)==0); error.code=NULL;
    char token[33]; CHECK(random_hex(token,16,&error) && strlen(token)==32); free(path);
}
static void test_journal(void) {
    Error error={0}; Text root={0}; text_format(&root,"%s/journal",workspace);
    Journal journal={.root=root.data,.resolve=resolve,.context=workspace};
    File before={.data="old",.length=3,.exists=true}, after={.data="new",.length=3,.exists=true};
    char *first=resolve("first",workspace), *second=resolve("second",workspace);
    CHECK(file_write(first,before.data,before.length,32,&error)); CHECK(file_write(second,before.data,before.length,32,&error));
    bool begun=journal_begin(&journal,true,&error);
    if(!begun) fprintf(stderr,"journal begin: %s errno=%d\n",error.code,errno);
    CHECK(begun); CHECK(journal_mark(&journal,"service",NULL,&error));
    CHECK(journal_replace(&journal,"first",&before,&after,&error)); CHECK(journal_replace(&journal,"second",&before,&after,&error));
    CHECK(file_write(second,"external",8,32,&error));
    CHECK(!journal_restore(&journal,false,&error) && str_eq(error.code,"rollback_failed"));
    File current={0}; error.code=NULL;
    CHECK(file_read(first,32,&current,&error) && file_equal(&current,&after)); file_free(&current);
    CHECK(file_write(second,after.data,after.length,32,&error)); CHECK(journal_restore(&journal,false,&error));
    CHECK(file_read(first,32,&current,&error) && file_equal(&current,&before)); file_free(&current);
    bool pending; CHECK(journal_pending(&journal,&pending,&error) && pending);
    CHECK(journal_finish(&journal,&error)); CHECK(journal_pending(&journal,&pending,&error) && !pending);
    CHECK(journal_begin(&journal,false,&error)); File absent={0};
    CHECK(journal_replace(&journal,"first",&before,&absent,&error)); CHECK(journal_restore(&journal,false,&error));
    CHECK(file_read(first,32,&current,&error) && file_equal(&current,&before)); file_free(&current); CHECK(journal_finish(&journal,&error));
    CHECK(journal_begin(&journal,false,&error)); CHECK(file_write(first,"later",5,32,&error));
    CHECK(!journal_replace(&journal,"first",&before,&after,&error) && str_eq(error.code,"stale_revision"));
    error.code=NULL; CHECK(journal_finish(&journal,&error));
    CHECK(file_remove(first,false,&error)); CHECK(file_remove(second,false,&error)); CHECK(rmdir(root.data)==0);
    free(first); free(second); text_free(&root);
}
static void test_lock(void) {
    Text path={0}; text_format(&path,"%s/lock",workspace); Error error={0};
    int fd=lease_acquire(path.data,1,1,&error); CHECK(fd>=0);
    pid_t pid=fork(); CHECK(pid>=0);
    if(!pid) { close(fd); Error e={0}; int other=lease_acquire(path.data,1,1,&e); if(other>=0) lease_release(other); _exit(other<0 && str_eq(e.code,"busy") ? 0 : 1); }
    int status; CHECK(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==0);
    lease_release(fd); fd=lease_acquire(path.data,1,1,&error); CHECK(fd>=0); lease_release(fd);
    CHECK(file_remove(path.data,false,&error)); text_free(&path);
}
static void test_commands(const char *exe) {
    const char *args[]={exe,"--helper","echo",NULL}; Text out={0}; CommandOptions options={.timeout_ms=2000};
    CHECK(command_run(args,&options,&out)==0 && !strcmp(out.data,"native command\n")); text_free(&out);
    int inherited=open("/dev/null",O_RDONLY); CHECK(inherited>STDERR_FILENO);
    CommandOptions isolated={.timeout_ms=1000};
    CHECK(process_worker(inherited_fd_closed,&inherited,&isolated,NULL)==0); close(inherited);
    args[2]="flood"; CHECK(command_run(args,&options,&out)==124 && out.length==COMMAND_LIMIT); text_free(&out);
    options.limit=17; CHECK(command_run(args,&options,&out)==124 && out.length==17); text_free(&out);
    options.limit=COMMAND_LIMIT*2; CHECK(command_run(args,&options,&out)==124 && out.length==COMMAND_LIMIT*2); text_free(&out); options.limit=0;
    args[2]="echo"; options.consume=reject; CHECK(command_run(args,&options,NULL)==125); options.consume=NULL;
    options.timeout_ms=150; args[2]="closed"; uint64_t start=monotonic_ms();
    CHECK(command_run(args,&options,NULL)==124 && monotonic_ms()-start<1500);
    args[2]="descendant"; CHECK(command_run(args,&options,NULL)==124);
    const char *missing[]={"/does/not/exist",NULL}; CHECK(command_run(missing,&options,NULL)==127);
}
static void test_config(void) {
    const char *source="config ocserv 'config'\n option port '10443'\n list features 'one'\n list features 'two'\nconfig ocservusers\n option name 'alice'\n";
    File raw={.data=(char *)source,.length=strlen(source),.exists=true}; Error error={0}; Config config={0};
    CHECK(config_open(&config,&error)); CHECK(config_import(&config,"ocserv",&raw,&error));
    CHECK(!strcmp(config_get(&config,"ocserv","config","port",""),"10443"));
    J *rows=config_sections(&config,"ocserv","ocservusers"); CHECK(json_object_array_length(rows)==1); json_object_put(rows);
    CHECK(config_string(&config,"ocserv","config","port","11443",&error));
    CHECK(config_string(&config,"ocserv","new_user",NULL,"ocservusers",&error));
    CHECK(config_string(&config,"ocserv","new_user","name","bob",&error));
    CHECK(config_reorder(&config,"ocserv","new_user",0,&error));
    J *list=json_tokener_parse("[\"alpha\",\"beta\"]"); CHECK(config_set(&config,"ocserv","config","features",list,&error)); json_object_put(list);
    File exported={0}; CHECK(config_export(&config,"ocserv",&exported,&error));
    Config again={0}; CHECK(config_open(&again,&error)); CHECK(config_import(&again,"ocserv",&exported,&error));
    CHECK(!strcmp(config_get(&again,"ocserv","config","port",""),"11443"));
    rows=config_sections(&again,"ocserv",NULL); CHECK(field_eq(json_object_array_get_idx(rows,0),".name","new_user")); json_object_put(rows);
    CHECK(config_delete(&again,"ocserv","new_user",NULL,&error)); CHECK(config_delete(&again,"ocserv","new_user",NULL,&error));
    config_close(&again); config_close(&config); file_free(&exported);
}
typedef struct { unsigned calls,bindings; bool fail; } Revoke;
static bool revoke_bindings(J *rows,void *context,Error *error) {
    Revoke *state=context; state->calls++; state->bindings+=(unsigned)json_object_array_length(rows);
    return !state->fail || fail(error,"fixture_revoke_failed");
}
static void session_fixture(const char *root,const char *name,const char *content) {
    Error error={0}; Text path={0}; text_format(&path,"%s/%s",root,name);
    if(content) CHECK(file_write(path.data,content,strlen(content),512,&error)); else CHECK(file_remove(path.data,true,&error));
    text_free(&path);
}
static void test_sessions(void) {
    Error error={0}; Text root={0}; text_format(&root,"%s/access",workspace); SessionStore store={0}; Revoke revoke={0};
    CHECK(sessions_open(&store,root.data,&error) && store.count==0);
    J *first=json_tokener_parse("{\"id\":\"1\",\"name\":\"alice\",\"index\":\"9\",\"address\":\"10.77.0.2\",\"mode\":\"direct\"}"),*second=json_clone(first);
    put_string(second,"id","2"); put_string(second,"name","bob");
    CHECK(sessions_add(&store,first,&error)); CHECK(sessions_add(&store,second,&error)); CHECK(store.count==2);
    CHECK(!sessions_add(&store,first,&error) && str_eq(error.code,"access_state_invalid")); error.code=NULL;
    J *all=sessions_all(&store,&error); CHECK(all && json_object_array_length(all)==2); json_object_put(all);
    J *selected=json_object_new_array(); json_object_array_add(selected,json_object_get(first));
    CHECK(sessions_remove(&store,selected,revoke_bindings,&revoke,&error)); CHECK(revoke.calls==1 && revoke.bindings==0 && store.count==1); json_object_put(selected);
    CHECK(!sessions_get(&store,"1",&error) && !error.code);
    J *actual=sessions_get(&store,"2",&error); CHECK(actual && json_object_equal(actual,second)); json_object_put(actual);
    selected=json_object_new_array(); json_object_array_add(selected,json_object_get(second)); revoke.fail=true;
    CHECK(!sessions_remove(&store,selected,revoke_bindings,&revoke,&error) && str_eq(error.code,"fixture_revoke_failed")); error.code=NULL;
    CHECK(store.count==1); actual=sessions_get(&store,"2",&error); CHECK(actual); json_object_put(actual);
    /* Interrupted metadata update: rebuild owner index and remove an orphan,
     * without ever invoking the network revoker or an authorization callback. */
    session_fixture(root.data,"owners-dirty","1\n"); session_fixture(root.data,"session-count","0\n");
    session_fixture(root.data,"binding-direct-9-10.77.0.2.owners",NULL);
    session_fixture(root.data,"binding-direct-9-10.77.0.3.owners","99\n"); session_fixture(root.data,"notes","preserve\n");
    CHECK(sessions_open(&store,root.data,&error) && store.count==1 && revoke.calls==2);
    Text path={0}; text_format(&path,"%s/binding-direct-9-10.77.0.3.owners",root.data); File orphan={0};
    CHECK(file_read(path.data,128,&orphan,&error) && !orphan.exists); text_free(&path); file_free(&orphan);
    revoke.fail=false; CHECK(sessions_remove(&store,selected,revoke_bindings,&revoke,&error)); CHECK(store.count==0 && revoke.calls==3 && revoke.bindings==2); json_object_put(selected);
    put_string(first,"id","../invalid"); CHECK(!sessions_add(&store,first,&error) && str_eq(error.code,"access_state_invalid")); error.code=NULL; put_string(first,"id","1");
    session_fixture(root.data,"session-count","8192\n"); CHECK(sessions_open(&store,root.data,&error) && store.count==SESSION_LIMIT);
    CHECK(!sessions_add(&store,first,&error) && str_eq(error.code,"access_state_invalid")); error.code=NULL;
    CHECK(sessions_clear(&store,&error) && store.count==0); CHECK(sessions_add(&store,first,&error));
    session_fixture(root.data,"1.session","malformed\n"); session_fixture(root.data,"owners-dirty","1\n");
    CHECK(!sessions_open(&store,root.data,&error) && str_eq(error.code,"access_state_invalid")); error.code=NULL;
    CHECK(sessions_clear(&store,&error)); session_fixture(root.data,"session-count",NULL); session_fixture(root.data,"notes",NULL);
    CHECK(rmdir(root.data)==0); text_free(&root); json_object_put(first); json_object_put(second);
}
typedef struct { J *rules,*routes; const char *path; unsigned gates,mutations,fail_at; } RouteFixture;
static bool route_gate(void *context,Error *error) { (void)error; RouteFixture *fixture=context; fixture->gates++; return true; }
static int route_execute(const char *const args[],unsigned timeout,Text *output,void *context) {
    RouteFixture *f=context; CHECK(!strcmp(args[0],"/sbin/ip") && timeout>0);
    if(!strcmp(args[1],"-N")) {
        CHECK(!strcmp(args[2],"-j") && !strcmp(args[3],"-4") && !strcmp(args[5],"show"));
        if(!strcmp(args[4],"rule")) { text_add(output,json_object_to_json_string_ext(f->rules,JSON_C_TO_STRING_PLAIN)); return 0; }
        CHECK(!strcmp(args[4],"route") && !strcmp(args[6],"table")); J *rows=json_object_new_array();
        for(size_t i=0;i<json_object_array_length(f->routes);i++) {
            J *row=json_object_array_get_idx(f->routes,i);
            if(!strcmp(args[7],"all") || atoi(args[7])==json_object_get_int(member(row,"table"))) json_object_array_add(rows,json_clone(row));
        }
        /* Exercise the real iproute2 missing-table fallback path. */
        if(strcmp(args[7],"all") && !json_object_array_length(rows)) { json_object_put(rows); text_add(output,"Dump terminated\n"); return 1; }
        text_add(output,json_object_to_json_string_ext(rows,JSON_C_TO_STRING_PLAIN)); json_object_put(rows); return 0;
    }
    CHECK(!strcmp(args[1],"-4") && (!strcmp(args[3],"add") || !strcmp(args[3],"del")) && f->gates>0);
    f->mutations++; if(f->fail_at==f->mutations) return 1;
    Error error={0}; File durable={0}; CHECK(file_read(f->path,4096,&durable,&error) && durable.exists); file_free(&durable);
    bool is_rule=!strcmp(args[2],"rule"); J *row=json_object_new_object(); size_t pos=4;
    if(!is_rule) { CHECK(!strcmp(args[2],"route")); if(!strcmp(args[pos],"unreachable")) put_string(row,"type",args[pos++]); put_string(row,"dst",args[pos++]); }
    while(args[pos]) {
        const char *key=args[pos++],*value=args[pos++]; CHECK(value);
        if(!strcmp(key,"priority") || !strcmp(key,"table") || !strcmp(key,"metric")) put_int(row,key,atoi(value));
        else if(!strcmp(key,"from")) put_string(row,"src",value);
        else if(!strcmp(key,"to")) put_string(row,"dst",value);
        else if(!strcmp(key,"via")) put_string(row,"gateway",value);
        else if(!strcmp(key,"dev")) put_string(row,"dev",value);
        else if(!strcmp(key,"src")) put_string(row,"prefsrc",value);
        else CHECK(false);
    }
    J *rows=is_rule ? f->rules : f->routes; char *key=route_key(row,is_rule); size_t match=json_object_array_length(rows);
    for(size_t i=0;i<json_object_array_length(rows);i++) { char *actual=route_key(json_object_array_get_idx(rows,i),is_rule); bool equal=!strcmp(key,actual); free(actual); if(equal) { match=i; break; } }
    free(key); bool add=!strcmp(args[3],"add"),exists=match<json_object_array_length(rows);
    if(add==exists) { json_object_put(row); return 1; }
    if(add) json_object_array_add(rows,row); else { json_object_put(row); json_object_array_del_idx(rows,match,1); }
    return 0;
}
static void test_route_runtime(void) {
    Error error={0}; Text path={0}; text_format(&path,"%s/routes.json",workspace);
    RouteFixture f={.path=path.data,.rules=json_tokener_parse("[{\"priority\":0,\"src\":\"all\",\"table\":255},{\"priority\":32766,\"src\":\"all\",\"table\":254}]"),.routes=json_object_new_array()};
    RouteRuntime runtime={.state_path=path.data,.execute=route_execute,.gate=route_gate,.context=&f};
    J *s=settings_defaults(); put_string(s,"account_policy","1"); put_string(s,"home_network","192.168.19.0/24"); put_string(s,"direct_gateway","192.168.19.1"); put_string(s,"direct_dns","192.168.19.1");
    CHECK(routes_apply(&runtime,s,"br-lan","192.168.19.254",&error)); CHECK(f.gates==1 && f.mutations==6);
    CHECK(routes_apply(&runtime,s,"br-lan","192.168.19.254",&error)); CHECK(f.gates==1 && f.mutations==6);
    put_string(s,"direct_gateway","192.168.19.2"); CHECK(routes_apply(&runtime,s,"br-lan","192.168.19.254",&error)); CHECK(f.gates==2 && f.mutations==18);
    put_string(s,"proxy_mode","gateway"); put_string(s,"proxy_gateway","192.168.19.3"); put_string(s,"proxy_dns","192.168.19.3"); f.fail_at=f.mutations+8;
    CHECK(!routes_apply(&runtime,s,"br-lan","192.168.19.254",&error) && str_eq(error.code,"access_apply_failed")); error.code=NULL;
    CHECK(json_object_array_length(f.rules)==2 && json_object_array_length(f.routes)==1);
    f.fail_at=0; CHECK(routes_apply(&runtime,s,"br-lan","192.168.19.254",&error)); CHECK(json_object_array_length(f.rules)==6 && json_object_array_length(f.routes)==6);
    /* An external route prevents all cleanup, including otherwise owned rows. */
    J *foreign=json_tokener_parse("{\"dst\":\"192.168.88.0/24\",\"table\":177,\"dev\":\"other\"}"); json_object_array_add(f.routes,foreign); unsigned writes=f.mutations;
    CHECK(!routes_clear(&runtime,&error) && str_eq(error.code,"access_route_conflict") && f.mutations==writes); error.code=NULL; json_object_array_del_idx(f.routes,6,1);
    CHECK(routes_clear(&runtime,&error)); CHECK(json_object_array_length(f.rules)==2 && json_object_array_length(f.routes)==0);
    File absent={0}; CHECK(file_read(path.data,4096,&absent,&error) && !absent.exists); file_free(&absent);
    json_object_array_add(f.rules,json_tokener_parse("{\"priority\":100,\"src\":\"all\",\"table\":81}")); writes=f.mutations; unsigned gates=f.gates;
    CHECK(!routes_apply(&runtime,s,"br-lan","192.168.19.254",&error) && str_eq(error.code,"access_route_conflict")); CHECK(f.mutations==writes && f.gates==gates);
    json_object_put(s); json_object_put(f.rules); json_object_put(f.routes); text_free(&path);
}
int main(int argc,char **argv) {
    if(argc==3 && !strcmp(argv[1],"--helper")) return helper(argv[2]);
    snprintf(workspace,sizeof(workspace),"/tmp/lansyra-native-XXXXXX"); CHECK(mkdtemp(workspace)!=NULL);
    test_json(); test_stream(); test_storage(); test_journal(); test_lock(); test_commands(argv[0]); test_config(); test_sessions(); test_route_runtime();
    CHECK(rmdir(workspace)==0); printf("native system: %u checks passed\n",checks); return 0;
}
