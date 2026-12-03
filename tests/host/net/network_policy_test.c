/* Actual native management boundary with an in-memory transaction fixture.
 * The independent real FAT transaction tests run in host_fs_tests.sh.
 * SPDX-License-Identifier: MIT */
#include "../desktop/replay_base.h"
#define main prior_router_main
#include "network_provider_test.c"
#undef main
#define occupied runtime_occupied
#include "../../../src/kernel/fs/network_runtime.c"
#include "../folder_fixture.h" /* fx-folderids: both layouts */
#undef occupied
struct security_subject {struct ciuki_credential credential;bool live;};
bool security_subject_live(const struct security_subject *s) {return s && s->live;}
const struct ciuki_credential *security_subject_credential(const struct security_subject *s) {return s ? &s->credential : NULL;}
static struct network_policy_file2 pending,durable;static size_t durable_bytes=sizeof(durable);
static unsigned writes,commits,renames,locked;static int fault;static struct security_subject *revoke;
static struct px_namespace space;static struct px_node root;
int px_error(int e) {return e;}
/* fx-folderids round 2: pwl_path formats its leaf with the kernel's ksnprintf. */
#include <stdarg.h>
int ksnprintf(char *b,size_t n,const char *f,...) {va_list a;va_start(a,f);int r=vsnprintf(b,n,f,a);va_end(a);return r;}
int vfs_table_init(struct vfs *v,struct vfs_table *t,unsigned drive) {(void)v;(void)t;assert(drive==2);return 0;}
void vfs_table_destroy(struct vfs_table *t) {(void)t;}
int vfs_open(struct vfs_table *t,const char *p,unsigned flags,enum vfs_share share,uint8_t attr)
{(void)t;(void)flags;(void)share;(void)attr;if(strstr(p,"PWL"))return -ENOENT;   /* fx-pointprint c24: the stored password list (REKEY) has no file in this model */
 assert(!strcmp(p,fixture_settings("NETWORK.NEW")) || !strcmp(p,fixture_settings("NETWORK.CFG")));return p[strlen(p)-1]=='G' ? (durable.v1.magic ? 2 : -ENOENT) : 1;}
int vfs_write(struct vfs_table *t,int h,const void *p,size_t n,size_t *done)
{(void)t;assert(h==1 && n==sizeof(pending));writes++;if(fault==1)return -EIO;memcpy(&pending,p,n);*done=n;return 0;}
int vfs_read(struct vfs_table *t,int h,void *p,size_t n,size_t *done)
{(void)t;assert(h==2 && n==sizeof(durable));memcpy(p,&durable,durable_bytes);*done=durable_bytes;return 0;}
int vfs_commit(struct vfs_table *t,int h) {(void)t;assert(h==1);commits++;if(revoke)revoke->live=false;return fault==2 ? -EIO : 0;}
int vfs_close(struct vfs_table *t,int h) {(void)t;assert(h==1 || h==2);return 0;}
int vfs_delete(struct vfs_table *t,const char *p) {(void)t;assert(strstr(p,"NETWORK.NEW") || strstr(p,".RKY"));return 0;}   /* c25: the re-key journal of a password list */
int files_attach(struct vfs *v,struct px_namespace **out) {(void)v;space.root=&root;*out=&space;return 0;}
void vfs_lock(struct vfs *v,uint32_t drives) {(void)v;(void)drives;assert(!locked++);}
void vfs_unlock(struct vfs *v) {(void)v;assert(locked--==1);}
int px_rename_locked(struct px_namespace *s,struct px_node *r,const char *a,const char *b)
{/* fx-folderids round 2: namespace paths, no drive (px_validate refuses "C:" with EINVAL). */
 assert(s==&space && r==&root && locked && !strcmp(a,fixture_settings_nodrive("NETWORK.NEW")) && !strcmp(b,fixture_settings_nodrive("NETWORK.CFG")));renames++;if(fault==3)return -EIO;durable=pending;return 0;}
static unsigned dhcp_wins=2,dhcp_node;
unsigned net_stack_netbios(uint32_t *wins,char *scope,unsigned *node) {if(dhcp_wins){wins[0]=1;wins[1]=2;}strcpy(scope,"DHCP");*node=dhcp_node;return dhcp_wins;}
#ifdef NETWORK_LOGON_RUNTIME
#define main prior_policy_main
#endif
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
    for(fault=1;fault<=3;fault++) {assert(network_admin_control(&v,&system,&q)==-EIO && router.configuration_generation==1 && !durable.v1.magic);}
    fault=0;assert(!network_admin_control(&v,&system,&q) && q.generation==2 && durable.v1.generation==2 && router.bindings==1);
    uint32_t wins[12]={0};char scope[64]={0};assert(network_name_policy(wins,scope)==1 && wins[0]==0x2c0200c0 && !strcmp(scope,"EXAMPLE"));
    router.wins_mode=0;router.scope[0]=0;assert(network_name_policy(wins,scope)==2 && !strcmp(scope,"DHCP"));
    /* fx-bc-nw6: node type per the Resource Kit table and DHCP option 46. */
    unsigned node=0;
    assert(network_name_policy_node(wins,scope,&node)==2 && node==4);          /* DHCP WINS, no option 46: m-node */
    dhcp_node=8;assert(network_name_policy_node(wins,scope,&node)==2 && node==8);
    dhcp_node=2;assert(network_name_policy_node(wins,scope,&node)==2 && node==2);
    dhcp_wins=0;dhcp_node=0;assert(!network_name_policy_node(wins,scope,&node) && node==1); /* DHCP without WINS: b-node */
    router.wins_mode=1;router.wins[0]=0;router.wins[1]=0x2c0200c0;dhcp_node=4;
    assert(network_name_policy_node(wins,scope,&node)==1 && node==8);          /* manual WINS: h-node, option 46 ignored */
    router.wins_mode=2;assert(!network_name_policy_node(wins,scope,&node) && node==1);
    router.wins_mode=0;dhcp_wins=2;dhcp_node=0;
    router.bindings=3;assert(!policy_load(&v) && router.bindings==1 && !strcmp(router.scope,"EXAMPLE"));
    q.operation=CIUKI_NETWORK_ADMIN_SET;revoke=&system;assert(network_admin_control(&v,&system,&q)==-EACCES && durable.v1.generation==2 && router.configuration_generation==2);revoke=NULL;system.live=true;
    assert(network_admin_control(&v,NULL,&q)==-EACCES);
    q.operation=CIUKI_NETWORK_ADMIN_SET;q.generation=1;assert(network_admin_control(&v,&system,&q)==-EAGAIN);
    q.operation=CIUKI_NETWORK_ADMIN_PASSWORD;strcpy(q.old_password,"old");strcpy(q.password,"new");assert(network_admin_control(&v,&system,&q)==-EACCES && !q.old_password[0] && !q.password[0]);
    /* fx-bc-nw6: version 2 Configuration fields (bindings, Primary Network
     * Logon, Client logon options, node type report). */
    struct ciuki_network_admin2 x={.head={.version=2,.size=sizeof(x),.operation=CIUKI_NETWORK_ADMIN_GET}};
    assert(!network_admin_control(&v,&user,&x.head) && x.sharing_bindings==3 && x.primary_logon==CIUKI_NETWORK_LOGON_CLIENT && !x.logon_flags && x.node_type==8);
    x.head.size=sizeof(x.head);assert(network_admin_control(&v,&user,&x.head)==-EINVAL);x.head.size=sizeof(x);
    x.head.operation=CIUKI_NETWORK_ADMIN_SET;x.sharing_bindings=1;x.logon_flags=CIUKI_NETWORK_LOGON_DOMAIN|CIUKI_NETWORK_LOGON_RESTORE|CIUKI_NETWORK_LOGON_REQUIRE|CIUKI_NETWORK_LOGON_SYNC;
    unsigned before=writes;
    assert(network_admin_control(&v,&system,&x.head)==-EINVAL);                        /* domain logon needs a domain */
    strcpy(x.logon_domain,"BAD NAME");assert(network_admin_control(&v,&system,&x.head)==-EINVAL);
    strcpy(x.logon_domain,"OFFICE");x.sharing_bindings=4;assert(network_admin_control(&v,&system,&x.head)==-EINVAL);x.sharing_bindings=1;
    x.head.installed=CIUKI_NETWORK_TCPIP;assert(network_admin_control(&v,&system,&x.head)==-EINVAL); /* primary client not installed */
    x.head.installed=3;assert(writes==before);
    assert(!network_admin_control(&v,&system,&x.head) && durable.v1.magic==0x4e504332 && durable.sharing==1 && durable.logon_flags==15 && !strcmp(durable.logon_domain,"OFFICE"));
    assert(router.sharing==1 && router.logon_flags==15 && !strcmp(router.logon_domain,"OFFICE") && x.sharing_bindings==1);
    q=x.head;q.version=1;q.size=sizeof(q);assert(!network_admin_control(&v,&system,&q) && router.sharing==1 && durable.logon_flags==15); /* v1 keeps them */
    router.sharing=3;router.logon_flags=0;assert(!policy_load(&v) && router.sharing==1 && router.logon_flags==15 && !strcmp(router.logon_domain,"OFFICE"));
    durable.v1.magic=0x4e504331;durable_bytes=sizeof(durable.v1);assert(!policy_load(&v) && router.sharing==3 && router.primary_logon==CIUKI_NETWORK_LOGON_CLIENT && !router.logon_flags);
    durable.v1.magic=0x4e504332;durable_bytes=sizeof(durable);
    x.head.operation=CIUKI_NETWORK_ADMIN_SET;x.head.installed=CIUKI_NETWORK_TCPIP;x.primary_logon=CIUKI_NETWORK_LOGON_WINDOWS;x.logon_flags=0;x.logon_domain[0]=0;x.head.generation=router.configuration_generation;
    assert(!network_admin_control(&v,&system,&x.head) && router.primary_logon==CIUKI_NETWORK_LOGON_WINDOWS && router.installed==CIUKI_NETWORK_TCPIP);
    user.live=false;q.operation=CIUKI_NETWORK_ADMIN_GET;assert(network_admin_control(&v,&user,&q)==-EACCES);
    np_destroy(&router);assert(!allocations && !locked && writes==8 && commits==7 && renames==5);
    /* fx-folderids round 2: the password list's VFS and namespace spellings
     * (the rename gets the drive-less one, as NETWORK.CFG above). */
    char vfs_name[64],px_name[64];
    assert(!pwl_path(1000,vfs_name,sizeof(vfs_name),false,"C:") && !strcmp(vfs_name,fixture_folder(51,"PWL1000.PWL")));
    assert(!pwl_path(1000,px_name,sizeof(px_name),true,"") && !strcmp(px_name,fixture_folder_on("",51,"PWL1000.NEW")) && !strchr(px_name,':'));
    assert(!pwl_path(1000,px_name,sizeof(px_name),PWL_KIND_JOURNAL,"") && !strcmp(px_name,fixture_folder_on("",51,"PWL1000.RKY")) && !strchr(px_name,':'));   /* fx-pointprint c25 */
    assert(!policy_path(px_name,false,"") && !strchr(px_name,':') && !strcmp(px_name,fixture_settings_nodrive("NETWORK.CFG")));
    puts("PASS native management: Standard-user, dead/revoked-subject and NULL refusal; sessionless SYSTEM policy; WINS/scope; write/flush/rename cuts; durable reload; secret erasure; v2 bindings/Primary Network Logon/logon options/node type, NPC1 migration; drive-less rename paths");
    return 0;
}
