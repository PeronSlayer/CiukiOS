/* Path-delegated native servers and private channel endpoints per client.
 * f0-45 remains the only source of scheduling policy and input boosts.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/w32_objects.h>
#include <ciuki/desktop.h>
#include <ciuki/supervisor.h>
#include <ciuki/display.h>
#include <ciuki/security.h>
#include <ciuki/signal.h>
/* Private launch permission, not a registrable server role. Never inherited. */
enum { NATIVE_CONTROL_REGISTRY = 3, NATIVE_FILES_REGISTRY = 4 };
static bool registry_desktop(struct process *p)
{
    if (!p || p->state!=PROC_LIVE || p->personality!=PROC_NATIVE ||
        !security_process_live(p) || !p->w32 || p->w32->service!=W32_SERVICE_DESKTOP) return false;
    /* Session IPC is available before logon activates the display grant.
     * The fixed-launch role, not PID 1's pre-LOGON desktop, is authority. */
    if (security_roles_active()) {
        const struct ciuki_credential *c=security_credential(p);
        return c && security_role(p)==CIUKI_SECURITY_ROLE_DESKTOP &&
            security_session_desktop(c->session_id)==p;
    }
    return p->pid==supervisor_desktop_pid() && grants_display_owner(p);
}
/* Files also starts from a session console. Its fixed executable receives
 * client permission, never a server role; recheck the live session on use. */
static bool registry_files_session(struct process *p)
{
    const struct ciuki_credential *c=security_credential(p);
    if (!c || !security_process_live(p)) return false;
    struct process *desktop=security_roles_active() ? security_session_desktop(c->session_id) :
        proc_find(supervisor_desktop_pid());
    return registry_desktop(desktop) && security_same(p,desktop);
}
struct service_link {
    struct service_link *next;
    struct process *client, *server;
    uint32_t service;
    int32_t client_fd, server_fd;
    struct w32_object *charge;
    struct proc_object *client_end, *server_end;
    bool accepted;
};
static struct service_link *links;
static uint32_t service_pid[2];
/* fx-w32wake (docs/design/win32-personality-contract.md, amendment
 * fx-w32wake). A registered server's W32_SVC_WAIT sleeps on its own queue
 * and becomes runnable only when service_work_ready holds for it: a request
 * or a hang-up on one of its accepted links, a pending link, a client's
 * cleanup. Before, it slept on w32_changed, which every channel send and
 * close in the system and every Win32 object, message and timer change woke
 * unconditionally: T23 boot 086 shows w32srv's 5 s wait with 0.5-2.5 s not
 * blocked while a program and the desktop exchanged messages.
 * The ends of a link are watched in the channel (channel_w32_watch): the
 * server end by the server's service wait, the client end of a desktop link
 * by that client's USER waits and queue status page (w32_service_ready,
 * w32_status_desktop). The watch is set while the link retains both ends
 * and cleared before they are released. */
enum { LINK_WATCH_SERVER = 1, LINK_WATCH_CLIENT = 2 };
static struct kwait service_waits;
void w32_service_wake(void)
{
    kwait_wake_ready(&service_waits);
}
void w32_endpoint_changed(void *watch, unsigned kind)
{
    struct service_link *l = watch;
    if (kind == LINK_WATCH_SERVER) w32_service_wake();
    else if (kind == LINK_WATCH_CLIENT) w32_wait_endpoint(l->client);
}
static struct process *reconnect_desktop(struct process *client)
{
    const struct ciuki_credential *c=security_credential(client);
    if (!c || !security_process_live(client)) return NULL;
    struct process *server=security_session_desktop(c->session_id);
    if (!server && !security_roles_active()) server=proc_find(supervisor_desktop_pid());
    return registry_desktop(server) && server->w32->desktop_ready && security_same(client,server) ? server : NULL;
}
static bool reconnect_ready(void *opaque)
{
    struct proc_thread *t=opaque;
    return t->process->state!=PROC_LIVE || !security_process_live(t->process) ||
        t->stopped || proc_signal_caught(t) || reconnect_desktop(t->process);
}
static void desktop_registered(struct process *server)
{
    server->w32->desktop_ready=true;
    for (unsigned i=0;i<CIUKI_THREAD_MAX;i++) {
        struct proc_thread *t=proc_thread_slot(i);
        if (t && t->w32 && !t->w32->ending && !t->stopped && t->process->state==PROC_LIVE && t->process->personality==PROC_WIN32 &&
            security_process_live(t->process) && security_same(t->process,server)) t->w32->shell_pending=true;
    }
    w32_status_threads();   /* fx-q3msg */
    w32_changed_wake();
}
/* A coalesced episode per UI thread, independent of session/end-session RPCs.
 * All interactive sessions see machine-wide font changes. */
void w32_fonts_changed(void)
{
    uint32_t flags=irq_save();
    for(unsigned i=0;i<CIUKI_THREAD_MAX;i++) {
        struct proc_thread *t=proc_thread_slot(i);
        if(t && t->w32 && !t->w32->ending && t->process->state==PROC_LIVE &&
           t->process->personality==PROC_WIN32 && security_process_live(t->process))t->w32->font_pending=true;
    }
    w32_status_threads();   /* fx-q3msg */
    w32_changed_wake(); irq_restore(flags);
}
#pragma weak secure_service_notify /* sec-k07: w32srv accept notification */
bool w32_service_desktop_client(struct process *desktop, uint32_t pid)
{
    if (!desktop || desktop->personality!=PROC_NATIVE ||
        desktop->state!=PROC_LIVE || !security_process_live(desktop) || !desktop->w32 ||
        desktop->w32->service!=W32_SERVICE_DESKTOP ||
        (security_roles_active() ? !registry_desktop(desktop) :
            desktop->pid!=supervisor_desktop_pid() || service_pid[0]!=desktop->pid)) return false;
    for (struct service_link *l=links;l;l=l->next)
        if (l->server==desktop && l->client->pid==pid && l->accepted &&
            l->client->state==PROC_LIVE && security_same(desktop,l->client) &&
            security_process_live(l->client) && l->service==W32_SERVICE_DESKTOP &&
            desktop->fds && l->client->fds &&
            desktop->fds[l->server_fd].object==l->server_end &&
            l->client->fds[l->client_fd].object==l->client_end) return true;
    return false;
}
void w32_service_delegate(struct process *parent, struct process *child, const char *path)
{
    if (child->personality != PROC_NATIVE)
        return;
    uint32_t role = 0;
    if (security_role(child)==CIUKI_SECURITY_ROLE_DESKTOP) role=W32_SERVICE_DESKTOP;
    else if (security_role(child)==CIUKI_SECURITY_ROLE_W32SRV) role=W32_SERVICE_W32SRV;
    if (!role && !security_roles_active() && parent == proc_supervisor() && !strncmp(path, "/Programs/desktop", sizeof("/Programs/desktop")))
        role = W32_SERVICE_DESKTOP;
    else if (!role && !security_roles_active() && parent && parent->w32 && parent->w32->service == W32_SERVICE_DESKTOP
        && parent->pid == supervisor_desktop_pid()
        && !strncmp(path, "/System/Win32/w32srv", sizeof("/System/Win32/w32srv")))
        role = W32_SERVICE_W32SRV;
    else if (registry_desktop(parent) && !strncmp(path, "/Programs/control", sizeof("/Programs/control")))
        role = NATIVE_CONTROL_REGISTRY;
    else if (!strncmp(path,"/Programs/files",sizeof("/Programs/files")) && registry_files_session(parent) && security_same(parent,child))
        role = NATIVE_FILES_REGISTRY;
    if (role && !w32_process_init(child))
        child->w32->service = role;
    /* CreateProcess initializes native children before delegation. Do not
     * allocate Win32 state for unrelated native desktop launches. */
    if (child->w32 && strlen(path)<sizeof(child->w32->native_image))
        memcpy(child->w32->native_image,path,strlen(path)+1);
    /* f1-98: the Win32 window server serves the desktop's windows; it keeps
     * the desktop's minimum CPU share beside a game. */
    if (role == W32_SERVICE_W32SRV && child->w32 && child->w32->service == role)
        proc_share_group(child);
}
static struct process *server_for(uint32_t service)
{
    if (service < 1 || service > 2)
        return 0;
    struct process *p = proc_find(service_pid[service - 1]);
    return p && p->state == PROC_LIVE && p->w32 && p->w32->service == service ? p : 0;
}
static uint32_t connect_service(struct process *client, uint32_t service, uint32_t *endpoint)
{
    const struct ciuki_credential *credential=security_credential(client);
    if (!credential || !security_process_live(client)) return 5;
    struct process *server=service==W32_SERVICE_W32SRV ?
        security_service_server(CIUKI_SECURITY_SERVICE_W32SRV,credential->session_id) :
        security_session_desktop(credential->session_id);
    /* Preserve interim boots until the new paired launch is installed. Once
     * LOGON exists, the global legacy registration is never authority. */
    if (!server && !security_roles_active()) server=server_for(service);
    if (!server) return 1062;
    if (!security_process_live(server) || !security_same(client,server)) return 5;
    for (struct service_link *l = links; l; l = l->next)
        if (l->client == client && l->server == server && l->service == service &&
            client->fds && client->fds[l->client_fd].object==l->client_end &&
            server->fds && server->fds[l->server_fd].object==l->server_end) {
            *endpoint = (uint32_t)l->client_fd;
            return 0;
        }
    struct service_link *l = w32_alloc(sizeof(*l));
    if (!l)
        return 8;
    l->charge = w32_object_new(W32_OBJ_ENDPOINT);
    if (!l->charge) {
        w32_free(l, sizeof(*l));
        return 8;
    }
    int32_t fds[2];
    int err = channel_connect(client, server, fds);
    if (err) {
        w32_release(l->charge);
        w32_free(l, sizeof(*l));
        return w32_last_error(w32_status(err));
    }
    l->client_end = client->fds[fds[0]].object;
    l->server_end = server->fds[fds[1]].object;
    l->client_end->inheritable = false;
    l->server_end->inheritable = false;
    l->client_end->retain(l->client_end);
    l->server_end->retain(l->server_end);
    l->client = client;
    l->server = server;
    l->service = service;
    l->client_fd = fds[0];
    l->server_fd = fds[1];
    l->next = links;
    links = l;
    w32_accounts.endpoints++;
    client->w32->endpoint[service - 1] = (uint32_t)fds[0] + 1;
    *endpoint = (uint32_t)fds[0];
    /* fx-w32wake: only a desktop link's client end is read by Win32 waits;
     * a window-server client reads its end with blocking channel calls. */
    channel_w32_watch(l->server_end, l, LINK_WATCH_SERVER);
    if (service == W32_SERVICE_DESKTOP) channel_w32_watch(l->client_end, l, LINK_WATCH_CLIENT);
    channel_service_offered(true, service); /* fx-acceptwake: W32 wait and poll (listening descriptor) */
    /* sec-k07: a session W32SRV learns of the pending link on its
     * child_service_fd instead of only by polling ACCEPT. */
    if (service == W32_SERVICE_W32SRV && security_role(server) == CIUKI_SECURITY_ROLE_W32SRV &&
        secure_service_notify) secure_service_notify(credential->session_id);
    return 0;
}
/* A native CreateProcess child uses the same authenticated session ledger
 * as USER, but its toolkit expects descriptor 3. Enrol before publication;
 * ACCEPT admits only live clients, so the desktop never sees a partial child.
 * Console-only boots have no desktop and can still run native CLI tools. */
uint32_t w32_native_desktop(struct process *child)
{
    uint32_t fd=0, error=connect_service(child,W32_SERVICE_DESKTOP,&fd);
    if (error==1062) return 0;
    if (error || fd==3) return error;
    int e=desktop_dup(child,(int32_t)fd,3,true,0);
    if (e<0) return w32_last_error(w32_status(e));
    for (struct service_link *l=links;l;l=l->next)
        if (l->client==child && l->service==W32_SERVICE_DESKTOP && l->client_fd==(int)fd) {
            l->client_fd=3;
            child->w32->endpoint[0]=4;
            break;
        }
    desktop_close(child,(int32_t)fd);
    return 0;
}
/* A registered server whose authority is gone: a window server whose
 * desktop died (orphans are adopted by PID 1, so its parent is no longer the
 * desktop the supervisor runs) or a desktop PID 1 no longer recognises. Such
 * a process keeps serving its old clients but must not block a successor
 * (q3crash 2026-10-25: 323 w32srv restarts, each refused with error 5). */
static bool server_stale(const struct process *server, uint32_t service)
{
    uint32_t desktop = supervisor_desktop_pid();
    return service == W32_SERVICE_DESKTOP ? server->pid != desktop : server->ppid != desktop;
}
/* Retirement (lookup, stale check, proc_stop, publication) is one
 * non-yielding interval; the console record is written afterwards from
 * saved scalars, because klog may sleep on serial backpressure and the
 * retired process can be reaped, or a rival can register, meanwhile
 * (Codex review of wt/q3crash, P1). */
static void server_retired_log(uint32_t pid, uint32_t service, const char *why)
{
    klog("[win32] service server pid=%u service=%u %s; stopped", pid, service, why);
}
/* The supervisor's desktop died: its window server has no desktop to serve
 * and would otherwise survive as an orphan holding the registration. */
void w32_services_desktop_died(uint32_t desktop_pid)
{
    struct process *server = proc_find(service_pid[W32_SERVICE_W32SRV - 1]);
    if (!(server && server->state == PROC_LIVE && server->w32 && server->w32->service == W32_SERVICE_W32SRV &&
          (server->ppid == desktop_pid || server->ppid == proc_supervisor()->pid)))
        return;
    uint32_t pid = server->pid;
    proc_stop(server, 0, 0);
    server_retired_log(pid, W32_SERVICE_W32SRV, "desktop died");
}
void w32_services_cleanup(struct process *p)
{
    for (unsigned i = 0; i < 2; i++)
        if (service_pid[i] == p->pid)
            service_pid[i] = 0;
    struct service_link **at = &links;
    while (*at) {
        struct service_link *l = *at;
        if (l->client == p || l->server == p) {
            *at = l->next;
            /* fx-w32wake: no channel event names this link from here on; the
             * wake at the end of this function publishes its removal. */
            channel_w32_watch(l->client_end, 0, 0);
            channel_w32_watch(l->server_end, 0, 0);
            if (l->accepted && l->server!=p && l->server->w32)
                l->server->w32->service_pending=true;
            /* A session-only console control wait must observe server death
             * even after this retained link is removed. Deliver the existing
             * latch before w32_changed_wake; native peers use channel HUP. */
            if (l->server==p && l->service==W32_SERVICE_W32SRV && l->client->personality==PROC_WIN32)
                for (unsigned i=0;i<CIUKI_THREAD_MAX;i++) {
                    struct proc_thread *t=proc_thread_slot(i);
                    if (t && t->process==l->client && t->w32 && !t->stopped) {
                        t->w32->session_pending=true;
                        w32_status_thread(t);   /* fx-q3msg */
                    }
                }
            if (!(l->server==p && l->service==W32_SERVICE_DESKTOP) &&
                l->client->fds && l->client->fds[l->client_fd].object == l->client_end)
                desktop_close(l->client, l->client_fd);
            /* A dying client's end is released with its table. An accepted
             * link's server end is never closed under a polling server: it
             * reads the hang-up (recv 0) and closes the descriptor itself.
             * Closing it here left the desktop polling an invalid descriptor
             * (POLLNVAL, exit 1) or a reused number (q3crash 2026-10-25). An
             * unaccepted link's server end was installed by channel_connect
             * but never reported by ACCEPT: the server cannot know its
             * number, so it is closed here (Codex review P2: repeated launch
             * failures leaked one server descriptor each). The server's own
             * death releases its table. */
            if (!l->accepted && l->server->fds && l->server->fds[l->server_fd].object == l->server_end)
                desktop_close(l->server, l->server_fd);
            l->client_end->release(l->client_end);
            l->server_end->release(l->server_end);
            if (l->client->w32)
                l->client->w32->endpoint[l->service - 1] = 0;
            w32_accounts.endpoints--;
            w32_release(l->charge);
            w32_free(l, sizeof(*l));
        } else
            at = &l->next;
    }
    w32_changed_wake();
}
/* A service wait observes only retained link identities, never an arbitrary fd
 * supplied by the caller. Enrollment and predicate recheck are atomic in kwait. */
extern bool lease_input_pending(const struct process *) __attribute__((weak));
/* fx-q3msg: whether USER's read of its desktop endpoint could return
 * anything (a message or the hang-up); true when the kernel cannot tell (no
 * endpoint, a descriptor that is no channel), so USER reads as before. */
bool w32_status_desktop(struct process *p)
{
    if (!p || !p->w32 || !p->w32->endpoint[0] || !p->fds) return true;
    struct desktop_description *d=desktop_fd(p,(int32_t)p->w32->endpoint[0]-1);
    if (!d || d->kind!=DESKTOP_CHANNEL) return true;
    return (channel_poll_events(d)&(POLLIN|POLLHUP|POLLERR))!=0;
}
bool w32_service_ready(struct proc_thread *t, bool desktop)
{
    if (t->w32->session_pending || t->w32->font_pending || t->w32->shell_pending) return true;
    if (!desktop) return false;
    struct process *p=t->process;
    /* fx-dinputdirect: routed mouse input of the full-screen lease holder
     * ends a desktop-services wait like a desktop message (USER pumps it). */
    if (lease_input_pending && lease_input_pending(p)) return true;
    for (struct service_link *l=links;l;l=l->next) {
        if (l->client!=p || l->service!=W32_SERVICE_DESKTOP || !p->fds ||
            p->w32->endpoint[0]!=(uint32_t)l->client_fd+1 ||
            p->fds[l->client_fd].object!=l->client_end) continue;
        struct desktop_description *d=desktop_fd(p,l->client_fd);
        if (d && d->kind==DESKTOP_CHANNEL &&
            (channel_poll_events(d)&(POLLIN|POLLHUP))) return true;
    }
    return false;
}
/* W32_SVC_ACCEPT's rules, shared with the listening descriptor's readiness
 * (fx-acceptwake) so that poll reports POLLIN exactly when ACCEPT returns a
 * link: the session's registered server (or, before LOGON, the global
 * registration) and a live same-credential client whose ends are intact. */
static bool accept_authorized(struct process *p, uint32_t service)
{
    const struct ciuki_credential *credential=security_credential(p);
    bool session_server=credential && (service==W32_SERVICE_W32SRV ?
        security_service_server(CIUKI_SECURITY_SERVICE_W32SRV,credential->session_id)==p :
        security_session_desktop(credential->session_id)==p);
    return session_server || (!security_roles_active() && server_for(service)==p);
}
static bool link_acceptable(const struct service_link *l, struct process *p, uint32_t service)
{
    return l->server==p && l->service==service && !l->accepted &&
        (l->client->personality!=PROC_NATIVE || l->client->state==PROC_LIVE) &&
        security_same(p,l->client) && security_process_live(l->client) &&
        p->fds && p->fds[l->server_fd].object==l->server_end &&
        l->client->fds && l->client->fds[l->client_fd].object==l->client_end;
}
bool w32_service_listen_ready(struct process *p, uint32_t service)
{
    if (!p->w32 || service<1 || service>2 || !accept_authorized(p,service)) return false;
    for (struct service_link *l=links;l;l=l->next)
        if (link_acceptable(l,p,service)) return true;
    return false;
}
struct service_wait { struct proc_thread *thread; uint32_t service; };
static bool service_work_ready(void *opaque)
{
    struct service_wait *w=opaque;
    struct process *p=w->thread->process;
    if (p->state!=PROC_LIVE || !security_process_live(p) ||
        w->thread->stopped || proc_signal_caught(w->thread)) return true;
    if (p->w32->service_pending) return true;
    if (w->service==W32_SERVICE_W32SRV && channel_service_pending(p,CIUKI_SECURITY_SERVICE_W32SRV)) return true;
    for (struct service_link *l=links;l;l=l->next) {
        if (l->server!=p || l->service!=w->service || !p->fds ||
            p->fds[l->server_fd].object!=l->server_end) continue;
        if (!l->accepted) {
            if ((l->client->personality!=PROC_NATIVE || l->client->state==PROC_LIVE) && security_process_live(l->client) && security_same(p,l->client) &&
                l->client->fds && l->client->fds[l->client_fd].object==l->client_end) return true;
            continue;
        }
        struct desktop_description *d=desktop_fd(p,l->server_fd);
        if (d && d->kind==DESKTOP_CHANNEL && (channel_poll_events(d)&(POLLIN|POLLHUP))) return true;
    }
    return false;
}
uint32_t w32_service_call(struct proc_thread *t, struct ciuki_w32_service_args *a)
{
    struct process *p = t->process;
    if (a->action==W32_SVC_RECONNECT) {
        if (a->service!=W32_SERVICE_DESKTOP || a->endpoint) { a->error=87; return 0; }
        if ((p->personality!=PROC_NATIVE && p->personality!=PROC_WIN32) ||
            !security_credential(p) || !security_process_live(p)) { a->error=5; return 0; }
        uint64_t deadline=a->pid==W32_INFINITE ? UINT64_MAX : w32_now()+a->pid;
        if (a->pid && !reconnect_ready(t))
            (void)kwait_wait_until(&w32_changed,reconnect_ready,t,deadline);
        if (p->state!=PROC_LIVE || !security_process_live(p) || t->stopped || proc_signal_caught(t)) { a->error=995; return 0; }
        if (!reconnect_desktop(p)) { a->error=1460; return 0; }
        if (w32_process_init(p)) { a->error=8; return 0; }
        a->error=connect_service(p,W32_SERVICE_DESKTOP,&a->endpoint); a->result=!a->error;
        return 0;
    }
    if (!p->w32) {
        if (a->action==W32_SVC_CONNECT)
            klog("[win32] service pid=%u action=connect service=%u error=5",p->pid,a->service);
        a->error = 5;
        return 0;
    }
    if (a->service < 1 || a->service > 2) {
        a->error = 87;
        return 0;
    }
    if (a->action == W32_SVC_SESSION) {
        if (p->personality!=PROC_WIN32 || a->service!=W32_SERVICE_W32SRV || a->pid || a->endpoint) {
            a->error=87; return 0;
        }
        uint32_t f=irq_save();
        a->result=t->w32->session_pending | (t->w32->font_pending ? CIUKI_SYSTEM_FONT_PENDING : 0) |
            (t->w32->shell_pending ? CIUKI_SYSTEM_SHELL_PENDING : 0);
        if (t->w32->shell_pending) {
            struct process *desktop=reconnect_desktop(p);
            a->pid=desktop ? desktop->pid : 0;
        }
        t->w32->session_pending=false;
        t->w32->font_pending=false;
        t->w32->shell_pending=false;
        irq_restore(f);
        w32_status_thread(t);   /* fx-q3msg: the latches were returned */
    } else if (a->action == W32_SVC_WAIT || a->action == W32_SVC_NOTIFY) {
        const struct ciuki_credential *credential=security_credential(p);
        bool registered=security_roles_active() ? credential &&
            (a->service==W32_SERVICE_W32SRV ? security_service_server(CIUKI_SECURITY_SERVICE_W32SRV,credential->session_id)==p :
                security_session_desktop(credential->session_id)==p) : server_for(a->service)==p;
        if (p->personality!=PROC_NATIVE || !registered || p->w32->service!=a->service) {
            a->error=5; return 0;
        }
        if (a->action==W32_SVC_WAIT) {
            if (a->endpoint) { a->error=87; return 0; }
            struct service_wait w={t,a->service};
            uint64_t deadline=a->pid==W32_INFINITE ? UINT64_MAX : w32_now()+a->pid;
            a->result=kwait_wait_until(&service_waits,service_work_ready,&w,deadline);
            p->w32->service_pending=false;
            if (p->state!=PROC_LIVE || !security_process_live(p) || t->stopped || proc_signal_caught(t)) a->error=995;
        } else {
            struct process *client=proc_find(a->pid);
            struct proc_thread *target=client ? proc_thread_find(client,a->endpoint) : 0;
            bool connected=false;
            for (struct service_link *l=links;l;l=l->next)
                if (l->server==p && l->client==client && l->service==W32_SERVICE_W32SRV && l->accepted &&
                    p->fds && client->fds && p->fds[l->server_fd].object==l->server_end &&
                    client->fds[l->client_fd].object==l->client_end) connected=true;
            if (a->service!=W32_SERVICE_W32SRV || !connected || !target || !target->w32 ||
                target->stopped || !security_same(p,client) || !security_process_live(client)) { a->error=5; return 0; }
            target->w32->session_pending=true;
            a->result=1;
            w32_status_thread(target);   /* fx-q3msg */
            w32_changed_wake();
        }
    } else if (a->action == W32_SVC_REGISTER) {
        if (p->personality != PROC_NATIVE || p->w32->service != a->service) {
            a->error = 5;
            return 0;
        }
        if (security_roles_active()) {
            if (security_role(p)!=(a->service==W32_SERVICE_W32SRV ? CIUKI_SECURITY_ROLE_W32SRV : CIUKI_SECURITY_ROLE_DESKTOP)) {
                a->error=5; return 0;
            }
            if (a->service==W32_SERVICE_DESKTOP) desktop_registered(p);
            a->result=1; return 0; /* registration was completed before publication */
        }
        struct process *old = server_for(a->service);
        uint32_t retired = 0;
        if (old && old != p) {
            uint32_t holder = old->pid;
            if (!server_stale(old, a->service)) {
                a->error = 5;
                klog("[win32] service pid=%u action=register service=%u error=5 holder=%u", p->pid, a->service, holder);
                return 0;
            }
            retired = holder;
            proc_stop(old, 0, 0);
        }
        service_pid[a->service - 1] = p->pid;
        if (a->service==W32_SERVICE_DESKTOP) desktop_registered(p);
        /* fx-pollherd round 2: the new server's listening descriptor may be
         * ready now (accept_authorized reads server_for). */
        if (channel_service_roles_changed) channel_service_roles_changed();
        a->result = 1;
        if (retired) server_retired_log(retired, a->service, "stale registration");
    } else if (a->action == W32_SVC_CONNECT) {
        /* Endpoint slot 1 is the registry (wire service id 2). Native callers
         * gain no desktop endpoint or general personality authority. */
        if (p->personality != PROC_WIN32 &&
            !(a->service==W32_SERVICE_W32SRV &&
              (registry_desktop(p) ||
               (p->personality==PROC_NATIVE && p->state==PROC_LIVE &&
                p->w32->service==NATIVE_CONTROL_REGISTRY &&
                registry_desktop(proc_find(p->ppid)) &&
                security_same(p,proc_find(p->ppid))) ||
               (p->personality==PROC_NATIVE && p->state==PROC_LIVE &&
                p->w32->service==NATIVE_FILES_REGISTRY && registry_files_session(p))))) {
            klog("[win32] service pid=%u action=connect service=%u error=5",p->pid,a->service);
            a->error = 5;
            return 0;
        }
        a->error = connect_service(p, a->service, &a->endpoint);
        a->result = !a->error;
    } else if (a->action == W32_SVC_LISTEN) {
        /* fx-acceptwake: the registered server's listening descriptor. */
        if (a->pid || a->endpoint) { a->error=87; return 0; }
        if (p->personality!=PROC_NATIVE || p->w32->service!=a->service || !accept_authorized(p,a->service)) {
            a->error=5; return 0;
        }
        int32_t fd=-1; int err=channel_service_listen(p,a->service,true,&fd);
        if (err) { a->error=err==-EMFILE ? 4 : 8; return 0; }
        a->endpoint=(uint32_t)fd;
        a->result=1;
    } else if (a->action == W32_SVC_ACCEPT) {
        if (!accept_authorized(p,a->service)) {
            a->error = 5;
            return 0;
        }
        for (struct service_link *l = links; l; l = l->next)
            if (link_acceptable(l,p,a->service)) {
                l->accepted = true;
                a->pid = l->client->pid;
                a->endpoint = (uint32_t)l->server_fd;
                a->result = 1;
                break;
            }
    } else if (a->action == W32_SVC_NATIVE_IDENTITY) {
        a->error=5;
        if (a->service!=W32_SERVICE_DESKTOP || !w32_service_desktop_client(p,a->pid)) return 0;
        for (struct service_link *l=links;l;l=l->next) {
            if (l->server!=p || l->client->pid!=a->pid || !l->accepted) continue;
            struct process *client=l->client;
            if (client->personality!=PROC_NATIVE || !client->w32 || !client->w32->native_image[0]) break;
            struct ciuki_w32_native_identity identity={.pid=client->pid,.endpoint=(uint32_t)l->server_fd};
            memcpy(identity.path,client->w32->native_image,sizeof(identity.path));
            a->error=ua_write(p->memory,a->endpoint,&identity,sizeof(identity)) ? 998 : 0;
            a->result=!a->error;
            break;
        }
    } else if (a->action == W32_SVC_PRIORITY) {
        /* class in pid, signed relative in endpoint; only own normal/idle
         * mappings are unprivileged, HIGH is desktop-authorized. */
        if (p->personality != PROC_WIN32) {
            a->error = 5;
            return 0;
        }
        if (a->pid == 0x80 || a->pid == 0x100 || a->endpoint == 15) {
            a->error = 5;
            return 0;
        }
        int level = proc_priority_win32(a->pid, (int32_t)a->endpoint, false);
        if (level < 0)
            a->error = 87;
        else {
            /* fx-threadprio: the shared table's class, as SetThreadPriority. */
            task_set_base(t->task, proc_priority_kind(a->pid, (int32_t)a->endpoint), (unsigned)level);
            a->result = 1;
        }
    } else if (a->action == W32_SVC_FOCUS || a->action == W32_SVC_INPUT) {
        bool registered=security_roles_active() ? registry_desktop(p) :
            server_for(W32_SERVICE_DESKTOP)==p && p->pid==supervisor_desktop_pid();
        if (p->w32->service != W32_SERVICE_DESKTOP || !registered) {
            a->error = 5;
            return 0;
        }
        struct process *target = proc_find(a->pid);
        if (!target || target->personality != PROC_WIN32 || !security_same(p,target)) {
            a->error = 6;
            return 0;
        }
        struct proc_thread *ui = proc_thread_find(target, a->endpoint);
        if (!ui || !ui->task) {
            a->error = 6;
            return 0;
        }
        uint32_t f = irq_save();
        if (a->action == W32_SVC_FOCUS)
            task_focus(ui->task);
        else
            task_input_delivered(ui->task);
        irq_restore(f);
        a->result = 1;
    } else
        a->error = 87;
    return 0;
}

int w32_services_attach(struct process *p, uint32_t endpoints[2])
{
    for (unsigned i = 0; i < 2; i++) {
        endpoints[i] = UINT32_MAX;
        uint32_t error = connect_service(p, i + 1, &endpoints[i]);
        if (error && error != W32_ERROR_SERVICE_NOT_ACTIVE)
            return error == 8 ? -ENOMEM : -EACCES;
    }
    return 0;
}
