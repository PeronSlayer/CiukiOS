/* Real /dev/net role and session authorization, no user-space identity setters.
 * SPDX-License-Identifier: MIT */
#define NETWORK_LOGON_RUNTIME 1
#include "network_policy_test.c"
#undef main
volatile uint64_t g_ticks=100;
static struct ciuki_network_logon *user_record;
static unsigned scopes;static uint32_t session_state=CIUKI_SECURITY_SESSION_ACTIVE;
void *(kzalloc)(size_t n) {return calloc(1,n);}
void kfree(void *p) {free(p);}
int copy_from_user(void *p,uint32_t address,uint32_t n) {assert(address==1 && n==sizeof(*user_record));memcpy(p,user_record,n);return 0;}
int copy_to_user(uint32_t address,const void *p,uint32_t n) {assert(address==1 && n==sizeof(*user_record));memcpy(user_record,p,n);return 0;}
bool security_process_live(const struct process *p) {return p && p->state==PROC_LIVE;}
bool security_system(const struct process *p) {return p->subject && !p->subject->credential.uid;}
uint32_t security_role(const struct process *p) {return p->pid;}
int security_session_credential(uint32_t session,struct ciuki_credential *c)
{if(session!=7)return -ESRCH;*c=(struct ciuki_credential){.uid=1000,.session_id=7};return 0;}
int security_session_query(struct process *p,uint32_t session,uint32_t *state)
{(void)p;if(session!=7)return -ESRCH;*state=session_state;return 0;}
int security_session_profile(uint32_t session,struct ciuki_security_profile *p)
{if(session!=7)return -ESRCH;memset(p,0,sizeof(*p));p->uid=1000;strcpy(p->path,"/Windows/Profiles/u000003e8");p->path_bytes=(uint32_t)strlen(p->path)+1;return 0;}
/* 649229d24: the logon and restore scopes yield through a pause callback (a storage wait under them called
 * a missing pause and panicked the logon task); its tick sleep is recorded here. */
static unsigned pauses;
void task_sleep_ms(uint32_t ms) {assert(ms==1);pauses++;}
void fs_request_enter(struct fs_request_scope *scope,const struct vfs_request *request)
{(void)scope;assert(!scopes++ && request->deadline==g_ticks+20000 && request->now(NULL)==g_ticks && request->pause);
 unsigned before=pauses;request->pause(NULL);assert(pauses==before+1);}
void fs_request_leave(struct fs_request_scope *scope) {(void)scope;assert(scopes--==1);}
int vfs_handle_stat(struct vfs_table *t,int h,struct fat_entry *entry,uint64_t *drive)
{(void)t;(void)h;(void)entry;(void)drive;return -ENOENT;}
static int call(struct process *p,struct vfs *v,struct ciuki_network_logon *q)
{user_record=q;return network_logon_user(p,v,1,sizeof(*q));}
int main(void)
{
    assert(!prior_policy_main());
    struct np_router router;np_init(&router,(struct np_host){0});struct vfs v={.network=&router};system_vfs=&v;
    struct security_subject sys={.credential={.uid=0},.live=true},subject={.credential={.uid=1000,.session_id=7},.live=true};
    struct process account={.pid=3,.state=PROC_LIVE,.subject=&sys},logon={.pid=1,.state=PROC_LIVE,.subject=&sys},user={.pid=0,.state=PROC_LIVE,.subject=&subject};
    struct ciuki_network_logon q={.version=1,.size=sizeof(q),.operation=CIUKI_NETWORK_LOGON_PREPARE,.uid=1000,.attempt_lo=12};
    strcpy(q.user,"alice");strcpy(q.password,"secret");
    assert(call(&user,&v,&q)==-EPERM && call(&logon,&v,&q)==-EPERM);
    assert(!call(&account,&v,&q) && !q.password[0] && !scopes);
    q.operation=CIUKI_NETWORK_LOGON_BIND;q.session=7;
    assert(call(&account,&v,&q)==-EPERM && call(&user,&v,&q)==-EPERM);
    q.uid=1001;assert(call(&logon,&v,&q)==-EACCES);q.uid=1000;
    restored[0].id=(struct np_identity){1000,7};strcpy(restored[0].profile,"/Windows/Profiles/u000003e8");
    assert(!call(&logon,&v,&q));
    q=(struct ciuki_network_logon){.version=1,.size=sizeof(q),.operation=CIUKI_NETWORK_LOGON_QUERY};
    assert(!call(&user,&v,&q) && q.uid==1000 && q.session==7 && !q.password[0] && !q.user[0]);
    q.session=8;assert(call(&user,&v,&q)==-EACCES);q.session=7;q.uid=1001;assert(call(&user,&v,&q)==-EACCES);
    q.uid=1000;subject.live=false;assert(call(&user,&v,&q)==-EACCES);subject.live=true;
    q.version=2;assert(call(&user,&v,&q)==-EINVAL);q.version=1;
    account.state=PROC_STOPPING;q.operation=CIUKI_NETWORK_LOGON_PREPARE;q.session=0;assert(call(&account,&v,&q)==-EACCES);account.state=PROC_LIVE;
    network_session_end(7);q.operation=CIUKI_NETWORK_LOGON_QUERY;q.session=7;assert(call(&user,&v,&q)==-ENOENT);
    np_destroy(&router);system_vfs=NULL;assert(!allocations && !scopes);
    puts("PASS NET_LOGON_CONTROL: sealed ACCOUNT prepare, LOGON-only attempt/uid/session bind, live caller isolation, invalid/dead/refused records, bounded request scope and session-end retirement");return 0;
}
