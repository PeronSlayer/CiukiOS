/* Scalar/handle/repacked USER -> Win16 messages. SPDX-License-Identifier: MIT */
#include "internal.h"

static uint32_t pair(uint16_t a, uint16_t b) { return a | ((uint32_t)b<<16); }
static int handle(struct w16ui *c, unsigned kind, uintptr_t v, uint16_t *h) {
    return w16ui_handle16(c,kind,v,h);
}
int w16ui_pack16(struct w16ui *c, const struct w16ui_call *a, struct w16ui_message *m) {
    if (a->message > 0xffffu) return w16ui_fail(c,50,"win16-message-width");
    uint16_t msg = (uint16_t)a->message, h = 0, g = 0;
    unsigned kind = w16ui_message_class(msg);
    uint16_t control = w16ui_control16(msg);
    /* win16fix: a message number the table does not list reaches the 16-bit procedure
     * unchanged, wParam truncated to 16 bits (Wine 10.0 dlls/user.exe16/message.c
     * WINPROC_CallProc32ATo16, "default: ret = callback( HWND_16(hwnd), msg, wParam, lParam,
     * result, arg )"); its DefWindowProc16 gives lParam back unchanged (messages.c).
     * A listed Win32-only message (DROP) is still not delivered: w16ui_deliverable16. */
    if (kind == W16UI_DROP && control == msg) return w16ui_fail(c,50,"win16-message-not-delivered");
    if(kind==W16UI_TRANSFER)return w16ui_dde16(c,a,m);
    /* fx-syscolor: USER posts WM_SETTINGCHANGE (WM_WININICHANGE, 1Ah) with a NULL lParam
     * and the SystemParametersInfo action in wParam to every top-level window when the
     * appearance scheme or High Contrast changes (sdk/win32/user32/system.c
     * appearance_notify; Microsoft Learn, WM_SETTINGCHANGE). A NULL section pointer needs
     * no guest copy, so a Win16 program's GetMessage takes it as messages.c already lets
     * its own PostMessage16 of it through.
     * Round 2: a section string ("intl", "WindowMetrics", ...) is always sent, never posted:
     * USER's system notifications go through u32_notify_system (SendNotifyMessage), and
     * PostMessage of a 1Ah with a pointer fails (ERROR_MESSAGE_SYNC_ONLY, Wine 10.0
     * win32u/message.c is_pointer_message; messages.c refuses a 16-bit post likewise). The
     * sent message reaches the 16-bit procedure through callback.c, which copies the string
     * into a temporary guest block for the call, as Wine 10.0 user.exe16
     * WINPROC_CallProc32ATo16 MapLS-es it; the WH_CALLWNDPROC hook does the same (inst16.c).
     * Here, with no call scope, it is still refused. */
    /* fx-pointprint c35: WM_HELP (53h) with no HELPINFO likewise needs no guest copy (callback.c and the
     * WH_CALLWNDPROC hook, inst16.c, give a HELPINFO a guest temporary). */
    if ((msg == 0x1a || msg == 0x53) && !a->lparam) {
        if (!handle(c,W16UI_WINDOW,(uintptr_t)a->hwnd,&h)) return 0;
        *m = (struct w16ui_message){h,control,(uint16_t)a->wparam,0};
        return 1;
    }
    if (kind == W16UI_POINTER || kind == W16UI_RETAINED || kind == W16UI_TRANSFER)
        return w16ui_fail(c,50,"win16-reverse-message-needs-scope");
    if (!handle(c,W16UI_WINDOW,(uintptr_t)a->hwnd,&h)) return 0;
    *m = (struct w16ui_message){h,control,(uint16_t)a->wparam,(uint32_t)a->lparam};
    switch (msg) {
    case 0x6: case 0x111: case 0x2e: case 0x2f:
        if (!handle(c,W16UI_WINDOW,(uintptr_t)a->lparam,&h)) return 0;
        m->lparam = pair(h,(uint16_t)(a->wparam>>16)); break;
    case 0x114: case 0x115:
        if (!handle(c,W16UI_WINDOW,(uintptr_t)a->lparam,&h)) return 0;
        m->lparam = pair((uint16_t)(a->wparam>>16),h); break;
    case 0x210:
        if ((uint16_t)a->wparam == 1 || (uint16_t)a->wparam == 2) {
            if (!handle(c,W16UI_WINDOW,(uintptr_t)a->lparam,&h)) return 0;
            m->lparam = pair(h,(uint16_t)(a->wparam>>16));
        }
        break;
    case 0x120: case 0x11f:
        if (!handle(c,W16UI_MENU,(uintptr_t)a->lparam,&h)) return 0;
        if (msg == 0x11f && ((a->wparam>>16)&0x10) && (uint16_t)(a->wparam>>16) != 0xffff) {
            typedef HMENU (W32API *sub_fn)(HMENU,int);
            uintptr_t sub=c->ops.resolve?c->ops.resolve(c->opaque,"user32.dll","GetSubMenu"):0;
            if(!sub)return w16ui_fail(c,127,"win16-menu-native-export");
            uintptr_t native=(uintptr_t)((sub_fn)sub)((HMENU)a->lparam,(uint16_t)a->wparam);
            if(!native || !handle(c,W16UI_MENU,native,&m->wparam))return 0;
        }
        m->lparam = pair((uint16_t)(a->wparam>>16),h); break;
    case 0x7: case 0x8: case 0x110: case 0x310: case 0x311: case 0x30d:
    case 0x221: case 0x223: case 0x224: case 0x225: case 0x20: case 0x21:
        if (!handle(c,W16UI_WINDOW,a->wparam,&m->wparam)) return 0;
        if (msg == 0x30d) {
            if (!handle(c,W16UI_WINDOW,(uintptr_t)a->lparam,&h)) return 0;
            m->lparam = h;
        }
        break;
    case 0x14: case 0x27:
        if (!handle(c,W16UI_DC,a->wparam,&m->wparam)) return 0; break;
    case 0x30:
        if (!handle(c,W16UI_GDI,a->wparam,&m->wparam)) return 0; break;
    case 0x85:
        if (a->wparam > 1 && !handle(c,W16UI_GDI,a->wparam,&m->wparam)) return 0; break;
    case 0x116: case 0x117:
        if (!handle(c,W16UI_MENU,a->wparam,&m->wparam)) return 0; break;
    case 0x1c:
        if (!handle(c,W16UI_TASK,(uintptr_t)a->lparam,&h)) return 0;
        m->lparam = h; break;
    case 0x28:
        if ((uint16_t)a->lparam && !handle(c,W16UI_WINDOW,a->wparam,&m->wparam)) return 0; break;
    case 0x113:
        if (a->lparam && !w16ui_callback16(c,(uintptr_t)a->lparam,&m->lparam)) return 0; break;
    case 0x222:
        if (!handle(c,W16UI_WINDOW,a->wparam,&h) || !handle(c,W16UI_WINDOW,(uintptr_t)a->lparam,&g)) return 0;
        m->wparam = a->hwnd == (HWND)a->lparam;
        m->lparam = pair(g,h); break;
    case 0x229: m->wparam=0;m->lparam=0;break;
    case 0x230: case 0x234:
        if(!handle(c,W16UI_MENU,a->wparam,&h) || !handle(c,W16UI_MENU,(uintptr_t)a->lparam,&g))return 0;
        m->message=0x230;m->wparam=msg==0x234;m->lparam=pair(h,g);break;
    case 0xb1: m->wparam = 0; m->lparam = pair((uint16_t)a->wparam,(uint16_t)a->lparam); break;
    case 0xb6: m->wparam = 0; m->lparam = pair((uint16_t)a->lparam,(uint16_t)a->wparam); break;
    case 0xb0: case 0x140: m->wparam=0;m->lparam=0;break;
    case 0xe2: case 0xe6:
        m->message=0x402;m->wparam=msg==0xe6;m->lparam=pair((uint16_t)a->wparam,(uint16_t)a->lparam);break;
    case 0xe3:m->wparam=0;m->lparam=0;break;
    case 0xe0:case 0xe1:case 0xe4:break;
    case 0x170:
        if(!handle(c,W16UI_ICON,a->wparam,&m->wparam))return 0;
        break;
    case 0x171: break;
    default:
        if (msg >= 0x132 && msg <= 0x138) {
            if (!handle(c,W16UI_DC,a->wparam,&m->wparam) || !handle(c,W16UI_WINDOW,(uintptr_t)a->lparam,&h)) return 0;
            m->message = 0x19; m->lparam = pair(h,msg-0x132);
        } else if (control != msg) {
            /* Never truncate a native control buffer or procedure pointer.
             * Scalar control messages are admitted by an explicit list. */
            switch (msg) {
            case 0xb0: case 0xb1: case 0xb6: case 0xb7: case 0xb8: case 0xb9: case 0xba: case 0xbb:
            case 0xc1: case 0xc5: case 0xc6: case 0xc7: case 0xc8: case 0xc9: case 0xcc: case 0xcd: case 0xce:
            case 0xf0: case 0xf1: case 0xf2: case 0xf3: case 0xf4:
            case 0x182: case 0x183: case 0x184: case 0x185: case 0x186: case 0x187: case 0x188: case 0x18a:
            case 0x18b: case 0x18e: case 0x190: case 0x193: case 0x194: case 0x195: case 0x197:
            case 0x199: case 0x19a: case 0x19b: case 0x19c: case 0x19d: case 0x19e: case 0x19f: case 0x1a0: case 0x1a1:
            case 0x140: case 0x141: case 0x142: case 0x144: case 0x146: case 0x147: case 0x149: case 0x14b:
            case 0x14e: case 0x14f: case 0x150: case 0x151: case 0x153: case 0x154: case 0x155: case 0x156: case 0x157:
                break;
            default: return w16ui_fail(c,50,"win16-reverse-control-needs-scope");
            }
        }
        break;
    }
    return 1;
}
