/* SPDX-License-Identifier: MIT
 * LOGON_UI model and view (ui.h). Windows XP's classic Welcome/Unlock/
 * Windows Security dialogs are the behavioural reference (MSGINA): Welcome
 * lists enabled accounts or takes a typed name; the locked screen asks only
 * the owner's password; Ctrl+Alt+Del while logged on offers Lock Computer,
 * Log Off, Shut Down, Task Manager and Cancel. Esc/Cancel clears or goes
 * back and never starts a session; there is no Close button.
 * fx-logonui: the screens are drawn in the CiukiOS session look (look.h,
 * docs/design/ciukios-design-language.md section 15): one card under a
 * shared top bar, repainted per changed control (lui_repaint_area).
 */
#include "../accounts/account_rules.h"
#include "ui.h"
#include "../../src/shared/caret_clock.h"
#include "../libdeskui/keymap.h"
#include "../desktop/theme.h"
#include "../libdeskui/power_refusal.h"   /* fx-hlautorun */
#include "l10n.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "look.h"

#define TAGLINE "Classic computing, one woof at a time."   /* l10n-ignore: the tagline stays English */

/* fx-logonui: the session palettes. Mist is the default (owner decision
 * 2026-11-18); Graphite and Slate are the alternatives of the comparison
 * sheet. Every text role
 * keeps at least 4.5:1 against its surface (WCAG 2; logon_layout_test). */
static const struct lui_palette palettes[LUI_PALETTES]={
    /* Mist (owner decision 2026-11-18, the default): light blue-tinted
     * greys, a Ciuki Blue top bar and titles, Ciuki Blue accents. */
    {"Mist",
     0xe8edf3,0x1f3d57,0x142b40,0xf5f8fb,0xb8c9d9,0x34597a,
     0xffffff,0xcfd8e2,0xffffff,
     0x1a3550,0x3a4652,0x525d6a,0x26313c,
     0xf7f9fb,0xaab6c3,0x101a24,
     0x245780,0x2d6594,0xffffff,0x3b72a3,
     0xeef2f6,0xe1e8f0,0xbcc7d2,0x16202b,
     0xeef3f8,0xdde9f5,
     0x245780,0x173f70,0x8a4d0a,
     0xe5c189,0x2a1a08,60,
     0xdae2eb,0x29506f},
    {"Graphite",
     0x1d2127,0x14171b,0x2b3038,0xe1e5ea,0x9aa3ad,0x262b32,
     0x272c33,0x363c45,0x30363e,
     0xf3f5f7,0xc6cdd5,0xa3acb6,0xd8dde3,
     0x1b1f24,0x454c56,0xf0f2f5,
     0x2c6aa3,0x3577b2,0xffffff,0x6aa5dd,
     0x343a43,0x3d444e,0x4b535e,0xe8ebef,
     0x30363e,0x2b3a4a,
     0x96bde3,0xc4dcf3,0xebbd78,
     0xe5c189,0x2a1a08,110,
     0x1d2127,0x14171b},
    {"Slate",
     0x1a2531,0x111a23,0x263443,0xe2e9f0,0x96a6b6,0x223040,
     0x22303f,0x31435a,0x2b3a4c,
     0xf2f6fa,0xc5d1dd,0x9eafc0,0xd6e0ea,
     0x172029,0x3d5066,0xf0f4f8,
     0x2c6aa3,0x3577b2,0xffffff,0x72aee6,
     0x2d3d50,0x36485d,0x45586f,0xe6edf4,
     0x2a3a4c,0x284561,
     0x9cc6ec,0xc9e1f6,0xecc07c,
     0xe5c189,0x2a1a08,120,
     0x1a2531,0x111a23},
};
static int palette_index;
static const struct lui_palette *P(void) { return &palettes[palette_index]; }
int lui_palette_use(int index)
{
    if (index<0 || index>=LUI_PALETTES) return -EINVAL;
    if (index!=palette_index) { palette_index=index; lui_static_invalidate(); }
    return 0;
}
const char *lui_palette_name(int index) { return index>=0 && index<LUI_PALETTES ? palettes[index].name : NULL; }
const struct lui_palette *lui_palette_get(int index) { return index>=0 && index<LUI_PALETTES ? &palettes[index] : NULL; }
/* The layout's language indicator (the Windows 98 tray code: EN, IT...). */
#define LUI_LANGUAGE(id, code, name, language, klid, hkl) language,
static const char *const layout_languages[]={CIUKI_LAYOUTS(LUI_LANGUAGE)};
#undef LUI_LANGUAGE
static const char *layout_language(unsigned l)
{ return l<sizeof(layout_languages)/sizeof(layout_languages[0]) ? layout_languages[l] : layout_languages[0]; }
static void invalidate(struct lui *, struct du_rect);
static void clock_tick(struct lui *);

static uint64_t now_of(struct lui *u) { return u->host->now_ms(u->host->ctx); }
/* fx-logon-latency: microsecond stage costs; 0 without a host clock. */
static uint64_t us_of(const struct lui *u) { return u->host && u->host->now_us ? u->host->now_us(u->host->ctx) : 0; }
void lui_cost_take(struct lui *u, struct lui_cost *out) { *out=u->cost; memset(&u->cost,0,sizeof(u->cost)); }
static void note(struct lui *u, const char *line) { if (u->host->log) u->host->log(u->host->ctx,line); }
static void wipe_secret(struct lui *u)
{
    lgn_wipe(u->password,sizeof(u->password));
    lgn_wipe(u->old_password,sizeof(u->old_password)); lgn_wipe(u->confirm,sizeof(u->confirm)); /* sec-user-04 */
}
void lui_wipe(struct lui *u) { wipe_secret(u); lgn_wipe(u->name,sizeof(u->name)); }
static void status(struct lui *u, const char *text) { snprintf(u->status,sizeof(u->status),"%s",text); u->dirty=1; }
static void rd(const uint8_t *p, uint32_t *v) { *v=(uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }

void lui_init(struct lui *u, const struct lui_host *h, const uint32_t *portrait, int layout)
{
    memset(u,0,sizeof(*u));
    u->caret_blink_ms=530;u->caret_on=1;
    u->host=h; u->portrait=portrait; u->layout=layout; u->visible=1; u->dirty=1;
    u->mouse_x=LUI_W/2; u->mouse_y=LUI_H/2; u->selected=-1;
    u->state.mode=LGN_MODE_STARTING;
    u->clock_minute=-1;
}
static void async_drain(struct lui *u);
static int logon_call(struct lui *u, uint32_t op, const void *body, size_t n, void *reply, size_t cap, size_t *used)
{
    /* fx-logonframe: the link carries one request at a time; an action's
     * request first takes the outstanding asynchronous reply and runs the
     * queued follow-ups in order (the action already waits for LOGON, as
     * every Winlogon SAS dispatch does). */
    async_drain(u);
    int frame=0;
    uint64_t begin=us_of(u);
    int e=u->host->call(u->host->ctx,LGN_SERVICE_LOGON,op,body,n,reply,cap,used,&frame);
    u->cost.query_us+=us_of(u)-begin; u->cost.queries++;
    return e ? e : frame;
}
static void list(struct lui *u)
{
    uint8_t reply[16+144*LUI_ACCOUNTS]; size_t used=0; int frame=0;
    uint64_t begin=us_of(u);
    int e=u->host->call(u->host->ctx,LGN_SERVICE_AUTH,LGN_AUTH_LIST,NULL,0,reply,sizeof(reply),&used,&frame);
    u->cost.list_us+=us_of(u)-begin; u->cost.lists++;
    uint32_t count=0,version=0;
    if (!e && !frame && used>=16) { rd(reply,&version); rd(reply+4,&count); }
    if (e || frame || used<16 || version!=1 || count>LUI_ACCOUNTS || used!=16+144*(size_t)count) { u->list_valid=0; u->count=0; u->dirty=1; return; }
    u->count=0;
    for (uint32_t i=0;i<count;i++) {
        const uint8_t *r=reply+16+144*i;
        uint32_t uid; rd(r,&uid);
        if (!memchr(r+16,0,32) || !lgn_name_syntax((const char *)r+16)) continue;
        uint32_t flags=0; rd(r+8,&flags);
        u->accounts[u->count].blank_logon=!!(flags & 4u); /* AUTH LIST hint, never unlock authority */
        u->accounts[u->count].uid=uid; memcpy(u->accounts[u->count].name,r+16,32);
        /* fx-acctpics: the chosen catalogue picture (offset 48, 96 bytes); anything malformed shows the default. */
        memset(u->accounts[u->count].picture,0,96);
        if (memchr(r+48,0,96) && r[48]) memcpy(u->accounts[u->count].picture,r+48,96);
        u->count++;
    }
    u->list_valid=1; u->dirty=1;
    if (u->selected>=(int)u->count) u->selected=-1;
}
/* fx-diskresize: the read-only C: cause in one sentence, for the screens
 * that add the offered action (Run ScanDisk now). */
static const char *volume_cause_text(uint32_t m)
{
    switch (m) {
    case LGN_MSG_RO_DISK: return _("C: is read-only because disk metadata is damaged.");
    case LGN_MSG_RO_COPIES: return _("C: is read-only because its FAT copies disagree.");
    case LGN_MSG_RO_CHECK: return _("C: is read-only because the disk check is incomplete.");
    case LGN_MSG_RO_PENDING: return _("C: is read-only because its integrity check is still running.");
    case LGN_MSG_RO_IO: return _("C: is read-only because of a disk I/O error.");
    default: return _("C: is read-only.");
    }
}
static int volume_text(const struct lgn_state *st, char *out, size_t bytes)
{
    if (st->message==LGN_MSG_RO_SCANNING) {
        snprintf(out,bytes,_("ScanDisk is checking and repairing drive C: - %u%%. You can log on when it finishes."),st->progress);
        return 1;
    }
    if (st->message==LGN_MSG_RO_REPAIR) {
        snprintf(out,bytes,"%s",_("ScanDisk could not repair C: while CiukiOS is running. Click Restart and repair: ScanDisk will repair the disk before CiukiOS starts."));
        return 1;
    }
    if ((st->flags&LGN_STATE_SCANDISK) && st->message>=LGN_MSG_RO_DISK && st->message<=LGN_MSG_RO_STATUS) {
        snprintf(out,bytes,"%s %s",volume_cause_text(st->message),_("Click Run ScanDisk now to check and repair the disk, then log on."));
        return 1;
    }
    return 0;
}
static const char *message_text(uint32_t m)
{
    switch (m) {
    case LGN_MSG_SESSION_ENDED: return _("Your session ended unexpectedly. Log on again to continue.");
    case LGN_MSG_NETWORK_REQUIRED: return _("The network could not validate your logon. Network validation is required to use this computer.");
    case LGN_MSG_START_FAILED: return _("Your session could not be started. Try logging on again.");
    case LGN_MSG_PROFILE_FAILED: return _("Your user profile could not be loaded. Try logging on again.");
    case LGN_MSG_POWER_FAILED: return _("CiukiOS could not shut down. Try again in a moment.");
    case LGN_MSG_SERVICE_RESTART: return _("A system service restarted, so this computer was locked. Type your password to continue.");
    /* sec-user-04 */
    case LGN_MSG_ADMIN_ENDED: return _("An administrator logged off the previous user. Their unsaved work was lost.");
    case LGN_MSG_NOT_ADMIN: return _("Only an administrator can log off another user's session.");
    case LGN_MSG_ENROLLED: return _("The user accounts were converted. Log on with your new password.");
    case LGN_MSG_RO_DISK: return _("C: is read-only because disk metadata is damaged. Restart and let ScanDisk check the disk.");
    case LGN_MSG_RO_COPIES: return _("C: is read-only because its FAT copies disagree. Restart and let ScanDisk check the disk.");
    case LGN_MSG_RO_DURABILITY: return _("C: is read-only because reliable disk writes are unavailable. Restart and let ScanDisk check the disk.");
    case LGN_MSG_RO_PROTECTED: return _("C: is read-only because the disk is write-protected. Remove write protection, restart and let ScanDisk check the disk.");
    case LGN_MSG_RO_CHECK: return _("C: is read-only because the disk check is incomplete. Restart and let ScanDisk check the disk.");
    case LGN_MSG_RO_PENDING: return _("C: is read-only because its integrity check is still running. Wait, or restart and let ScanDisk check the disk.");
    case LGN_MSG_RO_REQUEST: return _("C: is read-only because disk writes were not enabled. Restart and let ScanDisk check the disk.");
    case LGN_MSG_RO_IO: return _("C: is read-only because of a disk I/O error. Restart and let ScanDisk check the disk.");
    case LGN_MSG_RO_STATUS: return _("The disk status of C: is unavailable. Logon cannot start safely. Restart and let ScanDisk check the disk.");
    case LGN_MSG_RECOVERY: return _("System Recovery is restoring the accounts and the profiles. Wait a moment, then log on.");   /* fx-bc-st2 */
    case LGN_MSG_RESTART_REQUIRED: return _("Programs from an earlier session could not be ended completely. Restart the computer before logging on again.");   /* fx-sessionr3 */
    default: return NULL;
    }
}
static void enroll_refresh(struct lui *u);   /* sec-user-04 */
static void follow(struct lui *u, int kind, uint64_t generation);   /* fx-logonframe round 2 */
static void enter_mode(struct lui *u, uint32_t mode)
{
    u->caret_next=0;u->caret_on=1;
    wipe_secret(u); u->busy=0; u->retry_until=0; u->status[0]=0; u->focus=0;
    switch (mode) {
    case LGN_MODE_WELCOME: u->view=LUI_VIEW_LIST; u->selected=-1; list(u); break;
    case LGN_MODE_LOCKED: u->view=LUI_VIEW_PASSWORD; u->focus=0; break;
    case LGN_MODE_SECURITY: u->view=LUI_VIEW_MENU; break;
    case LGN_MODE_UNAVAILABLE: u->view=LUI_VIEW_LIST; break;
    case LGN_MODE_ENROLL:   /* sec-user-04; fx-logonframe round 2: the source arrives on a later tick ("Please wait...") */
        u->first_admin=-1; memset(u->labels,0,sizeof(u->labels)); u->source_valid=0; u->view=LUI_VIEW_ENROLL_PLAN;
        follow(u,LUI_ASYNC_SOURCE,0); break;
    default: break;
    }
}
/* fx-logon-latency: the next state query. Windows XP's Winlogon drives
 * MSGINA's status and SAS dialogs as events (WlxDisplayStatusMessage,
 * WlxLoggedOnSAS); the CSC1 link here is polled, so the poll follows the
 * screen: fast while a domain switch settles or a progress screen waits for
 * its successor, slow while idle. */
static int progress_mode(const struct lui *u)
{
    uint32_t mode=u->state_valid ? u->state.mode : 0;
    if (u->state_valid && u->state.message==LGN_MSG_RO_SCANNING) return 1;   /* fx-diskresize: live percent */
    return mode==LGN_MODE_STARTING || mode==LGN_MODE_LOADING || mode==LGN_MODE_ENDING ||
        (mode==LGN_MODE_POWER && !(u->state.flags&(LGN_STATE_POWER_STOPPED|LGN_STATE_POWER_UNCERTAIN))) ||
        (mode==LGN_MODE_ENROLL && !u->source_valid);
}
static uint32_t query_interval(struct lui *u)
{
    if (!u->visible) return now_of(u)<u->settle_until ? LUI_SETTLE_QUERY_MS : LUI_HIDDEN_QUERY_MS;
    u->settle_until=0;
    return progress_mode(u) ? LUI_PROGRESS_QUERY_MS : LUI_QUERY_MS;
}
static int state_apply(struct lui *, uint32_t command, int e, const uint8_t *reply, size_t used);
static int query(struct lui *u, uint32_t command)
{
    struct lgn_ui_command c={command,0,0};
    if (command==LGN_CMD_LOGOFF || command==LGN_CMD_TASKMGR || command==LGN_CMD_FORCE_LOGOFF ||
        command==LGN_CMD_SET_PASSWORD || command==LGN_CMD_SHUTDOWN || command==LGN_CMD_RESTART ||
        command==LGN_CMD_OVERRIDE) {   /* sec-user-04 */
        c.session=u->state.session; c.console=u->state.console;
    }
    if (command==LGN_CMD_POWER_PRESENTED) c.console=u->state.console;
    uint8_t body[LGN_UI_COMMAND_BYTES], reply[LGN_UI_STATE_BYTES]; size_t used=0;
    if (lgn_ui_command_encode(&c,body,sizeof(body))) return -EINVAL;
    int e=logon_call(u,LGN_OP_UI_STATE,body,sizeof(body),reply,sizeof(reply),&used);
    return state_apply(u,command,e,reply,used);
}
/* The answer to a UI_STATE request (e: transport or frame status). */
static int state_apply(struct lui *u, uint32_t command, int e, const uint8_t *reply, size_t used)
{
    struct lgn_state st;
    if (!e && (used!=LGN_UI_STATE_BYTES || lgn_state_decode(&st,reply,used))) e=-EIO;
    /* A refused query keeps the old cadence: no fast retry of a dead link. */
    u->next_query=now_of(u)+(u->visible ? LUI_QUERY_MS : LUI_HIDDEN_QUERY_MS);
    if (e) {
        if (command==LGN_CMD_QUERY) { u->state_valid=0; u->dirty=1; }
        return e;
    }
    uint32_t old=u->state_valid ? u->state.mode : 0;
    if (!u->state_valid || st.mode!=old || st.console!=u->state.console) {
        u->input_ready=0; u->recorded_valid=0; u->modifiers&=16u;
    }
    if (!u->state_valid || memcmp(&u->state,&st,sizeof(st))) u->laid=0;   /* fx-logonui: a new state lays out again */
    u->state=st; u->state_valid=1;
    u->visible=st.mode!=LGN_MODE_HIDDEN;
    if (st.mode!=old) enter_mode(u,st.mode);
    u->next_query=now_of(u)+query_interval(u);
    if (st.generation!=u->last_generation) { u->last_generation=st.generation; u->dirty=1; }
    const char *text=message_text(st.message);
    char refused[256], who[64];
    if (volume_text(&st,refused,sizeof(refused))) text=refused;
    if (st.message==LGN_MSG_POWER_FAILED && du_power_refused_phrase(st.flags,who,sizeof(who))) {
        snprintf(refused,sizeof(refused),_("CiukiOS could not shut down: %s did not stop (error %d). Try again in a moment."),
                 who,-st.error);
        text=refused;
    }
    if (text) {
        status(u,text);
        /* Disk gates persist until the volume changes. Acknowledge only
         * one-shot notices; recursively acknowledging a retained notice
         * would keep receiving that same notice forever. */
        if (command!=LGN_CMD_ACKNOWLEDGE && (st.message<LGN_MSG_RO_DISK || st.message>LGN_MSG_RO_LAST))
            follow(u,LUI_ASYNC_ACK,0);   /* fx-logonframe round 2: sent on a later tick, before the next poll */
    }
    return 0;
}
void lui_wake(struct lui *u) { u->next_query=0; u->dirty=1; }
/* fx-logonframe: the periodic state poll never blocks the paint loop. The
 * request is sent and its reply taken on a later step, when LOGON answered:
 * LOGON creates and launches a session synchronously (SESSION_CREATE, then
 * SESSION_LAUNCH of W32SRV and of the desktop, whose image load took
 * ~470 ms on the T23), and a blocking poll held one "Please wait" dissolve
 * frame for that long (upd12q-upd12t: frame_max_us 470000-487000). Windows
 * keeps a UI thread off cross-process waits (PostMessage, not SendMessage)
 * and MSGINA's status screen paints while Winlogon starts the shell.
 *
 * Round 2: the requests the view makes by itself (ACKNOWLEDGE of a one-shot
 * notice, ENROLL_SOURCE on entering enrollment, POWER_PRESENTED after the
 * shutdown screen was presented) travel the same way. They queue behind the
 * outstanding request and go out one per link in the order they arose,
 * before the next poll; a send the kernel refuses for backpressure (-EAGAIN)
 * stays at the head of the queue for the next tick. Without the host's
 * send/collect they are synchronous calls, as before. */
static int async_host(const struct lui *u) { return u->host->send && u->host->collect; }
static void enroll_apply(struct lui *u, int e, const uint8_t *reply, size_t used);
/* LOGON took the report: the state it answered with counts as reported (as
 * before round 2), so one power screen is reported once. */
static void power_presented_apply(struct lui *u, int e, const uint8_t *reply, size_t used)
{
    if (!state_apply(u,LGN_CMD_POWER_PRESENTED,e,reply,used)) u->power_presented_generation=u->state.generation;
}
/* A POWER_PRESENTED still owed: the presented power screen is still LOGON's
 * current state (a newer generation is reported after its own present). */
static int power_due(const struct lui *u, uint64_t generation)
{
    return u->state_valid && u->state.mode==LGN_MODE_POWER &&
        !(u->state.flags&(LGN_STATE_POWER_STOPPED|LGN_STATE_POWER_UNCERTAIN)) &&
        u->state.generation==generation && u->power_presented_generation!=generation;
}
static int run_sync(struct lui *u, int kind, uint64_t generation)
{
    if (kind==LUI_ASYNC_ACK) return query(u,LGN_CMD_ACKNOWLEDGE);
    if (kind==LUI_ASYNC_SOURCE) { if (u->state_valid && u->state.mode==LGN_MODE_ENROLL) enroll_refresh(u); return 0; }
    if (kind==LUI_ASYNC_POWER && power_due(u,generation)) {
        int e=query(u,LGN_CMD_POWER_PRESENTED);
        if (!e) u->power_presented_generation=u->state.generation;
        return e;
    }
    return 0;
}
static void follow(struct lui *u, int kind, uint64_t generation)
{
    if (!async_host(u)) { (void)run_sync(u,kind,generation); return; }
    for (unsigned i=0;i<u->follow_count;i++)
        if (u->follow[i]==kind) {   /* one of each kind waits; a newer present renews the power report */
            if (kind==LUI_ASYNC_POWER) u->follow_generation=generation;
            return;
        }
    if (u->query_pending==kind && (kind!=LUI_ASYNC_POWER || u->query_generation==generation)) return;   /* already out */
    if (u->follow_count>=sizeof(u->follow)) return;
    u->follow[u->follow_count++]=(uint8_t)kind;
    if (kind==LUI_ASYNC_POWER) u->follow_generation=generation;
}
static void async_complete(struct lui *u, int kind, int e, const uint8_t *reply, size_t used)
{
    if (kind==LUI_ASYNC_POLL) (void)state_apply(u,LGN_CMD_QUERY,e,reply,used);
    else if (kind==LUI_ASYNC_ACK) (void)state_apply(u,LGN_CMD_ACKNOWLEDGE,e,reply,used);
    else if (kind==LUI_ASYNC_POWER) power_presented_apply(u,e,reply,used);
    else if (kind==LUI_ASYNC_SOURCE && u->state_valid && u->state.mode==LGN_MODE_ENROLL) {
        enroll_apply(u,e,reply,used); u->laid=0; u->dirty=1;
    }
}
static void poll_finish(struct lui *u, int wait)
{
    if (!u->query_pending) return;
    size_t used=0; int frame=0;
    uint64_t begin=us_of(u);
    int e=u->host->collect(u->host->ctx,u->query_reply,sizeof(u->query_reply),&used,&frame,wait);
    u->cost.query_us+=us_of(u)-begin;
    if (e==-EAGAIN && !wait) return;
    int kind=u->query_pending;
    u->query_pending=LUI_ASYNC_NONE;
    int again=!u->next_query;   /* woken while the request was out: poll once more at once */
    async_complete(u,kind,e ? e : frame,u->query_reply,used);
    lgn_wipe(u->query_reply,sizeof(u->query_reply));
    if (again) u->next_query=0;
}
/* Sends kind's request: 0 sent (query_pending set), -EAGAIN refused for
 * backpressure (nothing sent), 1 no longer owed, else -errno. */
static int async_send(struct lui *u, int kind, uint64_t generation)
{
    struct lgn_ui_command c={LGN_CMD_QUERY,0,0};
    uint8_t body[LGN_UI_COMMAND_BYTES];
    uint32_t op=LGN_OP_UI_STATE;
    size_t n=sizeof(body);
    if (kind==LUI_ASYNC_ACK) c.command=LGN_CMD_ACKNOWLEDGE;
    else if (kind==LUI_ASYNC_POWER) {
        if (!power_due(u,generation)) return 1;
        c.command=LGN_CMD_POWER_PRESENTED; c.console=u->state.console;
    } else if (kind==LUI_ASYNC_SOURCE) {
        if (!u->state_valid || u->state.mode!=LGN_MODE_ENROLL) return 1;
        op=LGN_OP_ENROLL_SOURCE; n=0;
    }
    if (n && lgn_ui_command_encode(&c,body,sizeof(body))) return -EINVAL;
    uint64_t begin=us_of(u);
    int e=u->host->send(u->host->ctx,op,n ? body : NULL,n);
    u->cost.query_us+=us_of(u)-begin; u->cost.queries++;
    if (!e) { u->query_pending=kind; u->query_generation=generation; }
    return e;
}
/* The next queued follow-up, else the periodic poll when it is due. */
static void async_next(struct lui *u)
{
    while (!u->query_pending && u->follow_count) {
        int kind=u->follow[0];
        uint64_t generation=u->follow_generation;
        int e=async_send(u,kind,generation);
        if (e==-EAGAIN) return;   /* backpressure: the head goes out on a later tick */
        memmove(u->follow,u->follow+1,--u->follow_count);
        if (e<0) async_complete(u,kind,e,NULL,0);
    }
    if (u->query_pending || u->follow_count || u->busy || now_of(u)<u->next_query) return;
    if (!async_host(u)) { (void)query(u,LGN_CMD_QUERY); return; }
    int e=async_send(u,LUI_ASYNC_POLL,0);
    if (e==-EAGAIN) return;   /* backpressure: next_query stays due, the next tick sends it */
    if (e) { (void)state_apply(u,LGN_CMD_QUERY,e,NULL,0); return; }
    u->next_query=now_of(u)+(u->visible ? LUI_QUERY_MS : LUI_HIDDEN_QUERY_MS);   /* the reply sets the cadence */
}
/* Before a synchronous LOGON request: the outstanding reply is taken and the
 * queued follow-ups run, in order, as synchronous calls. */
static void async_drain(struct lui *u)
{
    static int draining;
    if (draining) return;
    draining=1;
    poll_finish(u,1);
    while (u->follow_count) {
        int kind=u->follow[0];
        uint64_t generation=u->follow_generation;
        memmove(u->follow,u->follow+1,--u->follow_count);
        (void)run_sync(u,kind,generation);
    }
    draining=0;
}
static const struct lui_text *marquee(const struct lui *u)
{
    if (!u->laid) return NULL;
    for (unsigned i=0;i<u->text_count;i++)
        if (u->texts[i].role==LUI_TEXT_PROGRESS && !strcmp(u->texts[i].text,"busy")) return &u->texts[i];
    return NULL;
}
int lui_animating(const struct lui *u) { return u->visible && marquee(u)!=NULL; }
void lui_tick(struct lui *u)
{
    uint64_t now=now_of(u);
    /* fx-animfluid: the marquee moves only its own track's pixels. */
    const struct lui_text *bar=u->visible ? marquee(u) : NULL;
    if (bar && lui_marquee_offset(now,bar->box.w,LUI_MARQUEE_SEG)!=lui_marquee_offset(u->marquee_ms,bar->box.w,LUI_MARQUEE_SEG))
        invalidate(u,bar->box);
    u->marquee_ms=now;
    struct du_rect caret=lui_caret_rect(u);
    if(du_caret_step(now*1000000,u->caret_blink_ms,u->visible && !u->busy && caret.w>0,
                     &u->caret_on,&u->caret_next))invalidate(u,caret);   /* fx-logonui: the caret's pixels only */
    clock_tick(u);
    poll_finish(u,0);   /* fx-logonframe */
    async_next(u);
    poll_finish(u,0);   /* an answer already there is taken in this step */
    if (u->state_valid && u->state.mode==LGN_MODE_WELCOME && !u->list_valid && now>=u->retry_until) {
        list(u); if (!u->list_valid) u->retry_until=now+1000;
    }
    if (u->state_valid && u->state.mode==LGN_MODE_ENROLL && !u->source_valid && !u->busy && now>=u->retry_until) {
        follow(u,LUI_ASYNC_SOURCE,0); if (!u->source_valid) u->retry_until=now+1000;   /* sec-user-04; fx-logonframe round 2 */
    }
}

/* ---- requests --------------------------------------------------------- */
static void failed(struct lui *u, int status_code, uint32_t retry)
{
    wipe_secret(u);
    if (status_code==-EACCES) status(u,_("The user name or password is incorrect. Check the name and type the password again."));
    /* fx-lockspin: a timed-out call is a slow or busy service (ACCOUNT's key
     * derivation), not a missing one: the user waits and tries again. */
    else if (status_code==-EAGAIN || status_code==-EBUSY || status_code==-ETIMEDOUT) status(u,_("Please wait a moment, then try again."));
    else if (status_code==LGN_STATUS_NO_PASSWORD && u->state.mode==LGN_MODE_LOCKED) status(u,"");
    else if (status_code==-EROFS) {
        /* fx-diskresize: a refused logon names the read-only C: and its
         * offered repair, never a bare "not available". */
        char text[256]; const char *m=message_text(u->state.message);
        if (volume_text(&u->state,text,sizeof(text))) status(u,text);
        else if (m && u->state.message>=LGN_MSG_RO_DISK) status(u,m);
        else status(u,_("C: is read-only. Restart and let ScanDisk check the disk."));
        u->next_query=0;
    }
    else status(u,_("Logon is not available right now. Try again in a moment."));
    u->retry_until=now_of(u)+(retry ? retry : status_code==-EAGAIN ? 1000u : 0u);
}
static void submit(struct lui *u)
{
    if (u->busy || now_of(u)<u->retry_until) return;
    int unlock=u->state.mode==LGN_MODE_LOCKED;
    struct acct_begin_wire { uint32_t action, session, console, selector, uid; char name[32]; } b;
    memset(&b,0,sizeof(b));
    b.action=unlock ? 3 : 2;
    if (unlock) { b.session=u->state.session; b.console=u->state.console; b.selector=1; b.uid=u->state.owner_uid; }
    else if (u->view==LUI_VIEW_TYPED) {
        if (!lgn_name_syntax(u->name)) { status(u,_("Type your user name as it appears in User Accounts.")); return; }
        b.selector=2; memcpy(b.name,u->name,32);
    } else if (u->selected>=0 && (unsigned)u->selected<u->count) { b.selector=1; b.uid=u->accounts[u->selected].uid; }
    else return;
    if (unlock && (!b.session || !b.console || !b.uid)) { status(u,_("Please wait a moment, then try again.")); u->next_query=0; return; }
    /* BEGIN_AUTH (contract A2-1): version@0 action@4 session@8 console@12
     * selector@16 uid@20 name[32]@24 reserved@56. */
    uint8_t begin[64]; memset(begin,0,64);
    uint32_t words[6]={1,b.action,b.session,b.console,b.selector,b.uid};
    for (unsigned i=0;i<6;i++) for (unsigned j=0;j<4;j++) begin[4*i+j]=(uint8_t)(words[i]>>(8*j));
    memcpy(begin+24,b.name,32);
    status(u,unlock ? _("Checking password...") : _("Checking user name and password..."));
    u->busy=1; u->dirty=1;
    uint8_t challenge[64]; size_t used=0;
    uint32_t op=LGN_OP_BEGIN_AUTH; uint64_t started=now_of(u);
    int e=logon_call(u,LGN_OP_BEGIN_AUTH,begin,64,challenge,64,&used);
    if (!e && used!=64) e=-EIO;
    uint8_t body[LGN_SUBMIT_BYTES], reply[LGN_PROGRESS_BYTES];
    if (!e) e=lgn_submit_encode(challenge,b.selector==2 ? u->name : "",u->password,"",body);
    wipe_secret(u);
    struct lgn_progress p={0,0,0};
    if (!e) {
        op=LGN_OP_SUBMIT_AUTH; started=now_of(u);
        e=logon_call(u,LGN_OP_SUBMIT_AUTH,body,LGN_SUBMIT_BYTES,reply,sizeof(reply),&used);
        lgn_wipe(body,sizeof(body));
        if (!e && (used!=16 || lgn_progress_decode(&p,reply,16))) e=-EIO;
    }
    lgn_wipe(challenge,sizeof(challenge));
    u->busy=0;
    if (e) {
        /* fx-lockspin: which call failed, its error and how long it took;
         * no name, password or challenge byte. */
        uint64_t now=now_of(u); char line[96];
        failed(u,e,0);
        snprintf(line,sizeof(line),"[logon-ui] logon request refused op=%u e=%d ms=%llu",(unsigned)op,e,
                 (unsigned long long)(now>=started ? now-started : 0));
        note(u,line); return;
    }
    if (p.disposition==LGN_AUTHENTICATED && !p.status) {
        status(u,unlock ? "" : _("Loading your personal settings..."));
        u->next_query=0; lui_tick(u);
        return;
    }
    failed(u,p.status ? p.status : -EACCES,p.retry_after_ms);
    u->next_query=0;
}
/* ---- sec-user-04: administrator log-off and G32 enrollment ---------------
 * One BEGIN_AUTH/SUBMIT_AUTH exchange (contract A2-1 bodies); secrets are
 * wiped by the caller's wipe_secret on every path. */
static int exchange(struct lui *u, uint32_t action, uint32_t selector, uint32_t uid, const char *name,
                    const char *secret, const char *new_secret, struct lgn_progress *p)
{
    uint8_t begin[64]; memset(begin,0,64);
    uint32_t words[6]={1,action,0,0,selector,uid};
    for (unsigned i=0;i<6;i++) for (unsigned j=0;j<4;j++) begin[4*i+j]=(uint8_t)(words[i]>>(8*j));
    if (selector==2) { size_t k=0; while (k<31 && name[k]) k++; memcpy(begin+24,name,k); }
    uint8_t challenge[64], body[LGN_SUBMIT_BYTES], reply[LGN_PROGRESS_BYTES]; size_t used=0;
    int e=logon_call(u,LGN_OP_BEGIN_AUTH,begin,64,challenge,64,&used);
    if (!e && used!=64) e=-EIO;
    if (!e) e=lgn_submit_encode(challenge,selector==2 ? name : "",secret,new_secret,body);
    if (!e) {
        e=logon_call(u,LGN_OP_SUBMIT_AUTH,body,LGN_SUBMIT_BYTES,reply,sizeof(reply),&used);
        if (!e && (used!=16 || lgn_progress_decode(p,reply,16))) e=-EIO;
    }
    lgn_wipe(body,sizeof(body)); lgn_wipe(challenge,sizeof(challenge));
    return e;
}
/* Locked screen: an administrator's typed name and password end the locked
 * session (Windows XP WlxWkstaLockedSAS FORCE_LOGOFF after confirmation). */
static void override_submit(struct lui *u)
{
    if (u->busy || now_of(u)<u->retry_until) return;
    if (!lgn_name_syntax(u->name)) { status(u,_("Type an administrator's user name.")); return; }
    u->busy=1; status(u,_("Checking the administrator's password..."));
    int e=query(u,LGN_CMD_OVERRIDE);
    struct lgn_progress p={0,0,0};
    if (!e) e=exchange(u,2,2,0,u->name,u->password,"",&p);
    wipe_secret(u); u->busy=0;
    if (e) { (void)query(u,LGN_CMD_OVERRIDE_CANCEL); failed(u,e,0); u->next_query=0; return; }
    if (p.disposition==LGN_AUTHENTICATED && !p.status) { status(u,_("Logging off...")); u->view=LUI_VIEW_PASSWORD; }
    else failed(u,p.status ? p.status : -EACCES,p.retry_after_ms);
    u->next_query=0; lui_tick(u);
}
/* Enrollment state: the protected source (LOGON ENROLL_SOURCE) and, once a
 * plan is staged, the provisional catalogue (AUTH LIST); the next record to
 * enroll is the first unstaged one other than Guest (uid 501). */
static void enroll_refresh(struct lui *u)
{
    uint8_t reply[LGN_SOURCE_BYTES(LGN_SOURCE_MAX)]; size_t used=0;
    int e=logon_call(u,LGN_OP_ENROLL_SOURCE,NULL,0,reply,sizeof(reply),&used);
    enroll_apply(u,e,reply,used);
}
/* fx-logonframe round 2: the ENROLL_SOURCE answer, from a synchronous call
 * or collected on a later tick. */
static void enroll_apply(struct lui *u, int e, const uint8_t *reply, size_t used)
{
    u->source_valid=!e && !lgn_source_decode(&u->source,reply,used);
    if (!u->source_valid) { u->view=LUI_VIEW_ENROLL_PLAN; status(u,_("The account service is not ready. Try again in a moment.")); return; }
    for (unsigned i=0;i<u->source.count;i++)
        if (!u->labels[i][0] && !(u->source.rows[i].flags&LGN_SOURCE_REPLACE)) memcpy(u->labels[i],u->source.rows[i].name,32);
    if (!(u->source.flags&LGN_SOURCE_PLAN)) { u->view=LUI_VIEW_ENROLL_PLAN; return; }
    list(u);
    u->enroll_record=-1;
    for (unsigned i=0;i<u->count;i++)
        if (u->accounts[i].uid!=501 && !(u->source.staged&(1u<<i))) { u->enroll_record=(int)i; break; }
    u->view=LUI_VIEW_ENROLL_PASSWORD; u->focus=0; u->dirty=1;
}
static int enroll_imported(const struct lui *u, uint32_t uid)
{
    for (unsigned i=0;i<u->source.count;i++) if (u->source.rows[i].uid==uid) return 1;
    return 0;
}
static void plan_submit(struct lui *u)
{
    if (u->busy) return;
    uint32_t count=u->source.count ? u->source.count : 1;
    uint8_t body[32+40*LGN_SOURCE_MAX]; memset(body,0,sizeof(body));
    if (u->source.count && (u->first_admin<0 || u->first_admin>=(int)u->source.count)) { status(u,_("Choose the account that becomes the first administrator.")); return; }
    for (uint32_t i=0;i<count;i++) {
        const char *label=u->source.count ? u->labels[i] : u->name;
        if (u->source.count ? !lgn_name_syntax(label) : !lgn_new_name_syntax(label)) {
            status(u,u->source.count ? _("Every account needs a name of up to 20 characters, without \" / \\ [ ] : ; | = , + * ? < >.") :
                                      _("Type a name for the new administrator: up to 20 characters, without \" / \\ [ ] : ; | = , + * ? < >."));
            return;
        }
        uint8_t *r=body+32+40*i; uint32_t id=u->source.count ? u->source.rows[i].old_id : 0;
        for (unsigned j=0;j<4;j++) r[j]=(uint8_t)(id>>(8*j));
        { size_t k=0; while (k<31 && label[k]) k++; memcpy(r+4,label,k); }
    }
    uint32_t first=u->source.count ? u->source.rows[u->first_admin].old_id : 0;
    uint32_t words[3]={1,count,first};
    for (unsigned i=0;i<3;i++) for (unsigned j=0;j<4;j++) body[4*i+j]=(uint8_t)(words[i]>>(8*j));
    u->busy=1; status(u,_("Preparing the accounts..."));
    uint8_t reply[16+144*LUI_ACCOUNTS]; size_t used=0;
    int e=logon_call(u,LGN_OP_ENROLL_PLAN,body,32+40*count,reply,sizeof(reply),&used);
    u->busy=0;
    if (e) { status(u,e==-EINVAL ? _("These names cannot be used. Choose different names.") : _("The accounts could not be prepared. Try again.")); return; }
    u->status[0]=0; enroll_refresh(u);
}
static void enroll_submit(struct lui *u)
{
    if (u->busy || now_of(u)<u->retry_until || u->enroll_record<0 || u->enroll_record>=(int)u->count) return;
    size_t n=strlen(u->password);
    /* fx-accounts2: any password up to 127 characters, empty allowed (owner 2026-11-14). */
    if (n>LGN_SECRET_BYTES-1) { wipe_secret(u); status(u,_("The new password can have at most 127 characters.")); return; }
    if (strcmp(u->password,u->confirm)) { wipe_secret(u); status(u,_("The passwords do not match. Type them again.")); return; }
    uint32_t uid=u->accounts[u->enroll_record].uid;
    u->busy=1; status(u,_("Saving the password..."));
    struct lgn_progress p={0,0,0};
    int e=exchange(u,4,1,uid,"",enroll_imported(u,uid) ? u->old_password : "",u->password,&p);
    wipe_secret(u); u->busy=0;
    if (e) { failed(u,e,0); return; }
    if (!p.status && p.disposition==LGN_ENROLL_STAGED) { u->status[0]=0; enroll_refresh(u); return; }
    if (!p.status && p.disposition==LGN_ENROLL_COMMITTED) { status(u,_("The accounts were converted.")); u->next_query=0; lui_tick(u); return; }
    if (p.status==-EACCES) { status(u,_("The old password is incorrect. Type the password this account used before the upgrade.")); u->retry_until=now_of(u)+1000; }
    else failed(u,p.status ? p.status : -EIO,p.retry_after_ms);
}
/* ---- end sec-user-04 ---------------------------------------------------- */
static void event(struct lui *u, uint32_t op, uint32_t action)
{
    uint8_t body[32], reply[16]; size_t used=0; memset(body,0,32);
    uint32_t words[4]={1,action,op==LGN_OP_POWER_EVENT && !(u->state.flags&LGN_STATE_SESSION) ? 0 : u->state.session,u->state.console};
    for (unsigned i=0;i<4;i++) for (unsigned j=0;j<4;j++) body[4*i+j]=(uint8_t)(words[i]>>(8*j));
    struct lgn_progress p={0,0,0};
    int e=logon_call(u,op,body,32,reply,16,&used);
    if (!e && (used!=16 || lgn_progress_decode(&p,reply,16))) e=-EIO;
    if (!e && p.status==LGN_STATUS_NO_PASSWORD) { u->view=LUI_VIEW_BLANK_LOCK; u->focus=0; u->dirty=1; }
    else if (e) failed(u,e,0);
    u->next_query=0; lui_tick(u);
}
static void command(struct lui *u, uint32_t c)
{
    int e=query(u,c);
    if (e) failed(u,e,0);
    u->next_query=0; u->dirty=1;
}
static void activate(struct lui *u, const struct lui_item *it)
{
    if (!it) return;
    /* fx-animfluid: Back, Cancel and Dismiss dissolve downwards, every other
     * change upwards (motion.h). */
    u->motion_dir=it->action==LUI_BACK || it->action==LUI_CANCEL || it->action==LUI_DISMISS ? -1 : 1;
    switch (it->action) {
    case LUI_TILE:
        if (it->index<0 || (unsigned)it->index>=u->count) break;
        u->selected=it->index; u->view=LUI_VIEW_PASSWORD; u->focus=0; wipe_secret(u); u->status[0]=0;
        if (u->accounts[u->selected].blank_logon && u->state.mode==LGN_MODE_WELCOME) submit(u);
        break;
    case LUI_FIELD_NAME: case LUI_FIELD_PASSWORD: break;
    case LUI_OK: submit(u); break;
    case LUI_BACK:
        wipe_secret(u); u->status[0]=0; u->focus=0;
        if (u->view==LUI_VIEW_OVERRIDE) { u->view=LUI_VIEW_PASSWORD; lgn_wipe(u->name,sizeof(u->name)); (void)query(u,LGN_CMD_OVERRIDE_CANCEL); } /* sec-user-04 */
        else if (u->state.mode==LGN_MODE_SECURITY) u->view=LUI_VIEW_MENU;
        else if (u->state.mode!=LGN_MODE_LOCKED) { u->view=LUI_VIEW_LIST; u->selected=-1; lgn_wipe(u->name,sizeof(u->name)); }
        break;
    case LUI_TYPED: u->view=LUI_VIEW_TYPED; u->focus=0; wipe_secret(u); lgn_wipe(u->name,sizeof(u->name)); u->status[0]=0; break;
    case LUI_POWER_MENU: u->view=LUI_VIEW_CONFIRM_POWER; u->focus=0; break;
    case LUI_SHUTDOWN: case LUI_RESTART:
        if (u->state.mode==LGN_MODE_SECURITY) command(u,it->action==LUI_SHUTDOWN ? LGN_CMD_SHUTDOWN : LGN_CMD_RESTART);
        else event(u,LGN_OP_POWER_EVENT,it->action==LUI_SHUTDOWN ? LGN_EVENT_SHUTDOWN : LGN_EVENT_RESTART);
        break;
    case LUI_RETRY:
        if (u->state.mode==LGN_MODE_ENROLL) { u->status[0]=0; enroll_refresh(u); break; }   /* sec-user-04 */
        u->next_query=0; u->list_valid=0; u->retry_until=0; lui_tick(u); break;
    case LUI_LOCK: event(u,LGN_OP_LOCK_EVENT,LGN_EVENT_LOCK); break;
    case LUI_LOGOFF: u->view=LUI_VIEW_CONFIRM_LOGOFF; u->focus=0; break;
    case LUI_LOGOFF_CONFIRM: command(u,LGN_CMD_LOGOFF); break;
    case LUI_TASKMGR: command(u,LGN_CMD_TASKMGR); break;
    case LUI_SET_PASSWORD: command(u,LGN_CMD_SET_PASSWORD); break;
    case LUI_END_SESSION: command(u,LGN_CMD_FORCE_LOGOFF); break;
    case LUI_CANCEL:
        if (u->view!=LUI_VIEW_MENU && u->state.mode==LGN_MODE_SECURITY) u->view=LUI_VIEW_MENU;
        else if (u->state.mode==LGN_MODE_SECURITY) event(u,LGN_OP_LOCK_EVENT,LGN_EVENT_MENU_RETURN);
        else if (u->state.mode==LGN_MODE_WELCOME || u->state.mode==LGN_MODE_UNAVAILABLE) u->view=LUI_VIEW_LIST;
        else if (u->state.mode==LGN_MODE_ENROLL) enroll_refresh(u);   /* sec-user-04: back to the enrollment step */
        u->focus=0; break;
    case LUI_DISMISS: u->status[0]=0; break;
    case LUI_SCANDISK: command(u,LGN_CMD_SCANDISK); break;      /* fx-diskresize */
    case LUI_REPAIR: command(u,LGN_CMD_SCANDISK_RESTART); break;
    /* sec-user-04 */
    case LUI_OVERRIDE: u->view=LUI_VIEW_OVERRIDE; u->focus=0; wipe_secret(u); lgn_wipe(u->name,sizeof(u->name)); u->status[0]=0; break;
    case LUI_OVERRIDE_OK: override_submit(u); break;
    case LUI_ROW: u->first_admin=it->index; u->focus=0; u->status[0]=0; break;
    case LUI_PLAN_OK: plan_submit(u); break;
    case LUI_ENROLL_OK: enroll_submit(u); break;
    case LUI_FIELD_OLD: case LUI_FIELD_CONFIRM: case LUI_FIELD_LABEL: break;
    }
    u->dirty=1;
}

/* ---- layout ------------------------------------------------------------- */
/* fx-logonui: every session screen is one card centred on the screen under
 * the shared top bar (docs/design/ciukios-design-language.md section 15).
 * Item order, count and actions per view are those of sec-user-03/04 and
 * fx-diskresize: the suites drive them by position (Up twice from the first
 * tile reaches "Type a user name"; Down in Turn off computer is Restart). */
#define CARD_X 100
#define CARD_Y 48
#define CARD_W 440
#define CARD_H 384
#define CARD_R 12
#define PAD 28
#define CX (CARD_X+PAD)
#define CW (CARD_W-2*PAD)
#define CT (CARD_Y+PAD)
#define CTRL_H 30
#define FOOT_Y (CARD_Y+CARD_H-24-CTRL_H)
#define BTN_MIN 96
#define GAP 8
#define BAR_ICON 26
#define AVATAR 60
#define MEDAL 88
#define MEDAL_SIDE 70        /* 0.8 x MEDAL: the portrait inside the medallion */
#define MARK 22
#define MARK_SIDE 18
static const struct du_rect power_box={LUI_W-8-BAR_ICON,3,BAR_ICON,BAR_ICON};
static const struct du_rect restart_box={LUI_W-8-2*BAR_ICON-4,3,BAR_ICON,BAR_ICON};
struct du_rect lui_clock_rect(void) { return (struct du_rect){LUI_ZONE_L+4,1,LUI_ZONE_R-LUI_ZONE_L-8,LUI_TOP-3}; }
static struct lui_item *add(struct lui *u, int action, int index, int x, int y, int w, int h, const char *label, int style)
{
    if (u->item_count>=LUI_ITEMS) return NULL;
    struct lui_item *it=&u->items[u->item_count++];
    *it=(struct lui_item){action,index,{x,y,w,h},label,style};
    return it;
}
static int blank_locked(const struct lui *u) { return u->state.mode==LGN_MODE_LOCKED && (u->state.flags&LGN_STATE_BLANK); }
static const struct lui_item *focused(const struct lui *u)
{ return u->item_count ? &u->items[u->focus<(int)u->item_count ? u->focus : 0] : NULL; }
static char *field_text(struct lui *u, int action)
{
    /* sec-user-04: enrollment's old/confirm secrets and the selected row's label. */
    if (action==LUI_FIELD_OLD) return u->old_password;
    if (action==LUI_FIELD_CONFIRM) return u->confirm;
    if (action==LUI_FIELD_LABEL) return u->first_admin>=0 && u->first_admin<(int)LGN_SOURCE_MAX ? u->labels[u->first_admin] : u->name;
    return action==LUI_FIELD_NAME ? u->name : u->password;
}
static int field_action(int action)
{ return action==LUI_FIELD_NAME || action==LUI_FIELD_PASSWORD || action==LUI_FIELD_OLD || action==LUI_FIELD_CONFIRM || action==LUI_FIELD_LABEL; }
static int font_of(int role)
{
    if (role==LUI_TEXT_TITLE || role==LUI_TEXT_AVATAR) return DESK_FONT_LARGE;
    if (role==LUI_TEXT_HEAD) return desk_theme->font_title;
    if (role==LUI_TEXT_PILL || role==LUI_TEXT_SAFE) return desk_theme->font_bold;
    return desk_theme->font_ui;
}
static struct lui_text *put(struct lui *u, int x, int y, int role, const char *s, size_t n)
{
    if (u->text_count>=LUI_LINES) return NULL;
    struct lui_text *t=&u->texts[u->text_count++];
    if (n>=sizeof(t->text)) n=sizeof(t->text)-1;
    memcpy(t->text,s,n); t->text[n]=0;
    t->font=font_of(role); t->role=role; t->uid=0;
    t->box=(struct du_rect){x,y,du_text_width_font(t->font,t->text),desk_font_line(t->font)};
    return t;
}
/* Word wrap within [x,x+w), centred or left-aligned; '\n' breaks the line.
 * Returns the next y; with dry set only measures. */
static int wrap(struct lui *u, int x, int y, int w, int role, int centre, const char *s, int dry)
{
    int font=font_of(role), line_h=desk_font_line(font)+(role==LUI_TEXT_TITLE ? 0 : 3);
    char line[160];
    while (s && *s) {
        size_t n=0, fit=0;
        while (s[n] && s[n]!='\n' && n<sizeof(line)-1) {
            if (s[n]==' ' || !s[n+1] || s[n+1]=='\n') {
                size_t end=s[n]==' ' ? n : n+1;
                memcpy(line,s,end); line[end]=0;
                if (du_text_width_font(font,line)>w && fit) break;
                fit=end;
            }
            n++;
        }
        if (!fit) fit=n;
        if (!dry) {
            memcpy(line,s,fit); line[fit]=0;
            int tw=du_text_width_font(font,line);
            put(u,centre ? x+(w-tw)/2 : x,y,role,s,fit);
        }
        y+=line_h;
        s+=fit; while (*s==' ') s++;
        if (*s=='\n') s++;
    }
    return y;
}
static int caption_font(int style) { return style==LUI_STYLE_PRIMARY || style==LUI_STYLE_CHOICE ? desk_theme->font_bold : desk_theme->font_ui; }
static int button_w(const char *label, int style)
{ int w=du_text_width_font(caption_font(style),label)+32; return w<BTN_MIN ? BTN_MIN : w; }
/* Buttons right-aligned on one row, added (and focused) left to right. */
static void buttons(struct lui *u, int y, unsigned n, const int *actions, const char *const *labels, const int *styles)
{
    int w[4], total=0;
    for (unsigned i=0;i<n;i++) { w[i]=button_w(labels[i],styles[i]); total+=w[i]+(i ? GAP : 0); }
    int x=CX+CW-total;
    for (unsigned i=0;i<n;i++) { add(u,actions[i],0,x,y,w[i],CTRL_H,labels[i],styles[i]); x+=w[i]+GAP; }
}
static void link(struct lui *u, int action, const char *label)
{ add(u,action,0,CX,FOOT_Y,du_text_width_font(desk_theme->font_ui,label)+8,CTRL_H,label,LUI_STYLE_LINK); }
static int labelled(struct lui *u, int y, int action, const char *caption, int height)
{
    if (caption) { put(u,CX,y,LUI_TEXT_LABEL,caption,strlen(caption)); y+=desk_font_line(desk_theme->font_ui)+3; }
    add(u,action,action==LUI_FIELD_LABEL ? u->first_admin : 0,CX,y,CW,height,NULL,LUI_STYLE_FIELD);
    return y+height;
}
/* The avatar: a disc with the account's first character, or (no name) the
 * Ciuki medallion. */
static int avatar(struct lui *u, int y, const char *name, uint32_t uid)
{
    char first[5]={0};
    if (name && name[0]) {
        size_t n=1; while (n<4 && ((unsigned char)name[n]&0xc0)==0x80) n++;
        memcpy(first,name,n);
        if (first[0]>='a' && first[0]<='z') first[0]=(char)(first[0]-32);
    }
    struct lui_text *t=put(u,CX+(CW-AVATAR)/2,y,LUI_TEXT_AVATAR,first,strlen(first));
    if (t) { t->box=(struct du_rect){CX+(CW-AVATAR)/2,y,AVATAR,AVATAR}; t->uid=uid; }
    return y+AVATAR+12;
}
/* A title of several lines gets lines of balanced length (the narrowest
 * width that keeps the line count), never a lone last word. */
static int title_width(struct lui *u, const char *title)
{
    int lines=(wrap(u,CX,0,CW,LUI_TEXT_TITLE,1,title,1))/desk_font_line(DESK_FONT_LARGE), lo=CW/2, hi=CW;
    if (lines<2) return CW;
    while (lo<hi) {
        int mid=(lo+hi)/2;
        if (wrap(u,CX,0,mid,LUI_TEXT_TITLE,1,title,1)/desk_font_line(DESK_FONT_LARGE)>lines) lo=mid+1; else hi=mid;
    }
    return hi;
}
static int title(struct lui *u, int y, const char *s)
{
    /* A word wider than the card (a long account name) uses the title face. */
    unsigned first=u->text_count;
    int w=title_width(u,s), next=wrap(u,CX+(CW-w)/2,y,w,LUI_TEXT_TITLE,1,s,0);
    for (unsigned i=first;i<u->text_count;i++) if (u->texts[i].box.w>CW) {
        u->text_count=first;
        return wrap(u,CX,y+4,CW,LUI_TEXT_HEAD,1,s,0)+4;
    }
    return next;
}
static int heading(struct lui *u, int y, const char *head, const char *body)
{
    if (head) y=title(u,y,head);
    if (body && *body) y=wrap(u,CX,y+4,CW,LUI_TEXT_BODY,1,body,0);
    return y;
}
static void status_text(struct lui *u, int y)
{ if (u->status[0]) (void)wrap(u,CX,y,CW,LUI_TEXT_STATUS,0,u->status,0); }
/* A form whose status would reach the footer row puts it there, left of
 * the footer's button (right_w pixels wide). */
static void status_or_footer(struct lui *u, int y, int right_w)
{
    if (!u->status[0]) return;
    int h=wrap(u,CX,0,CW,LUI_TEXT_STATUS,0,u->status,1);
    if (y+h<=FOOT_Y-12) { status_text(u,y); return; }
    int w=CW-right_w-16;
    h=wrap(u,CX,0,w,LUI_TEXT_STATUS,0,u->status,1);
    (void)wrap(u,CX,FOOT_Y+(CTRL_H-h)/2+2,w,LUI_TEXT_STATUS,0,u->status,0);
}
/* The title and explanation of the current view (unchanged texts). */
static void view_texts(struct lui *u, const char **head, const char **body, char *line, size_t bytes)
{
    uint32_t mode=u->state_valid ? u->state.mode : 0;
    *head=NULL; *body=NULL;
    if (u->se.action) {   /* fx-sessionend: LOGON's titles, the desktop's status */
        *head=u->se.title[0] ? u->se.title : u->se.action==LUI_SE_LOGOFF ? _("Logging off...") :
              u->se.action==LUI_SE_RESTART ? _("CiukiOS is restarting...") : _("CiukiOS is shutting down...");
        *body=u->se.body;
        (void)line; (void)bytes;
        return;
    }
    switch (mode) {
    case 0: *head=_("Please wait..."); *body=_("Connecting to the logon service."); break;
    case LGN_MODE_STARTING: *head=_("Please wait...");
        /* fx-safefirst: ACCOUNT's first-boot provisioning is still running. */
        *body=u->state.error==-EAGAIN ? _("CiukiOS is preparing the user accounts. The first start can take a few minutes.") :
                                        _("CiukiOS is preparing the logon."); break;
    case LGN_MODE_LOADING: *head=_("Welcome"); *body=_("Loading your personal settings..."); break;
    case LGN_MODE_ENDING: *head=_("Logging off..."); *body=_("Saving your settings and closing your programs."); break;
    case LGN_MODE_POWER: *head=(u->state.flags&LGN_STATE_RESTART) ? _("CiukiOS is restarting...") : _("CiukiOS is shutting down...");
        *body=_("Please wait.");
        if (u->state.flags&LGN_STATE_POWER_UNCERTAIN) {
            *head=_("Shutdown could not complete");
            du_power_uncertain_text(line,bytes,-u->state.error,u->state.flags);   /* fx-hlautorun */
            *body=line;
        } else if (u->state.flags&LGN_STATE_POWER_STOPPED) {
            *head=_("It is now safe to turn off your computer");
            if (u->state.error==-ENOTSUP)
                *body=_("Programs are closed and devices have stopped.\nIt is now safe to turn off your computer.");
            else {
                snprintf(line,bytes,_("Programs are closed and devices have stopped.\nIt is now safe to turn off your computer.\nPower-off returned error %d."),-u->state.error);
                *body=line;
            }
        }
        break;
    case LGN_MODE_UNAVAILABLE: *head=_("Logon is not available");
        *body=u->state.error==-ENOENT ?
            _("The user accounts of this computer come from an earlier CiukiOS and must be converted before anyone can log on. This version cannot convert them yet. Turn off the computer.") :
            _("CiukiOS cannot reach its account service, so nobody can log on right now. Try again, or turn off the computer."); break;
    case LGN_MODE_HIDDEN: *head=_("Please wait..."); break;
    default: break;
    }
    if (u->view==LUI_VIEW_CONFIRM_POWER && (mode==LGN_MODE_WELCOME || mode==LGN_MODE_SECURITY || mode==LGN_MODE_UNAVAILABLE ||
                                           mode==LGN_MODE_ENROLL /* sec-user-04 */)) {
        *head=_("Turn off computer");
        *body=mode==LGN_MODE_SECURITY ? _("What do you want the computer to do? Your programs will be asked to save your work first.") :
                                        _("What do you want the computer to do?");
    } else if (mode==LGN_MODE_WELCOME) {
        if (u->view==LUI_VIEW_LIST) {
            *head=_("To begin, click your user name");
            if (!u->list_valid) *body=_("The list of users is not available. Type a user name instead.");
            else if (!u->count) *body=_("No user can log on from this list. Type a user name instead.");
        } else if (u->view==LUI_VIEW_PASSWORD && u->selected>=0) {
            *head=u->accounts[u->selected].name; *body=_("Type your password");
        } else { *head=_("Log on to CiukiOS"); *body=_("Type your user name and password."); }
    } else if (mode==LGN_MODE_LOCKED && u->view==LUI_VIEW_OVERRIDE) {   /* sec-user-04 */
        /* fx-l10n: whole sentences, with and without the owner's name. */
        if (u->state.owner_name[0])
            snprintf(line,bytes,_("An administrator can end this session. %s's programs will be closed and unsaved work "
                     "will be lost. Type an administrator's user name and password."),u->state.owner_name);
        else snprintf(line,bytes,"%s",_("An administrator can end this session. The user's programs will be closed and unsaved "
                      "work will be lost. Type an administrator's user name and password."));
        *head=_("Log off this user"); *body=line;
    } else if (mode==LGN_MODE_ENROLL) {   /* sec-user-04 */
        if (!u->source_valid) { *head=_("Please wait..."); *body=_("The upgraded user accounts are being prepared."); }
        else if (u->view==LUI_VIEW_ENROLL_PASSWORD && u->enroll_record>=0) {
            uint32_t uid=u->accounts[u->enroll_record].uid;
            *head=u->accounts[u->enroll_record].name;
            if (uid==500) *body=_("Choose the recovery password of the built-in administrator, used in Safe Mode (up to 127 characters).");
            else if (enroll_imported(u,uid)) *body=_("Type the password this account used before the upgrade (leave it empty if it had none), then choose a new password (up to 127 characters; leave it empty for none).");
            else *body=_("Choose a password for this administrator (up to 127 characters; leave it empty for none).");
        } else if (u->view==LUI_VIEW_ENROLL_PASSWORD) { *head=_("Please wait..."); *body=_("Converting the accounts."); }
        else if (!u->source.count) { *head=_("Create the administrator");
            *body=_("This computer was upgraded without user accounts. Type a name for the first administrator."); }
        else { *head=_("Convert the user accounts");
            *body=_("Click the first administrator; the others become standard users. Rows marked * need a new name."); }
    } else if (mode==LGN_MODE_LOCKED) {
        *head=_("This computer is locked");
        if (blank_locked(u)) {
            if (u->state.owner_name[0])
                snprintf(line,bytes,_("%s has no password, so this session cannot be unlocked. End the session to log on again; "
                         "programs that are still open will be closed and unsaved work will be lost."),u->state.owner_name);
            else snprintf(line,bytes,"%s",_("The owner has no password, so this session cannot be unlocked. End the session to log "
                          "on again; programs that are still open will be closed and unsaved work will be lost."));
        } else if (u->state.owner_name[0])
            snprintf(line,bytes,_("Only %s can unlock this computer. Type the password, then press Enter."),u->state.owner_name);
        else snprintf(line,bytes,"%s",_("Only the user who locked it can unlock this computer. Type the password, then press Enter."));
        *body=line;
    } else if (mode==LGN_MODE_SECURITY) {
        if (u->view==LUI_VIEW_CONFIRM_LOGOFF) { *head=_("Log Off CiukiOS");
            *body=_("Are you sure you want to log off? Your programs will be asked to save your work first."); }
        else if (u->view==LUI_VIEW_BLANK_LOCK) { *head=_("Set a password first");
            *body=_("Set a password to lock this account. Without a password, anyone can use this computer while you are away."); }
        else { *head=_("CiukiOS Security");
            if (u->state.owner_name[0]) snprintf(line,bytes,_("You are logged on as %s."),u->state.owner_name);
            else snprintf(line,bytes,"%s",_("You are logged on as a user."));
            *body=line; }
    }
}
/* Progress and terminal screens: the Ciuki medallion, the title and the
 * explanation, centred in the card; Retry (enrollment) in the footer. */
/* fx-sessionend: the session-end screens (LOGON's Logging off, Shutting
 * down, Restarting and "safe to turn off", and the desktop's phase before
 * them) keep the medallion and the title in one place: where a screen with
 * a one-line explanation is centred. Longer content grows downwards and
 * moves up only as far as it must to stay above limit. */
static int session_top(struct lui *u, const char *head, int content, int limit)
{
    int ref=MEDAL+16+wrap(u,CX,0,CW,LUI_TEXT_TITLE,1,head,1)+8+desk_font_line(font_of(LUI_TEXT_BODY))+3;
    int y=CT+(FOOT_Y+CTRL_H-CT-ref)/2;
    if (y+content>limit) y=limit-content;
    return y<CT ? CT : y;
}
static int session_mode(const struct lui *u)
{ return u->se.action || (u->state_valid && (u->state.mode==LGN_MODE_ENDING || u->state.mode==LGN_MODE_POWER)); }
/* fx-animfluid: the logon's own progress screens (Please wait while CiukiOS
 * starts, preparing the desktop) show an indeterminate bar under their text:
 * the segment glides along the track at 60 Hz (motion.h lui_marquee_offset),
 * so the screen visibly works while LOGON waits. Logging off and shutting
 * down continue the desktop's session-end card pixel for pixel
 * (sessionend_screens.c handover), which carries its own determinate bar, so
 * they show none. Text "busy" marks it. */
static int marquee_shown(const struct lui *u)
{
    uint32_t mode=u->state_valid ? u->state.mode : LGN_MODE_STARTING;
    return !u->se.action && (mode==LGN_MODE_STARTING || mode==LGN_MODE_LOADING);
}
static void waiting(struct lui *u, const char *head, const char *body, int foot)
{
    int h=MEDAL+16+(wrap(u,CX,0,CW,LUI_TEXT_TITLE,1,head,1));
    if (body && *body) h=wrap(u,CX,h+8,CW,LUI_TEXT_BODY,1,body,1);
    int busy=marquee_shown(u);
    if (busy) h+=16+LUI_MARQUEE_H;
    int bottom=foot ? FOOT_Y-8 : FOOT_Y+CTRL_H, y=CT+(bottom-CT-h)/2;
    if (session_mode(u)) y=session_top(u,head,h,bottom);
    if (y<CT) y=CT;
    struct lui_text *t=put(u,CX+(CW-MEDAL)/2,y,LUI_TEXT_AVATAR,"",0);
    if (t) { t->box=(struct du_rect){CX+(CW-MEDAL)/2,y,MEDAL,MEDAL}; t->uid=0; }
    y=title(u,y+MEDAL+16,head);
    if (body && *body) y=wrap(u,CX,y+8,CW,LUI_TEXT_BODY,1,body,0);
    if (busy) {
        struct lui_text *t=put(u,0,0,LUI_TEXT_PROGRESS,"busy",4);
        if (t) t->box=(struct du_rect){CX+(CW-LUI_MARQUEE_W)/2,y+16,LUI_MARQUEE_W,LUI_MARQUEE_H};
        y+=16+LUI_MARQUEE_H;
    }
    status_text(u,y+12);
}
/* fx-sessionend: the desktop's session-end card: the medallion and the
 * title where LOGON's session-end screens have them, the status below,
 * the progress bar, and the card's buttons right-aligned in the footer row
 * (Windows: End Now beside Cancel). A status too long for the card drops
 * the medallion rather than clipping the text. */
#define SE_BAR_W 240
#define SE_BAR_H 8
static void session_layout(struct lui *u, const char *head, const char *body)
{
    const struct lui_session *s=&u->se;
    int foot=s->buttons>0, limit=foot ? FOOT_Y-8 : FOOT_Y+CTRL_H;
    int text_h=wrap(u,CX,0,CW,LUI_TEXT_TITLE,1,head,1);
    if (body && *body) text_h=wrap(u,CX,text_h+8,CW,LUI_TEXT_BODY,1,body,1);
    if (s->total) text_h+=14+SE_BAR_H;
    int medal=MEDAL+16+text_h<=limit-CT, y;
    if (medal) {
        y=session_top(u,head,MEDAL+16+text_h,limit);
        struct lui_text *t=put(u,CX+(CW-MEDAL)/2,y,LUI_TEXT_AVATAR,"",0);
        if (t) { t->box=(struct du_rect){CX+(CW-MEDAL)/2,y,MEDAL,MEDAL}; t->uid=0; }
        y+=MEDAL+16;
    } else y=CT;
    y=title(u,y,head);
    if (body && *body) y=wrap(u,CX,y+8,CW,LUI_TEXT_BODY,1,body,0);
    if (s->total) {
        char frac[24]; snprintf(frac,sizeof(frac),"%u/%u",s->done<s->total ? s->done : s->total,s->total);
        struct lui_text *t=put(u,0,0,LUI_TEXT_PROGRESS,frac,strlen(frac));
        if (t) t->box=(struct du_rect){CX+(CW-SE_BAR_W)/2,y+14,SE_BAR_W,SE_BAR_H};
    }
    int w[LUI_SE_BUTTONS], total=0;
    unsigned n=s->buttons<LUI_SE_BUTTONS ? s->buttons : LUI_SE_BUTTONS;
    for (unsigned i=0;i<n;i++) {
        w[i]=button_w(s->button[i].label,s->button[i].primary ? LUI_STYLE_PRIMARY : LUI_STYLE_BUTTON);
        total+=w[i]+(i ? GAP : 0);
    }
    int x=CX+CW-total;
    for (unsigned i=0;i<n;i++) {
        add(u,LUI_SE_BUTTON,(int)i,x,FOOT_Y,w[i],CTRL_H,s->button[i].label,s->button[i].primary ? LUI_STYLE_PRIMARY : LUI_STYLE_BUTTON);
        x+=w[i]+GAP;
    }
}
/* Card views are centred vertically between the card's top and its footer
 * row, keeping room for a two-line status so an error does not move the
 * form; a longer status moves it up. Bar items and the footer row stay. */
static int card_content(const struct lui_item *it) { return it->style!=LUI_STYLE_ICON && it->box.y<FOOT_Y; }
static void centre_card(struct lui *u)
{
    int bottom=CT, status=0, foot=0;
    for (unsigned i=0;i<u->text_count;i++) {
        const struct lui_text *t=&u->texts[i];
        if (t->role==LUI_TEXT_STATUS) { if (t->box.y+t->box.h>status) status=t->box.y+t->box.h; }
        else if (t->box.y+t->box.h>bottom) bottom=t->box.y+t->box.h;
    }
    for (unsigned i=0;i<u->item_count;i++) {
        const struct lui_item *it=&u->items[i];
        if (it->style==LUI_STYLE_ICON) continue;
        if (!card_content(it)) foot=1;
        else if (it->box.y+it->box.h>bottom) bottom=it->box.y+it->box.h;
    }
    int limit=foot ? FOOT_Y-12 : FOOT_Y+CTRL_H, shift=(limit-bottom-36)/2;
    if (status && status+shift>limit) shift=limit-status;
    if (shift<=0) return;
    for (unsigned i=0;i<u->text_count;i++) u->texts[i].box.y+=shift;
    for (unsigned i=0;i<u->item_count;i++) if (card_content(&u->items[i])) u->items[i].box.y+=shift;
}
static void layout(struct lui *u)
{
    u->item_count=0; u->text_count=0; u->chrome_count=0; u->laid=1;
    u->card=(struct du_rect){CARD_X,CARD_Y,CARD_W,CARD_H};
    uint32_t mode=u->state_valid ? u->state.mode : 0;
    const char *head, *body; char line[400];
    view_texts(u,&head,&body,line,sizeof(line));
    int welcome=mode==LGN_MODE_WELCOME, power_choice=u->view==LUI_VIEW_CONFIRM_POWER, y=CT, card=1;
    if (u->se.action) { session_layout(u,head,body); goto bar; }   /* fx-sessionend */
    if (!u->state_valid) { waiting(u,head,body,0); goto bar; }
    if (welcome && !power_choice) {
        if (u->view==LUI_VIEW_LIST) {
            y=heading(u,y,_("Welcome"),NULL);
            y=wrap(u,CX,y+4,CW,LUI_TEXT_SOFT,1,head,0);
            if (body) y=wrap(u,CX,y+4,CW,LUI_TEXT_BODY,1,body,0);
            y+=16;
            unsigned n=u->count<6 ? u->count : 6;
            for (unsigned i=0;i<n;i++) {
                if (n<=3) add(u,LUI_TILE,(int)i,CX,y+(int)i*52,CW,44,u->accounts[i].name,LUI_STYLE_TILE);
                else add(u,LUI_TILE,(int)i,CX+(int)(i%2)*((CW+12)/2),y+(int)(i/2)*52,(CW-12)/2,44,u->accounts[i].name,LUI_STYLE_TILE);
            }
            if (n) y+=(n<=3 ? (int)n : (int)(n+1)/2)*52-8;
            link(u,LUI_TYPED,_("Type a user name"));
            /* fx-diskresize: the read-only C: offer. */
            if (u->state.flags&LGN_STATE_SCANDISK) { const char *l=_("Run ScanDisk now"); int w=button_w(l,LUI_STYLE_PRIMARY); add(u,LUI_SCANDISK,0,CX+CW-w,FOOT_Y,w,CTRL_H,l,LUI_STYLE_PRIMARY); }
            else if (u->state.flags&LGN_STATE_REPAIR) { const char *l=_("Restart and repair"); int w=button_w(l,LUI_STYLE_PRIMARY); add(u,LUI_REPAIR,0,CX+CW-w,FOOT_Y,w,CTRL_H,l,LUI_STYLE_PRIMARY); }
            status_text(u,y+12);
        } else if (u->view==LUI_VIEW_PASSWORD) {
            y=avatar(u,y,u->selected>=0 && (unsigned)u->selected<u->count ? u->accounts[u->selected].name : NULL,
                     u->selected>=0 && (unsigned)u->selected<u->count ? u->accounts[u->selected].uid : 0);
            y=heading(u,y,head,body);
            y=labelled(u,y+14,LUI_FIELD_PASSWORD,_("Password:"),CTRL_H);
            { const int a[]={LUI_OK}, s[]={LUI_STYLE_PRIMARY}; const char *l[]={C_("logon button","Log On")}; buttons(u,y+12,1,a,l,s); }
            link(u,LUI_BACK,_("Back to the user list"));
            status_text(u,y+12+CTRL_H+12);
        } else {
            y=heading(u,y,head,body);
            y=labelled(u,y+14,LUI_FIELD_NAME,_("User name:"),CTRL_H);
            y=labelled(u,y+10,LUI_FIELD_PASSWORD,_("Password:"),CTRL_H);
            { const int a[]={LUI_OK,LUI_BACK}, s[]={LUI_STYLE_PRIMARY,LUI_STYLE_BUTTON};
              const char *l[]={C_("logon button","Log On"),_("Cancel")}; buttons(u,y+12,2,a,l,s); }
            status_text(u,y+12+CTRL_H+12);
        }
        add(u,LUI_POWER_MENU,0,power_box.x,power_box.y,power_box.w,power_box.h,_("Turn Off Computer"),LUI_STYLE_ICON);
    } else if (power_choice && (welcome || mode==LGN_MODE_SECURITY || mode==LGN_MODE_UNAVAILABLE || mode==LGN_MODE_ENROLL /* sec-user-04 */)) {
        y=heading(u,y,head,body)+20;
        int w=(CW-16)/2-12, x=CX+(CW-2*w-16)/2;
        add(u,LUI_SHUTDOWN,0,x,y,w,100,C_("logon power","Shut Down"),LUI_STYLE_CHOICE);
        add(u,LUI_RESTART,0,x+w+16,y,w,100,C_("logon power","Restart"),LUI_STYLE_CHOICE);
        const char *l=_("Cancel"); int bw=button_w(l,LUI_STYLE_BUTTON);
        add(u,LUI_CANCEL,0,CX+CW-bw,FOOT_Y,bw,CTRL_H,l,LUI_STYLE_BUTTON);
        status_text(u,y+100+12);
    } else if (mode==LGN_MODE_LOCKED && u->view==LUI_VIEW_OVERRIDE) {   /* sec-user-04 */
        y=heading(u,y,head,body);
        y=labelled(u,y+12,LUI_FIELD_NAME,_("Administrator's user name:"),CTRL_H);
        y=labelled(u,y+8,LUI_FIELD_PASSWORD,_("Administrator's password:"),CTRL_H);
        const int a[]={LUI_OVERRIDE_OK,LUI_BACK}, s[]={LUI_STYLE_PRIMARY,LUI_STYLE_BUTTON};
        const char *l[]={_("Log Off User"),_("Cancel")}; buttons(u,y+12,2,a,l,s);
        status_text(u,y+12+CTRL_H+10);
    } else if (mode==LGN_MODE_LOCKED) {
        y=avatar(u,y,u->state.owner_name[0] ? u->state.owner_name : NULL,u->state.owner_uid);
        y=heading(u,y,head,body);
        if (blank_locked(u)) {
            const int a[]={LUI_END_SESSION}, s[]={LUI_STYLE_PRIMARY}; const char *l[]={_("End Session")};
            buttons(u,y+16,1,a,l,s); y+=16+CTRL_H;
        } else {
            y=labelled(u,y+14,LUI_FIELD_PASSWORD,_("Password:"),CTRL_H);
            const int a[]={LUI_OK}, s[]={LUI_STYLE_PRIMARY}; const char *l[]={C_("logon button","Unlock")};
            buttons(u,y+12,1,a,l,s); y+=12+CTRL_H;
        }
        link(u,LUI_OVERRIDE,_("Log off this user (administrator)"));   /* sec-user-04 */
        status_text(u,y+12);
    } else if (mode==LGN_MODE_SECURITY) {
        if (u->view==LUI_VIEW_CONFIRM_LOGOFF || u->view==LUI_VIEW_BLANK_LOCK) {
            y=heading(u,y,head,body);
            int logoff=u->view==LUI_VIEW_CONFIRM_LOGOFF;
            const int a[]={logoff ? LUI_LOGOFF_CONFIRM : LUI_SET_PASSWORD,LUI_CANCEL}, s[]={LUI_STYLE_PRIMARY,LUI_STYLE_BUTTON};
            const char *l[]={logoff ? _("Log Off") : _("Set Password..."),_("Cancel")};
            buttons(u,y+20,2,a,l,s);
            status_text(u,y+20+CTRL_H+12);
        } else {
            y=avatar(u,y,u->state.owner_name[0] ? u->state.owner_name : NULL,u->state.owner_uid);
            y=heading(u,y,head,body)+16;
            static const struct { int action; const char *label; } menu[]={
                {LUI_LOCK,N_("Lock Computer")},{LUI_LOGOFF,N_("Log Off...")},{LUI_POWER_MENU,N_("Shut Down...")},
                {LUI_TASKMGR,N_("Task Manager")},{LUI_CANCEL,N_("Cancel")}};
            int w=(CW-12)/2;
            for (unsigned i=0;i<4;i++) add(u,menu[i].action,0,CX+(int)(i%2)*(w+12),y+(int)(i/2)*(CTRL_H+12),w,CTRL_H+4,_(menu[i].label),LUI_STYLE_BUTTON);
            const char *l=_(menu[4].label); int bw=button_w(l,LUI_STYLE_BUTTON);
            add(u,menu[4].action,0,CX+CW-bw,FOOT_Y,bw,CTRL_H,l,LUI_STYLE_BUTTON);
            status_text(u,y+2*(CTRL_H+12)+8);
        }
    } else if (mode==LGN_MODE_UNAVAILABLE) {
        y=heading(u,y,head,body);
        const char *l=_("Retry"); int w=button_w(l,LUI_STYLE_PRIMARY);
        add(u,LUI_RETRY,0,CX+CW-w,FOOT_Y,w,CTRL_H,l,LUI_STYLE_PRIMARY);
        add(u,LUI_POWER_MENU,0,power_box.x,power_box.y,power_box.w,power_box.h,_("Turn Off Computer"),LUI_STYLE_ICON);
        status_text(u,y+12);
    } else if (mode==LGN_MODE_ENROLL && u->view==LUI_VIEW_ENROLL_PASSWORD && u->enroll_record>=0) {   /* sec-user-04 */
        int imported=enroll_imported(u,u->accounts[u->enroll_record].uid);
        y=heading(u,y,head,body)+4;
        if (imported) y=labelled(u,y+6,LUI_FIELD_OLD,_("Old password:"),26);
        y=labelled(u,y+6,LUI_FIELD_PASSWORD,_("New password:"),26);
        y=labelled(u,y+6,LUI_FIELD_CONFIRM,_("Confirm new password:"),26);
        const char *l=_("Next"); int w=button_w(l,LUI_STYLE_PRIMARY);
        add(u,LUI_ENROLL_OK,0,CX+CW-w,FOOT_Y,w,CTRL_H,l,LUI_STYLE_PRIMARY);
        add(u,LUI_POWER_MENU,0,power_box.x,power_box.y,power_box.w,power_box.h,_("Turn Off Computer"),LUI_STYLE_ICON);
        status_or_footer(u,y+10,w);
    } else if (mode==LGN_MODE_ENROLL && u->source_valid) {
        y=heading(u,y,head,body)+12;
        if (!u->source.count) y=labelled(u,y,LUI_FIELD_NAME,_("Administrator name:"),CTRL_H);
        unsigned n=u->source.count;
        int two=n>6, rows=two ? (int)(n+1)/2 : (int)n, rh=two ? 18 : 24, w=two ? (CW-12)/2 : CW;
        for (unsigned i=0;i<n;i++)
            add(u,LUI_ROW,(int)i,CX+(two ? (int)(i/(unsigned)rows)*(w+12) : 0),y+(int)(i%(unsigned)rows)*rh,w,rh-2,u->labels[i],LUI_STYLE_ROW);
        if (n) y+=rows*rh;
        if (u->first_admin>=0 && (unsigned)u->first_admin<u->source.count)
            y=labelled(u,y+8,LUI_FIELD_LABEL,_("New name for the selected account:"),26);
        const char *l=_("Continue"); int bw=button_w(l,LUI_STYLE_PRIMARY);
        add(u,LUI_PLAN_OK,0,CX+CW-bw,FOOT_Y,bw,CTRL_H,l,LUI_STYLE_PRIMARY);
        add(u,LUI_POWER_MENU,0,power_box.x,power_box.y,power_box.w,power_box.h,_("Turn Off Computer"),LUI_STYLE_ICON);
        status_or_footer(u,y+10,bw);
    } else if (mode==LGN_MODE_ENROLL) {
        waiting(u,head,body,1); card=0;
        const char *l=_("Retry"); int w=button_w(l,LUI_STYLE_PRIMARY);
        add(u,LUI_RETRY,0,CX+CW-w,FOOT_Y,w,CTRL_H,l,LUI_STYLE_PRIMARY);
        add(u,LUI_POWER_MENU,0,power_box.x,power_box.y,power_box.w,power_box.h,_("Turn Off Computer"),LUI_STYLE_ICON);
    } else { waiting(u,head,body,0); card=0; }
    if (card) centre_card(u);
bar:
    if (u->focus>=(int)u->item_count) u->focus=0;
    /* The top bar: Restart (and Shut Down when the view's own Shut Down
     * entry is not the bar's icon) open Turn off computer, as the view's
     * Shut Down entry does. Mouse-only: the keyboard order is unchanged. */
    int power_item=-1, bar_icon=0;
    for (unsigned i=0;i<u->item_count;i++) if (u->items[i].action==LUI_POWER_MENU) { power_item=(int)i; bar_icon=u->items[i].style==LUI_STYLE_ICON; }
    if (power_item>=0) {
        u->chrome[u->chrome_count++]=(struct lui_item){LUI_POWER_MENU,1,restart_box,C_("logon power","Restart"),LUI_STYLE_ICON};
        if (!bar_icon) u->chrome[u->chrome_count++]=(struct lui_item){LUI_POWER_MENU,0,power_box,_("Turn Off Computer"),LUI_STYLE_ICON};
    }
    if (u->item_count && !u->se.action) {   /* the keyboard layout the fields type with; fx-sessionend: no fields on the session-end card */
        int x=(power_item>=0 ? restart_box.x : LUI_W-8)-8;
        const char *code=layout_language((unsigned)u->layout);
        struct lui_text *t=put(u,0,0,LUI_TEXT_PILL,code,strlen(code));
        if (t) { int w=t->box.w+14; t->box=(struct du_rect){x-w,7,w,18}; }
    }
    if (u->state_valid && (u->state.flags&LGN_STATE_SAFE)) {   /* Safe Mode in the footer's corners */
        const char *safe=_("Safe Mode"); int w=du_text_width_font(font_of(LUI_TEXT_SAFE),safe);
        put(u,12,LUI_BOTTOM+(LUI_H-LUI_BOTTOM-desk_font_line(font_of(LUI_TEXT_SAFE)))/2,LUI_TEXT_SAFE,safe,strlen(safe));
        put(u,LUI_W-12-w,LUI_BOTTOM+(LUI_H-LUI_BOTTOM-desk_font_line(font_of(LUI_TEXT_SAFE)))/2,LUI_TEXT_SAFE,safe,strlen(safe));
    }
}
/* ---- input -------------------------------------------------------------- */
static void type_key(struct lui *u, unsigned code)
{
    const struct lui_item *it=focused(u);
    if (!it || !field_action(it->action)) return;
    char *text=field_text(u,it->action);
    int naming=it->action==LUI_FIELD_NAME || it->action==LUI_FIELD_LABEL;
    size_t n=strlen(text), cap=naming ? 31 : LGN_SECRET_BYTES-1;
    /* fx-logonui: typing repaints the field only. */
    if (code==DU_KEY_BACKSPACE) { size_t k=acct_rule_last(text,n); if (k) invalidate(u,it->box); while (k--) text[--n]=0; return; }
    unsigned state=((u->modifiers&DU_SHIFT) ? DU_KEYMAP_SHIFT : 0)|((u->modifiers&8u) ? DU_KEYMAP_ALTGR : 0)|
                   ((u->modifiers&16u) ? DU_KEYMAP_CAPS : 0);
    uint32_t cp=du_keymap((enum du_layout)u->layout,code,state);
    /* fx-accounts2: any printable character as UTF-8 (accented names and
     * passwords), within the field: 31 bytes and 20 characters for a name,
     * 127 characters for a password (account_rules.h). */
    char utf8[4]; unsigned len=acct_rule_encode(cp,utf8);
    if (!len || n+len>cap) return;
    if (!naming) { size_t chars=0; (void)acct_rule_text(text,LGN_SECRET_BYTES,NULL,&chars); if (chars>=ACCT_RULE_PASSWORD_MAX) return; }
    if (naming && u->state.mode==LGN_MODE_ENROLL) {
        size_t chars=0; (void)acct_rule_text(text,32,NULL,&chars);
        if (chars>=ACCT_RULE_NAME_CHARS) return;
    }
    memcpy(text+n,utf8,len); text[n+len]=0; invalidate(u,it->box);
}
/* fx-logonui: a focus move repaints the two controls it concerns. */
static void refocus(struct lui *u, int old)
{
    if (old>=0 && old<(int)u->item_count) invalidate(u,u->items[old].box);
    if (u->focus>=0 && u->focus<(int)u->item_count) invalidate(u,u->items[u->focus].box);
}
void lui_input(struct lui *u, const struct ciuki_input_event *e)
{
    if((e->type==CIUKI_INPUT_KEY && e->value) || (e->type==CIUKI_INPUT_BUTTON && e->value)) {
        if(!u->caret_on)invalidate(u,lui_caret_rect(u));   /* fx-logonui: the caret shows again */
        u->caret_on=1;u->caret_next=0;
    }

    /* fx-logon-latency: both events mean the trusted domain owns the
     * console now; a HIDDEN answer is re-asked quickly (query_interval). */
    if (e->type==CIUKI_INPUT_ATTENTION) {
        u->settle_until=now_of(u)+LUI_SETTLE_MS;
        (void)query(u,LGN_CMD_ATTENTION); u->dirty=1; return;
    }
    if (e->type==CIUKI_INPUT_RESYNC) {
        u->modifiers&=16u; u->input_ready=0; u->recorded_valid=0; u->settle_until=now_of(u)+LUI_SETTLE_MS; lui_wake(u); return;
    }
    if (!u->visible || u->busy) return;
    /* Events read before the target has been presented are discarded.
     * ATTENTION/RESYNC above always run, even across a concealed desktop. */
    if (!u->state_valid || !u->input_ready || u->ready_mode!=u->state.mode || u->ready_console!=u->state.console ||
        u->ready_view!=u->view) { u->modifiers&=16u; return; }
    /* fx-logonui: the presented layout stays valid until a full repaint;
     * hover, focus and typing never move a control. */
    if (!u->laid || u->dirty==1) layout(u);
    if (e->type==CIUKI_INPUT_MOTION) {
        /* fx-logon-latency: only a changed hover set repaints; the pointer
         * itself belongs to the compositor (cursor plane or save-under).
         * fx-logonui: only the controls whose hover state changed. */
        u->mouse_x=e->value; u->mouse_y=e->value2;
        uint32_t changed=lui_hot(u)^u->hot;
        for (unsigned i=0;i<32 && changed;i++) if (changed&(1u<<i)) {
            if (i<30 && i<u->item_count) invalidate(u,u->items[i].box);
            else if (i>=30 && i-30<u->chrome_count) invalidate(u,u->chrome[i-30].box);
        }
        return;
    }
    if (e->type==CIUKI_INPUT_BUTTON && e->code==CIUKI_BUTTON_LEFT && e->value) {
        int hit=0;
        for (unsigned i=0;i<u->item_count;i++) if (du_contains(u->items[i].box,u->mouse_x,u->mouse_y)) {
            u->focus=(int)i; struct lui_item it=u->items[i]; activate(u,&it); hit=1; break;
        }
        /* fx-logonui: the top bar's Restart and Shut Down open Turn off
         * computer (Restart preselected), exactly as its Shut Down entry. */
        for (unsigned i=0;!hit && i<u->chrome_count;i++) if (du_contains(u->chrome[i].box,u->mouse_x,u->mouse_y)) {
            struct lui_item it=u->chrome[i]; activate(u,&it);
            if (it.index==1 && u->view==LUI_VIEW_CONFIRM_POWER) u->focus=1;
            break;
        }
        u->dirty=1; return;
    }
    if (e->type!=CIUKI_INPUT_KEY) return;   /* text, wheel and consumer keys never reach a field */
    unsigned code=(unsigned)e->code, bit=code==DU_KEY_LSHIFT || code==DU_KEY_RSHIFT ? DU_SHIFT :
        code==DU_KEY_LCTRL || code==DU_KEY_RCTRL ? DU_CTRL : code==DU_KEY_LALT ? DU_ALT : code==DU_KEY_RALT ? 8u : 0;
    if (bit) { if (e->value) u->modifiers|=bit; else u->modifiers&=~bit; return; }
    if (!e->value) return;
    if (code==0x3a) { u->modifiers^=16u; return; }
    if (now_of(u)<u->retry_until && (code==DU_KEY_ENTER || code==0x11c)) return;
    const struct lui_item *it=focused(u);
    int partial=0, old=u->focus;
    switch (code) {
    case DU_KEY_ENTER: case 0x11c:
        if (it && field_action(it->action)) {
            /* sec-user-04: multi-field forms move to the next field, then submit. */
            if (u->view==LUI_VIEW_OVERRIDE) { if (it->action==LUI_FIELD_NAME) u->focus++; else override_submit(u); break; }
            if (u->view==LUI_VIEW_ENROLL_PASSWORD) { if (it->action!=LUI_FIELD_CONFIRM) u->focus++; else enroll_submit(u); break; }
            if (u->view==LUI_VIEW_ENROLL_PLAN) { plan_submit(u); break; }
            if (it->action==LUI_FIELD_NAME && u->view==LUI_VIEW_TYPED) { u->focus++; break; }
            submit(u);
        } else if (it) { struct lui_item copy=*it; activate(u,&copy); }
        break;
    case DU_KEY_SPACE:
        if (it && !field_action(it->action)) { struct lui_item copy=*it; activate(u,&copy); }
        else { type_key(u,code); partial=1; }
        break;
    case DU_KEY_ESC: {
        /* Esc clears the attempt or returns; it never starts a session. */
        int back=u->state.mode==LGN_MODE_SECURITY ? LUI_CANCEL : LUI_BACK;
        if (u->state.mode==LGN_MODE_LOCKED && u->view==LUI_VIEW_OVERRIDE) { struct lui_item c={LUI_BACK,0,{0,0,0,0},0,0}; activate(u,&c); } /* sec-user-04 */
        else if (u->state.mode==LGN_MODE_ENROLL && u->view!=LUI_VIEW_CONFIRM_POWER) { wipe_secret(u); u->status[0]=0; }
        else if (u->state.mode==LGN_MODE_LOCKED) { wipe_secret(u); u->status[0]=0; }
        else if (u->state.mode==LGN_MODE_SECURITY && u->view==LUI_VIEW_MENU) { struct lui_item c={LUI_CANCEL,0,{0,0,0,0},0,0}; activate(u,&c); }
        else { struct lui_item c={back,0,{0,0,0,0},0,0}; if (u->view==LUI_VIEW_CONFIRM_POWER) c.action=LUI_CANCEL; activate(u,&c); }
        break;
    }
    case DU_KEY_TAB:
        if (u->item_count) u->focus=(u->modifiers&DU_SHIFT) ? (u->focus+(int)u->item_count-1)%(int)u->item_count : (u->focus+1)%(int)u->item_count;
        refocus(u,old); partial=1;
        break;
    case DU_KEY_UP: case DU_KEY_DOWN:
        if (u->item_count) u->focus=code==DU_KEY_UP ? (u->focus+(int)u->item_count-1)%(int)u->item_count : (u->focus+1)%(int)u->item_count;
        refocus(u,old); partial=1;
        break;
    default: type_key(u,code); partial=1; break;
    }
    if (!partial) u->dirty=1;
}

/* ---- view ----------------------------------------------------------------- */
static void text(struct du_canvas *c, int font, int x, int y, const char *s, uint32_t ink) { du_text_font(c,font,x,y,s,ink); }
/* Word wrap within width; returns the next y. */
int lui_paragraph(struct du_canvas *c, int x, int y, int w, const char *s, uint32_t ink)
{
    char line[160]; int line_h=desk_font_line(desk_theme->font_ui)+3;
    while (*s) {
        size_t n=0, fit=0;
        /* fx-logonfs: '\n' is a hard line break, never a glyph. */
        while (s[n] && s[n]!='\n' && n<sizeof(line)-1) {
            if (s[n]==' ' || !s[n+1] || s[n+1]=='\n') {
                size_t end=s[n]==' ' ? n : n+1;
                memcpy(line,s,end); line[end]=0;
                if (du_text_width_font(desk_theme->font_ui,line)>w && fit) break;
                fit=end;
            }
            n++;
        }
        if (!fit) fit=n;
        memcpy(line,s,fit); line[fit]=0;
        text(c,desk_theme->font_ui,x,y,line,ink); y+=line_h;
        s+=fit; while (*s==' ') s++;
        if (*s=='\n') s++;
    }
    return y;
}
/* Caption centred in a box (cap height centred vertically). */
static void caption(struct du_canvas *c, struct du_rect b, int font, const char *s, uint32_t ink)
{
    if (!s) return;
    int tw=du_text_width_font(font,s);
    text(c,font,b.x+(b.w-tw)/2,b.y+(b.h-desk_font_cap(font)+1)/2,s,ink);
}
struct du_rect lui_caret_rect(struct lui *u)
{
    const struct lui_item *it=focused(u);
    if(!u->visible || u->busy || !it || !field_action(it->action))return (struct du_rect){0};
    const char *value=field_text(u,it->action);char shown[LGN_SECRET_BYTES];
    if(it->action==LUI_FIELD_NAME || it->action==LUI_FIELD_LABEL)snprintf(shown,sizeof(shown),"%s",value);
    else {size_t n=0;for(const char *p=value;*p;p++)n+=((unsigned char)*p&0xc0)!=0x80;memset(shown,'*',n);shown[n]=0;}
    int x=it->box.x+10+du_text_width_font(desk_theme->font_ui,shown);
    if(x>it->box.x+it->box.w-6)x=it->box.x+it->box.w-6;
    return (struct du_rect){x,it->box.y+7,1,it->box.h-14};
}
static void field(struct du_canvas *c, const struct lui_item *it, const char *value, int secret, int focus, int caret)
{
    const struct lui_palette *p=P();
    if (focus) look_box(c,it->box,6,2,p->focus,p->field);
    else look_box(c,it->box,6,1,p->field_line,p->field);
    char shown[LGN_SECRET_BYTES]; size_t n=0;
    for (const char *v=value;*v && n<sizeof(shown)-1;v++) n+=((unsigned char)*v&0xc0)!=0x80;   /* one star per character */
    if (secret) { memset(shown,'*',n); shown[n]=0; } else snprintf(shown,sizeof(shown),"%s",value);
    int font=desk_theme->font_ui, y=it->box.y+(it->box.h-desk_font_cap(font)+1)/2;
    du_text_fit(c,it->box.x+10,y,it->box.w-20,shown,p->field_text);
    if (caret) {
        int x=it->box.x+10+du_text_width_font(font,shown);
        if (x>it->box.x+it->box.w-6) x=it->box.x+it->box.w-6;
        du_vline(c,x,it->box.y+7,it->box.h-14,p->field_text);
    }
}
/* Portrait caches: box-filtered once per portrait, never per frame. */
static struct { const uint32_t *source; uint32_t mark[MARK_SIDE*MARK_SIDE], medal[MEDAL_SIDE*MEDAL_SIDE]; } scaled;
static void portraits(const struct lui *u)
{
    if (!u->portrait || scaled.source==u->portrait) return;
    look_scale_portrait(u->portrait,scaled.mark,MARK_SIDE);
    look_scale_portrait(u->portrait,scaled.medal,MEDAL_SIDE);
    scaled.source=u->portrait;
}
/* fx-logonui: an account's picture. The account picture lane (fx-acctpics)
 * binds this to the account service's per-account picture: a square XRGB
 * bitmap of *side pixels, or NULL when the account has none. */
const struct du_icon *(*lui_account_picture)(const char *, uint32_t, unsigned, unsigned);
static const uint32_t *account_picture(const struct lui *u, uint32_t uid, int *side)
{
    /* fx-acctpics: the chosen picture from AUTH LIST, else the uid's catalogue default (libdeskui caches it). */
    const char *chosen=NULL;
    for (unsigned i=0;i<u->count;i++) if (u->accounts[i].uid==uid && u->accounts[i].picture[0]) { chosen=u->accounts[i].picture; break; }
    const struct du_icon *icon=lui_account_picture ? lui_account_picture(chosen,uid,96,0) : NULL;
    if (!icon || !icon->argb || !icon->size) { *side=0; return NULL; }
    *side=(int)icon->size; return icon->argb;
}
/* The one painter of an account's round picture (Welcome tiles, password
 * header, locked screen, security menu): the account's picture cropped to a
 * circle, or, without one, a Ciuki-tan disc with the name's first
 * character. A thin ring frames both. */
static void account_disc(const struct lui *u, struct du_canvas *c, struct du_rect b, uint32_t uid, const char *name, int font)
{
    const struct lui_palette *p=P();
    double r=b.w/2.0, cx=b.x+r, cy=b.y+r;
    int side=0; const uint32_t *picture=uid ? account_picture(u,uid,&side) : NULL;
    look_disc(c,cx,cy,r,p->card_line);
    if (picture && side>0) {
        for (int y=b.y;y<b.y+b.h;y++) for (int x=b.x;x<b.x+b.w;x++) {
            double dx=x+0.5-cx, dy=y+0.5-cy;
            int sx=(x-b.x)*side/b.w, sy=(y-b.y)*side/b.h;
            look_blend(c,x,y,picture[sy*side+sx],look_cover(r-1.5-look_sqrt(dx*dx+dy*dy)));
        }
        return;
    }
    look_disc(c,cx,cy,r-1.5,p->avatar);
    char first[5]={0};
    if (name && name[0]) {
        size_t n=1; while (n<4 && ((unsigned char)name[n]&0xc0)==0x80) n++;
        memcpy(first,name,n);
        if (first[0]>='a' && first[0]<='z') first[0]=(char)(first[0]-32);
    }
    caption(c,b,font,first,p->avatar_text);
}
static void avatar_paint(struct lui *u, struct du_canvas *c, const struct lui_text *t)
{
    if (!t->text[0]) {
        portraits(u);
        look_medallion(c,t->box.x,t->box.y,t->box.w,u->portrait ? scaled.medal : NULL,MEDAL_SIDE*t->box.w/MEDAL);
        return;
    }
    account_disc(u,c,t->box,t->uid,t->text,DESK_FONT_LARGE);
}
static uint32_t role_ink(int role)
{
    const struct lui_palette *p=P();
    switch (role) {
    case LUI_TEXT_TITLE: case LUI_TEXT_HEAD: return p->title;
    case LUI_TEXT_SOFT: return p->soft;
    case LUI_TEXT_LABEL: return p->label;
    case LUI_TEXT_STATUS: case LUI_TEXT_SAFE: return p->warn;
    case LUI_TEXT_PILL: return p->bar_text;
    default: return p->text;
    }
}
static void item_paint(struct lui *u, struct du_canvas *c, const struct lui_item *it, int f, int hot)
{
    const struct lui_palette *p=P();
    struct du_rect b=it->box;
    switch (it->style) {
    case LUI_STYLE_FIELD:
        field(c,it,field_text(u,it->action),it->action==LUI_FIELD_PASSWORD || it->action==LUI_FIELD_OLD || it->action==LUI_FIELD_CONFIRM,
              f,f && u->caret_on);
        break;
    case LUI_STYLE_TILE: {
        if (f) look_box(c,b,8,2,p->focus,p->tile_sel);
        else if (hot || it->index==u->selected) look_rrect(c,b,8,p->tile_hot);
        int d=b.h-8;
        account_disc(u,c,(struct du_rect){b.x+5,b.y+4,d,d},
                     it->index>=0 && (unsigned)it->index<u->count ? u->accounts[it->index].uid : 0,it->label,desk_theme->font_title);
        int font; size_t split;
        (void)lui_tile_name(it->label,b.w-b.h-12,&font,&split);
        if (!split) text(c,font,b.x+b.h+4,b.y+(b.h-desk_font_cap(font)+1)/2,it->label,p->title);
        else {   /* two lines */
            char first[32]; memcpy(first,it->label,split); first[split]=0;
            int line=desk_font_line(font), y=b.y+(b.h-2*line)/2;
            const char *rest=it->label+split; while (*rest==' ') rest++;
            text(c,font,b.x+b.h+6,y,first,p->title); text(c,font,b.x+b.h+6,y+line,rest,p->title);
        }
        break;
    }
    case LUI_STYLE_ROW: {   /* sec-user-04: one G32 source row */
        int chosen=it->index==u->first_admin;
        if (f) look_box(c,b,5,1,p->focus,chosen ? p->tile_sel : p->tile_hot);
        else if (chosen) look_rrect(c,b,5,p->tile_sel);
        else if (hot) look_rrect(c,b,5,p->tile_hot);
        char row[96]; int tick=0;
        lui_row_text(u,it->index,it->label,row,sizeof(row),b.w-16,&tick);
        du_text_fit(c,b.x+8,b.y+(b.h-desk_font_cap(desk_theme->font_ui)+1)/2,b.w-16-(tick ? 16 : 0),row,chosen ? p->title : p->text);
        if (tick) {   /* the administrator mark when its words do not fit: the accent tick */
            double x=b.x+b.w-16, y=b.y+b.h/2.0;
            for (int py=b.y;py<b.y+b.h;py++) for (int px=b.x+b.w-20;px<b.x+b.w-4;px++) {
                double d1=look_segment(px+0.5,py+0.5,x-4,y,x-1,y+3), d2=look_segment(px+0.5,py+0.5,x-1,y+3,x+5,y-4);
                look_blend(c,px,py,p->link_hot,look_cover(0.9-(d1<d2 ? d1 : d2)));
            }
        }
        break;
    }
    case LUI_STYLE_LINK: {
        int font=desk_theme->font_ui, tw=du_text_width_font(font,it->label), y=b.y+(b.h-desk_font_cap(font)+1)/2;
        uint32_t ink=hot || f ? p->link_hot : p->link;
        if (f) look_box(c,b,5,1,p->focus,p->card);
        text(c,font,b.x+4,y,it->label,ink);
        if (hot || f) du_hline(c,b.x+4,y+desk_font_cap(font)+3,tw,ink);
        break;
    }
    case LUI_STYLE_ICON:
        if (f) look_box(c,b,6,2,p->bar_text,hot ? p->bar_hot : look_mix(p->bar_bottom,p->bar,128));   /* on the bar: its ink rings it */
        else if (hot) look_rrect(c,b,6,p->bar_hot);
        look_glyph(c,it->index==1 ? LOOK_GLYPH_RESTART : LOOK_GLYPH_POWER,b.x+(b.w-16)/2,b.y+(b.h-16)/2,16,p->bar_text);
        break;
    case LUI_STYLE_CHOICE: {   /* Turn off computer: Shut Down, Restart */
        uint32_t face=hot ? p->button_hot : p->button;
        look_box(c,b,10,f ? 2 : 1,f ? p->focus : p->button_line,face);
        int g=34;
        look_glyph(c,it->action==LUI_RESTART ? LOOK_GLYPH_RESTART : LOOK_GLYPH_POWER,b.x+(b.w-g)/2,b.y+16,g,
                   it->action==LUI_RESTART ? p->link_hot : p->warn);
        caption(c,(struct du_rect){b.x,b.y+58,b.w,28},caption_font(it->style),it->label,p->button_text);
        break;
    }
    case LUI_STYLE_PRIMARY: {
        uint32_t face=hot ? p->accent_hot : p->accent;
        if (f) look_box(c,b,6,2,p->focus,face);
        else look_rrect(c,b,6,face);
        caption(c,b,caption_font(it->style),it->label,p->accent_text);
        break;
    }
    default: {
        uint32_t face=hot ? p->button_hot : p->button;
        look_box(c,b,6,f ? 2 : 1,f ? p->focus : p->button_line,face);
        caption(c,b,caption_font(it->style),it->label,p->button_text);
        break;
    }
    }
}
void lui_row_text(const struct lui *u, int index, const char *label, char *out, size_t bytes, int width, int *tick)
{
    const struct lgn_source *src=&u->source;
    const char *name=label && label[0] ? label : src->rows[index].name;
    const char *mark=(src->rows[index].flags&LGN_SOURCE_REPLACE) && !(label && label[0]) ? " *" : "";
    *tick=0;
    snprintf(out,bytes,"%s%s%s",name,mark,index==u->first_admin ? _("  - administrator") : "");
    if (index==u->first_admin && du_text_width_font(desk_theme->font_ui,out)>width) {
        snprintf(out,bytes,"%s%s",name,mark); *tick=1;
    }
}
int lui_tile_name(const char *name, int width, int *font, size_t *split)
{
    const int faces[3]={desk_theme->font_title,desk_theme->font_bold,desk_theme->font_ui};
    *split=0;
    for (int i=0;i<3;i++) if (du_text_width_font(faces[i],name)<=width) { *font=faces[i]; return 1; }
    *font=desk_theme->font_ui;
    /* Two lines: the last space that fits, else the last whole character. */
    size_t n=strlen(name), best=0, space=0; char head[32];
    for (size_t k=1;k<n && k<sizeof(head);k++) {
        if (((unsigned char)name[k]&0xc0)==0x80) continue;
        memcpy(head,name,k); head[k]=0;
        if (du_text_width_font(*font,head)>width) break;
        best=k; if (name[k]==' ') space=k;
    }
    *split=space ? space : best;
    if (!*split) return 0;
    const char *rest=name+*split; while (*rest==' ') rest++;
    return du_text_width_font(*font,rest)<=width;
}
/* sec-user-06: one serial record per painted view change (mode, view,
 * items, listed accounts, status class), so the suites drive Welcome, the
 * locked screen and the security menu from LOGON_UI's own state. Classes
 * and counts only: no name, no typed text. */
static const char *status_class(const struct lui *u)
{
    if (!u->status[0]) return "none";
    /* fx-l10n: the status texts are compared in the session's language. */
    if (!strcmp(u->status,_("The user name or password is incorrect. Check the name and type the password again."))) return "incorrect";
    if (!strcmp(u->status,_("Please wait a moment, then try again."))) return "wait";
    if (!strcmp(u->status,_("Logon is not available right now. Try again in a moment."))) return "unavailable";
    return "other";
}
static const char *const modes[]={"none","starting","welcome","loading","hidden","locked","security",
                                  "ending","unavailable","power","enroll"};
static const char *const views[]={"list","password","typed","confirm-logoff","confirm-power","blank-lock","menu",
                                  "override","enroll-plan","enroll-password"};
const char *lui_mode_name(uint32_t mode) { return mode<sizeof(modes)/sizeof(modes[0]) ? modes[mode] : "other"; }
const char *lui_view_name(int view) { return (unsigned)view<sizeof(views)/sizeof(views[0]) ? views[view] : "other"; }
static void view_record(struct lui *u)
{
    static const char *const classes[]={"none","incorrect","wait","unavailable","other"};
    const char *cls=status_class(u);
    uint32_t klass=0;
    while (klass<4 && strcmp(classes[klass],cls)) klass++;
    uint32_t mode=u->state_valid ? u->state.mode : 0;
    uint32_t now[5]={mode,(uint32_t)u->view,u->item_count,u->count,klass};
    if (u->recorded_valid && !memcmp(now,u->recorded,sizeof(now))) return;
    memcpy(u->recorded,now,sizeof(now)); u->recorded_valid=1;
    char line[128];
    snprintf(line,sizeof(line),"[logon-ui] view mode=%s view=%s items=%u accounts=%u status=%s",
             lui_mode_name(mode),lui_view_name(u->view),
             u->item_count,u->count,cls);
    note(u,line);
}
void lui_presented(struct lui *u, int error)
{
    u->input_ready=!error && u->state_valid && u->visible && u->state.console;
    if (!u->input_ready) return;
    u->ready_mode=u->state.mode; u->ready_console=u->state.console; u->ready_view=u->view;
    view_record(u);
    /* fx-logonframe round 2: reported on a later tick, only for a frame that
     * was presented (a failed present returned above). */
    if (power_due(u,u->state.generation)) follow(u,LUI_ASYNC_POWER,u->state.generation);
}
/* Items whose look follows the pointer (lui_paint's "hot"): every control
 * but the text fields; bits 30 and 31 are the top bar's chrome buttons. */
static int hover_item(const struct lui_item *it) { return it->style!=LUI_STYLE_FIELD; }
uint32_t lui_hot(const struct lui *u)
{
    uint32_t mask=0;
    for (unsigned i=0;i<u->item_count && i<30;i++)
        if (hover_item(&u->items[i]) && du_contains(u->items[i].box,u->mouse_x,u->mouse_y)) mask|=1u<<i;
    for (unsigned i=0;i<u->chrome_count;i++)
        if (du_contains(u->chrome[i].box,u->mouse_x,u->mouse_y)) mask|=1u<<(30+i);
    return mask;
}
/* ---- fx-logon-latency: static layer cache ---------------------------------
 * Everything painted before the view-dependent content: identical for every
 * mode and view. Keyed by what can change its pixels: the theme (record and
 * identity), the appearance scheme, the logical/physical font scale, the
 * portrait and (fx-logonui) the session palette; a generation forces a
 * rebuild after a mode or theme change. fx-logonui: the background, the top
 * bar with the Ciuki mark, the card with its soft shadow and rounded
 * corners and the footer's tagline are all here, so these effects are
 * rendered once per mode, never per frame. */
static void static_layer(struct lui *u, struct du_canvas *c)
{
    const struct lui_palette *p=P();
    look_vgradient(c,0,LUI_TOP-1,p->bar,p->bar_bottom);
    look_vgradient(c,LUI_TOP-1,LUI_BOTTOM,p->bg,p->bg_bottom);
    du_fill(c,(struct du_rect){0,LUI_BOTTOM,LUI_W,LUI_H-LUI_BOTTOM},p->bg_bottom);
    du_hline(c,0,LUI_TOP-1,LUI_W,p->bar_line);
    portraits(u);
    look_medallion(c,5,(LUI_TOP-1-MARK)/2,MARK,u->portrait ? scaled.mark : NULL,MARK_SIDE);
    int bold=desk_theme->font_bold;
    text(c,bold,34,(LUI_TOP-1-desk_font_cap(bold)+1)/2,"CiukiOS",p->bar_text);
    struct du_rect card={CARD_X,CARD_Y,CARD_W,CARD_H};
    look_shadow(c,card,CARD_R,18,6,p->shadow);
    look_box(c,card,CARD_R,1,p->card_line,p->card);
    du_hline(c,card.x+CARD_R,card.y+1,card.w-2*CARD_R,p->card_top);
    int font=desk_theme->font_ui, tw=du_text_width_font(font,TAGLINE);
    text(c,font,LUI_W/2-tw/2,LUI_BOTTOM+(LUI_H-LUI_BOTTOM-desk_font_cap(font)+1)/2,TAGLINE,p->soft);
}
static struct {
    uint32_t pixels[LUI_W*LUI_H];
    int valid, active, scale, palette;
    unsigned generation, built;
    const uint32_t *portrait;
    const struct desk_theme *identity;
    struct desk_theme theme;
    struct appearance appearance;
} layer;
void lui_static_invalidate(void) { layer.generation++; }
static int layer_current(const struct lui *u)
{
    return layer.valid && layer.built==layer.generation && layer.portrait==u->portrait && layer.identity==desk_theme &&
        layer.active==desk_appearance_active && layer.scale==desk_scale(1000) && layer.palette==palette_index &&
        !memcmp(&layer.theme,desk_theme,sizeof(layer.theme)) &&
        (!desk_appearance_active || !memcmp(&layer.appearance,&desk_appearance,sizeof(layer.appearance)));
}
/* Copies the static layer under the canvas clip, building it first when
 * stale. A partial repaint copies only its rectangle. */
static struct du_rect hull(struct du_rect, struct du_rect);
static void static_build(struct lui *u)
{
    if (layer_current(u)) return;
    struct du_canvas own={layer.pixels,LUI_W,LUI_H,{0,0,LUI_W,LUI_H}};
    static_layer(u,&own);
    layer.valid=1; layer.built=layer.generation; layer.portrait=u->portrait; layer.identity=desk_theme;
    layer.active=desk_appearance_active; layer.scale=desk_scale(1000); layer.theme=*desk_theme; layer.palette=palette_index;
    if (desk_appearance_active) layer.appearance=desk_appearance;
    u->cost.static_builds++;
}
const uint32_t *lui_static_pixels(struct lui *u) { static_build(u); return layer.pixels; }
int lui_static_current(const struct lui *u) { return layer_current(u); }
/* fx-animfluid: everything lui_paint draws over the static layer (the clock,
 * every text, control and top bar button, with the 3 px margin the partial
 * repaints use), laid out first for a pending full repaint. */
static void bound(struct du_rect out[2], struct du_rect b)
{
    struct du_rect *r=&out[b.y<LUI_TOP ? 0 : 1];
    *r=r->w>0 ? hull(*r,b) : b;
}
void lui_content_bounds(struct lui *u, struct du_rect out[2])
{
    if (!u->laid || u->dirty==1) layout(u);
    out[0]=lui_clock_rect(); out[1]=(struct du_rect){0,0,0,0};
    for (unsigned i=0;i<u->text_count;i++) bound(out,u->texts[i].box);
    for (unsigned i=0;i<u->item_count;i++) bound(out,u->items[i].box);
    for (unsigned i=0;i<u->chrome_count;i++) bound(out,u->chrome[i].box);
    for (int k=0;k<2;k++) if (out[k].w>0)
        out[k]=du_intersection((struct du_rect){out[k].x-3,out[k].y-3,out[k].w+6,out[k].h+6},(struct du_rect){0,0,LUI_W,LUI_H});
}
static void static_paint(struct lui *u, struct du_canvas *c)
{
    if (c->pixels==layer.pixels || c->width!=LUI_W || c->height!=LUI_H) { static_layer(u,c); return; }
    static_build(u);
    struct du_rect r=du_intersection(c->clip,(struct du_rect){0,0,LUI_W,LUI_H});
    for (int y=r.y;y<r.y+r.h;y++) memcpy(c->pixels+(size_t)y*LUI_W+r.x,layer.pixels+(size_t)y*LUI_W+r.x,(size_t)r.w*4);
}
/* ---- fx-logonui: the top bar clock ---------------------------------------- */
static const char *const weekdays[]={N_("Sunday"),N_("Monday"),N_("Tuesday"),N_("Wednesday"),N_("Thursday"),N_("Friday"),N_("Saturday")};
static const char *const months[]={N_("January"),N_("February"),N_("March"),N_("April"),N_("May"),N_("June"),N_("July"),
                                   N_("August"),N_("September"),N_("October"),N_("November"),N_("December")};
/* Local minutes since 1970 to "Tuesday 17 November  23:47" (civil date from
 * days: H. Hinnant's days_from_civil inverse, public domain). */
void lui_clock_text(int64_t minute, char *out, size_t bytes)
{
    int64_t days=minute>=0 ? minute/1440 : 0, m=minute>=0 ? minute%1440 : 0;
    int weekday=(int)((days+4)%7);
    int64_t z=days+719468, era=z/146097, doe=z-era*146097, yoe=(doe-doe/1460+doe/36524-doe/146096)/365;
    int64_t doy=doe-(365*yoe+yoe/4-yoe/100), mp=(5*doy+2)/153;
    int day=(int)(doy-(153*mp+2)/5+1), month=(int)(mp<10 ? mp+3 : mp-9);
    snprintf(out,bytes,"%s %d %s   %02d:%02d",_(weekdays[weekday]),day,_(months[month-1]),(int)(m/60),(int)(m%60));
}
static struct du_rect hull(struct du_rect a, struct du_rect b)
{
    int x0=a.x<b.x ? a.x : b.x, y0=a.y<b.y ? a.y : b.y;
    int x1=a.x+a.w>b.x+b.w ? a.x+a.w : b.x+b.w, y1=a.y+a.h>b.y+b.h ? a.y+a.h : b.y+b.h;
    return (struct du_rect){x0,y0,x1-x0,y1-y0};
}
/* fx-logonui: record a changed rectangle (a control, the caret, the clock)
 * for a partial repaint; overlapping rectangles merge, a fifth merges into
 * the first. A full repaint already pending covers everything. */
static void invalidate(struct lui *u, struct du_rect r)
{
    if (u->dirty==1 || r.w<=0 || r.h<=0) return;
    r=du_intersection((struct du_rect){r.x-3,r.y-3,r.w+6,r.h+6},(struct du_rect){0,0,LUI_W,LUI_H});
    if (r.w<=0 || r.h<=0) return;
    if (u->dirty!=2) u->damage_count=0;
    for (unsigned i=0;i<u->damage_count;i++) {
        struct du_rect o=du_intersection(u->damage[i],r);
        if (o.w>0 && o.h>0) { u->damage[i]=hull(u->damage[i],r); u->dirty=2; return; }
    }
    if (u->damage_count<4) u->damage[u->damage_count++]=r;
    else u->damage[0]=hull(u->damage[0],r);
    u->dirty=2;
}
unsigned lui_repaint_areas(const struct lui *u, struct du_rect out[4])
{
    if (!u->dirty) return 0;
    if (u->dirty==2 && u->laid && u->damage_count) {
        for (unsigned i=0;i<u->damage_count;i++) out[i]=u->damage[i];
        return u->damage_count;
    }
    out[0]=(struct du_rect){0,0,LUI_W,LUI_H};
    return 1;
}
struct du_rect lui_repaint_area(const struct lui *u)
{
    struct du_rect r[4]; unsigned n=lui_repaint_areas(u,r);
    if (!n) return (struct du_rect){0};
    for (unsigned i=1;i<n;i++) r[0]=hull(r[0],r[i]);
    return r[0];
}
static void clock_tick(struct lui *u)
{
    int64_t s=u->wall_s ? u->wall_s(u->host ? u->host->ctx : NULL) : -1, minute=s<0 ? -1 : s/60;
    if (minute==u->clock_minute) return;
    u->clock_minute=minute;
    invalidate(u,lui_clock_rect());
}
void lui_set_clock(struct lui *u, int64_t (*wall_s)(void *)) { u->wall_s=wall_s; clock_tick(u); }
void lui_paint(struct lui *u, struct du_canvas *c)
{
    uint64_t begin=us_of(u);
    int full=!c->clip.x && !c->clip.y && c->clip.w>=c->width && c->clip.h>=c->height;
    if (full || !u->laid) layout(u);
    static_paint(u,c);
    uint64_t dynamic=us_of(u);
    u->cost.static_us+=dynamic-begin;
    const struct lui_palette *p=P();
    struct du_rect clock=lui_clock_rect();
    if (u->clock_minute>=0 && look_meets(c,clock)) {
        char now[96]; lui_clock_text(u->clock_minute,now,sizeof(now));
        int font=desk_theme->font_ui, tw=du_text_width_font(font,now);
        struct du_canvas inside=*c; inside.clip=du_intersection(c->clip,clock);
        text(&inside,font,LUI_W/2-tw/2,(LUI_TOP-1-desk_font_cap(font)+1)/2,now,p->bar_text);
    }
    for (unsigned i=0;i<u->text_count;i++) {
        const struct lui_text *t=&u->texts[i];
        if (!look_meets(c,(struct du_rect){t->box.x-3,t->box.y-3,t->box.w+6,t->box.h+6})) continue;
        if (t->role==LUI_TEXT_AVATAR) { avatar_paint(u,c,t); continue; }
        if (t->role==LUI_TEXT_PROGRESS && !strcmp(t->text,"busy")) {   /* fx-animfluid: the marquee */
            look_rrect(c,t->box,t->box.h/2,p->field_line);
            int x=t->box.x+lui_marquee_offset(u->marquee_ms,t->box.w,LUI_MARQUEE_SEG);
            look_rrect(c,(struct du_rect){x,t->box.y,LUI_MARQUEE_SEG,t->box.h},t->box.h/2,p->accent);
            continue;
        }
        if (t->role==LUI_TEXT_PROGRESS) {   /* fx-sessionend: track and accent fill, rounded */
            unsigned done=0, total=0;
            if (sscanf(t->text,"%u/%u",&done,&total)!=2 || !total) continue;
            look_rrect(c,t->box,t->box.h/2,p->field_line);
            int w=(int)((uint64_t)t->box.w*done/total);
            if (w>=t->box.h) look_rrect(c,(struct du_rect){t->box.x,t->box.y,w,t->box.h},t->box.h/2,p->accent);
            continue;
        }
        if (t->role==LUI_TEXT_PILL) {
            look_box(c,t->box,t->box.h/2,1,p->bar_line,p->bar_hot);
            caption(c,t->box,t->font,t->text,p->bar_text);
            continue;
        }
        text(c,t->font,t->box.x,t->box.y,t->text,role_ink(t->role));
    }
    for (unsigned i=0;i<u->item_count;i++) {
        const struct lui_item *it=&u->items[i];
        if (!look_meets(c,(struct du_rect){it->box.x-3,it->box.y-3,it->box.w+6,it->box.h+6})) continue;
        item_paint(u,c,it,(int)i==u->focus,hover_item(it) && du_contains(it->box,u->mouse_x,u->mouse_y));
    }
    for (unsigned i=0;i<u->chrome_count;i++) {
        const struct lui_item *it=&u->chrome[i];
        if (look_meets(c,it->box)) item_paint(u,c,it,0,du_contains(it->box,u->mouse_x,u->mouse_y));
    }
    /* Pointer belongs to the shared desktop compositor, never the view. */
    u->hot=lui_hot(u);
    u->dirty=0; u->damage_count=0;
    u->cost.view_us+=us_of(u)-dynamic;
}
/* ---- fx-sessionend: the desktop's session-end card ------------------------ */
static int same_text(const struct lui_text *a, const struct lui_text *b)
{ return a->role==b->role && a->font==b->font && !memcmp(&a->box,&b->box,sizeof(a->box)) && !strcmp(a->text,b->text); }
static int same_item(const struct lui_item *a, const struct lui_item *b)
{
    return a->action==b->action && a->index==b->index && a->style==b->style && !memcmp(&a->box,&b->box,sizeof(a->box)) &&
        ((!a->label && !b->label) || (a->label && b->label && !strcmp(a->label,b->label)));
}
void lui_session_show(struct lui *u, const struct lui_session *s)
{
    if (!s->action) return;
    uint32_t mode=s->action==LUI_SE_LOGOFF ? LGN_MODE_ENDING : LGN_MODE_POWER;
    uint32_t flags=(s->action==LUI_SE_RESTART ? LGN_STATE_RESTART : 0)|(s->safe ? LGN_STATE_SAFE : 0);
    int fresh=u->se.action!=s->action || !u->state_valid || u->state.mode!=mode || u->state.flags!=flags;
    if (!fresh && !memcmp(&u->se,s,sizeof(*s))) return;
    int same_buttons=!fresh && u->se.buttons==s->buttons && !memcmp(u->se.button,s->button,sizeof(s->button));
    int focus=same_buttons ? u->focus : (int)s->focus;
    /* The previous layout, to repaint only what moved or changed. */
    static struct lui_text old_texts[LUI_LINES];
    static struct lui_item old_items[LUI_ITEMS];
    unsigned old_tn=u->text_count, old_in=u->item_count;
    int old_focus=u->focus, partial=!fresh && u->laid && u->dirty!=1;
    memcpy(old_texts,u->texts,sizeof(old_texts)); memcpy(old_items,u->items,sizeof(old_items));
    u->se=*s;
    u->state_valid=1; u->visible=1; u->busy=0; u->view=LUI_VIEW_LIST; u->status[0]=0;
    u->state.mode=mode; u->state.flags=flags;
    if (!partial) { u->focus=focus; u->laid=0; u->dirty=1; return; }
    layout(u);
    u->focus=u->item_count ? (focus<(int)u->item_count ? focus : 0) : 0;
    for (unsigned i=0;i<u->text_count;i++) {
        unsigned k=0; while (k<old_tn && !same_text(&u->texts[i],&old_texts[k])) k++;
        if (k==old_tn) invalidate(u,u->texts[i].box);
    }
    for (unsigned k=0;k<old_tn;k++) {
        unsigned i=0; while (i<u->text_count && !same_text(&u->texts[i],&old_texts[k])) i++;
        if (i==u->text_count) invalidate(u,old_texts[k].box);
    }
    for (unsigned i=0;i<u->item_count;i++)
        if (i>=old_in || !same_item(&u->items[i],&old_items[i]) || ((int)i==u->focus)!=((int)i==old_focus)) invalidate(u,u->items[i].box);
    for (unsigned k=u->item_count;k<old_in;k++) invalidate(u,old_items[k].box);
    for (unsigned k=0;k<old_in && k<u->item_count;k++) if (!same_item(&u->items[k],&old_items[k])) invalidate(u,old_items[k].box);
}
int lui_session_input(struct lui *u, const struct ciuki_input_event *e)
{
    if (!u->se.action) return -1;
    if (!u->laid || u->dirty==1) layout(u);
    if (e->type==CIUKI_INPUT_MOTION) {   /* only the controls whose hover state changed */
        u->mouse_x=e->value; u->mouse_y=e->value2;
        uint32_t changed=lui_hot(u)^u->hot;
        for (unsigned i=0;i<30 && changed;i++) if ((changed&(1u<<i)) && i<u->item_count) invalidate(u,u->items[i].box);
        return -1;
    }
    if (e->type==CIUKI_INPUT_BUTTON && e->code==CIUKI_BUTTON_LEFT && e->value) {
        for (unsigned i=0;i<u->item_count;i++)
            if (u->items[i].action==LUI_SE_BUTTON && du_contains(u->items[i].box,u->mouse_x,u->mouse_y)) {
                int old=u->focus; u->focus=(int)i; refocus(u,old);
                return u->se.button[u->items[i].index].id;
            }
        return -1;
    }
    if (e->type!=CIUKI_INPUT_KEY) return -1;
    unsigned code=(unsigned)e->code;
    if (code==DU_KEY_LSHIFT || code==DU_KEY_RSHIFT) { if (e->value) u->modifiers|=DU_SHIFT; else u->modifiers&=~DU_SHIFT; return -1; }
    if (!e->value) return -1;
    const struct lui_item *it=focused(u);
    int old=u->focus;
    switch (code) {
    case DU_KEY_TAB: case DU_KEY_LEFT: case DU_KEY_RIGHT:
        if (u->item_count) {
            int back=code==DU_KEY_LEFT || (code==DU_KEY_TAB && (u->modifiers&DU_SHIFT));
            u->focus=back ? (u->focus+(int)u->item_count-1)%(int)u->item_count : (u->focus+1)%(int)u->item_count;
            refocus(u,old);
        }
        return -1;
    case DU_KEY_ENTER: case 0x11c: case DU_KEY_SPACE:
        return it && it->action==LUI_SE_BUTTON ? u->se.button[it->index].id : -1;
    case DU_KEY_ESC:
        return u->se.cancel;
    default:
        for (unsigned i=0;i<u->se.buttons && i<LUI_SE_BUTTONS;i++)
            if (u->se.button[i].key && u->se.button[i].key==code) return u->se.button[i].id;
        return -1;
    }
}
