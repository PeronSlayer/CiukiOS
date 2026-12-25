/* Frozen native calls 78--89. User pointers are copied/pinned at this boundary
 * and never published to the socket/core workers.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/security_device.h>
#include <ciuki/net_stack.h>
#include <ciuki/net_control.h>
#include <ciuki/files.h>
#include <ciuki/signal.h>
#include "lwip/sys.h"
#include "poll.h"
#include "dialup.h"
#include "workspace.h"
#pragma weak net_dialup_control
#include "../../probes/play_observer.h"
#pragma weak play_runtime_network
struct user_operation {
    struct process *process;
    struct ua_pin pins[4];
    unsigned pinned;
    bool used;
    uint8_t *buffer;
    struct net_socket_ref socket;
    void *poll;
};
static struct user_operation operations[8];
static void user_free(void *arg)
{
    struct user_operation *o = arg;
    while (o->pinned) ua_unpin(o->process->memory, &o->pins[--o->pinned]);
    net_socket_drop(&o->socket);
    if (o->poll) { net_poll_drop(o->poll); o->poll = NULL; }
    sys_prot_t f = sys_arch_protect(); o->used = false; sys_arch_unprotect(f);
}
static struct user_operation *user_new(struct process *p)
{
    if (!cu_workspace) return NULL;
    struct user_operation *o = NULL; sys_prot_t f = sys_arch_protect();
    for (unsigned i = 0; i < 8; i++) if (!operations[i].used) { o = &operations[i]; memset(o, 0, sizeof(*o)); o->used = true; o->process = p; o->buffer = cu_workspace->io_buffers[i]; break; }
    sys_arch_unprotect(f); return o;
}
static int pin(struct user_operation *o, uint32_t address, unsigned bytes)
{
    if (!bytes) return 0;
    if (!address || bytes > UINT32_MAX - address || o->pinned == 4) return -EFAULT;
    int e = ua_pin(o->process->memory, &o->pins[o->pinned], address, bytes, true);
    if (!e) o->pinned++;
    return e;
}
static int address_input(uint32_t pointer, uint32_t length, struct ciuki_sockaddr_in *a)
{
    if (length != sizeof(*a)) return -EINVAL;
    if (!pointer) return -EFAULT;
    return copy_from_user(a, pointer, sizeof(*a));
}
/* fx-pollherd: the capture (also the call's poll entries, table and wait,
 * about 3.3 KiB) has its own frame beside the copied descriptors, each
 * below the 4 KiB kernel frame limit (scripts/build_kernel.py). */
static __attribute__((noinline)) int poll_captured(struct process *p, struct trap_frame *tf, struct ciuki_pollfd *fds,
                                                   unsigned bytes, struct user_operation *output)
{
    struct poll_operation capture;
    int e = net_poll_capture(p, fds, tf->ecx, &capture);
    if (!e) output->poll = &capture;
    /* Retain descriptor identity before a writable pin can sleep or a
     * concurrent close/reuse can replace the user's descriptor. */
    if (!e) e = pin(output, tf->ebx, bytes);
    if (!e) e = net_poll(p, fds, tf->ecx, (int32_t)tf->edx, &capture);
    if (e >= 0 && bytes) { int c = copy_to_user(tf->ebx, fds, bytes); if (c) e = c; }
    /* The capture dies with this frame: release it here, not in user_free.
     * A teardown while net_poll sleeps runs user_free on this live frame. */
    if (output->poll) { output->poll = NULL; net_poll_drop(&capture); }
    return e;
}
static int poll_call(struct process *p, struct trap_frame *tf)
{
    if (tf->esi || tf->edi || tf->ebp || tf->ecx > CIUKI_OPEN_MAX || (int32_t)tf->edx < -1) return -EINVAL;
    struct ciuki_pollfd fds[CIUKI_OPEN_MAX];
    struct user_operation output = { .process = p };
    struct proc_thread *t = proc_thread_for(g_current);
    if (t) { t->cleanup = user_free; t->operation = &output; }
    unsigned bytes = tf->ecx * sizeof(*fds);
    int e = bytes ? copy_from_user(fds, tf->ebx, bytes) : 0;
    if (!e) e = poll_captured(p, tf, fds, bytes, &output);
    if (t) { t->cleanup = NULL; t->operation = NULL; }
    user_free(&output);
    return e;
}
static int address_output(struct user_operation *o, uint32_t address, uint32_t length, unsigned *capacity)
{
    if (!address && !length) { *capacity = 0; return 0; }
    if (!address || !length) return -EFAULT;
    int e = copy_from_user(capacity, length, 4);
    if (!e && *capacity > 65535) e = -EINVAL;
    if (!e) e = pin(o, length, 4);
    if (!e) e = pin(o, address, *capacity < 16 ? *capacity : 16);
    return e;
}
static int address_copy(uint32_t address, uint32_t length, unsigned cap, const struct ciuki_sockaddr_in *a)
{
    if (!address) return 0;
    int e = copy_to_user(address, a, cap < 16 ? cap : 16); unsigned actual = 16;
    return e ? e : copy_to_user(length, &actual, 4);
}
static int io_call(struct user_operation *o, const struct ciuki_socket_io *io, bool send)
{
    if (io->size != sizeof(*io) || (io->version != 1 && io->version != CIUKI_SOCKET_IO_V2) ||
        (io->reserved[0] && (io->version == 1 || send)) || io->reserved[1] ||
        io->bytes > CIUKI_SOCKET_IO_MAX || io->flags & ~(MSG_DONTWAIT | (send ? MSG_NOSIGNAL : MSG_PEEK)) ||
        (!io->address && io->address_length)) return -EINVAL;
    int e = net_socket_capture(o->process, io->fd, &o->socket); if (e) return e;
    struct ciuki_sockaddr_in address = {0}; unsigned cap = 0;
    if (send) {
        if (io->address) e = address_input(io->address, io->address_length, &address);
        if (!e && io->bytes) e = copy_from_user(o->buffer, io->buffer, io->bytes);
    } else {
        e = address_output(o, io->address, io->address_length, &cap);
        if (!e) e = pin(o, io->buffer, io->bytes);
        if (!e && io->version == CIUKI_SOCKET_IO_V2 && io->reserved[0]) e = pin(o, io->reserved[0], 4);
    }
    if (e) return e;
    unsigned output_flags=0;
    e = send ? net_socket_io(o->process, io->fd, o->buffer, io->bytes, io->flags, io->address ? &address : NULL, true, &o->socket) :
        net_socket_receive(o->process, io->fd, o->buffer, io->bytes, io->flags, io->address ? &address : NULL, &o->socket, &output_flags);
    if (!send && e >= 0) {
        int copy = e ? copy_to_user(io->buffer, o->buffer, (unsigned)e) : 0;
        if (!copy) copy = address_copy(io->address, io->address_length, cap, &address);
        if (!copy && io->version == CIUKI_SOCKET_IO_V2 && io->reserved[0]) copy=copy_to_user(io->reserved[0], &output_flags, 4);
        if (copy) return copy;
    }
    if (e>0 && !(io->flags&MSG_PEEK) && play_runtime_network) play_runtime_network(o->process,(unsigned)e);
    return e;
}
int32_t net_socket_rw(struct process *p, int fd, uint32_t buffer, uint32_t bytes, bool write)
{
    /* POSIX read()/write() on a socket move at most what fits: a larger request
     * returns a short count instead of failing (Linux and Winsock behave so; the
     * native Telegram client's 64 KiB recv got EINVAL here, 2026-11-14). */
    if (bytes > CIUKI_SOCKET_IO_MAX) bytes = CIUKI_SOCKET_IO_MAX;
    struct user_operation *o = user_new(p); if (!o) return -ENOMEM;
    struct proc_thread *t = proc_thread_for(g_current);
    if (t) { t->cleanup = user_free; t->operation = o; }
    struct ciuki_socket_io io = { .size = sizeof(io), .version = 1, .fd = fd, .buffer = buffer, .bytes = bytes };
    int e = io_call(o, &io, write);
    if (t) { t->cleanup = NULL; t->operation = NULL; }
    user_free(o); return e;
}
static int dispatch(struct user_operation *o, struct trap_frame *tf)
{
    struct process *p = o->process; unsigned nr = tf->eax;
    if (tf->edi || tf->ebp) return -EINVAL;
    if (nr != CIUKI_SYS_SOCKNAME && tf->esi) return -EINVAL;
    if(nr==CIUKI_SYS_NET_INFO) {
        unsigned bytes=tf->ebx==CIUKI_NET_INFO_CONFIG?sizeof(struct ciuki_net_control):
            tf->ebx==CIUKI_NET_INFO_STATS?sizeof(struct ciuki_net_statistics):
            tf->ebx==CIUKI_NET_INFO_ROUTES?sizeof(struct ciuki_net_routes):sizeof(struct ciuki_net_socket_list);
        if(tf->ebx>CIUKI_NET_INFO_ROUTES || tf->edx!=bytes)return -EINVAL;
        int e=pin(o,tf->ecx,bytes);if(e)return e;
        if(tf->ebx==CIUKI_NET_INFO_CONFIG) {
            struct ciuki_net_control r;e=copy_from_user(&r,tf->ecx,sizeof(r));if(e)return e;
            if(r.version!=1 || r.size!=sizeof(r))return -EINVAL;
            unsigned index=r.index;memset(&r,0,sizeof(r));r.version=1;r.size=sizeof(r);r.index=index;
            e=net_control(CIUKI_NETCTL_GET,&r);
            return e?e:copy_to_user(tf->ecx,&r,sizeof(r));
        }
        if(tf->ebx==CIUKI_NET_INFO_STATS) {
            e=net_protocol_statistics((void *)o->buffer);
            return e?e:copy_to_user(tf->ecx,o->buffer,bytes);
        }
        if(tf->ebx==CIUKI_NET_INFO_ROUTES) {
            e=net_route_snapshot((void *)o->buffer);return e?e:copy_to_user(tf->ecx,o->buffer,bytes);
        }
        net_socket_snapshot((void *)o->buffer);
        return copy_to_user(tf->ecx,o->buffer,bytes);
    }
    if (nr == CIUKI_SYS_SOCKET) return net_socket_create(p, (int)tf->ebx, (int)tf->ecx, (int)tf->edx);
    if (nr == CIUKI_SYS_SENDTO || nr == CIUKI_SYS_RECVFROM) {
        if (tf->ecx || tf->edx) return -EINVAL;
        struct ciuki_socket_io io; int e = copy_from_user(&io, tf->ebx, sizeof(io));
        /* recv()/send() larger than one transfer: a short count, as POSIX allows
         * for stream sockets (send() has no address; sendto() of a datagram larger
         * than the maximum still fails). */
        if (!e && io.bytes > CIUKI_SOCKET_IO_MAX && (nr == CIUKI_SYS_RECVFROM || !io.address)) io.bytes = CIUKI_SOCKET_IO_MAX;
        return e ? e : io_call(o, &io, nr == CIUKI_SYS_SENDTO);
    }
    if (nr == CIUKI_SYS_RESOLVE4) {
        if (tf->ecx || tf->edx) return -EINVAL;
        uint32_t header[2];int e=copy_from_user(header,tf->ebx,sizeof(header));if(e)return e;
        if(header[1]==2) {
            struct ciuki_resolve_query q;
            if(header[0]!=sizeof(q))return -EINVAL;
            e=copy_from_user(&q,tf->ebx,sizeof(q));if(e)return e;
            if(q.size!=sizeof(q) || q.version!=2)return -EINVAL;
            char name[254];const char *input=NULL;
            if(q.action==CIUKI_RESOLVE_START) {
                if(q.token || q.name_bytes<2 || q.name_bytes>sizeof(name))return -EINVAL;
                e=copy_from_user(name,q.name,q.name_bytes);if(e)return e;
                if(name[q.name_bytes-1] || strlen(name)+1!=q.name_bytes)return -EINVAL;
                input=name;
            } else if(q.name || q.name_bytes)return -EINVAL;
            e=pin(o,tf->ebx,sizeof(q));if(e)return e;
            e=net_resolve_query(p,&q,input);
            return e?e:copy_to_user(tf->ebx,&q,sizeof(q));
        }
        struct ciuki_resolve4 r; e = copy_from_user(&r, tf->ebx, sizeof(r));
        if (e) return e;
        if (r.size != sizeof(r) || r.version != 1 || r.reserved[0] || r.reserved[1] || r.name_bytes < 2 || r.name_bytes > 254) return -EINVAL;
        char name[254]; e = copy_from_user(name, r.name, r.name_bytes);
        if (!e && (name[r.name_bytes - 1] || strlen(name) + 1 != r.name_bytes)) e = -EINVAL;
        if (!e) e = pin(o, tf->ebx, sizeof(r));
        if (!e) e = net_resolve(p, name, &r.address, &r.status);
        return e ? e : copy_to_user(tf->ebx, &r, sizeof(r));
    }
    if (nr == CIUKI_SYS_SOCKOPT) {
        if (tf->ecx || tf->edx) return -EINVAL;
        struct ciuki_socket_option r; int e = copy_from_user(&r, tf->ebx, sizeof(r));
        if (e) return e;
        if (r.size != sizeof(r) || r.version != 1 || r.operation > CIUKI_SOCKOPT_CLOSE_WAIT_UDP || r.reserved[0] || r.reserved[1]) return -EINVAL;
        if (r.operation == CIUKI_SOCKOPT_CLOSE_WAIT_UDP) {
            if (r.level || r.name || r.value || r.length) return -EINVAL;
            /* Do not capture/retain: final deletion needs exclusive ownership.
             * The close consumes this fd before waiting, just like CLOSE. */
            return file_socket_close_wait_udp(p, r.fd);
        }
        e = net_socket_capture(p, r.fd, &o->socket); if (e) return e;
        unsigned length = r.length; uint8_t value[32] = {0};
        if (r.operation) {
            if (length > sizeof(value)) return -EINVAL;
            e = copy_from_user(value, r.value, length);
        } else {
            e = copy_from_user(&length, r.length, 4);
            if (!e && length > 65535) e = -EINVAL;
            if (!e) e = pin(o, r.length, 4);
            unsigned actual = r.level == SOL_SOCKET && (r.name == SO_RCVTIMEO || r.name == SO_SNDTIMEO) ? 16 : 4;
            if(r.level==NSPROTO_IPX || r.level==NSPROTO_SPX) {
                actual=r.name==IPX_ADDRESS ? sizeof(struct ciuki_ipx_address_data) :
                    (r.name==IPX_GETNETINFO || r.name==IPX_GETNETINFO_NORIP) ? sizeof(struct ciuki_ipx_netnum_data) : 4;
                if(length<actual)e=-EINVAL;
                if(!e && (r.name==IPX_ADDRESS || r.name==IPX_GETNETINFO || r.name==IPX_GETNETINFO_NORIP))
                    e=copy_from_user(value,r.value,actual);
            }
            if(r.level==SOL_SOCKET && r.name==SO_LINGER)actual=sizeof(struct ciuki_socket_linger);
            if (!e) e = pin(o, r.value, length < actual ? length : actual);
        }
        unsigned capacity = length;
        if (!e) e = net_socket_option(p, r.fd, r.operation, r.level, r.name, value, &length, &o->socket);
        if (!e && !r.operation) {
            e = copy_to_user(r.value, value, capacity < length ? capacity : length);
            if (!e) e = copy_to_user(r.length, &length, 4);
        }
        return e;
    }
    if ((nr == CIUKI_SYS_LISTEN || nr == CIUKI_SYS_SHUTDOWN) && tf->edx) return -EINVAL;
    if (nr == CIUKI_SYS_SOCKNAME && tf->ecx > 1) return -EINVAL;
    int e = net_socket_capture(p, (int)tf->ebx, &o->socket); if (e) return e;
    struct ciuki_sockaddr_in a; unsigned cap;
    switch (nr) {
    case CIUKI_SYS_BIND: case CIUKI_SYS_CONNECT:
        e = address_input(tf->ecx, tf->edx, &a);
        return e ? e : nr == CIUKI_SYS_BIND ? net_socket_bind(p, (int)tf->ebx, &a, &o->socket) : net_socket_connect(p, (int)tf->ebx, &a, &o->socket);
    case CIUKI_SYS_LISTEN: return net_socket_listen(p, (int)tf->ebx, (int)tf->ecx, &o->socket);
    case CIUKI_SYS_SHUTDOWN: return net_socket_shutdown(p, (int)tf->ebx, tf->ecx, &o->socket);
    case CIUKI_SYS_ACCEPT:
        e = address_output(o, tf->ecx, tf->edx, &cap); if (e) return e;
        e = net_socket_accept(p, (int)tf->ebx, &a, &o->socket);
        if (e >= 0) { int copy = address_copy(tf->ecx, tf->edx, cap, &a); if (copy) { file_close(p, e); return copy; } }
        return e;
    case CIUKI_SYS_SOCKNAME:
        e = address_output(o, tf->edx, tf->esi, &cap); if (e) return e;
        if (!tf->edx || !tf->esi) return -EFAULT;
        e = net_socket_name(p, (int)tf->ebx, tf->ecx, &a, &o->socket);
        return e ? e : address_copy(tf->edx, tf->esi, cap, &a);
    default: return -ENOSYS;
    }
}
int32_t net_socket_call(struct trap_frame *tf)
{
    if (tf->eax == CIUKI_SYS_NETCTL) {
        struct process *p = proc_current();
        if (!security_process_live(p)) return -EPERM;
        if(tf->ebx>=CIUKI_DUN_GET && tf->ebx<=CIUKI_DUN_DISCONNECT) {
            if(tf->esi || tf->edi || tf->ebp || tf->edx!=sizeof(struct ciuki_dialup))return -EINVAL;
            if(!security_device_session(p))return -EPERM;
            struct ciuki_dialup r;int e=copy_from_user(&r,tf->ecx,sizeof(r));if(e)return e;
            /* fx-net-scope review MEDIUM 3: a Direct Cable Connection host
             * accepts incoming connections (unauthenticated without a host
             * password): administrators only, as for other network changes
             * (Windows XP also requires one to create incoming connections). */
            /* fx-bc-nw5: the Dial-Up Server accepts incoming calls too. */
            if(tf->ebx==CIUKI_DUN_CONNECT && (r.flags&(CIUKI_DUN_CABLE_HOST|CIUKI_DUN_ANSWER)) && !security_device_admin(p)) {
                volatile uint8_t *secret=(void *)&r;for(unsigned i=0;i<sizeof(r);i++)secret[i]=0;return -EPERM;
            }
            struct user_operation output={.process=p};
            struct proc_thread *t=proc_thread_for(g_current);
            if(t) {t->cleanup=user_free;t->operation=&output;}
            e=pin(&output,tf->ecx,sizeof(r));
            if(!e && !security_device_session(p))e=-EPERM;
            if(!e)e=net_dialup_control ? net_dialup_control(tf->ebx,&r,p->subject) : -ENODEV;
            memset(r.password,0,sizeof(r.password));
            if(!e)e=copy_to_user(tf->ecx,&r,sizeof(r));
            volatile uint8_t *secret=(void *)&r;for(unsigned i=0;i<sizeof(r);i++)secret[i]=0;
            if(t) {t->cleanup=NULL;t->operation=NULL;}
            user_free(&output);return e;
        }
        if (tf->ebx > CIUKI_NETCTL_RELEASE) return -EINVAL;
        if (tf->ebx != CIUKI_NETCTL_GET && !security_device_admin(p)) return -EPERM;
        if (tf->esi || tf->edi || tf->ebp || tf->edx != sizeof(struct ciuki_net_control)) return -EINVAL;
        struct ciuki_net_control record;
        int e = copy_from_user(&record, tf->ecx, sizeof(record));
        if (e) return e;
        if (record.version != CIUKI_NETCTL_VERSION) return -EOPNOTSUPP;
        if (record.size != sizeof(record) || record.reserved0[0] || record.reserved0[1] ||
            record.reserved[0] || record.reserved[1]) return -EINVAL;
        /* Validate writable output before any configuration side effect. */
        struct user_operation output = {.process = p};
        struct proc_thread *t = proc_thread_for(g_current);
        if (t) { t->cleanup = user_free; t->operation = &output; }
        e = pin(&output, tf->ecx, sizeof(record));
        if (!e && (!security_process_live(p) ||
            (tf->ebx!=CIUKI_NETCTL_GET && !security_device_admin(p)))) e=-EPERM;
        struct ciuki_net_config config = record.config; unsigned index = record.index, generation = record.generation;
        memset(&record, 0, sizeof(record)); record.version = CIUKI_NETCTL_VERSION;
        record.size = sizeof(record); record.index = index; record.config = config; record.generation = generation;
        if (!e) e = net_control(tf->ebx, &record);
        if (!e) e = copy_to_user(tf->ecx, &record, sizeof(record));
        if (t) { t->cleanup = NULL; t->operation = NULL; }
        user_free(&output); return e;
    }
    struct process *p = proc_current(); if (!p) return -ENOSYS;
    if (!security_process_live(p)) return -EACCES;
    if (tf->eax == CIUKI_SYS_POLL) return poll_call(p, tf);
    struct user_operation local = { .process = p };
    bool data = tf->eax == CIUKI_SYS_SENDTO || tf->eax == CIUKI_SYS_RECVFROM || tf->eax==CIUKI_SYS_NET_INFO;
    struct user_operation *o = data ? user_new(p) : &local;
    if (!o) return -ENOMEM;
    struct proc_thread *t = proc_thread_for(g_current);
    if (t) { t->cleanup = user_free; t->operation = o; }
    int result = dispatch(o, tf);
    if (t) { t->cleanup = NULL; t->operation = NULL; }
    user_free(o); return result;
}
