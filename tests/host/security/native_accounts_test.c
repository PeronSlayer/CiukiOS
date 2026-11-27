/* SPDX-License-Identifier: MIT
 * fx-layout R3-5/R3-6: account profile roots of a layout-1 (native) system
 * volume. The production ACCOUNT service on the fault-injecting boundary
 * adapters (fake.c), whose OWNER reports the layout as the kernel does on
 * the role-bound link, and the production staging of owner_kernel.c on a
 * real directory tree.
 */
#define _DEFAULT_SOURCE
#include "../desktop/replay_base.h"
#include "fake.h"
#include "production.h"
#include "profile_names.h"
#include "kernel_sys.h"
#include "wire.h"
#include "users.h"
#include "../../../src/shared/native_locations.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../../apps/accounts/profile_fixup.h"

/* Staging uses the tree only; one separate case drives a timed-out link. */
static int timeout_link;
static uint64_t timeout_clock;
static char timeout_log[160];
static struct ciuki_message owner_request;
int acct_sys_security(struct ciuki_security_args *a, const void *in, uint32_t in_bytes, void *out, uint32_t out_bytes)
{
    (void)a; (void)in; (void)in_bytes; assert(!timeout_link || out_bytes==64);
    if(!timeout_link) return -ENOSYS;
    struct ciuki_security_link *r=out;
    *r=(struct ciuki_security_link){.endpoint_fd=7,.endpoint_generation=1,.service=3,.server_role=4,.peer_pid=1};
    return 0;
}
int acct_sys_channel_send(int fd, const struct ciuki_message *m)
{ (void)fd; owner_request=*m; return timeout_link==3?-EAGAIN:timeout_link?0:-ENOSYS; }
static unsigned timeout_slice_max; /* fx-ownertimeout: longest single wait */
int acct_sys_channel_recv(int fd, struct ciuki_message *m, int wait)
{
    (void)fd; (void)wait;
    /* fx-ownertimeout: 4 = PID 1 admitted the batch and replies at 12 s
     * (two tree digests under the writer turn); 5 = PID 1 never admitted
     * it and the kernel revoked the link at its 5 s admission bound. */
    if(timeout_link==4 && timeout_clock>=12000) {
        memset(m,0,sizeof(*m)); memcpy(m->data,owner_request.data,64); m->sender_pid=1;
        w32(m->data+20,2); w32(m->data+36,4); w32(m->data+48,0); w32(m->data+52,4); w32(m->data+56,0);
        memcpy(m->data+64,"OKAY",4); m->length=68;
        return 1;
    }
    if(timeout_link==5 && timeout_clock>=5000) return -ESRCH;
    if(timeout_link==2) {
        memset(m,0,sizeof(*m)); memcpy(m->data,owner_request.data,64); m->length=64; m->sender_pid=1;
        w32(m->data+20,2); w32(m->data+36,0); w32(m->data+48,(uint32_t)-EAGAIN); w32(m->data+52,0); w32(m->data+56,0);
        return 1;
    }
    return timeout_link?-EAGAIN:-ENOSYS;
}
int acct_sys_close(int fd) { (void)fd; return 0; }
int acct_sys_wait_readable(const int *fds, unsigned count, unsigned timeout_ms)
{ (void)fds; (void)count; if(timeout_ms>timeout_slice_max) timeout_slice_max=timeout_ms; timeout_clock+=timeout_ms; return 0; }
uint64_t acct_sys_monotonic_ms(void) { return timeout_link?timeout_clock:1; }
void acct_sys_log(const char *line) { assert(timeout_link); snprintf(timeout_log,sizeof(timeout_log),"%s",line); }
static void owner_timeout(void)
{
    struct acct_owner_link link={.fd=-1}; timeout_link=1;
    assert(acct_owner_kernel_identity(&link,NULL,NULL)==-ETIMEDOUT);
    assert(link.fd==-1 && !link.identified);
    assert(!strcmp(timeout_log,"[accounts] OWNER timeout op=8 phase=reply request_bytes=160 received_bytes=0 elapsed_ms=5000"));
    puts("PASS OWNER timeout: exact operation, transport phase and elapsed wait recorded without request contents");
}
static void owner_refusal(void)
{
    struct acct_owner_link link={.fd=-1}; timeout_link=2; timeout_clock=0;
    assert(acct_owner_kernel_identity(&link,NULL,NULL)==-EAGAIN && link.fd==7);
    assert(!strcmp(timeout_log,"[accounts] OWNER refused op=8 phase=reply result=-11 elapsed_ms=0"));
    timeout_link=3;
    assert(acct_owner_kernel_identity(&link,NULL,NULL)==-EAGAIN && link.fd==-1);
    assert(!strcmp(timeout_log,"[accounts] OWNER transport op=8 phase=send result=-11 elapsed_ms=5000"));
    puts("PASS OWNER refusal diagnostic: server EAGAIN distinguished from send-queue exhaustion, exact opcode/phase/result/elapsed time");
}

static const char *root_of(struct fake *f, uint32_t uid)
{
    for (unsigned i=0;i<f->profile_count;++i) if (f->profiles[i].uid==uid) return f->profiles[i].root;
    return "";
}
static int retired(struct fake *f, uint32_t uid)
{
    for (unsigned i=0;i<f->profile_count;++i) if (f->profiles[i].uid==uid) return f->profiles[i].action==ACCT_OWNER_RETIRE;
    return 0;
}
static void restart(struct fake *f, struct acct_service *s)
{
    acct_service_close(s); fake_powercut(f); struct acct_store st=fake_store(f);
    assert(!acct_service_open(s,&st,1) && s->available);
}
static void password(struct acct_service *s, uint32_t uid, const char *old, const char *next)
{
    struct acct_request q; struct acct_response r;
    fake_request(&q,ACCT_PASSWORD,s->db.generation,uid,NULL,next);
    if (old) strcpy(q.old_password,old);
    assert(!fake_run(s,1,&q,&r));
}
static int create(struct acct_service *s, const char *name)
{
    struct acct_request q; struct acct_response r;
    fake_request(&q,ACCT_CREATE,s->db.generation,0,name,"password1"); q.groups=ACCT_STANDARD;
    return fake_run(s,1,&q,&r);
}
static uint32_t uid_of(struct acct_service *s, const char *name)
{
    for (unsigned i=0;i<s->db.count;++i) if (!strcmp(s->db.records[i].name,name)) return s->db.records[i].uid;
    return 0;
}

/* fx-acct53L: refuse real boundary calls without changing their contracts.
 * The worker is polled exactly as server_work polls it, with a fake clock. */
static struct acct_store boundaries;
static const char *refusal;
static unsigned refusals, injected, notes, final_audits;
static int terminal_status;
static struct acct_service *retry_service;
static uint64_t retry_generation;
static char noted_step[128];
static uint8_t refused_batch[ACCT_OWNER_BODY_MAX];
static size_t refused_bytes;
static int at_step(const char *step)
{
    if(!refusals || strcmp(refusal,step)) return 0;
    refusals--; injected++; return 1;
}
static int transient_binding(void *ctx,uint64_t volume,uint32_t uid,char root[64],struct acct_owner_binding *b)
{
    if(at_step("binding")) return -EAGAIN;
    return boundaries.owner.binding(ctx,volume,uid,root,b);
}
static int transient_stage(void *ctx,const struct acct_owner_request *q,void *p,size_t cap,size_t *n)
{
    if(at_step("stage")) return -EAGAIN;
    return boundaries.owner.stage(ctx,q,p,cap,n);
}
static int transient_call(void *ctx,const void *p,size_t n,void *out,size_t cap,size_t *bytes)
{
    unsigned op=a32((const uint8_t *)p+8);
    const char *step=op==7?"reserve":op==1?"prepare":op==2?"commit":"other";
    if(!strcmp(step,refusal) || (!strcmp(refusal,"reserve-after") && op==7)) {
        if(!refused_bytes) { memcpy(refused_batch,p,n); refused_bytes=n; }
        assert(n==refused_bytes && !memcmp(refused_batch,p,n));
        if(at_step(step)) return -EAGAIN;
        if(!strcmp(refusal,"reserve-after") && refusals) {
            int e=boundaries.owner.call(ctx,p,n,out,cap,bytes);
            if(!e && at_step("reserve-after")) return -EAGAIN;
            return e;
        }
    }
    return boundaries.owner.call(ctx,p,n,out,cap,bytes);
}
static int transient_write(void *ctx,const char *name,const void *p,size_t n)
{
    if((!strcmp(name,"accounts.db.txn") && at_step("intent")) ||
       (!strcmp(name,"accounts.results.new") && at_step("admit")) ||
       (!strcmp(name,"accounts.local.new") && at_step("local")) ||
       (!strncmp(name,"accounts.alloc.",15) && at_step("allocation")) ||
       (!strcmp(name,"acct.prepared") && at_step("prepared-marker")) ||
       (!strcmp(name,"acct.commit") && at_step("commit-marker")) ||
       (!strcmp(name,"acct.done") && at_step("done-marker")) ||
       (!strcmp(name,"accounts.db.new") && at_step("database")) ||
       (!strcmp(name,"allocations.new") && at_step("allocation-table")) ||
       (!strcmp(name,"bootstrap.state.new") && at_step("bootstrap")) ||
       (!strcmp(name,"accounts.results.new") && retry_service->db.generation>retry_generation && at_step("finish"))) {
        /* Includes a short write: restart must use the original bytes. */
        assert(!boundaries.io.write(ctx,name,p,n/2)); return -EAGAIN;
    }
    return boundaries.io.write(ctx,name,p,n);
}
static int transient_read(void *ctx,const char *name,void *p,size_t cap,size_t *bytes)
{
    if((!strcmp(name,"bootstrap.state") && at_step("read-state")) ||
       (!strcmp(name,"accounts.db.txn") && at_step("read-intent"))) return -EAGAIN;
    return boundaries.io.read(ctx,name,p,cap,bytes);
}
static int transient_rename(void *ctx,const char *from,const char *to)
{
    if((!strcmp(from,"accounts.results.new") && at_step("snapshot-rename")) ||
       (!strcmp(from,"accounts.local.new") && at_step("local-rename")) ||
       (!strcmp(from,"accounts.db.new") && at_step("database-rename"))) return -EAGAIN;
    return boundaries.io.rename(ctx,from,to);
}
static int transient_remove(void *ctx,const char *name)
{
    if(!strcmp(name,"acct.commit") && at_step("cleanup")) return -EAGAIN;
    return boundaries.io.remove(ctx,name);
}
static void transient_note(void *ctx,unsigned op,const char *step,int status,unsigned retries)
{
    (void)ctx; (void)op; (void)retries;
    assert(step && *step);
    if(status==-EAGAIN) notes++;
    if(status) snprintf(noted_step,sizeof(noted_step),"%s",step);
}
static void transient_audit(void *ctx,unsigned op,uint32_t caller,uint32_t target,const char *type,int status)
{
    (void)ctx; (void)op; (void)caller; (void)target; (void)type;
    assert(status==terminal_status); final_audits++;
}
static void management_retry(const char *operation,const char *site)
{
    struct fake f; fake_init(&f); f.layout=1;
    struct acct_service s; fake_boot(&f,&s);
    password(&s,1000,"","adminpass"); assert(!create(&s,"Bob"));
    struct acct_request q; struct acct_response r;
    unsigned op=!strcmp(operation,"create")?ACCT_CREATE:!strcmp(operation,"rename")?ACCT_RENAME:
        !strcmp(operation,"delete")?ACCT_DELETE:!strcmp(operation,"password")?ACCT_PASSWORD:ACCT_ROLE;
    fake_request(&q,op,s.db.generation,op==ACCT_CREATE?0:1001,op==ACCT_CREATE?"newbob":"Robert","newpass");
    q.groups=ACCT_STANDARD; q.service=ACCT_ENDPOINT_ACCOUNTS;
    assert(!fake_reserve(&s,1,&q));
    struct acct_request exact=q;
    boundaries=s.store; refusal=site; refusals=3; injected=notes=final_audits=0; refused_bytes=0; terminal_status=0;
    retry_service=&s; retry_generation=s.db.generation;
    s.store.owner.binding=transient_binding; s.store.owner.stage=transient_stage; s.store.owner.call=transient_call;
    s.store.io.write=transient_write; s.store.io.remove=transient_remove; s.store.io.rename=transient_rename;
    s.store.io.read=transient_read;
    s.store.kernel.manage_note=transient_note; s.store.kernel.audit=transient_audit;
    unsigned before_entropy=f.entropy_calls, before_owners=f.owner_used;
    uint64_t before_generation=s.db.generation; uint32_t before_uid=s.store.high_uid;
    if(!strcmp(site,"entropy")) { f.fail_entropy=f.entropy_calls+1; refusals=1; }
    assert(!acct_submit(&s,1,&q,sizeof(q),&r));
    unsigned polls=0, delays=0;
    for(;;) {
        int e=acct_work(&s,&r); polls++;
        assert(s.available && !s.faulted);
        if(e==1) { assert(!r.error); break; }
        assert(e==-EAGAIN && r.retry_after_ms==100 && s.active.occupied && !s.completed);
        assert(!final_audits && (s.finish_pending || s.results->receipts[s.results->count-1].state==ACCT_RECEIPT_PENDING));
        struct acct_db *candidate=s.mutation;
        unsigned events=f.event, entropy=f.entropy_calls;
        assert(acct_work(&s,&r)==-EAGAIN && r.retry_after_ms==100 &&
               s.mutation==candidate && events==f.event && entropy==f.entropy_calls);
        f.now+=100; delays++;
        assert(polls<10);
    }
    assert(delays==(!strcmp(site,"entropy")?1:3) && notes==delays && final_audits==1);
    assert(!strcmp(site,"entropy") || (!refusals && injected==3));
    assert(s.db.generation==before_generation+1 && s.store.high_uid==before_uid+(op==ACCT_CREATE));
    assert(f.owner_used==before_owners+(op==ACCT_CREATE || op==ACCT_DELETE));
    assert(f.entropy_calls==before_entropy+(op==ACCT_CREATE || op==ACCT_PASSWORD)+(!strcmp(site,"entropy")));
    assert(!s.mutation && !s.store.pending_commit && !s.store.pending_blob && !s.store.pending_write);
    if(op==ACCT_CREATE) { assert(uid_of(&s,"newbob")==before_uid); assert(!strcmp(root_of(&f,before_uid),"/CiukiOS/Users/newbob")); }
    if(op==ACCT_RENAME) { assert(uid_of(&s,"Robert")==1001); assert(!strcmp(root_of(&f,1001),"/CiukiOS/Users/Bob")); }
    if(op==ACCT_DELETE) assert(!uid_of(&s,"Bob") && retired(&f,1001));
    if(op==ACCT_PASSWORD) assert(acct_verify(&s.db.records[s.db.count-1],"newpass"));
    uint64_t committed=s.db.generation; unsigned entropy=f.entropy_calls;
    s.store.kernel.audit=NULL;
    assert(!fake_run(&s,1,&exact,&r) && s.db.generation==committed && f.entropy_calls==entropy);
    restart(&f,&s); assert(s.db.generation==committed);
    acct_service_close(&s); fake_destroy(&f);
    printf("PASS fx-acct53L %s/%s: %u timed refusals step=%s, exact candidate/receipt, one commit, cached replay and clean reopen\n",
           operation,site,delays,noted_step);
}
static void management_cancel(const char *site)
{
    struct fake f; fake_init(&f); f.layout=1; struct acct_service s; fake_boot(&f,&s);
    struct acct_request q; struct acct_response r;
    fake_request(&q,ACCT_CREATE,s.db.generation,0,"newbob","password1"); q.service=2; q.groups=ACCT_STANDARD;
    assert(!fake_reserve(&s,1,&q));
    boundaries=s.store; refusal=site; refusals=3; injected=notes=final_audits=0; refused_bytes=0;
    retry_service=&s; retry_generation=s.db.generation; terminal_status=-ESRCH;
    s.store.owner.call=transient_call; s.store.kernel.manage_note=transient_note; s.store.kernel.audit=transient_audit;
    if(!strcmp(site,"entropy")) f.fail_entropy=f.entropy_calls+1;
    unsigned entropy=f.entropy_calls;
    assert(!acct_submit(&s,1,&q,sizeof(q),&r));
    assert(acct_work(&s,&r)==-EAGAIN && s.available && !s.faulted && !final_audits);
    f.peers[1].alive=0;
    unsigned polls=0;
    for(;;) {
        f.now+=100; int e=acct_work(&s,&r);
        assert(s.available && !s.faulted && ++polls<8);
        if(e==1) { assert(r.error==-ESRCH); break; }
        assert(e==-EAGAIN && r.retry_after_ms==100 && !final_audits);
    }
    int committed=!strcmp(site,"commit");
    assert(final_audits==1 && f.entropy_calls==entropy+1);
    assert(!strcmp(noted_step,"caller-live"));
    assert(!!uid_of(&s,"newbob")==committed);
    assert(s.results->receipts[s.results->count-1].state==(committed?ACCT_RECEIPT_COMMITTED:ACCT_RECEIPT_ABORTED));
    assert(!s.mutation && !s.store.pending_commit && !s.store.pending_blob && !s.store.pending_write);
    acct_service_close(&s); fake_destroy(&f);
    printf("PASS fx-acct53L cancelled %s: no repeated salt, %s, caller-live diagnostic and clean teardown\n",site,committed?"committed intent completed":"reversible request aborted");
}
static void management_hard_error(void)
{
    struct fake f; fake_init(&f); f.layout=1; struct acct_service s; fake_boot(&f,&s);
    struct acct_request q; struct acct_response r;
    fake_request(&q,ACCT_CREATE,s.db.generation,0,"newbob","password1"); q.service=2; q.groups=ACCT_STANDARD;
    assert(!fake_reserve(&s,1,&q));
    boundaries=s.store; refusal="intent"; refusals=1; injected=notes=final_audits=0; refused_bytes=0;
    retry_service=&s; retry_generation=s.db.generation; terminal_status=-EIO;
    s.store.io.write=transient_write; s.store.kernel.manage_note=transient_note; s.store.kernel.audit=transient_audit;
    assert(!acct_submit(&s,1,&q,sizeof(q),&r));
    assert(acct_work(&s,&r)==-EAGAIN && s.available && !s.faulted && s.mutation && s.store.pending_write);
    f.failed=1; f.now+=100;
    assert(acct_work(&s,&r)==1 && r.error==-EIO && !s.available && s.faulted && !s.mutation && final_audits==1);
    assert(!strcmp(noted_step,"accounts.db.txn"));
    acct_service_close(&s); fake_destroy(&f);
    puts("PASS fx-acct53L hard I/O after transient partial intent: database fails closed, candidate and continuations wiped");
}
static void expect_root(struct fake *f, uint32_t uid, const char *format, ...)
    __attribute__((format(printf,3,4)));
#include <stdarg.h>
static void expect_root(struct fake *f, uint32_t uid, const char *format, ...)
{
    char want[96]; va_list ap; va_start(ap,format); vsnprintf(want,sizeof(want),format,ap); va_end(ap);
    if (strcmp(root_of(f,uid),want)) { fprintf(stderr,"uid %u root '%s', expected '%s'\n",uid,root_of(f,uid),want); abort(); }
    char padded[64]={0}; memcpy(padded,want,strlen(want));
    assert(strlen(want)<=55 && nl_location_native_root(padded) && acct_profile_root_valid(padded));
}

/* ---- the helper alone ---- */
struct taken_list { const char *names[4]; unsigned calls; int error; };
static int list_taken(void *ctx, const char *root)
{
    struct taken_list *t=ctx; t->calls++;
    if (t->error) return t->error;
    for (unsigned i=0;i<4 && t->names[i];++i) if (acct_root_equal(t->names[i],root)) return 1;
    return 0;
}
static void helper(void)
{
    uint8_t raw[11];
    assert(acct_profile_short_raw("alice~7",raw) && !memcmp(raw,"ALICE~7    ",11));
    assert(acct_profile_short_raw("guest",raw) && !memcmp(raw,"GUEST      ",11));
    assert(!acct_profile_short_raw("too-long-name",raw) && !acct_profile_short_raw("a..b",raw));
    char root[64], want[64];
    /* Layout 0: the exact bytes of the former writers, padded, no provider call. */
    static const uint32_t uids[]={0,1,500,501,1000,0x3e9,0xabcdef01,0xfffffffe};
    for (unsigned i=0;i<sizeof(uids)/sizeof(*uids);++i) {
        struct taken_list t={{0},0,-EIO}; struct acct_root_names names={&t,list_taken};
        memset(root,0x5a,64); memset(want,0,64); snprintf(want,64,"/Windows/Profiles/u%08x",uids[i]);
        assert(!acct_profile_root(0,uids[i],"ignored",&names,root) && !memcmp(root,want,64) && !t.calls);
        assert(!acct_profile_root(0,uids[i],NULL,NULL,root) && !memcmp(root,want,64));
        uint32_t id=7; assert(!acct_profile_root_legacy_id(root,&id) && id==uids[i] && acct_profile_root_valid(root));
    }
    memset(want,0,64); strcpy(want,"/Windows/Profiles/u000003E8"); assert(acct_profile_root_legacy_id(want,NULL)==-EINVAL);
    memset(want,0,64); strcpy(want,"/Windows/Profiles/u000003e8x"); assert(acct_profile_root_legacy_id(want,NULL)==-EINVAL);
    memset(want,0,64); strcpy(want,"/CiukiOS/Users/Alice"); assert(acct_profile_root_legacy_id(want,NULL)==-EINVAL);
    assert(acct_profile_root(2,1000,"Alice",NULL,root)==-EINVAL);
    /* Layout 1: stored spelling, zero padded. */
    memset(root,0x5a,64); memset(want,0,64); strcpy(want,"/CiukiOS/Users/CiukiUser");
    assert(!acct_profile_root(1,1000,"CiukiUser",NULL,root) && !memcmp(root,want,64));
    assert(acct_profile_root(1,1000,"",NULL,root)==-EINVAL && acct_profile_root(1,1000,NULL,NULL,root)==-EINVAL &&
           acct_profile_root(1,1000,"a/b",NULL,root)==-EINVAL && acct_profile_root(1,1000," a",NULL,root)==-EINVAL &&
           acct_profile_root(1,1000,"a.",NULL,root)==-EINVAL && acct_profile_root(1,1000,"a\tb",NULL,root)==-EINVAL);
    /* img53L: inner spaces are a folder name (Windows XP profile folders). */
    memset(want,0,64); strcpy(want,"/CiukiOS/Users/John Smith");
    assert(!acct_profile_root(1,1000,"a b",NULL,root) && !strcmp(root,"/CiukiOS/Users/a b"));
    assert(!acct_profile_root(1,1000,"John Smith",NULL,root) && !memcmp(root,want,64) && nl_location_native_root(root));
    /* The folder rule alone refuses what no folder can be. */
    static const char *const bad[]={"/CiukiOS/Users/a/b","/CiukiOS/Users/..","/CiukiOS/Users/a..b","/CiukiOS/Users/ a",
        "/CiukiOS/Users/a ","/CiukiOS/Users/a.","/CiukiOS/Users/a\tb","/CiukiOS/Users/a\\b","/CiukiOS/Users/a:b",
        "/CiukiOS/Users/nul.txt","/CiukiOS/Users/CON .x","/CiukiOS/Users/clock$","/CiukiOS/Users/Jos\xc3\xa9",
        "/CiukiOS/Users/a*b","/CiukiOS/Users/"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);++i) {
        char padded[64]={0}; memcpy(padded,bad[i],strlen(bad[i]));
        if (nl_location_native_root(padded)) { fprintf(stderr,"accepted '%s'\n",bad[i]); abort(); }
    }
    /* A login outside the folder rule (non-ASCII, "..") takes u<uid>. */
    assert(!acct_profile_root(1,0x3ea,"Jos\xc3\xa9",NULL,root) && !strcmp(root,"/CiukiOS/Users/u000003ea"));
    assert(!acct_profile_root(1,0x3ea,"a..b",NULL,root) && !strcmp(root,"/CiukiOS/Users/u000003ea"));
    /* Every DOS device name, any case, takes the uid suffix without asking. */
    static const char *const devices[]={"CON","prn","Aux","NUL","COM1","com9","LPT1","lpt9"};
    for (unsigned i=0;i<sizeof(devices)/sizeof(*devices);++i) {
        struct taken_list t={{0},0,0}; struct acct_root_names names={&t,list_taken};
        snprintf(want,64,"/CiukiOS/Users/%s-000003ea",devices[i]);
        assert(!acct_profile_root(1,1002,devices[i],&names,root) && !strcmp(root,want) && t.calls==1);
    }
    /* Not devices: longer names, COM0/LPT0, CONsole. */
    static const char *const plain[]={"COM0","LPT0","CONS","COM10","NULL","A"};
    for (unsigned i=0;i<sizeof(plain)/sizeof(*plain);++i) {
        snprintf(want,64,"/CiukiOS/Users/%s",plain[i]);
        assert(!acct_profile_root(1,1002,plain[i],NULL,root) && !strcmp(root,want));
    }
    /* A provider collision (folded long name or short name) takes the suffix;
     * an occupied suffix is an error, a provider error is returned. */
    struct taken_list t={{"/CiukiOS/Users/ALICE"},0,0}; struct acct_root_names names={&t,list_taken};
    assert(!acct_profile_root(1,0xabcdef01,"alice",&names,root) && !strcmp(root,"/CiukiOS/Users/alice-abcdef01") && t.calls==2);
    t=(struct taken_list){{"/CiukiOS/Users/Alice","/CiukiOS/Users/ALICE-000003E9"},0,0};
    memset(root,0x5a,64); assert(acct_profile_root(1,1001,"Alice",&names,root)==-EEXIST && !root[0] && !root[63]);
    t=(struct taken_list){{0},0,-EAGAIN}; assert(acct_profile_root(1,1001,"Alice",&names,root)==-EAGAIN);
    /* The longest login and its fallback fit the 64-byte field (55 + NUL). */
    const char *longest="abcdefghijklmnopqrstuvwxyz01234"; assert(strlen(longest)==31);
    assert(!acct_profile_root(1,1001,longest,NULL,root) && strlen(root)==46 && nl_location_native_root(root));
    t=(struct taken_list){{root},0,0}; char first[64]; memcpy(first,root,64); t.names[0]=first;
    assert(!acct_profile_root(1,0xfffffffe,longest,&names,root) && strlen(root)==55 && nl_location_native_root(root) &&
           !strcmp(root+46,"-fffffffe"));
    /* Every join of the buffer audit still fits with the longest root. */
    char joined[160];
    for (uint32_t id=5;id<=32;++id) {
        const char *suffix=nl_name_profile_suffix(id,true); assert(suffix);
        assert(snprintf(joined,sizeof(joined),"%s%s",root,suffix)<(int)sizeof(joined));
    }
    assert(strlen(root)+sizeof("/Documents")<=96 && strlen(root)+sizeof("/Settings/Registry")<=128);
    puts("PASS one writer: layout-0 bytes unchanged, native spelling, device names, provider collisions, occupied fallback, 55-byte bound");
}

/* ---- first boot and management on layout 1 ---- */
static void profile_reply(struct acct_service *s, uint32_t uid, const char *root)
{
    struct acct_request q; struct acct_response r; fake_request(&q,ACCT_PROFILE,0,uid,NULL,NULL);
    assert(!fake_run(s,1,&q,&r) && r.body_bytes==272);
    char documents[96]; snprintf(documents,sizeof(documents),"%s/Documents",root);
    assert(!strcmp((const char *)r.body+32,root) && !strcmp((const char *)r.body+96,documents));
}
static void first_boot(const char *output)
{
    struct fake f; fake_init(&f); f.layout=1; struct acct_service s; fake_boot(&f,&s);
    assert(s.available && s.db.count==3 && acct_store_layout(&s.store)==1);
    expect_root(&f,500,"/CiukiOS/Users/CiukiAdministrator");
    expect_root(&f,501,"/CiukiOS/Users/Guest");
    expect_root(&f,1000,"/CiukiOS/Users/CiukiUser");
    restart(&f,&s);
    expect_root(&f,1000,"/CiukiOS/Users/CiukiUser"); profile_reply(&s,1000,"/CiukiOS/Users/CiukiUser");
    password(&s,1000,"","newpass12");

    /* Stored spelling; the uid is not skipped and does not name the folder. */
    assert(!create(&s,"Alice")); uint32_t alice=uid_of(&s,"Alice"); assert(alice==1001);
    expect_root(&f,alice,"/CiukiOS/Users/Alice");
    /* Device names. */
    assert(!create(&s,"CON") && !create(&s,"com1") && !create(&s,"Lpt9"));
    expect_root(&f,uid_of(&s,"CON"),"/CiukiOS/Users/CON-%08x",uid_of(&s,"CON"));
    expect_root(&f,uid_of(&s,"com1"),"/CiukiOS/Users/com1-%08x",uid_of(&s,"com1"));
    expect_root(&f,uid_of(&s,"Lpt9"),"/CiukiOS/Users/Lpt9-%08x",uid_of(&s,"Lpt9"));
    /* A folder that exists without an account (another case, or the short
     * name the directory reports) collides: uid suffix. */
    strcpy(f.occupied[f.occupied_count++],"/CiukiOS/Users/BOB");
    assert(!create(&s,"bob")); uint32_t bob=uid_of(&s,"bob");
    expect_root(&f,bob,"/CiukiOS/Users/bob-%08x",bob);
    /* img53L: an inner space is the folder name; a login no folder can
     * spell gets u<uid>, and the allocation table accepts both. */
    assert(!create(&s,"John Smith")); uint32_t john=uid_of(&s,"John Smith");
    expect_root(&f,john,"/CiukiOS/Users/John Smith");
    assert(!create(&s,"Jos\xc3\xa9")); uint32_t jose=uid_of(&s,"Jos\xc3\xa9");
    expect_root(&f,jose,"/CiukiOS/Users/u%08x",jose);
    restart(&f,&s); expect_root(&f,john,"/CiukiOS/Users/John Smith"); expect_root(&f,jose,"/CiukiOS/Users/u%08x",jose);
    /* An occupied fallback refuses the request before any reservation: no
     * generation, uid or OWNER receipt is consumed and the service stays up. */
    uint32_t next=s.store.high_uid; uint64_t generation=s.db.generation; unsigned reserves=f.reserve_calls;
    strcpy(f.occupied[f.occupied_count++],"/CiukiOS/Users/Carol");
    snprintf(f.occupied[f.occupied_count++],64,"/CiukiOS/Users/CAROL-%08X",next);
    assert(create(&s,"Carol")==-EEXIST && s.available && !s.faulted && s.db.generation==generation &&
           s.store.high_uid==next && f.reserve_calls==reserves && !uid_of(&s,"Carol"));
    f.occupied_count--; /* the fallback is free again: suffix */
    assert(!create(&s,"Carol")); expect_root(&f,uid_of(&s,"Carol"),"/CiukiOS/Users/Carol-%08x",uid_of(&s,"Carol"));

    /* A rename keeps the folder; the old login's folder stays taken. */
    struct acct_request q; struct acct_response r;
    fake_request(&q,ACCT_RENAME,s.db.generation,alice,"Alicia",NULL); assert(!fake_run(&s,1,&q,&r));
    assert(uid_of(&s,"Alicia")==alice); expect_root(&f,alice,"/CiukiOS/Users/Alice");
    restart(&f,&s); expect_root(&f,alice,"/CiukiOS/Users/Alice"); profile_reply(&s,alice,"/CiukiOS/Users/Alice");
    /* Only a kernel-attested SYSTEM SSH lineage can read eligible profiles.
     * The renamed administrator keeps Alice's committed OWNER root. */
    fake_request(&q,ACCT_ROLE,s.db.generation,alice,NULL,NULL); q.groups=ACCT_ADMIN;
    assert(!fake_run(&s,1,&q,&r));
    fake_request(&q,ACCT_ENABLE,s.db.generation,alice,NULL,NULL); q.flags=ACCT_ENABLED;
    assert(!fake_run(&s,1,&q,&r));
    struct acct_subject saved=f.peers[4].subject;
    f.peers[4].subject.uid=0; f.peers[4].subject.session_id=0;
    f.peers[4].subject.role=0; f.peers[4].subject.ssh_profile=1;
    fake_request(&q,ACCT_PROFILE,0,alice,NULL,NULL);
    assert(!fake_run(&s,4,&q,&r) && !strcmp((char *)r.body+32,"/CiukiOS/Users/Alice"));
    f.peers[4].subject.ssh_profile=0;
    assert(fake_run(&s,4,&q,&r)==-EACCES); /* SYSTEM alone */
    f.peers[4].subject.role=9;
    assert(fake_run(&s,4,&q,&r)==-EACCES); /* claimed role without attestation */
    f.peers[4].subject.ssh_profile=1; f.peers[4].subject.uid=1002;
    assert(fake_run(&s,4,&q,&r)==-EACCES);
    f.peers[4].subject.uid=0; f.peers[4].subject.session_id=1;
    assert(fake_run(&s,4,&q,&r)==-EACCES);
    f.peers[4].subject.session_id=0;
    fake_request(&q,ACCT_PROFILE,0,501,NULL,NULL);
    assert(fake_run(&s,4,&q,&r)==-EACCES); /* Guest, disabled */
    fake_request(&q,ACCT_PROFILE,0,john,NULL,NULL);
    assert(fake_run(&s,4,&q,&r)==-EACCES); /* Standard */
    f.peers[4].subject=saved;
    assert(!create(&s,"alice")); uint32_t second=uid_of(&s,"alice"); assert(second && second!=alice);
    expect_root(&f,second,"/CiukiOS/Users/alice-%08x",second);
    /* The renamed account's new login was never a folder: a later account
     * of the abandoned... no: "Alicia" is the live login, so it is refused. */
    assert(create(&s,"ALICIA")==-EINVAL);

    /* Delete, then recreate the same login: the retired root is not reused. */
    assert(!create(&s,"Dave")); uint32_t dave=uid_of(&s,"Dave"); expect_root(&f,dave,"/CiukiOS/Users/Dave");
    fake_request(&q,ACCT_DELETE,s.db.generation,dave,NULL,NULL); assert(!fake_run(&s,1,&q,&r));
    assert(!uid_of(&s,"Dave") && retired(&f,dave) && !strcmp(root_of(&f,dave),"/CiukiOS/Users/Dave"));
    restart(&f,&s);
    assert(!create(&s,"Dave")); uint32_t again=uid_of(&s,"Dave"); assert(again>dave);
    expect_root(&f,again,"/CiukiOS/Users/Dave-%08x",again);
    assert(retired(&f,dave) && !strcmp(root_of(&f,dave),"/CiukiOS/Users/Dave"));
    /* And once more: the first fallback belongs to a live account. */
    fake_request(&q,ACCT_DELETE,s.db.generation,again,NULL,NULL); assert(!fake_run(&s,1,&q,&r));
    assert(!create(&s,"dave")); uint32_t third=uid_of(&s,"dave"); assert(third>again);
    expect_root(&f,third,"/CiukiOS/Users/dave-%08x",third);

    /* img53L: a new login is at most 20 characters (account_rules.h); one
     * more is refused, 20 fit alone and with the suffix through PROFILE. */
    assert(create(&s,"abcdefghijklmnopqrstu")==-EINVAL);
    const char *longest="abcdefghij klmnopqrs"; assert(strlen(longest)==20);
    fake_request(&q,ACCT_DELETE,s.db.generation,third,NULL,NULL); assert(!fake_run(&s,1,&q,&r));
    assert(!create(&s,longest)); uint32_t wide=uid_of(&s,longest);
    expect_root(&f,wide,"/CiukiOS/Users/%s",longest); profile_reply(&s,wide,root_of(&f,wide));
    fake_request(&q,ACCT_DELETE,s.db.generation,wide,NULL,NULL); assert(!fake_run(&s,1,&q,&r));
    assert(!create(&s,longest)); uint32_t wider=uid_of(&s,longest);
    expect_root(&f,wider,"/CiukiOS/Users/%s-%08x",longest,wider); assert(strlen(root_of(&f,wider))==44);
    profile_reply(&s,wider,root_of(&f,wider));
    restart(&f,&s);
    /* No two records, live or retired, share a folder. */
    for (unsigned i=0;i<f.profile_count;++i) for (unsigned j=0;j<i;++j)
        assert(!acct_root_equal(f.profiles[i].root,f.profiles[j].root));
    static uint8_t table[512*33];size_t table_bytes=0;uint64_t sequence=0;
    assert(!acct_blob_read(&s.store,"allocations",table,sizeof(table),&table_bytes,&sequence));
    assert(table_bytes==512*(f.profile_count+1) && !memcmp(table,"CTBL",4) && a64(table+16)==sequence);
    assert(!memcmp(table+64,"CAFR",4) && a32(table+68)==f.profile_count);
    uint32_t previous=0;
    for(unsigned i=0;i<a32(table+68);i++) {
        const uint8_t *row=table+512*(i+1);uint32_t uid=a32(row+64);
        assert(uid>previous && !memcmp(row,"CAFR",4));previous=uid;
        assert(!strcmp((const char *)row+192,root_of(&f,uid)) && !memcmp(row+96,s.db.sid,12));
        assert(a32(row+68)==(retired(&f,uid)?2:1) && a64(row+88)==s.db.generation);
        for(unsigned j=0;j<f.profile_count;j++) if(f.profiles[j].uid==uid)
            assert(a64(row+72)==f.profiles[j].key && a64(row+80)==f.profiles[j].generation);
        if(uid==alice) assert(!strcmp((const char *)row+108,"Alice") && !strcmp((const char *)row+140,"Alice"));
    }
    assert(!acct_store_allocations(&s.store,&s.db));uint64_t unchanged=0;
    assert(!acct_blob_read(&s.store,"allocations",table,sizeof(table),&table_bytes,&unchanged) && unchanged==sequence);
    if(output) { FILE *file=fopen(output,"wb");assert(file && fwrite(table,1,table_bytes,file)==table_bytes && !fclose(file)); }
    for(unsigned i=0;i<FAKE_FILES;i++) if(!strcmp(f.files[i].name,"allocations")) {
        uint8_t saved=f.files[i].data[64+512+140];f.files[i].data[64+512+140]^=1;
        assert(acct_store_allocations(&s.store,&s.db)==-EIO);
        assert(f.files[i].data[64+512+140]==(uint8_t)(saved^1)); /* corrupt evidence is retained */
        f.files[i].data[64+512+140]=saved;
    }
    acct_service_close(&s); fake_destroy(&f);
    puts("PASS layout 1: built-in accounts, stored spelling, device and collision suffixes, refused occupied fallback, rename keeps folder, no retired root reused, 31-byte login");
}

/* Every durable boundary of a layout-1 CREATE: committed with its root, or absent. */
static void create_cuts(void)
{
    unsigned boundaries=0;
    for (unsigned cut=0;cut<=boundaries;++cut) {
        struct fake f; fake_init(&f); f.layout=1; struct acct_service s; fake_boot(&f,&s);
        password(&s,1000,"","newpass12");
        strcpy(f.occupied[f.occupied_count++],"/CiukiOS/Users/eve");
        struct acct_request q; struct acct_response r; fake_request(&q,ACCT_CREATE,s.db.generation,0,"Eve","password1");
        q.groups=ACCT_STANDARD; assert(!fake_reserve(&s,1,&q)); q.service=2; f.event=0; f.cut=cut;
        int e=fake_run(&s,1,&q,&r);
        if (!cut) { assert(!e); boundaries=f.event; } else assert(e==-EIO);
        restart(&f,&s);
        uint32_t eve=uid_of(&s,"Eve");
        if (eve) expect_root(&f,eve,"/CiukiOS/Users/Eve-%08x",eve);
        else assert(!root_of(&f,1001)[0] || retired(&f,1001));
        assert(!create(&s,"Frank")); expect_root(&f,uid_of(&s,"Frank"),"/CiukiOS/Users/Frank");
        if (!eve) { assert(!create(&s,"Eve")); eve=uid_of(&s,"Eve"); expect_root(&f,eve,"/CiukiOS/Users/Eve-%08x",eve); }
        acct_service_close(&s); fake_destroy(&f);
    }
    printf("PASS layout 1: all %u CREATE power cuts recover to the committed native root or none\n",boundaries);
}

/* ---- enrollment (Setup and G32 upgrade) ---- */
static void enrollment_boot(struct fake *f, struct acct_service *s, const void *source, size_t n)
{
    struct acct_bootstrap b={.state=1,.origin=3,.volume=1234,.next_uid=1001,.generation=1};
    uint8_t bytes[160]; sha256(source,n,b.seed_digest); assert(!acct_boot_encode(&b,bytes,160)); fake_put(f,"bootstrap.state",bytes,160);
    struct acct_store store=fake_store(f); assert(!acct_service_open(s,&store,1) && !s->available);
    assert(!acct_enrollment_source(s,source,n));
}
static void enrollment(void)
{
    for (unsigned imported=0;imported<2;++imported) for (unsigned layout=0;layout<2;++layout) {
        struct fake f; fake_init(&f); f.layout=(int)layout; struct acct_service s; uint8_t bytes[1400]; size_t n=0;
        if (imported) {
            struct users_db old={.count=2,.next_id=9};
            old.records[0].id=3; strcpy(old.records[0].name,"OldOne"); old.records[1].id=8; strcpy(old.records[1].name,"OldTwo");
            users_derive("abc",old.records[0].salt,10000,old.records[0].verifier);
            users_derive("defgh",old.records[1].salt,10000,old.records[1].verifier);
            n=users_encode(&old,bytes,sizeof(bytes)); assert(n);
        }
        enrollment_boot(&f,&s,imported?bytes:NULL,n);
        struct acct_request q={.operation=ACCT_ENROLL_PLAN,.service=1,.wire_operation=7,.plan_count=imported?2:1,.first_old_id=imported?8:0};
        q.plan[0].old_id=imported?3:0; strcpy(q.plan[0].name,imported?"OldOne":"PRN");
        if (imported) { q.plan[1].old_id=8; strcpy(q.plan[1].name,"OldTwo"); }
        struct acct_response r; assert(!acct_submit(&s,0,&q,sizeof(q),&r)); assert(acct_work(&s,&r)==1 && !r.error);
        if (imported) {
            f.enrollment_count=s.enrollment.map_count;
            for (unsigned i=0;i<f.enrollment_count;++i) {
                f.enrollment[i].legacy_id=s.enrollment.map[i].old_id; f.enrollment[i].uid=s.enrollment.map[i].uid;
                memcpy(f.enrollment[i].root,s.enrollment.map[i].root,64);
            }
        }
        unsigned count=s.enrollment.draft.count;
        for (unsigned i=0;i<count;++i) if (i!=1) {
            uint32_t uid=s.enrollment.draft.records[i].uid;
            fake_request(&q,ACCT_ENROLL_VERIFY,s.enrollment.generation,uid,NULL,"newpass12");
            if (imported && s.enrollment.draft.records[i].legacy_id==3) strcpy(q.old_password,"abc");
            if (imported && s.enrollment.draft.records[i].legacy_id==8) strcpy(q.old_password,"defgh");
            assert(!fake_run(&s,0,&q,&r));
        }
        assert(s.available && f.profile_count==count);
        if (layout) {
            expect_root(&f,500,"/CiukiOS/Users/CiukiAdministrator"); expect_root(&f,501,"/CiukiOS/Users/Guest");
        } else assert(!strcmp(root_of(&f,500),"/Windows/Profiles/u000001f4") && !strcmp(root_of(&f,501),"/Windows/Profiles/u000001f5"));
        if (imported) {
            /* A G32 profile keeps the legacy root it has, on either layout. */
            assert(!strcmp(root_of(&f,uid_of(&s,"OldOne")),"/Windows/Profiles/u00000003") &&
                   !strcmp(root_of(&f,uid_of(&s,"OldTwo")),"/Windows/Profiles/u00000008"));
        } else if (layout) expect_root(&f,uid_of(&s,"PRN"),"/CiukiOS/Users/PRN-%08x",uid_of(&s,"PRN"));
        else assert(!strcmp(root_of(&f,1000),"/Windows/Profiles/u000003e8"));
        acct_service_close(&s); fake_destroy(&f);
    }
    puts("PASS enrollment: Setup account and built-ins native on layout 1, retained G32 roots kept, layout 0 unchanged");
}

/* ---- owner_kernel.c staging on a real tree ---- */
static char tree_base[400];
static int host(const char *path, char out[1024])
{ return snprintf(out,1024,"%s%s",tree_base,path)<1024?0:-ENAMETOOLONG; }
static int t_inspect(void *c, const char *path, int *directory, uint64_t *size)
{
    (void)c; char p[1024]; struct stat st; if (host(path,p)) return -ENAMETOOLONG;
    if (stat(p,&st)) return -errno;
    *directory=S_ISDIR(st.st_mode); *size=(uint64_t)st.st_size; return 0;
}
static unsigned mkdirs; /* below /CiukiOS only */
static int t_mkdir(void *c, const char *path)
{ (void)c; char p[1024]; if (host(path,p)) return -ENAMETOOLONG; if (!strncmp(path,"/CiukiOS",8)) mkdirs++; return mkdir(p,0700)?-errno:0; }
static int t_list(void *c, const char *path, int (*each)(void *, const struct acct_tree_entry *), void *arg)
{
    (void)c; char p[1024]; if (host(path,p)) return -ENAMETOOLONG;
    DIR *d=opendir(p); if (!d) return -errno;
    int e=0; struct dirent *entry;
    while (!e && (entry=readdir(d))) {
        if (!strcmp(entry->d_name,".") || !strcmp(entry->d_name,"..")) continue;
        struct acct_tree_entry out; memset(&out,0,sizeof(out)); snprintf(out.name,sizeof(out.name),"%s",entry->d_name);
        char child[1400]; snprintf(child,sizeof(child),"%s/%s",p,entry->d_name); struct stat st;
        if (stat(child,&st)) { e=-errno; break; }
        out.directory=S_ISDIR(st.st_mode); out.size=(uint64_t)st.st_size; e=each(arg,&out);
    }
    closedir(d); return e;
}
static int t_read(void *c, const char *path, uint64_t offset, void *buffer, size_t bytes, size_t *done)
{
    (void)c; char p[1024]; if (host(path,p)) return -ENAMETOOLONG;
    int fd=open(p,O_RDONLY); if (fd<0) return -errno;
    ssize_t n=pread(fd,buffer,bytes,(off_t)offset); int e=n<0?-errno:0; close(fd);
    if (!e) *done=(size_t)n;
    return e;
}
static int t_write(void *c, const char *path, uint64_t offset, const void *data, size_t bytes)
{
    (void)c; char p[1024]; if (host(path,p)) return -ENAMETOOLONG;
    int fd=open(p,offset?O_WRONLY:O_WRONLY|O_CREAT|O_TRUNC,0600); if (fd<0) return -errno;
    ssize_t n=pwrite(fd,data,bytes,(off_t)offset); int e=n!=(ssize_t)bytes?-EIO:0; close(fd); return e;
}
static int t_rename(void *c, const char *from, const char *to)
{ (void)c; char a[1024], b[1024]; if (host(from,a) || host(to,b)) return -ENAMETOOLONG; return rename(a,b)?-errno:0; }
static int t_remove(void *c, const char *path)
{ (void)c; char p[1024]; if (host(path,p)) return -ENAMETOOLONG; return unlink(p)?-errno:0; }
static int t_rmdir(void *c, const char *path)
{ (void)c; char p[1024]; if (host(path,p)) return -ENAMETOOLONG; return rmdir(p)?-errno:0; }
static int t_sync(void *c, const char *path)
{ (void)c; int d=0; uint64_t s=0; return t_inspect(0,path,&d,&s); }
static int t_short(void *c,const char *path,uint8_t out[11])
{ (void)c;assert(!strcmp(path,"/CiukiOS/Users/Alice"));memcpy(out,"ALICE~7    ",11);return 0; }
static int t_fixup(void *c,const char *path,const char *marker,size_t bytes)
{ (void)c;char directory[1024];assert(!host(path,directory));return acct_profile_fixup_at(directory,path,marker,bytes,NULL); }
static const struct acct_tree_io tree={ NULL, t_inspect, t_mkdir, t_list, t_read, t_write, t_rename, t_remove, t_rmdir, t_sync, t_short, t_fixup };
static int is_directory(const char *format, ...) __attribute__((format(printf,1,2)));
static int is_directory(const char *format, ...)
{
    char path[512]; va_list ap; va_start(ap,format); vsnprintf(path,sizeof(path),format,ap); va_end(ap);
    int d=0; uint64_t s=0; return !t_inspect(0,path,&d,&s) && d;
}
static unsigned entries(const char *path)
{
    char p[1024]; assert(!host(path,p)); DIR *d=opendir(p); assert(d); unsigned n=0; struct dirent *e;
    while ((e=readdir(d))) if (strcmp(e->d_name,".") && strcmp(e->d_name,"..")) n++;
    closedir(d); return n;
}
/* fx-ownertimeout: a batch exchange the kernel is still working on is not
 * abandoned at 5 s (the evidence boot's first RESERVE: "OWNER timeout op=7
 * ... elapsed_ms=5023", then no account database for the whole boot);
 * queries keep the 5 s bound (owner-timeout case) and a link the kernel
 * revoked is seen within one wait slice. */
static void owner_slow_batch(void)
{
    static struct acct_owner_link link; struct acct_owner owner; assert(!acct_owner_kernel(&link,&tree,&owner));
    uint8_t request[160], reply[16]; size_t used=0; memset(request,0,sizeof(request)); w32(request+8,7);
    timeout_link=4; timeout_clock=0; timeout_slice_max=0;
    assert(!owner.call(owner.ctx,request,sizeof(request),reply,sizeof(reply),&used));
    assert(used==4 && !memcmp(reply,"OKAY",4) && timeout_clock>=12000 && timeout_clock<12000+250 && timeout_slice_max<=250);
    timeout_link=5; timeout_clock=0; timeout_slice_max=0;
    assert(owner.call(owner.ctx,request,sizeof(request),reply,sizeof(reply),&used)==-ESRCH);
    assert(timeout_clock>=5000 && timeout_clock<5000+250 && link.fd==-1);
    static const char transport[]="[accounts] OWNER transport op=7 phase=reply result=-3 elapsed_ms=";
    assert(!strncmp(timeout_log,transport,sizeof(transport)-1));
    timeout_link=4; timeout_clock=0; /* a query keeps the 5 s bound */
    assert(acct_owner_kernel_identity(&link,NULL,NULL)==-ETIMEDOUT && timeout_clock==5000);
    timeout_link=0;
    puts("PASS fx-ownertimeout OWNER batch: reply at 12 s accepted (waits sliced at 250 ms), revoked link seen at 5 s, queries still bounded at 5 s");
}
static void staging(const char *base)
{
    snprintf(tree_base,sizeof(tree_base),"%s",base);
    char p[1024];
    static const char *const made[]={"/System","/System/Security","/System/Security/Staging","/Windows","/Windows/Profiles"};
    for (unsigned i=0;i<sizeof(made)/sizeof(*made);++i) { assert(!host(made[i],p)); assert(!mkdir(p,0700)); }
    static struct acct_owner_link link; struct acct_owner owner; assert(!acct_owner_kernel(&link,&tree,&owner));
    assert(owner.layout && owner.layout(owner.ctx)==-ENOSYS); /* no OWNER link here: never guessed */
    static struct acct_owner_request q; memset(&q,0,sizeof(q));
    q.sid[0]=1; q.volume=77; q.transaction=5; q.count=3;
    q.bindings[0]=(struct acct_owner_binding){.uid=500,.action=ACCT_OWNER_CREATE,.volume=77};
    strcpy(q.bindings[0].root,"/CiukiOS/Users/CiukiAdministrator");
    q.bindings[1]=(struct acct_owner_binding){.uid=1000,.action=ACCT_OWNER_CREATE,.volume=77};
    strcpy(q.bindings[1].root,"/CiukiOS/Users/abcdefghijklmnopqrstuvwxyz01234-000003e8");
    q.bindings[2]=(struct acct_owner_binding){.uid=1001,.action=ACCT_OWNER_CREATE,.volume=77};
    strcpy(q.bindings[2].root,"/Windows/Profiles/u000003e9");
    static uint8_t manifest[ACCT_MANIFEST_MAX]; size_t bytes=0;
    assert(!is_directory("/CiukiOS/Users"));
    assert(!owner.stage(owner.ctx,&q,manifest,sizeof(manifest),&bytes) && bytes==64+256*3);
    /* The users folder is created only because it was missing. */
    assert(is_directory("/CiukiOS/Users") && !entries("/CiukiOS/Users"));
    static const char *const native[]={"Desktop","Documents","Documents/Saves","Pictures","Music","Videos","Downloads",
        "Start Menu","Start Menu/Programs","Start Menu/Programs/StartUp","AppData","AppData/Roaming","AppData/Local",
        "AppData/Local/Temp","AppData/Local/CiukiOS","AppData/Local/CiukiOS/Logs","Favorites","Recent","SendTo",
        "Templates","NetHood","PrintHood","Settings","Settings/Registry","Settings/Restart","Settings/DOS"};
    static const char *const top[]={"Desktop","Documents","Pictures","Music","Videos","Downloads","Start Menu","AppData",
        "Favorites","Recent","SendTo","Templates","NetHood","PrintHood","Settings"};
    for (unsigned b=0;b<2;++b) {
        char staged[64]; snprintf(staged,sizeof(staged),"/System/Security/Staging/g%016x/p%08x",5,q.bindings[b].uid);
        for (unsigned i=0;i<sizeof(native)/sizeof(*native);++i) assert(is_directory("%s/%s",staged,native[i]));
        /* Exactly the native set: nothing of the legacy skeleton. */
        assert(entries(staged)==sizeof(top)/sizeof(*top));
        assert(!is_directory("%s/Application Data",staged) && !is_directory("%s/Documents/Desktop",staged));
        char sub[128]; snprintf(sub,sizeof(sub),"%s/AppData",staged); assert(entries(sub)==2);
        snprintf(sub,sizeof(sub),"%s/AppData/Local",staged); assert(entries(sub)==2);
        snprintf(sub,sizeof(sub),"%s/Settings",staged); assert(entries(sub)==3);
        snprintf(sub,sizeof(sub),"%s/Documents",staged); assert(entries(sub)==1);
        const uint8_t *row=manifest+64+256*b;
        assert(a32(row)==q.bindings[b].uid && !a32(row+4) && a32(row+8)==ACCT_OWNER_CREATE && a32(row+12)==1 &&
               !strcmp((const char *)row+16,q.bindings[b].root) && azero(row+80,64) && !strcmp((const char *)row+144,staged));
        uint8_t digest[32]; assert(!owner.tree_digest(owner.ctx,5,q.bindings[b].uid,digest) && !memcmp(digest,row+208,32));
    }
    /* The same call still gives a layout-0 root the legacy skeleton. */
    const char *legacy="/System/Security/Staging/g0000000000000005/p000003e9";
    assert(is_directory("%s/Application Data",legacy) && is_directory("%s/Documents/Desktop",legacy) &&
           is_directory("%s/Start Menu/Programs/StartUp",legacy) && is_directory("%s/Settings",legacy) &&
           !is_directory("%s/AppData",legacy) && !is_directory("%s/Desktop",legacy) && entries(legacy)==8);
    assert(a32(manifest+64+256*2+12)==1 && !a32(manifest+64+256*2+4));
    /* The shared manifest check accepts the staged batch. */
    sha256(manifest,bytes,q.manifest_digest); memset(q.target_digest,1,32);
    assert(!acct_manifest_validate(&q,manifest,bytes));
    /* An existing users folder is left alone (no mkdir on it or above it). */
    q.transaction=6; unsigned before=mkdirs;
    assert(!owner.stage(owner.ctx,&q,manifest,sizeof(manifest),&bytes));
    assert(before==2 && mkdirs==before);
    /* A file where the users folder belongs refuses the batch. */
    assert(!host("/CiukiOS/Users",p)); assert(!rmdir(p)); int fd=open(p,O_WRONLY|O_CREAT,0600); assert(fd>=0); close(fd);
    q.transaction=7; assert(owner.stage(owner.ctx,&q,manifest,sizeof(manifest),&bytes)==-ENOTDIR);
    /* A retained G32 root (legacy syntax, another id) is still copied, never
     * rebuilt; a native-looking root is never mistaken for one. */
    assert(!unlink(p)); assert(!host("/Windows/Profiles/u00000003",p)); assert(!mkdir(p,0700));
    assert(!host("/Windows/Profiles/u00000003/data.txt",p)); fd=open(p,O_WRONLY|O_CREAT,0600); assert(fd>=0 && write(fd,"old",3)==3); close(fd);
    q.transaction=8; q.count=1; q.bindings[0]=(struct acct_owner_binding){.uid=1000,.action=ACCT_OWNER_CREATE,.volume=77};
    strcpy(q.bindings[0].root,"/Windows/Profiles/u00000003");
    assert(!owner.stage(owner.ctx,&q,manifest,sizeof(manifest),&bytes));
    assert(a32(manifest+64+4)==3 && a32(manifest+64+12)==2 && !strcmp((const char *)manifest+64+80,"/Windows/Profiles/u00000003"));
    int d=1; uint64_t size=0;
    assert(!t_inspect(0,"/System/Security/Staging/g0000000000000008/p000003e8/data.txt",&d,&size) && !d && size==3);
    assert(entries("/System/Security/Staging/g0000000000000008/p000003e8")==1);
    /* The production OWNER adapter reads the sealed marker, preserves the
     * provider's actual SFN and calls the native-profile format adapters. */
    static const char *const locations[]={"/CiukiOS/Users","/CiukiOS/Users/Alice","/CiukiOS/Users/Alice/Desktop",
        "/CiukiOS/Users/Alice/Recent","/System/Update"};
    for(unsigned i=0;i<sizeof(locations)/sizeof(*locations);i++) assert(!t_mkdir(NULL,locations[i]));
    static const char marker[]="CIUKI-NATIVE-LAYOUT 1\n"
        "view\t/Windows/Profiles/u000003e8/Documents/Desktop\t/CiukiOS/Users/Alice/Desktop\n"
        "view\t/Windows/Profiles/u000003e8\t/CiukiOS/Users/Alice\nend\n";
    assert(!t_write(NULL,"/System/Update/NATIVE.LAY",0,marker,sizeof(marker)-1));
    struct desk_launch_record record={.show=1};strcpy(record.label,"Game");
    strcpy(record.target,"/Windows/Profiles/u000003e8/Documents/game.exe");
    strcpy(record.directory,"/Windows/Profiles/u000003e8/Documents");
    uint8_t encoded[DESK_LINK_BYTES];unsigned encoded_bytes=desk_link_encode(&record,encoded,sizeof(encoded));assert(encoded_bytes);
    assert(!t_write(NULL,"/CiukiOS/Users/Alice/Desktop/Game.lnk",0,encoded,encoded_bytes));
    uint8_t alias[11];char old_root[64];
    assert(!owner.profile_names(owner.ctx,"/CiukiOS/Users/Alice",alias,old_root));
    assert(!memcmp(alias,"ALICE~7    ",11) && !strcmp(old_root,"/Windows/Profiles/u000003e8"));
    assert(!owner.profile_names(owner.ctx,"/CiukiOS/Users/Alice",alias,old_root));
    size_t received=0;assert(!t_read(NULL,"/CiukiOS/Users/Alice/Desktop/Game.lnk",0,encoded,sizeof(encoded),&received));
    assert(desk_link_decode(encoded,(unsigned)received,&record));
    assert(!strcmp(record.target,"/CiukiOS/Users/Alice/Documents/game.exe") &&
           !strcmp(record.directory,"/CiukiOS/Users/Alice/Documents"));
    assert(!t_inspect(NULL,"/CiukiOS/Users/Alice/Desktop/Game.lnk.nlb",&d,&size) && !d);
    assert(!t_write(NULL,"/System/Update/NATIVE.LAY",0,"bad",3));
    assert(owner.profile_names(owner.ctx,"/CiukiOS/Users/Alice",alias,old_root)==-EIO);
    puts("PASS staging: native folder set for native roots, legacy skeleton and retained G32 copy unchanged, users folder created only when missing");
}

int main(int argc, char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    assert(argc>=2);
    if (!strcmp(argv[1],"helper")) helper();
    else if (!strcmp(argv[1],"owner-timeout")) owner_timeout();
    else if (!strcmp(argv[1],"owner-refusal")) owner_refusal();
    else if (!strcmp(argv[1],"owner-slow-batch")) owner_slow_batch();
    else if (!strcmp(argv[1],"manage-retry")) { assert(argc==4); management_retry(argv[2],argv[3]); }
    else if (!strcmp(argv[1],"manage-cancel")) { assert(argc==3); management_cancel(argv[2]); }
    else if (!strcmp(argv[1],"manage-hard")) management_hard_error();
    else if (!strcmp(argv[1],"first-boot")) first_boot(argc>2?argv[2]:NULL);
    else if (!strcmp(argv[1],"create-cuts")) create_cuts();
    else if (!strcmp(argv[1],"enrollment")) enrollment();
    else if (!strcmp(argv[1],"staging")) { assert(argc==3); staging(argv[2]); }
    else return 2;
    return 0;
}
