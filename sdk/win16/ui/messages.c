/* Typed Win16 -> ANSI USER messages. SPDX-License-Identifier: MIT */
#include "internal.h"

static uint16_t low(uintptr_t v) { return (uint16_t)v; }
static uint16_t high(uintptr_t v) { return (uint16_t)(v >> 16); }
static uint32_t pair(uint16_t a, uint16_t b) { return a | ((uint32_t)b << 16); }
static const uint16_t first16[] = {0x400,0x400,0x400,0x401,0x400,0x400,0x401};
static const uint16_t last16[] = {0x404,0x401,0x422,0x423,0x418,0x404,0x423};
static const uint16_t first32[] = {0xf0,0x170,0xb0,0x180,0x140,0xe0,0x180};
uint16_t w16ui_control32(const struct w16ui *c, uintptr_t proc, uint16_t m) {
    for (unsigned i = 0; i < W16UI_CONTROLS; i++)
        if (proc && proc == c->controls[i] && m >= first16[i] && m <= last16[i])
            return (uint16_t)(m-first16[i]+first32[i]);
    return m;
}
uint16_t w16ui_control16(uint16_t m) {
    if(m==0xe6)return 0x402;
    for (unsigned i = 0; i < W16UI_CONTROLS; i++)
        if (m >= first32[i] && m <= first32[i]+last16[i]-first16[i])
            return (uint16_t)(m-first32[i]+first16[i]);
    return m;
}
unsigned w16ui_message_class(uint16_t m) {
    switch (m) {
#define W16_MESSAGE(name, number, kind) case number: return W16UI_##kind;
#include "messages.inc"
#undef W16_MESSAGE
    default:
        if ((m >= 0x400 && m < 0x8000) || m >= 0xc000) return W16UI_PRIVATE;
        return W16UI_UNKNOWN;
    }
}
/* win16fix: 0 for a message 16-bit code never receives (a listed Win32-only message
 * carrying a 32-bit pointer or structure, or a number above 16 bits): GetMessage16 and
 * PeekMessage16 pass over it, as Windows never queues such a message for a Win16 task. */
int w16ui_deliverable16(unsigned message) {
    if (message > 0xffffu) return 0;
    return w16ui_message_class((uint16_t)message) != W16UI_DROP || w16ui_control16((uint16_t)message) != message;
}
static int read_guest(struct w16ui *c, uint32_t p, void *out, uint32_t n) {
    if (!p || n > 65536u-(p&0xffffu) || !c->ops.read ||
        !c->ops.read(c->opaque,p,out,n))
        return w16ui_fail(c,W16UI_BAD_POINTER,"win16-message-read");
    return 1;
}
static int write_guest(struct w16ui *c, uint32_t p, const void *in, uint32_t n) {
    if (!p || n > 65536u-(p&0xffffu) || !c->ops.write ||
        !c->ops.write(c->opaque,p,in,n))
        return w16ui_fail(c,W16UI_BAD_POINTER,"win16-message-write");
    return 1;
}
static void *block(struct w16ui *c, struct w16ui_scope *s, uint32_t n) {
    if (!n) n = 1;
    /* Native records are wider than their guest representation. Reserve
     * bounded metadata expansion in addition to the 64 KiB payload. */
    uint32_t limit=s->copy_limit?s->copy_limit:W16UI_COPY_LIMIT+1024u;
    if (s->block_count == 16 || s->copied>limit || n > limit-s->copied ||
        !c->ops.allocate || !c->ops.release) {
        w16ui_fail(c,W16UI_NO_MEMORY,"win16-message-copy-limit");
        return 0;
    }
    void *p = c->ops.allocate(c->opaque,n);
    if (!p) { w16ui_fail(c,W16UI_NO_MEMORY,"win16-message-allocation"); return 0; }
    uint8_t *b = p;
    for (unsigned i = 0; i < n; i++) b[i] = 0;
    s->blocks[s->block_count++] = p;
    s->copied += n;
    c->copies += n;
    return p;
}
static void *string(struct w16ui *c, struct w16ui_scope *s, uint32_t farptr, int atom) {
    if (!farptr || (atom && !(farptr>>16))) return (void *)(uintptr_t)farptr;
    uint32_t limit = 65536u-(farptr&0xffffu), n = 0;
    uint8_t b;
    do {
        if (n == limit || n == W16UI_COPY_LIMIT || !read_guest(c,farptr+n,&b,1)) {
            w16ui_fail(c,W16UI_BAD_POINTER,"win16-string-unterminated");
            return 0;
        }
        n++;
    } while (b);
    void *p = block(c,s,n);
    if (!p || !read_guest(c,farptr,p,n)) return 0;
    return p;
}
void *w16ui_scope_block(struct w16ui *c, struct w16ui_scope *s, uint32_t n) { return block(c,s,n); }
void *w16ui_scope_string(struct w16ui *c, struct w16ui_scope *s, uint32_t p, int atom) { return string(c,s,p,atom); }
static int record(struct w16ui *c, struct w16ui_scope *s, unsigned kind, uint32_t farptr, int copyback) {
    uint8_t guest[64];
    uint32_t n = w16ui_record_size16(kind);
    void *native = block(c,s,w16ui_record_size32(kind));
    if (!n || n > sizeof(guest) || !native || !read_guest(c,farptr,guest,n) ||
        !w16ui_record32(c,kind,guest,native)) return 0;
    s->primary = native;
    s->call.lparam = (LPARAM)native;
    if (copyback) { s->copy_far = farptr; s->copy_bytes = n; s->record = kind+1; }
    return 1;
}
static int mapped(struct w16ui *c, unsigned kind, uintptr_t *v) {
    return w16ui_handle32(c,kind,(uint16_t)*v,v);
}
void w16ui_cancel(struct w16ui *c, struct w16ui_scope *s) {
    if (!s->active) return;
    while(s->native_global_count) {
        uintptr_t h=s->native_globals[--s->native_global_count].handle;
        typedef int (W32API *unlock_fn)(HANDLE);
        typedef HANDLE (W32API *free_fn)(HANDLE);
        ((unlock_fn)s->native_global_unlock)((HANDLE)h);((free_fn)s->native_global_free)((HANDLE)h);
    }
    while (s->block_count) c->ops.release(c->opaque,s->blocks[--s->block_count]);
    c->copies -= s->copied;
    if(s->active==1)c->depth--;
    s->active = 0;
}
static int prepare(struct w16ui *c, struct w16ui_scope *s, uintptr_t procedure, int post) {
    struct w16ui_call *a = &s->call;
    uint16_t m = s->original.message, wp = s->original.wparam;
    uint32_t lp = s->original.lparam;
    uintptr_t h = s->original.hwnd;
    /* fx-inst-win16: the window of a message call (SendMessage, DefWindowProc, DispatchMessage, CallWindowProc) is
     * expanded as any 16-bit HWND (Wine 10.0 user.exe16 WIN_Handle32) and USER32 fails a handle that names no window:
     * the call returns 0. A window procedure that destroys its own window from WM_TIMER and then falls through to
     * DefWindowProc (the InstallShield 3 self-extractor's progress dialog) passes the handle just destroyed. */
    uint16_t guest_window = (uint16_t)h;
    if (!w16ui_window32(c,guest_window,&h)) return 0;
    if (!h && guest_window) h = 0x80000000u | guest_window;   /* a forgotten window: never the NULL of a thread message */
    a->hwnd = (HWND)h;
    a->message = w16ui_control32(c,procedure,m);
    a->wparam = wp;
    a->lparam = lp;
    if (a->message != m) {
        /* The TARGET procedure, rather than the window class, selected this
         * conversion. A subclass can forward to the saved control procedure. */
        m = (uint16_t)a->message;
        unsigned kind = W16UI_SCALAR;
        if (m == 0xbcu || m == 0xbdu) kind = W16UI_RETAINED;
        if (m == 0xd0u || m == 0xd1u) kind = W16UI_CALLBACK;
        if (m == 0xe3u || m == 0xb2u || m == 0xb3u || m == 0xb4u || m == 0x198u || m == 0x152u ||
            m == 0xc2u || m == 0xc4u || m == 0xcbu || m == 0x192u || m == 0x191u ||
            m == 0x180u || m == 0x181u || m == 0x189u || m == 0x18cu || m == 0x18du ||
            m == 0x18fu || m == 0x196u || m == 0x1a2u || m == 0x143u || m == 0x145u ||
            m == 0x148u || m == 0x14au || m == 0x14cu || m == 0x14du || m == 0x158u)
            kind = W16UI_POINTER;
        if (post && (kind == W16UI_POINTER || kind == W16UI_RETAINED || kind == W16UI_CALLBACK))
            return w16ui_fail(c,W16UI_SYNC_ONLY,"win16-post-control-pointer");
        if (kind == W16UI_RETAINED)
            return w16ui_fail(c,W16UI_UNSUPPORTED,"win16-edit-local-heap-unbound");
        if (kind == W16UI_CALLBACK) {
            if (m == 0xd1) { s->result_kind = 100; return 1; }
            uintptr_t proc;
            if (!w16ui_callback32_as(c,lp,0,m==0x113?W16UI_PROC_TIMER:W16UI_PROC_WORDBREAK,&proc)) return 0;
            a->lparam = (LPARAM)proc;
            return 1;
        }
        if (m == 0x170 || m == 0x171) {
            if (m == 0x170) {
                h = wp; if (!mapped(c,W16UI_ICON,&h)) return 0; a->wparam = h;
            }
            s->result_kind = W16UI_ICON;
        }
        if(m==0xe0)a->wparam=(WPARAM)(intptr_t)(int16_t)wp;
        else if(m==0xe2) {
            a->wparam=(WPARAM)(intptr_t)(int16_t)low(lp);
            a->lparam=(int16_t)high(lp);a->message=wp?0xe6:0xe2;
        } else if(m==0xe3) {
            int *range=block(c,s,2*sizeof(int));
            if(!range)return 0;
            s->primary=range;s->result_kind=107;
            a->wparam=(WPARAM)&range[0];a->lparam=(LPARAM)&range[1];return 1;
        }
        if(m==0x181 || m==0x186 || m==0x18c || m==0x18f || m==0x1a2 || m==0x14a || m==0x14c || m==0x14d || m==0x14e || m==0x158)
            a->wparam=(WPARAM)(intptr_t)(int16_t)wp;
        if (m == 0xb1) {
            a->wparam = low(lp) == 0xffff ? (WPARAM)-1 : low(lp);
            a->lparam = low(lp) == 0xffff ? 0 : high(lp);
        } else if (m == 0xb0) { a->wparam = 0; a->lparam = 0; }
        else if (m == 0xb6) { a->wparam = (WPARAM)(intptr_t)(int16_t)high(lp); a->lparam = (int16_t)low(lp); }
        else if (m == 0xbbu && wp == 0xffff) a->wparam = (WPARAM)-1;
        else if (m == 0xb2 || m == 0xb3 || m == 0xb4 || m == 0x198 || m == 0x152) {
            if (!lp) return 1;
            return record(c,s,W16UI_RECT,lp,m == 0xb2 || m == 0x198 || m == 0x152);
        } else if (m == 0xc2) {
            void *p = string(c,s,lp,0);
            if (lp && !p) return 0;
            a->lparam = (LPARAM)p;
        } else if (m == 0xc4) {
            uint16_t n;
            if (!read_guest(c,lp,&n,2)) return 0;
            if (n < 2) return w16ui_fail(c,87,"win16-edit-line-capacity");
            void *p = block(c,s,n);
            if (!p) return 0;
            ((uint16_t *)p)[0] = n;
            a->lparam = (LPARAM)p; s->primary = p; s->copy_far = lp; s->copy_bytes = n;
            s->result_kind = 103;
        } else if (m == 0xcbu || m == 0x192u || m == 0x191u) {
            if (wp > 32767u) return w16ui_fail(c,87,"win16-control-array-count");
            if (2u*wp > 65536u-(lp&0xffffu)) return w16ui_fail(c,487,"win16-control-array-range");
            uint16_t value;
            int *p = block(c,s,(uint32_t)wp*sizeof(int));
            if (!p) return 0;
            for (unsigned i = 0; i < wp; i++) {
                if (!read_guest(c,lp+2*i,&value,2)) return 0;
                p[i] = value;
            }
            a->lparam = (LPARAM)p;
            if (m == 0x191u) {
                s->primary = p; s->copy_far = lp; s->copy_bytes = 2u*wp; s->result_kind = 104;
            }
        } else if (kind == W16UI_POINTER) {
            /* LB/CB without HASSTRINGS carry item data, not string pointers. */
            if (!c->ops.window_style) return w16ui_fail(c,50,"win16-control-style-unbound");
            uint32_t style = c->ops.window_style(c->opaque,(uintptr_t)a->hwnd);
            int list = m >= 0x180, ownerdraw = (style & 0x30u) != 0;
            int strings = !ownerdraw || (style & (list?0x40u:0x200u));
            if (m == 0x189u || m == 0x148u) {
                uint32_t bytes = 4;
                if (strings) {
                    if (!c->ops.control_text_length) return w16ui_fail(c,50,"win16-control-output-needs-length-query");
                    int length = c->ops.control_text_length(c->opaque,(uintptr_t)a->hwnd,m+1,wp);
                    if (length < 0 || length >= 65535) return w16ui_fail(c,87,"win16-control-output-length");
                    bytes = (uint32_t)length+1;
                }
                if (!lp || bytes > 65536u-(lp&0xffffu)) return w16ui_fail(c,487,"win16-control-output-range");
                void *p = block(c,s,bytes);
                if (!p) return 0;
                a->lparam = (LPARAM)p; s->primary = p; s->copy_far = lp; s->copy_bytes = bytes;
                s->result_kind = strings?101:106;
                return 1;
            }
            if (strings) {
                void *p = string(c,s,lp,0);
                if (lp && !p) return 0;
                a->lparam = (LPARAM)p;
            }
        }
        return 1;
    }
    unsigned kind = w16ui_message_class(m);
    /* win16fix: a message number the table does not list goes to USER32 unchanged, wParam
     * zero-extended (Wine 10.0 dlls/user.exe16/message.c WINPROC_CallProc16To32A, "default:
     * ret = callback( hwnd32, msg, wParam, lParam, result, arg )"), so DefWindowProc16,
     * SendMessage16, PostMessage16 and CallWindowProc16 of it work as on Windows. A listed
     * Win32-only message (DROP: a 32-bit pointer or a structure 16-bit code cannot build) is
     * declined, not converted: the call returns 0 and the task goes on. Both were a fatal
     * "win16-message-unclassified-or-not-delivered" that ended the group. */
    if (kind == W16UI_DROP) { s->declined = 1; return 1; }
    if (kind == W16UI_UNKNOWN) return 1;
    /* WM_WININICHANGE (1Ah) carries the changed section name as a string; with a null
     * lParam (the usual broadcast of a WIN.INI edit, which Wise 16-bit and InstallShield
     * 3 post at the end of an installation) nothing needs to outlive the call. */
    if (post && (kind == W16UI_POINTER || kind == W16UI_RETAINED || kind == W16UI_CALLBACK) && !(m == 0x1a && lp == 0))
        return w16ui_fail(c,W16UI_SYNC_ONLY,"win16-post-synchronous-message");
    if (kind == W16UI_TRANSFER) return w16ui_dde32(c,&s->original,a,post);
    switch (m) {
    case 0x6: case 0x111: case 0x2e: case 0x2f:
        h = low(lp); if (!mapped(c,W16UI_WINDOW,&h)) return 0;
        a->wparam = pair(wp,high(lp)); a->lparam = (LPARAM)h; break;
    case 0x114: case 0x115:
        h = high(lp); if (!mapped(c,W16UI_WINDOW,&h)) return 0;
        a->wparam = pair(wp,low(lp)); a->lparam = (LPARAM)h; break;
    case 0x210:
        if (wp == 1 || wp == 2) {
            h = low(lp); if (!mapped(c,W16UI_WINDOW,&h)) return 0;
            a->wparam = pair(wp,high(lp)); a->lparam = (LPARAM)h;
        }
        break;
    case 0x120: case 0x11f:
        h = high(lp); if (!mapped(c,W16UI_MENU,&h)) return 0;
        if (m == 0x11f && (low(lp)&0x10) && low(lp) != 0xffff) {
            uintptr_t submenu;if(!w16ui_handle32(c,W16UI_MENU,wp,&submenu))return 0;
            if(!c->ops.resolve)return w16ui_fail(c,50,"win16-menu-resolver-unbound");
            typedef int (W32API *count_fn)(HMENU);
            typedef HMENU (W32API *sub_fn)(HMENU,int);
            uintptr_t count=c->ops.resolve(c->opaque,"user32.dll","GetMenuItemCount");
            uintptr_t sub=c->ops.resolve(c->opaque,"user32.dll","GetSubMenu");
            if(!count || !sub)return w16ui_fail(c,127,"win16-menu-native-export");
            int n=((count_fn)count)((HMENU)h),index=0;
            for(;index<n;index++)if((uintptr_t)((sub_fn)sub)((HMENU)h,index)==submenu)break;
            if(index==n || n<0)return w16ui_fail(c,6,"win16-menu-parent-mismatch");
            wp=(uint16_t)index;
        }
        a->wparam = pair(wp,low(lp)); a->lparam = (LPARAM)h; break;
    case 0x19:
        if (high(lp)>6) return w16ui_fail(c,50,"win16-ctlcolor-type");
        h = wp; if (!mapped(c,W16UI_DC,&h)) return 0; a->wparam = h;
        h = low(lp); if (!mapped(c,W16UI_WINDOW,&h)) return 0;
        a->message = 0x132+high(lp); a->lparam = (LPARAM)h; s->result_kind = W16UI_GDI; break;
    case 0x7: case 0x8: case 0x110: case 0x310: case 0x311: case 0x30d:
    case 0x221: case 0x223: case 0x224: case 0x225:
        h = wp; if (!mapped(c,W16UI_WINDOW,&h)) return 0; a->wparam = h;
        if (m == 0x30d) { h = lp; if (!mapped(c,W16UI_WINDOW,&h)) return 0; a->lparam = (LPARAM)h; }
        break;
    case 0x20: case 0x21:
        h = wp; if (!mapped(c,W16UI_WINDOW,&h)) return 0; a->wparam = h; break;
    case 0x14: case 0x27:
        h = wp; if (!mapped(c,W16UI_DC,&h)) return 0; a->wparam = h; break;
    case 0x85:
        if (wp > 1) { h = wp; if (!mapped(c,W16UI_GDI,&h)) return 0; a->wparam = h; } break;
    case 0x30:
        h = wp; if (!mapped(c,W16UI_GDI,&h)) return 0; a->wparam = h; break;
    case 0x31: s->result_kind = W16UI_GDI; break;
    case 0x37: s->result_kind = W16UI_ICON; break;
    case 0x116: case 0x117:
        h = wp; if (!mapped(c,W16UI_MENU,&h)) return 0; a->wparam = h; break;
    case 0x28:
        if (low(lp)) { h = wp; if (!mapped(c,W16UI_WINDOW,&h)) return 0; a->wparam = h; } break;
    case 0x1c:
        h = lp; if (!mapped(c,W16UI_TASK,&h)) return 0; a->lparam = (LPARAM)h; break;
    case 0x222:
        if (lp) {
            h = high(lp); if (!mapped(c,W16UI_WINDOW,&h)) return 0; a->wparam = h;
            h = low(lp); if (!mapped(c,W16UI_WINDOW,&h)) return 0; a->lparam = (LPARAM)h;
        } else { h = wp; if (!mapped(c,W16UI_WINDOW,&h)) return 0; a->wparam = h; }
        break;
    case 0x230:
        h = low(lp); if (!mapped(c,W16UI_MENU,&h)) return 0; a->wparam = h;
        h = high(lp); if (!mapped(c,W16UI_MENU,&h)) return 0; a->lparam = (LPARAM)h;
        a->message = wp ? 0x234 : 0x230; s->result_kind = W16UI_MENU; break;
    case 0x229: {
        BOOL *maximized = block(c,s,sizeof(BOOL));
        if (!maximized) return 0;
        s->primary = maximized; s->result_kind = 102; a->lparam = (LPARAM)maximized;
        break;
    }
    case 0x113:
        /* fx-accmisc: with an explicit procedure (CallWindowProc, DefWindowProc, a W16NAT
         * stub's native procedure) WM_TIMER's lParam is the receiver's data: a timer
         * procedure called as TimerProc(hwnd,WM_TIMER,idTimer,dwTime) gets the time, which
         * names no procedure. It stays unchanged unless it names one the bridge already
         * holds (Wine 10.0 user.exe16 message.c WINPROC_CallProc16To32A passes WM_TIMER
         * through). Only DispatchMessage and a sent/posted WM_TIMER, where USER calls
         * lParam (DispatchMessageA), need a native procedure made for it. */
        if (lp && procedure) {
            uintptr_t known;
            if (w16ui_callback_known(c,lp,&known)) a->lparam = (LPARAM)known;
        } else if (lp) {
            uintptr_t proc;
            if (!w16ui_callback32_as(c,lp,0,m==0x113?W16UI_PROC_TIMER:W16UI_PROC_WORDBREAK,&proc)) return 0;
            a->lparam = (LPARAM)proc;
        }
        break;
    case 0xc: case 0x1a: case 0x1b: {
        void *p = string(c,s,lp,0);
        if (lp && !p) return 0;
        a->lparam = (LPARAM)p; break;
    }
    case 0xd: case 0x30c: {
        if (!wp) { a->lparam = 0; break; }
        if (!lp || wp > 65536u-(lp&0xffff)) return w16ui_fail(c,487,"win16-text-buffer-range");
        void *p = block(c,s,wp);
        if (!p) return 0;
        s->primary = p; s->copy_far = lp; s->copy_bytes = wp;
        a->lparam = (LPARAM)p; s->result_kind = 101; break;
    }
    case 0x1: case 0x81:
        if (!record(c,s,W16UI_CREATE,lp,0)) return 0;
        {
            CREATESTRUCTA *cs = s->primary;
            uint32_t name = (uint32_t)(uintptr_t)cs->lpszName, cls = (uint32_t)(uintptr_t)cs->lpszClass;
            cs->lpszName = string(c,s,name,1); if (name && !cs->lpszName) return 0;
            cs->lpszClass = string(c,s,cls,1); if (cls && !cs->lpszClass) return 0;
        }
        break;
    case 0x220:
        if (!record(c,s,W16UI_MDICREATE,lp,0)) return 0;
        {
            MDICREATESTRUCTA *cs = s->primary;
            uint32_t cls = (uint32_t)(uintptr_t)cs->szClass, title = (uint32_t)(uintptr_t)cs->szTitle;
            cs->szClass = string(c,s,cls,1); if (cls && !cs->szClass) return 0;
            cs->szTitle = string(c,s,title,1); if (title && !cs->szTitle) return 0;
        }
        s->result_kind = W16UI_WINDOW; break;
    case 0x53: {
        /* fx-pointprint c35: WM_HELP from 16-bit code (SendMessage16, DefWindowProc16, CallWindowProc16) carries the
         * 18-byte Win16 HELPINFO (records.c w16ui_helpinfo32); USER32 gets a native HELPINFO for the call, so
         * DefWindowProc passes it to the parent of a child window as Windows does. Nothing is copied back. */
        if (!lp) break;
        uint8_t guest[W16UI_HELPINFO16];
        HELPINFO *hi = block(c,s,sizeof(*hi));
        if (!hi || !read_guest(c,lp,guest,sizeof(guest)) || !w16ui_helpinfo32(c,guest,hi)) return 0;
        s->primary = hi; a->lparam = (LPARAM)hi;
        break;
    }
    case 0x24: return record(c,s,W16UI_MINMAX,lp,1);
    case 0x46: case 0x47: return record(c,s,W16UI_WINDOWPOS,lp,1);
    case 0x2b: return record(c,s,W16UI_DRAWITEM,lp,0);
    case 0x2c: return record(c,s,W16UI_MEASUREITEM,lp,1);
    case 0x2d: return record(c,s,W16UI_DELETEITEM,lp,0);
    case 0x39: return record(c,s,W16UI_COMPAREITEM,lp,0);
    case 0x87: if (lp) return record(c,s,W16UI_MSG,lp,0); break;
    case 0x83:
        if (!wp) return record(c,s,W16UI_RECT,lp,1);
        else {
            struct w16_nccalc guest;
            if (!read_guest(c,lp,&guest,sizeof(guest))) return 0;
            NCCALCSIZE_PARAMS *p = block(c,s,sizeof(*p));
            WINDOWPOS *pos = block(c,s,sizeof(*pos));
            uint8_t gp[14];
            if (!p || !pos || !read_guest(c,guest.position,gp,sizeof(gp)) ||
                !w16ui_record32(c,W16UI_WINDOWPOS,gp,pos)) return 0;
            for (unsigned i = 0; i < 3; i++)
                if (!w16ui_record32(c,W16UI_RECT,&guest.rects[i],&p->rgrc[i])) return 0;
            p->lppos = pos; s->primary = p; a->lparam = (LPARAM)p;
            s->copy_far = lp; s->nccalc_pos = guest.position; s->result_kind = 105;
        }
        break;
    case 0x4a: {
        struct w16_copydata guest;
        if (!read_guest(c,lp,&guest,sizeof(guest)) || guest.bytes > 65528)
            return w16ui_fail(c,487,"win16-copydata-size-or-pointer");
        h = wp; if (!mapped(c,W16UI_WINDOW,&h)) return 0; a->wparam = h;
        COPYDATASTRUCT *p = block(c,s,sizeof(*p));
        void *data = block(c,s,guest.bytes);
        if (!p || !data || (guest.bytes && !read_guest(c,guest.data,data,guest.bytes))) return 0;
        *p = (COPYDATASTRUCT){guest.tag,guest.bytes,data}; a->lparam = (LPARAM)p;
        break;
    }
    default: break;
    }
    return 1;
}
int w16ui_begin(struct w16ui *c, struct w16ui_scope *s, const struct w16ui_message *m, uintptr_t proc, int post) {
    *s = (struct w16ui_scope){0};
    if(c->ops.escaping && c->ops.escaping(c->opaque))return w16ui_fail(c,50,"win16-callback-escaped");
    /* win16fix: API scopes are bounded by W16UI_SCOPES; nested callback levels by W16UI_DEPTH
     * (w16ui_call16_as), see internal.h. */
    if (c->dying || c->depth >= W16UI_SCOPES)
        return w16ui_fail(c,8,c->dying?"win16-group-dying":"win16-scope-depth");
    c->error = 0; c->reason = 0;
    c->depth++; s->active = 1; s->original = *m;
    if (prepare(c,s,proc,post)) return 1;
    w16ui_cancel(c,s);
    return 0;
}
int w16ui_finish(struct w16ui *c, struct w16ui_scope *s, intptr_t result, uint32_t *out) {
    if (!s->active) return w16ui_fail(c,87,"win16-message-scope-inactive");
    int ok = 1;
    uint32_t value = (uint32_t)result;
    uint8_t guest[64];
    if(c->ops.escaping && c->ops.escaping(c->opaque))ok=w16ui_fail(c,50,"win16-callback-escaped");
    else if (c->dying) ok = w16ui_fail(c,6,"win16-group-dying");
    else if (s->record) {
        ok = w16ui_record16(c,s->record-1,s->primary,guest) && write_guest(c,s->copy_far,guest,s->copy_bytes);
    } else if (s->result_kind == 101) {
        if(result<0) {
            if(out)*out=(uint32_t)result;
            w16ui_cancel(c,s);
            return 1;
        }
        uint32_t n = result > 0 ? (uint32_t)result : 0;
        if (n >= s->copy_bytes) n = s->copy_bytes-1;
        ((uint8_t *)s->primary)[n] = 0;
        ok = write_guest(c,s->copy_far,s->primary,n+1);
        value = n;
    } else if (s->result_kind == 102) {
        uint16_t hwnd = 0;
        ok = w16ui_handle16(c,W16UI_WINDOW,(uintptr_t)result,&hwnd);
        value = pair(hwnd,*(BOOL *)s->primary != 0);
    } else if (s->result_kind == 103) {
        uint32_t n = result > 0 ? (uint32_t)result : 0;
        if (n > s->copy_bytes) n = s->copy_bytes;
        ok = write_guest(c,s->copy_far,s->primary,n); value = n;
    } else if (s->result_kind == 104) {
        uint32_t count = result > 0 ? (uint32_t)result : 0;
        if (count > s->copy_bytes/2) count = s->copy_bytes/2;
        for (unsigned i = 0; i < count && ok; i++) {
            uint16_t item = (uint16_t)((int *)s->primary)[i];
            ok = write_guest(c,s->copy_far+2*i,&item,2);
        }
    } else if (s->result_kind == 105) {
        NCCALCSIZE_PARAMS *p = s->primary;
        struct w16_nccalc g = {.position = s->nccalc_pos};
        for (unsigned i = 0; i < 3 && ok; i++) ok = w16ui_record16(c,W16UI_RECT,&p->rgrc[i],&g.rects[i]);
        /* Use the original owned WINDOWPOS allocation, never a pointer that
         * a reentrant backend may have replaced in the public record. */
        ok = ok && w16ui_record16(c,W16UI_WINDOWPOS,s->blocks[1],guest) &&
             write_guest(c,s->nccalc_pos,guest,14) && write_guest(c,s->copy_far,&g,sizeof(g));
    } else if (s->result_kind == 106) {
        ok = write_guest(c,s->copy_far,s->primary,s->copy_bytes);
    } else if (s->result_kind == 107) {
        value=pair((uint16_t)((int *)s->primary)[0],(uint16_t)((int *)s->primary)[1]);
    } else if (s->result_kind == 100) ok = w16ui_callback16(c,(uintptr_t)result,&value);
    else if (s->result_kind) {
        uint16_t handle = 0;
        ok = w16ui_handle16(c,s->result_kind,(uintptr_t)result,&handle);
        value = handle;
    }
    if (ok && out) *out = value;
    w16ui_cancel(c,s);
    return ok;
}
