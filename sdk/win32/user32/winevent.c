/* WinEvents (Windows 98 USER with Active Accessibility): SetWinEventHook,
 * UnhookWinEvent, NotifyWinEvent, IsWinEventHookInstalled, and the events
 * USER itself raises (window create/destroy/show/hide/name/location, focus,
 * foreground, menu start/end and popup start/end).
 * References: Microsoft "SetWinEventHook", "WinEventProc", "NotifyWinEvent",
 * "Event Constants"; Wine 10.0 dlls/win32u/hook.c (NtUserSetWinEventHook,
 * NtUserNotifyWinEvent) and dlls/user32/tests/msg.c (event order).
 * The desktop brokers publications across authenticated connections. Hooks
 * are filtered locally; out-of-context callbacks run from message retrieval
 * on the registering thread, in publication order.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"

typedef void(W32API *u32_wineventproc)(HANDLE, DWORD, HWND, LONG, LONG, DWORD, DWORD);
#define WINEVENT_SKIPOWNTHREAD 1u
#define WINEVENT_SKIPOWNPROCESS 2u
#define WINEVENT_INCONTEXT 4u
static struct winevent_hook {
  DWORD id, min, max, pid, tid, flags, owner_tid;
  u32_wineventproc proc;
} hooks[32];
static DWORD serial;
struct event_delivery {
  struct event_delivery *next;
  DWORD hook, owner;
  uint32_t event[7];
};
static struct event_delivery *pending, *pending_tail;
static UINT pending_count;
/* fx-t23logs X1: what the desktop last said about subscribers anywhere
 * (DESK_ACCESS_LISTENERS, apps/desktop/protocol.h). Windows calls no WinEvent
 * hook when none is installed (Wine 10.0 dlls/win32u/hook.c:
 * NtUserNotifyWinEvent returns when is_hooked(WH_WINEVENT) is false, and
 * is_hooked answers TRUE while the shared count cannot be read). A new
 * connection publishes until the desktop has told it (UNKNOWN). */
enum { LISTENERS_UNKNOWN, LISTENERS_NONE, LISTENERS_SOME };
static UINT listeners;
void u32_winevent_listeners(int listening) {
  listeners = listening < 0 ? LISTENERS_UNKNOWN : listening ? LISTENERS_SOME : LISTENERS_NONE;
}
static BOOL subscribe(BOOL enabled) {
  uint8_t data[4]; desk_put32(data,enabled);
  return u32_wire(0,DESK_ACCESS_SUBSCRIBE,data,4,-1);
}
void u32_winevent_reconnect(void) {
  for(UINT i=0;i<32;i++)if(hooks[i].id) {(void)subscribe(1);break;}
}
void u32_winevent_receive(const uint32_t *event) {
  for (UINT i=0;i<32;i++) {
    struct winevent_hook *k=&hooks[i];
    if (!k->id || event[0]<k->min || event[0]>k->max ||
        (k->pid && k->pid!=event[6]) || (k->tid && k->tid!=event[4]) ||
        ((k->flags&WINEVENT_SKIPOWNTHREAD) && k->owner_tid==event[4] && event[6]==u32_pid()) ||
        ((k->flags&WINEVENT_SKIPOWNPROCESS) && event[6]==u32_pid()) ||
        ((k->flags&WINEVENT_INCONTEXT) && event[6]==u32_pid())) continue;
    if (pending_count>=4096) { u32_fail(1816); return; }
    struct event_delivery *d=u32_alloc(sizeof(*d));
    if (!d) { u32_fail(8); return; }
    *d=(struct event_delivery){.hook=k->id,.owner=k->owner_tid};
    w32_copy(d->event,event,sizeof(d->event));
    if(pending_tail)pending_tail->next=d;else pending=d;
    pending_tail=d; pending_count++;
    /* Wake the owner's kernel queue even if it was waiting in GetMessage. */
    PostThreadMessageA(k->owner_tid,WM_NULL,0,0);
  }
}
void u32_winevent_dispatch(void) {
  struct u32_thread *thread=u32_thread();
  if (!thread || thread->winevent_depth) return;
  struct event_delivery **at=&pending;
  while (*at) {
    struct event_delivery *d=*at;
    if (d->owner!=u32_tid()) { at=&d->next; continue; }
    *at=d->next;
    if (pending_tail==d) {
      pending_tail=0;
      for(struct event_delivery *e=pending;e;e=e->next)pending_tail=e;
    }
    pending_count--;
    uint32_t event[7]; w32_copy(event,d->event,sizeof(event)); DWORD hook=d->hook;
    u32_free(d);
    for(UINT i=0;i<32;i++) if(hooks[i].id==hook) {
      struct winevent_hook k=hooks[i];
      thread->winevent_depth++;
      UINT saved=u32_suspend();
      k.proc((HANDLE)(uintptr_t)hook,event[0],(HWND)(uintptr_t)event[1],
          (LONG)event[2],(LONG)event[3],event[4],event[5]);
      u32_resume(saved);
      thread->winevent_depth--;
      break;
    }
    at=&pending;
  }
}

/* Microsoft UnhookWinEvent: thread exit automatically removes its hooks.
 * Abandoned-thread cleanup must never invoke an application callback. */
void u32_winevent_cleanup(DWORD tid) {
  BOOL removed=0, any=0;
  for (UINT i=0;i<32;i++) {
    if(hooks[i].id && (!tid || hooks[i].owner_tid==tid)) {
      w32_fill(&hooks[i],0,sizeof(hooks[i])); removed=1;
    }
    any|=!!hooks[i].id;
  }
  struct event_delivery **at=&pending;
  pending_tail=0;
  while(*at) {
    struct event_delivery *d=*at;
    if(!tid || d->owner==tid) { *at=d->next;u32_free(d);pending_count--; }
    else { pending_tail=d;at=&d->next; }
  }
  if(removed && !any && tid && !u32_exiting)(void)subscribe(0);
}

HANDLE W32API SetWinEventHook(DWORD min, DWORD max, HINSTANCE module, u32_wineventproc proc,
                              DWORD pid, DWORD tid, DWORD flags) {
  U32_GUARD;
  /* Microsoft: ERROR_INVALID_HOOK_FILTER for an inverted range, and an
   * in-context hook needs its module (ERROR_HOOK_NEEDS_HMOD). */
  if (!proc || min > max || (flags&~7u)) {
    u32_fail(!proc ? 1427 /* ERROR_INVALID_FILTER_PROC */ : 1426 /* ERROR_INVALID_HOOK_FILTER */);
    return 0;
  }
  if ((flags & WINEVENT_INCONTEXT) && !module) {
    u32_fail(1428 /* ERROR_HOOK_NEEDS_HMOD */);
    return 0;
  }
  for (UINT i = 0; i < 32; i++)
    if (!hooks[i].id) {
      if (!++serial)
        ++serial;
      if (!subscribe(1)) return 0;
      hooks[i] = (struct winevent_hook){serial, min, max, pid, tid, flags, u32_tid(), proc};
      return (HANDLE)(uintptr_t)serial;
    }
  u32_fail(8);
  return 0;
}
BOOL W32API UnhookWinEvent(HANDLE h) {
  U32_GUARD;
  for (UINT i = 0; i < 32; i++)
    if (hooks[i].id && hooks[i].id == U32_PTR(h)) {
      if(hooks[i].owner_tid!=u32_tid()) return u32_fail(6);
      DWORD removed=hooks[i].id;
      w32_fill(&hooks[i], 0, sizeof(hooks[i]));
      struct event_delivery **at=&pending;
      pending_tail=0;
      while (*at) {
        struct event_delivery *d=*at;
        if(d->hook==removed) { *at=d->next;u32_free(d);pending_count--; }
        else {pending_tail=d;at=&d->next;}
      }
      BOOL any=0;for(UINT j=0;j<32;j++)any|=!!hooks[j].id;
      if(!any)(void)subscribe(0);
      return 1;
    }
  return u32_fail(6 /* ERROR_INVALID_HANDLE */);
}
BOOL W32API IsWinEventHookInstalled(DWORD event) {
  /* Microsoft permits false positives, never false negatives. Subscribers
   * live in other processes too; the local hook array cannot rule them out,
   * the desktop's DESK_ACCESS_LISTENERS can (fx-t23logs X1): FALSE only when
   * it said nobody subscribes, exactly when NotifyWinEvent would reach no
   * hook. The event number is not filtered: Wine 10.0 is_hooked counts hooks,
   * not their ranges. */
  U32_GUARD;
  (void)event;
  if (listeners != LISTENERS_NONE) return 1;
  for (UINT i = 0; i < 32; i++) if (hooks[i].id) return 1;
  return 0;
}
void W32API NotifyWinEvent(DWORD event, HWND h, LONG object, LONG child) {
  U32_GUARD;
  struct u32_thread *thread=u32_thread();
  if (!event || !thread || thread->winevent_depth > 8)
    return;
  DWORD pid=u32_pid(),tid=u32_tid();
  DWORD time = u32_ticks();
  /* fx-t23logs X1: no publication while the desktop says nobody subscribes
   * (Wine 10.0 NtUserNotifyWinEvent: is_hooked(WH_WINEVENT) before the
   * server request). This process's in-context hooks still run below. */
  if (listeners != LISTENERS_NONE) {
    uint8_t data[28]; uint32_t values[]={event,U32_PTR(h),(DWORD)object,(DWORD)child,tid,time,0};
    for(UINT i=0;i<7;i++)desk_put32(data+4*i,values[i]);
    (void)u32_wire(0,DESK_ACCESS_PUBLISH,data,sizeof(data),-1);
  }
  thread->winevent_depth++;
  for (UINT i = 0; i < 32; i++) {
    struct winevent_hook k = hooks[i];
    if (!k.id || !(k.flags&WINEVENT_INCONTEXT) || event < k.min || event > k.max || (k.pid && k.pid != pid) || (k.tid && k.tid != tid) ||
        ((k.flags & WINEVENT_SKIPOWNTHREAD) && k.owner_tid == tid) ||
        (k.flags & WINEVENT_SKIPOWNPROCESS))
      continue;
    UINT saved=u32_suspend();
    k.proc((HANDLE)(uintptr_t)k.id, event, h, object, child, tid, time);
    u32_resume(saved);
  }
  thread->winevent_depth--;
}
/* USER's own events (Microsoft "Event Constants"): OBJID_WINDOW (0) with
 * CHILDID_SELF (0) for windows; menus use OBJID_MENU/OBJID_SYSMENU and the
 * popup's OBJID_CLIENT. */
void u32_winevent(DWORD event, HWND h, LONG object) {
  DWORD saved=GetLastError();
  NotifyWinEvent(event,h,object,0);
  SetLastError(saved);
}
