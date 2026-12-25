/* SPDX-License-Identifier: MIT
 * fx-notify: the shell side of the notification service (design N1,
 * docs/design/notifications.md). Private to shell.c, included before
 * shell_tray.h. notify_center.h holds the state machine; this file draws
 * the N1 panels, stacks them under the top bar, routes the pointer and
 * keys, delivers the events (native DESK_NOTIFY_EVENT, Win32 NIN_*,
 * the shell's own default actions), keeps the session history panel and
 * mirrors the newest notification into d->sh.notification for the rest
 * of the desktop. Everything repaints through the damage list: a panel
 * that moves, appears or changes damages only its own box. */
#include "notify_center.h"
#include "desk_tr.h"   /* fx-l10n */
static int program_tray_find(const struct desktop *, uint32_t, uint32_t);
static void program_tray_event(struct desktop *, unsigned, uint32_t);
static void lowres_notice(struct desktop *);

/* ---- N1 metrics (build/lead-scratch/notify-mockup/make.py) ---- */
#define NV_WIDTH 300
#define NV_RIGHT 8          /* from the right edge of the screen */
#define NV_TOP 6            /* below the top bar */
#define NV_GAP 8            /* between stacked panels */
#define NV_BAND 30          /* blue left band */
#define NV_ICON_X 14        /* the 32 px icon straddles the band edge */
#define NV_ICON_Y 8
#define NV_TEXT_X 50
#define NV_TEXT_W(w) ((w)-NV_TEXT_X-12)   /* body column: wrap and paint share it (mockup: w - 48 - 14) */
#define NV_TITLE_BASE 20    /* Bold 13 px whose top is at y=8 */
#define NV_BODY_BASE 39     /* Regular 12 px whose top is at y=28 */
#define NV_PITCH 15
#define NV_LINES 6
#define NV_MIN_H 62
#define NV_CLOSE_INSET 9    /* 7x7 cross: x = w-16, y = 9 */
#define NV_BUTTON_H 20
#define NV_BUTTON_PAD 10
#define NV_SHADOW_OFF 3
#define NV_SHADOW_ALPHA 90  /* 35 % black */
#define NV_OUTER_L 4        /* shadow reach around the panel */
#define NV_OUTER_R 10
#define NV_FONT_TITLE DESK_FONT_TITLE
#define NV_FONT_BODY DESK_FONT_UI
#define NV_FONT_BUTTON DESK_FONT_UI
#define NV_CREAM 0xfffbd6u
#define NV_BORDER 0x5a606eu
#define NV_INK 0x1a1a1au
#define NV_BODY_INK 0x282828u
#define NV_BAND_TOP 0x6292d6u
#define NV_BAND_BOTTOM 0x204c92u
#define NV_SEPARATOR 0x466eaau
#define NV_CROSS 0x606060u
#define NV_CROSS_HOT 0x202020u
#define NV_FACE 0xf4f4f0u
#define NV_FACE_HOT 0xffffffu
#define NV_FACE_DOWN 0xe0e0d8u
#define NV_FACE_EDGE 0x80848cu
/* Pointer parts of a panel. */
enum { NV_NONE, NV_BODY, NV_CLOSE, NV_BUTTON0, NV_BUTTON1 };
/* History panel. */
#define NV_HIST_W 320
#define NV_HIST_HEAD 30
#define NV_HIST_ROW 52
#define NV_HIST_ACTIONS 24
#define NV_HIST_ROWS 6

struct nv_layout {
    int w, h, lines, more;
    uint16_t start[NV_LINES], length[NV_LINES];
    int buttons;
    struct desk_box button[NC_ACTIONS];   /* relative to the panel */
};

static int nv_high_contrast(const struct desktop *d) { return (d->sh.cfg.access.contrast & ACC_ON) != 0; }
static int nv_motion(void) { return !desk_appearance_active || (desk_appearance.effects & AP_MENU_ANIMATION); }
static int nv_width(const struct desktop *d)
{ int w=(int)d->width-16; return w>NV_WIDTH ? NV_WIDTH : w<120 ? 120 : w; }
static struct du_rect notification_area(const struct desktop *d)
{ return (struct du_rect){0,DESK_TOPBAR,(int)d->width,(int)d->height-DESK_BARS}; }
static int nv_measure(int font, const char *s, size_t n)
{
    char buffer[NC_BODY_MAX];
    if (n>=sizeof(buffer)) n=sizeof(buffer)-1;
    memcpy(buffer,s,n); buffer[n]=0;
    return desk_text_measure(font,buffer);
}
/* One line of the greedy word wrap from at: the longest run of whole words
 * that fits width (a word wider than the column alone is cut by characters).
 * *stop ends the line's text, *next starts the following line. */
static void nv_wrap_line(const char *text, size_t at, size_t n, int width, size_t *stop, size_t *next)
{
    size_t end=at, fit=at;
    for (;;) {
        size_t word=end;
        while (word<n && text[word]==' ') word++;
        size_t after=word;
        while (after<n && text[after]!=' ' && text[after]!='\n') after++;
        if (after==word) break;                                   /* end of text or a line break */
        if (nv_measure(NV_FONT_BODY,text+at,after-at)>width) {
            if (fit==at) {                                        /* one word wider than the column */
                size_t cut=word;
                while (cut<after) {
                    size_t step=du_emoji_cluster(text+cut,after-cut);
                    if(!step) step=1;
                    if (cut>word && nv_measure(NV_FONT_BODY,text+at,cut+step-at)>width) break;
                    cut+=step;
                }
                fit=cut;
            }
            break;
        }
        fit=end=after;
    }
    size_t e=fit;
    while (e>at && text[e-1]==' ') e--;
    *stop=e;
    size_t k=fit>at ? fit : at;
    while (k<n && text[k]==' ') k++;
    if (k<n && text[k]=='\n') k++;
    else if (k==at && k<n) k++;                                    /* never stall */
    *next=k;
}
/* Greedy word wrap of the body to the text column, explicit line breaks
 * kept; at most NV_LINES lines. When the text goes on after the last line,
 * that line is wrapped again to leave room for the ellipsis, so it still
 * ends on a whole word (the ellipsis only ever ends the last line). */
static void nv_wrap(const char *text, int width, struct nv_layout *L)
{
    size_t at=0, n=strlen(text);
    L->lines=0; L->more=0;
    while (at<n && L->lines<NV_LINES) {
        size_t stop, next;
        nv_wrap_line(text,at,n,width,&stop,&next);
        if (L->lines==NV_LINES-1 && next<n) {
            nv_wrap_line(text,at,n,width-desk_text_advance(NV_FONT_BODY,0x2026),&stop,&next);
            L->more=1;
        }
        L->start[L->lines]=(uint16_t)at; L->length[L->lines]=(uint16_t)(stop-at); L->lines++;
        at=next;
    }
    if (at<n) L->more=1;
}
static int nv_button_width(const char *label) { return desk_text_measure(NV_FONT_BUTTON,label)+2*NV_BUTTON_PAD; }
/* Layouts are cached by content: the stack is laid out on every tick while
 * panels show, and word wrapping measures text (Pentium III budget). */
static uint32_t nv_layout_key(const struct nc_note *n, int w)
{
    uint32_t h=2166136261u^(uint32_t)w^(n->s.action_count<<20);
    for (const unsigned char *p=(const unsigned char *)n->s.body;*p;p++) h=(h^*p)*16777619u;
    for (unsigned k=0;k<n->s.action_count && k<NC_ACTIONS;k++)
        for (const unsigned char *p=(const unsigned char *)n->s.actions[k].label;*p;p++) h=(h^*p)*16777619u;
    return h ? h : 1;
}
static void nv_layout_compute(const struct desktop *d, const struct nc_note *n, struct nv_layout *L);
static void nv_layout(const struct desktop *d, const struct nc_note *n, struct nv_layout *L)
{
    static struct { uint32_t key; struct nv_layout layout; } cache[8];
    static unsigned next;
    uint32_t key=nv_layout_key(n,nv_width(d));
    for (unsigned k=0;k<8;k++) if (cache[k].key==key) { *L=cache[k].layout; return; }
    nv_layout_compute(d,n,L);
    cache[next].key=key; cache[next].layout=*L; next=(next+1)%8;
}
static void nv_layout_compute(const struct desktop *d, const struct nc_note *n, struct nv_layout *L)
{
    memset(L,0,sizeof(*L));
    L->w=nv_width(d);
    nv_wrap(n->s.body,NV_TEXT_W(L->w),L);
    L->buttons=n->s.action_count;
    int h=32+NV_PITCH*L->lines+(L->buttons ? 30 : 10);
    L->h=h<NV_MIN_H ? NV_MIN_H : h;
    int right=L->w-NV_BUTTON_PAD;
    for (int k=L->buttons-1;k>=0;k--) {
        int bw=nv_button_width(n->s.actions[k].label);
        L->button[k]=(struct desk_box){right-bw,L->h-26,bw+1,NV_BUTTON_H};
        right-=bw+1+6;
    }
}
static struct desk_box nv_close_box(const struct nv_layout *L)
{ return (struct desk_box){L->w-21,4,18,18}; }
static uint64_t nv_now(const struct desktop *d) { return d->now_ns; }
/* Horizontal offset of a panel sliding in (or out) from the right edge. */
static int nv_offset(const struct desktop *d, const struct nc_note *n, int travel)
{
    if (!nv_motion()) return n->closing ? travel : 0;
    uint64_t now=nv_now(d);
    if (n->closing) {
        uint64_t t=now>n->closing ? now-n->closing : 0;
        if (t>=NC_EXIT_NS) return travel;
        uint64_t q=t*256/NC_EXIT_NS;
        return (int)((uint64_t)travel*q*q/65536);
    }
    if (!n->shown || now<n->shown) return travel;
    uint64_t t=now-n->shown;
    if (t>=NC_ENTER_NS) return 0;
    uint64_t r=256-t*256/NC_ENTER_NS;
    return (int)((uint64_t)travel*r*r/65536);
}
/* The panel box of visible[k] at its current animation offset. */
static struct desk_box nv_box(const struct desktop *d, unsigned k, struct nv_layout *out)
{
    const struct nc_center *c=&d->sh.notify;
    int y=DESK_TOPBAR+NV_TOP;
    struct nv_layout L;
    for (unsigned j=0;j<c->visible_count;j++) {
        nv_layout(d,&c->visible[j],&L);
        if (j==k) {
            int x=(int)d->width-NV_RIGHT-L.w;
            x+=nv_offset(d,&c->visible[j],(int)d->width-x);
            if (out) *out=L;
            return (struct desk_box){x,y,L.w,L.h};
        }
        y+=L.h+NV_GAP;
    }
    if (out) memset(out,0,sizeof(*out));
    return (struct desk_box){0};
}
static struct desk_box nv_outer(struct desk_box b)
{ return b.w ? (struct desk_box){b.x-NV_OUTER_L,b.y-NV_OUTER_L,b.w+NV_OUTER_L+NV_OUTER_R,b.h+NV_OUTER_L+NV_OUTER_R} : b; }
static void nv_damage_note(struct desktop *d, unsigned k)
{ damage(d,nv_outer(nv_box(d,k,NULL))); }
/* The whole stack column, every entry or exit position included. */
static struct desk_box nv_stack_bounds(const struct desktop *d)
{
    const struct nc_center *c=&d->sh.notify;
    if (!c->visible_count) return (struct desk_box){0};
    int y=DESK_TOPBAR+NV_TOP, x=(int)d->width;
    struct nv_layout L;
    for (unsigned j=0;j<c->visible_count;j++) {
        nv_layout(d,&c->visible[j],&L);
        int left=(int)d->width-NV_RIGHT-L.w;
        if (left<x) x=left;
        y+=L.h+NV_GAP;
    }
    struct desk_box b={x-NV_OUTER_L,DESK_TOPBAR+NV_TOP-NV_OUTER_L,0,0};
    b.w=(int)d->width-b.x; b.h=y-NV_GAP+NV_OUTER_R-b.y;
    return b;
}
static void nv_damage_stack(struct desktop *d) { damage(d,nv_stack_bounds(d)); }

/* ---- history panel geometry ---- */
static unsigned nv_history_rows(const struct desktop *d)
{
    unsigned room=(unsigned)(((int)d->height-DESK_BARS-16-NV_HIST_HEAD-8)/(NV_HIST_ROW+NV_HIST_ACTIONS));
    unsigned rows=d->sh.notify.history_count;
    if (rows>NV_HIST_ROWS) rows=NV_HIST_ROWS;
    if (room<1) room=1;
    return rows<room ? rows : room;
}
static int nv_history_row_h(const struct nc_history *h)
{ return NV_HIST_ROW+(h->live && h->note.s.action_count ? NV_HIST_ACTIONS : 0); }
static struct desk_box nv_history_box(const struct desktop *d)
{
    const struct nc_center *c=&d->sh.notify;
    int h=NV_HIST_HEAD+8;
    unsigned rows=nv_history_rows(d);
    for (unsigned k=0;k<rows;k++) {
        unsigned at=k+d->sh.notify_history_top;
        if (at<c->history_count) h+=nv_history_row_h(&c->history[at]);
    }
    if (!rows) h+=28;
    int w=NV_HIST_W; if (w>(int)d->width-8) w=(int)d->width-8;
    return tray_popup(d,notification_icon_box(d),w,h);
}
static struct desk_box nv_history_clear_box(struct desk_box b)
{ int w=nv_button_width(DESK_TR(N_("Clear all"))); return (struct desk_box){b.x+b.w-w-8,b.y+5,w,NV_BUTTON_H}; }

/* ---- mirror for the rest of the desktop ---- */
static void nv_mirror(struct desktop *d)
{
    struct sh_notification *m=&d->sh.notification;
    const struct nc_center *c=&d->sh.notify;
    for (unsigned k=0;k<c->visible_count;k++) {
        const struct nc_note *n=&c->visible[k];
        if (n->closing) continue;
        m->active=1; m->icon=n->s.dlg_icon; m->action=n->s.kind;
        m->balloon=n->s.source==NC_SRC_WIN32 || n->s.dlg_icon==DU_DLG_ICON_WARNING || n->s.dlg_icon==DU_DLG_ICON_ERROR;
        snprintf(m->title,sizeof(m->title),"%s",n->s.summary);
        snprintf(m->text,sizeof(m->text),"%s",n->s.body);
        m->started=n->shown; m->expires=n->remaining ? n->counted+n->remaining : UINT64_MAX;
        m->slide=nv_offset(d,n,NV_RIGHT+nv_width(d));
        m->id=n->id;
        return;
    }
    m->active=0; m->slide=0; m->id=0;
}
/* The tray icon (lit, unread badge) repaints when its state changes. */
static void nv_tray_state(struct desktop *d)
{
    const struct nc_center *c=&d->sh.notify;
    unsigned state=(c->visible_count || c->unread || d->sh.notify_history_open ? 1u : 0u) | (c->unread>9 ? 10u : c->unread)<<1;
    if (state!=d->sh.notify_tray_shown) { d->sh.notify_tray_shown=state; damage(d,notification_icon_box(d)); }
}

/* ---- events ---- */
static int nv_client(const struct desktop *d, uint32_t window)
{
    if (!window) return -1;
    for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].window && d->clients[i].window_id==window) return i;
    return -1;
}
static void nv_native_event(struct desktop *d, const struct nc_event *e, const char *key)
{
    int i=nv_client(d,e->owner);
    if (i<0) return;   /* v2 or v3: desk_queue frames it for the client */
    struct ciuki_message m;
    size_t n=key ? strlen(key) : 0;
    if (n>=NC_KEY_MAX) n=NC_KEY_MAX-1;
    desk_message(&m,DESK_NOTIFY_EVENT,(unsigned)(20+n));
    desk_put32(m.data+4,e->token); desk_put32(m.data+8,e->kind==NC_EV_ACTION ? DESK_NOTIFY_ACTION_INVOKED : DESK_NOTIFY_CLOSED);
    desk_put32(m.data+12,e->kind==NC_EV_ACTION ? e->action : e->reason); desk_put32(m.data+16,(uint32_t)n);
    if (n) memcpy(m.data+20,key,n);
    desk_queue(d,i,&m);
}
static const struct nc_note *nv_lookup(struct desktop *d, uint32_t id)
{
    struct nc_center *c=&d->sh.notify;
    const struct nc_note *n=nc_find(c,id);
    if (n) return n;
    const struct nc_history *h=nc_history_find(c,id);
    return h ? &h->note : NULL;
}
/* Deliver what the service queued: NIN_* to Win32 owners, NOTIFY_EVENT to
 * native owners, the "notify-closed" record for every closure. Shell
 * actions run where the user clicked (shell_notify_perform). */
static void nv_dispatch(struct desktop *d)
{
    struct nc_center *c=&d->sh.notify;
    struct nc_event e;
    while (nc_next_event(c,&e)) {
        const struct nc_note *n=nv_lookup(d,e.id);
        if (e.kind==NC_EV_SHOWN) {
            if (n) {
                int attention=n->s.dlg_icon==DU_DLG_ICON_WARNING || n->s.dlg_icon==DU_DLG_ICON_ERROR || n->s.urgency==NC_CRITICAL;
                if (attention && !c->cfg.silent && !(n->s.flags&NC_F_NOSOUND) && n->s.kind!=SH_NOTIFY_LOWRES)
                    desk_sound(d,du_message_sound(n->s.dlg_icon ? n->s.dlg_icon : DU_DLG_ICON_WARNING));
            }
            if (e.source==NC_SRC_WIN32) {
                int slot=program_tray_find(d,e.owner,e.token);
                if (slot>=0) program_tray_event(d,(unsigned)slot,0x402);   /* NIN_BALLOONSHOW */
            }
            continue;
        }
        if (e.kind==NC_EV_CLOSED) {
            if (n) shell_notice_record("notify-closed",n->s.dlg_icon,n->s.summary,n->s.body);
            else shell_notice_record("notify-closed",0,"","");
        }
        if (e.source==NC_SRC_NATIVE) {
            nv_native_event(d,&e,e.kind==NC_EV_ACTION ? (e.action==NC_ACTION_DEFAULT ? "default" :
                n && e.action<n->s.action_count ? n->s.actions[e.action].key : "") : NULL);
        } else if (e.source==NC_SRC_WIN32) {
            int slot=program_tray_find(d,e.owner,e.token);
            if (e.kind==NC_EV_ACTION) {
                if (slot>=0) program_tray_event(d,(unsigned)slot,0x405);   /* NIN_BALLOONUSERCLICK */
                d->sh.notify_clicked=e.id;
            } else {
                /* After USERCLICK the balloon is gone; no second message. */
                if (slot>=0 && d->sh.notify_clicked!=e.id)
                    program_tray_event(d,(unsigned)slot,e.reason==NC_EXPIRED ? 0x404u : 0x403u);  /* TIMEOUT / HIDE */
                if (d->sh.notify_clicked==e.id) d->sh.notify_clicked=0;
                if (d->sh.balloon_window==e.owner && d->sh.balloon_id==e.token) d->sh.balloon_window=0;
            }
        }
    }
}
static int nv_fullscreen(const struct desktop *d)
{ return d->sh.lowres.memory.fullscreen || d->v3_lease_state; }
/* upd13c (owner 2026-12-02 12:55: "le notifiche telegram o altro rimangono sempre, non spariscono dopo un po', e questa
 * cosa è fastidiosa"): a notification's time runs whether or not the desktop saw input. The balloon rule that stopped it
 * after 30 s without input (Shell_NotifyIcon NIF_INFO: "the system does not count this time toward the timeout")
 * kept panels up while the owner read without touching the mouse and during every full-screen game, whose input never
 * reaches the desktop. The pointer over a panel still holds it (nc_paused); critical ones still stay until closed. */
static int nv_idle(const struct desktop *d) { (void)d; return 0; }
/* A panel that moved since it was last damaged repaints its old and new
 * boxes (entry and exit animations, stack shifts); nothing else is touched.
 * Called after every change of the stack. */
static void nv_track(struct desktop *d)
{
    const struct nc_center *c=&d->sh.notify;
    uint32_t ids[NC_VISIBLE]={0}; struct desk_box boxes[NC_VISIBLE]={{0}};
    for (unsigned k=0;k<c->visible_count && k<NC_VISIBLE;k++) {
        ids[k]=c->visible[k].id; boxes[k]=nv_outer(nv_box(d,k,NULL));
        int seen=0;
        for (unsigned j=0;j<NC_VISIBLE;j++) if (d->sh.notify_drawn_id[j]==ids[k]) {
            seen=1;
            if (memcmp(&d->sh.notify_drawn[j],&boxes[k],sizeof(boxes[k]))) { damage(d,d->sh.notify_drawn[j]); damage(d,boxes[k]); }
        }
        if (!seen) damage(d,boxes[k]);
    }
    for (unsigned j=0;j<NC_VISIBLE;j++) {
        int alive=0;
        for (unsigned k=0;k<NC_VISIBLE;k++) alive|=ids[k] && ids[k]==d->sh.notify_drawn_id[j];
        if (d->sh.notify_drawn_id[j] && !alive) damage(d,d->sh.notify_drawn[j]);
    }
    memcpy(d->sh.notify_drawn_id,ids,sizeof(ids)); memcpy(d->sh.notify_drawn,boxes,sizeof(boxes));
}
/* One step of the service: animations, timeouts, the queue. */
static void nv_step(struct desktop *d)
{
    struct nc_center *c=&d->sh.notify;
    unsigned before=c->visible_count, unread=c->unread;
    struct desk_box was=nv_stack_bounds(d);
    int changed=nc_tick(c,d->now_ns,nv_idle(d),nv_fullscreen(d));
    if (changed || before!=c->visible_count) { damage(d,was); nv_damage_stack(d); }
    nv_track(d);
    nv_dispatch(d);
    nv_mirror(d); nv_tray_state(d);
    /* The tray icon is lit while panels show or unread ones wait. */
    if (unread!=c->unread || !before!=!c->visible_count) damage(d,notification_icon_box(d));
}

/* ---- posting ---- */
static const char *nv_kind_app(int kind)
{
    switch (kind) {
    case SH_NOTIFY_MEDIA: return N_("AutoPlay");
    case SH_NOTIFY_NETWORK: return N_("Network");
    case SH_NOTIFY_VOLUME: return N_("Volume Control");
    case SH_NOTIFY_LOWRES: return N_("Resource Monitor");
    case SH_NOTIFY_UPDATE: return N_("CiukiOS Update");
    case SH_NOTIFY_DEVICE: return N_("Device Manager");
    case SH_NOTIFY_POWER: return N_("Power");
    case SH_NOTIFY_PRINT: return N_("Printers");
    case SH_NOTIFY_SCANDISK: return N_("ScanDisk");
    default: return "CiukiOS";
    }
}
static const char *nv_kind_icon(int kind)
{
    switch (kind) {
    case SH_NOTIFY_MEDIA: return "drive-removable-media";
    case SH_NOTIFY_NETWORK: return "network-wired";
    case SH_NOTIFY_VOLUME: return "audio-volume-high";
    case SH_NOTIFY_UPDATE: return "software-update-available";
    case SH_NOTIFY_DEVICE: return "computer";
    case SH_NOTIFY_POWER: return "battery";
    case SH_NOTIFY_PRINT: return "printer";
    case SH_NOTIFY_SCANDISK: return "drive-harddisk";
    default: return "";
    }
}
/* freedesktop categories a sender may give instead of an icon. */
static const char *nv_category_icon(const char *category)
{
    static const struct { const char *category, *icon; } table[] = {
        {"device", "drive-removable-media"}, {"device.added", "drive-removable-media"}, {"device.removed", "drive-removable-media"},
        {"device.error", "dialog-warning"}, {"email", "mail-message-new"}, {"email.arrived", "mail-message-new"},
        {"im", "internet-group-chat"}, {"im.received", "internet-group-chat"}, {"network", "network-wired"},
        {"network.connected", "network-wired"}, {"network.disconnected", "network-offline"}, {"network.error", "network-error"},
        {"transfer", "document-save"}, {"transfer.complete", "document-save"}, {"transfer.error", "dialog-error"},
        {"presence", "system-users"},
    };
    for (unsigned k=0;k<sizeof(table)/sizeof(table[0]);k++) if (!strcmp(category,table[k].category)) return table[k].icon;
    return "";
}
/* The icon a panel shows: the sender's, else its category's, else the
 * kind's, else the urgency's dialog icon (dialog-information/-error). */
static const char *nv_icon_name(const struct nc_note *n)
{
    if (n->s.icon[0] && desk_shell_icon(n->s.icon,32)) return n->s.icon;
    int dlg=n->s.dlg_icon;
    /* fx-deskurgent: a shell kind that has its own icon (volume, network, power...) uses it before the
     * freedesktop category: "device" is the removable-media icon and had replaced the speaker. */
    if (n->s.source==NC_SRC_SHELL && nv_kind_icon(n->s.kind)[0] && dlg!=DU_DLG_ICON_WARNING && dlg!=DU_DLG_ICON_ERROR && dlg!=DU_DLG_ICON_QUESTION)
        return nv_kind_icon(n->s.kind);
    if (n->s.category[0] && nv_category_icon(n->s.category)[0]) return nv_category_icon(n->s.category);
    if (dlg==DU_DLG_ICON_WARNING || dlg==DU_DLG_ICON_ERROR || dlg==DU_DLG_ICON_QUESTION) return du_message_icon_name(dlg);
    if (n->s.source==NC_SRC_SHELL && nv_kind_icon(n->s.kind)[0]) return nv_kind_icon(n->s.kind);
    if (dlg==DU_DLG_ICON_INFO) return "dialog-information";
    return n->s.urgency==NC_CRITICAL ? "dialog-error" : n->s.urgency==NC_LOW ? "dialog-information" : "dialog-information";
}
uint32_t desk_shell_notify_post(struct desktop *d, const struct nc_spec *spec)
{
    if (!d->shell) return 0;
    struct nc_center *c=&d->sh.notify;
    int updated=0;
    nv_step(d);   /* time up to now first: an overdue panel expires before it can absorb this one */
    struct desk_box was=nv_stack_bounds(d);
    unsigned history=c->history_count;
    c->wall=wall_seconds(d);
    uint32_t id=nc_post(c,spec,d->now_ns,nv_fullscreen(d),&updated);
    if (!id) return 0;
    if (!updated) shell_notice_record("notify",spec->dlg_icon,spec->summary,spec->body);
    tooltip_hide(d);
    nc_tick(c,d->now_ns,nv_idle(d),nv_fullscreen(d));
    damage(d,was); nv_damage_stack(d);
    if (history!=c->history_count || !c->visible_count) damage(d,notification_icon_box(d));
    if (d->sh.notify_history_open) damage(d,outer(nv_history_box(d)));
    nv_dispatch(d);
    nv_mirror(d); nv_tray_state(d);
    nv_track(d);
    return id;
}
/* The legacy entry point of the 38 shell call sites: same texts, now on
 * the service, with the default action and buttons of their kind. */
void desk_shell_notify(struct desktop *d,const char *title,const char *text,int icon,int action)
{
    struct nc_spec s;
    memset(&s,0,sizeof(s));
    s.source=NC_SRC_SHELL; s.urgency=NC_NORMAL; s.timeout_ms=-1; s.kind=action; s.dlg_icon=(int8_t)icon;
    nc_copy(s.app,sizeof(s.app),nv_kind_app(action));
    nc_copy(s.summary,sizeof(s.summary),title);
    nc_copy(s.body,sizeof(s.body),text);
    switch (action) {
    case SH_NOTIFY_VOLUME:
        /* Key repeats update one notification in place (the volume level). */
        s.token=s.replaces=NC_TAG_VOLUME; s.flags|=NC_F_TRANSIENT; nc_copy(s.category,sizeof(s.category),"device");
        /* fx-deskurgent: the speaker at the current level, never the "device" category's removable-media icon */
        nc_copy(s.icon,sizeof(s.icon),desk_volume_icon_name(d->sh.volume,d->sh.muted)); break;
    case SH_NOTIFY_NETWORK:
        s.token=s.replaces=NC_TAG_NETWORK; nc_copy(s.category,sizeof(s.category),"network");
        s.action_count=1; nc_copy(s.actions[0].key,NC_KEY_MAX,"settings"); nc_copy(s.actions[0].label,NC_LABEL_MAX,DESK_TR(N_("Network Settings")));
        if (strstr(text,"disconnected") || strstr(text,"removed") || !strcmp(text,DESK_TR(N_("The network cable is disconnected."))) ||
            !strcmp(text,DESK_TR(N_("Network adapter removed.")))) nc_copy(s.icon,sizeof(s.icon),"network-offline");   /* fx-l10n: either language */
        break;
    case SH_NOTIFY_MEDIA: nc_copy(s.category,sizeof(s.category),"device"); break;
    case SH_NOTIFY_LOWRES:
        s.action_count=1; nc_copy(s.actions[0].key,NC_KEY_MAX,"details"); nc_copy(s.actions[0].label,NC_LABEL_MAX,DESK_TR(N_("Details")));
        break;
    default: break;
    }
    desk_shell_notify_post(d,&s);
}
void desk_shell_notify_error(struct desktop *d,const char *title,int error)
{
    if (error<0) error=-error;
    char text[320]; snprintf(text,sizeof(text),"%s (%d)",ciuki_strerror(error),error);
    desk_shell_notify(d,title,text,DU_DLG_ICON_ERROR,SH_NOTIFY_DETAILS);
}
/* fx-notify section 8: the system sources with their own actions. */
void desk_shell_notify_system(struct desktop *d, int kind, int urgency, const char *title, const char *text,
                              const char *action_key, const char *action_label)
{
    struct nc_spec s;
    memset(&s,0,sizeof(s));
    s.source=NC_SRC_SHELL; s.urgency=(uint8_t)urgency; s.timeout_ms=-1; s.kind=kind; s.flags=NC_F_SYSTEM;
    s.dlg_icon=(int8_t)(urgency==NC_CRITICAL ? DU_DLG_ICON_ERROR : DU_DLG_ICON_INFO);
    nc_copy(s.app,sizeof(s.app),nv_kind_app(kind));
    nc_copy(s.summary,sizeof(s.summary),title);
    nc_copy(s.body,sizeof(s.body),text);
    if (action_key && action_label) {
        s.action_count=1; nc_copy(s.actions[0].key,NC_KEY_MAX,action_key); nc_copy(s.actions[0].label,NC_LABEL_MAX,action_label);
    }
    if (kind==SH_NOTIFY_UPDATE) { s.token=s.replaces=NC_TAG_UPDATE; if (urgency!=NC_CRITICAL) s.dlg_icon=DU_DLG_ICON_NONE; }
    if (kind==SH_NOTIFY_POWER) s.token=s.replaces=NC_TAG_POWER;
    if (kind==SH_NOTIFY_SCANDISK && action_key) {
        /* One panel per drive: the progress ("skip:", "start:") updates it
         * quietly, stays until its result (timeout 0) and is not kept; the result ("open:", the finished,
         * failed or skipped check) replaces it with the default timeout and
         * stays in the history (fx-areafix2 item 2: the result kept the
         * progress's timeout 0 and stayed on screen for minutes). */
        const char *colon=strchr(action_key,':');
        if (colon && colon[1]>='C' && colon[1]<='Z') {
            s.token=s.replaces=32u+(unsigned)(colon[1]-'A');
            if (strncmp(action_key,"open:",5)) { s.timeout_ms=0; s.flags|=NC_F_NOSOUND|NC_F_TRANSIENT; }
        }
    }
    desk_shell_notify_post(d,&s);
}

/* ---- sender identity and reserved system names (review fx-notify) ----
 * The desktop names a program sender itself: the image the desktop launched
 * (a native program's name, a Win32 program's module), never the name the
 * program sends, which is only a display label. The system's names, icons
 * and actions belong to the desktop and its SYSTEM services: a program that
 * uses them is shown under its own identity, and a program's "Restart now"
 * (or another system action label) is refused. */
static void nv_identity(const struct desktop *d, int i, char *out, size_t size)
{
    const struct desk_client *c=&d->clients[i];
    if (c->v3_peer && c->v3_peer<=DESK_CLIENTS) c=&d->clients[c->v3_peer-1];   /* a Win32 child window: its program */
    if (c->image[0]) snprintf(out,size,"%s",c->image);
    else if (c->application[0]) snprintf(out,size,"%s",c->application);
    else snprintf(out,size,"pid %u",(unsigned)c->pid); /* l10n-ignore */
}
/* fx-l10n: a reserved name is refused in English and in the session's
 * language (a program could otherwise copy the Italian system texts). */
static int nv_reserved(const char *text, const char *const *list)
{
    for (unsigned k=0;list[k];k++) if (!strcasecmp(text,list[k]) || !strcasecmp(text,DESK_TR(list[k]))) return 1;
    return 0;
}
static const char *const nv_reserved_names[]={"CiukiOS",N_("CiukiOS Update"),N_("CiukiOS was updated"),N_("CiukiOS Update rolled back"),
    N_("Power"),N_("Battery low"),N_("Battery critical"),N_("Critical Battery Alarm"),N_("Low Battery Alarm"),N_("Network"),N_("Network cable unplugged"),
    N_("Dial-Up Networking"),N_("Dial-up connected"),N_("Device Manager"),N_("Driver missing"),N_("Drivers missing"),N_("Device installed"),
    N_("Printers"),N_("Printing failed"),N_("Document printed"),N_("AutoPlay"),N_("Removable media"),N_("Volume Control"),N_("Resource Monitor"),
    N_("Display"),N_("Graphics"),N_("System"),"Windows",N_("Security"),N_("Administrator"),NULL};
static const char *const nv_reserved_icons[]={"ciuki","ciuki-computer","computer","software-update-available","system-software-update",
    "battery","battery-caution","network-wired","network-offline","network-error","network-transmit-receive","printer","printer-error",
    "drive-removable-media","video-display",NULL};
static const char *const nv_reserved_actions[]={N_("Restart now"),N_("Restart"),N_("Open Printer"),N_("Device Manager"),N_("Network Settings"),
    N_("Power Options"),N_("Details"),NULL};
/* Applies the rules to a program's notification; -EPERM refuses it. */
static int nv_sanitize(struct nc_spec *s, const char *identity)
{
    nc_copy(s->sender,sizeof(s->sender),identity);
    for (unsigned k=0;k<s->action_count && k<NC_ACTIONS;k++)
        if (nv_reserved(s->actions[k].label,nv_reserved_actions) || !strcasecmp(s->actions[k].key,"restart")) return -EPERM;
    if (!s->app[0] || nv_reserved(s->app,nv_reserved_names)) nc_copy(s->app,sizeof(s->app),identity);
    if (nv_reserved(s->summary,nv_reserved_names) || !strncasecmp(s->summary,"CiukiOS",7)) {
        char title[NC_SUMMARY_MAX];
        snprintf(title,sizeof(title),"%.24s: %.37s",identity,s->summary);
        nc_copy(s->summary,sizeof(s->summary),title);
    }
    if (nv_reserved(s->icon,nv_reserved_icons) || !strncmp(s->icon,"ciuki",5)) s->icon[0]=0;
    if (s->urgency==NC_CRITICAL) s->flags&=~NC_F_SYSTEM;
    return 0;
}
/* "Label (identity)" when the program's label differs from its identity. */
static void nv_sender_label(const struct nc_note *n, char *out, size_t size)
{
    /* fx-l10n: the shell's own sources keep an English identity (mutes) and show its translation. */
    const char *label=n->s.app[0] ? (n->s.source==NC_SRC_SHELL ? DESK_TR(n->s.app) : n->s.app) : "CiukiOS";
    if (n->s.source!=NC_SRC_SHELL && n->s.sender[0] && strcasecmp(label,n->s.sender)) snprintf(out,size,"%.24s (%.24s)",label,n->s.sender);
    else snprintf(out,size,"%s",label);
}
/* ---- the shell's own actions ---- */
/* fx-updatedist: the Automatic Updates agent's two actions (apps/update/agent.c). */
static int shell_update_key(const char *key) { return !strcmp(key,"update:install") || !strcmp(key,"update:download"); }
/* Its notification shows the tray icon: Install (ready) or Download (available). */
static void shell_update_tray(struct desktop *d, const char *key)
{
    int state=!strcmp(key,"update:install") ? 2 : !strcmp(key,"update:download") ? 1 : 0;
    if (!state || state==d->sh.update_tray) return;
    int width=desk_shell_tray_box(d).w;
    if (d->sh.tooltip==12) tooltip_hide(d);
    d->sh.update_tray=state;
    desk_shell_tray_damage(d,width);
}
/* The notification's action, a click on it or on the icon: CiukiOS Update on the update found; the icon goes. */
static void shell_update_open(struct desktop *d)
{
    if (d->sh.update_tray) {
        int width=desk_shell_tray_box(d).w;
        if (d->sh.tooltip==12) tooltip_hide(d);
        d->sh.update_tray=0;
        desk_shell_tray_damage(d,width);
    }
    if (program_index(d,"update")>=0) launch_named(d,"update","--page=install");
}
static void shell_notify_perform(struct desktop *d, const struct nc_note *n, unsigned action)
{
    int kind=n->s.kind;
    const char *key=action<n->s.action_count ? n->s.actions[action].key : "default";
    if (kind==SH_NOTIFY_SCANDISK) {
        const char *colon=n->s.action_count ? strchr(n->s.actions[0].key,':') : NULL;
        if (colon && colon[1]>='C' && colon[1]<='Z') {
            unsigned drive=(unsigned)(colon[1]-'A');
            if (!strncmp(key,"skip:",5)) {
#ifdef __i386__
                desk_storage_scan(d,drive,CIUKI_SCAN_SKIP);
#endif
            } else if (!strncmp(key,"start:",6)) {
#ifdef __i386__
                desk_storage_scan(d,drive,CIUKI_SCAN_START);
#endif
            }
            else if (program_index(d,"scandisk")>=0) {
                char path[16];snprintf(path,sizeof(path),"/mnt/%c",'a'+drive);
                launch_named(d,"scandisk",drive==2 ? "/" : path);
            }
        }
    } else if (kind==SH_NOTIFY_NETWORK) {
        if (program_index(d,"control")>=0) launch_named(d,"control","--panel=network");
        else { d->sh.network_open=1; damage(d,outer(network_popup(d))); }
    } else if (kind==SH_NOTIFY_VOLUME) { d->sh.volume_open=1; damage(d,outer(volume_popup(d))); }
    else if (kind==SH_NOTIFY_MEDIA && desk_media_tray_mask(&d->sh.media)) { d->sh.media_open=1; damage(d,outer(media_popup(d))); }
    else if (kind==SH_NOTIFY_LOWRES) {
        snprintf(d->sh.notification.title,sizeof(d->sh.notification.title),"%s",n->s.summary);
        snprintf(d->sh.notification.text,sizeof(d->sh.notification.text),"%s",n->s.body);
        lowres_notice(d);
    } else if (kind==SH_NOTIFY_UPDATE && !strcmp(key,"restart")) d->sh.want_power=1;   /* orderly restart, programs may veto */
    /* fx-updatedist: the Automatic Updates agent's Install and Download open CiukiOS Update on the update found. */
    else if (kind==SH_NOTIFY_UPDATE && (shell_update_key(key) || (!strcmp(key,"default") && n->s.action_count && shell_update_key(n->s.actions[0].key))))
        shell_update_open(d);
    else if (kind==SH_NOTIFY_DEVICE && program_index(d,"control")>=0) launch_named(d,"control","--panel=devices");
    else if (kind==SH_NOTIFY_POWER && program_index(d,"control")>=0) launch_named(d,"control","--panel=power");
    else if (kind==SH_NOTIFY_PRINT && !strncmp(key,"queue:",6) && program_index(d,"printers")>=0) {
        char argument[24]; unsigned index=(unsigned)strtoul(key+6,NULL,10);
        snprintf(argument,sizeof(argument),"--queue=%u",index);
        launch_named(d,"printers",argument);   /* the printer's queue */
    }
    else desk_shell_message_class(d,n->s.summary,n->s.body,n->s.dlg_icon);
}
/* Invoke an action (index or NC_ACTION_DEFAULT) of a visible or history
 * notification, as the user's click. */
static void nv_invoke(struct desktop *d, uint32_t id, unsigned action)
{
    struct nc_center *c=&d->sh.notify;
    const struct nc_note *found=nv_lookup(d,id);
    if (!found) return;
    struct nc_note copy=*found;
    struct desk_box was=nv_stack_bounds(d);
    if (nc_invoke(c,id,action,d->now_ns)) return;
    damage(d,was);
    if (d->sh.notify_history_open) damage(d,outer(nv_history_box(d)));
    nv_dispatch(d); nv_mirror(d); nv_tray_state(d); nv_track(d);
    damage(d,notification_icon_box(d));
    if (copy.s.source==NC_SRC_SHELL) shell_notify_perform(d,&copy,action);
}
static void nv_close(struct desktop *d, uint32_t id, unsigned reason)
{
    struct desk_box was=nv_stack_bounds(d);
    if (nc_close(&d->sh.notify,id,reason,d->now_ns)) return;
    damage(d,was);
    if (d->sh.notify_focus==id) d->sh.notify_focus=0;
    nv_dispatch(d); nv_mirror(d); nv_tray_state(d); nv_track(d);
}
/* Close the newest live notification that is not critical (Esc on the
 * desktop itself, with no program window focused). */
static int nv_close_top(struct desktop *d, unsigned reason)
{
    struct nc_center *c=&d->sh.notify;
    uint32_t id=0;
    for (unsigned k=0;k<c->visible_count && !id;k++)
        if (!c->visible[k].closing && c->visible[k].s.urgency!=NC_CRITICAL) id=c->visible[k].id;
    if (!id) return 0;
    nv_close(d,id,reason);
    return 1;
}
/* Win32 icon deleted or szInfo emptied: CloseNotification by call. */
static void nv_close_owner(struct desktop *d, unsigned source, uint32_t owner, uint32_t token, int all)
{
    struct nc_center *c=&d->sh.notify;
    for (;;) {
        uint32_t id=0;
        for (unsigned k=0;k<c->visible_count && !id;k++) {
            const struct nc_note *n=&c->visible[k];
            if (!n->closing && n->s.source==source && n->s.owner==owner && (all || n->s.token==token)) id=n->id;
        }
        for (unsigned k=0;k<c->queue_count && !id;k++) {
            const struct nc_note *n=&c->queue[k];
            if (n->s.source==source && n->s.owner==owner && (all || n->s.token==token)) id=n->id;
        }
        if (!id) return;
        nv_close(d,id,NC_CLOSED_BY_CALL);
    }
}

/* ---- painting ---- */
static void nv_blend(struct desk_paint *p, int x, int y, unsigned alpha)
{
    if (!alpha || x<p->cx || y<p->cy || x>=p->cx+p->cw || y>=p->cy+p->ch) return;
    uint32_t *px=&p->pixels[(size_t)y*(size_t)p->width+(size_t)x];
    *px=desk_mix(0x000000u,*px,alpha);
}
/* Gaussian edge (sigma 2) sampled at half pixels, /256: PIL's blurred
 * rectangle of the mockup, made separable. */
static const uint16_t nv_edge[14]={0,1,3,10,27,58,103,153,198,229,246,253,255,256};
static unsigned nv_cover(int d)
{ return d< -7 ? 0 : d>6 ? 256 : nv_edge[d+7]; }
static void nv_shadow(struct desk_paint *p, struct desk_box b)
{
    int x0=b.x+NV_SHADOW_OFF, y0=b.y+NV_SHADOW_OFF, x1=b.x+b.w-1+NV_SHADOW_OFF, y1=b.y+b.h-1+NV_SHADOW_OFF;
    for (int y=b.y-NV_OUTER_L;y<b.y+b.h+NV_OUTER_R;y++) {
        unsigned cy=nv_cover(y-y0)-nv_cover(y-y1-1);
        if (!cy) continue;
        for (int x=b.x-NV_OUTER_L;x<b.x+b.w+NV_OUTER_R;x++) {
            if (x>=b.x && x<b.x+b.w && y>=b.y && y<b.y+b.h) { x=b.x+b.w-1; continue; }   /* the panel covers it */
            unsigned cx=nv_cover(x-x0)-nv_cover(x-x1-1);
            nv_blend(p,x,y,(unsigned)(NV_SHADOW_ALPHA*cx*cy/65536u));
        }
    }
}
static uint32_t nv_lerp(uint32_t a, uint32_t b, int t, int span)
{
    uint32_t out=0;
    for (int s=16;s>=0;s-=8) {
        int ca=(int)((a>>s)&255u), cb=(int)((b>>s)&255u);
        int v=span>0 ? (ca*(span-t)+cb*t+span/2)/span : ca;
        out|=(uint32_t)v<<s;
    }
    return out;
}
static void nv_text_line(struct desk_paint *p, int font, int x, int base, const char *s, size_t n, int width, int ellipsis, uint32_t colour)
{
    char buffer[NC_BODY_MAX+4];
    if (n>NC_BODY_MAX) n=NC_BODY_MAX;
    memcpy(buffer,s,n); buffer[n]=0;
    /* Wrapped lines are whole words already measured against this width;
     * only the last line of a longer text carries the ellipsis. */
    struct desk_paint clipped=*p;
    int cx=x>p->cx ? x : p->cx, right=x+width<p->cx+p->cw ? x+width : p->cx+p->cw;
    clipped.cx=cx; clipped.cw=right-cx;
    if (clipped.cw<=0) return;
    int used=desk_paint_text(&clipped,font,x,base,buffer,colour);
    if (ellipsis) desk_paint_text(&clipped,font,x+used,base,"\xe2\x80\xa6",colour);
}
static void nv_title_line(struct desk_paint *p, int font, int x, int base, const char *s, int width, uint32_t colour)
{ desk_paint_text_ellipsis(p,font,x,base,s,width,colour); }
static void nv_button(struct desktop *d, struct desk_paint *p, struct desk_box b, const char *label, int hot, int down, int focus)
{
    if (nv_high_contrast(d)) {
        struct du_canvas c={p->pixels,p->width,p->height,{p->cx,p->cy,p->cw,p->ch}};
        du_raised(&c,(struct du_rect){b.x,b.y,b.w,b.h},down,hot);
        desk_paint_text(p,NV_FONT_BUTTON,b.x+NV_BUTTON_PAD+down,b.y+14+down,label,DU_INK);
        if (focus) du_focus_ring(&c,(struct du_rect){b.x+3,b.y+3,b.w-6,b.h-6});
        return;
    }
    uint32_t face=down ? NV_FACE_DOWN : hot ? NV_FACE_HOT : NV_FACE;
    desk_paint_round_rect(p,b.x,b.y,b.w,b.h,3,face,face,down || hot ? NV_BORDER : NV_FACE_EDGE,255);
    if (!down) desk_paint_fill(p,b.x+2,b.y+1,b.w-4,1,0xffffffu);
    desk_paint_text(p,NV_FONT_BUTTON,b.x+NV_BUTTON_PAD+down,b.y+14+down,label,NV_INK);
    if (focus) for (int i=0;i<b.w-6;i+=2) {   /* dotted keyboard focus */
        desk_paint_fill(p,b.x+3+i,b.y+3,1,1,0x404040u); desk_paint_fill(p,b.x+3+i,b.y+b.h-4,1,1,0x404040u);
    }
    if (focus) for (int i=0;i<b.h-6;i+=2) {
        desk_paint_fill(p,b.x+3,b.y+3+i,1,1,0x404040u); desk_paint_fill(p,b.x+b.w-4,b.y+3+i,1,1,0x404040u);
    }
}
static void nv_cross(struct desk_paint *p, int x, int y, uint32_t colour)
{
    for (int k=0;k<7;k++) {
        desk_paint_fill(p,x+k,y+k,2,1,colour);
        desk_paint_fill(p,x+6-k,y+k,2,1,colour);
    }
}
static void nv_paint_panel(struct desktop *d, struct du_canvas *canvas, const struct nc_note *n, struct desk_box b, const struct nv_layout *L)
{
    struct desk_paint pp=painter(canvas), *p=&pp;
    int hc=nv_high_contrast(d);
    uint32_t fill=hc ? DU_WINDOW : NV_CREAM, ink=hc ? DU_INK : NV_INK, body=hc ? DU_INK : NV_BODY_INK;
    if (!hc) nv_shadow(p,b);
    desk_paint_fill(p,b.x,b.y,b.w,b.h,fill);
    for (int y=0;y<b.h;y++)
        desk_paint_fill(p,b.x,b.y+y,NV_BAND,1,hc ? DU_SELECT : nv_lerp(NV_BAND_TOP,NV_BAND_BOTTOM,y,b.h-1));
    desk_paint_fill(p,b.x+NV_BAND,b.y,1,b.h,hc ? DU_INK : NV_SEPARATOR);
    du_icon_blit(canvas,b.x+NV_ICON_X,b.y+NV_ICON_Y,desk_shell_icon(nv_icon_name(n),32),32,DU_ICON_NORMAL);
    char title[NC_SUMMARY_MAX+16];
    if (n->repeat) snprintf(title,sizeof(title),"%s (%u)",n->s.summary,n->repeat+1);
    else snprintf(title,sizeof(title),"%s",n->s.summary);
    nv_title_line(p,NV_FONT_TITLE,b.x+NV_TEXT_X,b.y+NV_TITLE_BASE,title,b.w-NV_TEXT_X-24,ink);
    for (int k=0;k<L->lines;k++)
        nv_text_line(p,NV_FONT_BODY,b.x+NV_TEXT_X,b.y+NV_BODY_BASE+k*NV_PITCH,n->s.body+L->start[k],L->length[k],
                     NV_TEXT_W(b.w),L->more && k==L->lines-1,body);
    int hot=d->sh.notify.hover==n->id;
    nv_cross(p,b.x+b.w-16,b.y+NV_CLOSE_INSET,hc ? DU_INK : hot && d->sh.notify_part==NV_CLOSE ? NV_CROSS_HOT : NV_CROSS);
    for (int k=0;k<L->buttons;k++) {
        struct desk_box bb={b.x+L->button[k].x,b.y+L->button[k].y,L->button[k].w,L->button[k].h};
        int part=NV_BUTTON0+k;
        int down=d->sh.notify_press==n->id && d->sh.notify_press_part==part && hot && d->sh.notify_part==part;
        nv_button(d,p,bb,n->s.actions[k].label,hot && d->sh.notify_part==part,down,
                  d->sh.notify_focus==n->id && d->sh.notify_focus_part==part);
    }
    du_outline(canvas,R(b),hc ? DU_INK : NV_BORDER);
}
static void draw_notifications(struct desktop *d, struct desk_box clip)
{
    struct nc_center *c=&d->sh.notify;
    struct du_canvas canvas_=canvas(d,clip);
    canvas_.clip=du_intersection(canvas_.clip,notification_area(d));
    if (canvas_.clip.w<=0 || canvas_.clip.h<=0) return;
    for (int k=(int)c->visible_count-1;k>=0;k--) {   /* newest last: its shadow falls on the older ones */
        struct nv_layout L;
        struct desk_box b=nv_box(d,(unsigned)k,&L), ignored;
        if (!desk_intersect(nv_outer(b),clip,&ignored)) continue;
        nv_paint_panel(d,&canvas_,&c->visible[k],b,&L);
    }
}
static void nv_time(const struct desktop *d, const struct nc_note *n, char *out, size_t size)
{
    uint64_t s=n->wall%86400u; unsigned h=(unsigned)(s/3600u), m=(unsigned)(s/60u%60u);
    if (d->sh.cfg.clock_24h) snprintf(out,size,"%02u:%02u",h,m);
    else snprintf(out,size,"%u:%02u %s",h%12u ? h%12u : 12u,m,h<12u ? "AM" : "PM");
}
static void draw_history(struct desktop *d, struct desk_box clip)
{
    struct nc_center *c=&d->sh.notify;
    struct desk_box b=nv_history_box(d);
    struct du_canvas cv=canvas(d,clip);
    cv.clip=du_intersection(cv.clip,notification_area(d));
    popup_face(d,&cv,b);
    struct desk_paint pp=painter(&cv), *p=&pp;
    bold(&cv,b.x+10,b.y+10,DESK_TR(N_("Notifications")),SH_INK);
    struct desk_box clear=nv_history_clear_box(b);
    int hot=d->sh.notify_history_part==1;
    if (c->history_count) nv_button(d,p,clear,DESK_TR(N_("Clear all")),hot,hot && d->sh.notify_history_press==1,0);
    int y=b.y+NV_HIST_HEAD+4;
    unsigned rows=nv_history_rows(d);
    if (!rows) { du_text(&cv,b.x+10,y+6,DESK_TR(N_("No notifications")),DU_GRAY); return; }
    for (unsigned k=0;k<rows;k++) {
        unsigned at=k+d->sh.notify_history_top;
        if (at>=c->history_count) break;
        const struct nc_history *h=&c->history[at];
        int rh=nv_history_row_h(h);
        struct desk_box row={b.x+4,y,b.w-8,rh-4};
        if (d->sh.notify_history_row==(int)at+1) hot_row(&cv,R(row));
        desk_paint_fill(p,row.x,row.y,4,row.h,h->note.s.urgency==NC_CRITICAL ? 0xc03020u : NV_BAND_TOP);
        du_icon_blit(&cv,row.x+10,row.y+4,desk_shell_icon(nv_icon_name(&h->note),16),16,h->live ? DU_ICON_NORMAL : DU_ICON_GHOST);
        char when[16], meta[NC_APP_MAX*2+32];
        nv_time(d,&h->note,when,sizeof(when));
        char who[NC_APP_MAX*2+4]; nv_sender_label(&h->note,who,sizeof(who));
        snprintf(meta,sizeof(meta),"%.60s  %s",who,when);
        desk_paint_text_ellipsis(p,NV_FONT_BODY,row.x+32,row.y+15,meta,row.w-40,DU_GRAY);
        char title[NC_SUMMARY_MAX+16];
        if (h->note.repeat) snprintf(title,sizeof(title),"%s (%u)",h->note.s.summary,h->note.repeat+1);
        else snprintf(title,sizeof(title),"%s",h->note.s.summary);
        desk_paint_text_ellipsis(p,NV_FONT_TITLE,row.x+32,row.y+31,title,row.w-40,SH_INK);
        char line[NC_BODY_MAX]; snprintf(line,sizeof(line),"%s",h->note.s.body);
        for (char *q=line;*q;q++) if (*q=='\n') *q=' ';
        desk_paint_text_ellipsis(p,NV_FONT_BODY,row.x+32,row.y+45,line,row.w-40,SH_INK);
        if (h->live && h->note.s.action_count) {
            int right=row.x+row.w-6;
            for (int a=(int)h->note.s.action_count-1;a>=0;a--) {
                int bw=nv_button_width(h->note.s.actions[a].label);
                struct desk_box bb={right-bw,row.y+NV_HIST_ROW-4,bw,NV_BUTTON_H};
                int part=2+a, over=d->sh.notify_history_row==(int)at+1 && d->sh.notify_history_part==part;
                nv_button(d,p,bb,h->note.s.actions[a].label,over,over && d->sh.notify_history_press==part,0);
                right-=bw+6;
            }
        }
        y+=rh;
    }
}
/* Unread count over the tray icon: a small red badge with 3x5 digits. */
static void nv_badge(struct desktop *d, struct du_canvas *c, struct desk_box icon)
{
    unsigned n=d->sh.notify.unread;
    if (!n) return;
    static const uint16_t digits[10]={0x7b6f,0x2c97,0x73e7,0x73cf,0x5bc9,0x79cf,0x79ef,0x7249,0x7bef,0x7bcf};
    char text[4]; if (n>9) snprintf(text,sizeof(text),"9+"); else snprintf(text,sizeof(text),"%u",n);
    int len=(int)strlen(text), w=len*4+3, h=9;
    int x=icon.x+icon.w-w, y=icon.y+icon.h-h;   /* inside the icon box: its damage covers the badge */
    struct desk_paint p=painter(c);
    desk_paint_round_rect(&p,x,y,w,h,3,0xd03a2au,0xb02418u,0xffffffu,200);
    for (int k=0;k<len;k++) {
        int gx=x+2+k*4, gy=y+2;
        if (text[k]=='+') { desk_paint_fill(&p,gx,gy+2,3,1,0xffffffu); desk_paint_fill(&p,gx+1,gy+1,1,3,0xffffffu); continue; }
        uint16_t g=digits[text[k]-'0'];
        for (int r=0;r<5;r++) for (int col=0;col<3;col++)
            if (g&(1u<<(14-(r*3+col)))) desk_paint_fill(&p,gx+col,gy+r,1,1,0xffffffu);
    }
}

/* ---- pointer and keys ---- */
/* The visible panel under (x,y) and the part hit; 0 when none. */
static uint32_t nv_hit(const struct desktop *d, int x, int y, int *part)
{
    const struct nc_center *c=&d->sh.notify;
    if (part) *part=NV_NONE;
    if (!du_contains(notification_area(d),x,y)) return 0;
    for (unsigned k=0;k<c->visible_count;k++) {
        const struct nc_note *n=&c->visible[k];
        struct nv_layout L;
        struct desk_box b=nv_box(d,k,&L);
        if (n->closing || !desk_contains(b,x,y)) continue;
        int rx=x-b.x, ry=y-b.y, hit=NV_BODY;
        if (desk_contains(nv_close_box(&L),rx,ry)) hit=NV_CLOSE;
        for (int a=0;a<L.buttons;a++) if (desk_contains(L.button[a],rx,ry)) hit=NV_BUTTON0+a;
        if (part) *part=hit;
        return n->id;
    }
    return 0;
}
static void nv_damage_id(struct desktop *d, uint32_t id)
{ int k=nc_visible_index(&d->sh.notify,id); if (k>=0) nv_damage_note(d,(unsigned)k); }
/* Hover pauses the timeout of the panel under the pointer. */
static void nv_motion_update(struct desktop *d)
{
    struct nc_center *c=&d->sh.notify;
    int part; uint32_t id=nv_hit(d,d->mouse_x,d->mouse_y,&part);
    if (id!=c->hover || part!=d->sh.notify_part) {
        nv_step(d);   /* account the time before the pause */
        if (c->hover) nv_damage_id(d,c->hover);
        c->hover=id; d->sh.notify_part=part;
        if (id) nv_damage_id(d,id);
    }
    if (d->sh.notify_focus && d->sh.notify_focus!=id && !d->sh.notify_press) {   /* the pointer left: keys go back to the program */
        nv_damage_id(d,d->sh.notify_focus); d->sh.notify_focus=0; d->sh.notify_focus_part=0;
    }
    if (d->sh.notify_history_open) {
        struct desk_box b=nv_history_box(d);
        int row=0, hpart=0;
        if (desk_contains(b,d->mouse_x,d->mouse_y)) {
            if (d->sh.notify.history_count && desk_contains(nv_history_clear_box(b),d->mouse_x,d->mouse_y)) hpart=1;
            int y=b.y+NV_HIST_HEAD+4;
            for (unsigned k=0;k<nv_history_rows(d) && !hpart;k++) {
                unsigned at=k+d->sh.notify_history_top;
                if (at>=c->history_count) break;
                const struct nc_history *h=&c->history[at];
                int rh=nv_history_row_h(h);
                if (d->mouse_y>=y && d->mouse_y<y+rh-4) {
                    row=(int)at+1;
                    if (h->live) {
                        int right=b.x+4+b.w-8-6;
                        for (int a=(int)h->note.s.action_count-1;a>=0;a--) {
                            int bw=nv_button_width(h->note.s.actions[a].label);
                            if (desk_contains((struct desk_box){right-bw,y+NV_HIST_ROW-4,bw,NV_BUTTON_H},d->mouse_x,d->mouse_y)) hpart=2+a;
                            right-=bw+6;
                        }
                    }
                }
                y+=rh;
            }
        }
        if (row!=d->sh.notify_history_row || hpart!=d->sh.notify_history_part) {
            d->sh.notify_history_row=row; d->sh.notify_history_part=hpart; damage(d,outer(b));
        }
    }
}
static void nv_history_set(struct desktop *d, int open)
{
    if (!open==!d->sh.notify_history_open) return;
    if (d->sh.notify_history_open) damage(d,outer(nv_history_box(d)));
    d->sh.notify_history_open=open; d->sh.notify_history_top=0; d->sh.notify_history_row=0;
    d->sh.notify_history_part=0; d->sh.notify_history_press=0;
    if (open) { d->sh.notify.unread=0; tooltip_hide(d); damage(d,outer(nv_history_box(d))); }
    damage(d,notification_icon_box(d));
}
/* Returns 1 when the button event belongs to the notifications. */
static int nv_button_event(struct desktop *d, int button, int down)
{
    struct nc_center *c=&d->sh.notify;
    int x=d->mouse_x, y=d->mouse_y;
    if (d->sh.notify_history_open) {
        struct desk_box b=nv_history_box(d);
        if (desk_contains(b,x,y)) {
            nv_motion_update(d);
            if (button!=CIUKI_BUTTON_LEFT) return 1;
            if (down) { d->sh.notify_history_press=d->sh.notify_history_part ? d->sh.notify_history_part : -1; damage(d,outer(b)); return 1; }
            int press=d->sh.notify_history_press; d->sh.notify_history_press=0;
            if (press==1 && d->sh.notify_history_part==1) {
                damage(d,outer(b)); nc_history_clear(c); nv_dispatch(d); damage(d,outer(nv_history_box(d)));
                damage(d,notification_icon_box(d)); return 1;
            }
            int row=d->sh.notify_history_row;
            if (row>0 && (unsigned)row<=c->history_count) {
                const struct nc_history *h=&c->history[row-1];
                unsigned action=press>=2 && press==d->sh.notify_history_part ? (unsigned)(press-2) : NC_ACTION_DEFAULT;
                if (press==-1 || press>=2) {
                    uint32_t id=h->note.id; int live=h->live;
                    damage(d,outer(b));
                    if (live) nv_invoke(d,id,action);
                    else {   /* an expired entry: show its text */
                        struct nc_note copy=h->note;
                        nc_history_remove(c,id);
                        if (copy.s.source==NC_SRC_SHELL) shell_notify_perform(d,&copy,NC_ACTION_DEFAULT);
                    }
                    nv_history_set(d,0);
                }
            }
            return 1;
        }
        if (down) {
            nv_history_set(d,0);
            if (desk_contains(notification_icon_box(d),x,y) && button==CIUKI_BUTTON_LEFT) return 1;
        }
    }
    /* A release ends a press that began on a panel. */
    if (!down && d->sh.notify_press) {
        uint32_t id=d->sh.notify_press; int was=d->sh.notify_press_part;
        d->sh.notify_press=0; d->sh.notify_press_part=0;
        nv_damage_id(d,id);
        int part; uint32_t at=nv_hit(d,x,y,&part);
        if (button!=CIUKI_BUTTON_LEFT) return 1;
        if (at==id && part==was) {
            if (part==NV_CLOSE) nv_close(d,id,NC_DISMISSED);
            else if (part>=NV_BUTTON0) nv_invoke(d,id,(unsigned)(part-NV_BUTTON0));
        }
        return 1;
    }
    int part; uint32_t id=nv_hit(d,x,y,&part);
    if (!id) return 0;
    if (!down) return 1;
    nv_motion_update(d);
    /* Lead decision (review fx-notify): a notification takes keys only
     * after the user clicked into its panel; the focus leaves with the
     * pointer or the panel. */
    if (d->sh.notify_focus!=id) { if (d->sh.notify_focus) nv_damage_id(d,d->sh.notify_focus); d->sh.notify_focus=id; d->sh.notify_focus_part=0; }
    if (button==CIUKI_BUTTON_RIGHT) {
        /* "Don't show notifications from <app>" and the settings page. */
        d->sh.notify_menu=id; desk_menu_open(d,SH_MENU_NOTIFY,x,y);
        return 1;
    }
    if (button!=CIUKI_BUTTON_LEFT) return 1;
    if (part==NV_BODY) {   /* acts on the press, as a balloon click; the release is consumed */
        d->sh.notify_press=id; d->sh.notify_press_part=NV_BODY;
        nv_invoke(d,id,NC_ACTION_DEFAULT); return 1;
    }
    d->sh.notify_press=id; d->sh.notify_press_part=part;
    if (part>=NV_BUTTON0) d->sh.notify_focus_part=part;
    nv_damage_id(d,id);
    return 1;
}
/* Keys (lead decision, review fx-notify): a notification never takes a key
 * from the focused program. Only a panel the user clicked into has the
 * keyboard: Tab moves among its buttons, Enter and Space invoke the focused
 * one, Esc closes it. With no window focused (the desktop itself), Esc
 * closes the newest notification that is not critical, as before fx-notify.
 * Returns 1 when the key was consumed. */
static int nv_key(struct desktop *d, int code, int value)
{
    struct nc_center *c=&d->sh.notify;
    if (d->sh.notify_history_open && code==DU_KEY_ESC) { if (value) nv_history_set(d,0); return 1; }
    uint32_t focus=d->sh.notify_focus;
    int k=focus ? nc_visible_index(c,focus) : -1;
    if (focus && (k<0 || c->visible[k].closing)) { d->sh.notify_focus=0; d->sh.notify_focus_part=0; focus=0; }
    if (focus) {
        if (code==DU_KEY_TAB) {
            if (value && c->visible[k].s.action_count) {
                int next=d->sh.notify_focus_part>=NV_BUTTON0 ? d->sh.notify_focus_part+1 : NV_BUTTON0;
                if (next>=NV_BUTTON0+(int)c->visible[k].s.action_count) next=NV_BUTTON0;
                d->sh.notify_focus_part=next; nv_damage_id(d,focus);
            }
            return 1;
        }
        if ((code==DU_KEY_ENTER || code==DU_KEY_SPACE) && d->sh.notify_focus_part>=NV_BUTTON0) {
            if (value) nv_invoke(d,focus,(unsigned)(d->sh.notify_focus_part-NV_BUTTON0));
            return 1;
        }
        if (code==DU_KEY_ESC) { if (value) nv_close(d,focus,NC_DISMISSED); return 1; }
        return 0;
    }
    if (code==DU_KEY_ESC && d->focus<0 && d->sh.notification.active) {
        if (!value) return 0;
        return nv_close_top(d,NC_DISMISSED);
    }
    return 0;
}
/* Menus and tray popups are drawn over the stack and keep their clicks. */
static int nv_covered(const struct desktop *d, int x, int y)
{
    for (int l=0;l<d->sh.levels;l++) if (desk_contains(d->sh.menus[l].box,x,y)) return 1;
    if (d->sh.volume_open && desk_contains(volume_popup(d),x,y)) return 1;
    if (d->sh.network_open && desk_contains(network_popup(d),x,y)) return 1;
    if (d->sh.media_open && desk_contains(media_popup(d),x,y)) return 1;
    if (d->sh.power_open && desk_contains(power_flyout(d),x,y)) return 1;   /* fx-powerdisp */
    return 0;
}
static void nv_menu_action(struct desktop *d, int arg)
{
    struct nc_center *c=&d->sh.notify;
    const struct nc_note *n=nc_find(c,d->sh.notify_menu);
    if (arg==1) { if (program_index(d,"control")>=0) launch_named(d,"control","--panel=notifications"); return; }
    if (!n) return;
    uint32_t id=n->id;
    if (arg==0 && nc_mute(c,n->s.sender[0] ? n->s.sender : n->s.app)>=0) {
        /* Saved with the settings, on this change only. */
        for (unsigned k=0;k<NC_MUTES && k<CFG_NOTIFY_MUTES;k++) nc_copy(d->sh.cfg.notify_mute[k],sizeof(d->sh.cfg.notify_mute[k]),c->cfg.mutes[k]);
        d->sh.want_save=1;
    }
    nv_close(d,id,NC_DISMISSED);
}
struct desk_box desk_shell_notification_bounds(const struct desktop *d)
{
    if (!d->shell || !d->sh.notify.visible_count) return (struct desk_box){0};
    struct desk_box b=nv_stack_bounds(d), clipped;
    struct du_rect area=notification_area(d);
    if (!desk_intersect(b,(struct desk_box){area.x,area.y,area.w,area.h},&clipped)) return (struct desk_box){0};
    return clipped;
}
int desk_shell_notification_hit(const struct desktop *d, int x, int y)
{
    if (!d->shell) return 0;
    if (d->sh.notify_history_open && desk_contains(nv_history_box(d),x,y)) return 1;
    return nv_hit(d,x,y,NULL)!=0;
}
uint64_t desk_shell_notify_deadline(const struct desktop *d, uint64_t now)
{ return d->shell ? nc_deadline(&d->sh.notify,now,nv_idle(d)) : 0; }
void desk_shell_notify_settings(struct desktop *d)
{
    struct nc_settings *s=&d->sh.notify.cfg;
    s->disabled=(uint8_t)!!d->sh.cfg.notify_off; s->silent=(uint8_t)!!d->sh.cfg.notify_silent;
    s->fullscreen_popups=(uint8_t)!!d->sh.cfg.notify_fullscreen;
    memset(s->mutes,0,sizeof(s->mutes));
    for (unsigned k=0;k<NC_MUTES && k<CFG_NOTIFY_MUTES;k++) nc_copy(s->mutes[k],sizeof(s->mutes[k]),d->sh.cfg.notify_mute[k]);
}
/* DESK_NOTIFY from a native client: assemble HEAD..SHOW, then post. */
int desk_shell_notify_native(struct desktop *d, int i, const struct desk_packet *p)
{
    struct desk_client *cl=&d->clients[i];
    if (!d->shell || !cl->window) return -EPERM;
    struct nc_spec *s=&cl->notify_draft;
    uint32_t owner=cl->window_id;
    if (p->flags==DESK_NOTIFY_CLOSE) {
        struct nc_center *c=&d->sh.notify;
        struct nc_note *n=nc_find_token(c,NC_SRC_NATIVE,owner,p->serial);
        uint32_t id=n ? n->id : 0;
        for (unsigned k=0;k<c->history_count && !id;k++) {
            const struct nc_note *h=&c->history[k].note;
            if (c->history[k].live && h->s.source==NC_SRC_NATIVE && h->s.owner==owner && h->s.token==p->serial) id=h->id;
        }
        if (!id) return -ENOENT;
        nv_close(d,id,NC_CLOSED_BY_CALL);
        damage(d,notification_icon_box(d));
        return 0;
    }
    if (p->flags==DESK_NOTIFY_HEAD) {
        memset(s,0,sizeof(*s));
        cl->notify_serial=p->serial; cl->notify_body=0;
        s->source=NC_SRC_NATIVE; s->owner=owner; s->token=p->serial;
        s->urgency=(uint8_t)p->values[0]; s->timeout_ms=p->x; s->replaces=p->values[1];
        s->flags=(p->values[2]&DESK_NOTIFY_NOSOUND ? NC_F_NOSOUND : 0)|(p->values[2]&DESK_NOTIFY_TRANSIENT ? NC_F_TRANSIENT : 0);
        /* Without an icon the urgency picks one: information, or error when critical. */
        s->dlg_icon=(int8_t)(s->urgency==NC_CRITICAL ? DU_DLG_ICON_ERROR : DU_DLG_ICON_INFO);
        nc_copy(s->app,sizeof(s->app),p->title);
        nc_copy(s->icon,sizeof(s->icon),p->argument);
        nc_copy(s->category,sizeof(s->category),p->tooltip);
        char identity[NC_APP_MAX]; nv_identity(d,i,identity,sizeof(identity));
        nc_copy(s->sender,sizeof(s->sender),identity);
        return 0;
    }
    if (!cl->notify_serial || p->serial!=cl->notify_serial) return -EINVAL;
    switch (p->flags) {
    case DESK_NOTIFY_SUMMARY: nc_copy(s->summary,sizeof(s->summary),p->title); return 0;
    case DESK_NOTIFY_BODY: {
        unsigned offset=cl->notify_body&0xffffu, total=cl->notify_body>>16;
        if (p->index!=offset || (offset && p->count!=total) || p->index+p->width>=sizeof(s->body)) { cl->notify_serial=0; return -EINVAL; }
        memcpy(s->body+offset,p->argument,p->width); s->body[offset+p->width]=0;
        cl->notify_body=(offset+p->width)|(p->count<<16);
        return 0;
    }
    case DESK_NOTIFY_ACTION:
        if (p->index!=s->action_count) { cl->notify_serial=0; return -EINVAL; }
        nc_copy(s->actions[p->index].key,NC_KEY_MAX,p->title);
        nc_copy(s->actions[p->index].label,NC_LABEL_MAX,p->tooltip);
        s->action_count++;
        return 0;
    case DESK_NOTIFY_SHOW: {
        unsigned offset=cl->notify_body&0xffffu, total=cl->notify_body>>16;
        cl->notify_serial=0;
        if (!s->summary[0] || offset!=total) return -EINVAL;
        char identity[NC_APP_MAX]; nv_identity(d,i,identity,sizeof(identity));
        if (nv_sanitize(s,identity)) {   /* a program's system action: refused, the sender is told */
            struct nc_note refused; memset(&refused,0,sizeof(refused)); refused.s=*s;
            nc_event(&d->sh.notify,&refused,NC_EV_CLOSED,NC_UNDEFINED,0); nv_dispatch(d);
            return -EPERM;
        }
        if (!desk_shell_notify_post(d,s)) { nv_dispatch(d); return -ENOSPC; }
        return 0;
    }
    default: return -EINVAL;
    }
}
/* The body's wrapped lines as the panel paints them (host regression tests). */
int desk_shell_notify_wrap(const struct desktop *d, const char *body, unsigned starts[], unsigned lengths[], int *more, int *width)
{
    struct nv_layout L;
    memset(&L,0,sizeof(L));
    int w=nv_width(d);
    nv_wrap(body,NV_TEXT_W(w),&L);
    for (int k=0;k<L.lines;k++) { starts[k]=L.start[k]; lengths[k]=L.length[k]; }
    if (more) *more=L.more;
    if (width) *width=NV_TEXT_W(w);
    return L.lines;
}
/* The desktop-started services' channels (desktop.c service_channel): the
 * print spooler's (SH_NOTIFY_PRINT) and the Automatic Updates agent's
 * (SH_NOTIFY_UPDATE, apps/update/agent.c) DESK_NOTIFY messages become shell
 * notifications, so their actions are the shell's own ("queue:N" opens that
 * printer's queue, "update:install" and "update:download" open CiukiOS
 * Update) and no client slot is spent. Each service has its own draft; an
 * action key of another service is refused. The update notice replaces the
 * previous one (NC_TAG_UPDATE, as recovery.c's notices). */
void desk_shell_notify_service(struct desktop *d, int kind, const struct desk_packet *p)
{
    static struct nc_spec drafts[2];
    static uint32_t serials[2], bodies[2];
    if (!d->shell || (kind!=SH_NOTIFY_PRINT && kind!=SH_NOTIFY_UPDATE)) return;
    unsigned at=kind==SH_NOTIFY_UPDATE;
    struct nc_spec *draft=&drafts[at];
    uint32_t *serial=&serials[at], *body=&bodies[at];
    const char *prefix=at ? "update:" : "queue:";
    if (p->flags==DESK_NOTIFY_HEAD) {
        memset(draft,0,sizeof(*draft)); *serial=p->serial; *body=0;
        draft->source=NC_SRC_SHELL; draft->kind=kind; draft->urgency=(uint8_t)p->values[0]; draft->timeout_ms=p->x;
        draft->dlg_icon=DU_DLG_ICON_INFO;
        nc_copy(draft->app,sizeof(draft->app),nv_kind_app(kind));   /* identity, shown translated */
        nc_copy(draft->icon,sizeof(draft->icon),p->argument[0] ? p->argument : nv_kind_icon(kind));
        nc_copy(draft->category,sizeof(draft->category),p->tooltip);
        if (!strcmp(draft->category,"transfer.error")) draft->dlg_icon=DU_DLG_ICON_WARNING;
        if (at) { draft->token=draft->replaces=NC_TAG_UPDATE; draft->dlg_icon=DU_DLG_ICON_NONE; }
        return;
    }
    if (!*serial || p->serial!=*serial) return;
    switch (p->flags) {
    case DESK_NOTIFY_SUMMARY: nc_copy(draft->summary,sizeof(draft->summary),p->title); break;
    case DESK_NOTIFY_BODY:
        if (p->index!=*body || p->index+p->width>=sizeof(draft->body)) { *serial=0; break; }
        memcpy(draft->body+*body,p->argument,p->width); *body+=p->width; draft->body[*body]=0; break;
    case DESK_NOTIFY_ACTION:
        if (p->index!=draft->action_count || strncmp(p->title,prefix,strlen(prefix))) { *serial=0; break; }
        nc_copy(draft->actions[p->index].key,NC_KEY_MAX,p->title);
        nc_copy(draft->actions[p->index].label,NC_LABEL_MAX,p->tooltip);
        draft->action_count++; break;
    case DESK_NOTIFY_SHOW:
        *serial=0;
        if (draft->summary[0]) desk_shell_notify_post(d,draft);
        if (at && draft->summary[0] && draft->action_count) shell_update_tray(d,draft->actions[0].key);
        break;
    default: break;
    }
}
/* Present PCI/USB sound and network devices without a driver, once at the
 * session start (the desktop already reads the inventory for the display
 * log record): "Driver missing", with Device Manager as its action. Display
 * adapters and legacy devices are left to Device Manager. */
void desk_shell_notify_devices(struct desktop *d, const struct ciuki_device_record *devices, unsigned count)
{
    char names[200]=""; size_t used=0; unsigned missing=0;
    for (unsigned i=0;i<count;i++) {
        const struct ciuki_device_record *v=&devices[i];
        if (v->state==CIUKI_DEVICE_ABSENT || v->driver[0] || (v->bus_type!=CIUKI_BUS_PCI && v->bus_type!=CIUKI_BUS_USB) ||
            (v->class_id!=CIUKI_DEVICE_SOUND && v->class_id!=CIUKI_DEVICE_NETWORK)) continue;
        missing++;
        if (missing<=3) {
            int n=snprintf(names+used,sizeof(names)-used,"%s%.60s",used ? ", " : "",v->name[0] ? v->name : DESK_TR(N_("Unknown device")));
            if (n>0 && (size_t)n<sizeof(names)-used) used+=(size_t)n;
        }
    }
    if (!missing) return;
    char text[NC_BODY_MAX];
    if (missing>3) snprintf(text,sizeof(text),DESK_TR(N_("No driver is installed for %.200s and %u more. Install one from a driver pack in Device Manager.")),names,missing-3);
    else snprintf(text,sizeof(text),DESK_TR(N_("No driver is installed for %.200s. Install one from a driver pack in Device Manager.")),names);
    desk_shell_notify_system(d,SH_NOTIFY_DEVICE,NC_NORMAL,missing==1 ? DESK_TR(N_("Driver missing")) : DESK_TR(N_("Drivers missing")),text,"devices",
                             DESK_TR(N_("Device Manager")));
}
/* The "Label (identity)" a sender is shown with (host regression tests). */
void nv_label_for_test(const struct nc_note *n, char *out, size_t size) { nv_sender_label(n,out,size); }
void desk_shell_notify_timed(struct desktop *d, const char *title, const char *text, int icon, int action, int32_t timeout_ms)
{
    struct nc_spec s;
    memset(&s,0,sizeof(s));
    s.source=NC_SRC_SHELL; s.urgency=NC_NORMAL; s.timeout_ms=timeout_ms; s.kind=action; s.dlg_icon=(int8_t)icon;
    int graphics=!strcmp(title,"Graphics") || !strcmp(title,DESK_TR(N_("Graphics")));   /* fx-l10n: either language */
    nc_copy(s.app,sizeof(s.app),graphics ? "Display" : nv_kind_app(action));
    if (graphics) nc_copy(s.icon,sizeof(s.icon),"video-display");
    nc_copy(s.summary,sizeof(s.summary),title); nc_copy(s.body,sizeof(s.body),text);
    desk_shell_notify_post(d,&s);
}
