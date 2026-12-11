#include "input_text.h"
/* SPDX-License-Identifier: MIT */
#include "desktop.h"
#include "display_default.h"
extern int desk_shell_notification_hit(const struct desktop *, int, int) __attribute__((weak));   /* fx-notify */
extern int desk_web_icon_hit(const struct desktop *,int,int) __attribute__((weak));
extern int desk_console_pointer(struct desktop *) __attribute__((weak));
#include "diag_record.h"
#include <string.h>
#include <errno.h>
#include <stdio.h>
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <unistd.h>
/* fx-deskselect (owner, T23 upd13s boot 156: "if I select several items on
 * the desktop it starts to lag"): the trial log shows a turn of 266 ms in
 * the input-late drain, then turns of 4,484 ms and 5,688 ms in the pause
 * stage, whose only input work is this drain, with input pending all along
 * and PID 1 sleeping 11 and 14 times in 4.5 and 5.8 s (the CPU busy). This
 * loop read until the queue was empty: while the pointer kept moving (a
 * rubber band or a drag over several icons) and each move cost about what
 * the mouse's report interval left, the queue never emptied and no frame
 * was drawn until the hand stopped.
 *
 * Windows does not deliver every mouse report to a window either: "When
 * mouse messages are posted faster than a thread can process them, the
 * system discards all but the most recent mouse message" (Microsoft Learn,
 * About Mouse Input, learn.microsoft.com/windows/win32/inputdev/
 * about-mouse-input, read 2026-12-08); "The system retains the last 64
 * mouse coordinates" for a program that wants them (GetMouseMovePointsEx).
 * The cursor itself follows every report. Here the position (and its pointer
 * ballistics, the raw DirectInput delta and the trails) still follows
 * every report; of a run of queued moves only the last reaches the shell,
 * the window manager and the programs (input.c route_input, MOTION). And a
 * drain returns after DESK_INPUT_DRAIN_NS of input: what is left stays
 * queued, the turn draws its frame and the next turn does not sleep. */
static int coalescable(const struct ciuki_input_event *e)
{ return e->type==CIUKI_INPUT_MOTION || e->type==CIUKI_INPUT_ABSOLUTE; }
void desk_input_batch(struct desktop *d, const struct ciuki_input_event *events, int count)
{
    for (int i=0;i<count;i++) {
        const struct ciuki_input_event *e=&events[i], *next=i+1<count ? &events[i+1] : NULL;
        d->motion_follows=next && coalescable(e) && next->type==e->type && next->source==e->source;
        /* The events whose handlers run are timed (one clock read each);
         * the slowest of the record's window is named by its type and code. */
        uint64_t start=!d->motion_follows && d->time_ns ? d->time_ns() : 0;
        desk_input(d,e);
        d->motion_follows=0; d->drain.events++;
        if (start) {
            uint64_t spent=d->time_ns()-start;
            if (spent>d->drain.slow_ns) { d->drain.slow_ns=spent; d->drain.slow_type=(int32_t)e->type; d->drain.slow_code=e->code; }
        }
    }
}
int desk_drain_input(struct desktop *d, int (*read_events)(int, struct ciuki_input_event *, uint32_t))
{
    uint64_t begin=d->time_ns ? d->time_ns() : d->now_ns;
    int total=0, n;
    struct ciuki_input_event events[CIUKI_INPUT_READ_MAX];
    do {
        n=read_events(d->input,events,CIUKI_INPUT_READ_MAX);
        /* f2-95: an empty queue (most service turns) costs one clock read
         * and one input read; the clock taken just before the read stands. */
        if (n<=0 && !total) {
            int error=errno;
            if (d->time_ns) d->now_ns=begin;
            errno=error;
            return n<0 && error!=EAGAIN && error!=EINTR ? -1 : 0;
        }
        if (d->time_ns) d->now_ns=d->time_ns();
        if (n>0) { desk_input_batch(d,events,n); total+=n; }
        /* fx-deskselect: the frame comes before the rest of a stream. */
        if (n>0 && d->time_ns && d->time_ns()-begin>=DESK_INPUT_DRAIN_NS) { d->drain.cut++; break; }
    } while (n>0);
    int error=errno;
    uint64_t elapsed=(d->time_ns ? d->time_ns() : d->now_ns)-begin;
    d->stats.input_ns+=elapsed; d->pending_input_ns+=elapsed;
    if (elapsed>d->drain.max_ns) d->drain.max_ns=elapsed;
    errno=error;
    return n<0 && error!=EAGAIN && error!=EINTR ? -1 : total;
}
/* fx-deskselect: one record per turn-cost window when a drain was cut or
 * one event's handling took DESK_INPUT_SLOW_NS or more (the next trial log
 * names the handler: type and code as in abi.h ciuki_input_event). */
#define DESK_INPUT_SLOW_NS 50000000ull
int desk_drain_line(struct desktop *d, char *line, size_t size)
{
    struct desk_drain_stats *s=&d->drain;
    int n=0;
    if (s->cut || s->slow_ns>=DESK_INPUT_SLOW_NS)
        n=snprintf(line,size,"[desktop] input-drain events=%llu coalesced=%llu cut=%llu drain_max_ms=%llu slow_ms=%llu slow_type=%d slow_code=%d\n",
            (unsigned long long)s->events,(unsigned long long)s->coalesced,(unsigned long long)s->cut,
            (unsigned long long)(s->max_ns/1000000ull),(unsigned long long)(s->slow_ns/1000000ull),(int)s->slow_type,(int)s->slow_code);
    memset(s,0,sizeof(*s));
    return n>0 && (size_t)n<size ? n : 0;
}
/* fx-instfocus: acc-installers inno2/inno3 could not tell where the
 * operator's Enter went (the focus record named the installer's MessageBox).
 * The first key press each window receives after another window had the
 * keyboard is recorded: its process, window and application, and whether it
 * was Enter or Esc (any other key is "other": no typed text in the log). */
static void key_record(struct desktop *d, int i, const struct ciuki_input_event *e)
{
    if (i<0 || i>=DESK_CLIENTS || e->type!=CIUKI_INPUT_KEY || e->value!=1) return;
    const struct desk_client *c=&d->clients[i];
    if (!c->window_id || c->window_id==d->key_record_window) return;
    d->key_record_window=c->window_id;
    char line[160], app[25];
    desk_diag_token(app, sizeof(app), c->application[0] ? c->application : c->title);
    int n=snprintf(line, sizeof(line), "[desktop] keys pid=%u window=%u internal=%d key=%s app=%s", (unsigned)c->pid,
                   (unsigned)c->window_id, c->internal, e->code==0x1c ? "enter" : e->code==0x01 ? "esc" : "other", app);
    if (n > 0 && (size_t)n < sizeof(line)) desk_diag_record(line, n);
}
#include "thread_input.h"
static void route(struct desktop *d, int i, unsigned op, const struct ciuki_input_event *e)
{
    struct ciuki_message m;
    if(op==DESK_KEY && i>=0 && i<DESK_CLIENTS) {
        struct ciuki_user_input_event event;
        unsigned target=desk_ti_route(d->thread_inputs,d->clients[i].v3_win32_tid,e,&event);
        if(target && target<=DESK_CLIENTS && d->clients[target-1].channel>=0 && d->clients[target-1].hello) {
            key_record(d,i,e);
            if(e->type==CIUKI_INPUT_KEY && e->value==1)desk_fg_press(d,(int)target-1);
            desk_v3_message(&m,DESK_V3_THREAD_EVENT,sizeof(event),0,0,0);
            memcpy(m.data+16,&event,sizeof(event));desk_queue(d,(int)target-1,&m);return;
        }
    }
    if (op==DESK_KEY) key_record(d,i,e);
    /* fx-xprocwin round 2: the process that received the last input event
     * (SetForegroundWindow); a press only, not a release or a repeat. */
    if (i>=0 && ((op==DESK_KEY && e->type==CIUKI_INPUT_KEY && e->value==1) || (op==DESK_BUTTON && e->value)))
        desk_fg_press(d,i);
    desk_event_message(&m, op, e); desk_queue(d, i, &m);
}
void desk_route_text(struct desktop *d, unsigned ch)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_TEXT,.source=2,.code=(int)ch,.monotonic_ns=d->now_ns};
    route(d,d->focus,DESK_KEY,&e);
}
/* A key edge the shell held back (Alt) and now delivers to the focus. */
void desk_route_key(struct desktop *d, int code, int value)
{
    struct ciuki_input_event e = { .type = CIUKI_INPUT_KEY, .monotonic_ns = d->now_ns, .code = code, .value = value };
    if (code < 0 || code > 0x200) return;
    d->keys[code] = (uint8_t)(value != 0 && d->focus >= 0);
    route(d, d->focus, DESK_KEY, &e);
}
void desk_layout_cancel(struct desktop *d)
{
    d->layout_chord=0;
    d->layout_blocked=0;
    for(unsigned k=0;k<sizeof(d->layout_keys);k++)if(d->layout_keys[k])d->layout_blocked=1;
}
static void layout_key(struct desktop *d,const struct ciuki_input_event *e)
{
    /* Only genuine makes begin a gesture; repeats after a stream cut cannot
     * resurrect an Alt held by a game. Track shell-consumed keys as well. */
    if(e->value!=2)d->layout_keys[e->code]=(uint8_t)(e->value!=0);
    d->layout_alt=d->layout_keys[0x38];d->layout_right_alt=d->layout_keys[0x138];
    d->layout_ctrl=d->layout_keys[0x1d]|(d->layout_keys[0x11d]<<1);
    d->layout_shift=d->layout_keys[0x2a]|(d->layout_keys[0x36]<<1);
    int held=0,other=0;
    for(unsigned k=0;k<sizeof(d->layout_keys);k++)if(d->layout_keys[k]) {
        held=1;
        if(k!=0x2a && k!=0x36 &&
           !(d->sh.cfg.layout_switch==CFG_SWITCH_ALT_SHIFT && k==0x38) &&
           !(d->sh.cfg.layout_switch==CFG_SWITCH_CTRL_SHIFT && (k==0x1d || k==0x11d)))other=1;
    }
    int multiple=(d->sh.cfg.keyboard_mask&(d->sh.cfg.keyboard_mask-1))!=0;
    if(other || !multiple || d->sh.cfg.layout_switch==CFG_SWITCH_NONE ||
       d->v3_lease_state || desk_display_refused(d) || d->buttons || d->drag>=0 ||
       d->sh.dnd.active || d->sh.user_gate || d->power.state || d->saver_active || d->monitor_off)desk_layout_cancel(d);
    if(!d->layout_blocked && e->value==1 && d->layout_shift &&
       (d->sh.cfg.layout_switch==CFG_SWITCH_ALT_SHIFT ? d->layout_alt!=0 : d->layout_ctrl!=0))
        d->layout_chord=1;
    if(d->layout_chord)d->sh.alt_used=1;
    if(!held) {
        int change=d->layout_chord && !d->layout_blocked;
        d->layout_chord=d->layout_blocked=0;
        if(change)desk_layout_select(d,d->focus,(unsigned)cfg_keyboard_next(&d->sh.cfg,1));
    }
}
static void release(struct desktop *d, const struct ciuki_input_event *base)
{
    desk_layout_cancel(d);
    d->text_dead=0;d->shell_caret_hidden=0;d->shell_caret_next=0;
    struct ciuki_input_event e = *base;
    e.type = CIUKI_INPUT_KEY; e.value = e.value2 = 0; e.lost_count = 0;
    for (int k = 0; k <= 0x200; k++) if (d->keys[k]) {
        e.code = k; route(d, d->focus, DESK_KEY, &e); d->keys[k] = 0;
        d->gamekeys.released++;   /* fx-gamekeys: synthesised key-up */
    }
    e.type = CIUKI_INPUT_BUTTON;
    int target = desk_routed_target(d);   /* fx-owned-dialogs-2: a pressed pop-up gets its release */
    for (int b = 1; b <= 3; b++) if (d->routed_buttons & (1u << (b-1))) {
        e.code = b; route(d, target, DESK_BUTTON, &e);
    }
    d->routed_buttons = 0; d->routed_popup = 0;
}
/* Focus changes tint the caption and thin frame edges, never the client well. */
static void focus_damage_parts(struct desktop *d, int i);
static void focus_damage(struct desktop *d, int i)
{
    /* fx-anim3d round 3: the window's own restyle inside its frame is no
     * change of the scene behind it (compositor.c desk_damage_owner). */
    if (desk_damage_owner) desk_damage_owner(d,i);
    focus_damage_parts(d,i);
    if (desk_damage_owner) desk_damage_owner(d,-1);
}
static void focus_damage_parts(struct desktop *d, int i)
{
    struct desk_box f=d->clients[i].frame;
    if(d->clients[i].internal==DESK_INTERNAL_RUN)
        desk_damage_add(&d->damage,desk_content(&d->clients[i]),d->width,d->height);
    struct desk_box parts[4]={{f.x,f.y,f.w,DESK_TITLE},
        {f.x,f.y+DESK_TITLE,DESK_BORDER,f.h-DESK_TITLE},
        {f.x+f.w-DESK_BORDER,f.y+DESK_TITLE,DESK_BORDER,f.h-DESK_TITLE},
        {f.x,f.y+f.h-DESK_BORDER,f.w,DESK_BORDER}};
    for (unsigned k=0;k<4;k++) desk_damage_add(&d->damage,parts[k],d->width,d->height);
    if (d->shell) desk_damage_add(&d->damage,desk_task_button(d,i),d->width,d->height);
}
int desk_modal_target(const struct desktop *d, int i)
{
    for (unsigned depth=0; i>=0 && i<DESK_CLIENTS && depth<DESK_CLIENTS; depth++) {
        int next=-1;
        for (int k=0;k<DESK_CLIENTS;k++) if (d->clients[k].window && !d->clients[k].minimized &&
            ((d->clients[k].version!=DESK_V3_VERSION && !d->clients[k].owned_sub) || (d->clients[k].v3_style&DESK_V3_MODAL)) &&
            d->clients[k].owner_id && d->clients[k].owner_id==d->clients[i].window_id &&
            (next<0 || d->clients[k].order>d->clients[next].order)) next=k;
        if (next<0) break;
        i=next;
    }
    return i;
}
int desk_next_window(const struct desktop *d, int excluded, uint32_t pid, const char *application)
{
    int next=-1;
    for (int i=0;i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i];
        if (i==excluded || !c->window || c->minimized || (c->native_flags&DESK_NATIVE_DETACHED)) continue;
        if (d->end_task_ending && c->pid==d->end_task_ending && !c->internal) continue;   /* fx-t23logs */
        int same=(pid && c->pid==pid) || (application && application[0] && !strcmp(application,c->application));
        int previous_same=next>=0 && ((pid && d->clients[next].pid==pid) ||
            (application && application[0] && !strcmp(application,d->clients[next].application)));
        if (next<0 || (same && !previous_same) || (same==previous_same && c->order>d->clients[next].order)) next=i;
    }
    return next;
}
/* fx-accept: which window holds the keyboard focus, once per change, also in
 * quiet boots. The acceptance suite presses an installer's wizard keys only
 * while one of its untitled pages has the focus (Installer VISE creates its
 * pages without a title, its progress window and message boxes with one) and
 * closes the Files windows an installer opens over its last page. index -1
 * is the desktop (or the taskbar) itself. */
static void focus_record(const struct desktop *d, int i)
{
    char line[160], app[25];
    const struct desk_client *c = i >= 0 && i < DESK_CLIENTS ? &d->clients[i] : NULL;
    desk_diag_token(app, sizeof(app), c ? (c->application[0] ? c->application : c->title) : "desktop");
    int n = snprintf(line, sizeof(line), "[desktop] focus pid=%u window=%u titled=%u internal=%d app=%s",
                     c ? (unsigned)c->pid : 0u, c ? (unsigned)c->window_id : 0u, c && c->title[0] ? 1u : 0u,
                     c ? c->internal : -1, app);
    if (n > 0 && (size_t)n < sizeof(line)) desk_diag_record(line, n);
}
/* fx-acc1: a program window's title and visibility, once per change, also
 * in quiet boots. Installer VISE creates each wizard page hidden and
 * untitled, names it in WM_INITDIALOG and shows it afterwards, so no focus
 * record carried the page's name (acceptance run c634b7c6: "focus ...
 * window=4 titled=0 app=-" was the Welcome page). The acceptance suite
 * drives an installer page by page from these records. */
const char *desk_window_state(const struct desktop *d, int i)
{
    int m=d->clients[i].minimized;
    return m==2 ? "hidden" : m ? "minimized" : "shown";
}
void desk_window_record(const struct desktop *d, int i, const char *state)
{
    if (i<0 || i>=DESK_CLIENTS) return;
    const struct desk_client *c=&d->clients[i];
    if (!c->window || c->internal ||
        (c->version!=DESK_SHELL_VERSION && c->version!=DESK_V3_VERSION)) return;
    /* Untitled modeless popups (tooltips, drop-down lists) show and hide on
     * every hover: never recorded. */
    if (c->version==DESK_V3_VERSION && !(c->v3_style & DESK_V3_MODAL) &&
        !c->title[0] && (c->v3_style & 3u) == DESK_V3_POPUP) return;
    if (desk_noactivate(c)) return;   /* fx-owned-dialogs-2: native menus, lists and tips, likewise */
    char line[200], title[48];
    desk_diag_token(title, sizeof(title), c->title);
    int n = snprintf(line, sizeof(line), "[desktop] window pid=%u window=%u owner=%u modal=%u state=%s title=%s",
                     (unsigned)c->pid, (unsigned)c->window_id, (unsigned)c->owner_id,
                     (c->v3_style & DESK_V3_MODAL) ? 1u : 0u, state, title);
    if (n > 0 && (size_t)n < sizeof(line)) desk_diag_record(line, n);
}
extern void desk_shell_edit_blur(struct desktop *) __attribute__((weak));
extern void desk_anim3d_focus(struct desktop *) __attribute__((weak));   /* fx-anim3d round 4 */
/* fx-deskfocus: does the pointer state a program set (SetCapture, ClipCursor,
 * relative / hidden pointer: DESK_V3_POINTER) survive an activation of window
 * I? Mouse capture belongs to the thread input of the window that set it, not
 * to a window and not to a process. Microsoft SetCapture: "Only the
 * foreground window can capture the mouse"; the thread that owns it ends it
 * with ReleaseCapture, and EnableWindow(FALSE) sends the disabled window
 * WM_CANCELMODE, whose default processing releases the capture. Wine 10.0
 * server/queue.c set_foreground_input resets the cursor clip only when the
 * foreground thread input changes, and win32u/input.c set_active_window sends
 * WM_ACTIVATEAPP only when the activated window's thread differs; an
 * activation between windows of the same thread input touches neither the
 * capture (shared->capture is per thread input) nor the clip. A thread input
 * is one thread, or the threads joined by AttachThreadInput (server/queue.c
 * attach_thread_input; here the desktop's attachment graph, thread_input.h,
 * also across processes, fx-w32gaps). The state is therefore kept while
 * activation stays inside the holder's thread input and is released (the
 * window is told with DESK_V3_POINTER_STATE 0, USER sends WM_CAPTURECHANGED)
 * when:
 *  - the desktop shell, the taskbar or another application takes activation
 *    (I < 0, an internal window, a window of another thread input);
 *  - a window of another thread of the same process takes activation and the
 *    two threads are not attached (a game's helper-thread window: the thread
 *    input changes, Windows releases);
 *  - a modal window disables the holder (the same-program dialog: DialogBox
 *    disables its owner, EnableWindow(FALSE) cancels its mode);
 *  - the holder is no longer a Win32 window (a DOS window's exclusive mouse
 *    is the desktop's own capture and follows desk_dos_pointer's policy).
 * The identity of a window's thread is v3_win32_tid (DESK_V3_WIN32_HWND). A
 * window that has none yet (its HWND report has not arrived) or a holder
 * without one falls back to the client process. */
static int same_thread_input(const struct desktop *d, const struct desk_client *a, const struct desk_client *b)
{
    uint32_t ta=a->v3_win32_tid, tb=b->v3_win32_tid;
    if (!ta || !tb || ta==tb) return a->pid==b->pid;
    if (!d->thread_inputs) return 0;
    unsigned k=desk_ti_find(d->thread_inputs,ta);
    return k<CIUKI_THREAD_MAX && desk_ti_member(d->thread_inputs,k,tb);
}
static int pointer_survives(const struct desktop *d, int i)
{
    if (d->v3_pointer_window<=0 || d->v3_pointer_window>DESK_CLIENTS || i<0 || i>=DESK_CLIENTS) return 0;
    int h=d->v3_pointer_window-1;
    const struct desk_client *hc=&d->clients[h], *c=&d->clients[i];
    if (!hc->window || hc->version!=DESK_V3_VERSION || hc->internal || !hc->pid) return 0;
    if (!c->window || c->internal || !same_thread_input(d,hc,c)) return 0;
    if (desk_modal_target(d,h)!=h) return 0;   /* a modal window disables the holder */
    return 1;
}
/* fx-deskfocus round 2: AttachThreadInput's DETACH (or a thread's removal) can
 * end the sharing that kept the holder's state while another thread's window
 * has the focus: that is a change of the foreground thread input and releases
 * it. desk_pointer_shared_with_focus is sampled before the request and
 * desk_pointer_sharing_changed settles after it. */
int desk_pointer_shared_with_focus(const struct desktop *d)
{
    return d->v3_pointer_window>0 && d->focus>=0 && pointer_survives(d,d->focus);
}
void desk_pointer_sharing_changed(struct desktop *d, int was_shared)
{
    if (was_shared && !desk_pointer_shared_with_focus(d)) desk_v3_pointer_release(d);
    desk_pointer_wake(d);   /* an ATTACH can join a dormant state to the foreground input */
}
/* fx-deskfocus round 3: the pointer state is kept per thread input, as
 * Win32k/Wine keep the capture in the thread input of the window that set it
 * (Wine 10.0 server/queue.c set_capture_window stores shared->capture in the
 * calling thread's input, check_queue_input_window refuses only a window of
 * another thread input, never a background input). A request from a window
 * whose thread input is not the foreground one is accepted and stays dormant
 * in its client record (v3_pointer, v3_clip): it takes effect when that input
 * becomes the foreground one (desk_pointer_wake, called by desk_focus and by
 * an ATTACH) and, as Wine's find_hardware_message_window uses the input of
 * the window under the cursor for a hardware message, while a button is down
 * over one of its windows: the press activates that window (desk_focus), which
 * wakes the state. Microsoft SetCapture: "Only the foreground window can
 * capture the mouse. When a background window attempts to do so, the window
 * receives messages only for mouse events that occur when the cursor hot spot
 * is within the visible portion of the window." The active state
 * (d->v3_pointer_window) always belongs to the foreground input. */
int desk_pointer_input_foreground(const struct desktop *d, int i)
{
    if (i<0 || i>=DESK_CLIENTS || d->focus<0 || d->focus>=DESK_CLIENTS) return 0;
    const struct desk_client *f=&d->clients[d->focus], *c=&d->clients[i];
    return f->window && !f->internal && c->window && !c->internal && same_thread_input(d,f,c);
}
int desk_pointer_same_input(const struct desktop *d, int a, int b)
{
    if (a<0 || a>=DESK_CLIENTS || b<0 || b>=DESK_CLIENTS) return 0;
    const struct desk_client *ca=&d->clients[a], *cb=&d->clients[b];
    return ca->window && cb->window && !ca->internal && !cb->internal && same_thread_input(d,ca,cb);
}
void desk_pointer_wake(struct desktop *d)
{
    if (d->v3_pointer_window>0 || d->focus<0 || d->focus>=DESK_CLIENTS) return;
    if (d->power.state || d->sh.user_gate || d->sh.levels || d->sh.switcher) return;
    for (int k=0;k<DESK_CLIENTS;k++) {
        struct desk_client *c=&d->clients[k];
        if (!c->window || c->closing || c->minimized || c->version!=DESK_V3_VERSION || c->internal || !c->v3_pointer) continue;
        if (!desk_pointer_input_foreground(d,k) || desk_modal_target(d,k)!=k) continue;
        d->v3_pointer_window=k+1;
        if (c->v3_pointer&DESK_V3_CLIP) {
            struct desk_box b=c->v3_clip;
            if (d->mouse_x<b.x) d->mouse_x=b.x;
            if (d->mouse_x>=b.x+b.w) d->mouse_x=b.x+b.w-1;
            if (d->mouse_y<b.y) d->mouse_y=b.y;
            if (d->mouse_y>=b.y+b.h) d->mouse_y=b.y+b.h-1;
            desk_cursor_motion(d);
        }
        d->cursor_dirty=1; desk_cursor_update(d);
        return;
    }
}
/* fx-deskfocus round 3: Wine 10.0 dlls/win32u/input.c set_active_window sends
 * WM_ACTIVATEAPP when the previous and the new active window belong to
 * different threads (old_thread != new_thread, the window's thread id, not its
 * thread input), to every top-level window of the old thread (FALSE) and of
 * the new one (TRUE). Two windows are the same application for that message
 * and for DirectDraw's exclusive mode (wined3d device_process_message takes
 * WM_ACTIVATEAPP on the device's focus window) when they have the same
 * thread; a window whose thread id has not been reported yet (its
 * DESK_V3_WIN32_HWND has not arrived) falls back to the process. */
int desk_same_app_thread(const struct desktop *d, int a, int b)
{
    if (a<0 || a>=DESK_CLIENTS || b<0 || b>=DESK_CLIENTS) return 0;
    const struct desk_client *ca=&d->clients[a], *cb=&d->clients[b];
    if (!ca->window || !cb->window || ca->internal || cb->internal || !ca->pid || ca->pid!=cb->pid) return 0;
    if (!ca->v3_win32_tid || !cb->v3_win32_tid) return 1;
    return ca->v3_win32_tid==cb->v3_win32_tid;
}
/* fx-deskfocus round 3: the lease's holder is the window that asked for the
 * mode; activation keeps the exclusive mode when it stays in that window's
 * thread (no WM_ACTIVATEAPP), and revokes it when it crosses to another
 * thread, as Wine's DirectDraw does when the device's focus window gets
 * WM_ACTIVATEAPP FALSE. A holder that is gone falls back to the process. */
static int lease_keeps_activation(const struct desktop *d, int i)
{
    if (i>=0 && i<DESK_CLIENTS && (d->clients[i].v3_style&DESK_V3_SYSTEM_MODAL)) return 1;
    /* A ChangeDisplaySettings mode belongs to the process. fx-hlmenu5:
     * USER also presents every GUI thread of a GDI screen in that mode.
     * Other DirectDraw leases follow the focus window's GUI thread
     * (Wine set_active_window, WM_ACTIVATEAPP). */
    if (d->v3_lease_cds || desk_v3_gdi_screen(d)) return desk_lease_same_app(d,i,d->v3_lease_pid);
    int holder=d->v3_lease_window ? desk_window_slot(d,d->v3_lease_window) : -1;
    if (holder<0) return desk_lease_same_app(d,i,d->v3_lease_pid);
    return desk_same_app_thread(d,i,holder);
}
void desk_focus(struct desktop *d, int i)
{
    if (i>=0 && i<DESK_CLIENTS && d->clients[i].window) { desk_desktop_lower(d); d->sh.task_page_manual=0; }
    /* fx-owned-dialogs-2: a menu, list or tooltip is never activated; its owner is. */
    for (unsigned n=0; i>=0 && i<DESK_CLIENTS && n<DESK_CLIENTS && desk_noactivate(&d->clients[i]); n++)
        i=desk_window_slot(d,d->clients[i].owner_id);
    i=desk_modal_target(d,i);
    if (d->power.state && i>=0 && i<DESK_CLIENTS && d->clients[i].internal!=DESK_INTERNAL_POWER) return;
    if (i >= 0 && (i >= DESK_CLIENTS || !d->clients[i].window || d->clients[i].minimized)) return;
    if (i>=0 && (d->clients[i].flash_flags&DESK_FLASH_TIMERNOFG)==DESK_FLASH_TIMERNOFG)
        desk_flash_stop(d,i);
    /* fx-t31-ui: an activation change ends menu mode (WM_CANCELMODE); the
     * Start menu never stays over a program that has just been activated,
     * and closing it later never takes the focus back from that program. */
    if (i >= 0 && i != d->focus && d->shell && (d->sh.levels || d->menu_open)) desk_menu_dismiss(d);
    if (i>=0 && d->clients[i].notice_flash_ns) {
        d->clients[i].notice_flash_ns=0; d->clients[i].flash=0;
        d->clients[i].tray_flash=0; d->clients[i].notice_flashes=0;
        focus_damage(d,i);
    }
    if (i>=0 && d->sh.address_focus) { d->sh.address_focus=0;desk_damage_add(&d->damage,desk_taskbar(d),d->width,d->height); }
    if (i>=0 && d->sh.bar_raised && !desk_contains(desk_taskbar(d),d->mouse_x,d->mouse_y)) {
        /* fx-animfluid round 3: the order change is reconciled by
         * desk_stack_damage (overlaps only), not by a whole-bar repaint. */
        d->sh.bar_raised=0;
    }
    if (i!=d->focus && d->sh.close_program &&
        (i<0 || (!d->clients[i].taskman && !d->clients[i].internal))) d->sh.close_program=0;
    if (i == d->focus) {
        if (i>=0 && d->shell && desk_taskbar_above(d,i)) {
            /* fx-animoff: what the order change uncovers (the window over
             * a lower window or the taskbar it was under) is reconciled by
             * desk_stack_damage before the next frame; a window already on
             * top changes no pixel. Its whole outer box was composed here
             * on every click into the focused window (a 760x520 window:
             * 44 ms, and the copy of a drag that followed was given up). */
            d->clients[i].order=++d->order; desk_v3_restack(d);
        }
        return;
    }
    if(desk_shell_edit_blur)desk_shell_edit_blur(d);
    if (i >= 0 && d->shell && d->sh.taskbar_key) desk_shell_taskbar_leave(d);   /* a window took the focus from the taskbar */
    /* fx-acc27: the revoke follows the old focus's deactivation in its queue.
     * DirectDraw loses an exclusive program's surfaces when it is deactivated
     * (WM_ACTIVATEAPP FALSE); revoking first let a program read the loss
     * while it still believed itself active (img26 [dd8] FAIL round=59). */
    int revoke=0;
    if (d->v3_lease_state) {
        /* CDS can precede the drawable. Consume exactly one handoff from its
         * marked carrier to a mode-sized popup.
         * fx-hlvideo: any other activation inside the lease holder's
         * application keeps the lease as well (Windows 98 sends
         * WM_ACTIVATEAPP, and DirectDraw leaves exclusive mode, only when
         * activation crosses applications). USER draws that application's
         * GDI windows on the leased screen (user32 display.c, the exclusive
         * GDI presenter), so its dialogs stay visible. Half-Life's engine
         * window took the activation from its DirectDraw launcher window
         * and every such move revoked the 800x600x16 mode (trial upd6). */
        int handoff=0;
        if (d->v3_lease_state==1 && d->v3_lease_carrier==d->v3_lease_window &&
            d->v3_lease_carrier && i>=0) {
            /* CDS can run while the console/launcher, rather than its
             * private helper, is active. The first matching drawable still
             * consumes the handoff and names what can be covered later. */
            const struct desk_client *c=&d->clients[i];
            struct desk_box b=desk_content(c);
            handoff=c->pid==d->v3_lease_pid && c->version==DESK_V3_VERSION &&
                (c->v3_style&(3u|DESK_V3_MODAL))==DESK_V3_POPUP && !c->owner_id &&
                c->v3_scale && (uint32_t)b.w/c->v3_scale==d->v3_lease_w &&
                (uint32_t)b.h/c->v3_scale==d->v3_lease_h;
        }
        if (handoff) { d->v3_lease_carrier=0; d->v3_lease_drawable=d->clients[i].window_id; }
        else if (d->v3_lease_state!=1 || !lease_keeps_activation(d,i)) revoke=1;
    }
    /* fx-alttab: activation leaves the old focus's application (WM_ACTIVATEAPP
     * FALSE): a full-screen program among them gets DirectDraw's window
     * policy after its deactivation and revoke (client.c desk_v3_lease_minimize). */
    uint32_t left_pid=0;
    if (d->focus>=0 && d->focus<DESK_CLIENTS && d->clients[d->focus].window && !d->clients[d->focus].internal &&
        !desk_same_app_thread(d,i,d->focus)) left_pid=d->clients[d->focus].pid;
    /* fx-deskfocus: an activation inside the holder's application keeps its
     * pointer state (capture, clip, relative, hidden); any other releases it. */
    if (pointer_survives(d,i)) d->cursor_dirty=1;
    else desk_v3_pointer_release(d);
    struct ciuki_input_event e = { .monotonic_ns = d->now_ns };
    /* Balance the old window's pressed keys as before, but give the new
     * input consumer the held modifiers before activation and its next key.
     * Repeats establish state without arming a toolkit's lone-Alt menu. */
    static const unsigned modifier_keys[]={0x1d,0x11d,0x2a,0x36,0x38,0x138};
    static const unsigned modifier_bits[]={ACC_M_LCTRL,ACC_M_RCTRL,ACC_M_LSHIFT,ACC_M_RSHIFT,ACC_M_LALT,ACC_M_RALT};
    uint8_t held_modifiers[sizeof(modifier_keys)/sizeof(*modifier_keys)];
    for(unsigned k=0;k<sizeof(modifier_keys)/sizeof(*modifier_keys);k++) {
        unsigned code=modifier_keys[k], bit=k<2 ? DU_CTRL : k<4 ? DU_SHIFT : DU_ALT;
        held_modifiers[k]=d->keys[code] || (d->shell && (k<4 || d->sh.alt_routed) &&
            ((d->acc.eng.sent&(1u<<modifier_bits[k])) ||
             (d->layout_keys[code] && (d->sh.modifiers&bit))));
    }
    release(d, &e);
    if (d->keyboard_geometry || d->geometry_outline) desk_geometry_end(d,1);
    d->drag=-1; d->resize_edges=0;
    uint32_t old_tid=d->focus>=0 ? d->clients[d->focus].v3_win32_tid : 0;
    uint32_t new_tid=i>=0 ? d->clients[i].v3_win32_tid : 0;
    struct ciuki_message m;
    desk_message(&m, DESK_FOCUS, 8);
    if (d->focus >= 0) {
        if (d->clients[d->focus].version==DESK_V3_VERSION) {
            struct desk_client *old=&d->clients[d->focus]; struct ciuki_message active;
            desk_v3_message(&active,DESK_V3_ACTIVATE,old->v3_win32_tid ? 12 : 8,0,old->v3_id,old->v3_generation);
            if (old->v3_win32_tid) desk_put32(active.data+24,new_tid);
            /* A system-modal overlay suspends direct presentation without
             * deactivating the exclusive application (DirectDraw would
             * otherwise release its mode on WM_ACTIVATEAPP FALSE). */
            int overlay=d->v3_lease_state==1 && !revoke && i>=0 &&
                (d->clients[i].v3_style&DESK_V3_SYSTEM_MODAL);
            desk_put32(active.data+20,overlay || desk_same_app_thread(d,i,d->focus));
            desk_queue(d,d->focus,&active);
        } else desk_queue(d, d->focus, &m);
        focus_damage(d,d->focus);
    }
    if (revoke) desk_v3_revoke(d);
    /* A cross-thread CDS/GDI peer changes input activation while retaining
     * the process's screen. Other DirectDraw leases still apply their
     * ordinary focus-thread minimization policy. */
    if (left_pid && !(d->v3_lease_state==1 && i>=0 && (d->clients[i].v3_style&DESK_V3_SYSTEM_MODAL)) &&
        !((d->v3_lease_cds || desk_v3_gdi_screen(d)) && desk_lease_same_app(d,i,left_pid)))
        desk_v3_lease_minimize(d,left_pid);
    if (d->focus>=0) {
        d->clients[d->focus].text_caret=(struct desk_box){0};
        d->clients[d->focus].text_caret_stamp=0;
    }
    d->focus = i;
    int layout=(int)desk_layout_for(d,i);
    if(d->sh.cfg.keyboard!=layout) {
        d->sh.cfg.keyboard=layout;
        if(d->shell)desk_preferences_changed(d);
    }
    if (i<0) d->acc.focus_window=0;
    desk_track_sources(d);
    focus_record(d, i);
    /* Publish the new lease generation before activation can dispatch a
     * WM_ACTIVATEAPP handler that immediately calls DirectDraw Restore. */
    desk_v3_reactivate(d,i);
    if (i >= 0) {
        for(unsigned k=0;k<sizeof(modifier_keys)/sizeof(*modifier_keys);k++)if(held_modifiers[k]) {
            e.type=CIUKI_INPUT_KEY; e.code=(int)modifier_keys[k]; e.value=2;
            d->keys[e.code]=1; route(d,i,DESK_KEY,&e);
        }
        d->clients[i].order = ++d->order;
        if (d->clients[i].version==DESK_V3_VERSION) {
            struct desk_client *next=&d->clients[i]; struct ciuki_message active;
            desk_v3_message(&active,DESK_V3_ACTIVATE,next->v3_win32_tid ? 12 : 8,0,next->v3_id,next->v3_generation);
            desk_put32(active.data+16,1); desk_put32(active.data+20,1);
            if (next->v3_win32_tid) desk_put32(active.data+24,old_tid);
            desk_queue(d,i,&active);
        } else { desk_put32(m.data + 4, 1); desk_queue(d, i, &m); }
        /* fx-animoff: what the raise uncovers is the overlap with the
         * windows that were above it, which desk_stack_damage invalidates
         * (and owes, Windows' paint order) before the next frame; the rest
         * of the window is on the screen already. The whole outer box was
         * composed here in one frame (44 to 57 ms for a 760x520 window). */
        focus_damage(d,i);
    }
    desk_v3_restack(d);
    desk_pointer_wake(d);   /* fx-deskfocus round 3: a dormant state of the new foreground input */
    desk_dos_pointer(d);   /* fx-pif: an exclusive-mouse DOS window takes the pointer */
    /* fx-anim3d round 4: the resident strips of a maximised window that lost
     * the focus give their video memory back now (anim3d.c). */
    if (desk_anim3d_focus) desk_anim3d_focus(d);
}
int desk_contains(struct desk_box b, int32_t x, int32_t y)
{ return x >= b.x && y >= b.y && (int64_t)x < (int64_t)b.x+b.w && (int64_t)y < (int64_t)b.y+b.h; }
int desk_hit(const struct desktop *d, int32_t x, int32_t y)
{
    if (d->shell && desk_start_contains(d,x,y)) return -1;
    int best = -1;
    for (int i = 0; i < DESK_CLIENTS; i++) if (desk_scene_visible(d,&d->clients[i]) &&
        (desk_contains(d->clients[i].frame, x, y) || desk_resize_hit(&d->clients[i], x, y)) &&
        (best < 0 || desk_layer_above(&d->clients[i],&d->clients[best]))) best = i;
    if(best>=0 && desk_web_client(&d->clients[best]) && d->shell && desk_web_icon_hit && desk_web_icon_hit(d,x,y)) return -1;
    if (d->shell && (desk_contains(desk_taskbar(d),x,y) || (y>=0 && y<DESK_TOPBAR)) && desk_taskbar_above(d,best)) return -1;
    return best;
}
/* fx-xprocwin round 3: WindowFromPoint's window (DESK_V3_WINDOW_AT) in Win32
 * screen units: a Win32 window is hit in the rectangle its program's
 * GetWindowRect reports. Round 4 (lead decision 1): USER frames a captioned
 * top-level window with the desktop's frame at the appearance's DPI
 * (sdk/win32/user32/windows.c u32_frame, appearance.h ap_caption_frame) and a
 * pop-up with its exact frame, so that rectangle is the desktop's frame for
 * every window; unlike desk_hit, the resize margin outside the frame and the
 * desktop web icons are no window. The shell's own areas answer -1. */
int desk_win32_window_at(const struct desktop *d, int32_t x, int32_t y, uint32_t below)
{
    if (d->shell && desk_start_contains(d,x,y)) return -1;
    /* fx-wormsmouse round 7: BELOW names the Win32 window (DESK_V3_WIN32_HWND)
     * USER passed over at the point (disabled, HTTRANSPARENT, nothing under
     * it): the answer is the next window down the desktop's order, as Wine
     * 10.0 win32u/window.c window_from_point walks the server's ordered list
     * of the windows at the point (server/window.c
     * get_window_children_from_point). A window no longer known: from the top. */
    const struct desk_client *limit=0;
    for (int i=0;below && i<DESK_CLIENTS && !limit;i++)
        if (d->clients[i].window && d->clients[i].v3_win32_hwnd==below)
            limit=&d->clients[i];
    int best=-1;
    for (int i=0;i<DESK_CLIENTS;i++) if (desk_scene_visible(d,&d->clients[i]) &&
        desk_contains(d->clients[i].frame,x,y) && (!limit || desk_layer_above(limit,&d->clients[i])) &&
        (best<0 || desk_layer_above(&d->clients[i],&d->clients[best]))) best=i;
    if (d->shell && (desk_contains(desk_taskbar(d),x,y) || (y>=0 && y<DESK_TOPBAR)) && desk_taskbar_above(d,best)) return -1;
    return best;
}
unsigned desk_resize_hit(const struct desk_client *c, int32_t x, int32_t y)
{
    if (desk_popup_sizing(c)) {
        /* fx-sfix-r7/fx-userr7: only inside the sizing frame; the corners run
         * SM_CXSIZE along each edge (Wine handle_nc_hit_test). */
        if (c->internal || c->collapsed || c->zoomed || c->minimized) return 0;
        struct desk_box f = c->frame; int b = desk_popup_border(c->v3_style), k = DESK_POPUP_CORNER;
        if (!desk_contains(f,x,y) || desk_contains((struct desk_box){f.x+b,f.y+b,f.w-2*b,f.h-2*b},x,y)) return 0;
        unsigned across = x < f.x+k ? DESK_EDGE_LEFT : x >= f.x+f.w-k ? DESK_EDGE_RIGHT : 0;
        unsigned along = y < f.y+k ? DESK_EDGE_TOP : y >= f.y+f.h-k ? DESK_EDGE_BOTTOM : 0;
        if (y < f.y+b) return DESK_EDGE_TOP | across;
        if (y >= f.y+f.h-b) return DESK_EDGE_BOTTOM | across;
        return (x < f.x+b ? DESK_EDGE_LEFT : DESK_EDGE_RIGHT) | along;
    }
    if (!c->resizable || c->internal || c->collapsed || c->zoomed) return 0;
    struct desk_box f = c->frame;
    int m = DESK_RESIZE_MARGIN;
    if (!desk_contains((struct desk_box){f.x-m,f.y-m,f.w+2*m,f.h+2*m},x,y)) return 0;
    unsigned edge = 0;
    if (x < f.x+DESK_BORDER) edge |= DESK_EDGE_LEFT;
    if (x >= f.x+f.w-DESK_BORDER) edge |= DESK_EDGE_RIGHT;
    if (y < f.y+DESK_BORDER) edge |= DESK_EDGE_TOP;
    if (y >= f.y+f.h-DESK_BORDER) edge |= DESK_EDGE_BOTTOM;
    /* Keep the bottom-right grip below the title buttons, even for short
     * client surfaces. Title buttons are dispatched before edges.
     * fx-resize round 2 (review F5): the corner covers the whole status-bar
     * size grip libdeskui draws there (DESK_CLIENT_GRIP inside the border),
     * as Wine 10.0 comctl32/status.c:967-988 STATUSBAR_WMNCHitTest answers
     * HTBOTTOMRIGHT across the grip's whole width; it was 12 px of frame,
     * so the grip's outer ridge went to the status bar. */
    int corner = DESK_BORDER + DESK_CLIENT_GRIP < 12 ? 12 : DESK_BORDER + DESK_CLIENT_GRIP;
    if (x >= f.x+f.w-corner && y >= f.y+f.h-corner && y >= f.y+DESK_TITLE)
        edge = DESK_EDGE_RIGHT | DESK_EDGE_BOTTOM;
    return edge;
}
static void trail_damage(struct desktop *d)
{
    for(unsigned k=0;k<d->pointer_trail_count;k++)
        desk_damage_add(&d->damage,(struct desk_box){d->pointer_trail[k].x-64,d->pointer_trail[k].y-64,128,128},d->width,d->height);
}
extern int desk_sescreen_cursor(const struct desktop *) __attribute__((weak));
/* The AppStarting state (the arrow with the hourglass): a launch the shell
 * queued (5 s), a Win32 start the kernel still counts until its first window
 * is presented, or a native client spawned less than 5 s ago that has not
 * drawn its first frame. fx-deskspin: also what background shell work (the
 * shortcut worker's scans) gives way to. */
int desk_launch_starting(const struct desktop *d)
{
    if (d->launch_link_until>d->now_ns || d->launch_run_until>d->now_ns ||
        (d->launch_remote_count && d->launch_remote_until>d->now_ns)) return 1;
    for (int k=0;k<DESK_CLIENTS;k++) {
        const struct desk_client *c=&d->clients[k];
        if (c->channel>=0 && !c->launch_feedback_remote &&
            (c->spawn_pending || c->awaiting_frame || c->launch_frame_pending) &&
            d->now_ns>=c->launched_ns && d->now_ns-c->launched_ns<5000000000ull) return 1;
    }
    return 0;
}
void desk_cursor_update(struct desktop *d)
{
    unsigned shape=DESK_CURSOR_ARROW, edges=0;
    int card=desk_sescreen_cursor ? desk_sescreen_cursor(d) : -1;   /* fx-sessionend: the session-end card's pointer */
    if (card>=0) shape=(unsigned)card;
    else if (d->power.state || d->sh.user_gate) {
        /* The power / logon dialog owns pointer feedback while it blocks clients. */
    } else if (d->shell && d->sh.dnd.active && !d->sh.dnd.menu) {
        /* fx-19: IDropSource::GiveFeedback default cursors for the effect. */
        unsigned e=d->sh.dnd.effect;
        shape=e==1 ? DESK_CURSOR_DRAG_COPY : e==2 ? DESK_CURSOR_DRAG_MOVE : e==4 ? DESK_CURSOR_DRAG_LINK : DESK_CURSOR_FORBIDDEN;
    } else if (d->drag>=0) {
        shape=DESK_CURSOR_MOVE; edges=d->resize_edges;
    } else if (d->routed_buttons && desk_routed_target(d)>=0) {
        shape=d->clients[desk_routed_target(d)].cursor;
    } else if (!d->sh.levels && !d->sh.switcher && !d->sh.volume_open && !d->sh.network_open &&
               !d->sh.media_open && !d->sh.power_open && !(desk_shell_notification_hit && desk_shell_notification_hit(d,d->mouse_x,d->mouse_y))) {
        int i=desk_hit(d,d->mouse_x,d->mouse_y);
        if (i>=0) {
            struct desk_client *c=&d->clients[i];
            int modal=desk_modal_target(d,i);
            /* Windows 98 keeps the plain arrow over a disabled owner (a click only beeps and flashes its dialog);
             * the pointer inside the dialog itself is the dialog's own cursor. */
            if (modal!=i && !desk_contains(d->clients[modal].frame,d->mouse_x,d->mouse_y)) shape=DESK_CURSOR_ARROW;
            else if (modal!=i) {
                c=&d->clients[modal];
                if (!c->unresponsive && !c->closing && desk_contains(desk_content(c),d->mouse_x,d->mouse_y)) shape=c->cursor;
            }
            else if (c->unresponsive || c->closing) shape=DESK_CURSOR_BUSY;
            else {
                edges=desk_title_code(d,d->mouse_x,d->mouse_y) ? 0 : desk_resize_hit(c,d->mouse_x,d->mouse_y);
                if (!edges && desk_contains(desk_content(c),d->mouse_x,d->mouse_y)) {
                    shape=c->cursor;
                }
            }
        }
        if (shape==DESK_CURSOR_ARROW && !edges && d->shell) shape=desk_shell_cursor(d);

    }
    if (edges) {
        unsigned horizontal=edges&(DESK_EDGE_LEFT|DESK_EDGE_RIGHT), vertical=edges&(DESK_EDGE_TOP|DESK_EDGE_BOTTOM);
        if (!vertical) shape=DESK_CURSOR_RESIZE_EW;
        else if (!horizontal) shape=DESK_CURSOR_RESIZE_NS;
        else shape=edges==(DESK_EDGE_LEFT|DESK_EDGE_TOP) || edges==(DESK_EDGE_RIGHT|DESK_EDGE_BOTTOM) ?
            DESK_CURSOR_RESIZE_NWSE : DESK_CURSOR_RESIZE_NESW;
    }
    unsigned old_custom=d->v3_cursor_id, old_slot=d->v3_cursor_slot, old_hidden=d->v3_cursor_hidden;
    d->v3_cursor_id=0; d->v3_cursor_hidden=0;
    int vi=d->v3_pointer_window ? d->v3_pointer_window-1 : desk_hit(d,d->mouse_x,d->mouse_y);
    if (card<0 && vi>=0 && desk_modal_target(d,vi)==vi && !d->sh.user_gate && !d->sh.levels && !d->sh.switcher && !d->power.state && d->drag<0) {
        struct desk_client *vc=&d->clients[vi];
        if (vc->version==DESK_V3_VERSION && (d->v3_pointer_window || desk_contains(desk_content(vc),d->mouse_x,d->mouse_y))) {
            d->v3_cursor_id=vc->v3_cursor; d->v3_cursor_slot=(unsigned)vi;
            d->v3_cursor_hidden=vc->v3_visibility<0 || (vc->v3_pointer&DESK_V3_HIDDEN);
        } else if (vc->dosbox && d->v3_pointer_window==vi+1) d->v3_cursor_hidden=(vc->v3_pointer&DESK_V3_HIDDEN)!=0;
    }
    /* Startup feedback decorates only the system's default arrow. Client
     * shapes and visibility, interactive operations and full-screen ownership
     * retain precedence. Requests time out even during a slow spawn. */
    int starting=desk_launch_starting(d);
    if (starting && shape==DESK_CURSOR_ARROW && !d->v3_cursor_id && !d->v3_cursor_hidden &&
        !d->v3_lease_state && !d->power.state && !d->sh.user_gate && d->drag<0 && !d->sh.dnd.active) {
        shape=DESK_CURSOR_ARROW_BUSY;
    }
    if (old_custom!=d->v3_cursor_id || old_slot!=d->v3_cursor_slot || old_hidden!=d->v3_cursor_hidden) {
        trail_damage(d);d->pointer_trail_count=0;d->cursor_dirty=1;
    }
    if (shape>=DESK_CURSOR_COUNT) shape=DESK_CURSOR_ARROW;
    if (d->cursor_shape!=shape) { trail_damage(d);d->cursor_shape=shape; d->cursor_dirty=1; }
}
/* fx-w32resize: "Show window contents while dragging" (SPI_GETDRAGFULLWINDOWS,
 * Display Properties > Effects); without it a move or a size shows the
 * outline and places the window once, when the button is released. */
static int full_drag(void)
{
    return !desk_appearance_active || (desk_appearance.effects&AP_FULL_DRAG);
}
static unsigned sizemove_flags(int keyboard)
{
    return (full_drag() ? DESK_SIZEMOVE_FULL : 0u) | (keyboard ? DESK_SIZEMOVE_KEYBOARD : 0u);
}
void desk_geometry_begin(struct desktop *d, int i, int size)
{
    if (i<0 || i>=DESK_CLIENTS || !d->clients[i].window || d->clients[i].minimized ||
        d->clients[i].zoomed || desk_modal_target(d,i)!=i || (size && !d->clients[i].resizable)) return;
    desk_focus(d,i);
    struct ciuki_input_event e={.monotonic_ns=d->now_ns};
    release(d,&e);
    d->drag=i; d->keyboard_geometry=size ? 2 : 1;
    d->resize_edges=0; /* keyboard Size waits for the first arrow to pick an edge */
    d->resize_start=d->clients[i].frame;
    d->geometry_zoomed=d->clients[i].zoomed; d->geometry_restore=d->clients[i].restore;
    /* fx-w32resize: a keyboard Move enters the loop now; a keyboard Size when
     * the first arrow picks the edge (Wine start_size_move). */
    if (!size) desk_sizemove_begin(d,i,0,sizemove_flags(1));
    desk_cursor_update(d);
}
void desk_geometry_end(struct desktop *d, int cancel)
{
    int i=d->drag;
    int size=d->keyboard_geometry==2 || d->resize_edges, outline=d->geometry_outline;
    /* fx-w32resize: a Win32 window's loop ends here. With full drag the last
     * position reaches the program before WM_EXITSIZEMOVE; with the outline,
     * or cancelled, the final placement follows it (Wine 10.0 defwnd.c
     * sys_command_size_move). */
    if (i>=0) desk_sizemove_end(d,i,cancel,outline);
    if(outline) {
        desk_damage_outline(&d->damage,d->geometry_preview,d->width,d->height);
        d->geometry_outline=0;
        if(i>=0 && !cancel) {
            if (size) desk_resize(d,i,d->geometry_preview);
            else desk_move(d,i,d->geometry_preview.x,d->geometry_preview.y);
        }
    }
    if (i>=0 && cancel && d->clients[i].window && !outline) {
        d->resize_edges=0;
        if (size) desk_resize(d,i,d->resize_start);
        else desk_move(d,i,d->resize_start.x,d->resize_start.y);
        d->clients[i].zoomed=d->geometry_zoomed; d->clients[i].restore=d->geometry_restore;
    }
    if (i>=0 && cancel && d->clients[i].window && outline) {
        d->clients[i].zoomed=d->geometry_zoomed; d->clients[i].restore=d->geometry_restore;
    }
    /* fx-bc-ax8: a moved tool window tells its program where it is now. */
    if (i>=0 && d->clients[i].window && !d->resize_edges && d->keyboard_geometry!=2) desk_owned_moved(d,i);
    d->keyboard_geometry=0; d->drag=-1; d->resize_edges=0;
    desk_cursor_update(d);
}
/* Title-button hover and press: the compositor paints them from the pointer
 * (desk_title_code); this repaints the boxes whose state changed. */
static void title_track(struct desktop *d)
{
    int hot = desk_title_code(d, d->mouse_x, d->mouse_y);
    if (hot == d->title_hot) return;
    desk_damage_add(&d->damage, desk_title_code_box(d, d->title_hot), d->width, d->height);
    desk_damage_add(&d->damage, desk_title_code_box(d, hot), d->width, d->height);
    d->title_hot = hot;
}
static void title_press(struct desktop *d, int code)
{
    if (code == d->title_down) return;
    desk_damage_add(&d->damage, desk_title_code_box(d, d->title_down), d->width, d->height);
    desk_damage_add(&d->damage, desk_title_code_box(d, code), d->width, d->height);
    d->title_down = code;
}
static int32_t axis(int32_t old, int32_t delta, uint32_t limit)
{
    int64_t n = (int64_t)old + delta;
    if (n < 0) return 0;
    if (n >= limit) return (int32_t)limit - 1;
    return (int32_t)n;
}
/* q3vid: while a full-screen lease is active the screen is the leased mode
 * (Windows 98: ChangeDisplaySettings sets the desktop to that resolution and
 * the cursor is confined to the screen; Wine 9 win32u/input.c
 * clip_fullscreen_window clips the cursor to the monitor of a foreground
 * full-screen window). The desktop keeps its own coordinate space during
 * the lease, so the leased screen is the box at the origin that the lease
 * window covers: the mode times the window's scale. T23 a92b2aa0: after
 * Quake III's vid_restart to 512x384 the pointer stayed at the desktop's
 * centre (512,384), just outside that screen; a click there activated the
 * desktop and revoked the lease while the renderer was opening. */
int desk_lease_screen(const struct desktop *d, struct desk_box *out)
{
    if (d->v3_lease_state!=1 || d->v3_lease_composed || !d->v3_lease_w || !d->v3_lease_h || !d->width || !d->height) return 0;
    uint32_t scale=1;
    for (int k=0;k<DESK_CLIENTS;k++) {
        const struct desk_client *c=&d->clients[k];
        if (c->window && c->window_id && c->window_id==d->v3_lease_window && c->v3_scale) { scale=c->v3_scale; break; }
    }
    uint64_t w=(uint64_t)d->v3_lease_w*scale, h=(uint64_t)d->v3_lease_h*scale;
    if (w>d->width) w=d->width;
    if (h>d->height) h=d->height;
    *out=(struct desk_box){0,0,(int)w,(int)h};
    return 1;
}
void desk_lease_pointer_confine(struct desktop *d)
{
    struct desk_box b;
    if (!desk_lease_screen(d,&b)) return;
    int32_t x=d->mouse_x<b.x ? b.x : d->mouse_x>=b.x+b.w ? b.x+b.w-1 : d->mouse_x;
    int32_t y=d->mouse_y<b.y ? b.y : d->mouse_y>=b.y+b.h ? b.y+b.h-1 : d->mouse_y;
    if (x!=d->mouse_x || y!=d->mouse_y) { d->mouse_x=x; d->mouse_y=y; d->cursor_dirty=1; }
}
/* G25: the accessibility filters (access_desktop.c) are weak, like the shell: programs linking this file
 * without them see the raw stream. */
extern int desk_access_filter(struct desktop *, const struct ciuki_input_event *) __attribute__((weak));
extern int desk_access_shortcut(struct desktop *, int code, int value) __attribute__((weak));
extern void desk_access_resync(struct desktop *) __attribute__((weak));
static void route_input(struct desktop *d, const struct ciuki_input_event *in);
static void input(struct desktop *d, const struct ciuki_input_event *in)
{
    /* Preserve the timestamp of a deferred menu action across the remaining
     * input batch. Immediate icon/menu actions consume it in launch_program. */
    if (d->action < 0) d->launch_click_ns = in->monotonic_ns ? in->monotonic_ns : d->now_ns;
    uint64_t stamp=in->monotonic_ns ? in->monotonic_ns : d->now_ns;
    if (stamp && stamp<=d->now_ns && (!d->frame_input_ns || stamp<d->frame_input_ns))
        d->frame_input_ns=stamp;
    d->inputs++;
    /* fx-followups8 (round 2, review F1): ends the native default's attempt, but only a press made once this
     * desktop instance has drawn a frame: a press at the frozen screen of a crashed instance, or one queued before the
     * restarted desktop showed anything, is no confirmation of a picture that was never seen. */
    if (d->presents && desk_dd_confirms(in)) d->confirm_inputs++;
    /* fx-t31-ui: the newest kernel input the desktop's state includes. */
    if (in->sequence && in->source!=DESK_ACCESS_SOURCE && (int32_t)(in->sequence-d->input_sequence)>0)
        d->input_sequence=in->sequence;
    d->last_input_ns=d->now_ns ? d->now_ns : stamp;
    /* fx-xprocwin round 2: a press is the desktop's own until route() hands
     * it to a program. LockSetForegroundWindow (Remarks): "The system
     * automatically enables calls to SetForegroundWindow if the user presses
     * the ALT key or takes some action that causes the system itself to
     * change the foreground window (for example, clicking a background
     * window)." */
    int press=(in->type==CIUKI_INPUT_KEY && in->value==1) || (in->type==CIUKI_INPUT_BUTTON && in->value);
    int focus_before=d->focus;
    if (press) desk_fg_press(d,-1);
    if (in->type==CIUKI_INPUT_KEY && in->value==1 && (in->code==0x38 || in->code==0x138)) d->fg.lock_pid=0;
    if (d->input_pending) d->input_pending();
    if (in->monotonic_ns && d->now_ns>=in->monotonic_ns &&
        d->now_ns-in->monotonic_ns>d->stats.input_lag_ns)
        d->stats.input_lag_ns=d->now_ns-in->monotonic_ns;
    if (in->monotonic_ns && d->now_ns>=in->monotonic_ns &&
        d->now_ns-in->monotonic_ns>d->pending_input_lag_ns)
        d->pending_input_lag_ns=d->now_ns-in->monotonic_ns;
    route_input(d,in);
    if (press && d->focus!=focus_before) d->fg.lock_pid=0;
}
/* fx-menuhold: everything after the input statistics, so a held keyboard
 * event replays through exactly the path it would have taken on arrival. */
extern int desk_sescreen_input(struct desktop *, const struct ciuki_input_event *) __attribute__((weak));
static void route_input(struct desktop *d, const struct ciuki_input_event *in)
{
    struct ciuki_input_event e = *in;
    uint64_t stamp=in->monotonic_ns ? in->monotonic_ns : d->now_ns;
    int absolute=0;
    if (e.type==CIUKI_INPUT_ABSOLUTE) {
        /* fx-usbhid: a USB tablet's position (0..65535 across the screen,
         * Windows MOUSEEVENTF_ABSOLUTE) becomes the motion to that point,
         * for every consumer below (power card, logon gate, shell, programs).
         * Windows scales it to the screen and applies no pointer speed;
         * programs see ordinary mouse moves, and one reading relative
         * motion sees the difference, as DirectInput reports it. The kernel
         * moves the hardware pointer with the same arithmetic
         * (drivers/pointer_track_core.h ptrack_absolute_axis). */
        if (e.value<0 || e.value>65535 || e.value2<0 || e.value2>65535) return;
        int32_t tx=d->width>1 ? (int32_t)((int64_t)e.value*(int32_t)(d->width-1)/65535) : 0;
        int32_t ty=d->height>1 ? (int32_t)((int64_t)e.value2*(int32_t)(d->height-1)/65535) : 0;
        e.type=CIUKI_INPUT_MOTION; e.value=tx-d->mouse_x; e.value2=ty-d->mouse_y;
        absolute=1; d->pointer_absolute=1;   /* fx-gamecursor */
    }
    if (d->sh.want_power && !d->sh.gate && !d->power.state) return;
    /* fx-sessionend: the session-end card takes its keys and clicks (End
     * Now, Cancel, Force, OK); motion still moves the pointer below. */
    if (desk_sescreen_input && e.type!=CIUKI_INPUT_MOTION && desk_sescreen_input(d,&e)) return;
    if (d->power.state) {
        if (e.type==CIUKI_INPUT_MOTION) {
            d->cursor_dirty=1;
            int32_t dx=e.value, dy=e.value2;
            if (e.source!=DESK_ACCESS_SOURCE && !absolute) desk_shell_scale_motion(d,&dx,&dy);
            d->mouse_x=axis(d->mouse_x,dx,d->width); d->mouse_y=axis(d->mouse_y,dy,d->height);
        }
        desk_track_sources(d);
        desk_power_input(d,&e);
        return;
    }
    /* The interim logon/lock gate consumes motion before the ordinary cursor
     * handler. Its relative hardware deltas use the same session ballistics;
     * tablet differences and MouseKeys steps already name pixel distances.
     * A suspended gate discards input without advancing fractional carry. */
    if (d->shell && d->sh.user_gate>0 && e.type==CIUKI_INPUT_MOTION &&
        e.source!=DESK_ACCESS_SOURCE && !absolute)
        desk_shell_scale_motion(d,&e.value,&e.value2);
    if (d->shell && desk_logon_input(d,&e)) return;
    if (d->shell) {
        /* fx-menuhold: Windows 98 type-ahead. Keys that wait for a Start-menu
         * snapshot hold every later keyboard event in arrival order; a cut
         * input stream first delivers what is held. */
        if (e.type==CIUKI_INPUT_RESYNC) desk_shell_typeahead_flush(d);
        else if ((e.type==CIUKI_INPUT_KEY || e.type==CIUKI_INPUT_TEXT) && desk_shell_typeahead(d,&e)) return;
    }
    switch (e.type) {
    case CIUKI_INPUT_CONSUMER: {
        if (e.lost_count!=CIUKI_HID_VERSION || e.code<1 || e.code>8 || e.value<0 || e.value>1) break;   /* fx-usbhid: 7/8 brightness */
        if (d->shell && desk_shell_consumer(d,(unsigned)e.code,e.value)) break;
        /* The native Music Player already owns media commands/playlist state.
         * Prefer its focused window, otherwise its most recent live window. */
        int target=-1;
        for (unsigned i=0;i<DESK_CLIENTS;i++) {
            const struct desk_client *c=&d->clients[i];
            if (!c->window || c->closing || strcmp(c->application,"/Programs/music")) continue;
            if (target<0 || c->order>d->clients[target].order) target=(int)i;
            if ((int)i==d->focus) { target=(int)i; break; }
        }
        if (target>=0) route(d,target,DESK_KEY,&e);
        break;
    }
    case CIUKI_INPUT_RESYNC:
        d->sh.alt_digits=0;
        d->pointer_resync=1;
        /* fx-lockspin: the console changed hands (LOGON's secure screen
         * returned it, a full-screen session ended): a refused-frame wait
         * ends now, so the retained damage is presented at once. */
        if (d->refused_frames) { d->refused_frames=0; d->next_frame_ns=0; }
        (void)desk_pointer_sync(d); /* before any following motion in this batch */
        d->logon_query = 1;   /* sec-user-03: activation after the secure console; ask LOGON */
        if (desk_access_resync) desk_access_resync(d);
        desk_v3_pointer_release(d);
        /* The input stream was cut: keys are released below, and the screen may
         * have been owned by someone else meanwhile (a DOS full-screen session
         * restores the desktop mode and sends exactly this event). Since f2-65
         * the desktop presents only on damage, so repaint everything: the
         * display waits for a full frame after a restore before it allows the
         * next mode change (display_fullscreen_begin: awaiting_frame).
         * fx-animfluid round 5: a frame composed while the console was concealed
         * (desk_reveal_concealed) is the scene already: present it, do not compose it again. */
        desk_damage_add(desk_reveal_presentable(d) ? &d->present_damage : &d->damage,
                        (struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},d->width,d->height);
        d->cursor_dirty = 1;
        /* With a 2D engine the compositor presents damage as row spans and
         * engine copies while the scanout is trusted; the kernel's full-frame
         * check needs one whole-screen present, so distrust the scanout. */
        d->scanout_valid = 0;
        if (d->keyboard_geometry) desk_geometry_end(d,1);
        if (d->shell && d->sh.bar_drag) {
            d->sh.cfg.taskbar_edge=d->sh.bar_origin_edge;d->sh.cfg.taskbar_size=d->sh.bar_origin_size;
            d->sh.bar_drag=d->sh.bar_resize=0;desk_shell_geometry(d);
        }
        d->sh.custom_drag=-1;d->sh.custom_dragging=0;d->sh.address_focus=0;
        if (d->keyboard_geometry || d->geometry_outline) desk_geometry_end(d,1);
        if (d->shell && d->sh.dnd.active) desk_shell_drag_cancel(d);   /* fx-19: a cut input stream ends a drag */
        release(d, &e); d->drag = -1; d->resize_edges=0;
        if (d->shell) {
            const int modifiers[]={0x38,0x138,0x1D,0x11D,0x2A,0x36};
            for (unsigned k=0;k<sizeof(modifiers)/sizeof(modifiers[0]);k++) desk_shell_key(d,modifiers[k],0);
            d->sh.logo_down=0; d->sh.logo_keys=0; memset(d->sh.chord,0,sizeof(d->sh.chord));
        }
        d->layout_alt=d->layout_shift=d->layout_ctrl=d->layout_right_alt=d->layout_chord=d->text_dead=0;
        memset(d->layout_keys,0,sizeof(d->layout_keys));d->layout_blocked=0;
        d->buttons = (uint32_t)e.value & 7u;
        if(d->shell && d->sh.cfg.mouse_swap)d->buttons=(d->buttons&~3u)|((d->buttons&1)<<1)|((d->buttons&2)>>1);
        route(d, d->focus, DESK_KEY, &e);
        break;
    case CIUKI_INPUT_KEY:
        if (e.code < 0 || e.code > 0x200 || e.value < 0 || e.value > 2) break;
        d->text_routed=0;
        if(e.value==1 && e.code==0x3a)d->text_caps^=1;
        if (e.code < 0 || e.code > 0x200 || e.value < 0 || e.value > 2) break;
        if (d->drag>=0 && !d->keyboard_geometry && e.code==0x01 && e.value) { desk_geometry_end(d,1); break; }
        if (d->keyboard_geometry) {
            if (e.code==0x38 || e.code==0x138 || e.code==0x1d || e.code==0x11d || e.code==0x2a || e.code==0x36) {
                if ((e.code==0x38 || e.code==0x138) && !e.value) { d->sh.alt_used=1; d->sh.alt_routed=0; }
                if (d->shell) desk_shell_key(d,e.code,e.value);
                break;
            }
            if (!e.value) break;
            if (e.code==0x01 || e.code==0x1c) { desk_geometry_end(d,e.code==0x01); break; }
            int dx=e.code==0x14d ? 8 : e.code==0x14b ? -8 : 0;
            int dy=e.code==0x150 ? 8 : e.code==0x148 ? -8 : 0;
            struct desk_box f=d->clients[d->drag].frame;
            if (d->keyboard_geometry==2) {
                struct desk_client *c=&d->clients[d->drag];
                if (!d->resize_edges) {
                    d->resize_edges=dx<0 ? DESK_EDGE_LEFT : dx>0 ? DESK_EDGE_RIGHT :
                        dy<0 ? DESK_EDGE_TOP : dy>0 ? DESK_EDGE_BOTTOM : 0;
                    if (d->resize_edges) desk_sizemove_begin(d,d->drag,desk_wmsz_edge(d->resize_edges),sizemove_flags(1));
                }
                if (dx && c->step_width>8) dx=dx>0 ? (int)c->step_width : -(int)c->step_width;
                if (dy && c->step_height>8) dy=dy>0 ? (int)c->step_height : -(int)c->step_height;
                if (d->resize_edges&DESK_EDGE_LEFT) { f.x+=dx; f.w-=dx; }
                if (d->resize_edges&DESK_EDGE_RIGHT) f.w+=dx;
                if (d->resize_edges&DESK_EDGE_TOP) { f.y+=dy; f.h-=dy; }
                if (d->resize_edges&DESK_EDGE_BOTTOM) f.h+=dy;
                desk_resize(d,d->drag,f);
            }
            else desk_move(d,d->drag,f.x+dx,f.y+dy);
            break;
        }
        /* A tray menu may belong to a hidden/unfocused window. Esc still
         * ends its capture; it must not depend on activating that owner.
         * Focused owners retain their toolkit's one-level cascade handling. */
        if (e.code == DU_KEY_ESC && e.value == 1) {
            int popup = -1;
            for (int k = 0; k < DESK_CLIENTS; k++) {
                const struct desk_client *c = &d->clients[k];
                if (c->window && !c->minimized && desk_noactivate(c) &&
                    (popup < 0 || c->order > d->clients[popup].order)) popup = k;
            }
            if (popup >= 0 && desk_window_slot(d, d->clients[popup].owner_id) != d->focus) {
                desk_popups_dismiss(d, -1, d->mouse_x, d->mouse_y);
                break;
            }
        }
        /* G25 Magnifier shortcuts (Windows logo key with the arrows and Page keys). */
        if (d->shell && desk_access_shortcut && desk_access_shortcut(d, e.code, e.value)) break;
        /* Shell shortcuts and menus (shell.c): Win, Ctrl+Esc, Alt+Tab, Alt+F4, menu keys, built-in windows. */
        if (d->shell && desk_shell_key(d,e.code,e.value)) {if(d->layout_chord)d->sh.alt_used=1;break;}
        if(d->layout_chord)d->sh.alt_used=1;
        d->keys[e.code] = (uint8_t)(e.value != 0 && d->focus >= 0);
        route(d, d->focus, DESK_KEY, &e);
        if(e.value){d->text_scan=(unsigned)e.code;d->text_routed=1;}
        break;
    case CIUKI_INPUT_TEXT:
        if(d->shell && !ciuki_input_committed(e.source,e.sequence,e.generation)) {
            if(!d->text_routed)break;
            unsigned mods=(d->sh.modifiers&DU_SHIFT ? CIUKI_KEYMAP_SHIFT : 0) |
                (d->sh.alt_code==0x138 ? CIUKI_KEYMAP_ALTGR : 0) | (d->text_caps ? CIUKI_KEYMAP_CAPS : 0);
            unsigned ch=ciuki_input_char(d->sh.cfg.keyboard,d->text_scan,mods);
            /* fx-bksp: a key whose character no layout table holds keeps the
             * kernel's control character (Backspace '\b', Tab '\t', Enter
             * '\r'): since fx-layouts (2026-10-29) it reached a Win32/Win16
             * program as 0 or not at all, so Backspace erased nothing in an
             * edit control. Native toolkits take text >= 32 only. */
            if(!ch && e.code>0 && (e.code<32 || e.code==127) &&
               ciuki_input_control_key(d->text_scan)!=-2) ch=(unsigned)e.code;
            if(!ch && (d->focus<0 || !d->clients[d->focus].v3_peer))break;
            e.code=(int)ch; /* USER may have a different thread-local HKL. */
        }
        route(d,d->focus,DESK_KEY,&e);break;
    case CIUKI_INPUT_WHEEL:
        if (d->shell && desk_shell_wheel(d, e.value)) break;
        route(d, d->focus, DESK_MOTION, &e);
        if (e.source==3 && e.value && d->usb_wheel_records<16) {
            char record[64];
            int n=snprintf(record,sizeof(record),"[desktop] usb wheel value=%d\n",e.value);
            d->usb_wheel_records++;
            /* One console publication, including on ordinary boots. No
             * stdio buffering/flush can hold back the consumption record. */
            if (n>0 && n<(int)sizeof(record)) (void)write(STDERR_FILENO,record,(size_t)n);
        }
        break;
    case CIUKI_INPUT_HWHEEL:
        /* fx-usbhid: a USB mouse's horizontal wheel (AC Pan) goes where the
         * vertical wheel goes (Windows: WM_MOUSEHWHEEL to the focus window);
         * DOS windows have no horizontal wheel. */
        if (d->focus>=0 && !d->clients[d->focus].dosbox) route(d, d->focus, DESK_MOTION, &e);
        break;
    case CIUKI_INPUT_MOTION:
        if(d->shell && d->sh.cfg.mouse_trails>1 && !d->v3_cursor_id && !d->v3_cursor_hidden) {
            for(unsigned k=0;k<d->pointer_trail_count;k++)
                desk_damage_add(&d->damage,(struct desk_box){d->pointer_trail[k].x-64,d->pointer_trail[k].y-64,128,128},d->width,d->height);
            unsigned count=(unsigned)d->sh.cfg.mouse_trails;if(count<2)count=2;
            if(d->pointer_trail_count<count)d->pointer_trail_count++;
            for(unsigned k=d->pointer_trail_count-1;k;k--)d->pointer_trail[k]=d->pointer_trail[k-1];
            d->pointer_trail[0].x=d->mouse_x;d->pointer_trail[0].y=d->mouse_y;d->pointer_trail[0].until=d->now_ns+150000000;
            desk_damage_add(&d->damage,(struct desk_box){d->mouse_x-64,d->mouse_y-64,128,128},d->width,d->height);
        }
        if (d->v3_pointer_window) {
            int vi=d->v3_pointer_window-1;
            struct desk_client *vc=&d->clients[vi];
            if ((vc->v3_pointer&DESK_V3_RELATIVE) && d->focus>=0 && d->clients[d->focus].pid==vc->pid)
                route(d,vi,DESK_V3_RELATIVE_EVENT,&e);
        }
        d->cursor_dirty=1;
        {
            int32_t dx = e.value, dy = e.value2;
            if (e.source != DESK_ACCESS_SOURCE && !absolute) desk_shell_scale_motion(d, &dx, &dy);   /* Control Panel mouse speed; 1:1 by default; MouseKeys steps are exact pixels */
            d->mouse_x = axis(d->mouse_x, dx, d->width);
            d->mouse_y = axis(d->mouse_y, dy, d->height);
            desk_lease_pointer_confine(d);   /* q3vid: the leased mode is the screen */
        }
        if (d->v3_pointer_window) {
            struct desk_client *vc=&d->clients[d->v3_pointer_window-1];
            if (vc->v3_pointer&DESK_V3_CLIP) {
                struct desk_box b=vc->v3_clip;
                if (d->mouse_x<b.x) d->mouse_x=b.x;
                if (d->mouse_x>=b.x+b.w) d->mouse_x=b.x+b.w-1;
                if (d->mouse_y<b.y) d->mouse_y=b.y;
                if (d->mouse_y>=b.y+b.h) d->mouse_y=b.y+b.h-1;
            }
        }
        desk_track_sources(d);
        /* fx-deskselect: a later move of the same batch is queued: the
         * position above is kept and that move takes it to the shell, the
         * window manager and the programs (desk_input_batch). */
        if (d->motion_follows) { d->drain.coalesced++; break; }
        if (desk_console_pointer && desk_console_pointer(d)) break;
        if (d->shell) desk_shell_motion(d);
        /* fx-19: during a drag the shell owns the pointer; no client sees motion. */
        if (d->shell && d->sh.dnd.active && !d->sh.dnd.menu) break;
        if (d->drag >= 0 && !d->keyboard_geometry) {
            if (d->resize_edges) {
                struct desk_box f = d->resize_start;
                int dx = d->mouse_x-d->drag_x, dy = d->mouse_y-d->drag_y;
                if (d->resize_edges & DESK_EDGE_LEFT) { f.x += dx; f.w -= dx; }
                if (d->resize_edges & DESK_EDGE_RIGHT) f.w += dx;
                if (d->resize_edges & DESK_EDGE_TOP) { f.y += dy; f.h -= dy; }
                if (d->resize_edges & DESK_EDGE_BOTTOM) f.h += dy;
                /* fx-w32resize: without "Show window contents while
                 * dragging" a size shows the outline of the frame it would
                 * take and sizes the window once, at the release (Windows 98
                 * draws the moving frame and makes one SetWindowPos: Wine
                 * 10.0 defwnd.c sys_command_size_move, draw_moving_frame). */
                if (!full_drag()) {
                    if(d->geometry_outline) desk_damage_outline(&d->damage,d->geometry_preview,d->width,d->height);
                    d->geometry_preview=desk_resize_proposal(d,d->drag,f);
                    d->geometry_outline=1;
                    desk_damage_outline(&d->damage,d->geometry_preview,d->width,d->height);
                } else desk_resize(d, d->drag, f);
            } else if(!full_drag()) {
                if(d->geometry_outline) desk_damage_outline(&d->damage,d->geometry_preview,d->width,d->height);
                d->geometry_preview=d->clients[d->drag].frame;
                d->geometry_preview.x=d->mouse_x-d->drag_x; d->geometry_preview.y=d->mouse_y-d->drag_y;
                d->geometry_outline=1;
                desk_damage_outline(&d->damage,d->geometry_preview,d->width,d->height);
            } else desk_move(d, d->drag, d->mouse_x - d->drag_x, d->mouse_y - d->drag_y);
        } else title_track(d);
        int target=d->v3_pointer_window && (d->clients[d->v3_pointer_window-1].v3_pointer&DESK_V3_CAPTURE) ?
            d->v3_pointer_window-1 : d->routed_buttons ? desk_routed_target(d) : desk_hit(d,d->mouse_x,d->mouse_y);
        if (d->drag < 0 && target>=0 && desk_modal_target(d,target)==target) {
            struct desk_box content = desk_content(&d->clients[target]);
            /* MOTION carries client-relative absolute position in value/value2;
             * original delta is intentionally replaced at the protocol boundary. */
            unsigned scale=d->clients[target].v3_scale ? d->clients[target].v3_scale : 1;
            e.code = 0; e.value = (d->mouse_x-content.x)/(int)scale; e.value2 = (d->mouse_y-content.y)/(int)scale;
            route(d, target, DESK_MOTION, &e);
        }
        break;
    case CIUKI_INPUT_BUTTON: {
        desk_layout_cancel(d);
        if(d->shell && d->sh.cfg.mouse_swap && (e.code==CIUKI_BUTTON_LEFT || e.code==CIUKI_BUTTON_RIGHT))
            e.code=e.code==CIUKI_BUTTON_LEFT ? CIUKI_BUTTON_RIGHT : CIUKI_BUTTON_LEFT;
        if (e.code < 1 || e.code > 3 || (e.value != 0 && e.value != 1)) break;
        uint32_t mask = 1u << (e.code-1);
        if (e.value) d->buttons |= mask; else d->buttons &= ~mask;
        if (!e.value && desk_console_pointer && desk_console_pointer(d)) break;
        /* fx-stuckfire: a DOS window that received a press receives its
         * release, before any shell or menu handling (a Start menu opened
         * with the button held took the release, and the DOS mouse kept the
         * button down: Duke Nukem 3D kept firing). */
        if (!e.value && (d->routed_buttons & mask) && !d->routed_popup && d->focus >= 0 && d->clients[d->focus].dosbox) {
            d->routed_buttons &= ~mask; e.value2 = 0; route(d, d->focus, DESK_BUTTON, &e); break;
        }
        if (!e.value && e.code == CIUKI_BUTTON_LEFT) title_press(d, 0);
        if (!e.value && d->drag >= 0 && !d->keyboard_geometry && e.code == CIUKI_BUTTON_LEFT) {
            desk_geometry_end(d,0); break;
        }
        if (e.value && d->keyboard_geometry && e.code==CIUKI_BUTTON_LEFT) { desk_geometry_end(d,0); break; }
        int i = desk_hit(d,d->mouse_x,d->mouse_y);
        /* fx-pif: a click in an active exclusive-mouse DOS window takes the
         * pointer back after Alt+Tab or a menu released it. */
        if (e.value && i>=0 && i==d->focus && !d->v3_pointer_window && d->clients[i].dosbox &&
            desk_contains(desk_content(&d->clients[i]),d->mouse_x,d->mouse_y)) desk_dos_pointer(d);
        if (d->v3_pointer_window && (d->clients[d->v3_pointer_window-1].v3_pointer&DESK_V3_CAPTURE)) {
            int vi=d->v3_pointer_window-1;
            /* fx-stuckfire: an exclusive-mouse DOS window's press is routed
             * too, so a release after the capture ended (menu, switcher)
             * still reaches it and a focus change releases it (release()). */
            if (d->clients[vi].dosbox && vi==d->focus) {
                if (e.value) d->routed_buttons|=mask; else d->routed_buttons&=~mask;
            }
            e.value2=0; route(d,vi,DESK_BUTTON,&e); break;
        }
        /* fx-owned-dialogs-2: a press outside a program's open menus, lists
         * and tooltips ends them (they hold the pointer, as on Windows 98). */
        if (e.value) desk_popups_dismiss(d, i, d->mouse_x, d->mouse_y);
        if (e.value && i>=0 && desk_noactivate(&d->clients[i]) && !d->routed_buttons) {
            /* A press on such a pop-up reaches it without activating it. */
            struct desk_box b=desk_content(&d->clients[i]);
            struct ciuki_input_event motion=e;
            motion.type=CIUKI_INPUT_MOTION; motion.code=0; motion.value=d->mouse_x-b.x; motion.value2=d->mouse_y-b.y;
            route(d,i,DESK_MOTION,&motion);
            d->routed_popup=d->clients[i].window_id; d->routed_buttons|=mask;
            e.value2=0; route(d,i,DESK_BUTTON,&e);
            break;
        }
        if (e.value && i>=0 && desk_noactivate(&d->clients[i])) {
            if (d->routed_popup==d->clients[i].window_id) { d->routed_buttons|=mask; e.value2=0; route(d,i,DESK_BUTTON,&e); }
            break;
        }
        if (!e.value && d->routed_popup && (d->routed_buttons & mask)) {
            int target=desk_routed_target(d);
            d->routed_buttons&=~mask; if (!d->routed_buttons) d->routed_popup=0;
            if (target>=0) { e.value2=0; route(d,target,DESK_BUTTON,&e); }
            break;
        }
        /* Start menu, taskbar, tray, desktop icons and context menus (shell.c). */
        int menu_was_open = d->shell && d->sh.levels;
        if (d->shell && desk_shell_button(d, e.code, e.value)) break;
        /* Windows 98: the owner of a modal dialog is disabled; a click on it
         * beeps, flashes the dialog's caption and activates the dialog. */
        if (e.value && i>=0 && desk_modal_target(d,i)!=i) { int modal=desk_modal_target(d,i); desk_focus(d,i); desk_modal_alert(d,modal); break; }
        if (e.value && e.code!=CIUKI_BUTTON_LEFT && i>=0) desk_focus(d,i);
        if (e.value && d->shell && i>=0 && e.code==CIUKI_BUTTON_RIGHT &&
            d->mouse_y<d->clients[i].frame.y+DESK_TITLE) {
            d->sh.menu_owner=i; desk_menu_open(d,SH_MENU_TASK,d->mouse_x,d->mouse_y); break;
        }
        if (e.value && e.code == CIUKI_BUTTON_LEFT) {
            desk_focus(d, i);
            if (i >= 0) {
                struct desk_client *c = &d->clients[i];
                title_press(d, desk_title_code(d, d->mouse_x, d->mouse_y));
                if (desk_contains(desk_close_box(c), d->mouse_x, d->mouse_y)) {
                    if (d->shell) {
                        if (d->sh.modifiers&DU_SHIFT) desk_close_folder_parents(d,i);
                        else desk_user_close(d,i);
                        break;
                    }
                    struct ciuki_message m;
                    desk_message(&m, DESK_CLOSED, 4);
                    m.data[0] = (uint8_t)c->version; m.data[2] = (uint8_t)c->minor; m.data[3] = (uint8_t)c->owned_sub;
                    d->ops.send(c->channel, &m, DONTWAIT | CIUKI_CHANNEL_NOTIFY);  /* fx-nsresponsive: no answer awaited */
                    desk_drop_client(d, i); break;
                }
                if (desk_contains(desk_help_box(c),d->mouse_x,d->mouse_y)) {
                    desk_context_help(d,i); break;   /* G15: "?" caption button */
                }
                if (d->shell && desk_contains(desk_min_box(c),d->mouse_x,d->mouse_y)) {
                    desk_minimize(d,i); break;
                }
                if (d->shell && desk_contains(desk_shade_box(c),d->mouse_x,d->mouse_y)) {
                    desk_zoom(d,i); break;
                }
                if (d->shell && desk_contains(desk_caption_icon_box(d,c),d->mouse_x,d->mouse_y)) {
                    desk_shell_caption_icon(d,i,stamp,menu_was_open); break;
                }
                unsigned edges = desk_resize_hit(c,d->mouse_x,d->mouse_y);
                if (edges) {
                    d->geometry_zoomed=c->zoomed; d->geometry_restore=c->restore;
                    c->zoomed = 0; d->drag = i; d->resize_edges = edges;
                    d->resize_start = c->frame; d->drag_x = d->mouse_x; d->drag_y = d->mouse_y;
                    d->title_click_window = -1;
                    /* fx-w32resize: the press on the sizing border enters the loop (WM_ENTERSIZEMOVE). */
                    desk_sizemove_begin(d,i,desk_wmsz_edge(edges),sizemove_flags(0));
                    break;
                }
                if ((c->v3_style&3)!=DESK_V3_POPUP && d->mouse_y < c->frame.y + DESK_TITLE) {
                    /* A stationary second title click toggles maximize. */
                    int32_t dx = d->mouse_x - d->title_click_x, dy = d->mouse_y - d->title_click_y;
                    uint64_t interval=(uint64_t)d->sh.cfg.double_click_ms*1000000ull;
                    if (d->shell && stamp && d->title_click_ns && d->title_click_window == i && stamp >= d->title_click_ns &&
                        stamp - d->title_click_ns <= interval && dx <= 4 && dx >= -4 && dy <= 4 && dy >= -4) {
                        d->title_click_window = -1;
                        /* fx-bc-ax8: a tool window is never maximised; its program hears the double-click. */
                        if (c->owned_sub && (c->v3_style&3)==DESK_V3_TOOL) desk_owned_caption(d,i);
                        else desk_zoom(d,i);
                        break;
                    }
                    d->title_click_window = i; d->title_click_ns = stamp;
                    d->title_click_x = d->mouse_x; d->title_click_y = d->mouse_y;
                    if (c->zoomed) break;
                    d->resize_edges = 0;
                    d->resize_start=c->frame; d->geometry_zoomed=c->zoomed; d->geometry_restore=c->restore;
                    d->drag = i; d->drag_x = d->mouse_x - c->frame.x;
                    d->drag_y = d->mouse_y - c->frame.y;
                    desk_sizemove_begin(d,i,0,sizemove_flags(0));   /* fx-w32resize: on the title bar */
                    break;
                }
                if (c->internal && desk_contains(desk_content(c), d->mouse_x, d->mouse_y)) {
                    desk_internal_click(d, i, d->mouse_x, d->mouse_y); break;
                }
            }
        }
        if (d->focus >= 0 && ((e.value && i == d->focus &&
            desk_contains(desk_content(&d->clients[i]), d->mouse_x, d->mouse_y)) ||
            (!e.value && (d->routed_buttons & mask)))) {
            if (e.value) {
                /* Alt is normally withheld for shell accelerators. A content
                 * click decides its destination just as an application key does. */
                if (d->shell && (d->sh.modifiers&DU_ALT) && d->sh.alt_code && !d->keys[d->sh.alt_code]) {
                    desk_route_key(d,d->sh.alt_code,1);
                    d->sh.alt_routed=1; d->sh.alt_used=1;
                }
                /* Activation can change the client after the last motion. */
                struct desk_box b=desk_content(&d->clients[i]);
                struct ciuki_input_event motion=e;
                motion.type=CIUKI_INPUT_MOTION; motion.code=0; motion.value=d->mouse_x-b.x; motion.value2=d->mouse_y-b.y;
                route(d,i,DESK_MOTION,&motion);
                d->routed_buttons |= mask;
            } else d->routed_buttons &= ~mask;
            e.value2 = 0; route(d, d->focus, DESK_BUTTON, &e);
        }
        break;
    }
    default: break;
    }
}
/* fx-q3keys: a key whose press reached the focused program gets its release,
 * whichever consumer sees the release first (a shell shortcut's state, the
 * keyboard Move/Size mode, a menu, the power card, display recovery). d->keys
 * records the presses the focus received; a focus change releases them all
 * (release()). Windows keeps the same balance: a registered hot key takes only
 * the key down (Wine 10.0 server/queue.c queue_hotkey_message returns 0 for
 * anything but WM_KEYDOWN/WM_SYSKEYDOWN), and the key up goes to the focus
 * (Microsoft Learn, WM_KEYUP: "Posted to the window with the keyboard focus
 * when a nonsystem key is released"). Upd12o: four keys of Quake III kept
 * down after their release because the shell swallowed it (shell.c). */
static int key_owed(const struct desktop *d, const struct ciuki_input_event *in)
{
    return in->type==CIUKI_INPUT_KEY && !in->value && in->code>=0 && in->code<=0x200 && d->keys[in->code];
}
static void key_settle(struct desktop *d, const struct ciuki_input_event *in, int owed, unsigned held)
{
    /* Delivered, released by a focus change, or waiting in the menu
     * type-ahead (its replay comes back through desk_input_replay). */
    if (!owed || !d->keys[in->code] || d->sh.held_count>held) return;
    struct ciuki_input_event e=*in;
    e.value2=0;
    d->keys[in->code]=0;
    if (d->focus<0) return;
    route(d,d->focus,DESK_KEY,&e);
    d->gamekeys.owed++;
}
void desk_input_replay(struct desktop *d, const struct ciuki_input_event *in)
{
    int owed=key_owed(d,in); unsigned held=d->sh.held_count;
    route_input(d,in); desk_cursor_update(d);
    key_settle(d,in,owed,held);
}
static void input_unfiltered(struct desktop *d, const struct ciuki_input_event *in)
{
    if ((d->display_recovery_state==CIUKI_DISPLAY_RECOVERY_TEXT || d->display_recovery_state==CIUKI_DISPLAY_RECOVERY_BLOCKED) &&
        in->type==CIUKI_INPUT_KEY && in->code==0x3f) {
        if (in->value==1) (void)desk_display_retry(d);
        return;
    }
    if (d->display_recovery_state==CIUKI_DISPLAY_RECOVERY_TEXT) return;
    desk_startup_key(&d->startup,in);
    if (desk_saver_input(d,in)) return;
    input(d,in); desk_cursor_update(d);
    desk_sizemove_sweep(d);   /* fx-w32resize: a loop another path ended */
}
void desk_input_unfiltered(struct desktop *d, const struct ciuki_input_event *in)
{
    int owed=key_owed(d,in); unsigned held=d->sh.held_count;
    input_unfiltered(d,in);
    key_settle(d,in,owed,held);
}
void desk_input(struct desktop *d, const struct ciuki_input_event *in)
{
    if (desk_lease_input) desk_lease_input(d);
    /* Observe physical edges before accessibility consumes a key (for
     * example Alt+Shift+PrintScreen). Replayed/sticky modifier events must
     * neither hide the intervening key nor create a second layout gesture. */
    if(d->shell && in->type==CIUKI_INPUT_KEY && in->source!=DESK_ACCESS_SOURCE &&
       in->code>=0 && in->code<=0x200 && in->value>=0 && in->value<=2)layout_key(d,in);
    /* G25: StickyKeys, FilterKeys, ToggleKeys, MouseKeys and hot keys see the stream first. */
    if (d->shell && desk_access_filter && desk_access_filter(d,in)) { desk_cursor_update(d); return; }
    desk_input_unfiltered(d,in);
}
/* fx-dinputdirect: Windows 98 feeds an exclusive full-screen program's
 * mouse from the mouse VxD to DirectInput and USER's raw input queue; the
 * shell does nothing for it. While the lease holder has the pointer
 * captured (DirectInput exclusive acquisition, SetCapture), the desktop
 * hands its pointer state to the kernel, which routes every motion, wheel
 * and main button to the program (proc/lease_input.c) in the same form this
 * file produced (RELATIVE_EVENT raw delta, MOTION client position, BUTTON);
 * keys keep this path. Anything that makes the desktop need the pointer
 * again (focus, revoke, a shell overlay, power, the logon gate, a drag, a
 * modal window, pointer trails) ends the route, and the kernel's final
 * position, speed remainders and buttons become the desktop's.
 *
 * fx-scperf round 3 (lead decision 1): a full-screen program that neither
 * captures the pointer nor uses DirectInput gets the route too (StarCraft on
 * trial upd12r: route=no-pointer-window, one desktop turn per mouse event,
 * 136-259 ms/s of desktop work at 51-150 and >150 events/s). Windows 98's
 * USER queues the mouse messages to the window under the cursor (Microsoft
 * Learn, "About Mouse Input": "A window receives a mouse message when a
 * mouse event occurs while the cursor is within the borders of the window,
 * or when the window has captured the mouse"); when the lease holder's focused window covers the whole leased screen and nothing
 * is stacked above it there, that window is under the cursor at every
 * position the pointer can take (desk_lease_pointer_confine), so routing
 * every motion and button to it in the kernel gives the program exactly the
 * messages this file's desk_hit path would. Windows 98 Resource Kit,
 * chapter 28 ("User"): "As the various input devices generate interrupts,
 * the interrupt handler converts these interrupts to messages and sends the
 * messages to a raw input thread area, which in turn passes each message to
 * the appropriate message queue" (no shell process in between). The arm
 * then carries flag COVER and the window's V3 id, whether or not that
 * window holds the capture; a capture by another window of the program
 * keeps the captured route. */
#ifdef INPUT_LEASE_ROUTE
int cfg_mouse_numerator(int speed);
/* A refused arm is remembered with this bit, so it is not retried every turn. */
#define LEASE_ROUTE_REFUSED 0x100u
/* fx-hlplay: why the route is not armed, for the [desktop] lease record
 * (upd12a had no "[input] lease route" record at all, for Quake III or
 * Half-Life, and nothing said which condition held it back). */
/* fx-scperf round 3: why the focused window I does not cover the leased
 * screen as the user sees it (0: it does). Its content box must hold the
 * leased screen, and no visible window of the same program stacked above it
 * may reach into that screen (desk_hit's hit area: the frame, plus the
 * outer resize margin of a resizable frame). While the screen is leased only
 * that program's windows are shown on it (DirectDraw's primary surface, and
 * USER's exclusive GDI presenter for its own dialogs: user32 display.c);
 * the taskbar, the top bar and other programs' windows are not drawn
 * (redraw_frame composes nothing), as nothing else is on a Windows 98 screen
 * owned by an exclusive DirectDraw program. The bar stays stacked above a
 * mode smaller than the desktop (desk_v3_restack only lifts a window that
 * covers the whole desktop), so desk_hit sent clicks in the leased screen's
 * top DESK_TOPBAR rows to an invisible shell; the route gives them to the
 * program. */
static const char *lease_cover_why(const struct desktop *d, int i)
{
    const struct desk_client *c=&d->clients[i];
    struct desk_box screen, content=desk_content(c), cut;
    if (!desk_lease_screen(d,&screen)) return "no-screen";
    if (c->version!=DESK_V3_VERSION || !c->v3_id || desk_web_client(c) || !desk_scene_visible(d,c)) return "not-covering";
    if (content.x>screen.x || content.y>screen.y || (int64_t)content.x+content.w<(int64_t)screen.x+screen.w ||
        (int64_t)content.y+content.h<(int64_t)screen.y+screen.h) return "not-covering";
    for (int k=0;k<DESK_CLIENTS;k++) {
        const struct desk_client *o=&d->clients[k];
        if (k==i || o->pid!=c->pid || o->internal || !desk_scene_visible(d,o) || !desk_layer_above(o,c)) continue;
        struct desk_box hit=o->frame;
        if (!desk_popup_sizing(o) && o->resizable && !o->collapsed && !o->zoomed) {
            int m=DESK_RESIZE_MARGIN; hit=(struct desk_box){hit.x-m,hit.y-m,hit.w+2*m,hit.h+2*m};
        }
        if (desk_intersect(hit,screen,&cut)) return "covered";
    }
    return 0;
}
static const char *lease_route_why(const struct desktop *d, int *target, int *cover)
{
    *target=-1; *cover=0;
    if (d->v3_lease_state!=1 || d->v3_lease_composed || !d->v3_lease_pid) return "no-lease";
    if (d->focus<0 || d->focus>=DESK_CLIENTS) return "no-focus";
    const struct desk_client *f=&d->clients[d->focus];
    if (f->pid!=d->v3_lease_pid) return "focus-other";
    int pointer=d->v3_pointer_window>=1 && d->v3_pointer_window<=DESK_CLIENTS ? d->v3_pointer_window-1 : -1;
    if (pointer>=0 && d->clients[pointer].pid!=d->v3_lease_pid) return "pointer-other";
    int captor=pointer>=0 && (d->clients[pointer].v3_pointer&DESK_V3_CAPTURE) ? pointer : -1;
    /* An uncaptured GDI screen routes to the process; USER hit-tests all
     * its windows. Other presenters require full coverage or capture,
     * preserving the pointer window's authority. */
    const char *covering=pointer>=0 && pointer!=d->focus ? "pointer-window" : lease_cover_why(d,d->focus);
    int i;
    if (!covering || (captor<0 && desk_v3_gdi_screen(d))) { i=d->focus; *cover=1; }
    else if (captor>=0) i=captor;
    else return covering;
    const struct desk_client *c=&d->clients[i];
    if (c->version!=DESK_V3_VERSION) return "not-v3";
    if (c->minimized || f->minimized) return "minimized";
    if (desk_modal_target(d,i)!=i) return "modal";
    if (d->power.state) return "power";
    if (d->drag>=0) return "drag";
    if (d->keyboard_geometry) return "keyboard-geometry";
    if (d->routed_buttons) return "buttons-held";
    if (d->saver_active) return "saver";
    if (desk_console_pointer && desk_console_pointer((struct desktop *)d)) return "console-pointer";
    if (d->shell && (d->sh.user_gate || d->sh.levels || d->sh.switcher || d->sh.want_power || d->sh.dnd.active))
        return "shell-overlay";
    if (d->shell && d->sh.cfg.mouse_trails>1) return "pointer-trails";
    *target=i;
    return 0;
}
static int lease_route_target(const struct desktop *d, int *cover)
{
    int i; (void)lease_route_why(d,&i,cover); return i;
}
/* fx-hlplay: "armed" (fx-scperf: "armed-cover" for a COVER route), or why
 * not; "not-covering" names the focused window's content box and the
 * leased screen, so a trial log shows what kept the route off. */
const char *desk_lease_route_state(const struct desktop *d)
{
    static char refused[80];
    if (!d->lease_route) return "unavailable";
    struct ciuki_input_lease was; memcpy(&was,d->lease_route_published,sizeof(was));
    int target, cover; const char *why=lease_route_why(d,&target,&cover);
    struct desk_box screen;
    if (why && !strcmp(why,"not-covering") && d->focus>=0 && d->focus<DESK_CLIENTS && desk_lease_screen(d,&screen)) {
        struct desk_box b=desk_content(&d->clients[d->focus]);
        snprintf(refused,sizeof(refused),"not-covering:%d,%d,%dx%d/%dx%d",b.x,b.y,b.w,b.h,screen.w,screen.h);
        return refused;
    }
    if (why) return why;
    if (was.size && (was.flags&LEASE_ROUTE_REFUSED)) {
        snprintf(refused,sizeof(refused),"refused:%d",d->lease_route_last_error);
        return refused;
    }
    if (!was.size || !(was.flags&CIUKI_INPUT_LEASE_ARM)) return "pending";
    return was.flags&CIUKI_INPUT_LEASE_COVER ? "armed-cover" : "armed";
}
static void lease_route_apply(struct desktop *d, const struct ciuki_input_lease *s)
{
    /* q3vid: the route's screen is the leased mode (desk_lease_screen), a
     * box at the origin of the desktop's own space: its positions are
     * desktop positions. */
    if (s->x>=0 && s->y>=0 && s->x<(int32_t)d->width && s->y<(int32_t)d->height) {
        d->mouse_x=s->x; d->mouse_y=s->y;
        if (d->shell) { d->sh.motion_rx=s->rx; d->sh.motion_ry=s->ry; }
    }
    d->buttons=(d->buttons&~7u)|(s->buttons&7u);
    d->cursor_dirty=1;
}
void desk_lease_route_tick(struct desktop *d)
{
    if (!d->lease_route) return;
    _Static_assert(sizeof(struct ciuki_input_lease)==sizeof(d->lease_route_published),"lease route record");
    struct ciuki_input_lease was; memcpy(&was,d->lease_route_published,sizeof(was));
    int routed=was.size && (was.flags&CIUKI_INPUT_LEASE_ARM) && !(was.flags&LEASE_ROUTE_REFUSED);
    int cover=0, i=lease_route_target(d,&cover);
    if (i<0) {
        if (!routed) { if (was.size) memset(d->lease_route_published,0,sizeof(d->lease_route_published)); return; }
        struct ciuki_input_lease off={.size=sizeof(off),.width=(int32_t)d->width,.height=(int32_t)d->height};
        int e=d->lease_route(d,&off);
        if (!e) { off.width=(int32_t)d->width; off.height=(int32_t)d->height; lease_route_apply(d,&off); }
        else d->lease_route_errors++;
        memset(d->lease_route_published,0,sizeof(d->lease_route_published));
        return;
    }
    const struct desk_client *c=&d->clients[i];
    struct desk_box b=desk_content(c), screen={0,0,(int)d->width,(int)d->height}, clip;
    (void)desk_lease_screen(d,&screen);   /* q3vid: the leased mode is the screen */
    desk_lease_pointer_confine(d);
    clip=screen;
    struct ciuki_input_lease s={.size=sizeof(s),.flags=CIUKI_INPUT_LEASE_ARM,.holder=d->v3_lease_pid,
        .buttons=d->buttons&7u,.x=d->mouse_x,.y=d->mouse_y,.width=screen.w,.height=screen.h,
        .threshold1=d->shell ? (uint32_t)d->sh.cfg.mouse_threshold1 : 6u,
        .threshold2=d->shell ? (uint32_t)d->sh.cfg.mouse_threshold2 : 10u,
        .acceleration=d->shell ? (uint32_t)d->sh.cfg.mouse_acceleration : 1u,
        .speed=d->shell ? (uint32_t)cfg_mouse_numerator((d->sh.cfg.mouse_spi_speed+1)/2) : 8u,
        .origin_x=b.x,.origin_y=b.y,.scale=c->v3_scale ? c->v3_scale : 1u,.window=c->v3_id};
    if (d->shell) { s.rx=d->sh.motion_rx; s.ry=d->sh.motion_ry; }
    /* The route's window is a coordinate origin, not the pointer owner.
     * Same-thread modeless activation keeps ClipCursor and non-exclusive
     * relative input (Wine 10.0 server/queue.c set_foreground_input). */
    const struct desk_client *pointer=d->v3_pointer_window>=1 && d->v3_pointer_window<=DESK_CLIENTS ?
        &d->clients[d->v3_pointer_window-1] : NULL;
    unsigned pointer_flags=pointer ? pointer->v3_pointer : 0;
    if (cover) s.flags|=CIUKI_INPUT_LEASE_COVER;
    if (pointer_flags&DESK_V3_RELATIVE) s.flags|=CIUKI_INPUT_LEASE_RELATIVE;
    if ((pointer_flags&DESK_V3_CLIP) && desk_intersect(pointer->v3_clip,screen,&clip)) {
        s.flags|=CIUKI_INPUT_LEASE_CLIP; s.clip_x=clip.x; s.clip_y=clip.y; s.clip_w=clip.w; s.clip_h=clip.h;
    }
    if (d->shell && d->sh.cfg.mouse_swap) s.flags|=CIUKI_INPUT_LEASE_SWAP;
    /* Renew only when what the kernel applies changes; the position, the
     * remainders and the buttons are the kernel's while routed. */
    int refused=was.size && (was.flags&LEASE_ROUTE_REFUSED);
    /* q3vid: a refusal is retried once a second, not every turn (the
     * kernel's answer can change: T23 a92b2aa0 kept "refused:-16" for a whole
     * game), and a new lease (another generation: a mode change, a
     * reactivation) arms again even with the same parameters, because the
     * kernel's revoke disarmed the route. */
    if (refused && d->now_ns>=d->lease_route_retry_ns) refused=0, was.size=0;
    if (routed && d->lease_route_generation!=d->v3_lease_generation) routed=0, was.size=0;
    if ((routed || refused) && was.holder==s.holder && (was.flags&~LEASE_ROUTE_REFUSED)==s.flags &&
        was.width==s.width && was.height==s.height &&
        was.threshold1==s.threshold1 && was.threshold2==s.threshold2 && was.acceleration==s.acceleration &&
        was.speed==s.speed && was.origin_x==s.origin_x && was.origin_y==s.origin_y && was.scale==s.scale &&
        was.clip_x==s.clip_x && was.clip_y==s.clip_y && was.clip_w==s.clip_w && was.clip_h==s.clip_h &&
        was.window==s.window) return;
    /* fx-phantomclick: arming while a button transition is still on its way
     * over the desktop's own channel would let the kernel's next transition
     * overtake it. Wait a turn; nothing is remembered. */
    if (!routed && desk_client_button_pending(d,i)) return;
    struct ciuki_input_lease sent=s;
    int e=d->lease_route(d,&s);
    if (e==-EAGAIN) return;   /* the kernel still holds an unread button record: ask again next turn */
    if (e || !(s.flags&CIUKI_INPUT_LEASE_ARM)) {
        d->lease_route_errors++;
        d->lease_route_last_error=e;
        if (e==-ENOTTY || e==-ENOSYS || e==-EOPNOTSUPP) d->lease_route=NULL;
        if (routed && !e) lease_route_apply(d,&s);
        sent.flags|=LEASE_ROUTE_REFUSED;
        memcpy(d->lease_route_published,&sent,sizeof(sent));
        d->lease_route_retry_ns=d->now_ns+1000000000ull;
        return;
    }
    d->lease_route_generation=d->v3_lease_generation;
    if (!routed) d->lease_route_arms++;
    else lease_route_apply(d,&s);
    sent.flags=s.flags;
    memcpy(d->lease_route_published,&sent,sizeof(sent));
}
#else
void desk_lease_route_tick(struct desktop *d) { (void)d; }
const char *desk_lease_route_state(const struct desktop *d) { (void)d; return "not-built"; }
#endif
