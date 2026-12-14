/* H01 uses the existing physical-memory/scheduler/device boundary fakes.
 * All security decisions, copying, channels and lifecycle are production C.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CIUKI_DESKTOP_HOST_MAIN security_unused_desktop_main
#define CIUKI_HOST_KLOG
#include "../proc/desktop_test.c"
#include <stdarg.h>
static unsigned critical_role_records;
static char critical_role_record[256];
static unsigned remote_records;
static char remote_record[256];
static unsigned bridge_records;
static char bridge_record[256];
static unsigned reclaim_records;   /* fx-sshfix: "slot reclaimed for a new logon" */
static unsigned power_records;     /* fx-sshfix round 2: "[power] system ..." */
static char power_record[256];
void klog(const char *format, ...)
{
    if (strstr(format,"slot reclaimed for a new logon")) reclaim_records++;
    if (!strncmp(format,"[power] system",14)) {
        va_list args;va_start(args,format);
        vsnprintf(power_record,sizeof(power_record),format,args);
        va_end(args);power_records++;return;
    }
    if (!strncmp(format,"[security] console bridge refused",33)) { /* fx-sshcmd */
        va_list args;va_start(args,format);
        vsnprintf(bridge_record,sizeof(bridge_record),format,args);
        va_end(args);bridge_records++;return;
    }
    if (!strncmp(format,"[security] remote session",25)) { /* fx-ota ssh audit */
        va_list args;va_start(args,format);
        vsnprintf(remote_record,sizeof(remote_record),format,args);
        va_end(args);remote_records++;return;
    }
    if (strncmp(format,"[security] critical-role ",25)) return;
    va_list args;va_start(args,format);
    vsnprintf(critical_role_record,sizeof(critical_role_record),format,args);
    va_end(args);critical_role_records++;
}
#ifdef CIUKI_ACCOUNTS_LINK_ADAPTER
#include "adapter.h"
#include "accounts_link.h"
/* The host boundary resolves opaque handles in an owned table. Production
 * binding must do the same across its sealed transport, never pointer casts. */
struct account_link_fixture { struct security_subject *subjects[3]; };
static int account_link_compare(void *context,uintptr_t a,uintptr_t b)
{
    struct account_link_fixture *f=context;
    if (a<41 || a>43 || b<41 || b>43) return -EACCES;
    return security_subject_same_link(f->subjects[a-41],f->subjects[b-41]);
}
#endif

static bool owner_available;
static unsigned owner_calls, image_opens;
static uint32_t expected_uid, close_end_session;
static bool close_stop_parent, close_signal_parent;
static const char *committed_timezone;
static int committed_timezone_error=-ENOENT;
int security_profile_timezone(const struct security_subject *subject, const struct ciuki_security_profile *profile,
                              char *out, uint32_t bytes)
{
    CHECK(security_subject_live(subject));
    CHECK(security_subject_credential(subject)->uid==profile->uid);
    if (committed_timezone_error) return committed_timezone_error;
    CHECK(committed_timezone && strlen(committed_timezone)<bytes);
    strcpy(out,committed_timezone); return 0;
}
static void image_close_race(void *cookie)
{
    (void)cookie;
    if (close_end_session) { uint32_t state;CHECK(!security_session_end(close_end_session,true,&state)); }
    if (close_stop_parent) proc_stop(proc_current(),0,0);
    if (close_signal_parent) { struct proc_thread *t=proc_thread_for(g_current);t->pending|=UINT64_C(1)<<SIGUSR1;t->interrupted=true; }
}
static int security_image_open(void *, const char *, struct ciuki_file *);
int security_exec_open(struct process *p, const char *path, struct ciuki_file *out)
{
    CHECK(!p->published && p->state==PROC_PREPARING);
    CHECK(security_credential(p)->uid==expected_uid);
    CHECK(!strcmp(path,"/Programs/test") || !strcmp(path,"/Programs/desktop") || !strcmp(path,"/System/Win32/w32srv"));
    if (!strcmp(path,"/Programs/test")) return security_image_open(p->cwd,path,out);
    *out=fixture_file();return 0;
}
int security_owner_verify(const struct ciuki_security_profile *p)
{
    owner_calls++;
    if (!owner_available) return -EIO;
    if (p->owner_generation_lo != 17) return -EAGAIN;
    return p->owner_key_lo == 23 && p->volume_id_lo == 31 ? 0 : -EACCES;
}
int px_security_cwd(struct process *p, const char *path)
{
    CHECK(p->state == PROC_PREPARING && !p->published);
    CHECK(strstr(path, "/Documents"));
    CHECK(!p->cwd && !p->fds[0].object && !p->fds[1].object && !p->fds[2].object);
    return 0;
}
static int security_image_open(void *cwd, const char *path, struct ciuki_file *out)
{
    (void)cwd;
    CHECK(!strcmp(path, "/Programs/test"));
    struct proc_thread *t = proc_thread_for(g_current);
    CHECK(t && t->launch_loading && !t->launch_loading->published);
    CHECK(security_credential(t->launch_loading)->uid == expected_uid);
    image_opens++;
    *out = fixture_file();
    if (close_end_session || close_stop_parent || close_signal_parent) out->close=image_close_race;
    return 0;
}
static struct ciuki_credential standard(uint32_t uid)
{
    return (struct ciuki_credential){ .version=1, .size=64, .uid=uid,
        .primary_gid=545, .group_count=1, .groups={545}, .flags=1 };
}
static struct ciuki_security_profile profile_for(uint32_t uid)
{
    struct ciuki_security_profile p = { .version=1, .size=112, .uid=uid,
        .volume_id_lo=31, .owner_generation_lo=17, .owner_key_lo=23 };
    ksnprintf(p.path, sizeof(p.path), "/Windows/Profiles/u%08x", uid);
    p.path_bytes=(uint32_t)strlen(p.path)+1;
    return p;
}
#define SEC_ARGS (CIUKI_IMAGE_BASE + PAGE_SIZE + 0x100)
#define SEC_OUT (SEC_ARGS + 0x100)
#define SEC_CRED (SEC_ARGS + 0x200)
#define SEC_PROFILE (SEC_ARGS + 0x300)
#define SEC_SPAWN (SEC_ARGS + 0x400)
static struct ciuki_security_args security_args(uint32_t op)
{
    struct ciuki_security_args a = { .version=1, .size=64, .operation=op };
    if (op <= 3) { a.output_address=SEC_OUT; a.output_bytes=64; }
    return a;
}
static int invoke(struct proc_thread *t, struct ciuki_security_args *a)
{
    desktop_select(t);
    CHECK(!ua_write(t->process->memory, SEC_ARGS, a, 64));
    struct trap_frame tf={.eax=101,.ebx=SEC_ARGS,.ecx=64};
    int err=proc_syscall(&tf);
    struct ciuki_security_args after;
    CHECK(!ua_read(t->process->memory,&after,SEC_ARGS,64));
    if (err) CHECK(!memcmp(a,&after,64));
    else *a=after;
    return err;
}
static void retire(uint32_t id)
{
    g_current=&controller;
    uint32_t state;
    CHECK(!security_session_end(id,true,&state));
    proc_collect();
    CHECK(!security_session_end(id,false,&state) && state==3);
    CHECK(!security_session_end(id,true,&state) && state==3);
}
static struct proc_thread *session_process(struct process *parent, uint32_t id, struct process **out)
{
    CHECK(!proc_prepare(parent,out));
    CHECK(!security_session_attach(*out,id));
    struct ciuki_file f=fixture_file();struct elf_image im;
    CHECK(!elf_validate(&f,&im));CHECK(!elf_load(&f,&im,(*out)->memory));
    struct proc_thread *t;
    CHECK(!proc_thread_prepare(*out,im.entry,0,0,CIUKI_THREAD_STACK_DEFAULT,0,0,true,&t));
    proc_publish(*out,0);return t;
}
static void test_security_records(struct proc_thread *system)
{
    struct ciuki_security_args a=security_args(1);
    CHECK(!invoke(system,&a));
    struct ciuki_credential c;
    CHECK(!ua_read(system->process->memory,&c,SEC_OUT,64));
    CHECK(c.uid==0 && c.primary_gid==0 && c.group_count==1 && !c.groups[0] && !c.session_id && !c.flags);
    uint8_t before[64];memset(before,0xa7,64);
    CHECK(!ua_write(system->process->memory,SEC_OUT,before,64));
    a=security_args(1);a.version=2;CHECK(invoke(system,&a)==-EOPNOTSUPP);
    a=security_args(1);a.size=63;CHECK(invoke(system,&a)==-EINVAL);
    a=security_args(15);CHECK(invoke(system,&a)==-EINVAL);
    a=security_args(16);CHECK(invoke(system,&a)==-EPERM); /* fx-ota ssh: SSH service lineage only */
    a=security_args(19);CHECK(invoke(system,&a)==-EPERM); /* fx-sshcmd: REMOTE_SESSION_CREATE, SSH service only */
    a=security_args(20);CHECK(invoke(system,&a)==-EINVAL); /* END without a session */
    a=security_args(21);CHECK(invoke(system,&a)==-EINVAL); /* QUERY without its 128-byte record */
    a=security_args(22);CHECK(invoke(system,&a)==-EINVAL); /* 17/18: registry cache (fx-hlmode); 22 is the first unassigned operation */
    a=security_args(1);a.flags=1;CHECK(invoke(system,&a)==-EINVAL);
    a=security_args(1);a.output_address++;CHECK(invoke(system,&a)==-EINVAL);
    a=security_args(1);a.output_address=SEC_ARGS;CHECK(invoke(system,&a)==-EINVAL);
    a=security_args(1);a.output_address=0xfffffffc;CHECK(invoke(system,&a)==-EFAULT);
    a=security_args(1);a.output_address=CIUKI_MMAP_BASE+16*PAGE_SIZE;CHECK(invoke(system,&a)==-EFAULT);
    CHECK(!ua_read(system->process->memory,&c,SEC_OUT,64));CHECK(!memcmp(before,&c,64));
    struct trap_frame tf={.eax=101,.ebx=SEC_ARGS,.ecx=63};CHECK(proc_syscall(&tf)==-EINVAL);
    tf.ecx=64;tf.edx=1;CHECK(proc_syscall(&tf)==-EINVAL);
    puts("H01 records: layouts, selectors, spans, overlap, unchanged failure output PASS");
}
static void test_security_templates(struct proc_thread *system)
{
    struct ciuki_credential c=standard(1001);
    struct ciuki_security_profile profile=profile_for(c.uid);
    uint32_t id=0;
    owner_available=false;CHECK(security_session_create(&c,&profile,&id)==-EIO && !id);
    owner_available=true;
    struct ciuki_credential bad=c;
    bad.uid=0;CHECK(security_session_create(&bad,&profile,&id)==-EINVAL);
    bad=c;bad.uid=999;CHECK(security_session_create(&bad,&profile,&id)==-EINVAL);
    bad=c;bad.uid=0xffffffff;CHECK(security_session_create(&bad,&profile,&id)==-EINVAL);
    bad=c;bad.group_count=9;CHECK(security_session_create(&bad,&profile,&id)==-EINVAL);
    bad=c;bad.groups[7]=1;CHECK(security_session_create(&bad,&profile,&id)==-EINVAL);
    bad=c;bad.group_count=2;bad.groups[1]=544;CHECK(security_session_create(&bad,&profile,&id)==-EINVAL);
    bad=c;bad.flags=3;CHECK(security_session_create(&bad,&profile,&id)==-EINVAL);
    profile.owner_generation_lo=18;CHECK(security_session_create(&c,&profile,&id)==-EAGAIN);
    profile=profile_for(c.uid);strcpy(profile.path,"/Windows/Profiles/../secret");profile.path_bytes=(uint32_t)strlen(profile.path)+1;
    CHECK(security_session_create(&c,&profile,&id)==-EINVAL);
    profile=profile_for(c.uid);
    CHECK(!ua_write(system->process->memory,SEC_CRED,&c,64));
    CHECK(!ua_write(system->process->memory,SEC_PROFILE,&profile,112));
    struct ciuki_security_args a=security_args(4);a.credential_address=SEC_CRED;a.profile_address=SEC_PROFILE;
    uint32_t high=session_high_water;unsigned owner_before=owner_calls;
    for (int fail=0;fail<3;fail++) {
        CHECK(!ua_write(system->process->memory,SEC_ARGS,&a,64));
        struct trap_frame tf={.eax=101,.ebx=SEC_ARGS,.ecx=64};copy_fail_after=fail;
        int err=proc_syscall(&tf);copy_fail_after=-1;
        CHECK(err==-EFAULT && session_high_water==high && owner_calls==owner_before);
        struct ciuki_security_args unchanged;CHECK(!ua_read(system->process->memory,&unchanged,SEC_ARGS,64));
        CHECK(!memcmp(&a,&unchanged,64));
    }
    CHECK(!ua_write(system->process->memory,SEC_ARGS,&a,64));
    CHECK(!ua_mprotect(system->process->memory,CIUKI_IMAGE_BASE+PAGE_SIZE,PAGE_SIZE,PROT_READ));
    struct trap_frame readonly={.eax=101,.ebx=SEC_ARGS,.ecx=64};
    CHECK(proc_syscall(&readonly)==-EFAULT && session_high_water==high && owner_calls==owner_before);
    CHECK(!ua_mprotect(system->process->memory,CIUKI_IMAGE_BASE+PAGE_SIZE,PAGE_SIZE,PROT_READ|PROT_WRITE));
    CHECK(!invoke(system,&a));id=a.result;CHECK(id==1);
    uint32_t another=0;CHECK(security_session_create(&c,&profile,&another)==-EBUSY && !another);
    a=security_args(7);a.session_id=id;CHECK(!invoke(system,&a) && a.state==1);
    a=security_args(6);a.session_id=id;a.flags=3;CHECK(invoke(system,&a)==-EINVAL);
    retire(id);
    c.uid=500;c.group_count=2;c.groups[0]=544;c.groups[1]=545;profile=profile_for(500);
    CHECK(!security_session_create(&c,&profile,&id) && id==2);retire(id);
    c=standard(501);c.primary_gid=546;c.groups[0]=546;profile=profile_for(501);
    CHECK(!security_session_create(&c,&profile,&id) && id==3);retire(id);
    c=standard(1001);profile=profile_for(c.uid);
    uint32_t saved=session_high_water;session_high_water=UINT32_MAX;
    CHECK(security_session_create(&c,&profile,&id)==-EAGAIN);session_high_water=saved;
    puts("H01 sessions: exact templates, gid 0, reserved ids, owner gate, one console, monotonic exhaustion PASS");
}
static void test_security_inheritance(struct proc_thread *system)
{
    struct ciuki_credential c=standard(1001);struct ciuki_security_profile profile=profile_for(c.uid);uint32_t id;
    CHECK(!security_session_create(&c,&profile,&id));
    struct process *user,*child;struct proc_thread *ut=session_process(system->process,id,&user);
    struct proc_thread *ct=make_process(user,&child);
    CHECK(!memcmp(security_credential(user),security_credential(child),64));
    struct proc_thread *extra;CHECK(!proc_thread_prepare(user,CIUKI_IMAGE_BASE,0,CIUKI_IMAGE_BASE,0,0,0,false,&extra));
    CHECK(extra->process->subject==ut->process->subject && ct->process->subject!=ut->process->subject);
    struct ciuki_security_args a=security_args(4);CHECK(invoke(ut,&a)==-EPERM);
    a=security_args(5);CHECK(invoke(ut,&a)==-EPERM);
    a=security_args(6);CHECK(invoke(ut,&a)==-EPERM);
    a=security_args(2);a.target_pid=system->process->pid;CHECK(invoke(ut,&a)==-EACCES);
    a=security_args(2);a.target_pid=child->pid;CHECK(!invoke(ut,&a));
    a=security_args(2);a.target_pid=0x7fffffff;CHECK(invoke(ut,&a)==-ESRCH);
    struct process *prepared;CHECK(!proc_prepare(system->process,&prepared));
    CHECK(!security_session_attach(prepared,id));
    struct ciuki_spawn_fd fd={0,0};CHECK(proc_inherit(prepared,system->process,&fd,1)==-EPERM);
    CHECK(!proc_inherit(prepared,system->process,0,0));
    for (unsigned i=0;i<CIUKI_OPEN_MAX;i++) CHECK(!prepared->fds[i].object);
    proc_discard(prepared);
    g_current=&controller;
    uint32_t state;CHECK(!security_session_end(id,true,&state) && state==2);
    CHECK(proc_prepare(user,&prepared)==-EACCES);
    CHECK(proc_thread_prepare(user,CIUKI_IMAGE_BASE,0,CIUKI_IMAGE_BASE,0,0,0,false,&extra)==-EACCES);
    g_current=&controller;proc_collect();CHECK(!security_session_end(id,false,&state) && state==3);
    puts("H01 inheritance: native/threads/orphans immutable, public elevation denied, all SYSTEM fds dropped, closing fenced PASS");
}
static void test_security_channels(struct proc_thread *system)
{
    struct ciuki_credential c=standard(1002);struct ciuki_security_profile profile=profile_for(c.uid);uint32_t id;
    CHECK(!security_session_create(&c,&profile,&id));
    struct process *user;struct proc_thread *ut=session_process(system->process,id,&user);
    int32_t fds[2];CHECK(!channel_connect(user,system->process,fds));
    struct security_peer peer={0};CHECK(!channel_peer_get(system->process,fds[1],&peer));
    CHECK(security_subject_credential(peer.subject)->uid==1002 && channel_peer_live(&peer));
    struct ciuki_security_args a=security_args(3);a.endpoint_fd=fds[1];CHECK(!invoke(system,&a));
    struct ciuki_credential out;CHECK(!ua_read(system->process->memory,&out,SEC_OUT,64) && out.uid==1002);
    a=security_args(3);a.endpoint_fd=fds[0];CHECK(!invoke(ut,&a));
    CHECK(!ua_read(user->memory,&out,SEC_OUT,64) && !out.uid);
    struct ciuki_message message={.sender_pid=1};desktop_select(ut);
    CHECK(!ua_write(user->memory,SEC_OUT,&message,sizeof(message)));
    CHECK(channel_send(user,fds[0],SEC_OUT,DONTWAIT)==-EINVAL);
    message.sender_pid=0;message.length=4;memset(message.data,0,4); /* forged uid=SYSTEM is just data */
    CHECK(!ua_write(user->memory,SEC_OUT,&message,sizeof(message)));
    CHECK(!channel_send(user,fds[0],SEC_OUT,DONTWAIT));desktop_select(system);
    CHECK(channel_recv(system->process,fds[1],SEC_OUT,DONTWAIT)==1);
    CHECK(!ua_read(system->process->memory,&message,SEC_OUT,sizeof(message)) && message.sender_pid==user->pid);
    CHECK(security_subject_credential(peer.subject)->uid==1002);
    CHECK(!desktop_close(user,fds[0]));CHECK(!channel_peer_live(&peer));
    int32_t reused[2];CHECK(!channel_pair(user,reused) && reused[0]==fds[0]);CHECK(!channel_peer_live(&peer));
    channel_peer_put(&peer);CHECK(!desktop_close(system->process,fds[1]));
    CHECK(!desktop_close(user,reused[0]));CHECK(!desktop_close(user,reused[1]));
    CHECK(!channel_connect(user,system->process,fds));CHECK(!channel_peer_get(system->process,fds[1],&peer));
    uint32_t state;CHECK(!security_session_end(id,true,&state));CHECK(!channel_peer_live(&peer));
    g_current=&controller;proc_collect();CHECK(!security_session_end(id,false,&state) && state==3);
    CHECK(!desktop_close(system->process,fds[1]));channel_peer_put(&peer);
    CHECK(!security_session_end(id,false,&state) && state==3);
    puts("H01 IPC: retained authenticated peer, forged uid/sender, close/reuse, dead-session revocation and final release PASS");
}
static void test_security_failure(struct proc_thread *system)
{
    desktop_select(system);
    struct proc_ledger baseline,after;proc_snapshot(&baseline);
    unsigned baseline_heap=heap_blocks,baseline_pages=pages_used;
    unsigned failures=0;
    for (int fail=0;fail<80;fail++) {
        struct process *child=0;alloc_fail=fail;
        int err=proc_prepare(system->process,&child);alloc_fail=-1;
        if (!err) { proc_discard(child); break; }
        CHECK(err==-ENOMEM);failures++;
        proc_snapshot(&after);CHECK(!memcmp(&baseline,&after,sizeof(after)));
        CHECK(heap_blocks==baseline_heap && pages_used==baseline_pages);
    }
    CHECK(failures>=5);
    puts("H01 failures: every proc_prepare allocation rolls back without published pid, pages, handles or subject leaks PASS");
}
static void test_security_handoff(struct proc_thread *system)
{
    int32_t fds[2];CHECK(!channel_pair(system->process,fds));
    system->process->fds[fds[1]].flags=0;
    struct security_peer old={0};CHECK(!channel_peer_get(system->process,fds[0],&old));
    struct process *child;struct ciuki_spawn_fd map={fds[1],3};
    CHECK(!proc_prepare(system->process,&child));CHECK(!proc_inherit(child,system->process,&map,1));
    proc_publish(child,0);CHECK(channel_peer_live(&old));
    struct security_peer peer={0};CHECK(!channel_peer_get(system->process,fds[0],&peer));
    CHECK(peer.subject==system->process->subject && peer.generation==old.generation);
    stop_collect(child);CHECK(channel_peer_live(&peer));
    CHECK(!desktop_close(system->process,fds[1]));CHECK(!channel_peer_live(&peer));
    channel_peer_put(&old);channel_peer_put(&peer);CHECK(!desktop_close(system->process,fds[0]));
    CHECK(!channel_pair(system->process,fds));
    CHECK(!proc_prepare(system->process,&child));
    int32_t handed=-1;
    CHECK(!channel_endpoint_handoff(system->process,fds[1],child,&handed,true));
    CHECK(child->fds[handed].object && !child->fds[handed].object->inheritable);
    proc_publish(child,0);CHECK(!channel_peer_get(system->process,fds[0],&peer));
    CHECK(peer.subject==child->subject);
    stop_collect(child);CHECK(!channel_peer_live(&peer));
    channel_peer_put(&peer);CHECK(!desktop_close(system->process,fds[0]));
    puts("H01 review (b): ordinary inheritance preserves established peer/generation; explicit initial handoff binds child PASS");
}
/* sec-wire (QEMU, image ae977fbe: "Files: desktop connection failed: No such
 * process"): the interim uid-1000 desktop launches a program with a pair, a
 * spawn mapping the client end to fd 3 and close() of its own copy. The
 * child's endpoint must stay usable (POSIX close releases one descriptor);
 * the side closes with the child's last descriptor. A subject's close with
 * no other holder still revokes at once. */
static void test_security_inherited_close(struct proc_thread *system)
{
    struct ciuki_credential c={.version=1,.size=64,.uid=1000,.primary_gid=545,.group_count=2,.groups={544,545},.flags=1};
    struct ciuki_security_profile profile=profile_for(1000);uint32_t id;
    CHECK(!security_session_create(&c,&profile,&id));
    struct process *desktop;struct proc_thread *dt=session_process(system->process,id,&desktop);(void)dt;
    int32_t pair[2];CHECK(!channel_pair(desktop,pair));
    desktop->fds[pair[1]].flags=0;
    struct process *child;struct ciuki_spawn_fd map={pair[1],3};
    CHECK(!proc_prepare(desktop,&child));CHECK(!proc_inherit(child,desktop,&map,1));proc_publish(child,0);
    struct security_peer seen={0};CHECK(!channel_peer_get(desktop,pair[0],&seen));
    CHECK(!desktop_close(desktop,pair[1]));              /* launch_program: close(pair[1]) */
    struct desktop_description *end=desktop_fd(child,3);CHECK(end && end->kind==DESKTOP_CHANNEL);
    struct channel *ch=end->u.endpoint.channel;
    CHECK(!ch->revoked[0] && !ch->revoked[1] && channel_peer_live(&seen));
    struct security_peer back={0};CHECK(!channel_peer_get(child,3,&back)); /* channel_send's ESRCH test is clear */
    struct desktop_description *near=desktop_fd(desktop,pair[0]);
    CHECK(!(channel_poll_events(end) & POLLHUP) && (channel_poll_events(end) & POLLOUT) &&
          !(channel_poll_events(near) & POLLHUP));
    channel_peer_put(&back);
    stop_collect(child);                                 /* the program exits: final release closes the side */
    CHECK(!channel_peer_live(&seen) && (channel_poll_events(near) & POLLHUP));
    channel_peer_put(&seen);CHECK(!desktop_close(desktop,pair[0]));
    CHECK(!channel_pair(desktop,pair));CHECK(!channel_peer_get(desktop,pair[0],&seen));
    CHECK(!desktop_close(desktop,pair[1]));CHECK(!channel_peer_live(&seen)); /* no other holder: revoked */
    channel_peer_put(&seen);CHECK(!desktop_close(desktop,pair[0]));
    uint32_t state;CHECK(!security_session_end(id,true,&state));
    g_current=&controller;proc_collect();CHECK(!security_session_end(id,false,&state) && state==3);
    puts("H01 sec-wire: inherited client end survives the launcher's close, closes with the child's last descriptor; lone close revokes PASS");
}
static void test_security_spawn(struct proc_thread *system)
{
    struct ciuki_credential c=standard(1003);struct ciuki_security_profile profile=profile_for(c.uid);uint32_t id;
    CHECK(!security_session_create(&c,&profile,&id));
    desktop_select(system);expected_uid=c.uid;
    const struct ciuki_file_ops ops={.open=security_image_open};proc_set_file_ops(&ops);
    const uint32_t path=SEC_ARGS+0x500, vector=SEC_ARGS+0x600, argument=SEC_ARGS+0x700;
    const uint32_t envp=SEC_ARGS+0x800, env=SEC_ARGS+0x900;
    uint32_t argv[2]={argument,0}, envv[2]={env,0};
    struct ciuki_spawn_args spawn={.size=32,.path=path,.argv=vector,.envp=envp};
    CHECK(!ua_write(system->process->memory,path,"/Programs/test",15));
    CHECK(!ua_write(system->process->memory,argument,"test",5));
    CHECK(!ua_write(system->process->memory,vector,argv,sizeof(argv)));
    CHECK(!ua_write(system->process->memory,envp,envv,sizeof(envv)));
    CHECK(!ua_write(system->process->memory,env,"USER=Alice",11));
    struct test_object stdio={.object={obj_retain,obj_release,true},.id=0};object_refs[0]=1;
    system->process->fds[0].object=&stdio.object;
    CHECK(!ua_write(system->process->memory,SEC_SPAWN,&spawn,32));
    struct ciuki_security_args a=security_args(5);a.session_id=id;a.spawn_address=SEC_SPAWN;
    CHECK(!invoke(system,&a));struct process *child=proc_find(a.result);CHECK(child);
    CHECK(security_credential(child)->uid==1003 && !security_system(child));
    for (unsigned i=0;i<CIUKI_OPEN_MAX;i++) CHECK(!child->fds[i].object);
    CHECK(object_refs[0]==1);stop_collect(child);
    desktop_select(system);unsigned opened=image_opens;
    CHECK(!ua_write(system->process->memory,env,"SECRET=bad",11));
    a=security_args(5);a.session_id=id;a.spawn_address=SEC_SPAWN;CHECK(invoke(system,&a)==-EINVAL && image_opens==opened);
    CHECK(!ua_write(system->process->memory,env,"HOME=/System",13));
    CHECK(invoke(system,&a)==-EINVAL && image_opens==opened);
    CHECK(!ua_write(system->process->memory,env,"USER=Alice",11));
    spawn.fd_count=1;CHECK(!ua_write(system->process->memory,SEC_SPAWN,&spawn,32));
    CHECK(invoke(system,&a)==-EINVAL);spawn.fd_count=0;
    spawn.path=SEC_ARGS;CHECK(!ua_write(system->process->memory,SEC_SPAWN,&spawn,32));
    CHECK(invoke(system,&a)==-EINVAL);spawn.path=path;
    CHECK(!ua_write(system->process->memory,SEC_SPAWN,&spawn,32));
    struct proc_ledger baseline,after;proc_snapshot(&baseline);unsigned heap=heap_blocks,pages=pages_used;
    unsigned failures=0;bool succeeded=false;
    for (int fail=0;fail<256;fail++) {
        a=security_args(5);a.session_id=id;a.spawn_address=SEC_SPAWN;
        /* Warm both records before fail injection; output pinning still runs. */
        CHECK(!ua_write(system->process->memory,SEC_ARGS,&a,64));
        struct trap_frame tf={.eax=101,.ebx=SEC_ARGS,.ecx=64};alloc_fail=fail;
        int err=proc_syscall(&tf);alloc_fail=-1;
        if (!err) {
            CHECK(!ua_read(system->process->memory,&a,SEC_ARGS,64));child=proc_find(a.result);CHECK(child);
            stop_collect(child);desktop_select(system);succeeded=true;break;
        }
        CHECK(err==-ENOMEM);failures++;
        proc_snapshot(&after);CHECK(!memcmp(&baseline,&after,sizeof(after)));
        CHECK(heap_blocks==heap && pages_used==pages);
        struct ciuki_security_args unchanged;CHECK(!ua_read(system->process->memory,&unchanged,SEC_ARGS,64));
        CHECK(!memcmp(&unchanged,&a,64));
    }
    CHECK(succeeded && failures>10 && object_refs[0]==1);
    unsigned copy_failures=0;succeeded=false;
    for (int fail=0;fail<512;fail++) {
        a=security_args(5);a.session_id=id;a.spawn_address=SEC_SPAWN;
        CHECK(!ua_write(system->process->memory,SEC_ARGS,&a,64));
        struct trap_frame tf={.eax=101,.ebx=SEC_ARGS,.ecx=64};copy_fail_after=fail;
        int err=proc_syscall(&tf);copy_fail_after=-1;
        if (!err) {
            CHECK(!ua_read(system->process->memory,&a,SEC_ARGS,64));child=proc_find(a.result);CHECK(child);
            stop_collect(child);desktop_select(system);succeeded=true;break;
        }
        CHECK(err==-EFAULT);copy_failures++;
        proc_snapshot(&after);CHECK(!memcmp(&baseline,&after,sizeof(after)));
        CHECK(heap_blocks==heap && pages_used==pages);
        struct ciuki_security_args unchanged;CHECK(!ua_read(system->process->memory,&unchanged,SEC_ARGS,64));
        CHECK(!memcmp(&unchanged,&a,64));
    }
    CHECK(succeeded && copy_failures>30);
    close_signal_parent=true;
    a=security_args(5);a.session_id=id;a.spawn_address=SEC_SPAWN;
    CHECK(invoke(system,&a)==-EACCES); close_signal_parent=false;
    system->interrupted=false; system->pending&=~CIUKI_SIGBIT(SIGUSR1);
    proc_snapshot(&after); CHECK(!memcmp(&baseline,&after,sizeof(after)));
    /* An adapter close is allowed to sleep and revoke the provisional child. */
    close_end_session=id;
    a=security_args(5);a.session_id=id;a.spawn_address=SEC_SPAWN;
    CHECK(invoke(system,&a)==-EACCES);close_end_session=0;
    CHECK(security_session_generation(id));
    puts("H01 review (c): close callback ends session; final liveness guard prevents child publication PASS");
    system->process->fds[0].object=0;obj_release(&stdio.object);retire(id);
    proc_set_file_ops(0);
    printf("H01 spawn: allowlist/profile cwd, zero SYSTEM fds, overlap/env denied, %u allocation + %u copy failures atomic PASS\n",failures,copy_failures);
}
static void test_security_retention(struct proc_thread *system)
{
    struct security_subject *held[4];uint32_t ids[4];
    for (unsigned i=0;i<4;i++) {
        struct ciuki_credential c=standard(1100+i);struct ciuki_security_profile profile=profile_for(c.uid);
        CHECK(!security_session_create(&c,&profile,&ids[i]));
        struct process *user;session_process(system->process,ids[i],&user);
        held[i]=user->subject;CHECK(!security_subject_get(held[i]));
        retire(ids[i]);CHECK(!security_subject_live(held[i]));
    }
    struct ciuki_credential c=standard(1200);struct ciuki_security_profile profile=profile_for(c.uid);uint32_t id;
    /* fx-sessionr3 admission (user-security-kernel.md, forced session end
     * item 5): no free slot because ordinary holders still reference DEAD
     * records answers EBUSY (LOGON retries); ENOSPC is only for leftovers. */
    CHECK(security_session_create(&c,&profile,&id)==-EBUSY);
    for (unsigned i=0;i<4;i++) security_subject_put(held[i]);
    CHECK(!security_session_create(&c,&profile,&id) && id>ids[3]);
    struct process *reserved;CHECK(!proc_prepare(system->process,&reserved));CHECK(!security_session_attach(reserved,id));
    uint32_t state;CHECK(!security_session_end(id,true,&state) && state==2);
    CHECK(security_session_create(&c,&profile,&ids[0])==-EBUSY);
    proc_discard(reserved);CHECK(!security_session_end(id,false,&state) && state==3);
    c=standard(500);c.groups[0]=544;c.groups[1]=545;c.group_count=2;c.flags=3;profile=profile_for(c.uid);
    uint32_t flags=g_boot.flags;g_boot.flags=0;CHECK(security_session_create(&c,&profile,&id)==-EINVAL);
    g_boot.flags=CBI_F_SAFE_MODE;CHECK(!security_session_create(&c,&profile,&id));g_boot.flags=flags;
    struct process *admin;session_process(system->process,id,&admin);CHECK(security_admin(admin) && !security_system(admin));
    struct ciuki_credential out;CHECK(security_query_process(admin,system->process->pid,&out)==-EACCES);retire(id);
    puts("H01 retention: four DEAD slots bounded, final-reference reclamation, provisional-child fence, Safe Mode kernel flag PASS");
}
static int account_image_open(void *cwd, const char *path, struct ciuki_file *out)
{
    (void)cwd;CHECK(!strcmp(path,"/System/Services/accounts"));*out=fixture_file();return 0;
}
static int account_stdio(struct process *p)
{ CHECK(!p->published && security_system(p) && !security_credential(p)->session_id);return 0; }
static void test_security_boot_service(struct proc_thread *system)
{
    const struct ciuki_file_ops *saved_files=proc_get_file_ops();
    const struct supervisor_io_ops *saved_io=supervisor_io;
    const struct ciuki_file_ops files={.open=account_image_open};
    const struct supervisor_io_ops io={.stdio=account_stdio};
    proc_set_file_ops(&files);supervisor_set_io_ops(&io);g_current=&controller;
    struct process *service,*refused=0;
    CHECK(supervisor_spawn_account_service(&service)>0 && security_system(service));
    CHECK(supervisor_spawn_account_service(&refused)==-EBUSY && !refused);stop_collect(service);
    alloc_fail=0;int error=supervisor_spawn_account_service(&refused);alloc_fail=-1;
    CHECK(error==-ENOMEM && !refused);
    CHECK(supervisor_spawn_account_service(&service)>0 && security_system(service));
    uint32_t generation=security_role_generation(service); stop_collect(service);
    supervisor_poll(); service=security_service_server(2,0);
    CHECK(service && security_system(service) && security_role_generation(service)>generation);
    stop_collect(service); trusted_roles[CIUKI_SECURITY_ROLE_ACCOUNT].enabled=false;
    struct ciuki_credential c=standard(1300);struct ciuki_security_profile profile=profile_for(c.uid);uint32_t id;
    CHECK(!security_session_create(&c,&profile,&id));
    struct process *user;struct proc_thread *ut=session_process(system->process,id,&user);desktop_select(ut);
    uint32_t path=SEC_ARGS+0x600,vector=SEC_ARGS+0x700,entries[2]={path,0};
    const char name[]="/System/Services/accounts";
    CHECK(!ua_write(user->memory,path,name,sizeof(name)));
    CHECK(!ua_write(user->memory,vector,entries,sizeof(entries)));
    struct ciuki_spawn_args args={.size=32,.path=path,.argv=vector};
    CHECK(!ua_write(user->memory,SEC_SPAWN,&args,32));
    int pid=proc_spawn(SEC_SPAWN);CHECK(pid>0);struct process *child=proc_find((uint32_t)pid);
    CHECK(child && security_credential(child)->uid==1300 && !security_system(child) && !security_role(child));
    stop_collect(child);retire(id);
    proc_set_file_ops(saved_files);supervisor_set_io_ops(saved_io);
    puts("H01 protected service: fixed boot image, SYSTEM/session 0, singleton, failed-start retry, public same-path spawn stays Standard PASS");
}
/* Host-only backend substitutes devices, never authorization/state decisions. */
struct safe_console { struct proc_object object; unsigned refs; };
static bool user_visible, user_input;
static unsigned fences, activations;
static int fence_error;
static void safe_retain(struct proc_object *o) { ((struct safe_console *)o)->refs++; }
static void safe_release(struct proc_object *o) { if (!--((struct safe_console *)o)->refs) kfree(o); }
static int safe_install(struct process *p)
{
    struct safe_console *o=kzalloc(sizeof(*o));
    if (!o) return -ENOMEM;
    o->object=(struct proc_object){safe_retain,safe_release,false}; o->refs=1;
    int fd=desktop_fd_slot(p,0);
    if (fd<0) { safe_release(&o->object); return fd; }
    p->fds[fd]=(struct proc_fd){&o->object,FD_CLOEXEC};
    return fd;
}
static int fake_grant_prepare(struct process *p, uint32_t purpose, struct ciuki_security_launch *l)
{
    CHECK(!p->published && p->state==PROC_PREPARING);
    int fd=safe_install(p); if (fd<0) return fd; CHECK(fd==0);
    for (unsigned i=1;i<4;i++) { safe_retain(p->fds[0].object); p->fds[i]=p->fds[0]; }
    l->child_console_fd=3;
    if (purpose==1) {
        fd=safe_install(p); if (fd<0) return fd; l->child_display_fd=fd;
        fd=safe_install(p); if (fd<0) return fd; l->child_input_fd=fd;
    } else { fd=safe_install(p); if (fd<0) return fd; l->child_service_fd=fd; }
    CHECK(!user_visible && !user_input);
    return 0;
}
static int fake_conceal(uint32_t id, uint32_t generation)
{ (void)id;CHECK(generation);fences++;user_visible=user_input=false;return fence_error; }
static int fake_activate(uint32_t id, uint32_t generation)
{ CHECK(id && generation);activations++;user_visible=user_input=true;return 0; }
static void fake_grant_release(uint32_t id) { CHECK(id);user_visible=user_input=false; }
static int fake_trusted(struct process *p) { CHECK(security_role(p)==2); return 0; }
static const struct security_grant_ops fake_grants={fake_grant_prepare,fake_conceal,fake_activate,fake_grant_release,fake_trusted};
static struct proc_thread *role_fixture(uint32_t role, struct process **out)
{
    CHECK(!proc_prepare(proc_supervisor(),out));
    CHECK(!security_role_prepare(proc_supervisor(),*out,role,security_role_image(role)));
    struct ciuki_file f=fixture_file(); struct proc_strings *s=proc_strings_new();
    CHECK(s && !proc_strings_add(s,"role",5,false)); CHECK(!prepare_image(*out,&f,s,0));proc_strings_free(s);
    proc_publish(*out,0);
    for (unsigned i=0;i<CIUKI_THREAD_MAX;i++) if (proc_thread_slot(i) && proc_thread_slot(i)->process==*out) return proc_thread_slot(i);
    CHECK(false);return 0;
}
static int extended_call(struct proc_thread *t, uint32_t op, uint32_t session, const void *in, void *out, uint32_t size)
{
    CHECK(!ua_write(t->process->memory,SEC_SPAWN,in,size));
    struct ciuki_security_args a=security_args(op);
    a.session_id=session; a.spawn_address=SEC_SPAWN;
    if (op!=14) { a.output_address=SEC_OUT; a.output_bytes=size; }
    int err=invoke(t,&a);
    if (!err && out) CHECK(!ua_read(t->process->memory,out,SEC_OUT,size));
    return err ? err : op==14 ? (int)a.result : 0;
}
static struct ciuki_security_launch launch_input(uint32_t id, uint32_t purpose)
{ return (struct ciuki_security_launch){.version=1,.size=96,.session_id=id,
    .session_generation=security_session_generation(id),.purpose=purpose}; }
static int launch_call(struct proc_thread *t,uint32_t id,uint32_t purpose,struct ciuki_security_launch *out)
{ struct ciuki_security_launch in=launch_input(id,purpose); return extended_call(t,8,id,&in,out,96); }
static int poll_call(struct proc_thread *t,struct ciuki_security_launch *l)
{
    struct ciuki_security_launch in=launch_input(l->session_id,l->purpose);
    in.launch_id=l->launch_id; in.launch_generation=l->launch_generation;
    return extended_call(t,9,l->session_id,&in,l,96);
}
static struct proc_thread *thread_of(struct process *p)
{
    for (unsigned i=0;i<CIUKI_THREAD_MAX;i++) if (proc_thread_slot(i) && proc_thread_slot(i)->process==p) return proc_thread_slot(i);
    CHECK(false);return 0;
}
static void ready_child(const struct ciuki_security_launch *l, int status)
{
    struct process *p=proc_find(l->pid);CHECK(p && security_process_generation(p)==l->process_generation);
    desktop_select(thread_of(p));
    struct ciuki_message m={.length=16};uint32_t words[]={1,l->launch_id,l->launch_generation,(uint32_t)status};
    memcpy(m.data,words,16);CHECK(!ua_write(p->memory,SEC_OUT,&m,sizeof(m)));
    CHECK(!channel_send(p,l->child_ready_fd,SEC_OUT,DONTWAIT));
}
static struct ciuki_security_console enter_gate(struct proc_thread *t,uint32_t id,uint32_t reason)
{
    struct ciuki_security_console in={.version=1,.size=64,.session_id=id,
        .session_generation=security_session_generation(id),.reason=reason},out;
    CHECK(!extended_call(t,10,id,&in,&out,64));return out;
}
static int leave_gate(struct proc_thread *t,struct ciuki_security_console *in)
{
    in->state=0;
    struct ciuki_security_console out;
    return extended_call(t,11,in->session_id,in,&out,64);
}
static void test_amendment_environment(struct proc_thread *logon)
{
    struct ciuki_credential c=standard(1007); struct ciuki_security_profile profile=profile_for(c.uid);
    strcpy(profile.path,"/Windows/Profiles/u00000003"); profile.path_bytes=(uint32_t)strlen(profile.path)+1;
    uint32_t id; CHECK(!security_session_create(&c,&profile,&id));
    struct process *child; CHECK(!proc_prepare(logon->process,&child)); CHECK(!security_session_attach(child,id));
    struct credential_copy *copy=kzalloc(sizeof(*copy)); CHECK(copy);
    struct proc_strings *strings=proc_strings_new(); CHECK(strings);
    committed_timezone_error=0; committed_timezone="CET-1CEST,M3.5.0,M10.5.0/3";
    CHECK(!credential_environment(&strings,copy,&profile,child,false));
    bool locale=false,tz=false,settings=false,home=false;
    for (unsigned i=0;i<strings->envc;i++) {
        const char *value=(const char *)P2V(strings->pages[strings->envp[i]/PAGE_SIZE])+strings->envp[i]%PAGE_SIZE;
        locale|=!strcmp(value,"LC_ALL=C"); tz|=!strcmp(value,"TZ=CET-1CEST,M3.5.0,M10.5.0/3");
        settings|=!strcmp(value,"CIUKI_PROFILE_SETTINGS=/Windows/Profiles/u00000003/Settings/desktop.cfg");
        home|=!strcmp(value,"HOME=/Windows/Profiles/u00000003/Documents");
    }
    CHECK(locale && tz && settings && home);
    proc_strings_free(strings);
    const char *bad[]={"LC_ALL=en_US","TZ=UTC0","CIUKI_PROFILE_SETTINGS=/System/private","CIUKI_LAUNCH_ID=99"};
    for (unsigned i=0;i<ARRAY_SIZE(bad);i++) {
        strings=proc_strings_new(); CHECK(strings && !proc_strings_add(strings,bad[i],(uint32_t)strlen(bad[i])+1,true));
        CHECK(credential_environment(&strings,copy,&profile,child,false)==-EINVAL); proc_strings_free(strings);
    }
    strings=proc_strings_new(); CHECK(strings);
    committed_timezone="bad timezone"; CHECK(credential_environment(&strings,copy,&profile,child,false)==-EINVAL);
    committed_timezone_error=-EIO; CHECK(credential_environment(&strings,copy,&profile,child,false)==-EIO);
    committed_timezone_error=-ENOENT; CHECK(!credential_environment(&strings,copy,&profile,child,false));
    proc_strings_free(strings);
    /* fx-ota ssh: a remote session keeps UTC when the profile's zone cannot
     * be read, passes the SSH session facts and still refuses kernel keys. */
    const char *remote_ok[]={"TERM=xterm","CIUKI_SSH_PEER=192.168.1.2","CIUKI_PTY=1","SSH_CONNECTION=a b c d"};
    for (unsigned i=0;i<ARRAY_SIZE(remote_ok);i++) {
        strings=proc_strings_new(); CHECK(strings && !proc_strings_add(strings,remote_ok[i],(uint32_t)strlen(remote_ok[i])+1,true));
        committed_timezone_error=-EIO; CHECK(!credential_environment(&strings,copy,&profile,child,true)); proc_strings_free(strings);
    }
    const char *remote_bad[]={"CIUKI_LAUNCH_ID=99","CIUKI_SESSION_ID=1","HOME=/System","TZ=CET-1"};
    for (unsigned i=0;i<ARRAY_SIZE(remote_bad);i++) {
        strings=proc_strings_new(); CHECK(strings && !proc_strings_add(strings,remote_bad[i],(uint32_t)strlen(remote_bad[i])+1,true));
        CHECK(credential_environment(&strings,copy,&profile,child,true)==-EINVAL); proc_strings_free(strings);
    }
    /* Dropbear omits PATH: production generation agrees on both layouts. */
    for (unsigned native=0;native<2;native++) {
        memset(profile.path,0,sizeof(profile.path));
        strcpy(profile.path,native ? "/CiukiOS/Users/OldName" : "/Windows/Profiles/u00000003");
        const char *path=native ? "PATH=/CiukiOS/System/Commands:/CiukiOS/System/Applications:/Programs" : "PATH=/Programs:/System";
        strings=proc_strings_new(); CHECK(strings);
        CHECK(!credential_environment(&strings,copy,&profile,child,true));
        bool found=false;
        for(unsigned i=0;i<strings->envc;i++) {
            const char *value=(const char *)P2V(strings->pages[strings->envp[i]/PAGE_SIZE])+strings->envp[i]%PAGE_SIZE;
            found|=!strcmp(value,path);
        }
        CHECK(found); proc_strings_free(strings);
    }
    committed_timezone_error=-ENOENT;
    kfree(copy); proc_discard(child); retire(id);
    puts("H01 environment: retained target subject, mapped G32 root, LC_ALL/settings/validated TZ, override and corruption refusal PASS");
}
static void test_amendment_launch(struct proc_thread *logon)
{
    expected_uid=1400;struct ciuki_credential c=standard(expected_uid);struct ciuki_security_profile profile=profile_for(c.uid);
    security_set_grant_ops(&fake_grants);
    struct ciuki_security_console boot=enter_gate(logon,0,4);CHECK(boot.console_epoch && !boot.authentication_required);
    CHECK(leave_gate(logon,&boot)==-EACCES);
    uint32_t id;CHECK(!security_session_create(&c,&profile,&id));
    struct ciuki_security_launch desk,server;
    struct ciuki_security_launch input=launch_input(id,2),sentinel;
    memset(&sentinel,0xa5,sizeof(sentinel));
    for (int fail=0;fail<2;fail++) {
        CHECK(!ua_write(logon->process->memory,SEC_SPAWN,&input,96));
        CHECK(!ua_write(logon->process->memory,SEC_OUT,&sentinel,96));
        struct ciuki_security_args args=security_args(8); args.session_id=id; args.spawn_address=SEC_SPAWN;
        args.output_address=SEC_OUT; args.output_bytes=96;
        CHECK(!ua_write(logon->process->memory,SEC_ARGS,&args,64)); desktop_select(logon);
        struct trap_frame tf={.eax=101,.ebx=SEC_ARGS,.ecx=64}; copy_fail_after=fail;
        CHECK(proc_syscall(&tf)==-EFAULT); copy_fail_after=-1;
        struct ciuki_security_launch unchanged;
        CHECK(!ua_read(logon->process->memory,&unchanged,SEC_OUT,96) && !memcmp(&unchanged,&sentinel,96));
        CHECK(security_session_generation(id)==1 && !session_find(id)->launches[1].state);
    }
    input.reserved[0]=1;
    CHECK(extended_call(logon,8,id,&input,&server,96)==-EINVAL);
    input=launch_input(id,2); input.version=2;
    CHECK(extended_call(logon,8,id,&input,&server,96)==-EOPNOTSUPP);
    struct proc_ledger baseline,after;proc_snapshot(&baseline);unsigned heap=heap_blocks,pages=pages_used,failures=0;
    bool ok=false;
    for (int fail=0;fail<160;fail++) {
        struct ciuki_security_launch in=launch_input(id,2);
        CHECK(!ua_write(logon->process->memory,SEC_SPAWN,&in,96));
        struct ciuki_security_args a=security_args(8);a.session_id=id;a.spawn_address=SEC_SPAWN;a.output_address=SEC_OUT;a.output_bytes=96;
        CHECK(!ua_write(logon->process->memory,SEC_ARGS,&a,64));desktop_select(logon);
        struct trap_frame tf={.eax=101,.ebx=SEC_ARGS,.ecx=64};alloc_fail=fail;
        int err=proc_syscall(&tf);alloc_fail=-1;
        if (!err) { CHECK(!ua_read(logon->process->memory,&server,SEC_OUT,96));ok=true;break; }
        CHECK(err==-ENOMEM);failures++;
        proc_snapshot(&after);CHECK(!memcmp(&baseline,&after,sizeof(after)));
        CHECK(heap_blocks==heap && pages_used==pages && security_session_generation(id)==1);
    }
    CHECK(ok && failures>20);
    CHECK(!launch_call(logon,id,1,&desk));CHECK(launch_call(logon,id,1,&desk)==-EBUSY);
    CHECK(security_role(proc_find(server.pid))==7 && security_role(proc_find(desk.pid))==6);
    CHECK(desk.child_service_fd==-1 && server.child_display_fd==-1 && server.child_input_fd==-1);
    CHECK(!user_visible && !user_input);
    struct ciuki_security_link route={.version=1,.size=64,.service=5},client,accepted;
    struct proc_thread *desktop_thread=thread_of(proc_find(desk.pid));
    CHECK(!extended_call(desktop_thread,12,0,&route,&client,64));
    CHECK(!extended_call(logon,13,0,&route,&accepted,64));
    struct security_subject *desktop_subject=0;
    CHECK(!security_subject_acquire_endpoint(logon->process,accepted.endpoint_fd,accepted.endpoint_generation,&desktop_subject));
    CHECK(!security_subject_check(desktop_subject,(5u<<16)|5,id));
    CHECK(security_subject_check(desktop_subject,(5u<<16)|4,id)==-EPERM);
    CHECK(security_subject_check(desktop_subject,(5u<<16)|5,id+1)==-EACCES);
    CHECK(!desktop_close(desktop_thread->process,client.endpoint_fd));
    CHECK(security_subject_check(desktop_subject,(5u<<16)|5,id)==-ESRCH);
    security_subject_put(desktop_subject); CHECK(!desktop_close(logon->process,accepted.endpoint_fd));
    CHECK(extended_call(thread_of(proc_find(server.pid)),12,0,&route,&client,64)==-EPERM);
    CHECK(!poll_call(logon,&server) && server.state==1);
    struct ciuki_security_console locked=enter_gate(logon,id,1);
    CHECK(locked.authentication_required && !user_visible);
    ready_child(&server,0);CHECK(!poll_call(logon,&server) && server.state==2);
    ready_child(&desk,0);CHECK(!poll_call(logon,&desk) && desk.state==2 && !user_visible);
    struct process *dp=proc_find(desk.pid);const struct ciuki_credential before=*security_credential(dp);
    dp->cpu_ticks+=17;CHECK(dp->state==PROC_LIVE && dp->cpu_ticks==17);
    CHECK(!security_console_attention(4));CHECK(leave_gate(logon,&locked)==-EAGAIN && !user_visible);
    struct ciuki_security_console attention=enter_gate(logon,id,4);
    CHECK(attention.authentication_required && attention.authentication_epoch>locked.authentication_epoch);
    /* Registered LOGON represents the consumed correlated AUTH success. */
    CHECK(!leave_gate(logon,&attention) && user_visible && user_input);
    CHECK(leave_gate(logon,&attention)==-EAGAIN);
    CHECK(!memcmp(&before,security_credential(dp),64) && dp->cpu_ticks==17);
    /* Snapshots must never report a recycled child fd as the grant/console. */
    int old_console=desk.child_console_fd;
    CHECK(!desktop_close(dp,old_console)); CHECK(safe_install(dp)==old_console);
    CHECK(!poll_call(logon,&desk) && desk.child_console_fd==-1);
    /* fx-acc-dosfs: same-session children inherit the fresh user console as
     * stdio, never role/control/grant fds, even with CLOEXEC cleared. */
    for (unsigned fd=0;fd<CIUKI_OPEN_MAX;fd++) dp->fds[fd].flags=0;
    struct process *descendant; CHECK(!proc_prepare(dp,&descendant));
    CHECK(!proc_inherit(descendant,dp,0,0) && !security_role(descendant));
    for (unsigned fd=0;fd<3;fd++) CHECK(descendant->fds[fd].object==dp->fds[fd].object &&
        descendant->fds[fd].object==dp->fds[0].object && !descendant->fds[fd].flags);
    for (unsigned fd=3;fd<CIUKI_OPEN_MAX;fd++) CHECK(!descendant->fds[fd].object);
    proc_discard(descendant);
    for (uint32_t role=2;role<=3;role++) {
        struct process *trusted;role_fixture(role,&trusted);
        struct ciuki_security_console current=enter_gate(logon,id,1);
        uint32_t epoch=current.authentication_epoch;
        stop_collect(trusted);
        CHECK(!user_visible && session_find(id)->console.authentication_required &&
            session_find(id)->console.authentication_epoch>epoch && leave_gate(logon,&current)==-EAGAIN);
        role_fixture(role,&trusted);
        current=enter_gate(logon,id,4);CHECK(current.authentication_required);
        CHECK(!leave_gate(logon,&current) && user_visible);
        stop_collect(trusted);CHECK(!user_visible);
    }
    struct ciuki_security_console repeated=enter_gate(logon,id,4),again=enter_gate(logon,id,4);
    CHECK(!memcmp(&repeated,&again,64));
    fence_error=-EBUSY;struct ciuki_security_console in={.version=1,.size=64,.session_id=id,
        .session_generation=security_session_generation(id),.reason=2};
    CHECK(extended_call(logon,10,id,&in,&again,64)==-EBUSY && !user_visible);fence_error=0;
    retire(id);
    CHECK(!security_session_create(&c,&profile,&id));CHECK(!launch_call(logon,id,2,&server));
    uint64_t launch_started=g_ticks;
    g_current=&controller;
    g_ticks=launch_started+5000;security_poll();
    CHECK(!poll_call(logon,&server) && server.state==1 && !server.error);
    g_ticks=launch_started+CIUKI_SECURITY_LAUNCH_TIMEOUT_MS-1;security_poll();
    CHECK(!poll_call(logon,&server) && server.state==1 && !server.error);
    g_ticks++;security_poll();
    CHECK(!poll_call(logon,&server) && server.state==4 && server.error==-ETIMEDOUT);
    retire(id);
    CHECK(!security_session_create(&c,&profile,&id));CHECK(!launch_call(logon,id,2,&server));
    ready_child(&server,-EIO);CHECK(!poll_call(logon,&server) && server.state==4 && server.error==-EIO);
    retire(id);
    CHECK(fences>=8 && activations>=3);
    security_set_grant_ops(0);
    printf("H01 amendment launch/console: %u allocation failures; readiness, concealed CPU progress, epochs, physical attention, cookies, UI/ACCOUNT restart, fence failure, negative ready and timeout PASS\n",failures);
}
static struct ciuki_security_link connect_security(struct proc_thread *client,uint32_t service)
{
    struct ciuki_security_link in={.version=1,.size=64,.service=service},out;
    CHECK(!extended_call(client,12,0,&in,&out,64));return out;
}
static struct ciuki_security_link accept_security(struct proc_thread *server,uint32_t service)
{
    struct ciuki_security_link in={.version=1,.size=64,.service=service},out;
    CHECK(!extended_call(server,13,0,&in,&out,64));return out;
}
static int frame_send(struct proc_thread *t,const struct ciuki_security_link *l,uint64_t id,uint32_t flags,
                      uint32_t total,uint32_t offset,uint32_t bytes)
{
    struct ciuki_message m={.length=64+bytes};
    uint32_t h[16]={0x31435343,1,64,l->service,1,flags,(uint32_t)id,(uint32_t)(id>>32),
        l->endpoint_generation,bytes,0,0,0,total,offset,0};
    memcpy(m.data,h,64);memset(m.data+64,0x42,bytes);
    desktop_select(t);CHECK(!ua_write(t->process->memory,SEC_OUT,&m,sizeof(m)));
    return channel_send(t->process,l->endpoint_fd,SEC_OUT,DONTWAIT);
}
static int cancel_security(struct proc_thread *t,const struct ciuki_security_link *l,uint64_t id)
{
    struct ciuki_security_link in={.version=1,.size=64,.service=l->service,.endpoint_fd=l->endpoint_fd,
        .endpoint_generation=l->endpoint_generation,.request_id_lo=(uint32_t)id,.request_id_hi=(uint32_t)(id>>32)};
    return extended_call(t,14,0,&in,0,64);
}
static struct security_subject *retain_security(struct proc_thread *server,
                                                const struct ciuki_security_link *link)
{
    struct security_subject *subject=0;
    CHECK(!security_subject_acquire_endpoint(server->process,link->endpoint_fd,
                                             link->endpoint_generation,&subject));
    CHECK(subject); return subject;
}
static void test_review_same_link(struct proc_thread *logon,struct proc_thread *at)
{
    unsigned heap_before=heap_blocks,pages_before=pages_used;
    struct process *account=at->process;
    struct ciuki_security_link client=connect_security(logon,2),server=accept_security(at,2);
    struct security_subject *a=retain_security(at,&server),*b=retain_security(at,&server);
    CHECK(a!=b && security_subject_same_link(a,b)==1 && security_subject_same_link(b,a)==1);
    CHECK(security_subject_same_link(a,a)==1);
    CHECK(security_subject_same_link(0,a)==-EACCES && security_subject_same_link(a,0)==-EACCES);
    CHECK(security_subject_same_link(account->subject,a)==-EACCES);
    CHECK(security_subject_same_link(account->subject,account->subject)==-EACCES);
    int duplicate=desktop_dup(account,server.endpoint_fd,0,false,0); CHECK(duplicate>=0);
    struct ciuki_security_link alias=server; alias.endpoint_fd=duplicate;
    struct security_subject *dup=retain_security(at,&alias);
    CHECK(dup!=a && security_subject_same_link(a,dup)==1);
    CHECK(!desktop_close(account,duplicate)); security_subject_put(dup);
    struct ciuki_security_link other_client=connect_security(logon,2),other_server=accept_security(at,2);
    struct security_subject *other=retain_security(at,&other_server);
    CHECK(!memcmp(security_subject_credential(a),security_subject_credential(other),64));
    CHECK(security_subject_same_link(a,other)==0 && security_subject_same_link(other,a)==0);
#ifdef CIUKI_ACCOUNTS_LINK_ADAPTER
    struct account_link_fixture fixture={.subjects={a,b,other}};
    struct ciuki_accounts_link_binding binding={.context=&fixture,.same_link=account_link_compare};
    struct acct_kernel adapter={.ctx=&binding,.same_link=ciuki_accounts_same_link};
    struct acct_subject aa={.retained=41,.uid=1},ab={.retained=42,.uid=2},ac={.retained=43,.uid=1};
    CHECK(adapter.same_link(adapter.ctx,&aa,&ab)==1 && adapter.same_link(adapter.ctx,&aa,&aa)==1);
    CHECK(adapter.same_link(adapter.ctx,&aa,&ac)==0);
    CHECK(adapter.same_link(0,&aa,&ab)==-EIO);
    struct ciuki_accounts_link_binding missing={0}; CHECK(adapter.same_link(&missing,&aa,&ab)==-EIO);
    CHECK(adapter.same_link(adapter.ctx,0,&ab)==-EACCES);
    ab.retained=0; CHECK(adapter.same_link(adapter.ctx,&aa,&ab)==-EACCES);
    ab.retained=99; CHECK(adapter.same_link(adapter.ctx,&ab,&ab)==-EACCES);
    ab.retained=42;
#endif
    struct security_subject *reverse=retain_security(logon,&client);
    CHECK(security_subject_same_link(a,reverse)==0); security_subject_put(reverse);
    CHECK(!desktop_close(logon->process,client.endpoint_fd));
    CHECK(security_subject_same_link(a,b)==-ESRCH && security_subject_same_link(a,a)==-ESRCH);
#ifdef CIUKI_ACCOUNTS_LINK_ADAPTER
    CHECK(adapter.same_link(adapter.ctx,&aa,&ab)==-ESRCH);
    CHECK(adapter.same_link(adapter.ctx,&aa,&aa)==-ESRCH);
    CHECK(adapter.same_link(adapter.ctx,&ab,&ac)==-ESRCH);
    puts("H01 review 4 adapter: actual ACCOUNT callback, distinct handles, forged snapshots, missing binding, invalid handles and revocation PASS");
#endif
    CHECK(!desktop_close(account,server.endpoint_fd));
    struct ciuki_security_link reused_client=connect_security(logon,2),reused_server=accept_security(at,2);
    CHECK(reused_client.endpoint_fd==client.endpoint_fd && reused_server.endpoint_fd==server.endpoint_fd);
    CHECK(reused_server.endpoint_generation!=server.endpoint_generation);
    struct security_subject *reused=retain_security(at,&reused_server);
    CHECK(security_subject_same_link(a,reused)==-ESRCH && security_subject_same_link(reused,a)==-ESRCH);
    CHECK(security_subject_same_link(reused,reused)==1 && security_subject_same_link(reused,other)==0);
    security_subject_put(a); security_subject_put(b); security_subject_put(other); security_subject_put(reused);
    CHECK(!desktop_close(logon->process,other_client.endpoint_fd));
    CHECK(!desktop_close(account,other_server.endpoint_fd));
    CHECK(!desktop_close(logon->process,reused_client.endpoint_fd));
    CHECK(!desktop_close(account,reused_server.endpoint_fd));

    struct process *dying; struct proc_thread *dt=make_process(logon->process,&dying);
    uint32_t pid=dying->pid,generation=security_process_generation(dying);
    connect_security(dt,2); server=accept_security(at,2);
    a=retain_security(at,&server); b=retain_security(at,&server);
    CHECK(security_subject_same_link(a,b)==1);
    stop_collect(dying);
    CHECK(security_subject_same_link(a,b)==-ESRCH);
    CHECK(!desktop_close(account,server.endpoint_fd));
    /* Production PIDs are monotonic. Force numeric reuse at the fixture
     * boundary too, so equality must still honor the retained incarnation. */
    uint32_t saved_next_pid=next_pid; next_pid=pid;
    struct process *replacement; dt=make_process(logon->process,&replacement); next_pid=saved_next_pid;
    CHECK(replacement->pid==pid && security_process_generation(replacement)>generation);
    connect_security(dt,2); reused_server=accept_security(at,2);
    CHECK(reused_server.endpoint_fd==server.endpoint_fd);
    reused=retain_security(at,&reused_server);
    CHECK(security_subject_pid(a)==security_subject_pid(reused));
    CHECK(security_subject_same_link(a,reused)==-ESRCH && security_subject_same_link(reused,a)==-ESRCH);
    CHECK(security_subject_same_link(reused,reused)==1);
    security_subject_put(a); security_subject_put(b); security_subject_put(reused);
    stop_collect(replacement); CHECK(!desktop_close(account,reused_server.endpoint_fd));
    CHECK(heap_blocks==heap_before && pages_used==pages_before);
    puts("H01 review 4: separate acquisitions and dup match; different links, revoked leases, reused descriptors and process generations cannot alias PASS");
}
static void test_review_service_accept(struct proc_thread *logon,struct proc_thread *at)
{
    struct process *account=at->process;
    int original=desktop_fd_slot(account,0);
    struct ciuki_security_link client=connect_security(logon,2);
    struct proc_object *endpoint=account->fds[original].object;
    CHECK(endpoint);
    int duplicate=desktop_dup(account,original,0,false,0); CHECK(duplicate>=0);
    CHECK(!desktop_close(account,original) && safe_install(account)==original);
    struct proc_object *replacement=account->fds[original].object;
    struct ciuki_security_link accepted=accept_security(at,2);
    CHECK(accepted.endpoint_fd==duplicate && account->fds[accepted.endpoint_fd].object==endpoint);
    CHECK(accepted.endpoint_generation==client.endpoint_generation && accepted.peer_pid==logon->process->pid);
    CHECK(!frame_send(logon,&client,1,1,0,0,0)); desktop_select(at);
    CHECK(channel_recv(account,accepted.endpoint_fd,SEC_OUT,DONTWAIT)==1);
    CHECK(!desktop_close(logon->process,client.endpoint_fd));
    CHECK(account->fds[duplicate].object==endpoint && account->fds[original].object==replacement);
    CHECK(!desktop_close(account,duplicate) && !desktop_close(account,original));
    puts("H01 review 3 (b): ACCEPT resolves duplicated pending endpoint after original fd reuse; receive succeeds; accepted endpoint stays owned PASS");
}
static void test_review_service_disconnect(struct proc_thread *logon,struct proc_thread *at)
{
    struct process *account=at->process;
    unsigned heap_before=heap_blocks,pages_before=pages_used;
    struct ciuki_security_link in={.version=1,.size=64,.service=2},out;
    for (unsigned i=0;i<2*CIUKI_OPEN_MAX;i++) {
        int original=desktop_fd_slot(account,0);
        struct ciuki_security_link client=connect_security(logon,2);
        CHECK(account->fds[original].object);
        CHECK(!desktop_close(logon->process,client.endpoint_fd));
        CHECK(!account->fds[original].object && heap_blocks==heap_before && pages_used==pages_before);
    }
    CHECK(extended_call(at,13,0,&in,&out,64)==-EAGAIN);
    int original=desktop_fd_slot(account,0);
    struct ciuki_security_link client=connect_security(logon,2);
    CHECK(!frame_send(logon,&client,1,1,200,0,1));
    CHECK(cancel_security(logon,&client,1)==1 && !account->fds[original].object);
    CHECK(!service_exchanges && pages_used==pages_before);
    CHECK(!desktop_close(logon->process,client.endpoint_fd));
    client=connect_security(logon,2);
    int duplicate=desktop_dup(account,original,0,false,0); CHECK(duplicate>=0);
    CHECK(!desktop_close(account,original) && safe_install(account)==original);
    struct proc_object *replacement=account->fds[original].object;
    CHECK(!desktop_close(logon->process,client.endpoint_fd));
    CHECK(!account->fds[duplicate].object && account->fds[original].object==replacement);
    CHECK(!desktop_close(account,original));
    client=connect_security(logon,2);
    CHECK(!desktop_close(account,original) && safe_install(account)==original);
    replacement=account->fds[original].object;
    CHECK(extended_call(at,13,0,&in,&out,64)==-EAGAIN);
    CHECK(frame_send(logon,&client,1,1,0,0,0)==-ESRCH);
    CHECK(!desktop_close(logon->process,client.endpoint_fd) && account->fds[original].object==replacement);
    CHECK(!desktop_close(account,original));
    struct process *dying; struct proc_thread *dt=make_process(logon->process,&dying);
    struct security_peer peer;
    client=connect_security(dt,2);
    CHECK(!channel_peer_get(account,original,&peer));
    connect_security(dt,2); stop_collect(dying);
    CHECK(!account->fds[original].object && desktop_fd_slot(account,0)==original);
    CHECK(!channel_peer_live(&peer)); channel_peer_put(&peer);
    CHECK(extended_call(at,13,0,&in,&out,64)==-EAGAIN);
    struct ciuki_credential credential=standard(1460);
    struct ciuki_security_profile profile=profile_for(credential.uid);
    uint32_t id; CHECK(!security_session_create(&credential,&profile,&id));
    dt=session_process(logon->process,id,&dying);
    connect_security(dt,2); connect_security(dt,2); retire(id);
    CHECK(!account->fds[original].object && extended_call(at,13,0,&in,&out,64)==-EAGAIN);
    client=connect_security(logon,2);
    CHECK(!frame_send(logon,&client,1,1,200,0,1)); g_ticks+=5000; security_poll();
    CHECK(!account->fds[original].object && !service_exchanges && pages_used==pages_before);
    CHECK(!desktop_close(logon->process,client.endpoint_fd));
    CHECK(heap_blocks==heap_before && pages_used==pages_before);
    /* Kernel OWNER's table is outside proc_find(), but has the same pending
     * endpoint ownership obligation as a published ACCOUNT process. */
    int owner_fd=desktop_fd_slot(proc_supervisor(),0);
    for (unsigned i=0;i<2*CIUKI_OPEN_MAX;i++) {
        client=connect_security(at,3);
        CHECK(proc_supervisor()->fds[owner_fd].object);
        CHECK(!desktop_close(account,client.endpoint_fd));
        CHECK(!proc_supervisor()->fds[owner_fd].object && heap_blocks==heap_before);
    }
    puts("H01 review 3 (a): repeated unaccepted disconnects, cancellation, process/session death, timeout and duplicate cleanup reclaim exact server endpoints; retained peers and reused slots survive PASS");
}
/* fx-acceptwake: the POSIX listening-endpoint rule on call 101. POSIX
 * accept(): a listening socket is readable while a connection is pending;
 * poll() reports POLLIN for it. The listening descriptor's readiness
 * (channel_listen_poll_events, what native poll() evaluates) must equal
 * "SERVICE_ACCEPT would return a link", and publishing a link must wake the
 * pollers. Old kernels have no SERVICE_LISTEN: the first LISTEN fails. */
static unsigned poll_wakes;
void net_fd_changed(struct process *p, unsigned fd) { (void)p; (void)fd; poll_wakes++; }
/* fx-pollherd (cf3c7e36d): a pending link wakes the polls registered on the
 * listening descriptors' head (channel_service_offered -> poll_wake), no
 * longer every poller through net_fd_changed(0, 0). The fixture polls the
 * listener as native poll() does: one entry on channel_poll_head(). */
static void listen_poll_woken(struct poll_table *t, bool any_context)
{
    (void)t;
    CHECK(!any_context);
    poll_wakes++;
}
static int listen_ready(struct process *p, int fd)
{
    struct desktop_description *d=desktop_fd(p,fd);
    CHECK(d && d->kind==DESKTOP_LISTEN);
    return channel_listen_poll_events(p,d);
}
static void test_service_listen(struct proc_thread *logon,struct proc_thread *at,struct proc_thread *uit)
{
    struct process *account=at->process;
    unsigned heap_before=heap_blocks,pages_before=pages_used,descriptions=desktop_objects.descriptions;
    struct ciuki_security_link in={.version=1,.size=64,.service=2},listener,auth,out;
    /* The registered server role only; the same record rules as ACCEPT. */
    CHECK(extended_call(logon,15,0,&in,&listener,64)==-EPERM);
    CHECK(extended_call(uit,15,0,&in,&listener,64)==-EPERM);
    in.service=9; CHECK(extended_call(at,15,0,&in,&listener,64)==-EINVAL); in.service=2; /* 7: fx-sshcmd console bridge, 8: fx-pointprint PRINT */
    in.endpoint_fd=3; CHECK(extended_call(at,15,0,&in,&listener,64)==-EINVAL); in.endpoint_fd=0;
    struct ciuki_security_args beyond=security_args(22); CHECK(invoke(at,&beyond)==-EINVAL); /* 16: fx-ota SPAWN_REMOTE; 17/18: fx-hlmode registry cache; 19..21: fx-sshcmd REMOTE session */
    CHECK(desktop_objects.descriptions==descriptions);
    CHECK(!extended_call(at,15,0,&in,&listener,64));
    CHECK(listener.service==2 && listener.server_role==3 && listener.endpoint_fd>=0 &&
          listener.service_generation==security_role_generation(account) && !listener.peer_pid);
    CHECK(!desktop_fd(account,listener.endpoint_fd)->object.inheritable &&
          (account->fds[listener.endpoint_fd].flags&FD_CLOEXEC));
    struct ciuki_security_link auth_in={.version=1,.size=64,.service=1};
    CHECK(!extended_call(at,15,0,&auth_in,&auth,64) && auth.endpoint_fd!=listener.endpoint_fd);
    /* Idle: no readiness, no spurious POLLIN. */
    CHECK(!listen_ready(account,listener.endpoint_fd) && !listen_ready(account,auth.endpoint_fd));
    CHECK(extended_call(at,13,0,&in,&out,64)==-EAGAIN);
    /* A connection arrives: the pollers are woken and the listener is
     * readable; the other service's listener is not. */
    struct poll_table poller; struct poll_entry polled={0};
    poll_table_setup(&poller,listen_poll_woken,NULL);
    poll_entry_add(&poller,&polled,channel_poll_head(desktop_fd(account,listener.endpoint_fd)),POLLIN|POLLERR|POLLHUP);
    unsigned wakes=poll_wakes;
    struct ciuki_security_link client=connect_security(logon,2);
    CHECK(poll_wakes>wakes && poller.triggered && poller.wakes==1);
    poll_entry_remove(&polled);
    CHECK(listen_ready(account,listener.endpoint_fd)==POLLIN && !listen_ready(account,auth.endpoint_fd));
    /* The description names a service, not an authority: another process
     * polling it (not the registered server) sees nothing. */
    CHECK(!channel_listen_poll_events(logon->process,desktop_fd(account,listener.endpoint_fd)));
    /* Readable exactly while ACCEPT returns a link. */
    struct ciuki_security_link accepted=accept_security(at,2);
    CHECK(accepted.peer_pid==logon->process->pid && !listen_ready(account,listener.endpoint_fd));
    CHECK(extended_call(at,13,0,&in,&out,64)==-EAGAIN);
    /* Two pending: readable until both are accepted. */
    struct ciuki_security_link c2=connect_security(logon,2),c3=connect_security(logon,2);
    CHECK(listen_ready(account,listener.endpoint_fd)==POLLIN);
    struct ciuki_security_link a2=accept_security(at,2);
    CHECK(listen_ready(account,listener.endpoint_fd)==POLLIN);
    struct ciuki_security_link a3=accept_security(at,2);
    CHECK(!listen_ready(account,listener.endpoint_fd));
    /* A client that leaves before ACCEPT withdraws its connection. */
    struct ciuki_security_link gone=connect_security(logon,2);
    CHECK(listen_ready(account,listener.endpoint_fd)==POLLIN);
    CHECK(!desktop_close(logon->process,gone.endpoint_fd));
    CHECK(!listen_ready(account,listener.endpoint_fd) && extended_call(at,13,0,&in,&out,64)==-EAGAIN);
    /* Noninheritable even with CLOEXEC cleared; a duplicate reports the same. */
    account->fds[listener.endpoint_fd].flags=0;
    struct process *child; CHECK(!proc_prepare(account,&child)); CHECK(!proc_inherit(child,account,0,0));
    for (unsigned i=0;i<CIUKI_OPEN_MAX;i++) CHECK(child->fds[i].object!=account->fds[listener.endpoint_fd].object);
    proc_discard(child);
    int dup=desktop_dup(account,listener.endpoint_fd,0,false,0); CHECK(dup>=0);
    struct ciuki_security_link late=connect_security(logon,2);
    CHECK(listen_ready(account,dup)==POLLIN);
    CHECK(!desktop_close(logon->process,late.endpoint_fd) && !listen_ready(account,dup));
    CHECK(!desktop_close(account,dup));
    desktop_select(logon);
    CHECK(!desktop_close(logon->process,client.endpoint_fd) && !desktop_close(logon->process,c2.endpoint_fd) &&
          !desktop_close(logon->process,c3.endpoint_fd));
    CHECK(!desktop_close(account,accepted.endpoint_fd) && !desktop_close(account,a2.endpoint_fd) &&
          !desktop_close(account,a3.endpoint_fd));
    CHECK(!desktop_close(account,listener.endpoint_fd) && !desktop_close(account,auth.endpoint_fd));
    CHECK(heap_blocks==heap_before && pages_used==pages_before && desktop_objects.descriptions==descriptions);
    puts("fx-acceptwake H01: SERVICE_LISTEN only for the registered server; POLLIN exactly while ACCEPT returns a link (idle, pending, accepted, two pending, client gone, other service, other process); CONNECT wakes pollers; noninheritable, dup, no leak PASS");
}
static void test_amendment_service(struct proc_thread *logon)
{
    struct process *account;struct proc_thread *at=role_fixture(3,&account);
    struct process *ui;struct proc_thread *uit=role_fixture(2,&ui);
    test_review_same_link(logon,at);
    test_review_service_accept(logon,at);
    test_review_service_disconnect(logon,at);
    test_service_listen(logon,at,uit);
    for (uint32_t operation=4;operation<=11;operation++) if (operation!=7) {
        struct ciuki_security_args denied=security_args(operation);
        CHECK(invoke(at,&denied)==-EPERM);
    }
    struct ciuki_security_link al=connect_security(logon,1),ar=accept_security(at,1);
    CHECK(al.peer_role==3 && ar.peer_role==1 && al.endpoint_generation==ar.endpoint_generation);
    struct security_subject *subject=0;
    CHECK(!security_subject_acquire_endpoint(account,ar.endpoint_fd,ar.endpoint_generation,&subject));
    CHECK(!security_subject_check(subject,(1u<<16)|5,0) && security_subject_role(subject)==1);
    CHECK(!security_subject_get(subject));security_subject_put(subject);
    { /* fx-bc-st2: ACCOUNTS 10..13 (ST-14 recovery capture) are REGISTRY-only. */
        struct process *registry; struct proc_thread *rt=role_fixture(CIUKI_SECURITY_ROLE_REGISTRY,&registry);
        struct ciuki_security_link cl=connect_security(logon,2),cr=accept_security(at,2);
        struct ciuki_security_link rl=connect_security(rt,2),rr=accept_security(at,2);
        struct security_subject *other=0,*broker=0;
        CHECK(!security_subject_acquire_endpoint(account,cr.endpoint_fd,cr.endpoint_generation,&other));
        CHECK(!security_subject_acquire_endpoint(account,rr.endpoint_fd,rr.endpoint_generation,&broker));
        CHECK(!security_subject_check(other,(2u<<16)|6,0) && !security_subject_check(broker,(2u<<16)|6,0));
        for (uint32_t op=10;op<=13;op++)
            CHECK(security_subject_check(other,(2u<<16)|op,0)==-EPERM && !security_subject_check(broker,(2u<<16)|op,0));
        CHECK(security_subject_check(broker,(2u<<16)|14,0)==-EOPNOTSUPP);
        security_subject_put(other); security_subject_put(broker);
        CHECK(!desktop_close(logon->process,cl.endpoint_fd) && !desktop_close(account,cr.endpoint_fd));
        CHECK(!desktop_close(registry,rl.endpoint_fd) && !desktop_close(account,rr.endpoint_fd));
        stop_collect(registry);
        puts("fx-bc-st2: ACCOUNTS recovery operations 10..13 only for the REGISTRY role PASS");
    }
    logon->process->fds[al.endpoint_fd].flags=0;
    struct process *child; CHECK(!proc_prepare(logon->process,&child)); CHECK(!proc_inherit(child,logon->process,0,0));
    for (unsigned i=0;i<CIUKI_OPEN_MAX;i++) CHECK(child->fds[i].object!=logon->process->fds[al.endpoint_fd].object);
    proc_discard(child);
    unsigned heap_before=heap_blocks,pages_before=pages_used;
    for (int fail=0;fail<4;fail++) {
        alloc_fail=fail; int error=frame_send(logon,&al,1,1,8192,0,1); alloc_fail=-1;
        CHECK(error==-ENOMEM && !service_exchanges && heap_blocks==heap_before && pages_used==pages_before);
    }
    CHECK(frame_send(logon,&al,1,1,8193,0,192)==-EINVAL);
    CHECK(!frame_send(logon,&al,1,1,200,0,192));
    desktop_select(at);CHECK(channel_recv(account,ar.endpoint_fd,SEC_OUT,DONTWAIT)==-EAGAIN);
    CHECK(frame_send(logon,&al,1,1,200,193,7)==-EINVAL);
    CHECK(cancel_security(logon,&al,1)==1);
    CHECK(security_subject_check(subject,0,0)==-ESRCH);security_subject_put(subject);
    CHECK(!desktop_close(logon->process,al.endpoint_fd));CHECK(!desktop_close(account,ar.endpoint_fd));
    struct ciuki_security_link next=connect_security(logon,1);ar=accept_security(at,1);
    CHECK(next.endpoint_fd==al.endpoint_fd && next.endpoint_generation!=al.endpoint_generation);
    CHECK(!frame_send(logon,&next,1,1,200,0,192));CHECK(!frame_send(logon,&next,1,1,200,192,8));
    desktop_select(at);CHECK(channel_recv(account,ar.endpoint_fd,SEC_OUT,DONTWAIT)==1);
    CHECK(!security_subject_acquire_endpoint(account,ar.endpoint_fd,ar.endpoint_generation,&subject));
    CHECK(cancel_security(logon,&next,1)==0 && !security_subject_live(subject));
    CHECK(frame_send(at,&ar,1,2,0,0,0)==-ESRCH);security_subject_put(subject);
    CHECK(!desktop_close(logon->process,next.endpoint_fd));CHECK(!desktop_close(account,ar.endpoint_fd));
    next=connect_security(uit,1);ar=accept_security(at,1);
    CHECK(!security_subject_acquire_endpoint(account,ar.endpoint_fd,ar.endpoint_generation,&subject));
    CHECK(!security_subject_check(subject,(1u<<16)|1,0));
    CHECK(security_subject_check(subject,(1u<<16)|5,0)==-EPERM);
    CHECK(!desktop_close(ui,next.endpoint_fd));CHECK(!security_subject_live(subject));
    security_subject_put(subject);CHECK(!desktop_close(account,ar.endpoint_fd));
    next=connect_security(logon,1);ar=accept_security(at,1);
    unsigned body_pages=pages_used,queued=desktop_objects.messages;
    for (unsigned off=0;off<8192;off++) CHECK(!frame_send(logon,&next,2,1,8192,off,1));
    CHECK(pages_used==body_pages+2 && desktop_objects.messages==queued);
    for (unsigned i=0;i<43;i++) {desktop_select(at);CHECK(channel_recv(account,ar.endpoint_fd,SEC_OUT,DONTWAIT)==1);}
    CHECK(!frame_send(at,&ar,2,2,0,0,0));desktop_select(logon);
    CHECK(channel_recv(logon->process,next.endpoint_fd,SEC_OUT,DONTWAIT)==1 && !service_exchanges);
    CHECK(frame_send(logon,&next,2,1,0,0,0)==-EINVAL);
    CHECK(!frame_send(logon,&next,3,1,2,0,1));g_ticks+=5000;
    CHECK(cancel_security(logon,&next,3)==0);
    CHECK(!desktop_close(logon->process,next.endpoint_fd));CHECK(!desktop_close(account,ar.endpoint_fd));
    next=connect_security(logon,1); ar=accept_security(at,1);
    CHECK(!frame_send(logon,&next,1,1,0,0,0)); desktop_select(at);
    CHECK(channel_recv(account,ar.endpoint_fd,SEC_OUT,DONTWAIT)==1);
    CHECK(!frame_send(at,&ar,1,2,200,0,1)); g_ticks+=5000; security_poll();
    CHECK(!service_exchanges && cancel_security(logon,&next,1)==0);
    CHECK(!desktop_close(logon->process,next.endpoint_fd)); CHECK(!desktop_close(account,ar.endpoint_fd));
    struct ciuki_security_link clients[9],servers[9];
    for (unsigned i=0;i<9;i++) { clients[i]=connect_security(logon,1); servers[i]=accept_security(at,1); }
    for (unsigned i=0;i<8;i++) CHECK(!frame_send(logon,&clients[i],1,1,0,0,0));
    CHECK(service_exchanges==8 && frame_send(logon,&clients[8],1,1,0,0,0)==-EAGAIN);
    for (unsigned i=0;i<9;i++) {
        CHECK(cancel_security(logon,&clients[i],1)==(i<8 ? 1 : 0));
        CHECK(!desktop_close(logon->process,clients[i].endpoint_fd)); CHECK(!desktop_close(account,servers[i].endpoint_fd));
    }
    CHECK(!service_exchanges);
    stop_collect(ui);stop_collect(account);
    puts("H01 amendment services: role-bound CONNECT/ACCEPT, retained checks, 8192-byte framing, gaps/replays, cancellation before/after dequeue, late reply, fd generations and timeout PASS");
}
static void test_amendment_restart_matrix(struct proc_thread **current)
{
    security_set_grant_ops(&fake_grants); expected_uid=1450;
    struct ciuki_credential c=standard(expected_uid); struct ciuki_security_profile profile=profile_for(c.uid);
    for (unsigned phase=0;phase<2;phase++) for (uint32_t role=1;role<=3;role++) {
        struct proc_thread *logon=*current;
        struct process *service=logon->process;
        if (role!=1) role_fixture(role,&service);
        uint32_t generation=security_role_generation(service),id;
        CHECK(!security_session_create(&c,&profile,&id));
        struct ciuki_security_launch server,desk;
        CHECK(!launch_call(logon,id,2,&server) && !launch_call(logon,id,1,&desk));
        struct ciuki_security_console old=enter_gate(logon,id,1);
        if (phase) {
            ready_child(&server,0); CHECK(!poll_call(logon,&server));
            ready_child(&desk,0); CHECK(!poll_call(logon,&desk));
        }
        stop_collect(service);
        CHECK(!user_visible && session_find(id)->console.authentication_required);
        struct proc_thread *replacement=role_fixture(role,&service);
        CHECK(security_role_generation(service)>generation);
        if (role==1) { *current=logon=replacement; service->actions[SIGCHLD].handler=SIG_IGN; }
        CHECK(leave_gate(logon,&old)==-EAGAIN);
        if (!phase) { ready_child(&server,0); ready_child(&desk,0); }
        CHECK(!poll_call(logon,&server) && server.state==2);
        CHECK(!poll_call(logon,&desk) && desk.state==2 && !user_visible);
        struct ciuki_security_console fresh=enter_gate(logon,id,4);
        CHECK(fresh.authentication_required && fresh.authentication_epoch>old.authentication_epoch);
        CHECK(!leave_gate(logon,&fresh) && user_visible);
        CHECK(leave_gate(logon,&fresh)==-EAGAIN);
        retire(id); if (role!=1) stop_collect(service);
    }
    /* An uncontained device cannot be given to the next session. */
    uint32_t id,state; CHECK(!security_session_create(&c,&profile,&id));
    struct ciuki_security_launch server; CHECK(!launch_call(*current,id,2,&server));
    fence_error=-EBUSY;
    CHECK(!security_session_end(id,true,&state) && state==2); proc_collect();
    CHECK(!security_session_end(id,false,&state) && state==2);
    uint32_t another; CHECK(security_session_create(&c,&profile,&another)==-EBUSY);
    fence_error=0; security_poll(); retire(id);
    CHECK(!security_session_create(&c,&profile,&id));
    struct proc_thread *logon=*current;
    uint32_t path=SEC_ARGS+0x600,argument=SEC_ARGS+0x650,vector=SEC_ARGS+0x700,argv[]={argument,0};
    CHECK(!ua_write(logon->process->memory,path,"/Programs/test",15));
    CHECK(!ua_write(logon->process->memory,argument,"test",5));
    CHECK(!ua_write(logon->process->memory,vector,argv,sizeof(argv)));
    struct ciuki_spawn_args spawn={.size=32,.path=path,.argv=vector};
    CHECK(!ua_write(logon->process->memory,SEC_SPAWN,&spawn,32));
    struct ciuki_security_args args=security_args(5);args.session_id=id;args.spawn_address=SEC_SPAWN;
    desktop_select(logon); CHECK(!ua_write(logon->process->memory,SEC_ARGS,&args,64));
    struct trap_frame frame={.eax=101,.ebx=SEC_ARGS,.ecx=64};
    close_stop_parent=true; int close_error=proc_syscall(&frame);close_stop_parent=false;
    CHECK(close_error==-EACCES);
    CHECK(logon->process->state==PROC_STOPPING && !session_find(id)->refs);
    /* Direct host dispatch has no architecture return-to-user epilogue. */
    task_kill(logon->task,0);
    stop_collect(logon->process);
    struct process *replacement; *current=role_fixture(1,&replacement);replacement->actions[SIGCHLD].handler=SIG_IGN;
    retire(id);
    security_set_grant_ops(0);
    puts("H01 restart matrix: LOGON/UI/ACCOUNT before readiness and before LEAVE, fresh control binding, no POLL unlock; failed-fence containment PASS");
}

/* fx-ota ssh (review B): CIUKI_SECURITY_SPAWN_REMOTE. The SSH service (role
 * 9, SYSTEM) starts the remote shell under the authenticated administrator's
 * own credential: the same proc_prepare/credential_environment/cwd/exec path
 * as SPAWN_CREDENTIAL, a sessionless Administrators+Users template, a
 * pipe-only descriptor map handed over, and a kernel audit line. Every other
 * caller and template is refused. Fails on 853cc0aec (no operation 16). */
/* The kernel's own ACCOUNT store lookup (fs/owner_system.c reads
 * accounts.db; system_owner_test.c runs the production one): uid, ACCT_*
 * type, ACCT_* flags. */
static const struct { uint32_t uid, groups, flags; } fake_accounts[]={
    {500,3,2}, {501,4,2}, {1000,3,9}, {1001,2,1}, {1004,3,0}, {1006,4,1}, {1010,3,1} };
int owner_system_account(uint32_t uid, uint32_t *groups, uint32_t *flags)
{
    for (unsigned i=0;i<ARRAY_SIZE(fake_accounts);i++)
        if (fake_accounts[i].uid==uid) { *groups=fake_accounts[i].groups; *flags=fake_accounts[i].flags; return 0; }
    return -ENOENT;
}
static struct ciuki_credential remote_admin(uint32_t uid)
{
    return (struct ciuki_credential){ .version=1, .size=64, .uid=uid,
        .primary_gid=545, .group_count=2, .groups={544,545} };
}
static int remote_call(struct proc_thread *t, const struct ciuki_credential *c, const struct ciuki_spawn_args *spawn)
{
    CHECK(!ua_write(t->process->memory,SEC_CRED,c,64));
    if (spawn) CHECK(!ua_write(t->process->memory,SEC_SPAWN,spawn,32));
    struct ciuki_security_args a=security_args(CIUKI_SECURITY_SPAWN_REMOTE);
    a.credential_address=SEC_CRED; a.spawn_address=SEC_SPAWN;
    int err=invoke(t,&a);
    return err ? err : (int)a.result;
}
static struct proc_thread *process_thread(struct process *p)
{
    for (unsigned i=0;i<CIUKI_THREAD_MAX;i++) if (proc_thread_slot(i) && proc_thread_slot(i)->process==p) return proc_thread_slot(i);
    return 0;
}
static void test_security_remote_spawn(struct proc_thread *logon)
{
    struct process *sshd; struct proc_thread *st=role_fixture(CIUKI_SECURITY_ROLE_SSHD,&sshd);
    sshd->actions[SIGCHLD].handler=SIG_IGN;
    CHECK(security_system(sshd) && security_sshd_lineage(sshd));
    CHECK(security_subject_ssh_profile(sshd->subject));
    CHECK(!security_subject_ssh_profile(logon->process->subject));
    /* Dropbear authenticates in a SYSTEM child, not in the listener's role.
     * The accepted ACCOUNT link carries the kernel's lineage attestation. */
    struct process *connection; CHECK(!proc_prepare(sshd,&connection));
    struct ciuki_file image=fixture_file(); struct proc_strings *args=proc_strings_new();
    CHECK(args && !proc_strings_add(args,"sshd",5,false));
    CHECK(!prepare_image(connection,&image,args,0)); proc_strings_free(args); proc_publish(connection,0);
    CHECK(!security_role(connection) && security_subject_ssh_profile(connection->subject));
    struct process *account; struct proc_thread *at=role_fixture(CIUKI_SECURITY_ROLE_ACCOUNT,&account);
    struct ciuki_security_link client=connect_security(process_thread(connection),2);
    struct ciuki_security_link accepted=accept_security(at,2);
    CHECK(!client.flags && accepted.flags==CIUKI_SECURITY_LINK_SSH_PROFILE && !accepted.peer_role);
    CHECK(!desktop_close(connection,client.endpoint_fd) && !desktop_close(account,accepted.endpoint_fd));
    stop_collect(connection); stop_collect(account);
    const struct ciuki_file_ops ops={.open=security_image_open};proc_set_file_ops(&ops);
    expected_uid=1000;
    const uint32_t path=SEC_ARGS+0x500, vector=SEC_ARGS+0x600, argument=SEC_ARGS+0x700;
    const uint32_t envp=SEC_ARGS+0x800, env=SEC_ARGS+0x900, env2=SEC_ARGS+0xa00, fdmap=SEC_ARGS+0xb00;
    uint32_t argv[2]={argument,0}, envv[3]={env,env2,0};
    CHECK(!ua_write(sshd->memory,path,"/Programs/test",15));
    CHECK(!ua_write(sshd->memory,argument,"ciuki-shell",12));
    CHECK(!ua_write(sshd->memory,vector,argv,sizeof(argv)));
    CHECK(!ua_write(sshd->memory,envp,envv,sizeof(envv)));
    static const char home[]="HOME=/Windows/Profiles/u000003e8/Documents";
    CHECK(!ua_write(sshd->memory,env,home,sizeof(home)));
    CHECK(!ua_write(sshd->memory,env2,"CIUKI_SSH_USER=owner",21));
    struct ciuki_spawn_args spawn={.size=32,.path=path,.argv=vector,.envp=envp,.flags=CIUKI_SPAWN_NEW_GROUP};
    struct ciuki_credential c=remote_admin(1000);

    /* The pipes of the session: read end to 0, write end to 1 and 2. */
    int32_t pipe[2];CHECK(!channel_pipe_pair(sshd,pipe));
    struct ciuki_spawn_fd map[3]={{pipe[0],0},{pipe[1],1},{pipe[1],2}};
    CHECK(!ua_write(sshd->memory,fdmap,map,sizeof(map)));
    spawn.fd_list=fdmap;spawn.fd_count=3;
    unsigned records=remote_records, opened=image_opens;
    int pid=remote_call(st,&c,&spawn);CHECK(pid>0 && image_opens==opened+1);
    struct process *child=proc_find((uint32_t)pid);CHECK(child && child->ppid==sshd->pid);
    const struct ciuki_credential *cc=security_credential(child);
    CHECK(cc->uid==1000 && cc->primary_gid==545 && cc->group_count==2 && cc->groups[0]==544 && cc->groups[1]==545);
    CHECK(!cc->session_id && !cc->flags && !child->subject->session && !security_role(child));
    CHECK(!security_system(child) && security_admin(child) && security_sshd_lineage(child));
    CHECK(!security_subject_ssh_profile(child->subject));
    CHECK(desktop_fd(child,0) && desktop_fd(child,1) && desktop_fd(child,1)==desktop_fd(child,2));
    CHECK(!sshd->fds[pipe[0]].object && !sshd->fds[pipe[1]].object);
    for (unsigned i=3;i<CIUKI_OPEN_MAX;i++) CHECK(!child->fds[i].object);
    char expected[128];
    snprintf(expected,sizeof(expected),"[security] remote session: uid=1000 program=/Programs/test pid=%d by pid=%u",pid,sshd->pid);
    CHECK(remote_records==records+1 && !strcmp(remote_record,expected));

    /* The administrator-credential child is in the lineage (reboot, capture)
     * but can never start a remote session itself: only SYSTEM hops can. */
    struct proc_thread *ct=process_thread(child);
    CHECK(ct); spawn.fd_count=0;spawn.fd_list=0;records=remote_records;
    CHECK(remote_call(ct,&c,&spawn)==-EPERM && remote_records==records+1 &&
          strstr(remote_record,"uid=1000") && strstr(remote_record,"error=-1: caller is not a SYSTEM process of the SSH service"));
    stop_collect(child);

    /* No other caller: the LOGON role, SYSTEM but not the SSH lineage. */
    spawn.fd_count=0;spawn.fd_list=0;
    records=remote_records;
    CHECK(remote_call(logon,&c,0)==-EPERM && remote_records==records+1 && strstr(remote_record,"caller is not the SSH service"));

    /* Second re-review: the kernel confirms the account in the ACCOUNT store
     * itself. A well-formed administrator template is refused for a
     * standard account, a disabled administrator, an unknown uid and a
     * Guest-type record, each with its audit line; nothing is opened. */
    struct { uint32_t uid; const char *why; } accounts[]={
        {1001,"not an administrator account"}, {500,"account disabled"}, {1004,"account disabled"},
        {1777,"no such account in the account store"}, {1006,"not an administrator account"} };
    opened=image_opens;
    for (unsigned i=0;i<ARRAY_SIZE(accounts);i++) {
        records=remote_records;
        struct ciuki_credential who=remote_admin(accounts[i].uid);
        CHECK(remote_call(st,&who,&spawn)==-EACCES && remote_records==records+1);
        char uid_text[32];snprintf(uid_text,sizeof(uid_text),"uid=%u by pid=%u error=-13: ",accounts[i].uid,sshd->pid);
        CHECK(strstr(remote_record,uid_text) && strstr(remote_record,accounts[i].why));
    }
    CHECK(image_opens==opened);
    /* Early record errors are audited as well. */
    records=remote_records;spawn.size=31;
    CHECK(remote_call(st,&c,&spawn)==-EINVAL && remote_records==records+1 && strstr(remote_record,"spawn record"));
    spawn.size=32;
    records=remote_records;
    struct ciuki_security_args early=security_args(CIUKI_SECURITY_SPAWN_REMOTE);early.spawn_address=SEC_SPAWN;
    CHECK(invoke(st,&early)==-EINVAL && remote_records==records+1 && strstr(remote_record,"remote session refused"));

    /* Templates: administrators only, no session, no interactive flag. */
    struct { uint32_t uid,gid,count,g0,g1,flags,session,version; int error; } bad[]={
        {0,0,1,0,0,0,0,1,-EINVAL},          /* SYSTEM */
        {501,546,1,546,0,0,0,1,-EINVAL},    /* Guest */
        {1001,545,1,545,0,0,0,1,-EINVAL},   /* standard user */
        {1000,544,2,544,545,0,0,1,-EINVAL}, /* primary group */
        {1000,545,2,545,544,0,0,1,-EINVAL}, /* group order */
        {1000,545,2,544,545,1,0,1,-EINVAL}, /* interactive flag */
        {1000,545,2,544,545,0,7,1,-EINVAL}, /* a session id */
        {1000,545,2,544,545,0,0,2,-EOPNOTSUPP},
        {0xffffffffu,545,2,544,545,0,0,1,-EINVAL},
    };
    opened=image_opens;
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) {
        struct ciuki_credential b=remote_admin(bad[i].uid);
        b.primary_gid=bad[i].gid;b.group_count=bad[i].count;b.groups[0]=bad[i].g0;b.groups[1]=bad[i].g1;
        b.flags=bad[i].flags;b.session_id=bad[i].session;b.version=bad[i].version;
        CHECK(remote_call(st,&b,&spawn)==bad[i].error);
    }
    CHECK(image_opens==opened);
    struct ciuki_security_args a=security_args(CIUKI_SECURITY_SPAWN_REMOTE);
    a.credential_address=SEC_CRED;a.spawn_address=SEC_SPAWN;a.profile_address=SEC_PROFILE;CHECK(invoke(st,&a)==-EINVAL);
    a.profile_address=0;a.session_id=1;CHECK(invoke(st,&a)==-EINVAL);
    a.session_id=0;a.credential_address=0;CHECK(invoke(st,&a)==-EINVAL);
    /* The fixed environment keys are still checked against the profile. */
    CHECK(!ua_write(sshd->memory,env,"HOME=/System",13));
    CHECK(remote_call(st,&c,&spawn)==-EINVAL && image_opens==opened);
    CHECK(!ua_write(sshd->memory,env,home,sizeof(home)));
    /* Only pipe ends are handed over: a channel or any other object is refused. */
    int32_t channel[2];CHECK(!channel_pair(sshd,channel));
    sshd->fds[channel[0]].flags=0; /* inheritable, so only the pipe rule refuses it */
    struct ciuki_spawn_fd one={channel[0],0};
    CHECK(!ua_write(sshd->memory,fdmap,&one,sizeof(one)));
    spawn.fd_list=fdmap;spawn.fd_count=1;
    /* The ends move only after the image is loaded: the image was opened,
     * the refused channel end stays in the service's table. */
    CHECK(remote_call(st,&c,&spawn)==-EPERM && sshd->fds[channel[0]].object && image_opens==opened+1);
    CHECK(!desktop_close(sshd,channel[0]) && !desktop_close(sshd,channel[1]));
    spawn.fd_list=0;spawn.fd_count=0;
    stop_collect(sshd);
    proc_set_file_ops(0);
    puts("fx-ota ssh H01 remote session: SSH role only, administrator template, no session, pipe handoff, environment checked, audit line PASS");
}
/* fx-sshcmd (docs/design/ssh-admin.md 5.2-5.7): the REMOTE logon session.
 * CREATE by the SSH connection only (SYSTEM, SSH lineage), the account
 * checked in the store, the peer text made printable, one per connection and
 * CIUKI_SECURITY_REMOTE_SESSION_MAX in all; SPAWN_REMOTE into it (credential
 * session id, no console, no desktop role, children inherit it); QUERY;
 * the committed profile; the same-user console bridge (SERVICE_DESKTOP);
 * the end on END, on the creator's exit and on the last member's exit, with
 * SIGTERM, then SIGKILL after the grace; every audit line. */
static struct ciuki_security_remote remote_record_for(const char *peer)
{
    struct ciuki_security_remote r={.version=1,.size=sizeof(r)};
    snprintf(r.peer,sizeof(r.peer),"%s",peer);
    return r;
}
static int remote_create_call(struct proc_thread *t, const struct ciuki_credential *c, const struct ciuki_security_remote *r)
{
    CHECK(!ua_write(t->process->memory,SEC_CRED,c,64));
    CHECK(!ua_write(t->process->memory,SEC_SPAWN,r,sizeof(*r)));
    struct ciuki_security_args a=security_args(CIUKI_SECURITY_REMOTE_SESSION_CREATE);
    a.credential_address=SEC_CRED; a.spawn_address=SEC_SPAWN;
    int err=invoke(t,&a);
    return err ? err : (int)a.result;
}
static int remote_query_call(struct proc_thread *t, uint32_t id, struct ciuki_security_remote *out)
{
    struct ciuki_security_args a=security_args(CIUKI_SECURITY_REMOTE_SESSION_QUERY);
    a.session_id=id; a.output_address=SEC_OUT; a.output_bytes=sizeof(*out);
    int err=invoke(t,&a);
    if (!err) CHECK(!ua_read(t->process->memory,out,SEC_OUT,sizeof(*out)));
    return err;
}
static int remote_end_call(struct proc_thread *t, uint32_t id, uint32_t *state)
{
    struct ciuki_security_args a=security_args(CIUKI_SECURITY_REMOTE_SESSION_END);
    a.session_id=id;
    int err=invoke(t,&a);
    if (!err && state) *state=a.state;
    return err;
}
/* SPAWN_REMOTE of /Programs/test into session (0: sessionless), no descriptors. */
static int remote_spawn_into(struct proc_thread *t, uint32_t uid, uint32_t session)
{
    struct process *p=t->process;
    const uint32_t path=SEC_ARGS+0x500, vector=SEC_ARGS+0x600, argument=SEC_ARGS+0x700;
    uint32_t argv[2]={argument,0};
    CHECK(!ua_write(p->memory,path,"/Programs/test",15));
    CHECK(!ua_write(p->memory,argument,"ciuki-shell",12));
    CHECK(!ua_write(p->memory,vector,argv,sizeof(argv)));
    struct ciuki_spawn_args spawn={.size=32,.path=path,.argv=vector,.flags=CIUKI_SPAWN_NEW_GROUP};
    CHECK(!ua_write(p->memory,SEC_SPAWN,&spawn,32));
    struct ciuki_credential c=remote_admin(uid);
    CHECK(!ua_write(p->memory,SEC_CRED,&c,64));
    struct ciuki_security_args a=security_args(CIUKI_SECURITY_SPAWN_REMOTE);
    a.credential_address=SEC_CRED; a.spawn_address=SEC_SPAWN; a.session_id=session;
    expected_uid=uid;
    int err=invoke(t,&a);
    return err ? err : (int)a.result;
}
static struct process *ssh_connection(struct process *sshd)
{
    struct process *connection; CHECK(!proc_prepare(sshd,&connection));
    struct ciuki_file image=fixture_file(); struct proc_strings *args=proc_strings_new();
    CHECK(args && !proc_strings_add(args,"sshd",5,false));
    CHECK(!prepare_image(connection,&image,args,0)); proc_strings_free(args); proc_publish(connection,0);
    connection->actions[SIGCHLD].handler=SIG_IGN;
    return connection;
}
static void test_security_remote_session(struct proc_thread *logon)
{
    struct process *sshd; struct proc_thread *st=role_fixture(CIUKI_SECURITY_ROLE_SSHD,&sshd);
    sshd->actions[SIGCHLD].handler=SIG_IGN;
    struct process *connection=ssh_connection(sshd); struct proc_thread *ct=process_thread(connection);
    const struct ciuki_file_ops ops={.open=security_image_open};proc_set_file_ops(&ops);
    struct ciuki_credential admin=remote_admin(1000);
    struct ciuki_security_remote record=remote_record_for("192.0.2.7 port 50022\x01");
    char expected[256];

    /* Refusals, each audited: not the SSH service, a standard account, a
     * template with a session or the interactive flag, malformed records. */
    unsigned records=remote_records;
    CHECK(remote_create_call(logon,&admin,&record)==-EPERM && remote_records==records+1 &&
          strstr(remote_record,"[security] remote session start refused: uid=4294967295 by pid=") && strstr(remote_record,"caller is not a SYSTEM process of the SSH service"));
    struct ciuki_credential standard_one=remote_admin(1001);
    CHECK(remote_create_call(ct,&standard_one,&record)==-EACCES && strstr(remote_record,"not an administrator account"));
    struct ciuki_credential templated=admin; templated.session_id=3;
    CHECK(remote_create_call(ct,&templated,&record)==-EINVAL);
    templated=admin; templated.flags=CIUKI_CRED_INTERACTIVE;
    CHECK(remote_create_call(ct,&templated,&record)==-EINVAL);
    struct ciuki_security_remote bad=record; bad.version=2;
    CHECK(remote_create_call(ct,&admin,&bad)==-EOPNOTSUPP);
    bad=record; bad.size=96; CHECK(remote_create_call(ct,&admin,&bad)==-EINVAL);
    bad=record; bad.uid=1000; CHECK(remote_create_call(ct,&admin,&bad)==-EINVAL);
    bad=record; bad.reserved[6]=1; CHECK(remote_create_call(ct,&admin,&bad)==-EINVAL);
    bad=record; bad.console_state=CIUKI_SECURITY_CONSOLE_USER; CHECK(remote_create_call(ct,&admin,&bad)==-EINVAL);   /* fx-sshfix: output only */
    bad=record; memset(bad.peer,'x',sizeof(bad.peer)); CHECK(remote_create_call(ct,&admin,&bad)==-EINVAL && strstr(remote_record,"session record"));
    { struct ciuki_security_args a=security_args(CIUKI_SECURITY_REMOTE_SESSION_CREATE);
      a.credential_address=SEC_CRED; a.spawn_address=SEC_SPAWN; a.flags=1; CHECK(invoke(ct,&a)==-EINVAL); }

    /* The session: printable peer, audited start, one per connection. */
    records=remote_records;
    int id=remote_create_call(ct,&admin,&record);
    CHECK(id>0 && remote_records==records+1);
    snprintf(expected,sizeof(expected),"[security] remote session start: uid=1000 session=%d peer=192.0.2.7.port.50022. by pid=%u",id,connection->pid);
    CHECK(!strcmp(remote_record,expected));
    CHECK(security_remote_session((uint32_t)id) && !session_find((uint32_t)id));
    CHECK(remote_create_call(ct,&admin,&record)==-EBUSY && strstr(remote_record,"already has a remote session"));
    struct ciuki_security_profile profile;
    CHECK(!security_session_profile((uint32_t)id,&profile) && profile.uid==1000 && !strcmp(profile.path,"/Windows/Profiles/u000003e8"));
    struct ciuki_credential seen; CHECK(!security_session_credential((uint32_t)id,&seen) && seen.uid==1000 && seen.session_id==(uint32_t)id && !seen.flags);
    uint32_t state=0; CHECK(!security_session_query(connection,(uint32_t)id,&state) && state==CIUKI_SECURITY_SESSION_ACTIVE);
    CHECK(security_session_generation((uint32_t)id)==1 && !security_session_desktop((uint32_t)id));

    /* QUERY: the caller's own (sessionless) record and the session's, with
     * nobody logged on at the console. */
    struct ciuki_security_remote q;
    CHECK(!remote_query_call(ct,0,&q) && q.version==1 && q.size==128 && !q.kind && !q.session_id && !q.uid &&
          !q.console_session_id && q.console_uid==CIUKI_UID_INVALID);
    CHECK(!remote_query_call(ct,(uint32_t)id,&q) && q.kind==CIUKI_SECURITY_SESSION_KIND_REMOTE && q.uid==1000 &&
          q.state==CIUKI_SECURITY_SESSION_ACTIVE && q.creator_pid==connection->pid && !q.members && !strcmp(q.peer,"192.0.2.7.port.50022."));
    CHECK(remote_query_call(ct,9999,&q)==-ESRCH);
    { struct ciuki_security_args a=security_args(CIUKI_SECURITY_REMOTE_SESSION_QUERY);
      a.output_address=SEC_OUT; a.output_bytes=64; CHECK(invoke(ct,&a)==-EINVAL); }

    /* SPAWN_REMOTE into the session: only this connection; the child is a
     * member (session id, no console session, no desktop, no role). */
    CHECK(remote_spawn_into(ct,1000,9999)==-EINVAL && strstr(remote_record,"session is not a remote session"));
    CHECK(remote_spawn_into(st,1000,(uint32_t)id)==-EPERM && strstr(remote_record,"session belongs to another connection"));
    CHECK(remote_spawn_into(ct,1010,(uint32_t)id)==-EINVAL && strstr(remote_record,"credential does not match the session"));
    records=remote_records;
    int pid=remote_spawn_into(ct,1000,(uint32_t)id);
    CHECK(pid>0 && remote_records==records+1);
    snprintf(expected,sizeof(expected),"[security] remote session: uid=1000 program=/Programs/test pid=%d by pid=%u session=%d",pid,connection->pid,id);
    CHECK(!strcmp(remote_record,expected));
    struct process *member=proc_find((uint32_t)pid); CHECK(member && member->ppid==connection->pid);
    const struct ciuki_credential *mc=security_credential(member);
    CHECK(mc->uid==1000 && mc->session_id==(uint32_t)id && !mc->flags && !member->subject->session && !security_role(member));
    CHECK(security_admin(member) && !security_system(member) && security_sshd_lineage(member) && security_process_live(member));
    struct proc_thread *mt=process_thread(member);
    CHECK(!remote_query_call(mt,0,&q) && q.kind==CIUKI_SECURITY_SESSION_KIND_REMOTE && q.session_id==(uint32_t)id && q.members==1);
    CHECK(!security_session_query(member,(uint32_t)id,&state) && state==CIUKI_SECURITY_SESSION_ACTIVE);
    /* Its children inherit the session (normal spawn path). */
    struct process *grandchild; CHECK(!proc_prepare(member,&grandchild));
    CHECK(security_credential(grandchild)->session_id==(uint32_t)id); proc_discard(grandchild);
    /* A member is neither the creator nor the system: END refused. */
    CHECK(remote_end_call(mt,(uint32_t)id,0)==-EPERM);
    g_current=&controller; security_poll(); CHECK(remote_find((uint32_t)id)->had_members);

    /* The same-user console bridge (SERVICE_DESKTOP 7). Nobody logged on: refused. */
    unsigned bridges=bridge_records;
    struct ciuki_security_link bridge_in={.version=1,.size=64,.service=CIUKI_SECURITY_SERVICE_DESKTOP},link_out;
    CHECK(extended_call(mt,12,0,&bridge_in,&link_out,64)==-EACCES && bridge_records==bridges+1 &&
          strstr(bridge_record,"another user or nobody is logged on"));
    CHECK(extended_call(ct,12,0,&bridge_in,&link_out,64)==-EACCES && strstr(bridge_record,"no session"));
    /* uid 1000 at the console: its desktop serves the bridge for the member. */
    security_set_grant_ops(&fake_grants); expected_uid=1000;
    struct ciuki_credential console=standard(1000); struct ciuki_security_profile console_profile=profile_for(1000);
    uint32_t cid; CHECK(!security_session_create(&console,&console_profile,&cid));
    struct ciuki_security_launch server,desk;
    CHECK(!launch_call(logon,cid,2,&server) && !launch_call(logon,cid,1,&desk));
    struct process *desktop=proc_find(desk.pid); CHECK(desktop && security_role(desktop)==CIUKI_SECURITY_ROLE_DESKTOP);
    CHECK(security_service_server(CIUKI_SECURITY_SERVICE_DESKTOP,(uint32_t)id)==desktop);
    CHECK(security_service_server(CIUKI_SECURITY_SERVICE_DESKTOP,cid)==desktop);
    CHECK(!security_service_server(CIUKI_SECURITY_SERVICE_DESKTOP,0));
    /* fx-sshfix L5: before LOGON's activation the trusted gate is up (as when
     * locked): QUERY says so and the client is refused, audited; the
     * desktop's own server lookup above is unaffected. */
    CHECK(!remote_query_call(mt,0,&q) && q.console_session_id==cid && q.console_uid==1000 &&
          q.console_state==CIUKI_SECURITY_CONSOLE_TRUSTED);
    bridges=bridge_records;
    CHECK(extended_call(mt,12,0,&bridge_in,&link_out,64)==-EACCES && bridge_records==bridges+1 &&
          strstr(bridge_record,"the console is locked or at the logon screen"));
    session_find(cid)->console.state=CIUKI_SECURITY_CONSOLE_USER;   /* LOGON's SECURE_LEAVE (console_activate) */
    CHECK(!remote_query_call(mt,0,&q) && q.console_state==CIUKI_SECURITY_CONSOLE_USER);
    struct ciuki_security_link listen_in={.version=1,.size=64,.service=CIUKI_SECURITY_SERVICE_DESKTOP},listener;
    struct proc_thread *dt=process_thread(desktop);
    CHECK(!extended_call(dt,15,0,&listen_in,&listener,64) && listener.session_id==cid && listener.server_role==CIUKI_SECURITY_ROLE_DESKTOP);
    CHECK(extended_call(mt,15,0,&listen_in,&listener,64)==-EPERM);   /* only the desktop listens */
    struct ciuki_security_link client=connect_security(mt,CIUKI_SECURITY_SERVICE_DESKTOP);
    struct ciuki_security_link accepted=accept_security(dt,CIUKI_SECURITY_SERVICE_DESKTOP);
    CHECK(client.server_role==CIUKI_SECURITY_ROLE_DESKTOP && accepted.peer_pid==member->pid && accepted.session_id==(uint32_t)id &&
          !accepted.peer_role && accepted.service==CIUKI_SECURITY_SERVICE_DESKTOP);
    /* The desktop learns the peer's credential (QUERY_PEER) and its session (QUERY). */
    { struct ciuki_security_args a=security_args(CIUKI_SECURITY_QUERY_PEER); a.endpoint_fd=accepted.endpoint_fd;
      CHECK(!invoke(dt,&a)); struct ciuki_credential peer; CHECK(!ua_read(desktop->memory,&peer,SEC_OUT,64));
      CHECK(peer.uid==1000 && peer.session_id==(uint32_t)id); }
    struct security_subject *bridge_subject=0;
    CHECK(!security_subject_acquire_endpoint(desktop,accepted.endpoint_fd,accepted.endpoint_generation,&bridge_subject));
    CHECK(!security_subject_check(bridge_subject,(7u<<16)|1,0));
    security_subject_put(bridge_subject);
    CHECK(!desktop_close(member,client.endpoint_fd) && !desktop_close(desktop,accepted.endpoint_fd) && !desktop_close(desktop,listener.endpoint_fd));
    /* A REMOTE session of another administrator (uid 1010) is refused. */
    struct process *other_connection=ssh_connection(sshd); struct proc_thread *oct=process_thread(other_connection);
    struct ciuki_credential other_admin=remote_admin(1010);
    int other=remote_create_call(oct,&other_admin,&record); CHECK(other>0);
    int other_pid=remote_spawn_into(oct,1010,(uint32_t)other); CHECK(other_pid>0);
    struct process *other_member=proc_find((uint32_t)other_pid);
    bridges=bridge_records;
    CHECK(extended_call(process_thread(other_member),12,0,&bridge_in,&link_out,64)==-EACCES && bridge_records==bridges+1 &&
          strstr(bridge_record,"uid=1010"));
    CHECK(!security_service_server(CIUKI_SECURITY_SERVICE_DESKTOP,(uint32_t)other));
    retire(cid); security_set_grant_ops(0);
    CHECK(!remote_query_call(mt,0,&q) && !q.console_session_id && q.console_uid==CIUKI_UID_INVALID);

    /* The limit: four sessions at a time. */
    struct process *extra[2]; int extra_id[2];
    for (unsigned i=0;i<2;i++) { extra[i]=ssh_connection(sshd); extra_id[i]=remote_create_call(process_thread(extra[i]),&admin,&record); CHECK(extra_id[i]>0); }
    struct process *fifth=ssh_connection(sshd);
    CHECK(remote_create_call(process_thread(fifth),&admin,&record)==-EAGAIN && strstr(remote_record,"remote session limit reached"));
    /* END by the creator of a session without members: DEAD at once. */
    records=remote_records;
    CHECK(!remote_end_call(process_thread(extra[0]),(uint32_t)extra_id[0],&state) && state==CIUKI_SECURITY_SESSION_DEAD);
    snprintf(expected,sizeof(expected),"[security] remote session end: uid=1000 session=%d reason=ended by the SSH service",extra_id[0]);
    CHECK(remote_records==records+1 && !strcmp(remote_record,expected) && !remote_find((uint32_t)extra_id[0]));
    CHECK(!remote_end_call(process_thread(extra[0]),(uint32_t)extra_id[0],&state) && state==CIUKI_SECURITY_SESSION_DEAD);
    /* The creator's exit ends its session. */
    stop_collect(extra[1]);
    snprintf(expected,sizeof(expected),"[security] remote session end: uid=1000 session=%d reason=connection closed",extra_id[1]);
    CHECK(!strcmp(remote_record,expected) && !remote_find((uint32_t)extra_id[1]));
    stop_collect(extra[0]); stop_collect(fifth);

    /* The last member's exit ends the session (after the poll saw it). */
    stop_collect(member);
    records=remote_records; g_current=&controller; security_poll();
    snprintf(expected,sizeof(expected),"[security] remote session end: uid=1000 session=%d reason=last process exited",id);
    CHECK(remote_records==records+1 && !strcmp(remote_record,expected) && !security_remote_session((uint32_t)id));
    CHECK(security_session_profile((uint32_t)id,&profile)==-ESRCH && !security_session_query(connection,(uint32_t)id,&state) &&
          state==CIUKI_SECURITY_SESSION_DEAD);

    /* END with members: SIGTERM, then SIGKILL after the grace. A member that
     * ignores SIGTERM is killed; one with the default action ends at once. */
    stop_collect(connection);
    connection=ssh_connection(sshd); ct=process_thread(connection);
    id=remote_create_call(ct,&admin,&record); CHECK(id>0);
    int stubborn_pid=remote_spawn_into(ct,1000,(uint32_t)id), polite_pid=remote_spawn_into(ct,1000,(uint32_t)id);
    struct process *stubborn=proc_find((uint32_t)stubborn_pid), *polite=proc_find((uint32_t)polite_pid);
    CHECK(stubborn && polite);
    stubborn->actions[SIGTERM].handler=SIG_IGN;
    g_current=&controller; security_poll();
    CHECK(!remote_end_call(ct,(uint32_t)id,&state) && state==CIUKI_SECURITY_SESSION_CLOSING);
    uint64_t began=g_ticks;
    g_current=&controller; security_poll();
    CHECK(remote_find((uint32_t)id)->termed && stubborn->state==PROC_LIVE && polite->state!=PROC_LIVE);
    proc_collect();
    g_ticks=began+CIUKI_SECURITY_REMOTE_END_GRACE_MS-1; g_current=&controller; security_poll();
    CHECK(stubborn->state==PROC_LIVE && !remote_find((uint32_t)id)->killed);
    g_ticks=began+CIUKI_SECURITY_REMOTE_END_GRACE_MS; g_current=&controller; security_poll();
    CHECK(remote_find((uint32_t)id)->killed);
    proc_collect(); records=remote_records; g_current=&controller; security_poll();
    snprintf(expected,sizeof(expected),"[security] remote session end: uid=1000 session=%d reason=ended by the SSH service",id);
    CHECK(remote_records==records+1 && !strcmp(remote_record,expected) && !remote_find((uint32_t)id));
    /* Shut down (power_end.c) ends every session through security_session_end. */
    stop_collect(other_member); g_current=&controller; security_poll();
    CHECK(!remote_find((uint32_t)other));
    stop_collect(other_connection);
    id=remote_create_call(ct,&admin,&record); CHECK(id>0);
    CHECK(!security_session_end((uint32_t)id,true,&state) && state==CIUKI_SECURITY_SESSION_DEAD && strstr(remote_record,"reason=system shut down"));
    stop_collect(connection); stop_collect(sshd);
    proc_set_file_ops(0);
    puts("fx-sshcmd H01 remote logon session: SSH connection only, account and template checked, limit, member spawn, QUERY, profile, same-user console bridge, END/creator/last-member end with SIGTERM then SIGKILL, audit lines PASS");
}
/* fx-sshfix (docs/directives/fx-sshfix.md): the review findings on the
 * REMOTE logon session. L7 membership at spawn; L2 a spawn into a session
 * that has just ended answers ESRCH; L1 no rights during the grace; M1 the
 * console path's escalation for a member stuck in a kernel call (SIGKILL and
 * re-interruption at the grace, forced end and contained leftover 5 s later,
 * re-interrupted again until it unwinds) and an ending session never refuses
 * a new logon (the reconnect during the grace, four stuck sessions, a full
 * table reclaimed); L4 LOGON's operation 6 logs its own reason, operation-20
 * refusals are audited, the lines anyone can cause are rate limited; M2 the
 * session of each process in call 70 (CIUKI_PROC_LIST_SESSIONS). */
static struct process *remote_member(struct proc_thread *ct, uint32_t uid, uint32_t id)
{
    int pid=remote_spawn_into(ct,uid,id); CHECK(pid>0);
    struct process *m=proc_find((uint32_t)pid); CHECK(m);
    return m;
}
/* A member blocked in a kernel call that never unwinds (secure_gate_test.c stuck_desktop). */
static void remote_stuck(struct process *m)
{
    struct proc_thread *t=process_thread(m); CHECK(t);
    t->in_syscall=true; t->task->state=T_BLOCKED;
}
static void remote_unstick(struct process *m)
{
    struct proc_thread *t=process_thread(m); CHECK(t);
    g_current=&controller; t->in_syscall=false; task_kill(t->task,0); proc_collect();
}
static void remote_poll(void) { g_current=&controller; security_poll(); }
static void test_security_remote_sshfix(struct proc_thread *logon)
{
    struct process *sshd; struct proc_thread *st=role_fixture(CIUKI_SECURITY_ROLE_SSHD,&sshd); (void)st;
    sshd->actions[SIGCHLD].handler=SIG_IGN;
    const struct ciuki_file_ops ops={.open=security_image_open};proc_set_file_ops(&ops);
    struct ciuki_credential admin=remote_admin(1000);
    struct ciuki_security_remote record=remote_record_for("192.0.2.9");
    struct ciuki_security_remote q;
    char expected[256]; uint32_t state=0; unsigned records;
    struct process *connection=ssh_connection(sshd); struct proc_thread *ct=process_thread(connection);

    /* L7: a command shorter than PID 1's poll ends the session as soon as the
     * poll runs (old code: only after a poll had seen a member). */
    int id=remote_create_call(ct,&admin,&record); CHECK(id>0);
    struct process *member=remote_member(ct,1000,(uint32_t)id);
    CHECK(remote_find((uint32_t)id)->had_members);
    stop_collect(member);
    records=remote_records; remote_poll();
    snprintf(expected,sizeof(expected),"[security] remote session end: uid=1000 session=%d reason=last process exited",id);
    CHECK(remote_records==records+1 && !strcmp(remote_record,expected) && !remote_find((uint32_t)id));
    /* A spawn whose child is discarded before publication marks nothing. */
    int quiet=remote_create_call(ct,&admin,&record); CHECK(quiet>0);
    { struct process *child; CHECK(!proc_prepare(connection,&child)); const char *why;
      CHECK(!security_credential_attach(child,&admin) && !security_remote_join(child,connection,(uint32_t)quiet,&why));
      remote_poll(); CHECK(remote_find((uint32_t)quiet) && remote_find((uint32_t)quiet)->state==CIUKI_SECURITY_SESSION_ACTIVE);
      proc_discard(child); }
    remote_poll(); CHECK(remote_find((uint32_t)quiet) && !remote_find((uint32_t)quiet)->had_members);

    /* L2: the session ended between the SSH service's check and its spawn:
     * ESRCH (retry with a fresh session); never a REMOTE session: EINVAL. */
    records=remote_records;
    CHECK(remote_spawn_into(ct,1000,(uint32_t)id)==-ESRCH && remote_records==records+1 &&
          strstr(remote_record,"session is not an active remote session"));
    CHECK(remote_spawn_into(ct,1000,1)==-EINVAL && strstr(remote_record,"session is not a remote session"));
    CHECK(remote_spawn_into(ct,1000,99999)==-EINVAL);
    CHECK(!remote_end_call(ct,(uint32_t)quiet,&state) && state==CIUKI_SECURITY_SESSION_DEAD);

    /* L1: once the end begins a member keeps running for the grace (its
     * SIGTERM handler) but holds no rights, as a console member. */
    id=remote_create_call(ct,&admin,&record); CHECK(id>0);
    member=remote_member(ct,1000,(uint32_t)id); struct proc_thread *mt=process_thread(member);
    member->actions[SIGTERM].handler=SIG_IGN;
    CHECK(security_process_live(member) && security_subject_live(member->subject));
    CHECK(!remote_query_call(mt,0,&q) && q.kind==CIUKI_SECURITY_SESSION_KIND_REMOTE && q.session_id==(uint32_t)id);
    g_ticks+=1000; uint64_t began=g_ticks;
    CHECK(!remote_end_call(ct,(uint32_t)id,&state) && state==CIUKI_SECURITY_SESSION_CLOSING);
    CHECK(member->state==PROC_LIVE && !security_process_live(member) && !security_subject_live(member->subject));
    CHECK(remote_query_call(mt,0,&q)==-EACCES);
    { struct process *child; CHECK(proc_prepare(member,&child)==-EACCES); }
    struct ciuki_security_profile profile; CHECK(security_session_profile((uint32_t)id,&profile)==-ESRCH);
    { struct ciuki_security_link in={.version=1,.size=64,.service=CIUKI_SECURITY_SERVICE_DESKTOP},out;
      CHECK(extended_call(mt,12,0,&in,&out,64)==-EACCES); }
    /* An endpoint lease of a remote member follows its origin. */

    /* M1: the member enters STOPPING and blocks in a kernel call. */
    remote_poll(); CHECK(remote_find((uint32_t)id)->termed && member->state==PROC_LIVE);
    struct proc_thread *t=process_thread(member);
    remote_stuck(member); g_current=&controller; proc_stop(member,0,0);
    CHECK(member->state==PROC_STOPPING && t->task->state==T_READY);
    t->task->state=T_BLOCKED;
    g_ticks=began+CIUKI_SECURITY_REMOTE_END_GRACE_MS-1; remote_poll();
    CHECK(t->task->state==T_BLOCKED && !remote_find((uint32_t)id)->killed);
    records=remote_records;
    g_ticks=began+CIUKI_SECURITY_REMOTE_END_GRACE_MS; remote_poll();
    /* Re-interrupted and woken (old code: a STOPPING member was skipped). */
    CHECK(t->task->state==T_READY && remote_find((uint32_t)id)->killed && remote_records==records+1 &&
          strstr(remote_record,"end overdue") && strstr(remote_record,"still in a kernel call: interrupted again") &&
          strstr(remote_record,"threads_in_call=1"));
    t->task->state=T_BLOCKED;
    g_ticks=began+CIUKI_SECURITY_REMOTE_END_GRACE_MS+4999; remote_poll();
    CHECK(remote_find((uint32_t)id) && remote_find((uint32_t)id)->state==CIUKI_SECURITY_SESSION_CLOSING);
    records=remote_records;
    g_ticks=began+CIUKI_SECURITY_REMOTE_END_GRACE_MS+5000; remote_poll();
    /* Forced: DEAD, slot free, one contained leftover. */
    snprintf(expected,sizeof(expected),"[security] remote session %d ended with leftovers processes=1",id);
    CHECK(!remote_find((uint32_t)id) && remote_records==records+3 && !strcmp(remote_record,expected));
    CHECK(member->state==PROC_STOPPING && !security_process_live(member) && remote_leftovers==1);
    CHECK(remote_query_call(ct,(uint32_t)id,&q)==-ESRCH);
    /* PID 1 interrupts the leftover again about every 5 s. */
    remote_poll(); CHECK(t->task->state==T_BLOCKED);
    g_ticks+=5000; remote_poll(); CHECK(t->task->state==T_READY);
    t->task->state=T_BLOCKED;
    records=remote_records;
    remote_unstick(member); remote_poll();
    CHECK(remote_records==records+1 && !strcmp(remote_record,"[security] remote session leftovers released") && !remote_leftovers);

    /* M1: four sessions with a stuck member, all ending: new logons still
     * start (old code: EAGAIN until restart); only ACTIVE sessions count. */
    struct process *conns[8]; int ids[8]; struct process *stuck[4];
    for (unsigned i=0;i<4;i++) {
        conns[i]=ssh_connection(sshd); ids[i]=remote_create_call(process_thread(conns[i]),&admin,&record); CHECK(ids[i]>0);
        stuck[i]=remote_member(process_thread(conns[i]),1000,(uint32_t)ids[i]);
        remote_stuck(stuck[i]); stuck[i]->actions[SIGTERM].handler=SIG_IGN;
        g_ticks+=10;
        CHECK(!remote_end_call(process_thread(conns[i]),(uint32_t)ids[i],&state) && state==CIUKI_SECURITY_SESSION_CLOSING);
    }
    remote_poll();
    struct process *fresh[4]; struct process *fresh_member[4];
    for (unsigned i=0;i<4;i++) {
        fresh[i]=ssh_connection(sshd); ids[4+i]=remote_create_call(process_thread(fresh[i]),&admin,&record); CHECK(ids[4+i]>0);
        fresh_member[i]=remote_member(process_thread(fresh[i]),1000,(uint32_t)ids[4+i]);
    }
    /* Four ACTIVE: the SSH service's cap, as Dropbear's own. */
    conns[4]=ssh_connection(sshd);
    CHECK(remote_create_call(process_thread(conns[4]),&admin,&record)==-EAGAIN && strstr(remote_record,"remote session limit reached"));
    /* A reconnect while one connection's session is in its grace (old code:
     * the closing slot refused it, both caps being 4). */
    fresh_member[0]->actions[SIGTERM].handler=SIG_IGN;
    g_ticks+=10; stop_collect(fresh[0]);   /* the connection closes; its member ignores SIGTERM */
    CHECK(remote_find((uint32_t)ids[4])->state==CIUKI_SECURITY_SESSION_CLOSING);
    /* Every slot taken (four stuck, one in its grace, three ACTIVE): the
     * oldest ending session is ended by force and its slot reused. */
    unsigned reclaims=reclaim_records;
    int reconnect=remote_create_call(process_thread(conns[4]),&admin,&record); CHECK(reconnect>0);
    CHECK(reclaim_records==reclaims+1 && !remote_find((uint32_t)ids[0]) && strstr(remote_record,"remote session start: uid=1000"));
    CHECK(remote_find((uint32_t)ids[1]) && remote_find((uint32_t)ids[4]));   /* the oldest ending session only */
    CHECK(stuck[0]->state==PROC_STOPPING && !security_process_live(stuck[0]) && remote_leftovers>=1);
    /* Clean up: unstick, end everything. */
    for (unsigned i=0;i<4;i++) remote_unstick(stuck[i]);
    stop_collect(fresh_member[0]);
    for (unsigned i=1;i<4;i++) { stop_collect(fresh_member[i]); stop_collect(fresh[i]); }
    g_ticks+=20000; for (unsigned i=0;i<4;i++) remote_poll();
    for (unsigned i=0;i<4;i++) stop_collect(conns[i]);
    stop_collect(conns[4]); remote_poll();
    CHECK(!remote_find((uint32_t)reconnect) && !remote_leftovers);
    for (unsigned i=0;i<REMOTE_SLOTS;i++) CHECK(!remote_sessions[i].state);

    /* L4: LOGON's operation 6 on a REMOTE id logs its own reason (old code:
     * "system shut down"); END by LOGON through operation 20 too. */
    id=remote_create_call(ct,&admin,&record); CHECK(id>0);
    { struct ciuki_security_args a=security_args(CIUKI_SECURITY_SESSION_END); a.session_id=(uint32_t)id; a.flags=CIUKI_SECURITY_END_BEGIN;
      records=remote_records; CHECK(!invoke(logon,&a)); }
    snprintf(expected,sizeof(expected),"[security] remote session end: uid=1000 session=%d reason=ended by the logon service",id);
    CHECK(remote_records==records+1 && !strcmp(remote_record,expected));
    id=remote_create_call(ct,&admin,&record); CHECK(id>0);
    CHECK(!remote_end_call(logon,(uint32_t)id,&state) && state==CIUKI_SECURITY_SESSION_DEAD && strstr(remote_record,"reason=ended by the logon service"));
    /* Operation-20 refusals are audited. */
    g_ticks+=AUDIT_LIMIT_MS; remote_poll();
    id=remote_create_call(ct,&admin,&record); CHECK(id>0);
    member=remote_member(ct,1000,(uint32_t)id); mt=process_thread(member);
    records=remote_records;
    CHECK(remote_end_call(mt,(uint32_t)id,0)==-EPERM && remote_records==records+1);
    snprintf(expected,sizeof(expected),"[security] remote session end refused: session=%d uid=1000 by pid=%u error=%d: caller is neither the creating connection, LOGON nor the system",
             id,member->pid,-EPERM);
    CHECK(!strcmp(remote_record,expected));
    CHECK(remote_end_call(mt,0,0)==-EINVAL && strstr(remote_record,"session=0") && strstr(remote_record,": arguments"));
    CHECK(remote_end_call(mt,99999,0)==-ESRCH && strstr(remote_record,": no such session"));
    /* The lines anyone can cause are rate limited: 10 per 5 s, then one line
     * with the count (operation 19 from a process outside the SSH service). */
    stop_collect(member); remote_poll(); CHECK(!remote_find((uint32_t)id));
    g_ticks+=AUDIT_LIMIT_MS; remote_poll();
    records=remote_records;
    for (unsigned i=0;i<15;i++) CHECK(remote_create_call(logon,&admin,&record)==-EPERM);
    CHECK(remote_records==records+AUDIT_LIMIT_BURST);
    g_ticks+=AUDIT_LIMIT_MS-1; remote_poll(); CHECK(remote_records==records+AUDIT_LIMIT_BURST);
    g_ticks+=1; remote_poll();
    CHECK(remote_records==records+AUDIT_LIMIT_BURST+1 && !strcmp(remote_record,"[security] remote session audit: 5 lines suppressed in 5000 ms"));
    /* Service 7 refusals (a sessionless process): the same limit. */
    unsigned bridges=bridge_records;
    struct ciuki_security_link bridge_in={.version=1,.size=64,.service=CIUKI_SECURITY_SERVICE_DESKTOP},link_out;
    for (unsigned i=0;i<12;i++) CHECK(extended_call(ct,12,0,&bridge_in,&link_out,64)==-EACCES);
    CHECK(bridge_records==bridges+AUDIT_LIMIT_BURST && strstr(bridge_record,"no session"));
    g_ticks+=AUDIT_LIMIT_MS; remote_poll();
    CHECK(bridge_records==bridges+AUDIT_LIMIT_BURST+1 && !strcmp(bridge_record,"[security] console bridge refused: 2 lines suppressed in 5000 ms"));

    /* M2: call 70 with CIUKI_PROC_LIST_SESSIONS names each process's
     * session (kind 0 for SYSTEM/sessionless, CONSOLE, REMOTE); edx 0 keeps
     * the 80-byte records; an unknown flag is EINVAL. */
    id=remote_create_call(ct,&admin,&record); CHECK(id>0);
    member=remote_member(ct,1000,(uint32_t)id); mt=process_thread(member);
    security_set_grant_ops(&fake_grants); expected_uid=1000;
    struct ciuki_credential console=standard(1000); struct ciuki_security_profile console_profile=profile_for(1000);
    uint32_t cid; CHECK(!security_session_create(&console,&console_profile,&cid));
    struct ciuki_security_launch server,desk;
    CHECK(!launch_call(logon,cid,2,&server) && !launch_call(logon,cid,1,&desk));
    struct process *desktop=proc_find(desk.pid); CHECK(desktop);
    /* Kernel admission of a console-session member (its w32srv) to service
     * 7: refused while the trusted gate is up, admitted once the desktop
     * shows, refused again when the console is locked (SECURE_ENTER). */
    { struct process *w32=proc_find(server.pid); CHECK(w32 && security_credential(w32)->session_id==cid);
      struct proc_thread *wt=process_thread(w32); CHECK(wt);
      unsigned before=bridge_records;
      g_ticks+=AUDIT_LIMIT_MS; remote_poll();
      CHECK(extended_call(wt,12,0,&bridge_in,&link_out,64)==-EACCES && bridge_records==before+1 &&
            strstr(bridge_record,"the console is locked or at the logon screen"));
      session_find(cid)->console.state=CIUKI_SECURITY_CONSOLE_USER;
      struct ciuki_security_link member_link=connect_security(wt,CIUKI_SECURITY_SERVICE_DESKTOP);
      CHECK(member_link.server_role==CIUKI_SECURITY_ROLE_DESKTOP && !desktop_close(w32,member_link.endpoint_fd));
      struct ciuki_security_link remote_link=connect_security(mt,CIUKI_SECURITY_SERVICE_DESKTOP);
      CHECK(remote_link.server_role==CIUKI_SECURITY_ROLE_DESKTOP && !desktop_close(member,remote_link.endpoint_fd));
      session_find(cid)->console.state=CIUKI_SECURITY_CONSOLE_TRUSTED;
      CHECK(extended_call(wt,12,0,&bridge_in,&link_out,64)==-EACCES && extended_call(mt,12,0,&bridge_in,&link_out,64)==-EACCES);
      struct ciuki_security_remote locked; CHECK(!remote_query_call(mt,0,&locked) && locked.console_state==CIUKI_SECURITY_CONSOLE_TRUSTED);
      /* The desktop keeps its listener and server lookup while locked. */
      CHECK(security_service_server(CIUKI_SECURITY_SERVICE_DESKTOP,cid)==desktop); }
    uint32_t kind=9;
    CHECK(security_process_session(member,&kind)==(uint32_t)id && kind==CIUKI_SECURITY_SESSION_KIND_REMOTE);
    CHECK(security_process_session(desktop,&kind)==cid && kind==CIUKI_SECURITY_SESSION_KIND_CONSOLE);
    CHECK(!security_process_session(connection,&kind) && !kind);
    desktop_select(mt);
    struct ciuki_mmap_args map=map_args(2*PAGE_SIZE,PROT_READ|PROT_WRITE);
    int32_t mapped=ua_mmap(member->memory,&map); CHECK(mapped>0);
    const uint32_t bytes=CIUKI_PROC_LIST_MIN+CIUKI_PROCESS_MAX*sizeof(struct ciuki_proc_session_record);
    struct trap_frame tf={.eax=CIUKI_SYS_PROC_LIST,.ebx=(uint32_t)mapped,.ecx=bytes,.edx=CIUKI_PROC_LIST_SESSIONS};
    int n=proc_syscall(&tf); CHECK(n>0);
    unsigned seen=0;
    for (int i=0;i<n;i++) {
        struct ciuki_proc_session_record r;
        CHECK(!ua_read(member->memory,&r,(uint32_t)mapped+CIUKI_PROC_LIST_MIN+(uint32_t)i*sizeof(r),sizeof(r)));
        CHECK(r.version==CIUKI_PROC_SESSION_VERSION && r.size==sizeof(r) && !r.reserved[0] && !r.reserved[1]);
        if (r.pid==member->pid) { CHECK(r.session_id==(uint32_t)id && r.session_kind==CIUKI_SECURITY_SESSION_KIND_REMOTE); seen|=1; }
        if (r.pid==desktop->pid) { CHECK(r.session_id==cid && r.session_kind==CIUKI_SECURITY_SESSION_KIND_CONSOLE); seen|=2; }
        if (r.pid==connection->pid) { CHECK(!r.session_id && !r.session_kind); seen|=4; }
        if (r.pid==1) { CHECK(!r.session_id && !r.session_kind); seen|=8; }
    }
    CHECK(seen==15);
    tf=(struct trap_frame){.eax=CIUKI_SYS_PROC_LIST,.ebx=(uint32_t)mapped,.ecx=bytes};
    CHECK(proc_syscall(&tf)==n);
    { struct ciuki_proc_record r; CHECK(!ua_read(member->memory,&r,(uint32_t)mapped+CIUKI_PROC_LIST_MIN,sizeof(r)));
      CHECK(r.version==CIUKI_PROC_VERSION && r.size==sizeof(r)); }
    tf=(struct trap_frame){.eax=CIUKI_SYS_PROC_LIST,.ebx=(uint32_t)mapped,.ecx=bytes,.edx=4};   /* fx-b2acc: 2 is CIUKI_PROC_LIST_CREATORS */
    CHECK(proc_syscall(&tf)==-EINVAL);
    /* A short buffer holds whole session records only. */
    tf=(struct trap_frame){.eax=CIUKI_SYS_PROC_LIST,.ebx=(uint32_t)mapped,.ecx=CIUKI_PROC_LIST_MIN+2*sizeof(struct ciuki_proc_session_record)+50,.edx=CIUKI_PROC_LIST_SESSIONS};
    CHECK(proc_syscall(&tf)==2);
    retire(cid); security_set_grant_ops(0);
    stop_collect(member); remote_poll(); CHECK(!remote_find((uint32_t)id));
    stop_collect(connection); stop_collect(sshd);
    proc_set_file_ops(0);
    puts("fx-sshfix H01 remote session review: membership at spawn, ESRCH for a session ended before the spawn, no rights during the grace, STOPPING member re-interrupted at the grace and forced 5 s later as a contained leftover re-interrupted every 5 s, an ending session never refuses a logon (grace reconnect, four stuck sessions, full table reclaimed), LOGON's own end reason, audited operation-20 refusals, rate-limited audit lines, session of each process in call 70 PASS");
}
/* fx-sshfix round 2 (docs/design/ssh-admin.md 5.9): the system power
 * manager's sleep request (call 73 SYSTEM, proc/power_system.c) in every
 * console state: nobody logged on (the kernel sleeps), the requester's own
 * console session unlocked and locked, another user's session unlocked and
 * locked (its desktop claims, runs the sequence and reports), a console
 * session starting or ending (EBUSY); authority (EPERM for every process
 * outside the SSH service's administrators, rate limited), one request at a
 * time, capability, claim timeout, withdrawal, the desktop's end, the sleep
 * recorded without a report, every action in the kernel log. */
#include "../../../src/kernel/proc/power_system.c"
static unsigned psys_signals, psys_sleeps;
static uint32_t psys_caps=CIUKI_POWER_CAN_STANDBY|CIUKI_POWER_CAN_HIBERNATE, psys_slept_action;
static int32_t psys_sleep_result;
void session_event_signal(enum session_source source) { if (source==SESSION_POWER) psys_signals++; }
uint32_t power_sleep_capabilities(void) { return psys_caps; }
int32_t power_sleep_now(uint32_t action) { psys_sleeps++; psys_slept_action=action; return psys_sleep_result; }
#define PSYS_RECORD (SEC_ARGS + 0x900)
static int psys_call(struct proc_thread *t, uint32_t op, uint32_t action, uint32_t serial, int32_t result, struct ciuki_power_system *out)
{
    struct ciuki_power_system r={.version=1,.size=64,.op=op,.action=action,.serial=serial,.result=result};
    desktop_select(t);
    CHECK(!ua_write(t->process->memory,PSYS_RECORD,&r,sizeof(r)));
    int e=power_system_call(PSYS_RECORD,sizeof(r));
    if (!e && out) CHECK(!ua_read(t->process->memory,out,PSYS_RECORD,sizeof(*out)));
    return e;
}
/* fx-sshfix round 3: a REQUEST with `flags` (CIUKI_POWER_SYSTEM_FORCE: SHUTDOWN /F). */
static int psys_request_flags(struct proc_thread *t, uint32_t action, uint32_t flags, struct ciuki_power_system *out)
{
    struct ciuki_power_system r={.version=1,.size=64,.op=CIUKI_POWER_SYSTEM_REQUEST,.action=action,.flags=flags};
    desktop_select(t);
    CHECK(!ua_write(t->process->memory,PSYS_RECORD,&r,sizeof(r)));
    int e=power_system_call(PSYS_RECORD,sizeof(r));
    if (!e && out) CHECK(!ua_read(t->process->memory,out,PSYS_RECORD,sizeof(*out)));
    return e;
}
/* A console session of `uid` with its w32srv and desktop; `state` its console. */
static uint32_t psys_session(struct proc_thread *logon, uint32_t uid, uint32_t state, struct process **desktop, struct process **server)
{
    expected_uid=uid;
    struct ciuki_credential c=standard(uid); struct ciuki_security_profile p=profile_for(uid);
    uint32_t cid; CHECK(!security_session_create(&c,&p,&cid));
    struct ciuki_security_launch w,d;
    CHECK(!launch_call(logon,cid,2,&w) && !launch_call(logon,cid,1,&d));
    *desktop=proc_find(d.pid); *server=proc_find(w.pid); CHECK(*desktop && *server);
    session_find(cid)->console.state=state;
    return cid;
}
static void test_power_system(struct proc_thread *logon)
{
    struct process *sshd; (void)role_fixture(CIUKI_SECURITY_ROLE_SSHD,&sshd);
    sshd->actions[SIGCHLD].handler=SIG_IGN;
    const struct ciuki_file_ops ops={.open=security_image_open};proc_set_file_ops(&ops);
    struct ciuki_credential admin=remote_admin(1000);
    struct ciuki_security_remote record=remote_record_for("192.0.2.10");
    struct process *connection=ssh_connection(sshd); struct proc_thread *ct=process_thread(connection);
    int id=remote_create_call(ct,&admin,&record); CHECK(id>0);
    struct process *member=remote_member(ct,1000,(uint32_t)id); struct proc_thread *mt=process_thread(member);
    struct ciuki_power_system r; char expected[256]; unsigned records;
    g_ticks+=PSYS_LIMIT_MS; psys_limit.lines=0;

    /* The record: version, size, reserved, operation. */
    { struct ciuki_power_system bad={.version=2,.size=64,.op=1,.action=CIUKI_POWER_STANDBY};
      desktop_select(mt); CHECK(!ua_write(member->memory,PSYS_RECORD,&bad,64)); CHECK(power_system_call(PSYS_RECORD,64)==-EINVAL);
      bad.version=1; bad.reserved[1]=1; CHECK(!ua_write(member->memory,PSYS_RECORD,&bad,64)); CHECK(power_system_call(PSYS_RECORD,64)==-EINVAL);
      CHECK(power_system_call(PSYS_RECORD,60)==-EINVAL); }
    CHECK(psys_call(mt,9,CIUKI_POWER_STANDBY,0,0,&r)==-EINVAL);
    CHECK(psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_OFF,0,0,&r)==-EINVAL && strstr(power_record,"neither stand by nor hibernate"));

    /* Authority: only the SSH service's administrators (LOGON, a console
     * desktop, the console's w32srv refused), every refusal audited. */
    records=power_records;
    CHECK(psys_call(logon,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r)==-EPERM && power_records==records+1);
    snprintf(expected,sizeof(expected),"[power] system request refused: op=1 uid=0 pid=%u error=%d: not an administrator of the SSH service",
             logon->process->pid,-EPERM);
    CHECK(!strcmp(power_record,expected) && !psys_sleeps);

    /* 1. Nobody logged on: the kernel sleeps itself and the call returns after the resume. */
    records=power_records;
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r));
    CHECK(r.route==CIUKI_POWER_SYSTEM_DIRECT && r.state==CIUKI_POWER_SYSTEM_ENDED && !r.result && r.serial && !r.console_session &&
          r.console_uid==CIUKI_UID_INVALID && !r.console_state && r.requester_uid==1000 && r.requester_pid==member->pid);
    CHECK(psys_sleeps==1 && psys_slept_action==CIUKI_POWER_STANDBY && power_records==records+2 && !psys_signals);
    snprintf(expected,sizeof(expected),"[power] system standby request %u result=0",r.serial);
    CHECK(!strcmp(power_record,expected));
    uint32_t serial=r.serial;
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_STATUS,0,serial,0,&r) && r.state==CIUKI_POWER_SYSTEM_ENDED && !r.result && r.serial==serial);
    CHECK(psys_call(mt,CIUKI_POWER_SYSTEM_STATUS,0,serial+7,0,&r)==-ENOENT);
    psys_sleep_result=-EIO;
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_HIBERNATE,0,0,&r) && r.route==CIUKI_POWER_SYSTEM_DIRECT &&
          r.result==-EIO && psys_slept_action==CIUKI_POWER_HIBERNATE && r.serial==serial+1);
    psys_sleep_result=0;
    /* Capability: QUERY's bit, before any state changes. */
    psys_caps=CIUKI_POWER_CAN_STANDBY;
    CHECK(psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_HIBERNATE,0,0,&r)==-ENOTSUP && strstr(power_record,"hibernation is not supported"));
    psys_caps=0; CHECK(psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r)==-ENOTSUP);
    psys_caps=CIUKI_POWER_CAN_STANDBY|CIUKI_POWER_CAN_HIBERNATE; CHECK(psys_sleeps==2);

    /* 2. The requester's own console session, locked (or at the logon,
     * unlock or Ctrl+Alt+Del screen): posted to its desktop. */
    security_set_grant_ops(&fake_grants);
    struct process *desktop,*server;
    uint32_t cid=psys_session(logon,1000,CIUKI_SECURITY_CONSOLE_TRUSTED,&desktop,&server);
    struct proc_thread *dt=process_thread(desktop), *wt=process_thread(server);
    CHECK(security_device_desktop(desktop) && !security_device_desktop(server));
    unsigned signals=psys_signals; records=power_records;
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r));
    CHECK(r.route==CIUKI_POWER_SYSTEM_DESKTOP && r.state==CIUKI_POWER_SYSTEM_POSTED && r.console_session==cid && r.console_uid==1000 &&
          r.console_state==CIUKI_SECURITY_CONSOLE_TRUSTED && psys_signals==signals+1 && psys_sleeps==2 && power_records==records+1);
    serial=r.serial;
    snprintf(expected,sizeof(expected),"[power] system standby request %u by uid=1000 pid=%u: console session=%u uid=1000 locked, asked the console desktop pid=%u",
             serial,member->pid,cid,desktop->pid);
    CHECK(!strcmp(power_record,expected));
    /* One request at a time. */
    CHECK(psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_HIBERNATE,0,0,&r)==-EBUSY && strstr(power_record,"another system power request is running"));
    /* Only the console session's desktop claims it. */
    CHECK(psys_call(mt,CIUKI_POWER_SYSTEM_CLAIM,0,0,0,&r)==-EPERM && strstr(power_record,"not the console session's desktop"));
    CHECK(psys_call(wt,CIUKI_POWER_SYSTEM_CLAIM,0,0,0,&r)==-EPERM);
    CHECK(psys_call(dt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r)==-EPERM);   /* the desktop is not a requester */
    records=power_records;
    CHECK(!psys_call(dt,CIUKI_POWER_SYSTEM_CLAIM,0,0,0,&r) && r.state==CIUKI_POWER_SYSTEM_RUNNING && r.serial==serial &&
          r.action==CIUKI_POWER_STANDBY && r.requester_uid==1000 && power_records==records+1);
    snprintf(expected,sizeof(expected),"[power] system standby request %u taken by the console desktop pid=%u",serial,desktop->pid);
    CHECK(!strcmp(power_record,expected));
    CHECK(psys_call(dt,CIUKI_POWER_SYSTEM_CLAIM,0,0,0,&r)==-ENOENT);
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_STATUS,0,serial,0,&r) && r.state==CIUKI_POWER_SYSTEM_RUNNING);
    CHECK(psys_call(mt,CIUKI_POWER_SYSTEM_CANCEL,0,serial,0,&r)==-EBUSY);   /* the desktop runs it */
    CHECK(psys_call(mt,CIUKI_POWER_SYSTEM_DONE,0,serial,0,&r)==-EPERM);
    CHECK(psys_call(dt,CIUKI_POWER_SYSTEM_DONE,0,serial+1,0,&r)==-ENOENT && psys_call(dt,CIUKI_POWER_SYSTEM_DONE,0,serial,5,&r)==-EINVAL);
    /* The desktop's own call 73 STANDBY is recorded, then its report ends it. */
    records=power_records;
    power_system_slept(server,CIUKI_POWER_STANDBY,0); CHECK(power_records==records);
    power_system_slept(desktop,CIUKI_POWER_STANDBY,0); CHECK(power_records==records+1 && strstr(power_record,"called standby result=0"));
    CHECK(!psys_call(dt,CIUKI_POWER_SYSTEM_DONE,0,serial,0,&r) && r.state==CIUKI_POWER_SYSTEM_ENDED && !r.result);
    snprintf(expected,sizeof(expected),"[power] system standby request %u result=0: reported by the console desktop",serial);
    CHECK(!strcmp(power_record,expected));
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_STATUS,0,serial,0,&r) && r.state==CIUKI_POWER_SYSTEM_ENDED && !r.result);
    CHECK(psys_call(dt,CIUKI_POWER_SYSTEM_DONE,0,serial,0,&r)==-ENOENT);

    /* fx-sshfix round 3: /F. FORCE travels with the request to the desktop's
     * claim and to STATUS, and is in the log; any other bit is refused; a
     * request without it claims flags 0. */
    CHECK(psys_request_flags(mt,CIUKI_POWER_STANDBY,2,&r)==-EINVAL && strstr(power_record,"unknown request flags"));
    CHECK(psys_request_flags(mt,CIUKI_POWER_STANDBY,CIUKI_POWER_SYSTEM_FORCE|4,&r)==-EINVAL);
    records=power_records;
    CHECK(!psys_request_flags(mt,CIUKI_POWER_HIBERNATE,CIUKI_POWER_SYSTEM_FORCE,&r) && r.state==CIUKI_POWER_SYSTEM_POSTED &&
          r.flags==CIUKI_POWER_SYSTEM_FORCE && power_records==records+1);
    serial=r.serial;
    snprintf(expected,sizeof(expected),"[power] system hibernate request %u by uid=1000 pid=%u: console session=%u uid=1000 locked, "
             "asked the console desktop pid=%u (forced: programs are not asked)",serial,member->pid,cid,desktop->pid);
    CHECK(!strcmp(power_record,expected));
    CHECK(!psys_call(dt,CIUKI_POWER_SYSTEM_CLAIM,0,0,0,&r) && r.serial==serial && r.action==CIUKI_POWER_HIBERNATE &&
          r.flags==CIUKI_POWER_SYSTEM_FORCE);
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_STATUS,0,serial,0,&r) && r.flags==CIUKI_POWER_SYSTEM_FORCE && r.state==CIUKI_POWER_SYSTEM_RUNNING);
    CHECK(!psys_call(dt,CIUKI_POWER_SYSTEM_DONE,0,serial,0,&r) && r.state==CIUKI_POWER_SYSTEM_ENDED && !r.result);
    CHECK(!psys_request_flags(mt,CIUKI_POWER_STANDBY,0,&r) && !r.flags); serial=r.serial;
    CHECK(!psys_call(dt,CIUKI_POWER_SYSTEM_CLAIM,0,0,0,&r) && r.serial==serial && !r.flags);
    CHECK(!psys_call(dt,CIUKI_POWER_SYSTEM_DONE,0,serial,0,&r) && r.state==CIUKI_POWER_SYSTEM_ENDED);
    CHECK(!strstr(power_record,"forced"));

    /* 3. The same session unlocked: Hibernate; a program refused. */
    session_find(cid)->console.state=CIUKI_SECURITY_CONSOLE_USER;
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_HIBERNATE,0,0,&r) && r.console_state==CIUKI_SECURITY_CONSOLE_USER &&
          r.state==CIUKI_POWER_SYSTEM_POSTED && strstr(power_record,"uid=1000 unlocked, asked the console desktop"));
    serial=r.serial;
    CHECK(!psys_call(dt,CIUKI_POWER_SYSTEM_CLAIM,0,0,0,&r) && r.action==CIUKI_POWER_HIBERNATE);
    CHECK(!psys_call(dt,CIUKI_POWER_SYSTEM_DONE,0,serial,-ECANCELED,&r) && r.result==-ECANCELED);
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_STATUS,0,serial,0,&r) && r.result==-ECANCELED);
    /* Not claimed within CLAIM_MS: ETIMEDOUT at the requester's next look. */
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r)); serial=r.serial;
    g_ticks+=CIUKI_POWER_SYSTEM_CLAIM_MS-1;
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_STATUS,0,serial,0,&r) && r.state==CIUKI_POWER_SYSTEM_POSTED);
    g_ticks+=1;
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_STATUS,0,serial,0,&r) && r.state==CIUKI_POWER_SYSTEM_ENDED && r.result==-ETIMEDOUT &&
          strstr(power_record,"did not take the request"));
    CHECK(psys_call(dt,CIUKI_POWER_SYSTEM_CLAIM,0,0,0,&r)==-ENOENT);
    /* Withdrawn before the claim (Ctrl+C). */
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r)); serial=r.serial;
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_CANCEL,0,serial,0,&r) && r.state==CIUKI_POWER_SYSTEM_ENDED && r.result==-ECANCELED &&
          strstr(power_record,"cancelled by the requester"));
    CHECK(psys_call(dt,CIUKI_POWER_SYSTEM_CLAIM,0,0,0,&r)==-ENOENT);
    CHECK(psys_call(mt,CIUKI_POWER_SYSTEM_CANCEL,0,serial,0,&r)==-EALREADY);   /* ended: STATUS tells how */
    /* Claimed, slept, never reported: the sleep's result after 30 s awake;
     * claimed and neither slept nor reported: ETIMEDOUT after 120 s. */
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r)); serial=r.serial;
    CHECK(!psys_call(dt,CIUKI_POWER_SYSTEM_CLAIM,0,0,0,&r));
    power_system_slept(desktop,CIUKI_POWER_STANDBY,-EIO);
    g_ticks+=PSYS_SLEPT_MS-1; CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_STATUS,0,serial,0,&r) && r.state==CIUKI_POWER_SYSTEM_RUNNING);
    g_ticks+=1; CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_STATUS,0,serial,0,&r) && r.state==CIUKI_POWER_SYSTEM_ENDED && r.result==-EIO);
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r)); serial=r.serial;
    CHECK(!psys_call(dt,CIUKI_POWER_SYSTEM_CLAIM,0,0,0,&r));
    g_ticks+=PSYS_RUNNING_MS; CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_STATUS,0,serial,0,&r) && r.result==-ETIMEDOUT &&
                                   strstr(power_record,"did not finish its sequence"));
    /* Another administrator's REMOTE session cannot read or withdraw it. */
    struct process *other_connection=ssh_connection(sshd); struct proc_thread *oct=process_thread(other_connection);
    struct ciuki_credential other_admin=remote_admin(1010);
    int other=remote_create_call(oct,&other_admin,&record); CHECK(other>0);
    struct process *other_member=remote_member(oct,1010,(uint32_t)other); struct proc_thread *omt=process_thread(other_member);
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r)); serial=r.serial;
    CHECK(psys_call(omt,CIUKI_POWER_SYSTEM_STATUS,0,serial,0,&r)==-EPERM && strstr(power_record,"not the requester"));
    CHECK(psys_call(omt,CIUKI_POWER_SYSTEM_CANCEL,0,serial,0,&r)==-EPERM);
    /* The desktop ends before it takes the request: EPIPE. */
    g_current=&controller; proc_stop(desktop,0,0);
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_STATUS,0,serial,0,&r) && r.state==CIUKI_POWER_SYSTEM_ENDED && r.result==-EPIPE);
    /* 4. The console session ending (CLOSING): EBUSY until it is gone. */
    CHECK(session_find(cid)->state==CIUKI_SECURITY_SESSION_CLOSING);
    CHECK(psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r)==-EBUSY && strstr(power_record,"starting or ending"));
    retire(cid); proc_collect();

    /* 5. Another user's console session (uid 1001), unlocked and locked:
     * its desktop claims and reports; the requester stays uid 1000. */
    for (unsigned locked=0;locked<2;locked++) {
        cid=psys_session(logon,1001,locked ? CIUKI_SECURITY_CONSOLE_TRUSTED : CIUKI_SECURITY_CONSOLE_USER,&desktop,&server);
        dt=process_thread(desktop);
        CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r) && r.state==CIUKI_POWER_SYSTEM_POSTED &&
              r.console_session==cid && r.console_uid==1001 && r.console_state==(locked ? CIUKI_SECURITY_CONSOLE_TRUSTED : CIUKI_SECURITY_CONSOLE_USER));
        snprintf(expected,sizeof(expected),"console session=%u uid=1001 %s, asked the console desktop pid=%u",cid,locked ? "locked" : "unlocked",desktop->pid);
        CHECK(strstr(power_record,expected));
        serial=r.serial;
        CHECK(!psys_call(dt,CIUKI_POWER_SYSTEM_CLAIM,0,0,0,&r) && r.requester_uid==1000 && r.serial==serial);
        power_system_slept(desktop,CIUKI_POWER_STANDBY,0);
        CHECK(!psys_call(dt,CIUKI_POWER_SYSTEM_DONE,0,serial,0,&r));
        CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_STATUS,0,serial,0,&r) && r.state==CIUKI_POWER_SYSTEM_ENDED && !r.result);
        retire(cid); proc_collect();
    }
    CHECK(psys_sleeps==2);   /* the desktops slept, never the kernel's own path */
    /* 6. A console session starting (LOGON has not launched its desktop): EBUSY. */
    { expected_uid=1000; struct ciuki_credential c=standard(1000); struct ciuki_security_profile p=profile_for(1000);
      CHECK(!security_session_create(&c,&p,&cid));
      CHECK(psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r)==-EBUSY && strstr(power_record,"starting or ending"));
      retire(cid); }
    /* Nobody again: the kernel's own path. */
    CHECK(!psys_call(mt,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r) && r.route==CIUKI_POWER_SYSTEM_DIRECT && psys_sleeps==3);

    /* Refusals anyone can cause are rate limited: 10 per 5 s, then one line. */
    g_ticks+=PSYS_LIMIT_MS; CHECK(psys_call(logon,CIUKI_POWER_SYSTEM_STATUS,0,1,0,&r)==-EPERM);
    records=power_records;
    for (unsigned i=0;i<15;i++) CHECK(psys_call(logon,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r)==-EPERM);
    CHECK(power_records==records+PSYS_LIMIT_BURST-1);
    g_ticks+=PSYS_LIMIT_MS; CHECK(psys_call(logon,CIUKI_POWER_SYSTEM_REQUEST,CIUKI_POWER_STANDBY,0,0,&r)==-EPERM);
    CHECK(power_records==records+PSYS_LIMIT_BURST+1 && strstr(power_record,"not an administrator of the SSH service"));

    security_set_grant_ops(0);
    stop_collect(other_member); stop_collect(member); remote_poll(); CHECK(!remote_find((uint32_t)id) && !remote_find((uint32_t)other));
    stop_collect(other_connection); stop_collect(connection); stop_collect(sshd);
    proc_set_file_ops(0);
    puts("fx-sshfix round 3 H01 system power request /F: CIUKI_POWER_SYSTEM_FORCE carried to CLAIM and STATUS and logged, other flag bits EINVAL PASS");
    puts("fx-sshfix round 2 H01 system power request: nobody logged on (the kernel sleeps), own session locked and unlocked, another user's session unlocked and locked (the console desktop claims, sleeps, reports), session starting or ending EBUSY, authority, one at a time, capability, claim timeout, withdrawal, desktop end, unreported sleep, audit and rate limit PASS");
}
static void test_critical_role_exit(struct proc_thread *logon)
{
    security_set_grant_ops(&fake_grants);expected_uid=1460;
    struct ciuki_credential c=standard(expected_uid);struct ciuki_security_profile profile=profile_for(c.uid);
    for (unsigned purpose=1;purpose<=2;purpose++) for (unsigned fault=0;fault<2;fault++) {
        uint32_t id;CHECK(!security_session_create(&c,&profile,&id));
        struct ciuki_security_launch desk,server;
        CHECK(!launch_call(logon,id,2,&server) && !launch_call(logon,id,1,&desk));
        struct process *victim=proc_find(purpose==1 ? desk.pid : server.pid);CHECK(victim);
        int raw=fault ? EXIT_FAULT_BASE+14 : 1;
        uint32_t signal=fault ? SIGSEGV : 0;
        int status=fault ? SIGSEGV : 256;
        unsigned baseline=critical_role_records;
        proc_stop(victim,raw,signal);
        CHECK(critical_role_records==baseline+1 && session_find(id)->state==CIUKI_SECURITY_SESSION_CLOSING);
        char expected[256];
        snprintf(expected,sizeof(expected),"[security] critical-role role=%s pid=%u session=%u status=%d raw=%d signal=%u action=close-session",
                 purpose==1 ? "desktop" : "w32srv",victim->pid,id,status,raw,signal);
        CHECK(!strcmp(critical_role_record,expected));
        proc_stop(victim,99,0);CHECK(critical_role_records==baseline+1 && victim->status==status);
        retire(id);CHECK(critical_role_records==baseline+1);
    }
    puts("PASS q3logoff security: desktop/w32srv exit and signal status recorded once before paired session drain");
}

/* fx-pointprint continuation 17: CIUKI_SECURITY_SERVICE_PRINT (8), the PRINT role and operation 25, the consent record. */

static int consent_call(struct proc_thread *t, const struct ciuki_security_print_consent *in, struct ciuki_security_print_consent *out)
{ return extended_call(t,CIUKI_SECURITY_PRINT_CONSENT,0,in,out,sizeof(*in)); }
static struct ciuki_security_print_consent consent_record(uint32_t action,const char *target,uint8_t digest,uint64_t ticket,int32_t fd)
{
    struct ciuki_security_print_consent r;memset(&r,0,sizeof(r));
    r.version=CIUKI_SECURITY_PRINT_CONSENT_VERSION;r.size=sizeof(r);r.action=action;
    r.ticket_lo=(uint32_t)ticket;r.ticket_hi=(uint32_t)(ticket>>32);r.endpoint_fd=fd;
    memset(r.manifest,digest,32);snprintf(r.target,sizeof(r.target),"%s",target);return r;
}
static void test_print_consent(struct proc_thread *logon)
{
    security_set_grant_ops(&fake_grants);
    struct process *broker;struct proc_thread *bt=role_fixture(CIUKI_SECURITY_ROLE_PRINT,&broker);
    CHECK(!strcmp(security_role_image(CIUKI_SECURITY_ROLE_PRINT),"/System/Services/printbroker"));
    struct ciuki_credential c1=standard(1601),c2=standard(1602),cg=standard(CIUKI_UID_GUEST);
    cg.primary_gid=546;cg.groups[0]=546;
    struct ciuki_security_profile p1=profile_for(1601),p2=profile_for(1602),pg=profile_for(CIUKI_UID_GUEST);
    struct ciuki_security_print_consent r,got,bad;
    struct ciuki_security_link in={.version=1,.size=64,.service=CIUKI_SECURITY_SERVICE_PRINT},listener,out;
    /* The service: only the PRINT role listens; sessionless SYSTEM does not connect. */
    CHECK(extended_call(logon,15,0,&in,&listener,64)==-EPERM);
    CHECK(!extended_call(bt,15,0,&in,&listener,64) && listener.server_role==CIUKI_SECURITY_ROLE_PRINT);
    CHECK(extended_call(logon,12,0,&in,&out,64)==-EACCES);
    /* A Guest session cannot grant. */
    uint32_t sg;CHECK(!security_session_create(&cg,&pg,&sg));
    struct process *ug;struct proc_thread *tg=session_process(logon->process,sg,&ug);
    r=consent_record(CIUKI_PRINT_CONSENT_GRANT,"\\\\SERVER\\Laser",7,0,0);
    CHECK(consent_call(tg,&r,&got)==-EACCES);
    stop_collect(ug);retire(sg);
    /* A Standard user. */
    uint32_t s1;CHECK(!security_session_create(&c1,&p1,&s1));
    struct process *u1;struct proc_thread *t1=session_process(logon->process,s1,&u1);
    struct ciuki_security_link cl1=connect_security(t1,8),sv1=accept_security(bt,8);
    CHECK(sv1.peer_pid==u1->pid && sv1.server_role==CIUKI_SECURITY_ROLE_PRINT);
    CHECK(!consent_call(t1,&r,&got));
    uint64_t ticket=(uint64_t)got.ticket_lo|(uint64_t)got.ticket_hi<<32;CHECK(ticket);
    CHECK(consent_call(bt,&r,&got)==-EACCES && consent_call(logon,&r,&got)==-EACCES);
    /* Record validation. */
    bad=r;bad.version=2;CHECK(consent_call(t1,&bad,&got)==-EOPNOTSUPP);
    bad=r;bad.size=64;CHECK(consent_call(t1,&bad,&got)==-EINVAL);
    bad=r;bad.profile_bytes=1;CHECK(consent_call(t1,&bad,&got)==-EINVAL);bad=r;bad.profile[5]=1;CHECK(consent_call(t1,&bad,&got)==-EINVAL);
    bad=r;bad.flags=1;CHECK(consent_call(t1,&bad,&got)==-EINVAL);
    bad=r;bad.endpoint_fd=3;CHECK(consent_call(t1,&bad,&got)==-EINVAL);
    bad=r;bad.ticket_lo=5;CHECK(consent_call(t1,&bad,&got)==-EINVAL);
    bad=r;bad.action=9;CHECK(consent_call(t1,&bad,&got)==-EINVAL);
    bad=r;memset(bad.target,'x',sizeof(bad.target));CHECK(consent_call(t1,&bad,&got)==-EINVAL);
    bad=r;snprintf(bad.target,sizeof(bad.target),"\\\\SERVER\\");CHECK(consent_call(t1,&bad,&got)==-EINVAL);
    bad=r;snprintf(bad.target,sizeof(bad.target),"SERVER\\Laser");CHECK(consent_call(t1,&bad,&got)==-EINVAL);
    bad=r;snprintf(bad.target,sizeof(bad.target),"\\\\SERVER\\Laser\\x");CHECK(consent_call(t1,&bad,&got)==-EINVAL);
    bad=r;bad.target[20]=1;CHECK(consent_call(t1,&bad,&got)==-EINVAL);
    /* CHECK: the PRINT role only, for the peer of the named link, this target and this digest. */
    r=consent_record(CIUKI_PRINT_CONSENT_CHECK,"\\\\SERVER\\Laser",7,ticket,sv1.endpoint_fd);
    CHECK(consent_call(logon,&r,&got)==-EPERM && consent_call(t1,&r,&got)==-EPERM);
    CHECK(!consent_call(bt,&r,&got));
    CHECK(got.profile_bytes==strlen(p1.path)+1 && !strcmp(got.profile,p1.path));   /* the kernel names the peer's profile */
    r.manifest[3]^=1;CHECK(consent_call(bt,&r,&got)==-EACCES);r.manifest[3]^=1;
    snprintf(r.target,sizeof(r.target),"\\\\SERVER\\Other");CHECK(consent_call(bt,&r,&got)==-EACCES);
    snprintf(r.target,sizeof(r.target),"\\\\SERVER\\Laser");
    r.endpoint_fd=77;CHECK(consent_call(bt,&r,&got)<0);r.endpoint_fd=listener.endpoint_fd;CHECK(consent_call(bt,&r,&got)<0);
    r.endpoint_fd=sv1.endpoint_fd;
    r.ticket_lo+=1;CHECK(consent_call(bt,&r,&got)==-ENOENT);r.ticket_lo-=1;
    r.flags=2;CHECK(consent_call(bt,&r,&got)==-EINVAL);r.flags=0;
    /* REVOKE: only the grantor. */
    struct ciuki_security_print_consent rv=consent_record(CIUKI_PRINT_CONSENT_REVOKE,"\\\\SERVER\\Laser",7,ticket,0);
    CHECK(consent_call(bt,&rv,&got)==-EACCES);
    CHECK(!consent_call(t1,&rv,&got) && consent_call(t1,&rv,&got)==-ENOENT && consent_call(bt,&r,&got)==-ENOENT);
    /* A single use, and a new GRANT of the same target replaces the record. */
    r=consent_record(CIUKI_PRINT_CONSENT_GRANT,"\\\\SERVER\\Laser",7,0,0);
    CHECK(!consent_call(t1,&r,&got));uint64_t first=(uint64_t)got.ticket_lo|(uint64_t)got.ticket_hi<<32;
    CHECK(!consent_call(t1,&r,&got));uint64_t second=(uint64_t)got.ticket_lo|(uint64_t)got.ticket_hi<<32;
    CHECK(second>first);
    struct ciuki_security_print_consent ck=consent_record(CIUKI_PRINT_CONSENT_CHECK,"\\\\SERVER\\Laser",7,first,sv1.endpoint_fd);
    CHECK(consent_call(bt,&ck,&got)==-ENOENT);
    ck.ticket_lo=(uint32_t)second;ck.ticket_hi=(uint32_t)(second>>32);ck.flags=CIUKI_PRINT_CONSENT_CONSUME;
    CHECK(!consent_call(bt,&ck,&got) && consent_call(bt,&ck,&got)==-ENOENT);
    /* Expiry. */
    r=consent_record(CIUKI_PRINT_CONSENT_GRANT,"\\\\SERVER\\Laser",9,0,0);CHECK(!consent_call(t1,&r,&got));
    ticket=(uint64_t)got.ticket_lo|(uint64_t)got.ticket_hi<<32;
    ck=consent_record(CIUKI_PRINT_CONSENT_CHECK,"\\\\SERVER\\Laser",9,ticket,sv1.endpoint_fd);
    uint64_t saved=g_ticks;g_ticks+=CIUKI_PRINT_CONSENT_TTL_MS-1;CHECK(!consent_call(bt,&ck,&got));
    g_ticks+=1;CHECK(consent_call(bt,&ck,&got)==-ESTALE && consent_call(bt,&ck,&got)==-ENOENT);g_ticks=saved;
    /* The table is bounded; expired records are reclaimed before a live one blocks a new grant. */
    for (unsigned i=0;i<CIUKI_PRINT_CONSENT_MAX;i++) {
        char name[32];snprintf(name,sizeof(name),"\\\\SERVER\\Q%u",i);
        r=consent_record(CIUKI_PRINT_CONSENT_GRANT,name,1,0,0);CHECK(!consent_call(t1,&r,&got));
    }
    r=consent_record(CIUKI_PRINT_CONSENT_GRANT,"\\\\SERVER\\Full",1,0,0);CHECK(consent_call(t1,&r,&got)==-EAGAIN);
    g_ticks+=CIUKI_PRINT_CONSENT_TTL_MS;CHECK(!consent_call(t1,&r,&got));g_ticks=saved;
    ticket=(uint64_t)got.ticket_lo|(uint64_t)got.ticket_hi<<32;
    /* The session ends: its records are dead, another session cannot use them (another user or the same one again). */
    CHECK(!desktop_close(u1,cl1.endpoint_fd) && !desktop_close(broker,sv1.endpoint_fd));
    stop_collect(u1);retire(s1);
    for (unsigned who=0;who<2;who++) {
        uint32_t s3;struct process *u3;
        CHECK(!security_session_create(who ? &c2 : &c1,who ? &p2 : &p1,&s3) && s3!=s1);
        struct proc_thread *t3=session_process(logon->process,s3,&u3);
        struct ciuki_security_link cl3=connect_security(t3,8),sv3=accept_security(bt,8);
        ck=consent_record(CIUKI_PRINT_CONSENT_CHECK,"\\\\SERVER\\Full",1,ticket,sv3.endpoint_fd);
        CHECK(consent_call(bt,&ck,&got)==-EACCES);
        r=consent_record(CIUKI_PRINT_CONSENT_REVOKE,"\\\\SERVER\\Full",1,ticket,0);CHECK(consent_call(t3,&r,&got)==-EACCES);
        CHECK(!desktop_close(u3,cl3.endpoint_fd) && !desktop_close(broker,sv3.endpoint_fd));
        stop_collect(u3);retire(s3);
    }
    CHECK(!desktop_close(broker,listener.endpoint_fd));
    stop_collect(broker);
    security_set_grant_ops(0);
    puts("fx-pointprint c17 H01: PRINT role and service 8 (listen only the role, connect any live session), consent GRANT (Standard/Admin only, never SYSTEM or Guest), CHECK (PRINT role, peer subject, target, digest, single use, ticket, expiry, bounded table), REVOKE (grantor only), session end, record validation PASS");
}
int main(void)
{
    setvbuf(stdout,0,_IONBF,0);
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);controller.state=T_RUNNING;
    proc_init();g_current=&controller;
    struct process *system_process;
    CHECK(!proc_prepare(proc_supervisor(),&system_process));
    CHECK(!security_role_prepare(proc_supervisor(),system_process,1,security_role_image(1)));
    struct ciuki_file sf=fixture_file(); struct proc_strings *ss=proc_strings_new();
    CHECK(ss && !proc_strings_add(ss,"test",5,false));
    CHECK(!prepare_image(system_process,&sf,ss,0)); proc_strings_free(ss);
    proc_publish(system_process,0);
    struct proc_thread *system=0;
    for (unsigned i=0;i<CIUKI_THREAD_MAX;i++) if (proc_thread_slot(i) && proc_thread_slot(i)->process==system_process) system=proc_thread_slot(i);
    CHECK(system);
    system_process->actions[SIGCHLD].handler=SIG_IGN;
    test_security_records(system);test_security_templates(system);test_security_inheritance(system);
    test_security_channels(system);test_security_failure(system);test_security_handoff(system);
    test_security_inherited_close(system);
    test_security_spawn(system);test_security_remote_spawn(system);test_security_remote_session(system);test_security_remote_sshfix(system);test_power_system(system);test_security_retention(system);
    test_security_boot_service(system);
    test_amendment_environment(system); test_amendment_launch(system); test_amendment_service(system);
    test_amendment_restart_matrix(&system); system_process=system->process;
    test_critical_role_exit(system);
    test_print_consent(system);
    stop_collect(system_process);
    CHECK(!pages_used && !g_user_mappings && heap_blocks==1 && owner_calls);
    CHECK(!desktop_objects.channels && !desktop_objects.descriptions && !desktop_objects.messages);
    /* The fixture's PID 1 task is normally process-lifetime reachable. */
    kfree(supervisor_task);supervisor_task=0;CHECK(!heap_blocks);
    free(ram);ram=0;
    printf("H01 credentials: PASS checks=%u; zero pages/heap/fds/subjects/channels\n",checks);
    return 0;
}
