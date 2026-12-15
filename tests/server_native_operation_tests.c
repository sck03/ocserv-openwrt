/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "operation.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static unsigned checks;
#define CHECK(x) do { checks++; if(!(x)) { fprintf(stderr,"operation check failed at %d: %s\n",__LINE__,#x); exit(1); } } while(0)

static const char A[]="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",B[]="bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
static const char zero[]="00000000000000000000000000000000";
typedef struct {
    Operation op;
    uint64_t now;
    unsigned runs;
    const char *id,*failure;
    bool once_busy;
    int worker_ready;
    char file[256],lock[256];
} Fixture;

static uint64_t clock_now(void *opaque) { return ((Fixture *)opaque)->now; }
static J *execute(J *request,Error *error,void *opaque) {
    Fixture *fixture=opaque; fixture->runs++;
    CHECK(!member(request,"password") && !member(request,"owner") && !member(request,"operation_id"));
    J *status=operation_status(&fixture->op,fixture->id,A,error);
    CHECK(field_eq(status,"phase","running")); json_object_put(status);
    J *ledger=file_json_read(fixture->file,FILE_LIMIT,error);
    CHECK(ledger && !member(member(ledger,"active"),"request")); json_object_put(ledger);
    if(fixture->worker_ready>=0) {
        CHECK(write(fixture->worker_ready,"x",1)==1); close(fixture->worker_ready);
        for(;;) pause();
    }
    if(fixture->once_busy) { fixture->once_busy=false; fail(error,"busy"); return NULL; }
    if(fixture->failure) { fail(error,fixture->failure); return NULL; }
    J *out=json_object_new_object(); put_string(out,"effect","service_changed"); return out;
}
static J *request_for(const char *id,const char *action) {
    J *request=json_object_new_object();
    put_string(request,"action",action); put_string(request,"operation_id",id);
    put_string(request,"revision","rev"); put_string(request,"command","start");
    put_string(request,"password","never-record-this"); put_string(request,"owner",B);
    put_bool(request,"background",true); return request;
}
static J *submit(Fixture *fixture,const char *id,const char *action,const char *owner,bool *launch,Error *error) {
    J *request=request_for(id,action); *error=(Error){0};
    J *result=operation_submit(&fixture->op,request,owner,launch,error);
    json_object_put(request); return result;
}
static void expect(J *value,const char *phase,const char *error) {
    CHECK(field_eq(value,"phase",phase) && field_eq(value,"error",error));
    CHECK(!member(value,"owner") && !member(value,"pid") && !member(value,"request") && !member(value,"created"));
    json_object_put(value);
}
static void status(Fixture *fixture,const char *id,const char *owner,const char *phase,const char *code) {
    Error error={0}; J *value=operation_status(&fixture->op,id,owner,&error);
    if(phase) { CHECK(!error.code); expect(value,phase,code); }
    else { CHECK(!value && str_eq(error.code,code)); }
}
static void work(Fixture *fixture,const char *id) {
    fixture->id=id; Error error={0}; CHECK(operation_work(&fixture->op,id,&error) && !error.code);
}

int main(void) {
    char temp[]="/tmp/lansyra-operation.XXXXXX"; CHECK(mkdtemp(temp));
    Fixture fixture={.now=1234,.worker_ready=-1};
    fixture.op=(Operation){.root=temp,.clock=clock_now,.execute=execute,.context=&fixture};
    CHECK(snprintf(fixture.file,sizeof(fixture.file),"%s/native-operation.json",temp)>0);
    CHECK(snprintf(fixture.lock,sizeof(fixture.lock),"%s/native-operation.lock",temp)>0);
    Error error={0}; bool launch=true;
    status(&fixture,A,A,NULL,"operation_unknown");
    status(&fixture,"../outside",A,NULL,"bad_request");
    status(&fixture,A,zero,NULL,"forbidden");
    CHECK(!submit(&fixture,A,"save_user",A,&launch,&error) && !launch && str_eq(error.code,"bad_request"));
    CHECK(!submit(&fixture,A,"service",zero,&launch,&error) && !launch && str_eq(error.code,"forbidden"));
    J *request=request_for(A,"settings"),*settings=json_object_new_object(),*routes=json_object_new_array();
    put_string(settings,"route_mode","split"); json_object_array_add(routes,json_object_new_object());
    json_object_object_add(settings,"routes",routes); json_object_object_add(request,"settings",settings);
    error=(Error){0}; CHECK(!operation_submit(&fixture.op,request,A,&launch,&error) && str_eq(error.code,"invalid_settings") && !launch);
    json_object_object_del(settings,"routes"); put_string(settings,"password","never-record-this");
    error=(Error){0}; CHECK(!operation_submit(&fixture.op,request,A,&launch,&error) && str_eq(error.code,"invalid_settings") && !launch);
    json_object_put(request);

    expect(submit(&fixture,A,"service",A,&launch,&error),"queued",NULL); CHECK(launch);
    CHECK(!submit(&fixture,A,"service",B,&launch,&error) && str_eq(error.code,"forbidden") && !launch);
    expect(submit(&fixture,A,"service",A,&launch,&error),"queued",NULL); CHECK(!launch);
    CHECK(!submit(&fixture,B,"service",A,&launch,&error) && str_eq(error.code,"busy") && !launch);
    status(&fixture,A,B,NULL,"operation_unknown");
    File raw={0}; error=(Error){0}; struct stat info;
    CHECK(!stat(fixture.file,&info) && (info.st_mode&0777)==0600);
    CHECK(file_read(fixture.file,FILE_LIMIT,&raw,&error) && raw.exists && !strstr(raw.data,"never-record-this")); file_free(&raw);
    work(&fixture,B); CHECK(fixture.runs==0);
    fixture.once_busy=true; work(&fixture,A); CHECK(fixture.runs==2);
    work(&fixture,A); CHECK(fixture.runs==2);
    status(&fixture,A,A,"succeeded",NULL);
    J *view=operation_status(&fixture.op,A,A,&error);
    CHECK(field_eq(member(view,"result"),"effect","service_changed")); json_object_put(view);

    expect(submit(&fixture,B,"service",A,&launch,&error),"queued",NULL); CHECK(launch);
    fixture.now+=30; status(&fixture,B,A,"queued",NULL);
    fixture.now++; status(&fixture,B,A,"failed","operation_interrupted");
    work(&fixture,B); CHECK(fixture.runs==2);
    expect(submit(&fixture,B,"service",A,&launch,&error),"failed","operation_interrupted"); CHECK(!launch);
    expect(submit(&fixture,zero,"initcerts",A,&launch,&error),"queued",NULL); CHECK(launch);
    // Kill a worker after it claims the job; a replacement must not replay it.
    int channel[2]; CHECK(!pipe(channel)); pid_t pid=fork(); CHECK(pid>=0);
    if(!pid) { close(channel[0]); fixture.worker_ready=channel[1]; work(&fixture,zero); _exit(99); }
    close(channel[1]); char byte; CHECK(read(channel[0],&byte,1)==1); close(channel[0]);
    status(&fixture,zero,A,"running",NULL);
    CHECK(!kill(pid,SIGKILL)); int exit_status;
    CHECK(waitpid(pid,&exit_status,0)==pid && WIFSIGNALED(exit_status));
    status(&fixture,zero,A,"failed","operation_interrupted");
    work(&fixture,zero); CHECK(fixture.runs==2);
    status(&fixture,A,A,"succeeded",NULL); status(&fixture,B,A,"failed","operation_interrupted");

    // Reclaim expired receipts, including an expired active ID; keep at most 32 archived results.
    char recent[33];
    for(unsigned i=1;i<=35;i++) {
        CHECK(snprintf(recent,sizeof(recent),"%032x",i)==32);
        expect(submit(&fixture,recent,"service",A,&launch,&error),"queued",NULL); CHECK(launch);
        fixture.failure=i==35 ? "service_failed" : NULL;
        unsigned before=fixture.runs; work(&fixture,recent); CHECK(fixture.runs==before+1);
    }
    J *ledger=file_json_read(fixture.file,FILE_LIMIT,&error);
    CHECK(array_limit(member(ledger,"completed"),32) && json_object_array_length(member(ledger,"completed"))==32);
    json_object_put(ledger);
    status(&fixture,A,A,NULL,"operation_unknown"); status(&fixture,recent,A,"failed","service_failed");
    fixture.now+=1800; status(&fixture,recent,A,"failed","service_failed");
    fixture.now++; status(&fixture,recent,A,NULL,"operation_unknown");
    request=request_for(recent,"settings"); settings=json_object_new_object(); routes=json_object_new_array();
    put_string(settings,"route_mode","all");
    for(int i=0;i<=SETTINGS_ROUTE_LIMIT;i++) json_object_array_add(routes,json_object_new_string("192.0.2.0/24"));
    json_object_object_add(settings,"routes",routes); json_object_object_add(request,"settings",settings);
    error=(Error){0}; expect(operation_submit(&fixture.op,request,A,&launch,&error),"queued",NULL); CHECK(launch);
    json_object_put(request);
    ledger=file_json_read(fixture.file,FILE_LIMIT,&error);
    CHECK(array_limit(member(member(member(member(ledger,"active"),"request"),"settings"),"routes"),0));
    CHECK(ledger && !json_object_array_length(member(ledger,"completed"))); json_object_put(ledger);

    const char invalid[]="{\"schema\":1,\"completed\":{},\"completed\":[]}";
    CHECK(file_write(fixture.file,invalid,sizeof(invalid)-1,FILE_LIMIT,&error));
    status(&fixture,recent,A,NULL,"operation_state_invalid");
    CHECK(!submit(&fixture,A,"service",A,&launch,&error) && str_eq(error.code,"operation_state_invalid") && !launch);
    CHECK(!unlink(fixture.file) && !unlink(fixture.lock) && !rmdir(temp));
    printf("native operation: %u checks passed\n",checks); return 0;
}
