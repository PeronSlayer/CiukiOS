/* Real phonebook/worker, fake native DUN boundary. SPDX-License-Identifier: MIT */
#include "sdk/netsurf/port/autodial.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static unsigned generation=1,state,connects,disconnects,mode;
static int call(unsigned operation,struct ciuki_dialup *r)
{
    if(operation==CIUKI_DUN_CONNECT) {
        assert(r->generation==generation && !strcmp(r->password,"Secret"));
        generation++;state=CIUKI_DUN_DIALING;__atomic_add_fetch(&connects,1,__ATOMIC_RELEASE);
    } else if(operation==CIUKI_DUN_DISCONNECT) {
        /* A stale worker must never hang up a replacement connection. */
        assert(r->generation==generation);state=CIUKI_DUN_OFFLINE;disconnects++;
    } else assert(operation==CIUKI_DUN_GET);
    if(state==CIUKI_DUN_DIALING && __atomic_load_n(&mode,__ATOMIC_ACQUIRE)==1)state=CIUKI_DUN_CONNECTED;
    if(state==CIUKI_DUN_DIALING && __atomic_load_n(&mode,__ATOMIC_ACQUIRE)==2)state=CIUKI_DUN_FAILED;
    r->generation=generation;r->state=state;r->error=state==CIUKI_DUN_FAILED?-ECONNREFUSED:0;return 0;
}
static void pause_ms(void) {struct timespec t={.tv_nsec=10000000};nanosleep(&t,NULL);}
static int wait_done(struct ciuki_autodial *d)
{ for(unsigned i=0;i<500;i++){int result=ciuki_autodial_poll(d);if(result)return result;pause_ms();}assert(!"DUN worker timeout");return 0; }
int main(int argc,char **argv)
{
    assert(argc==2);struct cp_dun_request *q=calloc(1,sizeof(*q));struct cp_dun_view *book=calloc(1,sizeof(*book));assert(q&&book);
    assert(!cp_dun_run(argv[1],q,book,call));q->generation=book->generation;q->operation=CP_DUN_SAVE;
    strcpy(q->entry.name,"ISP");q->entry.connection=(struct ciuki_dialup){.version=1,.size=sizeof(q->entry.connection),.baud=57600};
    strcpy(q->entry.connection.phone,"5551234");strcpy(q->entry.connection.user,"User");
    assert(!cp_dun_run(argv[1],q,book,call));free(q);free(book);
    struct ciuki_autodial *d=ciuki_autodial_start(argv[1],"Missing","Secret",call);assert(d&&wait_done(d)==-ENOENT);ciuki_autodial_release(d);
    mode=1;d=ciuki_autodial_start(argv[1],"ISP","Secret",call);assert(d && wait_done(d)==1);ciuki_autodial_release(d);assert(connects==1&&!disconnects);
    state=CIUKI_DUN_OFFLINE;mode=0;d=ciuki_autodial_start(argv[1],"ISP","Secret",call);assert(d);
    for(unsigned i=0;__atomic_load_n(&connects,__ATOMIC_ACQUIRE)<2;i++){assert(i<500);pause_ms();}
    ciuki_autodial_cancel(d);assert(wait_done(d)==-ECANCELED);ciuki_autodial_release(d);assert(disconnects==1);
    mode=2;d=ciuki_autodial_start(argv[1],"ISP","Secret",call);assert(d && wait_done(d)==-ECONNREFUSED);ciuki_autodial_release(d);assert(disconnects==2);
    state=CIUKI_DUN_CONNECTED;mode=0;d=ciuki_autodial_start(argv[1],"ISP","Secret",call);assert(d && wait_done(d)==-EBUSY);ciuki_autodial_release(d);assert(disconnects==2);
    /* The private phonebook contains no supplied connection password. */
    char path[600];snprintf(path,sizeof(path),"%s/DIALUP.DAT",argv[1]);FILE *f=fopen(path,"rb");assert(f);char data[16384];size_t n=fread(data,1,sizeof(data),f);fclose(f);
    for(size_t i=0;i+6<=n;i++)assert(memcmp(data+i,"Secret",6));
    puts("PASS automatic DUN: saved entry, connect, unavailable entry, cancellation/hangup, failure, existing-call ownership, no persisted password");return 0;
}
