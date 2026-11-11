/* Actual native management boundary with an in-memory transaction fixture.
 * The independent real FAT transaction tests run in host_fs_tests.sh.
 * SPDX-License-Identifier: MIT */
#include "../desktop/replay_base.h"
#define main prior_router_main
#include "network_provider_test.c"
#undef main
#define occupied runtime_occupied
#include "../../../src/kernel/fs/network_runtime.c"
#undef occupied
struct security_subject {struct ciuki_credential credential;bool live;};
bool security_subject_live(const struct security_subject *s) {return s && s->live;}
const struct ciuki_credential *security_subject_credential(const struct security_subject *s) {return s ? &s->credential : NULL;}
static struct network_policy_file pending,durable;
static unsigned writes,commits,renames,locked;static int fault;static struct security_subject *revoke;
static struct px_namespace space;static struct px_node root;
int px_error(int e) {return e;}
int vfs_table_init(struct vfs *v,struct vfs_table *t,unsigned drive) {(void)v;(void)t;assert(drive==2);return 0;}
void vfs_table_destroy(struct vfs_table *t) {(void)t;}
int vfs_open(struct vfs_table *t,const char *p,unsigned flags,enum vfs_share share,uint8_t attr)
{(void)t;(void)flags;(void)share;(void)attr;assert(!strcmp(p,"C:/system/settings/NETWORK.NEW") || !strcmp(p,"C:/system/settings/NETWORK.CFG"));return p[strlen(p)-1]=='G' ? (durable.magic ? 2 : -ENOENT) : 1;}
int vfs_write(struct vfs_table *t,int h,const void *p,size_t n,size_t *done)
{(void)t;assert(h==1 && n==sizeof(pending));writes++;if(fault==1)return -EIO;memcpy(&pending,p,n);*done=n;return 0;}
int vfs_read(struct vfs_table *t,int h,void *p,size_t n,size_t *done)
{(void)t;assert(h==2 && n==sizeof(durable));memcpy(p,&durable,n);*done=n;return 0;}
int vfs_commit(struct vfs_table *t,int h) {(void)t;assert(h==1);commits++;if(revoke)revoke->live=false;return fault==2 ? -EIO : 0;}
int vfs_close(struct vfs_table *t,int h) {(void)t;assert(h==1 || h==2);return 0;}
int vfs_delete(struct vfs_table *t,const char *p) {(void)t;assert(strstr(p,"NETWORK.NEW"));return 0;}
int files_attach(struct vfs *v,struct px_namespace **out) {(void)v;space.root=&root;*out=&space;return 0;}
void vfs_lock(struct vfs *v,uint32_t drives) {(void)v;(void)drives;assert(!locked++);}
void vfs_unlock(struct vfs *v) {(void)v;assert(locked--==1);}
int px_rename_locked(struct px_namespace *s,struct px_node *r,const char *a,const char *b)
{assert(s==&space && r==&root && locked && strstr(a,"NETWORK.NEW") && strstr(b,"NETWORK.CFG"));renames++;if(fault==3)return -EIO;durable=pending;return 0;}
unsigned net_stack_wins(uint32_t *wins,char *scope) {wins[0]=1;wins[1]=2;strcpy(scope,"DHCP");return 2;}
int main(void)
{
    struct np_router router;struct backend backend={0};np_init(&router,(struct np_host){&backend,occupied,save_provider,0});
    struct vfs v={.network=&router};system_vfs=&v;
    struct security_subject user={.credential={.uid=1000,.session_id=5},.live=true};
    struct security_subject system={.credential={.uid=CIUKI_UID_SYSTEM},.live=true};
    struct ciuki_network_admin q={.version=1,.size=sizeof(q),.operation=CIUKI_NETWORK_ADMIN_GET};
    assert(!network_admin_control(&v,&user,&q) && q.generation==1);
    q.operation=CIUKI_NETWORK_ADMIN_SET;q.bindings=1;q.wins_mode=1;q.wins[1]=0x2c0200c0;strcpy(q.scope,"EXAMPLE");
    assert(network_admin_control(&v,&user,&q)==-EPERM && !writes);
    strcpy(q.scope,"bad..scope");assert(network_admin_control(&v,&system,&q)==-EINVAL && !writes);strcpy(q.scope,"EXAMPLE");
    for(fault=1;fault<=3;fault++) {assert(network_admin_control(&v,&system,&q)==-EIO && router.configuration_generation==1 && !durable.magic);}
    fault=0;assert(!network_admin_control(&v,&system,&q) && q.generation==2 && durable.generation==2 && router.bindings==1);
    uint32_t wins[12]={0};char scope[64]={0};assert(network_name_policy(wins,scope)==1 && wins[0]==0x2c0200c0 && !strcmp(scope,"EXAMPLE"));
    router.wins_mode=0;router.scope[0]=0;assert(network_name_policy(wins,scope)==2 && !strcmp(scope,"DHCP"));
    router.bindings=3;assert(!policy_load(&v) && router.bindings==1 && !strcmp(router.scope,"EXAMPLE"));
    q.operation=CIUKI_NETWORK_ADMIN_SET;revoke=&system;assert(network_admin_control(&v,&system,&q)==-EACCES && durable.generation==2 && router.configuration_generation==2);revoke=NULL;system.live=true;
    assert(network_admin_control(&v,NULL,&q)==-EACCES);
    q.operation=CIUKI_NETWORK_ADMIN_SET;q.generation=1;assert(network_admin_control(&v,&system,&q)==-EAGAIN);
    q.operation=CIUKI_NETWORK_ADMIN_PASSWORD;strcpy(q.old_password,"old");strcpy(q.password,"new");assert(network_admin_control(&v,&system,&q)==-EACCES && !q.old_password[0] && !q.password[0]);
    user.live=false;q.operation=CIUKI_NETWORK_ADMIN_GET;assert(network_admin_control(&v,&user,&q)==-EACCES);
    np_destroy(&router);assert(!allocations && !locked && writes==5 && commits==4 && renames==2);
    puts("PASS native management: Standard-user, dead/revoked-subject and NULL refusal; sessionless SYSTEM policy; WINS/scope; write/flush/rename cuts; durable reload; secret erasure");
}
