/* SPDX-License-Identifier: MIT */
#include "internal.h"
/* Unicode's Microsoft CP1252 mapping; undefined C1 slots preserve their
 * code points, matching the ANSI facade's conversion table. */
uint8_t w16ui_ansi(uint16_t c) {
    static const uint16_t cp1252[]={0x20ac,0x81,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,
        0x2c6,0x2030,0x160,0x2039,0x152,0x8d,0x17d,0x8f,0x90,0x2018,0x2019,0x201c,
        0x201d,0x2022,0x2013,0x2014,0x2dc,0x2122,0x161,0x203a,0x153,0x9d,0x17e,0x178};
    if(c<128 || (c>=160 && c<256))return (uint8_t)c;
    for(unsigned i=0;i<32;i++)if(cp1252[i]==c)return (uint8_t)(128+i);
    return '?';
}

static void zero(void *p, uint32_t n) {
    uint8_t *b = p;
    while (n--) *b++ = 0;
}
int w16ui_fail(struct w16ui *c, uint32_t error, const char *reason) {
    c->error = error;
    c->reason = reason;
    if (c->ops.diagnostic) c->ops.diagnostic(c->opaque, reason, error);
    return 0;
}
void w16ui_init(struct w16ui *c, const struct w16ui_ops *ops, void *opaque, uint32_t owner) {
    zero(c, sizeof(*c));
    if (ops) c->ops = *ops;
    c->opaque = opaque;
    c->owner = owner;
}
int w16ui_handle32(struct w16ui *c, unsigned kind, uint16_t guest, uintptr_t *native) {
    if (c->dying) return w16ui_fail(c, W16UI_INVALID_HANDLE, "win16-group-dying");
    if (!guest) { *native = 0; return 1; }
    if (kind == W16UI_INSTANCE || kind == W16UI_TASK) {
        if (c->ops.identity32 && c->ops.identity32(c->opaque,kind,guest,native)) return 1;
        return w16ui_fail(c,6,"win16-runtime-identity-unbound-or-stale");
    }
    if (kind == W16UI_WINDOW && guest == 0xffff) { *native = 0xffff; return 1; }
    if (guest >= W16UI_HANDLES || c->handles[guest].used != 1 ||
        c->handles[guest].kind != kind || (!c->group_handles && c->handles[guest].owner != c->owner))
        return w16ui_fail(c, W16UI_INVALID_HANDLE, "win16-handle-type-or-lifetime");
    *native = c->handles[guest].native;
    return 1;
}
/* fx-is5win16: a window handle passed to a USER call. Wine 10.0
 * user.exe16 expands any 16-bit HWND (WIN_Handle32/HWND_32) and lets USER32
 * fail a handle that names no window: IsWindow16 returns FALSE, the other
 * calls their failure value. A destroyed or never-created guest window
 * therefore becomes a native handle no window has (window ids are never
 * reused: w32srv wr_new_id; values with bit 31 set are never ids and none
 * of them is HWND_BROADCAST/TOPMOST/NOTOPMOST/MESSAGE). The bridge's own
 * identity checks keep using the strict w16ui_handle32. */
int w16ui_window32(struct w16ui *c, uint16_t guest, uintptr_t *native) {
    if (c->dying) return w16ui_fail(c, W16UI_INVALID_HANDLE, "win16-group-dying");
    if (guest < W16UI_HANDLES && c->handles[guest].used == 1 && c->handles[guest].kind == W16UI_WINDOW &&
        !c->group_handles && c->handles[guest].owner != c->owner)
        return w16ui_fail(c, W16UI_INVALID_HANDLE, "win16-handle-type-or-lifetime");
    if (!guest || guest == 0xffff || (guest < W16UI_HANDLES && c->handles[guest].used == 1 && c->handles[guest].kind == W16UI_WINDOW))
        return w16ui_handle32(c, W16UI_WINDOW, guest, native);
    *native = guest < W16UI_HANDLES && c->handles[guest].used == 2 && c->handles[guest].kind == W16UI_WINDOW &&
              c->handles[guest].native < 0x80000000u ? c->handles[guest].native : 0x80000000u | guest;
    return 1;
}
int w16ui_handle16(struct w16ui *c, unsigned kind, uintptr_t native, uint16_t *guest) {
    if (c->dying) return w16ui_fail(c, W16UI_INVALID_HANDLE, "win16-group-dying");
    if (!native) { *guest = 0; return 1; }
    if (kind == W16UI_INSTANCE || kind == W16UI_TASK) {
        if (c->ops.identity16 && c->ops.identity16(c->opaque,kind,native,guest)) return 1;
        return w16ui_fail(c,6,"win16-runtime-identity-unbound-or-stale");
    }
    if (kind == W16UI_WINDOW && native == 0xffff) { *guest = 0xffff; return 1; }
    for (unsigned i = 1; i < W16UI_HANDLES; i++)
        if (c->handles[i].used == 1 && c->handles[i].kind == kind &&
            c->handles[i].native == native && (c->group_handles || c->handles[i].owner == c->owner)) {
            *guest = (uint16_t)i;
            return 1;
        }
    /* fx-inst-win16: a device context or GDI object the program has already
     * released gives its index to the new one. Windows and Wine (10.0 gdi.exe16, handles from a free list) reuse
     * them all the time; an InstallShield 3 progress bar takes a DC and four objects for each of its thousands of
     * updates, and the indices it would burn starve the window handles. Window, menu and instance handles keep
     * the no-reuse rule above. */
    if (kind == W16UI_DC || kind == W16UI_GDI) {
        for (unsigned i = kind == W16UI_GDI ? 32u : 1u; i < W16UI_HANDLES; i++)
            if (c->handles[i].used == 2 && c->handles[i].kind == kind && c->handles[i].owner == c->owner) {
                c->handles[i] = (struct w16ui_handle){native, c->owner, (uint16_t)kind, 1, 0, 0};
                *guest = (uint16_t)i;
                return 1;
            }
    }
    /* No index reuse until host teardown: a stale guest handle cannot alias
     * a newly created window/object after destruction. */
    /* Low brush values are COLOR_*+1 in a WNDCLASS background field. */
    for (unsigned i = kind == W16UI_GDI || kind == W16UI_WINDOW ? 32u : 1u; i < W16UI_HANDLES; i++) if (!c->handles[i].used) {
        c->handles[i] = (struct w16ui_handle){native, c->owner, (uint16_t)kind, 1, 0, 0};
        *guest = (uint16_t)i;
        return 1;
    }
    /* fx-inst-win16: destroying a dialog or a window natively destroys its children, whose guest handles the
     * bridge was never told about (the guest destroyed one window). Native window ids are never reused, so a
     * window handle whose native window no longer exists is dead for good: retire those entries first. */
    if (c->ops.resolve) {
        uintptr_t exists = c->ops.resolve(c->opaque, "user32.dll", "IsWindow");
        for (unsigned i = 32; exists && i < W16UI_HANDLES; i++)
            if (c->handles[i].used == 1 && c->handles[i].kind == W16UI_WINDOW && c->handles[i].native &&
                !((int (W32API *)(uintptr_t))exists)(c->handles[i].native)) {
                c->handles[i].used = 2;
                c->handles[i].native = 0;
                c->handles[i].forgotten = ++c->forgotten_next;
            }
        for (unsigned i = kind == W16UI_GDI || kind == W16UI_WINDOW ? 32u : 1u; i < W16UI_HANDLES; i++) if (!c->handles[i].used) {
            c->handles[i] = (struct w16ui_handle){native, c->owner, (uint16_t)kind, 1, 0, 0};
            *guest = (uint16_t)i;
            return 1;
        }
    }
    /* fx-inst-win16: the table is full and no entry was never used. A long installer (ACME creates and destroys
     * hundreds of dialogs, each with dozens of controls) retires more handles than the table holds, so the
     * entry retired the longest ago is reused: that keeps a stale guest handle from aliasing a new object for
     * as many creations as the table has slots, instead of failing every later USER call. */
    unsigned oldest = 0;
    for (unsigned i = kind == W16UI_GDI || kind == W16UI_WINDOW ? 32u : 1u; i < W16UI_HANDLES; i++)
        if (c->handles[i].used == 2 && (!oldest || c->handles[i].forgotten < c->handles[oldest].forgotten)) oldest = i;
    if (oldest) {
        c->handles[oldest] = (struct w16ui_handle){native, c->owner, (uint16_t)kind, 1, 0, 0};
        *guest = (uint16_t)oldest;
        return 1;
    }
    return w16ui_fail(c, W16UI_NO_MEMORY, "win16-handle-table-full");
}
int w16ui_forget(struct w16ui *c, unsigned kind, uint16_t guest) {
    uintptr_t ignored;
    if (!guest || !w16ui_handle32(c, kind, guest, &ignored)) return 0;
    if (guest >= W16UI_HANDLES) return w16ui_fail(c, W16UI_INVALID_HANDLE, "win16-pseudo-handle");
    c->handles[guest].used = 2;
    c->handles[guest].native = 0;
    c->handles[guest].forgotten = ++c->forgotten_next;
    return 1;
}
int w16ui_callback32(struct w16ui *c, uint32_t farproc, uint16_t instance, uintptr_t *native) {
    return w16ui_callback32_as(c,farproc,instance,W16UI_PROC_WINDOW,native);
}
int w16ui_callback32_as(struct w16ui *c,uint32_t farproc,uint16_t instance,unsigned kind,uintptr_t *native) {
    if (c->dying) return w16ui_fail(c, W16UI_INVALID_HANDLE, "win16-callback-revoked");
    if (!farproc) { *native = 0; return 1; }
    for (unsigned i = 0; i < W16UI_CALLBACKS; i++) {
        struct w16ui_callback *p = &c->callbacks[i];
        /* fx-accmisc: a W16NAT stub (used 2, w16ui_callback16) is a native procedure
         * given to 16-bit code. Coming back it is that native procedure again, whatever
         * kind or instance the 16-bit side names it under (Wine 10.0 user.exe16
         * message.c WINPROC_AllocProc16: a thunk of a 32-bit proc maps back to it).
         * USER32's caret blink TIMERPROC reaches a Win16 GetMessage as a stub in a
         * WM_TIMER lParam; DispatchMessage asks for a TIMER procedure. A new relay
         * into the stub would run W16NAT with the timer's dwTime as lParam. */
        if (p->used == 2 && p->farproc == farproc && p->owner == c->owner) {
            *native = p->native;
            return 1;
        }
        if (p->used && p->farproc == farproc && p->instance == instance && p->owner == c->owner && p->procedure_kind==kind) {
            *native = p->native;
            return 1;
        }
    }
    if ((!c->ops.callback_typed && (!c->ops.callback || kind!=W16UI_PROC_WINDOW)) || !c->ops.revoke)
        return w16ui_fail(c, W16UI_UNSUPPORTED, "win16-runtime-callback-unbound");
    for (unsigned i = 0; i < W16UI_CALLBACKS; i++) if (!c->callbacks[i].used) {
        uintptr_t value = 0;
        int ok=c->ops.callback_typed?c->ops.callback_typed(c->opaque,farproc,instance,kind,&value):
            c->ops.callback(c->opaque,farproc,instance,&value);
        if (!ok || !value)
            return w16ui_fail(c, W16UI_BAD_POINTER, "win16-callback-selector");
        c->callbacks[i] = (struct w16ui_callback){farproc, value, c->owner, instance, 1,(uint16_t)kind};
        *native = value;
        return 1;
    }
    return w16ui_fail(c, W16UI_NO_MEMORY, "win16-callback-table-full");
}
/* fx-accmisc: the native procedure a 16-bit far pointer already names (a W16NAT stub,
 * or a relay of this owner of any kind or instance); never makes one, never fails. */
int w16ui_callback_known(struct w16ui *c, uint32_t farproc, uintptr_t *native) {
    if (c->dying || !farproc) return 0;
    for (unsigned i = 0; i < W16UI_CALLBACKS; i++)
        if (c->callbacks[i].used && c->callbacks[i].farproc == farproc && c->callbacks[i].owner == c->owner) {
            *native = c->callbacks[i].native;
            return 1;
        }
    return 0;
}
int w16ui_callback16(struct w16ui *c, uintptr_t native, uint32_t *farproc) {
    if (!native) { *farproc = 0; return 1; }
    if (c->dying) return w16ui_fail(c, W16UI_INVALID_HANDLE, "win16-callback-revoked");
    for (unsigned i = 0; i < W16UI_CALLBACKS; i++)
        if (c->callbacks[i].used && c->callbacks[i].native == native && c->callbacks[i].owner == c->owner) {
            *farproc = c->callbacks[i].farproc;
            return 1;
        }
    if (c->ops.stub16 && c->ops.free_stub16) {
        for (unsigned i = 0; i < W16UI_CALLBACKS; i++) if (!c->callbacks[i].used) {
            uint32_t stub = 0;
            if (!c->ops.stub16(c->opaque,native,&stub) || !stub)
                return w16ui_fail(c,8,"win16-native-procedure-stub-allocation");
            c->callbacks[i] = (struct w16ui_callback){stub,native,c->owner,0,2,W16UI_PROC_WINDOW};
            *farproc = stub;
            return 1;
        }
        return w16ui_fail(c,8,"win16-callback-table-full");
    }
    return w16ui_fail(c, W16UI_UNSUPPORTED, "win16-native-procedure-stub-unbound");
}
/* fx-inst-win16: inst16.c (DDEML callbacks, hooks) registers its per-bridge cleanup here when it first
 * holds state, so the small unit builds of core.c need not link it. */
void (*w16ui_inst16_shutdown_hook)(struct w16ui *);
void (*w16ui_win98_shutdown_hook)(struct w16ui *);   /* fx-win16beta: win98api.c, the same way */
void (*w16ui_ole1_shutdown_hook)(struct w16ui *);    /* fx-win16beta: ole1.c (OLECLI/OLESVR records) */
void (*w16ui_comm_shutdown_hook)(struct w16ui *);    /* fx-win16beta: comm16.c (open ports, notifier threads) */
void (*w16ui_win31_shutdown_hook)(struct w16ui *);   /* fx-win16beta round 2: win31api.c (installable-driver list) */
/* fx-win16beta: comm16.c sets it when a 16-bit comm event block exists; runtime_adapter.c calls it before every
 * 16-bit call, so the event words stay current as COMM.DRV's interrupt handler keeps them. */
int (*w16ui_comm_poll_hook)(struct w16ui *);
void w16ui_shutdown(struct w16ui *c) {
    if (c->dying) return;
    c->dying = 1;
    w16ui_dde_shutdown(c);
    if (w16ui_inst16_shutdown_hook) w16ui_inst16_shutdown_hook(c);
    if (w16ui_win98_shutdown_hook) w16ui_win98_shutdown_hook(c);
    if (w16ui_ole1_shutdown_hook) w16ui_ole1_shutdown_hook(c);
    if (w16ui_comm_shutdown_hook) w16ui_comm_shutdown_hook(c);
    if (w16ui_win31_shutdown_hook) w16ui_win31_shutdown_hook(c);
    /* Revoke entry before cancellation/removal of windows by the runtime.
     * No guest callback, WEP or destructor runs on forced teardown. */
    for (unsigned i = 0; i < W16UI_CALLBACKS; i++) if (c->callbacks[i].used) {
        if (c->callbacks[i].used == 1) c->ops.revoke(c->opaque, c->callbacks[i].native);
        else c->ops.free_stub16(c->opaque,c->callbacks[i].farproc);
        c->callbacks[i].used = 0;
    }
    for (unsigned i = 1; i < W16UI_HANDLES; i++) {
        c->handles[i].native = 0;
        c->handles[i].used = 2;
    }
}
