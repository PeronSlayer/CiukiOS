/* The only wire definitions are ciuki/abi.h. Validate outputs before commit.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
struct process;
extern int lease_input_read(struct process *, uint32_t, uint32_t) __attribute__((weak));
extern int lease_input_read_cover(struct process *, uint32_t, uint32_t) __attribute__((weak));
extern int lease_input_cursor(struct process *, uint32_t, uint32_t) __attribute__((weak)); /* fx-wormsmouse */
#include <ciuki/desktop.h>
#include <ciuki/display_batch.h>
extern uint32_t display_change_counter(void) __attribute__((weak));

int32_t desktop_syscall(struct trap_frame *tf)
{
    struct process *p = proc_current();
    if (!p) return -ENOSYS;
    switch (tf->eax) {
    case CIUKI_SYS_DISPLAY_ACCEL: {
        struct ciuki_accel_request q;
        struct desktop_description *d = desktop_fd(p, (int32_t)tf->ebx);
        if (!d || d->kind != DESKTOP_DISPLAY) return -EBADF;
        if (d->owner != p->pid || !(d->maximum & PROT_WRITE)) return -EACCES;
        int err = copy_from_user(&q,tf->ecx,sizeof(q));
        if (!err && q.size==sizeof(q) && (q.operation==CIUKI_ACCEL_BATCH || q.operation==CIUKI_ACCEL_FENCE))
            return grant_batch_request(p,(int32_t)tf->ebx,tf->edx,q.operation==CIUKI_ACCEL_FENCE);
        if (!err && q.operation==CIUKI_ACCEL_QUERY_SURFACE) {
            if (q.size!=sizeof(q) || q.colour!=1 || q.background<sizeof(struct ciuki_batch_surface_info)) return -EINVAL;
            struct swdib_target target;
            struct desktop_description *surface=desktop_fd(p,q.rect.src_x);
            int e=surface_batch_target(surface,0,&target);
            if (e) return e;
            struct ciuki_batch_surface_info out={sizeof(out),1,target.device.generation,*surface_geometry(surface->u.surface)};
            return copy_to_user(tf->edx,&out,sizeof(out));
        }
        if (!err && q.operation==CIUKI_ACCEL_QUERY_COMMANDS) {
            if (q.size!=sizeof(q) || q.colour!=1 || q.background<sizeof(struct ciuki_command_info)) return -EINVAL;
            struct ciuki_accel_request legacy=q; legacy.operation=CIUKI_ACCEL_QUERY;
            struct ciuki_accel_info ignored;
            err=grant_accel_info(p,(int32_t)tf->ebx,&legacy,&ignored);
            if (err) return err;
            struct ciuki_command_info out;
            err=fbdev_command_info(q.generation,&out);
            return err ? err : copy_to_user(tf->edx,&out,sizeof(out));
        }
        if (!err && q.operation == CIUKI_ACCEL_QUERY_ENGINE) {
            if (q.size != sizeof(q) || q.colour != CIUKI_DISPLAY_ENGINE_VERSION ||
                q.background < sizeof(struct ciuki_display_engine_info) || !tf->edx) return -EINVAL;
            /* Same descriptor/generation authorization as the legacy query. */
            struct ciuki_accel_request legacy = q; legacy.operation = CIUKI_ACCEL_QUERY;
            struct ciuki_accel_info ignored;
            err = grant_accel_info(p,(int32_t)tf->ebx,&legacy,&ignored);
            if (err) return err;
            struct ua_pin pin;
            err = ua_pin(p->memory,&pin,tf->edx,sizeof(struct ciuki_display_engine_info),true);
            if (err) return err;
            struct ciuki_display_engine_info out;
            err = fbdev_engine_info(q.generation,&out);
            if (!err) err = copy_to_user(tf->edx,&out,sizeof(out));
            ua_unpin(p->memory,&pin);
            return err;
        }
        if (!err && q.operation == CIUKI_ACCEL_QUERY && tf->edx) {
            struct ua_pin pin;
            err = ua_pin(p->memory, &pin, tf->edx, sizeof(struct ciuki_accel_info), true);
            if (err) return err;
            struct ciuki_accel_info out;
            err = grant_accel_info(p,(int32_t)tf->ebx,&q,&out);
            if (!err) err = copy_to_user(tf->edx,&out,sizeof(out));
            ua_unpin(p->memory,&pin);
            return err;
        }
        return err ? err : grant_accel(p,(int32_t)tf->ebx,&q);
    }
    case CIUKI_SYS_SURFACE_CREATE: return surface_create(p, tf->ebx, tf->ecx, tf->edx);
    case CIUKI_SYS_SURFACE_MAP: {
        int32_t result = surface_map(p, (int32_t)tf->ebx, tf->ecx);
        if ((uint32_t)result < (uint32_t)-4095) proc_launch_surface(p);
        return result;
    }
    case CIUKI_SYS_SURFACE_INFO: {
        struct ciuki_surface_info out;
        int err = surface_info(p, (int32_t)tf->ebx, &out);
        return err ? err : copy_to_user(tf->ecx, &out, sizeof(out));
    }
    case CIUKI_SYS_DISPLAY_INFO: {
        struct ciuki_framebuffer_info out;
        int err = grant_display_info(p, (int32_t)tf->ebx, &out);
        return err ? err : copy_to_user(tf->ecx, &out, sizeof(out));
    }
    case CIUKI_SYS_PRESENT: {
        struct ciuki_rect rect;
        /* Unknown/stale descriptor numbers win over pointer/authority errors. */
        struct desktop_description *display = desktop_fd(p, (int32_t)tf->ebx);
        struct desktop_description *surface = desktop_fd(p, (int32_t)tf->ecx);
        if (!display || display->kind != DESKTOP_DISPLAY || !surface || surface->kind != DESKTOP_SURFACE)
            return -EBADF;
        int err = copy_from_user(&rect, tf->edx, sizeof(rect));
        return err ? err : grant_present(p, (int32_t)tf->ebx, (int32_t)tf->ecx, &rect);
    }
    case CIUKI_SYS_INPUT_READ:
        /* fx-dinputdirect: the full-screen lease holder's routed mouse input. */
        if ((int32_t)tf->ebx == CIUKI_INPUT_LEASE_FD)
            return lease_input_read ? lease_input_read(p, tf->ecx, tf->edx) : -ENODEV;
        /* fx-scperf: USER's read without a capture (COVER routes only). */
        if ((int32_t)tf->ebx == CIUKI_INPUT_LEASE_COVER_FD)
            return lease_input_read_cover ? lease_input_read_cover(p, tf->ecx, tf->edx) : -ENODEV;
        /* fx-wormsmouse: the holder's GetCursorPos/SetCursorPos on the route. */
        if ((int32_t)tf->ebx == CIUKI_INPUT_LEASE_CURSOR_FD)
            return lease_input_cursor ? lease_input_cursor(p, tf->ecx, tf->edx) : -ENODEV;
        return grant_input_read(p, (int32_t)tf->ebx, tf->ecx, tf->edx);
    case CIUKI_SYS_CHANNEL_PAIR: {
        if(tf->ecx && tf->ecx!=CIUKI_CHANNEL_PIPE)return -EINVAL;
        struct ua_pin pin;
        int err = ua_pin(p->memory, &pin, tf->ebx, sizeof(int32_t) * 2, true);
        if (err) return err;
        int32_t fds[2];
        err = tf->ecx ? channel_pipe_pair(p, fds) : channel_pair(p, fds);
        if (!err) {
            err = copy_to_user(tf->ebx, fds, sizeof(fds));
            if (err) { desktop_close(p, fds[0]); desktop_close(p, fds[1]); }
        }
        ua_unpin(p->memory, &pin);
        return err;
    }
    case CIUKI_SYS_CHANNEL_SEND: return channel_send(p, (int32_t)tf->ebx, tf->ecx, tf->edx);
    case CIUKI_SYS_NPIPE: return npipe_syscall(p, tf->ebx);
    case CIUKI_SYS_MAILSLOT: return mailslot_syscall(p, tf->ebx);
    case CIUKI_SYS_SURFACE_REOPEN:
        return tf->ecx || tf->edx ? -EINVAL : surface_reopen(p,tf->ebx);
    case CIUKI_SYS_CHANNEL_RECV: return channel_recv(p, (int32_t)tf->ebx, tf->ecx, tf->edx);
    default: return -ENOSYS;
    }
}

bool desktop_fd_syscall(struct trap_frame *tf)
{
    struct process *p = proc_current();
    if (!p) return false;
    switch (tf->eax) {
    case CIUKI_SYS_CLOSE: case CIUKI_SYS_DUP: case CIUKI_SYS_DUP2: case CIUKI_SYS_FCNTL:
    case CIUKI_SYS_FSTAT: case CIUKI_SYS_READ: case CIUKI_SYS_WRITE:
    case CIUKI_SYS_LSEEK64: case CIUKI_SYS_PREAD: case CIUKI_SYS_PWRITE:
    case CIUKI_SYS_FSYNC: case CIUKI_SYS_FTRUNCATE: break;
    default: return false;
    }
    int32_t fd = (int32_t)tf->ebx;
    if (!p->fds || fd < 0 || fd >= CIUKI_OPEN_MAX || !p->fds[fd].object) {
        tf->eax = (uint32_t)-EBADF;
        return true;
    }
    if (!desktop_fd(p, fd)) return false; /* f2-03 owns ordinary files/devices */
    struct desktop_description *stream=desktop_fd(p,fd);
    if(channel_is_pipe(stream)) {
        int result;
        if(tf->eax==CIUKI_SYS_READ||tf->eax==CIUKI_SYS_WRITE)result=channel_pipe_rw(p,stream,tf->ecx,tf->edx,tf->eax==CIUKI_SYS_WRITE);
        else if(tf->eax==CIUKI_SYS_FSTAT) {
            struct ciuki_stat st={.st_mode=0010000u|0600u,.st_nlink=1,.st_blksize=4096};
            result=copy_to_user(tf->ecx,&st,sizeof(st));
        }else if(tf->eax==CIUKI_SYS_FSYNC||tf->eax==CIUKI_SYS_FTRUNCATE)result=-EINVAL;
        else if(tf->eax==CIUKI_SYS_LSEEK64||tf->eax==CIUKI_SYS_PREAD||tf->eax==CIUKI_SYS_PWRITE)result=-ESPIPE;
        else goto ordinary;
        tf->eax=(uint32_t)result;return true;
    }
ordinary:;
    int32_t result;
    switch (tf->eax) {
    case CIUKI_SYS_FSYNC: case CIUKI_SYS_FTRUNCATE: result=-EINVAL;break;
    case CIUKI_SYS_CLOSE: result = desktop_close_path(p, (int32_t)tf->ebx, FD_NOTE_CLOSE); break;   /* fx-picfreeze round 2 */
    case CIUKI_SYS_DUP: result = desktop_dup(p, (int32_t)tf->ebx, 0, false, 0); break;
    case CIUKI_SYS_DUP2: result = desktop_dup(p, (int32_t)tf->ebx, (int32_t)tf->ecx, true, 0); break;
    case CIUKI_SYS_FCNTL: result = desktop_fcntl(p, (int32_t)tf->ebx, tf->ecx, tf->edx); break;
    case CIUKI_SYS_FSTAT: result = -EOPNOTSUPP; break;
    case CIUKI_SYS_READ: {
        struct desktop_description *d = desktop_fd(p, fd);
        if (d->kind != DESKTOP_DISPLAY) { result = -EBADF; break; }
        if (d->owner != p->pid) { result = -EACCES; break; }
        if (tf->edx != sizeof(uint32_t)) { result = -EINVAL; break; }
        uint32_t count = display_change_counter ? display_change_counter() : 0;
        result = copy_to_user(tf->ecx, &count, sizeof(count));
        if (!result) result = sizeof(count);
        break;
    }
    case CIUKI_SYS_WRITE: result = -EBADF; break;
    case CIUKI_SYS_LSEEK64: case CIUKI_SYS_PREAD: case CIUKI_SYS_PWRITE: result = -ESPIPE; break;
    default: return false;
    }
    tf->eax = (uint32_t)result;
    return true;
}
