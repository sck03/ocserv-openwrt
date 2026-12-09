/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "journal.h"
#include "config.h"
#include "occtl.h"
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
static void test_stream(void) {
    const char *input=" [ {\"x\":\"escape \\\" braces } ]\"}, {\"y\":[{\"z\":1}]} ] \n";
    for(size_t chunk=1;chunk<=strlen(input);chunk++) {
        size_t count=0; RowStream stream={.limit=2,.consume=accept_row,.context=&count};
        for(size_t offset=0;offset<strlen(input);offset+=chunk) {
            size_t remaining=strlen(input)-offset; CHECK(rows_write(input+offset,remaining<chunk ? remaining : chunk,&stream));
        }
        CHECK(rows_finish(&stream) && count==2); rows_free(&stream);
    }
    const char *invalid[]={"[{},]","[null]","[{}]x","[{\"x\":null}]","[{\"x\":1,\"x\":2}]","[{}","[{},{}]"};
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
    args[2]="flood"; CHECK(command_run(args,&options,&out)==124 && out.length==COMMAND_LIMIT); text_free(&out);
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
int main(int argc,char **argv) {
    if(argc==3 && !strcmp(argv[1],"--helper")) return helper(argv[2]);
    snprintf(workspace,sizeof(workspace),"/tmp/lansyra-native-XXXXXX"); CHECK(mkdtemp(workspace)!=NULL);
    test_json(); test_stream(); test_storage(); test_journal(); test_lock(); test_commands(argv[0]); test_config();
    CHECK(rmdir(workspace)==0); printf("native system: %u checks passed\n",checks); return 0;
}
