/* Production mouse registry worker lifecycle, deterministic scheduler/transport.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../../apps/desktop/protocol.h"
#include "../../../apps/desktop/mouse_settings.h"
struct cp_job {int started,done; void (*work)(void *); void *arg;};
static int cp_job_ready(struct cp_job *j) {return j->started && j->done;}
static void cp_job_finish(struct cp_job *j) {j->started=j->done=0;}
static int cp_job_start(struct cp_job *j,void (*work)(void *),void *arg,void (*wake)(void *),void *ctx)
{(void)wake;(void)ctx;assert(!j->started);j->started=1;j->work=work;j->arg=arg;return 0;}
struct config {int fields[DESK_INPUT_VALUES];};
struct desktop {
    struct {struct config cfg;int gate,want_save;} sh;
    struct {int state;} power;
    unsigned mouse_registry_dirty;int shell;uint64_t now_ns,input_volatile_mask;uint32_t input_saved[DESK_INPUT_VALUES];
    void (*wake)(void *);void *wake_ctx;
};
static int *cfg_input_field(struct config *c,unsigned key) {assert(key && key<=DESK_INPUT_VALUES);return &c->fields[key-1];}
static unsigned notifications,writes;
static void desk_preferences_changed(struct desktop *d) {(void)d;notifications++;}
static void desk_worker_role(const char *s) {(void)s;}
static uint32_t stored[4]={6,10,1,10};
static unsigned stored_mask=15;
static int unavailable;
static uint32_t exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    (void)n;assert(cap>=sizeof(struct w32r_reply)+12);
    if(unavailable) return 1062;
    const struct w32r_request *q=in;
    const char *path=(const char *)in+sizeof(*q),*name=path+q->path_bytes;
    const uint8_t *data=(const uint8_t *)name+q->name_bytes;
    struct w32r_reply r={.version=W32R_VERSION,.key=42};char value[12];
    unsigned i=0;for(;i<4 && strcmp(name,desk_mouse_value_name(i));i++) {}
    if(q->op==W32R_OPEN || q->op==W32R_CREATE) assert(q->key==W32R_HKCU && !strcmp(path,"Control Panel\\Mouse"));
    else if(q->op==W32R_QUERY) {
        assert(i<4);
        if(!(stored_mask&(1u<<i))) r.error=2;
        else {r.type=1;r.data_bytes=(uint32_t)snprintf(value,sizeof(value),"%u",stored[i])+1;}
    } else if(q->op==W32R_SET) {
        assert(i<4 && q->type==1 && q->data_bytes>=2 && !data[q->data_bytes-1]);
        unsigned v=0;for(unsigned k=0;k+1<q->data_bytes;k++) {assert(data[k]>='0' && data[k]<='9');v=v*10+data[k]-'0';}
        stored[i]=v;stored_mask|=1u<<i;writes++;
    } else assert(q->op==W32R_CLOSE);
    memcpy(out,&r,sizeof(r));if(r.data_bytes)memcpy((char *)out+sizeof(r),value,r.data_bytes);
    *used=sizeof(r)+r.data_bytes;return 0;
}
static desk_explorer_exchange desk_w32_exchange=exchange;
#include "../../../apps/desktop/mouse_registry.inc"
static struct desktop d;
static void complete(void)
{assert(mouse_registry.job.started);mouse_registry.job.work(mouse_registry.job.arg);mouse_registry.job.done=1;mouse_registry_service(&d);}
static int *field(unsigned i) {return cfg_input_field(&d.sh.cfg,mouse_input_key(i));}
int main(void)
{
    d.shell=1;*field(0)=6;*field(1)=10;*field(2)=1;*field(3)=10;
    stored[0]=4;stored[2]=2;
    mouse_registry_logon(&d);mouse_registry_service(&d);assert(!writes);complete();
    assert(*field(0)==4 && *field(2)==2 && d.sh.want_save && notifications==1 && !mouse_registry.job.started);
    *field(1)=12;mouse_registry_service(&d);complete();assert(stored[1]==12 && writes==1);
    uint64_t bit=UINT64_C(1)<<(DESK_INPUT_MOUSE_ACCELERATION-1);
    d.input_saved[DESK_INPUT_MOUSE_ACCELERATION-1]=2;d.input_volatile_mask=bit;*field(2)=0;
    mouse_registry_service(&d);assert(!mouse_registry.job.started && stored[2]==2 && writes==1);
    d.input_volatile_mask=0;mouse_registry_service(&d);complete();assert(stored[2]==0 && writes==2);
    /* Local setting changes while the logon read is outstanding win. */
    mouse_registry_logon(&d);mouse_registry_service(&d);*field(0)=8;complete();
    assert(*field(0)==8 && mouse_registry.job.started);complete();assert(stored[0]==8);
    unavailable=1;*field(1)=15;mouse_registry_service(&d);complete();
    assert(mouse_registry.retry_ns && !mouse_registry.job.started);
    assert(mouse_registry_deadline(&d)==mouse_registry.retry_ns);
    d.sh.gate=1;assert(mouse_registry_deadline(&d)==UINT64_MAX);d.sh.gate=0;
    d.power.state=1;assert(mouse_registry_deadline(&d)==UINT64_MAX);d.power.state=0;
    desk_w32_exchange=NULL;assert(mouse_registry_deadline(&d)==UINT64_MAX);desk_w32_exchange=exchange;
    unavailable=0;d.now_ns=mouse_registry.retry_ns;mouse_registry_service(&d);complete();assert(stored[1]==15);
    assert(!mouse_registry.retry_ns && mouse_registry_deadline(&d)==UINT64_MAX);
    /* An extended outage must not turn an unread hive into a write target.
     * An explicit persistent SPI write made meanwhile still wins on recovery,
     * even if it equals the original local value. */
    unsigned before=writes;
    stored[0]=3;stored[1]=9;stored[2]=2;stored[3]=17;
    mouse_registry_logon(&d);unavailable=1;
    for(unsigned k=0;k<35;k++) {
        d.now_ns=mouse_registry.retry_ns;
        mouse_registry_service(&d);complete();
        assert(!mouse_registry.job.started && mouse_registry.logon && writes==before);
        assert(mouse_registry_deadline(&d)>d.now_ns);
    }
    d.mouse_registry_dirty|=1u;
    unsigned local=(unsigned)*field(0);
    unavailable=0;d.now_ns=mouse_registry.retry_ns;mouse_registry_service(&d);complete();
    assert((unsigned)*field(0)==local && *field(1)==9 && *field(2)==2 && *field(3)==17);
    assert(mouse_registry.job.started);complete();
    assert(writes==before+1 && stored[0]==local && stored[1]==9 && stored[2]==2 && stored[3]==17);
    /* Shutdown suspends normal submissions, but session flush drains the
     * final durable snapshot, reaps completion and leaves volatile SPI alone. */
    d.power.state=1;*field(1)=18;
    mouse_registry_service(&d);assert(!mouse_registry.job.started);
    assert(mouse_registry_drain(&d)==-EAGAIN && mouse_registry.job.started);
    assert(mouse_registry_deadline(&d)==UINT64_MAX);complete();
    assert(!mouse_registry.job.started && !mouse_registry_drain(&d) && stored[1]==18);
    d.input_saved[DESK_INPUT_MOUSE_ACCELERATION-1]=2;d.input_volatile_mask=bit;*field(2)=0;
    assert(!mouse_registry_drain(&d) && stored[2]==2);
    unavailable=1;*field(1)=19;
    assert(mouse_registry_drain(&d)==-EAGAIN);complete();
    assert(mouse_registry_drain(&d)==-EAGAIN && !mouse_registry.job.started);
    unavailable=0;d.now_ns=mouse_registry.retry_ns;
    assert(mouse_registry_drain(&d)==-EAGAIN);complete();
    assert(!mouse_registry_drain(&d) && stored[1]==19);
    /* The old user has drained. A profile switch imports the next hive,
     * instead of reusing the previous user's mirror cache. */
    before=writes;d.power.state=0;d.input_volatile_mask=0;
    *field(0)=6;*field(1)=10;*field(2)=1;*field(3)=10;
    stored[0]=5;stored[1]=13;stored[2]=0;stored[3]=3;
    mouse_registry_logon(&d);mouse_registry_service(&d);complete();
    assert(!mouse_registry.job.started && writes==before && !d.mouse_registry_dirty);
    assert(*field(0)==5 && *field(1)==13 && *field(2)==0 && *field(3)==3);
    puts("PASS fx-mouseaccel session drain: final durable writes, completed jobs reaped during shutdown, volatile settings excluded, failures remain retryable");
    puts("PASS fx-mouseaccel production registry worker: logon, concurrent edit, durable/volatile writes, retry without frame I/O");
}
