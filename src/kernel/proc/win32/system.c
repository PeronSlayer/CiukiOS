/* SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/w32_core.h>
#include <ciuki/cpu.h>
#include <ciuki/w32_objects.h>
#include <ciuki/security.h>
#include <ciuki/security_device.h>
extern int joystick_control(struct ciuki_joystick_control *) __attribute__((weak));
extern void gameport_demand(void) __attribute__((weak));
extern int joystick_identity_query(struct ciuki_joystick_identity *) __attribute__((weak));
extern int joystick_hid_query(uint32_t, void *) __attribute__((weak));
extern int joystick_settings_select(struct process *) __attribute__((weak));
#include <ciuki/systime.h>
#pragma weak timezone_call
#include <ciuki/power_source.h>
#include <ciuki/supervisor.h>
#pragma weak power_source_win32_status
#include <ciuki/lease_input.h>
#pragma weak lease_input_message_call /* fx-sclat */
static void priority_apply(struct proc_thread *t) {
  if (!t->w32 || !t->task)
    return;
  uint32_t cls = t->process->w32->priority_class;
  int level = proc_priority_win32(cls, t->w32->relative_priority, false);
  if (level < 0)
    return;
  /* fx-threadprio: the class comes from the table the POSIX calls share. */
  task_set_base(t->task, proc_priority_kind(cls, t->w32->relative_priority), (unsigned)level);
}
/* fx-exitproc: ExitProcess terminates every other thread of the process
 * before the DLL_PROCESS_DETACH notifications (Microsoft, ExitProcess
 * remarks, steps 1-2: they "terminate their execution without receiving a
 * DLL_THREAD_DETACH notification" and "become signaled"; Windows XP kills
 * them TerminateThread-style, Raymond Chen, "Quick overview of how processes
 * exit on Windows XP"). Each victim is admitted as TerminateThread admits
 * one: it leaves at its next user return and never runs user code again,
 * and w32_thread_died signals its thread object.
 * fx-exitq3b: a victim still inside a kernel call (a device request) at
 * W32_EXIT_THREADS_MS can no longer return to user mode either. It is
 * terminated logically before the call returns (w32_thread_terminated: its
 * handle signalled with the exit code, its mutexes abandoned), so the
 * caller's detach never observes a live peer; only its kernel drainage
 * continues.
 * Real-time (win98-class-resource-management.md R1): nothing here runs with
 * interrupts disabled. The kernel is uniprocessor and non-preemptive, so an
 * admission pass that does not block is atomic for every other task; no
 * IRQ handler reads or writes the fields it sets. The only code run with
 * interrupts disabled is the wait predicate, which is O(1). A pass visits at
 * most CIUKI_THREAD_MAX (256) slots; the cost bound is in
 * docs/validation/fx-exitq3b.md; the logical-termination object walks have
 * scheduler safe points and a separate bound in fx-exitq3c.md. */
static bool exit_victim(const struct proc_thread *self, const struct proc_thread *v)
{
  return v && v != self && v->process == self->process && v->w32 &&
         !v->stopped && !w32_thread_signalled(v);
}
static bool exit_caller_gone(const struct proc_thread *self)
{
  return self->process->state != PROC_LIVE || self->stopped ||
         self->w32->terminate_requested;
}
static unsigned exit_admit(struct proc_thread *self, uint32_t code)
{
  unsigned admitted = 0;
  for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
    struct proc_thread *v = proc_thread_slot(i);
    if (!exit_victim(self, v) || v->w32->terminate_requested)
      continue;
    v->w32->terminate_code = code;
    v->w32->terminate_requested = true;
    v->w32->suspend = 0;
    admitted++;
  }
  for (unsigned i = 0; admitted && i < CIUKI_THREAD_MAX; i++) {
    struct proc_thread *v = proc_thread_slot(i);
    if (exit_victim(self, v)) {
      proc_interrupt(v);
      w32_unpark(v);
    }
  }
  if (admitted)
    w32_changed_wake();
  return admitted;
}
static unsigned exit_running(const struct proc_thread *self)
{
  unsigned n = 0;
  for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++)
    n += exit_victim(self, proc_thread_slot(i));
  return n;
}
/* Evaluated by kwait with interrupts disabled: O(1). Every victim stop,
 * thread signal and object change goes through w32_changed_wake, which
 * bumps the generation; the caller then rescans with interrupts enabled. */
struct exit_wait {
  const struct proc_thread *self;
  uint32_t generation;
};
static bool exit_settled(void *arg)
{
  const struct exit_wait *w = arg;
  return exit_caller_gone(w->self) || w32_changed_generation() != w->generation;
}
static void exit_threads(struct proc_thread *t, struct ciuki_w32_system_args *a)
{
  if (exit_caller_gone(t)) { a->error = 5; return; }
  uint64_t start = w32_now(), deadline = start + W32_EXIT_THREADS_MS;
  unsigned terminated = 0, draining = 0;
  for (;;) {
    struct exit_wait w = { t, w32_changed_generation() };
    terminated += exit_admit(t, a->value);
    if (exit_caller_gone(t) || !exit_running(t) || (int64_t)(w32_now() - deadline) >= 0)
      break;
    kwait_wait_until(&w32_changed, exit_settled, &w, deadline);
  }
  if (!exit_caller_gone(t)) {
    /* A thread created inside a kernel call before its creator was admitted
     * is admitted too, then every victim left is terminated logically. */
    terminated += exit_admit(t, a->value);
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
      struct proc_thread *v = proc_thread_slot(i);
      if (exit_victim(t, v))
        w32_thread_terminated(v, v->w32->terminate_code);
    }
    /* Logical termination dispatches between object slices: a peer may be
     * reaped even during a later peer's sweep. Count the surviving slots
     * only after all sweeps; never keep a peer pointer across dispatch. */
    for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
      struct proc_thread *v = proc_thread_slot(i);
      if (v && v != t && v->process == t->process && v->w32 && !v->stopped &&
          v->w32->terminate_requested)
        draining++;
    }
  }
  a->result = terminated;
  a->extra = draining;
  if (terminated)
    klog("[win32] exit-threads pid=%u tid=%u terminated=%u running=%u ms=%u",
         t->process->pid, t->tid, terminated, a->extra, (uint32_t)(w32_now() - start));
}
extern int usb_force_control(struct process *, struct ciuki_force_control *) __attribute__((weak));
/* fx-safedisc round 8 (M1): Windows NT's KERNEL32 WriteProcessMemory makes
 * the destination PAGE_EXECUTE_READWRITE when its first region is committed
 * PAGE_EXECUTE or PAGE_EXECUTE_READ, writes with NtWriteVirtualMemory and
 * restores the protection (ReactOS dll/win32/kernel32/client/proc.c, Wine
 * dlls/kernelbase/memory.c). An NT-version process gets that result from the
 * kernel without the window: the bytes of that first region are written
 * through private frames whose PTEs keep the protection (uaddr.h
 * ua_pin_private). Returns those bytes, 0 for the ordinary path. A guard
 * page keeps the ordinary refusal. */
static uint32_t nt_exec_span(const struct uaddr *u, uint32_t address, uint32_t bytes)
{
  struct ciuki_w32_memory_info m;
  if (w32_vm_query(u, address, &m) || m.state != W32_MEM_COMMIT) return 0;
  uint32_t protect = m.protect & ~W32_PAGE_NOCACHE;
  if (protect != W32_PAGE_EXECUTE && protect != W32_PAGE_EXECUTE_READ) return 0;
  uint32_t left = m.base + m.region_size - address;
  return left < bytes ? left : bytes;
}
/* Stores TAKE bytes at destination offset OFFSET: below OWN through the
 * private pin, above it through the ordinary write pin's user mapping. */
static int nt_store(struct uaddr *u, const struct ua_pin *own_pin, uint32_t own, uint32_t base,
  uint32_t offset, const uint8_t *buffer, uint32_t take)
{
  uint32_t first = offset < own ? (own - offset < take ? own - offset : take) : 0;
  if (first && ua_pin_store(u, own_pin, base + offset, buffer, first)) return -EFAULT;
  if (take > first && copy_to_user(base + offset + first, buffer + first, take - first)) return -EFAULT;
  return 0;
}

/* fx-w32user: W32_S_HANDLES (w32_core.h). Wine 10.0 server/handle.c
 * enum_handles reports, per handle, the owner, the handle value, the type,
 * the access and OBJ_INHERIT; the kernel object address stays out, as
 * Wine leaves Object 0. Rows are gathered with interrupts off, at most a
 * batch at a time, and copied out with them on: a table that changes
 * between batches gives the rows of the moment each batch was read. A
 * process being torn down (closing) has no table to report. */
#define W32_HANDLE_BATCH 16u
/* Slots scanned with interrupts off per batch, rows or not (review
 * rv-w32user finding 3): a count-only call or a full array still ends a
 * batch after this many slots. */
#define W32_HANDLE_SCAN 256u
/* Review rv-w32user finding 1 (user-security-kernel.md): the rows of a
 * process are reported only where security_query_process would answer for
 * it: SYSTEM sees every process; nobody else sees SYSTEM's; an
 * administrator sees every other user's; any other caller only its own
 * user's processes in its own session. Plain field reads: safe with
 * interrupts off. */
bool w32_handles_visible(const struct process *caller, const struct process *target) {
  const struct ciuki_credential *a = security_credential(caller), *b = security_credential(target);
  if (!a || !b) return false;
  if (security_system(caller)) return true;
  if (security_system(target)) return false;
  return security_admin(caller) || (a->uid == b->uid && a->session_id == b->session_id);
}
static void handles_call(struct proc_thread *t, struct ciuki_w32_system_args *a) {
  struct ciuki_w32_handle_entry batch[W32_HANDLE_BATCH];
  uint32_t total = 0, written = 0;
  if (!security_process_live(t->process)) { a->error = 5; return; }
  for (unsigned i = 0; i < CIUKI_PROCESS_MAX; i++) {
    unsigned slot = 0;
    while (slot < 64u * 64u) {
      unsigned n = 0;
      uint32_t irq = irq_save();
      struct process *p = proc_at_slot(i);
      struct w32_process *w = p ? p->w32 : 0;
      /* An unpublished process (still being created) is not reported
       * (review rv-w32user finding 2; w32_core.h "published"). */
      if (!w || w->closing || !p->published || !w32_handles_visible(t->process, p)) slot = 64u * 64u;
      for (unsigned scanned = 0; slot < 64u * 64u && n < W32_HANDLE_BATCH && scanned < W32_HANDLE_SCAN;
           slot++, scanned++) {
        const struct w32_handle_entry *chunk = w->chunks[slot / 64u];
        if (!chunk) { slot |= 63u; continue; }
        const struct w32_handle_entry *e = &chunk[slot % 64u];
        if (!e->object) continue;
        if (written + n < a->extra)   /* handle value: objects.c handle_value */
          batch[n++] = (struct ciuki_w32_handle_entry){.pid = p->pid, .handle = (slot + 1u) << 2,
              .type = e->object->type, .access = e->access, .attributes = e->inherit ? 2u : 0u};
        total++;
      }
      irq_restore(irq);
      if (n && copy_to_user(a->low + written * (uint32_t)sizeof(batch[0]), batch, n * sizeof(batch[0]))) {
        a->error = 998;
        return;
      }
      written += n;
    }
  }
  a->value = written;
  a->result = total;
}

uint32_t w32_system_call(struct proc_thread *t,
                         struct ciuki_w32_system_args *a) {
  if (a->action == W32_S_PROCESS_BASIC) {
    struct w32_object *o = w32_lookup(t, a->handle, W32_OBJ_PROCESS);
    if (!security_process_live(t->process)) a->error = 5;
    else if (!o) a->error = 6;
    else if (!w32_handle_access(t, a->handle, 0x400u)) a->error = 5;
    else {
      struct process *p = proc_find(o->id);
      a->value = o->id;
      a->low = o->u.process.parent;
      a->high = o->u.process.peb;
      a->extra = o->exit_code;
      a->result = (uint32_t)o->u.process.priority;
      if (p && p->w32 && p->w32->identity == o) {
        a->high = p->w32_peb;
        /* NT base priority, distinct from CiukiOS scheduler levels. */
        a->result = p->w32->priority_class == 0x40 ? 4 : p->w32->priority_class == 0x80 ? 13 : 8;
      }
    }
    if (w32_protect_traced(t->process)) {
      char detail[100];
      ksnprintf(detail,sizeof(detail),"pid_hex-%x:parent_hex-%x:error-%u",a->value,a->low,a->error);
      w32_protect_note(t,false,"ProcessBasicInformation",detail);
    }
  } else if (a->action == W32_S_PROCESS_INFO) {
    struct w32_object *o = w32_lookup(t, a->handle, W32_OBJ_PROCESS);
    if (!security_process_live(t->process)) a->error = 5;
    else if (!o) a->error = 6;
    else if (!w32_handle_access(t, a->handle, 0x400u)) a->error = 5;
    else if (a->extra != sizeof(struct ciuki_w32_process_info)) a->error = 87;
    else {
      struct ciuki_w32_process_info info = *o->u.process.info;
      struct process *p = proc_find(o->id);
      if (p && p->w32 && p->w32->identity == o && !o->signalled) {
        info.handles = p->w32->handles;
        w32_process_metadata(p,&info);
        uint32_t flags = irq_save();
        for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
          struct proc_thread *v = proc_thread_slot(i);
          if (v && v->process == p && v->w32 && !v->w32->ending && v->task) {
            info.kernel_time += v->task->kernel_ticks * 10000u;
            info.user_time += v->task->user_ticks * 10000u;
          }
        }
        irq_restore(flags);
      }
      if (copy_to_user(a->low, &info, sizeof(info))) a->error = 998;
      else a->result = 1;
    }
  } else if (a->action == W32_S_THREAD_HIDE) {
    struct w32_object *o = w32_lookup(t, a->handle, W32_OBJ_THREAD);
    if (!security_process_live(t->process)) a->error = 5;
    else if (!o) a->error = 6;
    else if (!w32_handle_access(t, a->handle, 0x20u)) a->error = 5;
    else {
      const struct ciuki_credential *caller=security_credential(t->process);
      if (!caller || memcmp(caller,&o->u.thread.creator,sizeof(*caller))) a->error = 5;
      else { o->u.thread.debug_hidden = true; a->result = 1; }
    }
  } else if (a->action == W32_S_JOYSTICK) {
    struct ciuki_joystick_control q;
    bool allowed=security_process_live(t->process) &&
       (security_device_session(t->process) || security_device_system(t->process));
    if(allowed && gameport_demand) gameport_demand(); /* fx-kstart: a joystick client read */
    if(!allowed) a->error=5;
    else if(a->value==CIUKI_JOY_IDENTITY_QUERY) {
      struct ciuki_joystick_identity id;
      if(a->extra!=sizeof(id) || copy_from_user(&id,a->low,sizeof(id))) a->error=998;
      else {
        int e=joystick_identity_query ? joystick_identity_query(&id) : -ENODEV;
        if(e) a->error=e==-EINVAL ? 87 : 1167;
        else if(copy_to_user(a->low,&id,sizeof(id))) a->error=998;
        else a->result=1;
      }
    }
    else if(a->value==4) {
      struct ciuki_force_control force;
      if(a->extra!=sizeof(force) || copy_from_user(&force,a->low,sizeof(force))) a->error=998;
      else {
        int e=usb_force_control ? usb_force_control(t->process,&force) : -ENODEV;
        if(e) a->error=e==-95?50:e==-EINVAL?87:e==-16?170:e==-13?5:e==-ENOSPC?112:1167;
        else if(copy_to_user(a->low,&force,sizeof(force))) a->error=998;
        else a->result=1;
      }
    }
    else if(a->value==1 || a->value==2) {
      union {struct ciuki_hid_caps caps;struct ciuki_hid_state state;} u;
      unsigned size=a->value==1 ? sizeof(u.caps) : sizeof(u.state);
      if(a->extra!=size || copy_from_user(&u,a->low,size)) a->error=998;
      else if(u.caps.version!=CIUKI_HID_VERSION || u.caps.size!=size) a->error=87;
      else {
        struct ciuki_hid_caps c={.version=CIUKI_HID_VERSION,.size=sizeof(c),
            .device=u.caps.device,.generation=u.caps.generation};
        int e=joystick_hid_query ? joystick_hid_query(INPUT_HID_GET_CAPS,&c) : -ENODEV;
        if(!e && !(c.classes&CIUKI_HID_JOYSTICK)) e=-EACCES;
        if(!e && a->value==1) u.caps=c;
        else if(!e) {
          e=joystick_hid_query(INPUT_HID_GET_STATE,&u.state);
          memset(u.state.keyboard,0,sizeof(u.state.keyboard));u.state.consumers=0;
        }
        if(e) a->error=e==-EACCES || e==-EPERM ? 5 : 1167;
        else if(copy_to_user(a->low,&u,size)) a->error=998;
        else a->result=1;
      }
    }
    else if(a->extra!=sizeof(q) || copy_from_user(&q,a->low,sizeof(q))) a->error=998;
    else if(q.version!=CIUKI_JOYSTICK_VERSION || q.size!=sizeof(q) ||
        (q.operation!=CIUKI_JOY_QUERY && q.operation!=CIUKI_JOY_NEXT)) a->error=87;
    else {
      int e=joystick_settings_select ? joystick_settings_select(t->process) : 0;
      if(!e) e=joystick_control ? joystick_control(&q) : -ENODEV;
      if(e) a->error=e==-ENODEV ? 1167 : e==-EACCES || e==-EPERM ? 5 : 87;
      else if(copy_to_user(a->low,&q,sizeof(q))) a->error=998;
      else a->result=1;
    }
  } else if (a->action == W32_S_ERROR_MODE) {
    /* fx-peimage round 2: SetErrorMode/GetErrorMode (records.c bounds). */
    if (!t->process->w32 && w32_process_init(t->process)) { a->error = 8; return 0; }
    a->result = t->process->w32->error_mode;
    if (a->low && (a->value & ~W32_ERROR_MODE_BITS)) a->error = 87;
    else if (a->low) t->process->w32->error_mode = a->value;
  } else if (a->action == W32_S_LAUNCH_IDLE) {
    w32_start_finished(t->process);   /* fx-w32first2: feedback, start boost, loader record */
    a->result = 1;
  } else if (a->action == W32_S_LAUNCH_FEEDBACK) {
    struct process *desktop = t->process;
    if (desktop->personality != PROC_NATIVE || desktop->state != PROC_LIVE ||
        desktop->pid != supervisor_desktop_pid() || !desktop->w32 ||
        desktop->w32->service != W32_SERVICE_DESKTOP) { a->error = 5; return 0; }
    uint64_t now = w32_now(), expiry = 0;
    a->result = 0;
    for (unsigned i = 0; i < CIUKI_PROCESS_MAX; i++) {
      struct process *p = proc_at_slot(i);
      if (!p || !p->published || p->state != PROC_LIVE || !p->w32 ||
          !security_same(desktop,p)) continue;
      /* fx-w32first2: the first presented frame also ends its start boost. */
      if (p->pid == a->value) w32_start_finished(p);
      uint64_t until = p->w32->launch_feedback_until;
      if (until > now) {
        a->result++;
        if (!expiry || until < expiry) expiry = until;
      }
    }
    a->low = (uint32_t)expiry; a->high = (uint32_t)(expiry >> 32);
  } else if (a->action == W32_S_READ_MEMORY || a->action == W32_S_WRITE_MEMORY) {
    struct w32_object *o=w32_lookup(t,a->handle,W32_OBJ_PROCESS);
    if (!o || o->signalled) { a->error=6; return 0; }
    if (o->id!=t->process->pid||!w32_handle_access(t,a->handle,
        a->action==W32_S_READ_MEMORY?0x10u:0x28u)) { a->error=5; return 0; }
    /* low = source, high = destination, extra = byte count, for both APIs.
     * Pin both complete spans before copying; failures publish no bytes. */
    struct uaddr *u=t->process->memory;
    struct ua_pin src,dst,tail;
    /* fx-safedisc round 8 (M1, nt_exec_span): the private destination span
     * is pinned first, so a source on the same page reads its private copy;
     * a protection change between the query and the pin refuses. */
    uint32_t own=a->action==W32_S_WRITE_MEMORY && a->extra && t->process->w32 &&
      t->process->w32->nt_version ? nt_exec_span(u,a->high,a->extra) : 0;
    int e=0;
    if (own) {
      e=ua_pin_private(u,&dst,a->high,own);
      if (!e && nt_exec_span(u,a->high,a->extra)!=own) { ua_unpin(u,&dst); e=-EFAULT; }
      if (!e && own<a->extra) {
        e=ua_pin(u,&tail,a->high+own,a->extra-own,true);
        if (e) ua_unpin(u,&dst);
      }
      if (e) { a->error=299; return 0; }
    }
    e=a->extra ? ua_pin(u,&src,a->low,a->extra,false) : 0;
    if (e) {
      if (own && own<a->extra) ua_unpin(u,&tail);
      if (own) ua_unpin(u,&dst);
      a->error=299; return 0;
    }
    e=a->extra && !own ? ua_pin(u,&dst,a->high,a->extra,true) : 0;
    if (e) { if (a->extra) ua_unpin(u,&src); a->error=299; return 0; }
    uint32_t n=a->extra<PAGE_SIZE ? a->extra : PAGE_SIZE;
    void *buffer=n ? w32_alloc(n) : 0;
    if (n && !buffer) a->error=8;
    bool backwards=a->high>a->low && a->high-a->low<a->extra;
    for (uint32_t at=0;!a->error && at<a->extra;) {
      uint32_t take=a->extra-at; if (take>n) take=n;
      uint32_t offset=backwards ? a->extra-at-take : at;
      if (copy_from_user(buffer,a->low+offset,take) ||
          (own ? nt_store(u,&dst,own,a->high,offset,buffer,take) : copy_to_user(a->high+offset,buffer,take)))
        a->error=299;
      at+=take;
    }
    if (!a->error) a->result=a->extra;
    w32_free(buffer,n);
    if (own && own<a->extra) ua_unpin(u,&tail);
    if (a->extra) { ua_unpin(u,&dst); ua_unpin(u,&src); }
  } else if (a->action == W32_S_TIME) {
    uint64_t n = w32_system_time();
    a->low = (uint32_t)n;
    a->high = (uint32_t)(n >> 32);
  } else if (a->action == W32_S_TIME_ZONE) {
    struct ciuki_time_zone z;
    if (a->extra != sizeof(z) || copy_from_user(&z, a->low, sizeof(z)))
      a->error = 998;
    else {
      int e = timezone_call ? timezone_call(t->process, &z) : -ENOSYS;
      if (e == -EPERM) a->error = 1314;      /* ERROR_PRIVILEGE_NOT_HELD */
      else if (e == -EINVAL) a->error = 87;
      else if (e == -EBUSY) a->error = 170;  /* ERROR_BUSY */
      else if (e) a->error = 31;             /* ERROR_GEN_FAILURE */
      else if (copy_to_user(a->low, &z, sizeof(z))) a->error = 998;
    }
  } else if (a->action == W32_S_POWER) {
    struct power_source_win32 p = {255, 255, 255, UINT32_MAX};
    if (power_source_win32_status) power_source_win32_status(&p);
    a->low = p.ac; a->high = p.battery_flag; a->value = p.percent;
    a->extra = p.seconds; a->result = UINT32_MAX;
  } else if (a->action == W32_S_MEMORY) {
    a->low = pmm_total_usable();
    a->high = pmm_free_count();
    uint32_t reserved = 0;
    for (const struct ua_extent *e = t->process->memory->head; e; e = e->next) {
      uint32_t first=e->base<0x10000u ? 0x10000u : e->base;
      uint32_t end=e->end>0x7fff0000u ? 0x7fff0000u : e->end;
      if (end>first) reserved+=(end-first)/PAGE_SIZE;
    }
    a->extra = reserved;
  } else if (a->action == W32_S_YIELD) {
    if (a->value == W32_S_YIELD_PROCESS) { /* fx-scperf round 2: PeekMessage */
      /* fx-sclat: an empty PeekMessage ends here, after its pump (the
       * lease input latency record's split, proc/lease_input.c). */
      if (lease_input_message_call) lease_input_message_call(t->process, t->tid, LEASE_CALL_END);
      task_yield_process();
    } else
      task_yield();
  }
  else if (a->action == W32_S_THREAD_BACKGROUND) {
    t->background=true;
    proc_check_last_application_thread(t->process);
  }
  else if (a->action == W32_S_THREAD_EXIT)
    proc_thread_exit(a->value);
  else if (a->action == W32_S_EXIT_THREADS)
    exit_threads(t, a);
  else if (a->action == W32_S_TERMINATE_PROCESS) {
    struct w32_object *o = w32_lookup(t, a->handle, W32_OBJ_PROCESS);
    struct process *p = o ? proc_find(o->id) : 0;
    if (!p || o->signalled)
      a->error = 6;
    else if(!w32_handle_access(t,a->handle,1)||!security_process_live(t->process)||
        (!security_same(t->process,p)&&(!security_admin(t->process)||security_system(p))))a->error=5;
    else {
      if(p->w32)p->w32->exit_reason=W32_EXIT_KILLED;
      proc_stop(p, (int)a->value, 0);
    }
  } else if (a->action == W32_S_TERMINATE_THREAD) {
    struct w32_object *o = w32_lookup(t, a->handle, W32_OBJ_THREAD);
    struct proc_thread *target = 0;
    for (unsigned i = 0; (o || a->extra) && i < CIUKI_THREAD_MAX; i++) {
      struct proc_thread *candidate = proc_thread_slot(i);
      if (candidate && candidate->w32 &&
          (o ? candidate->w32->identity == o
             : candidate->process == t->process && candidate->tid == a->extra)) {
        target = candidate;
        break;
      }
    }
    if (!target || (o && o->signalled))
      a->error = 6;
    else if (!security_same(t->process,target->process) || !w32_handle_access(t,a->handle,1))
      a->error=5;
    else if (target->process->personality != PROC_WIN32)
      a->error = 120;
    else {
      target->w32->terminate_code = a->value;
      target->w32->terminate_requested = true;
      target->w32->suspend = 0;
      /* Same-process admission reports the victim TID so the caller's
       * in-process USER can release that thread's state; the victim exits at
       * its next user return and never executes user code again. */
      a->result = target->process == t->process ? target->tid : 0;
      proc_interrupt(target);
      w32_changed_wake();
    }
  } else if (a->action == W32_S_THREAD_PRIORITY ||
             (a->action == W32_S_QUERY_PRIORITY && a->value == 1)) {
    struct w32_object *o = w32_lookup(t, a->handle, W32_OBJ_THREAD);
    struct proc_thread *target = 0;
    for (unsigned i = 0; o && i < CIUKI_THREAD_MAX; i++) {
      struct proc_thread *v = proc_thread_slot(i);
      if (v && v->w32 && v->w32->identity == o) {
        target = v;
        break;
      }
    }
    if (!target)
      a->error = 6;
    else if (!security_same(t->process,target->process)) a->error=5;
    else if (a->action == W32_S_QUERY_PRIORITY ?
        (!w32_handle_access(t,a->handle,0x40u)&&!w32_handle_access(t,a->handle,0x800u)) :
        !w32_handle_access(t,a->handle,0x20u)) a->error=5;
    else if (a->action == W32_S_QUERY_PRIORITY)
      a->result = (uint32_t)target->w32->relative_priority;
    else if (proc_priority_win32(target->process->w32->priority_class,
                                 (int32_t)a->value, false) < 0)
      a->error = 87;
    else {
      target->w32->relative_priority = (int32_t)a->value;
      priority_apply(target);
    }
  } else if (a->action == W32_S_PROCESS_PRIORITY ||
             a->action == W32_S_QUERY_PRIORITY) {
    struct w32_object *o = w32_lookup(t, a->handle, W32_OBJ_PROCESS);
    struct process *p = o ? proc_find(o->id) : 0;
    if (!p || !p->w32 || o->signalled)
      a->error = 6;
    else if (!security_same(t->process,p)) a->error=5;
    else if (a->action == W32_S_QUERY_PRIORITY ?
        (!w32_handle_access(t,a->handle,0x400u)&&!w32_handle_access(t,a->handle,0x1000u)) :
        !w32_handle_access(t,a->handle,0x200u)) a->error=5;
    else if (a->action == W32_S_QUERY_PRIORITY)
      a->result = p->w32->priority_class;
    else if (a->value!=0x100 && proc_priority_win32(a->value, 0, false) < 0)
      a->error = 87;
    else {
      p->w32->priority_class = a->value==0x100 ? 0x80 : a->value;
      if (a->value==0x100) klog("[win32] start pid=%u prio=realtime→high",p->pid);
      for (unsigned i = 0; i < CIUKI_THREAD_MAX; i++) {
        struct proc_thread *v = proc_thread_slot(i);
        if (v && v->process == p)
          priority_apply(v);
      }
    }
  } else if (a->action == W32_S_HANDLES)
    handles_call(t, a);
  else
    a->error = 120;
  return 0;
}
