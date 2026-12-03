/* Phonebook I/O and modem waits never run on the browser UI thread.
 * SPDX-License-Identifier: MIT */
#include "autodial.h"
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
struct ciuki_autodial { char profile[512],entry[48],password[128]; cp_dun_call call;unsigned refs;int stop,result; };
static void wipe(void *v,size_t n) {volatile unsigned char *p=v;while(n--)*p++=0;}
void ciuki_autodial_release(struct ciuki_autodial *d)
{ if(d && !__atomic_sub_fetch(&d->refs,1,__ATOMIC_ACQ_REL)) {wipe(d,sizeof(*d));free(d);} }
void ciuki_autodial_cancel(struct ciuki_autodial *d) {if(d)__atomic_store_n(&d->stop,1,__ATOMIC_RELEASE);}
int ciuki_autodial_poll(struct ciuki_autodial *d) {return __atomic_load_n(&d->result,__ATOMIC_ACQUIRE);}
static void *worker(void *v)
{
    struct ciuki_autodial *d=v;
    struct cp_dun_request *q=calloc(1,sizeof(*q));struct cp_dun_view *book=calloc(1,sizeof(*book));int e=-ENOMEM;
    int owned=0;uint32_t generation=0,slot=0;
    if(q && book) {
        q->operation=CP_DUN_READ;e=cp_dun_run(d->profile,q,book,d->call);
        unsigned at=0;while(!e && at<CP_DUN_ENTRIES && strcmp(book->entries[at].name,d->entry))at++;
        if(!e && at==CP_DUN_ENTRIES)e=-ENOENT;
        if(!e) {
            q->entry=book->entries[at];q->operation=CP_DUN_CONNECT;q->index=at;q->generation=book->generation;
            slot=q->entry.connection.flags&CIUKI_DUN_VPN;
            q->live=(struct ciuki_dialup){.version=1,.size=sizeof(q->live),.flags=slot};e=d->call(CIUKI_DUN_GET,&q->live);
            if(!e && q->live.state!=CIUKI_DUN_OFFLINE && q->live.state!=CIUKI_DUN_FAILED)e=-EBUSY;
            memcpy(q->entry.connection.password,d->password,sizeof(d->password));wipe(d->password,sizeof(d->password));
            if(__atomic_load_n(&d->stop,__ATOMIC_ACQUIRE))e=-ECANCELED;
            if(!e) {e=cp_dun_run(d->profile,q,book,d->call);if(!e) {owned=1;generation=book->live.generation;}}
        }
        for(unsigned tick=0;!e;tick++) {
            struct ciuki_dialup r={.version=1,.size=sizeof(r),.flags=slot};e=d->call(CIUKI_DUN_GET,&r);
            if(!e && r.generation!=generation) {owned=0;e=-ECONNRESET;}
            if(__atomic_load_n(&d->stop,__ATOMIC_ACQUIRE))e=-ECANCELED;
            if(!e && r.state==CIUKI_DUN_CONNECTED)break;
            if(!e && (r.state==CIUKI_DUN_FAILED || r.state==CIUKI_DUN_OFFLINE))e=r.error<0?r.error:-ECONNREFUSED;
            if(!e && tick>=1200)e=-ETIMEDOUT;
            if(!e) {struct timespec pause={.tv_nsec=100000000};nanosleep(&pause,NULL);}
        }
    }
    if(e && owned) {struct ciuki_dialup r={.version=1,.size=sizeof(r),.flags=slot,.generation=generation};(void)d->call(CIUKI_DUN_DISCONNECT,&r);}
    if(q)wipe(q,sizeof(*q));if(book)wipe(book,sizeof(*book));free(q);free(book);wipe(d->password,sizeof(d->password));
    __atomic_store_n(&d->result,e?e:1,__ATOMIC_RELEASE);ciuki_autodial_release(d);return NULL;
}
struct ciuki_autodial *ciuki_autodial_start(const char *profile,const char *entry,const char *password,cp_dun_call call)
{
    if(!profile || !entry || !password || !call || strlen(profile)>=512 || !*entry || strlen(entry)>=48 || strlen(password)>=128)return NULL;
    struct ciuki_autodial *d=calloc(1,sizeof(*d));if(!d)return NULL;
    strcpy(d->profile,profile);strcpy(d->entry,entry);strcpy(d->password,password);d->call=call;d->refs=2;
    pthread_t thread;if(pthread_create(&thread,NULL,worker,d)) {d->refs=1;ciuki_autodial_release(d);return NULL;}
    pthread_detach(thread);return d;
}
