/* SPDX-License-Identifier: MIT
 * Dialogs: message box, input box, file open/save, progress with Cancel,
 * property sheets and forms. fx-owned-dialogs: with the desktop glue each is
 * a separate top-level window owned by the main window (the Windows 98
 * DialogBox model, docs/design/owned-windows.md), laid out in that window's
 * client coordinates; without it, a panel drawn inside the client window. */
#if defined(DU_NETWORK_PASSWORD) && !defined(__i386__)
#include <unistd.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#endif
#include "internal.h"
#include "l10n.h"
#include "../desktop/documents.h"
#include "../desktop/sounds.h"
#include "../desktop/personal_dir.h"
#include "../desktop/system_folders.h"
#include "../desktop/explorer_settings.h"   /* fx-sshchk round 5: the Folder Options store */
#include <dirent.h>
#include <stddef.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#if defined(__i386__) || defined(DU_NATIVE_MEDIA)
#include <fcntl.h>
#include <unistd.h>
int ciuki_devctl(int, uint32_t, void *, uint32_t);
#endif
#if defined(__ciuki__) || defined(__i386__)
#include <ciuki/fileinfo.h>
#define DU_NATIVE_ATTRIBUTES 1
#endif

#define TITLE_H (DESK_FRAME_TITLE - 3)   /* the window frame: body at box.y + 24 */
#define BTN_W 75
#define BTN_H 23
#define LINE_H 15
#define TAB_X 84

enum { ID_BUTTON = -1000, ID_UP = -2000, ID_LIST = -3000, ID_NAME = -4000, ID_FOLDER = -5000, ID_EDIT = -6000, ID_BAR = -7000, ID_PLACES = -8000,
       ID_NEWDIR = -9000, ID_ALERT = -9050, ID_VLIST = -9100, ID_VDETAILS = -9200, ID_TYPE = -9300, ID_SUB_YES = -9400, ID_SUB_NO = -9401, ID_SUB_EDIT = -9402, ID_VICONS = -9403, ID_READONLY = -9404, ID_SUB_CANCEL = -9405 };
/* File dialog item slots. F_SUB_* form the overlay panel (confirmation, message, new folder name). */
enum { F_ACCEPT, F_CANCEL, F_UP, F_FOLDER, F_LIST, F_NAME, F_LOOK, F_FILE, F_PLACES, F_PLACES_TITLE,
       F_NEWDIR, F_VLIST, F_VDETAILS, F_TYPE, F_TYPE_LABEL, F_VICONS, F_READONLY, F_SUB_YES, F_SUB_NO, F_SUB_EDIT, F_SUB_CANCEL };
enum { SUB_NONE, SUB_CONFIRM, SUB_MESSAGE, SUB_NEWDIR, SUB_CREATE, SUB_RENAME, SUB_DELETE };
enum { FILE_OPEN = -9500, FILE_RENAME, FILE_DELETE, FILE_PROPERTIES, FILE_REFRESH };
#define PLACE_MAX 31
struct du_dialog_places {
    struct du_item rows[PLACE_MAX];
    struct { char path[128], label[64]; } entries[PLACE_MAX];
    unsigned count;
    uint64_t next_poll;
    int fd;
};
static void dialog_damage(struct du_ui *u)
{
    /* fx-owned-dialogs: an owned dialog never paints on the main canvas. */
    if (u->dialog_owned) { u->dialog_dirty=1; return; }
    struct du_rect box=u->dialog.box;
    if (box.w<=0 || box.h<=0) return;
    int s=desk_theme->shadow_size;
    box.x+=s/3-s; box.y+=s/2-s; box.w+=2*s; box.h+=2*s;
    du_invalidate(u,box);
}

static void places_close(struct du_dialog *d)
{
    if (!d->places) return;
#if defined(__i386__) || defined(DU_NATIVE_MEDIA)
    if (d->places->fd>=0) close(d->places->fd);
#endif
    free(d->places); d->places=NULL;
}
static void look_build(struct du_dialog *d);
static void computer_refresh(struct du_ui *u);
static void places_select(struct du_dialog *d)
{
    if (!d->places) return;
    struct du_dialog_places *p=d->places;
    size_t best=0; unsigned active=0;
    for (unsigned i=0;i<p->count;i++) {
        const char *path=p->entries[i].path; size_t n=strlen(path);
        p->rows[i].selected=0;
        if (n>best && !strncmp(d->folder,path,n) && (n==1 || !d->folder[n] || d->folder[n]=='/')) { best=n; active=i; }
    }
    if (best) p->rows[active].selected=1;
    d->items[F_PLACES].active=active;
}
static void place_add(struct du_dialog_places *p, const char *label, const char *path, const char *icon)
{
    if (p->count==PLACE_MAX) return;
    unsigned i=p->count++;
    snprintf(p->entries[i].path,sizeof(p->entries[i].path),"%s",path);
    snprintf(p->entries[i].label,sizeof(p->entries[i].label),"%s",label);
    p->rows[i]=(struct du_item){0}; p->rows[i].text[0]=p->entries[i].label;
    p->rows[i].icon16=du_icon_argb(du_icon_name(icon),16);
}
static int file_filling(const struct du_dialog *d);
static void fill_tick(struct du_ui *u);
static void network_password_tick(struct du_ui *u);
static int network_password_busy(const struct du_ui *u);
const struct du_folder_fill_ops *du_folder_fill;
static int folder_filling(const struct du_dialog *d) { return du_folder_fill && du_folder_fill->filling(d); }
/* fx-nestdlg: the caption flash of a modal dialog drawn inside the window
 * after a press on its disabled owner (desk_modal_alert's six 70 ms phases). */
#define FLASH_NS 70000000ull
static void flash_tick(struct du_ui *u)
{
    if (!u->dialog_flash || u->now < u->dialog_flash_due) return;
    if (!u->dialog.kind) { u->dialog_flash = 0; return; }
    u->dialog_flash--; u->dialog_flash_due = u->now + FLASH_NS;
    dialog_damage(u);
}
static void modal_alert(struct du_ui *u)
{
    if (u->sound) u->sound(u->sound_ctx, SOUND_INFORMATION);   /* MessageBeep(MB_OK) */
    u->dialog_flash = 6; u->dialog_flash_due = u->now + FLASH_NS;
    dialog_damage(u);
}
void du_dialog_tick(struct du_ui *u)
{
    flash_tick(u);
    network_password_tick(u);
    struct du_dialog *d=&u->dialog; struct du_dialog_places *p=d->places;
    if (file_filling(d)) fill_tick(u);   /* fx-bigfolders round 2: the next entries of a folder being read */
    if (folder_filling(d)) du_folder_fill->tick(u);
    if (!p || u->now<p->next_poll) return;
    p->next_poll=u->now+500000000ull;
    /* The allocation retains a second list for polling, off the native stack.
     * Only the first list owns the observer and the polling deadline. */
    struct du_dialog_places *published=p;
    p=published+1; p->count=0;
    char personal[128];
    profile_child(personal,sizeof(personal),"Desktop"); place_add(p,_("Desktop"),personal,"place:desktop");
    char documents[161];
    place_add(p,_("Documents"),profile_documents(documents),"place:documents");
    profile_child(personal,sizeof(personal),"Music"); place_add(p,_("Music"),personal,"audio-x-generic");
    profile_child(personal,sizeof(personal),"Pictures"); place_add(p,_("Pictures"),personal,"image-x-generic");
    /* fx-layout L5: a native session's Videos and Downloads (contract
     * folders 10 and 11); layout 0 has no such personal folders. */
    if (profile_native(profile_root_path())) {
        if (profile_location(10,personal,sizeof(personal))) place_add(p,_("Videos"),personal,"video-x-generic");
        if (profile_location(11,personal,sizeof(personal))) place_add(p,_("Downloads"),personal,"place:folder");
    }
    place_add(p,"CiukiOS (C:)","/","drive-harddisk"); /* l10n-ignore */
#if defined(__i386__) || defined(DU_NATIVE_MEDIA)
    if (published->fd<0) published->fd=open("/dev/media",O_RDONLY|O_CLOEXEC);
    struct ciuki_media_state state={.version=CIUKI_MEDIA_VERSION,.size=sizeof(state)};
    if (published->fd>=0) {
        if (ciuki_devctl(published->fd,MEDIA_GET_STATE,&state,sizeof(state))) { close(published->fd); published->fd=-1; }
        else {
        /* fx-17b: floppy drives are Places whether or not a disk is in. */
        for (unsigned drive=0;drive<2;drive++) if (state.type[drive]==CIUKI_MEDIA_FLOPPY) {
            char label[32],path[16];
            snprintf(label,sizeof(label),_("3.5 Floppy (%c:)"),'A'+drive); snprintf(path,sizeof(path),"/mnt/%c",'a'+drive);
            place_add(p,label,path,"media-floppy");
        }
        for (unsigned drive=3;drive<26;drive++) {
            /* fx-emptydrive: an empty CD-ROM drive is listed as in Windows 98. */
            if (state.type[drive]==CIUKI_MEDIA_OPTICAL && !(state.removable_mask&(1u<<drive))) {
                char label[32],path[16];
                snprintf(label,sizeof(label),_("Compact Disc (%c:)"),'A'+drive); snprintf(path,sizeof(path),"/mnt/%c",'a'+drive);
                place_add(p,label,path,"drive-optical");
                continue;
            }
            /* fx-usbstick round 2: a USB card reader without a card. */
            if (state.type[drive]==CIUKI_MEDIA_USB && !(state.removable_mask&(1u<<drive))) {
                char label[48],path[16];
                snprintf(label,sizeof(label),_("Removable Disk (%c:)"),'A'+drive); snprintf(path,sizeof(path),"/mnt/%c",'a'+drive);
                place_add(p,label,path,"drive-removable-media");
                continue;
            }
            if (!(state.removable_mask&(1u<<drive)) ||
                (state.type[drive]!=CIUKI_MEDIA_USB && state.type[drive]!=CIUKI_MEDIA_OPTICAL)) continue;
            struct ciuki_media_volume v={.version=CIUKI_MEDIA_VERSION,.size=sizeof(v),.drive=drive};
            if (ciuki_devctl(published->fd,MEDIA_GET_VOLUME,&v,sizeof(v)) || !v.generation || !v.flags) continue;
            v.label[sizeof(v.label)-1]=0;
            for (unsigned k=0;v.label[k];k++) if ((unsigned char)v.label[k]<32 || (unsigned char)v.label[k]==127) v.label[k]='?';
            char label[64],path[16];
            snprintf(label,sizeof(label),"%s (%c:)",v.label[0] ? v.label : state.type[drive]==CIUKI_MEDIA_USB ? _("Removable Volume") : "CD-ROM",'A'+drive);
            snprintf(path,sizeof(path),"/mnt/%c",'a'+drive);
            place_add(p,label,path,state.type[drive]==CIUKI_MEDIA_OPTICAL ? "drive-optical" : "drive-removable-media");
        }
        }
        /* Mount generations returned by GET_VOLUME differ from the transport
         * generations in GET_STATE. Recheck the latter across enumeration. */
        if (published->fd>=0) {
            struct ciuki_media_state after={.version=CIUKI_MEDIA_VERSION,.size=sizeof(after)};
            if (ciuki_devctl(published->fd,MEDIA_GET_STATE,&after,sizeof(after)) || memcmp(&state,&after,sizeof(state))) {
                p->count=5; published->next_poll=u->now+100000000ull;
            }
        }
    }
#endif
    int changed=p->count!=published->count;
    for (unsigned i=0;!changed && i<p->count;i++)
        changed=strcmp(p->entries[i].path,published->entries[i].path) ||
            strcmp(p->entries[i].label,published->entries[i].label) ||
            p->rows[i].icon16!=published->rows[i].icon16;
    if (!changed) return;
    int look_open = u->combo_open == &d->items[F_FOLDER];
    if (look_open) du_combo_drop(u, &d->items[F_FOLDER], 0);
    memcpy(published->entries,p->entries,sizeof(p->entries));
    memcpy(published->rows,p->rows,sizeof(p->rows));
    published->count=p->count; p=published;
    /* Scratch row labels must point into the retained list after publication. */
    for (unsigned i=0;i<p->count;i++) p->rows[i].text[0]=p->entries[i].label;
    struct du_widget *w=&d->items[F_PLACES];
    w->items=p->rows; w->count=p->count;
    int max=(int)p->count-du_list_page(w); if (max<0) max=0;
    if (w->scroll>max) w->scroll=max;
    places_select(d); du_invalidate(u,w->box);
    if (d->state && (d->kind == DU_DLG_OPEN || d->kind == DU_DLG_SAVE)) {
        look_build(d);
        if (!d->folder[0]) computer_refresh(u);
        /* Invalidate the old list extent and reset its hot row after hotplug. */
        if (look_open) du_combo_drop(u, &d->items[F_FOLDER], 1);
    }
}
uint64_t du_dialog_deadline(const struct du_ui *u)
{
    if(network_password_busy(u))return u->now+10000000ull;
    if (file_filling(&u->dialog) || folder_filling(&u->dialog)) return u->now;   /* a folder is being read: the next batch at the next turn */
    uint64_t next = u->dialog.places ? u->dialog.places->next_poll : UINT64_MAX;
    if (u->dialog_flash && u->dialog_flash_due < next) next = u->dialog_flash_due;
    return next;
}

static int line_width(const char *s, size_t n)
{
    const char *tab = memchr(s, '\t', n);
    char part[512];
    size_t k = tab ? (size_t)(tab - s) : n;
    if (k >= sizeof(part)) k = sizeof(part) - 1;
    memcpy(part, s, k); part[k] = 0;
    int w = du_text_width(part);
    if (tab) {
        size_t r = n - k - 1; if (r >= sizeof(part)) r = sizeof(part) - 1;
        memcpy(part, tab + 1, r); part[r] = 0;
        w = (w > TAB_X - 8 ? w + 8 : TAB_X) + du_text_width(part);
    }
    return w;
}

static void measure(const char *text, int *width, int *lines)
{
    *width = 0; *lines = 0;
    for (const char *s = text; *s || !*lines;) {
        const char *end = strchr(s, '\n'); size_t n = end ? (size_t)(end - s) : strlen(s);
        int w = strncmp(s, "---", 3) ? line_width(s, n) : 0;
        if (w > *width) *width = w;
        (*lines)++;
        if (!end) break;
        s = end + 1;
    }
}

static void draw_text(struct du_canvas *c, int x, int y, int width, const char *text)
{
    for (const char *s = text; *s;) {
        const char *end = strchr(s, '\n'); size_t n = end ? (size_t)(end - s) : strlen(s);
        char line[512]; if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, s, n); line[n] = 0;
        if (!strncmp(line, "---", 3)) { du_hline(c, x, y + 3, width, DU_SHADOW); du_hline(c, x, y + 4, width, DU_HILITE); }
        else {
            char *tab = strchr(line, '\t');
            if (tab) {
                *tab = 0; du_text(c, x, y, line, DU_INK);
                int lw = du_text_width(line);
                du_text_fit(c, x + (lw > TAB_X - 8 ? lw + 8 : TAB_X), y, width - TAB_X, tab + 1, DU_INK);
            } else du_text_fit(c, x, y, width, line, DU_INK);
        }
        y += LINE_H;
        if (!end) break;
        s = end + 1;
    }
}

static struct du_widget *item(struct du_dialog *d, unsigned i, enum du_kind kind, int id, const char *text)
{
    struct du_widget *w = &d->items[i];
    memset(w, 0, sizeof(*w));
    w->kind = kind; w->id = id; w->vertical = 1; w->sort = -1; w->focus_rect = 1;
    w->def = kind == DU_BUTTON && i == 0;
    du_set_text(w, text);
    if (i >= d->count) d->count = i + 1;
    return w;
}

/* Everything a dialog owns, released before it is replaced or closed. */
static void release_parts(struct du_dialog *d)
{
    places_close(d);
    free(d->entries); free(d->rows); du_names_free(&d->entry_names);
    if (d->free_state) d->free_state(d->state);
}
static void release(struct du_ui *u)
{
    du_overlays_forget(u, u->dialog.items, DU_DIALOG_ITEMS);
    release_parts(&u->dialog);
}

/* fx-owned-dialogs-2: the toolkit's dialog stack. A dialog opened from a
 * dialog is owned by it (Windows 98: DialogBox, MessageBox and the common
 * dialogs called from a dialog procedure take that dialog as owner; the
 * owner keeps its controls and state and comes back when the child ends).
 * The current dialog is always u->dialog (the 300+ call sites read and write
 * it directly); the ones below it live in u->dialog_stack. */
static int stacked(const struct du_ui *u, unsigned serial)
{
    for (unsigned k = 0; k < u->dialog_depth; k++) if (u->dialog_stack[k]->dialog.serial == serial) return 1;
    return 0;
}
/* fx-nestdlg round 2 (docs/validation/fx-nestdlg.md): a dialog that cannot
 * stack on the current one (DU_DIALOG_DEPTH below it, or no memory) is
 * refused, as DialogBox returns -1 when it cannot create the dialog: the
 * current dialog is never replaced. A beep (MessageBeep(MB_OK)) and, inside
 * the window, its caption flash say so. The refused dialog is still built,
 * as the current one, in a scratch copy: the open dialog is parked
 * (u->dialog_parked) so that the caller's own writes to u->dialog after the
 * constructor land in the scratch; du_dialog_unpark puts the open dialog
 * back, at the end of the callback that asked (FROM_DIALOG) or before the
 * toolkit handles anything else. 1: parked; 0: no memory, nothing built. */
static int park(struct du_ui *u)
{
    if (u->sound) u->sound(u->sound_ctx, SOUND_INFORMATION);
    if (!u->dialog_owned) { u->dialog_flash = 6; u->dialog_flash_due = u->now + FLASH_NS; }
    struct du_dialog_level *l = malloc(sizeof(*l));
    if (!l) return 0;
    memcpy(&l->dialog, &u->dialog, sizeof(l->dialog));
    l->canvas = (struct du_canvas){0}; l->shown = l->focused = l->dirty = 0;
    u->dialog_parked = l;
    return 1;
}
void du_dialog_unpark(struct du_ui *u)
{
    struct du_dialog_level *l = u ? u->dialog_parked : NULL;
    if (!l) return;
    u->dialog_parked = NULL;
    /* Only the scratch's own memory: the open dialog's overlays point at the
     * same items and stay valid once it is copied back. */
    release_parts(&u->dialog);
    memcpy(&u->dialog, &l->dialog, sizeof(u->dialog));
    free(l);
    dialog_damage(u);
}
static int push(struct du_ui *u)
{
    if (u->dialog_depth >= DU_DIALOG_DEPTH) return 0;
    struct du_dialog_level *l = malloc(sizeof(*l));
    if (!l) return 0;
    /* Pointers into the dialog's items (open list, tooltip, held repeat,
     * undo) do not follow it into the stack. */
    du_overlays_forget(u, u->dialog.items, DU_DIALOG_ITEMS);
    du_menu_close(u);
    if (u->dialog_view) du_view_leave(u, 1);
    du_pointer_release(u);
    memcpy(&l->dialog, &u->dialog, sizeof(l->dialog));
    l->dialog.dragging = 0; l->dialog.capture = -1;
    l->canvas = u->dialog_canvas; l->shown = u->dialog_shown; l->focused = u->dialog_focused; l->dirty = 1;
    u->dialog_stack[u->dialog_depth++] = l;
    u->dialog_shown = 0; u->dialog_dirty = 0; u->dialog_focused = 0; u->dialog_canvas = (struct du_canvas){0};
    u->popup_in_dialog = u->help_tip_in_dialog = 0;
    return 1;
}
/* Exchange the current dialog with dialog `level` below it, in place (no
 * copy of 50 KB on the stack). The window glue paints a parent this way. */
void du_dialog_level_swap(struct du_ui *u, unsigned level)
{
    if (level >= u->dialog_depth) return;
    unsigned char *a = (unsigned char *)&u->dialog, *b = (unsigned char *)&u->dialog_stack[level]->dialog;
    unsigned char t[1024];
    for (size_t at = 0; at < sizeof(u->dialog); at += sizeof(t)) {
        size_t n = sizeof(u->dialog) - at < sizeof(t) ? sizeof(u->dialog) - at : sizeof(t);
        memcpy(t, a + at, n); memcpy(a + at, b + at, n); memcpy(b + at, t, n);
    }
}
void du_dialog_nest(struct du_ui *u) { if (u && u->dialog.kind) u->dialog_nest = 1; }
unsigned du_dialog_depth(const struct du_ui *u) { return u->dialog_depth; }
const struct du_dialog *du_dialog_level(const struct du_ui *u, unsigned level)
{
    if (level < u->dialog_depth) return &u->dialog_stack[level]->dialog;
    return level == u->dialog_depth && u->dialog.kind ? &u->dialog : NULL;
}
/* Application code that runs for the current dialog (changed, accept, hooks):
 * a dialog it opens is owned by this one. */
#define FROM_DIALOG(u, stmt) do { unsigned du_calling_ = (u)->dialog_calling; (u)->dialog_calling = (u)->dialog.serial; \
        int du_parked_ = (u)->dialog_parked != NULL; stmt; (u)->dialog_calling = du_calling_; \
        if (!du_parked_) du_dialog_unpark(u); } while (0)

/* 0: the dialog is built as the current one. 1: refused, built in the
 * scratch (park); -1: refused and nothing may be built (no memory). */
static int begin(struct du_ui *u, enum du_dialog_kind kind, int id, const char *title, const char *text)
{
    struct du_dialog *d = &u->dialog;
    if (u->dialog_parked) {
        /* A dialog opened while a refused one is being built replaces the
         * scratch, which is discarded all the same. */
        u->dialog_nest = 0;
        release_parts(d);
        memset(d, 0, sizeof(*d));
        goto scratch;
    }
    /* A program that rebuilds the dialog it shows (the same kind and id: a
     * refreshed list, the next page, the dialog brought back after its child)
     * replaces it in place and keeps its window. Any other dialog opened from
     * the current one's callbacks, or after du_dialog_nest, is owned by it. */
    int rebuild = d->kind && d->kind == kind && d->id == id;
    int nest = d->kind && !rebuild && (u->dialog_nest || (u->dialog_calling && u->dialog_calling == d->serial));
    unsigned serial = rebuild ? d->serial : 0;
    u->dialog_nest = 0;
    if (nest && (u->dialog_depth >= DU_DIALOG_DEPTH || !push(u))) {
        if (!park(u)) return -1;
        memset(d, 0, sizeof(*d));
        goto scratch;
    }
    u->dialog_flash = 0;
    if (d->kind) dialog_damage(u);
    if (!nest) release(u);
    memset(d, 0, sizeof(*d));
    d->kind = kind; d->id = id; d->capture = -1;
    if (!serial) {
        u->dialog_serial++;   /* fx-owned-dialogs: a new dialog is a new owned window */
        if (!u->dialog_serial) u->dialog_serial++;
        serial = u->dialog_serial;
    }
    d->serial = serial;
    snprintf(d->title, sizeof(d->title), "%s", title ? title : "");
    snprintf(d->text, sizeof(d->text), "%s", text ? text : "");
    du_menu_close(u);
    du_pointer_release(u);
    dialog_damage(u);
    return 0;
scratch:
    /* Serial 0: never the owner of anything, never a window. */
    d->kind = kind; d->id = id; d->capture = -1;
    snprintf(d->title, sizeof(d->title), "%s", title ? title : "");
    snprintf(d->text, sizeof(d->text), "%s", text ? text : "");
    return 1;
}

static void place(struct du_ui *u, int w, int h)
{
    struct du_dialog *d = &u->dialog;
    if (u->dialog_owned) {
        /* fx-owned-dialogs: its own window, whose frame (title bar and
         * borders, drawn by the desktop) lies outside the client canvas; the
         * desktop centres it on the owner inside the work area. */
        int b = DESK_FRAME_BORDER, t = DESK_FRAME_TITLE;
        if (w > DU_OWNED_MAX) w = DU_OWNED_MAX;
        if (h > DU_OWNED_MAX) h = DU_OWNED_MAX;
        if (w < 2 * b + 1) w = 2 * b + 1;
        if (h < t + b + 1) h = t + b + 1;
        d->box = (struct du_rect){-b, -t, w, h};
        dialog_damage(u);
        return;
    }
    if (w > u->canvas.width - 8) w = u->canvas.width - 8;
    if (h > u->canvas.height - 8) h = u->canvas.height - 8;
    dialog_damage(u);
    d->box = (struct du_rect){(u->canvas.width - w) / 2, (u->canvas.height - h) / 2, w, h};
    dialog_damage(u);
}

static void button_row(struct du_dialog *d, unsigned count, int y)
{
    int width=BTN_W;
    for (unsigned i=0;i<count;i++) {
        int label=du_label_width(d->items[i].text)+20;
        if (width<label) width=label;
    }
    int available=(d->box.w-32-((int)count-1)*6)/(int)count;
    if (width>available) width=available;
    int total=(int)count*width+((int)count-1)*6, x=d->box.x+d->box.w-16-total;
    for (unsigned i=0;i<count;i++) d->items[i].box=(struct du_rect){x+(int)i*(width+6),y,width,BTN_H};
}

static int body_y(const struct du_dialog *d) { return d->box.y + 3 + TITLE_H; }

/* Shared with commdlg.c. */
struct du_widget *du_dialog_item(struct du_ui *u, unsigned i, enum du_kind kind, int id, const char *text)
{ return item(&u->dialog, i, kind, id, text); }
int du_dialog_begin(struct du_ui *u, enum du_dialog_kind kind, int id, const char *title, const char *text)
{ return begin(u, kind, id, title, text); }
void du_dialog_place(struct du_ui *u, int w, int h) { place(u, w, h); }
void du_dialog_damage(struct du_ui *u) { dialog_damage(u); }
int du_dialog_body_y(const struct du_dialog *d) { return body_y(d); }

int du_message(struct du_ui *u, int id, const char *title, const char *text, int icon,
               const char *const *buttons, unsigned count, int def, int cancel)
{
    const char *ok[1]; ok[0] = _("&OK");
    if (!buttons || !count) { buttons = ok; count = 1; }
    if (count > 4) count = 4;
    int refused = begin(u, DU_DLG_MESSAGE, id, title, text);
    if (refused < 0) return DU_DIALOG_REFUSED;
    struct du_dialog *d = &u->dialog;
    d->icon = icon; d->buttons = count;
    if (u->sound && !refused) u->sound(u->sound_ctx,du_message_sound(icon));
    d->cancel = cancel >= 0 && (unsigned)cancel < count ? cancel : (int)count - 1;
    d->focus = def >= 0 && (unsigned)def < count ? def : 0;
    for (unsigned i = 0; i < count; i++) {
        /* Existing callers with plain English labels get mnemonics too. */
        char label[DU_TEXT_MAX];
        if (!strchr(buttons[i],'&')) snprintf(label,sizeof(label),"&%s",buttons[i]);
        else snprintf(label,sizeof(label),"%s",buttons[i]);
        item(d, i, DU_BUTTON, ID_BUTTON - (int)i, label)->def = (int)i == d->focus;
    }
    int limit=u->dialog_owned ? 480 : u->canvas.width-8;
    int w,h; du_message_size(d->text,icon,count,limit,&w,&h);
    int button_width=BTN_W;
    for(unsigned i=0;i<count;i++) {
        int need=du_label_width(d->items[i].text)+20;
        if(button_width<need)button_width=need;
    }
    int row_width=(int)count*button_width+((int)count-1)*6+32;
    if(row_width>limit)row_width=limit;
    if(w<row_width)w=row_width;
    place(u, w, DESK_FRAME_TITLE + h + 3);
    button_row(d, count, d->box.y + d->box.h - 3 - 10 - BTN_H);
    return refused ? DU_DIALOG_REFUSED : 0;
}

/* fx-rtfm round 4: a message box that is a program's only window. */
int du_message_client_size(const char *title, const char *text, int icon, const char *const *buttons, unsigned count,
                           int *width, int *height)
{
    struct du_ui *u = calloc(1, sizeof(*u));
    uint32_t pixel = 0;
    if (!u) return -1;
    du_init(u, &pixel, 1, 1);
    u->dialog_owned = 1;   /* the owned-window placement: box = {-border, -title, w, h} */
    du_message(u, 1, title ? title : "", text ? text : "", icon, buttons, count, 0, 0);
    *width = u->dialog.box.w - 2 * DESK_FRAME_BORDER;
    *height = u->dialog.box.h - DESK_FRAME_TITLE - DESK_FRAME_BORDER;
    du_dialog_close_all(u); free(u);
    return 0;
}
void du_message_main(struct du_ui *u, int id, const char *title, const char *text, int icon,
                     const char *const *buttons, unsigned count, int def, int cancel)
{
    u->dialog_owned = 1;   /* placed as in its own window: the client area is the canvas */
    du_message(u, id, title, text, icon, buttons, count, def, cancel);
    u->dialog_owned = 0;   /* drawn and driven inside this window; its frame lies outside the canvas */
    u->dirty = 1;
}

/* fx-nestdlg: a message box owned by the current dialog (MessageBox with
 * the dialog as hWnd: PSN_KILLACTIVE and PSN_APPLY handlers "display a
 * message box to explain the problem"). The dialog stays below, disabled,
 * with its state and focus; the answer is the toolkit's (no DU_EV_DIALOG). */
static void alert_result(struct du_ui *u, int index, const char *text, void *ctx)
{ (void)u; (void)index; (void)text; (void)ctx; }
int du_dialog_alert(struct du_ui *u, int icon, const char *title, const char *text)
{
    char shown[sizeof(u->dialog.title)];
    snprintf(shown, sizeof(shown), "%s", title ? title : u->dialog.kind ? u->dialog.title : "");
    unsigned parent = u->dialog.serial;
    int owned = u->dialog.kind != 0;
    if (owned && (u->dialog_parked || u->dialog_depth >= DU_DIALOG_DEPTH)) {   /* no room: never replace the dialog it explains */
        if (u->sound && !u->dialog_parked) u->sound(u->sound_ctx, du_message_sound(icon));   /* a refused dialog's scratch beeped already */
        return -1;
    }
    if (owned) du_dialog_nest(u);
    if (du_message(u, ID_ALERT, shown, text, icon, NULL, 0, 0, 0) < 0) return -1;
    if (!owned || (u->dialog_depth && u->dialog_stack[u->dialog_depth - 1]->dialog.serial == parent))
        u->dialog.on_result = alert_result;
    return 0;
}

int du_dialog_problem(struct du_ui *u, int icon, const char *format, ...)
{
    char text[DU_DIALOG_TEXT]; va_list ap;
    va_start(ap, format); vsnprintf(text, sizeof(text), format, ap); va_end(ap);
    du_dialog_alert(u, icon, NULL, text);
    return 1;
}

int du_input_box(struct du_ui *u, int id, const char *title, const char *prompt, const char *initial)
{
    int refused = begin(u, DU_DLG_INPUT, id, title, prompt);
    if (refused < 0) return DU_DIALOG_REFUSED;
    if (u->sound && !refused) u->sound(u->sound_ctx,SOUND_QUESTION);
    struct du_dialog *d = &u->dialog;
    d->buttons = 2; d->cancel = 1; d->focus = 2;
    item(d, 0, DU_BUTTON, ID_BUTTON, "OK"); item(d, 1, DU_BUTTON, ID_BUTTON - 1, _("Cancel"));
    struct du_widget *e = item(d, 2, DU_EDIT, ID_EDIT, initial);
    e->anchor = 0;
    int tw, lines; measure(d->text, &tw, &lines);
    int w = tw + 30; if (w < 340) w = 340;
    place(u, w, 3 + TITLE_H + 12 + lines * LINE_H + 6 + 22 + 16 + BTN_H + 10 + 3);
    e->box = (struct du_rect){d->box.x + 14, body_y(d) + 12 + lines * LINE_H + 6, d->box.w - 28, 22};
    button_row(d, 2, d->box.y + d->box.h - 3 - 10 - BTN_H);
    return refused ? DU_DIALOG_REFUSED : 0;
}

/* fx-nestdlg: a progress window below the current dialog (an error or a
 * Replace prompt it raised, owned by it as Explorer's copy errors are owned
 * by its progress window) keeps its place and size; its text and bar change
 * in place and its window (or, inside the window, the stack) is painted
 * again. The prompt stays current. */
static int progress_below(struct du_ui *u, int id, const char *title, const char *text, unsigned value, unsigned total)
{
    if (u->dialog.kind == DU_DLG_PROGRESS && u->dialog.id == id) return 0;
    for (unsigned k = u->dialog_depth; k-- > 0;) {
        struct du_dialog_level *l = u->dialog_stack[k];
        struct du_dialog *d = &l->dialog;
        if (d->kind != DU_DLG_PROGRESS || d->id != id || d->sheet) continue;
        int changed = d->progress != value || d->progress_total != total ||
            (title && strncmp(d->title, title, sizeof(d->title) - 1)) || (text && strncmp(d->text, text, sizeof(d->text) - 1));
        if (!changed) return 1;
        if (title) snprintf(d->title, sizeof(d->title), "%s", title);
        if (text) snprintf(d->text, sizeof(d->text), "%s", text);
        d->progress = value; d->progress_total = total;
        d->items[1].value = (int)(value > 0x7fffffffu ? 0x7fffffffu : value);
        d->items[1].total = (int)(total > 0x7fffffffu ? 0x7fffffffu : total);
        l->dirty = 1;
        if (!u->dialog_owned && u->dirty != 1) u->dirty = 1;   /* in the window: the stack is drawn again whole */
        return 1;
    }
    return 0;
}

int du_progress(struct du_ui *u, int id, const char *title, const char *text, unsigned value, unsigned total)
{
    if (!u->dialog_parked && progress_below(u, id, title, text, value, total)) return 0;
    int refused = u->dialog_parked != NULL;
    struct du_dialog *d = &u->dialog;
    int fresh = d->kind != DU_DLG_PROGRESS || d->id != id;
    /* fx-chunked: an indeterminate bar (total 0) is drawn without a phase
     * (draw_progress), so an unchanged call changes no pixel. Treating every
     * such call as a change repainted the whole dialog, and presented the
     * browser's full canvas, on every UI turn of a download of unknown
     * length (chunked HTTP): one repaint per TLS record. */
    int changed = fresh || d->progress != value || d->progress_total != total ||
        (title && strncmp(d->title,title,sizeof(d->title)-1)) ||
        (text && strncmp(d->text,text,sizeof(d->text)-1));
    if (fresh) {
        refused = begin(u, DU_DLG_PROGRESS, id, title, text);
        if (refused < 0) return DU_DIALOG_REFUSED;
        d->buttons = 1; d->cancel = 0; d->focus = 0;
        item(d, 0, DU_BUTTON, ID_BUTTON, _("Cancel"));
        item(d, 1, DU_PROGRESS, ID_BAR, "");
        place(u, 360, 3 + TITLE_H + 12 + 3 * LINE_H + 8 + 16 + 14 + BTN_H + 10 + 3);
        d->items[1].box = (struct du_rect){d->box.x + 14, body_y(d) + 12 + 3 * LINE_H + 8, d->box.w - 28, 16};
        d->items[0].box = (struct du_rect){d->box.x + d->box.w - 3 - 14 - BTN_W, d->box.y + d->box.h - 3 - 10 - BTN_H, BTN_W, BTN_H};
    }
    if (title) snprintf(d->title, sizeof(d->title), "%s", title);
    if (text) snprintf(d->text, sizeof(d->text), "%s", text);
    int tw, lines; measure(d->text, &tw, &lines);
    if (lines < 3) lines = 3;
    int height = 3 + TITLE_H + 12 + lines * LINE_H + 8 + 16 + 14 + BTN_H + 10 + 3;
    if (!u->dialog_owned && height > u->canvas.height - 8) height = u->canvas.height - 8;
    if (fresh || d->box.h != height) {
        place(u, lines > 3 ? 460 : 360, height);
        d->items[1].box = (struct du_rect){d->box.x + 14, d->box.y + d->box.h - 3 - 10 - BTN_H - 14 - 16, d->box.w - 28, 16};
        d->items[0].box = (struct du_rect){d->box.x + d->box.w - 3 - 14 - BTN_W, d->box.y + d->box.h - 3 - 10 - BTN_H, BTN_W, BTN_H};
        dialog_damage(u);
    }
    d->progress = value; d->progress_total = total;
    d->items[1].value = (int)(value > 0x7fffffffu ? 0x7fffffffu : value);
    d->items[1].total = (int)(total > 0x7fffffffu ? 0x7fffffffu : total);
    /* Keep full invalidation and merge any pending bounded repaint. */
    if (refused) return DU_DIALOG_REFUSED;
    if (changed && u->dialog_owned) u->dialog_dirty = 1;
    else if (changed) {
        if (!u->dirty) u->dirty = 2;
        else if (u->dirty==3) du_invalidate(u,d->box);
    }
    return 0;
}

/* ---- file dialogs ---- */
/* Truncating copy: names longer than the field are cut, never refused. */
static void copy_str(char *dst, size_t size, const char *src)
{
    size_t n = strlen(src);
    if (n >= size) n = size - 1;
    memcpy(dst, src, n); dst[n] = 0;
}
static unsigned fold(unsigned c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int name_cmp(const struct du_file_item *a, const struct du_file_item *b)
{
    if (a->directory != b->directory) return a->directory ? -1 : 1;
    const char *x = a->name, *y = b->name;
    while (*x && fold((unsigned char)*x) == fold((unsigned char)*y)) { x++; y++; }
    int r = (int)fold((unsigned char)*x) - (int)fold((unsigned char)*y);
    return r ? r : strcmp(a->name, b->name);
}

int du_posix_lister(void *ctx, const char *path, struct du_file_entry *out, unsigned capacity, unsigned *count)
{
    (void)ctx; *count = 0;
    DIR *dir = opendir(path);
    if (!dir) return -errno;
    struct dirent *e;
    while ((e = readdir(dir)) && *count < capacity) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) >= sizeof(out->name)) continue;
        char full[DU_TEXT_MAX]; struct stat st;
        if (snprintf(full, sizeof(full), "%s%s%s", path, path[strlen(path) - 1] == '/' ? "" : "/", e->d_name) >= (int)sizeof(full)) continue;
        if (stat(full, &st)) continue;
        struct du_file_entry *f = &out[(*count)++];
        snprintf(f->name, sizeof(f->name), "%s", e->d_name);
        f->directory = S_ISDIR(st.st_mode); f->size = (uint64_t)st.st_size;
        f->attributes = 0;   /* round 4: read by du_folder_view_filter only when the view hides something */
    }
    closedir(dir);
    return 0;
}

/* fx-bigfolders round 2: the directory behind du_posix_list_each and the dialogs' progressive fill, read an entry at a
 * time. Host tests give a directory of their own (internal.h du_dir_reader_test), with CiukiOS's entry metadata. */
const struct du_dir_reader *du_dir_reader_test;
void *du_dir_open(const char *path, int *error)
{
    if (du_dir_reader_test) return du_dir_reader_test->open(path, error);
    DIR *dir = opendir(path);
    if (!dir) *error = errno ? -errno : -ENOENT;
    return dir;
}
void du_dir_close(void *dir)
{
    if (!dir) return;
    if (du_dir_reader_test) du_dir_reader_test->close(dir); else closedir(dir);
}
/* The next entry of path's open directory into *f: 1, or 0 at the end. full: DU_TEXT_MAX bytes of scratch. */
int du_dir_next(void *dir, const char *path, struct du_file_entry *f, char *full)
{
    if (du_dir_reader_test) return du_dir_reader_test->next(dir, f);
    size_t n = strlen(path); const char *slash = n && path[n - 1] == '/' ? "" : "/";
    struct dirent *e;
    while ((e = readdir(dir))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) >= sizeof(f->name)) continue;
#if defined(CIUKI_DIRENT_METADATA)
        /* CiukiOS's directory entries carry the type, size and Windows attributes (as Files' listing reads them):
         * no stat and no attribute query per entry (two path walks each, 100,000 for a 50,000-entry folder). A
         * kernel view (a folder shortcut such as /Documents) and an unknown type are still resolved by stat. */
        if ((e->d_type == DT_DIR || e->d_type == DT_REG) && !(e->d_flags & CIUKI_DIRENT_VIEW)) {
            snprintf(f->name, sizeof(f->name), "%s", e->d_name);
            f->directory = e->d_type == DT_DIR; f->size = (uint64_t)e->d_size;
            f->attributes = (uint32_t)e->d_attributes | DU_FILE_ATTR_KNOWN;
            return 1;
        }
#endif
        struct stat st;
        if (snprintf(full, DU_TEXT_MAX, "%s%s%s", path, slash, e->d_name) >= DU_TEXT_MAX || stat(full, &st)) continue;
        snprintf(f->name, sizeof(f->name), "%s", e->d_name);
        f->directory = S_ISDIR(st.st_mode); f->size = (uint64_t)st.st_size;
        f->attributes = 0;   /* read by the Folder Options filter only when the view hides something */
        return 1;
    }
    return 0;
}
/* fx-bigfolders: du_posix_lister without a fixed array (deskui.h du_lister_each). */
int du_posix_list_each(void *ctx, const char *path, du_file_emit emit, void *sink)
{
    (void)ctx;
    int r = 0;
    void *dir = du_dir_open(path, &r);
    if (!dir) return r;
    struct du_file_entry *f = malloc(sizeof(*f)); char *full = malloc(DU_TEXT_MAX);
    r = f && full ? 0 : -ENOMEM;
    while (!r && du_dir_next(dir, path, f, full)) r = emit(sink, f);
    du_dir_close(dir); free(f); free(full);
    return r;
}
const char *du_names_put(struct du_name_chunk **pool, const char *text)
{
    size_t n = strlen(text) + 1;
    struct du_name_chunk *c = *pool;
    if (!c || c->size - c->used < n) {
        size_t size = c && c->size < 65536 ? c->size * 2 : c ? 65536 : 2048;
        if (size < n) size = n;
        if (!(c = malloc(sizeof(*c) + size))) return NULL;
        c->next = *pool; c->used = 0; c->size = size; *pool = c;
    }
    char *at = c->text + c->used; memcpy(at, text, n); c->used += n;
    return at;
}
void du_names_free(struct du_name_chunk **pool)
{
    for (struct du_name_chunk *c = *pool, *next; c; c = next) { next = c->next; free(c); }
    *pool = NULL;
}
void du_file_list_free(struct du_file_list *l) { free(l->v); du_names_free(&l->names); memset(l, 0, sizeof(*l)); }
static int file_list_emit(void *sink, const struct du_file_entry *e)
{
    struct du_file_list *l = sink;
    if (l->count >= DU_FILE_LIST_MAX) return -E2BIG;
    if (l->count == l->capacity) {
        unsigned cap = l->capacity ? l->capacity * 2 : 256;
        struct du_file_item *v = realloc(l->v, (size_t)cap * sizeof(*v));
        if (!v) return -ENOMEM;
        l->v = v; l->capacity = cap;
    }
    const char *name = du_names_put(&l->names, e->name);
    if (!name) return -ENOMEM;
    l->v[l->count++] = (struct du_file_item){name, e->directory, e->size, e->attributes};
    return 0;
}
int du_file_list_read(du_lister lister, du_lister_each each, void *ctx, const char *path, struct du_file_list *out)
{
    memset(out, 0, sizeof(*out));
    if (!each && (!lister || lister == du_posix_lister)) each = du_posix_list_each;
    int r = 0;
    if (each) r = each(ctx, path, file_list_emit, out);
    else for (unsigned capacity = DU_FILE_ENTRIES;;) {
        /* a fixed-buffer lister fills the array it is given: ask again with a larger one */
        struct du_file_entry *buffer = calloc(capacity, sizeof(*buffer));
        if (!buffer) { r = -ENOMEM; break; }
        unsigned count = 0; r = lister(ctx, path, buffer, capacity, &count);
        if (!r && count >= capacity && capacity < DU_FILE_LEGACY_MAX) {
            free(buffer); capacity = capacity * 4 > DU_FILE_LEGACY_MAX ? DU_FILE_LEGACY_MAX : capacity * 4; continue;
        }
        for (unsigned i = 0; !r && i < count && i < capacity; i++) r = file_list_emit(out, &buffer[i]);
        free(buffer); break;
    }
    if (r) du_file_list_free(out);
    return r;
}

/* fx-sshchk round 4 decision 5: the dialogs follow Folder Options.
 * Microsoft, OPENFILENAMEA (commdlg.h), Flags: "OFN_FORCESHOWHIDDEN Forces
 * the showing of system and hidden files, thus overriding the user setting
 * to show or not show hidden files. However, a file that is marked both
 * system and hidden is not shown." (https://learn.microsoft.com/en-us/
 * windows/win32/api/commdlg/ns-commdlg-openfilenamea): without it Open and
 * Save As list a folder by the user's Explorer settings, the
 * SHELLFLAGSTATE fShowAllObjects / fShowSysFiles pair that Folder Options
 * writes (https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/
 * ns-shlobj_core-shellflagstate), read here at each dialog's start as the
 * shell view reads the settings when it is created. Round 5: from the
 * registry, Explorer\Advanced Hidden/ShowSuperHidden; the files.view copy
 * (apps/files/transfer.c view_read: "CiukiFilesView1\n" then show_hidden,
 * hide_system, ... as digits) only before its migration. */
static const char du_view_header[] = "CiukiFilesView1\n";
/* 0 read, 1 absent or not a Folder Options file. */
static int view_file(const char *path, struct du_folder_view *v, int *plain)
{
    if (!path) return 1;
    FILE *file = fopen(path, "rb");
    if (!file) return 1;
    char text[64]; size_t used = fread(text, 1, sizeof(text), file);
    fclose(file);
    size_t at = sizeof(du_view_header) - 1;
    if ((used != at + 5 && used != at + 7 && used != at + 8 && used != at + 9) || memcmp(text, du_view_header, at) || text[used - 1] != '\n') return 1;
    for (size_t k = at; k < used - 1; k++) if (text[k] != '0' && text[k] != '1') return 1;
    if (used >= at + 8 && text[at + 6] != '1') return 1;
    if (plain && used==at+9) *plain=text[at+7]-'0';
    v->show_hidden = text[at] - '0'; v->hide_system = text[at + 1] - '0';
    if (used < at + 8) v->hide_system = desk_explorer_legacy_hide_system(v->show_hidden, v->hide_system);
    return 0;
}
uint32_t (*du_registry_exchange)(const void *, uint32_t, void *, uint32_t, uint32_t *);
/* DESK_SETTING_CHANGED counts per section (protocol.h DESK_SETTING_*;
 * desk_parse admits 1..DESK_SETTING_LAST only) and the last SHELLSTATE
 * value. Kept here, beside their reader, so that every program and test
 * linking the dialogs links them; client.c's window loop feeds them. */
_Static_assert(DU_SETTING_SHELLSTATE == DESK_SETTING_SHELLSTATE, "setting sections");
_Static_assert(DU_SETTING_INTL == DESK_SETTING_INTL, "setting sections");
_Static_assert(DU_SETTING_ENVIRONMENT == DESK_SETTING_ENVIRONMENT, "setting sections");
_Static_assert(DU_SETTING_POLICY == DESK_SETTING_POLICY, "setting sections");
_Static_assert(DU_SETTING_METRICS == DESK_SETTING_METRICS, "setting sections");
_Static_assert(DU_SETTING_COLORS == DESK_SETTING_COLORS, "setting sections");
_Static_assert(DU_SETTING_SPI == DESK_SETTING_SPI, "setting sections");
_Static_assert(DESK_SETTING_LAST == 7u, "setting sections");
static unsigned du_settings_changed[DESK_SETTING_LAST + 1];
static unsigned du_shell_state;   /* DESK_SHELLSTATE_* bits the desktop sent; 0 before the first */
static unsigned du_shell_state_records;   /* fx-uiperf round 2: du_shell_state_serial */
void du_setting_note(unsigned section, unsigned flags, unsigned value)
{
    if (!section || section > DESK_SETTING_LAST) return;
    if (section == DESK_SETTING_SHELLSTATE) {
        __atomic_store_n(&du_shell_state, value, __ATOMIC_RELEASE);
        __atomic_add_fetch(&du_shell_state_records, 1u, __ATOMIC_RELEASE);
    }
    if (flags & DESK_SETTING_NOTIFY) __atomic_add_fetch(&du_settings_changed[section], 1u, __ATOMIC_RELEASE);
}
unsigned du_setting_generation(unsigned section)
{ return section && section <= DESK_SETTING_LAST ? __atomic_load_n(&du_settings_changed[section], __ATOMIC_ACQUIRE) : 0; }
unsigned du_shell_state_bits(void) { return __atomic_load_n(&du_shell_state, __ATOMIC_ACQUIRE); }
unsigned du_shell_state_serial(void) { return __atomic_load_n(&du_shell_state_records, __ATOMIC_ACQUIRE); }
/* fx-sshchk round 5: the registry is the store (apps/desktop/explorer_settings.h).
 * A process with a registry transport reads it; any other gets the values
 * the desktop read from it (DESK_SETTING_CHANGED, sent to every new window
 * and after each change). files.view is read only while neither has them
 * (before Files migrated it, or with no desktop). */
void du_folder_view_read(struct du_folder_view *v)
{
    v->show_hidden = 0; v->hide_system = 1;   /* Files' defaults (fm_init), Windows' */
    if (du_registry_exchange) {
        struct desk_explorer_view view = DESK_EXPLORER_VIEW_DEFAULTS;
        if (!desk_explorer_view_read(du_registry_exchange, &view)) {
            v->show_hidden = view.show_hidden; v->hide_system = view.hide_system;
            return;
        }
    }
    unsigned bits = du_shell_state_bits();
    if (bits & DESK_SHELLSTATE_KNOWN) {
        v->show_hidden = !!(bits & DESK_SHELLSTATE_SHOW_HIDDEN); v->hide_system = !!(bits & DESK_SHELLSTATE_HIDE_SYSTEM);
        return;
    }
    char path[DU_TEXT_MAX];
    if (!view_file(desk_session_path(path, sizeof(path), "files.view"), v, NULL)) return;
    (void)view_file(desk_session_legacy(path, sizeof(path), "files.view"), v, NULL);   /* the copy an earlier release wrote */
}
int du_plain_ntfs_read(void)
{
    struct desk_explorer_view view=DESK_EXPLORER_VIEW_DEFAULTS;
    if (du_registry_exchange && !desk_explorer_view_read(du_registry_exchange,&view)) return !view.show_comp_color;
    unsigned bits=du_shell_state_bits();
    if (bits & DESK_SHELLSTATE_KNOWN) return !!(bits & DESK_SHELLSTATE_PLAIN_NTFS);
    int plain=0; char path[DU_TEXT_MAX]; struct du_folder_view ignored;
    if (view_file(desk_session_path(path,sizeof(path),"files.view"),&ignored,&plain))
        (void)view_file(desk_session_legacy(path,sizeof(path),"files.view"),&ignored,&plain);
    return plain;
}
/* The Windows attribute bits of a native path, DU_FILE_ATTR_KNOWN set; 0
 * when it cannot be read (then nothing is hidden on its account). */
static uint32_t native_attributes(const char *path)
{
#ifdef DU_NATIVE_ATTRIBUTES
    struct ciuki_file_info info;
    if (!ciuki_file_info_get(path, &info)) return info.attributes | DU_FILE_ATTR_KNOWN;
    return 0;
#else
    struct stat st;   /* the host build's mapping (apps/files/vfs.c): read-only only */
    return stat(path, &st) ? 0 : ((st.st_mode & 0200) ? 0u : DU_FILE_ATTR_READONLY) | DU_FILE_ATTR_KNOWN;
#endif
}
int du_folder_view_hides(const struct du_folder_view *v, int force, const char *folder, const char *name, uint32_t *attributes)
{
    int show_hidden = force || v->show_hidden, hide_system = force || v->hide_system;
    if (!folder || (show_hidden && !hide_system)) return 0;
    uint32_t a = *attributes;
    if (!(a & DU_FILE_ATTR_KNOWN) && folder[0] == '/') {
        char full[DU_TEXT_MAX];
        size_t n = strlen(folder);
        if (snprintf(full, sizeof(full), "%s%s%s", folder, n && folder[n - 1] == '/' ? "" : "/", name) < (int)sizeof(full))
            a = native_attributes(full);
        *attributes = a;   /* asked once per listing */
    }
    if (desk_system_folder(folder, name)) a |= DU_FILE_ATTR_HIDDEN | DU_FILE_ATTR_SYSTEM;
    return desk_view_hides(a & (DU_FILE_ATTR_HIDDEN | DU_FILE_ATTR_SYSTEM), show_hidden, hide_system);
}
unsigned du_folder_view_filter(const struct du_folder_view *v, int force, const char *folder,
                               struct du_file_entry *entries, unsigned count)
{
    /* OFN_FORCESHOWHIDDEN shows hidden items but never hidden system ones
     * (Microsoft OPENFILENAME), whatever the settings. */
    int show_hidden = force || v->show_hidden, hide_system = force || v->hide_system;
    if (!folder || !entries || (show_hidden && !hide_system)) return count;   /* such a view hides nothing */
    unsigned kept = 0;
    for (unsigned i = 0; i < count; i++) {
        uint32_t a = entries[i].attributes;
        if (!(a & DU_FILE_ATTR_KNOWN) && folder[0] == '/') {
            char full[DU_TEXT_MAX];
            size_t n = strlen(folder);
            if (snprintf(full, sizeof(full), "%s%s%s", folder, n && folder[n - 1] == '/' ? "" : "/", entries[i].name) < (int)sizeof(full))
                a = native_attributes(full);
            entries[i].attributes = a;   /* asked once per listing */
        }
        if (desk_system_folder(folder, entries[i].name)) a |= DU_FILE_ATTR_HIDDEN | DU_FILE_ATTR_SYSTEM;
        if (desk_view_hides(a & (DU_FILE_ATTR_HIDDEN | DU_FILE_ATTR_SYSTEM), show_hidden, hide_system)) continue;
        if (kept != i) entries[kept] = entries[i];
        kept++;
    }
    return kept;
}

static int posix_mkdir(void *ctx, const char *path)
{ (void)ctx; return mkdir(path, 0777) ? -errno : 0; }

/* ---- wildcard patterns (OPENFILENAME filter strings) ---- */
static int wild(const char *p, const char *pe, const char *s)
{
    const char *star = NULL, *mark = NULL;
    while (*s) {
        if (p < pe && *p == '*') { star = p++; mark = s; }
        else if (p < pe && (*p == '?' || fold((unsigned char)*p) == fold((unsigned char)*s))) { p++; s++; }
        else if (star) { p = star + 1; s = ++mark; }
        else return 0;
    }
    while (p < pe && *p == '*') p++;
    return p == pe;
}

int du_pattern_match(const char *patterns, const char *name)
{
    if (!patterns || !patterns[0]) return 1;
    for (const char *p = patterns; *p;) {
        while (*p == ' ' || *p == ';') p++;
        const char *end = p; while (*end && *end != ';') end++;
        const char *trim = end; while (trim > p && trim[-1] == ' ') trim--;
        if (trim > p && (trim - p == 3 && !memcmp(p, "*.*", 3) ? 1 : wild(p, trim, name))) return 1;   /* *.* is every name, with or without a dot */
        p = end;
    }
    return 0;
}

static const char *base_name(const char *path)
{ const char *slash = strrchr(path, '/'); return slash ? slash + 1 : path; }
static int has_extension(const char *name) { return strrchr(base_name(name), '.') != NULL; }

#define FILTER_MAX 12
#define FILE_TEXT_RING 256u   /* more rows than any list page shows */
#define FILE_EAGER_ROWS 64u   /* rows formatted at once (the first page) */
#define LOOK_MAX (PLACE_MAX + DU_TEXT_MAX / 2 + 2)
enum { LOOK_DESKTOP = -1, LOOK_COMPUTER = -2, LOOK_ROOT = -3, LOOK_ANCESTOR = -4 };
/* fx-bigfolders round 2: a folder is read progressively. navigate reads FILL_FIRST entries and shows them at once
 * (sorted, filtered: the first rows); each tick of the toolkit (du_dialog_tick, whose deadline is "now" while a folder
 * is being read) then reads FILL_STEP more, and the list is shown again at FILL_GROWTH times the entries and when the
 * folder ends, Files' policy for its partial listings (apps/files/app.c scan_progress: 2,048, then x8). A folder up to
 * FILL_FIRST entries is complete when navigate returns, as before. The dialog stays in the caller's thread (listers
 * and dialog callbacks are the application's and are not asked to be thread-safe): the default lister's directory is
 * read a batch at a time (dir_next); a custom lister (du_lister_each, du_lister) is one call by contract, so its
 * entries are taken in that call and only filtered, sorted and shown in batches. Entries read are kept as sorted runs
 * merged pairwise (a run at least twice the next), so no tick sorts the whole folder. A refresh of the shown folder
 * (F5, an item action) keeps the listed rows until the new listing is complete. Windows' common dialog fills its
 * shell view in one synchronous enumeration (Wine dlls/shell32/shlview.c ShellView_FillList: IEnumIDList_Next one
 * item at a time, LVM_INSERTITEM, one sort at the end); the progressive fill is CiukiOS's, as in Files.
 * fx-bigfolders round 4: no turn works on the whole folder. The runs are merged by a resumable merge of at most
 * FILL_MERGE_UNITS comparisons per turn (the reading goes on meanwhile); a list is shown once the runs are one: its
 * rows (filter, selection carried by a walk of the old rows in the same order) are made ROWS_STEP entries per turn into
 * new arrays while the old rows stay shown, and the next turn swaps them in (struct rows_job). A changed pattern or
 * file type rebuilds the rows the same way. Up to ROWS_SYNC entries everything happens at once, as before. Windows'
 * owner-data list view leaves the order and the items to its owner (learn.microsoft.com, List-View Controls Overview,
 * "Virtual List-View Style"). */
#define FILL_FIRST 2048u
#define FILL_STEP 512u
#define FILL_GROWTH 8u
#define FILL_RUNS 32u
#define FILL_MERGE_UNITS 4096u
#define ROWS_STEP 2048u
#define ROWS_SYNC 4096u
enum { JOB_FILTER = 1, JOB_PARTIAL, JOB_FINAL };
struct file_fill {
    int active;                     /* a folder is being read */
    int refresh, staged;            /* the listed rows stay until the end; all entries are in acc already */
    void *dir;                      /* the default lister's open directory */
    char *path, *only;              /* the folder; refresh: the one name to select at the end (NULL: the selection) */
    struct du_file_list acc;        /* [0, kept): read and not hidden, as sorted runs; staged: [next, count) to do */
    unsigned kept, next, listed;
    unsigned runs[FILL_RUNS], run_count;
    unsigned publish_at, published; /* entries at the next partial list; partial lists shown */
    int ended, publish;             /* round 4: all read; a list to show once the runs are one (JOB_PARTIAL/FINAL) */
    struct { int active; unsigned run, start, i, j; struct du_file_item *aside; } merge;   /* runs[run] + runs[run + 1] */
    struct du_file_entry *entry; char *full;   /* dir_next's record and scratch */
};
struct file_state {
    unsigned flags;
    struct du_file_result *result;
    int anchor, selection_input;
    char default_ext[4];
    struct { char label[72], pattern[96]; } filters[FILTER_MAX];
    unsigned filter_count;
    int filter;
    struct du_item type_rows[FILTER_MAX];
    char typed[96];                        /* a pattern typed in the name box: the filter until the folder or type changes */
    /* fx-bigfolders: list row -> entry for any number of rows; the Size and Type texts of the rows the list shows
     * (FILE_TEXT_RING slots, row r in slot r % FILE_TEXT_RING; `row` is r + 1, 0 none), formatted when the list draws
     * a row (file_row_shown, LVN_GETDISPINFO style) instead of two arrays of fixed rows. */
    unsigned *map, map_capacity, shown;
    uint8_t *tints; int plain_ntfs;
    struct { unsigned row; char size[24], kind[16]; } texts[FILE_TEXT_RING];
    du_mkdir_fn make_dir; void *make_dir_ctx;
    du_rename_fn rename_item; du_remove_fn remove_item; void *operation_ctx;
    struct du_menu_item menu[8];           /* the picker item/background menu */
    char action_name[DU_TEXT_MAX];         /* stable identity across prompts/refresh */
    int action_directory; uint64_t action_size;
    char pending[DU_TEXT_MAX];             /* the path accepted (or being confirmed) */
    char network_retry[DU_TEXT_MAX];       /* kept by the picker below its password sheet */
    char sub_text[320]; int sub_icon;
    struct du_item look_rows[LOOK_MAX];    /* Desktop > My Computer > drives > current ancestors */
    struct { int place; unsigned end; } look_target[LOOK_MAX];
    char look_names[DU_TEXT_MAX], desktop[128];
    unsigned drive_place[26];              /* My Computer list row -> live Places entry */
    unsigned look_count;
    int panel_dx, panel_dy, panel_w, panel_h;
    struct du_folder_view view;            /* fx-sshchk round 4: the user's Folder Options at the dialog's start */
    unsigned view_hid;                     /* entries of the current folder they hide */
    char title[96];
    /* fx-owned-dialogs-2: a prompt or message waiting to open as a dialog
     * owned by the file dialog (the Save As overwrite prompt, OFN_*PROMPT
     * and the error messages are MessageBoxes owned by it in Windows 98). */
    int deferred, sub_window; char deferred_edit[DU_TEXT_MAX];
    struct file_fill fill;
    /* fx-bigfolders round 4: the rows being rebuilt in turns. Source: the listed entries (JOB_FILTER) or the fill's
     * single sorted run (JOB_PARTIAL: copied as the shown entries; JOB_FINAL: taken). sel_gen: the user's selection
     * changes; one during the job starts its rows again. */
    struct rows_job {
        int active, mode, swap, carry, by_name;
        unsigned sel_gen, at, n, old_at, count, cap;
        unsigned *map; struct du_item *rows; struct du_file_item *entries;
        int first_selected, last_selected, widest;   /* widest: of the rows' labels (du_list_labels_widest) */
        unsigned *marked, marked_count, marked_cap;   /* the new rows marked selected (a single selection clears them) */
        int user_selected, marked_lost;               /* a single selection was made meanwhile; marked is incomplete */
    } job;
    unsigned sel_gen;
};
#define FILE_STATE(d) ((struct file_state *)(d)->state)
static int file_event(struct du_ui *, const struct du_event *);
static int file_key(struct du_ui *, unsigned);
static int file_press(struct du_ui *, int, int, int);
static void file_draw(struct du_ui *);
static int posix_rename(void *ctx, const char *a, const char *b)
{ (void)ctx; return rename(a, b) ? -errno : 0; }
static int posix_remove_tree(const char *path,unsigned depth)
{
    if (!remove(path)) return 0;
    if (errno!=ENOTEMPTY && errno!=EEXIST) return -errno;
    if (depth>=32) return -ENAMETOOLONG;
    DIR *dir=opendir(path); if (!dir) return -errno;
    char *child=malloc(DU_TEXT_MAX); int error=child ? 0 : -ENOMEM;
    struct dirent *entry;
    while (!error && (entry=readdir(dir))) {
        if (!strcmp(entry->d_name,".") || !strcmp(entry->d_name,"..")) continue;
        int n=snprintf(child,DU_TEXT_MAX,"%s/%s",path,entry->d_name);
        if (n<0 || n>=DU_TEXT_MAX) { error=-ENAMETOOLONG; break; }
        /* remove unlinks symlinks rather than following them; recursion starts
         * only after remove itself established a nonempty directory. */
        error=posix_remove_tree(child,depth+1);
    }
    free(child); if (closedir(dir) && !error) error=-errno;
    if (!error && remove(path)) error=-errno;
    return error;
}
static int posix_remove(void *ctx, const char *path)
{ (void)ctx; return posix_remove_tree(path,0); }

static void fill_close(struct file_fill *x)
{
    du_dir_close(x->dir); du_file_list_free(&x->acc);
    free(x->path); free(x->only); free(x->entry); free(x->full); free(x->merge.aside);
    memset(x, 0, sizeof(*x));
}
static void job_cancel(struct rows_job *j)
{
    free(j->map); free(j->rows); free(j->entries); free(j->marked);
    memset(j, 0, sizeof(*j));
}
static void file_free(void *state) { struct file_state *f = state; if (f) { fill_close(&f->fill); job_cancel(&f->job); free(f->map); free(f->tints); } free(state); }
static int file_filling(const struct du_dialog *d)
{ return (d->kind == DU_DLG_OPEN || d->kind == DU_DLG_SAVE) && d->state && (FILE_STATE(d)->fill.active || FILE_STATE(d)->job.active); }

static const char *active_pattern(const struct file_state *f)
{
    if (f->typed[0]) return f->typed;
    return f->filter_count && f->filter >= 0 ? f->filters[f->filter].pattern : "*.*";
}

static void file_columns(struct du_widget *list, int details)
{
    list->view = details ? DU_DETAILS : DU_LIST;
    list->column_count = 3;
    list->columns[0] = (struct du_column){_("Name"), list->box.w > 330 ? list->box.w - 200 : 130, 0};
    list->columns[1] = (struct du_column){_("Size"), 70, 1};
    list->columns[2] = (struct du_column){_("Type"), 90, 0};
}

/* fx-bigfolders: one row's Size and Type texts into its ring slot; the row that held the slot shows none until the
 * list draws it again. */
static void row_texts(struct du_dialog *d, struct file_state *f, unsigned n)
{
    unsigned slot = n % FILE_TEXT_RING;
    if (f->texts[slot].row == n + 1) return;
    unsigned old = f->texts[slot].row;
    if (old && old - 1 < f->shown && old - 1 != n) d->rows[old - 1].text[1] = d->rows[old - 1].text[2] = "";
    f->texts[slot].row = n + 1;
    const struct du_file_item *e = &d->entries[f->map[n]];
    char *size = f->texts[slot].size, *kind = f->texts[slot].kind;
    if (e->directory) { size[0] = 0; snprintf(kind, sizeof(f->texts[slot].kind), "%s", _("Folder")); }
    else {
        uint64_t kb = (e->size + 1023) / 1024;
        snprintf(size, sizeof(f->texts[slot].size), "%llu KB", (unsigned long long)(kb ? kb : (e->size ? 1 : 0)));
        const char *dot = strrchr(e->name, '.'), *ext = dot && dot[1] ? dot + 1 : NULL;
        if (ext && strlen(ext) <= 5) {
            char up[8]; size_t k = 0; for (; ext[k] && k < 5; k++) up[k] = ext[k] >= 'a' && ext[k] <= 'z' ? (char)(ext[k] - 32) : ext[k];
            up[k] = 0; snprintf(kind, sizeof(f->texts[slot].kind), _("%s File"), up);
        } else snprintf(kind, sizeof(f->texts[slot].kind), "%s", _("File"));
    }
    d->rows[n].text[1] = size; d->rows[n].text[2] = kind;
}
static void row_icons(struct du_dialog *d, struct file_state *f, unsigned n)
{
    const struct du_file_item *e = &d->entries[f->map[n]];
    struct du_item *row = &d->rows[n];
    const char *fallback = du_icon_file(e->name, e->directory, 0);
    const uint32_t *own16 = NULL, *own32 = NULL;
    if (!e->directory && du_file_icon_candidate(e->name, 0)) {
        char path[DU_TEXT_MAX];
        int k = snprintf(path, sizeof(path), "%s%s%s", d->folder,
                         d->folder[0] && d->folder[strlen(d->folder) - 1] == '/' ? "" : "/", e->name);
        if (k > 0 && (size_t)k < sizeof(path)) {
            unsigned flags = DU_FILE_ICON_DEFAULT | (du_file_icon_shortcut(e->name) ? DU_FILE_ICON_LINK : 0);
            own16 = du_file_icon_flags(path, 0, 16, flags);
            own32 = du_file_icon_flags(path, 0, 32, flags);
        }
    }
    else if (!e->directory) {   /* filesperf3: a registered type's own DefaultIcon, shared by the type */
        own16 = du_file_icon_type(e->name, 16, 0);
        own32 = du_file_icon_type(e->name, 32, 0);
    }
    row->icon16 = own16 ? own16 : du_icon_argb(fallback, 16);
    row->icon32 = own32 ? own32 : du_icon_argb(fallback, 32);
}
/* du_widget.item_shown of the file list: complete a row before the list draws it. The widget lives in its dialog (also
 * one stacked under a prompt), so the dialog is the widget's container, not u->dialog. */
static void file_row_shown(struct du_widget *w, unsigned i, void *ctx)
{
    (void)ctx;
    struct du_dialog *d = (struct du_dialog *)(void *)((char *)w - offsetof(struct du_dialog, items) - F_LIST * sizeof(struct du_widget));
    struct file_state *f = FILE_STATE(d);
    if (!f || w->items != d->rows || i >= f->shown || !d->folder[0]) return;   /* My Computer's rows are complete */
    if (!d->rows[i].icon16) row_icons(d, f, i);
    row_texts(d, f, i);
    if (w->tints) {
        uint32_t a=d->entries[f->map[i]].attributes;
        f->tints[i]=f->plain_ntfs ? DU_TINT_NONE : a & CIUKI_ATTR_ENCRYPTED ? DU_TINT_ENCRYPTED :
            a & CIUKI_ATTR_COMPRESSED ? DU_TINT_COMPRESSED : DU_TINT_NONE;
    }
}
static void job_start(struct du_ui *u, int mode);
static void job_finish(struct du_ui *u);
/* The rows of the listed entries under the current pattern, the selection cleared: at once up to ROWS_SYNC entries,
 * else in turns (round 4, struct rows_job; the old rows stay shown meanwhile). A fill's list being made starts again
 * with the new pattern. */
static void refilter(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d); struct rows_job *j = &f->job;
    if (j->active && j->mode != JOB_FILTER) {
        j->at = j->n = j->old_at = 0; j->swap = j->carry = j->by_name = 0; j->first_selected = j->last_selected = -1; j->widest = 0;
        j->marked_count = 0; j->marked_lost = 0; j->user_selected = 0;
        return;
    }
    job_start(u, JOB_FILTER);
    if (d->entry_count <= ROWS_SYNC) job_finish(u);
}

static int item_order(const void *a, const void *b) { return name_cmp(a, b); }

static int drive_place(const char *path)
{
    if (!strcmp(path, "/")) return 2;
    if (!strncmp(path, "/mnt/", 5) && path[5] >= 'a' && path[5] <= 'z' && !path[6]) return path[5] - 'a';
    return -1;
}

static int below(const char *path, const char *root)
{
    size_t n = strlen(root);
    return !strncmp(path, root, n) && (n == 1 || !path[n] || path[n] == '/');
}

static void computer_refresh(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d);
    /* fx-bigfolders: the drives replace the listed entries (compact records, names in the dialog's pool) */
    if (d->entry_capacity < 26) {
        struct du_file_item *v = realloc(d->entries, 26 * sizeof(*v));
        if (!v) { d->entry_count = 0; refilter(u); return; }
        d->entries = v; d->entry_capacity = 26;
    }
    du_names_free(&d->entry_names);
    d->entry_count = 0;
    for (int drive = 0; drive < 26; drive++) for (unsigned i = 0; i < d->places->count; i++) {
        if (drive_place(d->places->entries[i].path) != drive || d->entry_count >= 26) continue;
        const char *label = du_names_put(&d->entry_names, d->places->entries[i].label);
        if (!label) continue;
        unsigned n = d->entry_count++;
        f->drive_place[n] = i;
        d->entries[n] = (struct du_file_item){.name = label, .directory = 1};
    }
    refilter(u);
    for (unsigned i = 0; i < f->shown; i++) {
        unsigned p = f->drive_place[f->map[i]];
        d->rows[i].icon16 = d->places->rows[p].icon16;
        const char *icon = drive_place(d->places->entries[p].path) == 2 ? "drive-harddisk" : "drive-removable-media";
        if (d->rows[i].icon16 == du_icon_argb(du_icon_name("drive-optical"), 16)) icon = "drive-optical";
        if (d->rows[i].icon16 == du_icon_argb(du_icon_name("media-floppy"), 16)) icon = "media-floppy";
        d->rows[i].icon32 = du_icon_argb(du_icon_name(icon), 32);
        d->rows[i].text[2] = _("Drive");
    }
}

/* ---- progressive fill (struct file_fill) ---- */
/* Open path's listing: the default lister's directory, or all the entries of a custom lister. */
static int fill_open(const struct du_dialog *d, struct file_fill *x, const char *path)
{
    memset(x, 0, sizeof(*x));
    size_t n = strlen(path) + 1;
    if (!(x->path = malloc(n))) return -ENOMEM;
    memcpy(x->path, path, n);
    int r = 0;
    /* the toolkit's own listers (named or by default) are read from the directory, a batch at a time */
    if (d->list_each ? d->list_each == du_posix_list_each : (!d->lister || d->lister == du_posix_lister)) {
        x->entry = malloc(sizeof(*x->entry)); x->full = malloc(DU_TEXT_MAX);
        if (!x->entry || !x->full) r = -ENOMEM;
        else if (!(x->dir = du_dir_open(path, &r)) && !r) r = -ENOENT;
    } else {
        x->staged = 1;
        r = du_file_list_read(d->lister, d->list_each, d->lister_ctx, path, &x->acc);
    }
    if (r) { fill_close(x); return r; }
    x->publish_at = FILL_FIRST * FILL_GROWTH;
    return 0;
}
/* fx-bigfolders round 4: the merge of runs[r] and runs[r + 1] (adjacent in acc.v from start), resumable: the later
 * run is copied aside and the two are merged from their ends, a comparison and a move per unit; acc.v may move
 * (more entries are read meanwhile, after the runs), so positions are indices. */
static void merge_begin(struct file_fill *x, unsigned r)
{
    unsigned start = 0;
    for (unsigned k = 0; k < r; k++) start += x->runs[k];
    unsigned a = x->runs[r], b = x->runs[r + 1];
    struct du_file_item *base = x->acc.v + start;
    x->merge.active = 1; x->merge.run = r; x->merge.start = start; x->merge.i = a; x->merge.j = b;
    if (name_cmp(&base[a - 1], &base[a]) < 0) { x->merge.j = 0; return; }   /* already in order */
    if (!(x->merge.aside = malloc((size_t)b * sizeof(*x->merge.aside)))) { qsort(base, a + b, sizeof(*base), item_order); x->merge.j = 0; return; }
    memcpy(x->merge.aside, base + a, (size_t)b * sizeof(*base));
}
static void merge_end(struct file_fill *x)
{
    unsigned r = x->merge.run;
    free(x->merge.aside); x->merge.aside = NULL; x->merge.active = 0;
    x->runs[r] += x->runs[r + 1];
    memmove(&x->runs[r + 1], &x->runs[r + 2], (size_t)(x->run_count - r - 2) * sizeof(x->runs[0]));
    x->run_count--;
}
/* At most *units of merge work: the merge in progress, then the topmost pair of runs out of balance (a run less than
 * twice the next); single: down to one run (a list is to be shown). */
static void merge_service(struct file_fill *x, unsigned *units, int single)
{
    while (*units) {
        if (!x->merge.active) {
            unsigned r = x->run_count;
            if (single && x->run_count > 1) r = x->run_count - 2;
            else for (unsigned k = x->run_count; k-- > 1;) if (x->runs[k - 1] < 2 * x->runs[k]) { r = k - 1; break; }
            if (r >= x->run_count) return;
            merge_begin(x, r);
        }
        struct du_file_item *base = x->acc.v + x->merge.start, *aside = x->merge.aside;
        unsigned i = x->merge.i, j = x->merge.j, n = *units;
        while (j && n) {
            n--;
            if (i && name_cmp(&base[i - 1], &aside[j - 1]) > 0) { base[i + j - 1] = base[i - 1]; i--; }
            else { base[i + j - 1] = aside[j - 1]; j--; }
        }
        *units = n; x->merge.i = i; x->merge.j = j;
        if (!j) merge_end(x);
    }
}
/* Read up to budget entries as one more sorted run (the caller leaves room in runs): 1 when the folder ended (or
 * cannot be read further), 0 when there is more. */
static int fill_step(struct file_state *f, unsigned budget)
{
    struct file_fill *x = &f->fill;
    int force = (f->flags & DU_FILE_FORCE_SHOW_HIDDEN) != 0, end = 0;
    unsigned from = x->kept;
    while (budget--) {   /* round 4: Folder Options; a lister that does not set attributes leaves them unknown */
        if (x->staged) {
            if (x->next >= x->acc.count) { end = 1; break; }
            struct du_file_item item = x->acc.v[x->next++]; x->listed++;
            if (du_folder_view_hides(&f->view, force, x->path, item.name, &item.attributes)) continue;
            x->acc.v[x->kept++] = item;
        } else {
            if (!du_dir_next(x->dir, x->path, x->entry, x->full)) { end = 1; break; }
            x->listed++;
            if (du_folder_view_hides(&f->view, force, x->path, x->entry->name, &x->entry->attributes)) continue;
            if (file_list_emit(&x->acc, x->entry)) { end = 1; break; }   /* no memory: the entries read so far */
            x->kept = x->acc.count;
        }
    }
    if (x->staged && x->next >= x->acc.count) end = 1;
    /* A deterministic order independent of enumeration (folders first, then the name): no two names are equal. */
    if (x->kept > from) {
        if (x->kept - from > 1) qsort(x->acc.v + from, x->kept - from, sizeof(*x->acc.v), item_order);
        x->runs[x->run_count++] = x->kept - from;
    }
    return end;
}
/* ---- rows made in turns (struct rows_job) ---- */
static void job_start(struct du_ui *u, int mode)
{
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d); struct file_fill *x = &f->fill; struct rows_job *j = &f->job;
    job_cancel(j);
    j->active = 1; j->mode = mode; j->sel_gen = f->sel_gen; j->first_selected = j->last_selected = -1;
    j->count = mode == JOB_FILTER ? d->entry_count : x->kept;
    /* the rows of a partial list keep their selection, a refresh its names (x->only: that one name) */
    j->carry = mode != JOB_FILTER && x->published && !x->refresh && d->folder[0];
    j->by_name = mode != JOB_FILTER && x->refresh && d->folder[0];
    j->cap = j->count ? j->count : 1;
    j->map = malloc((size_t)j->cap * sizeof(*j->map)); j->rows = malloc((size_t)j->cap * sizeof(*j->rows));
    if (mode == JOB_PARTIAL) j->entries = malloc((size_t)j->cap * sizeof(*j->entries));
    if (j->map && j->rows && (mode != JOB_PARTIAL || j->entries)) return;
    free(j->map); free(j->rows); free(j->entries); j->map = NULL; j->rows = NULL; j->entries = NULL;
    if (mode == JOB_PARTIAL) {   /* no memory: no partial list; the fill goes on */
        j->active = 0;
        while (x->publish_at <= x->kept && x->publish_at < DU_FILE_LIST_MAX) x->publish_at *= FILL_GROWTH;
    }   /* otherwise the list ends empty */
}
static void job_mark(struct rows_job *j, unsigned r)
{
    j->rows[r].selected = 1;
    if (j->first_selected < 0) j->first_selected = (int)r;
    j->last_selected = (int)r;
    if (j->marked_count == j->marked_cap) {
        unsigned cap = j->marked_cap ? j->marked_cap * 2 : 16;
        unsigned *v = realloc(j->marked, (size_t)cap * sizeof(*v));
        if (!v) { j->marked_lost = 1; return; }
        j->marked = v; j->marked_cap = cap;
    }
    j->marked[j->marked_count++] = r;
}
/* Up to budget more entries become rows. The selection of the rows shown is carried by a walk of them, in the same
 * order (folders first, then the name), so no row is looked up. */
static void job_rows(struct du_ui *u, unsigned budget)
{
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d); struct file_fill *x = &f->fill; struct rows_job *j = &f->job;
    if (j->sel_gen != f->sel_gen) {   /* another kind of selection change: the rows again from the old ones */
        j->sel_gen = f->sel_gen; j->at = j->n = j->old_at = 0; j->swap = 0; j->first_selected = j->last_selected = -1; j->widest = 0;
        j->marked_count = 0; j->marked_lost = 0;
    }
    const struct du_file_item *src = j->mode == JOB_FILTER ? d->entries : x->acc.v;
    const char *pattern = active_pattern(f), *only = j->by_name && !j->user_selected ? x->only : NULL;
    int walk = (j->carry || j->by_name || j->user_selected) && !only, measure = j->count > ROWS_SYNC;
    unsigned end = j->count - j->at > budget ? j->at + budget : j->count;
    for (; j->at < end; j->at++) {
        const struct du_file_item *e = &src[j->at];
        if (j->entries) j->entries[j->at] = *e;
        if (!j->map || (!e->directory && !du_pattern_match(pattern, e->name))) continue;
        unsigned r = j->n++;
        struct du_item *row = &j->rows[r];
        memset(row, 0, sizeof(*row));
        row->text[0] = e->name; row->text[1] = row->text[2] = "";
        j->map[r] = j->at;
        if (measure) { int w = du_text_width(e->name); if (w > j->widest) j->widest = w; }
        int selected = 0;
        if (only) selected = !strcmp(e->name, only);
        else if (walk) {
            while (j->old_at < f->shown && name_cmp(&d->entries[f->map[j->old_at]], e) < 0) j->old_at++;
            selected = j->old_at < f->shown && d->rows[j->old_at].selected && !name_cmp(&d->entries[f->map[j->old_at]], e);
        }
        if (selected) job_mark(j, r);
    }
    if (j->at >= j->count) j->swap = 1;
}
/* The row of the entry equal to key among n rows in order, or -1. */
static int row_find(const unsigned *map, unsigned n, const struct du_file_item *v, const struct du_file_item *key)
{
    unsigned lo = 0, hi = n;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2; int c = name_cmp(&v[map[mid]], key);
        if (!c) return (int)mid;
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return -1;
}
/* fx-bigfolders round 4: a single selection (a click, an arrow key, the context menu) made while rows are made in
 * turns goes to the new rows as well, so the rows are not made again (a key held down would never let them end): the
 * rows marked so far are cleared and the chosen entry's row, if made already, is marked (a binary search); the rows
 * still to be made read the old rows' selection when they are made. Any other change makes the rows again
 * (sel_gen). */
static void job_select_single(struct du_dialog *d, struct file_state *f, unsigned old_row)
{
    struct rows_job *j = &f->job;
    if (!j->active || !j->map || j->mode == JOB_FILTER || old_row >= f->shown) return;   /* a filter clears the selection */
    if (j->marked_lost || j->sel_gen != f->sel_gen) { f->sel_gen++; return; }
    for (unsigned k = 0; k < j->marked_count; k++) j->rows[j->marked[k]].selected = 0;
    j->marked_count = 0; j->first_selected = j->last_selected = -1; j->user_selected = 1;
    int r = row_find(j->map, j->n, f->fill.acc.v, &d->entries[f->map[old_row]]);   /* the job's entries */
    if (r >= 0) job_mark(j, (unsigned)r);
}
/* The new rows replace the shown ones (and a fill's entries the listed ones): O(1) but for the focused row and the
 * Shift anchor (a binary search each) and the first page's texts after a reset. sync: the whole dialog is painted, as
 * for a navigation; else the list only. */
static void job_swap(struct du_ui *u, int sync)
{
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d); struct file_fill *x = &f->fill; struct rows_job *j = &f->job;
    struct du_widget *list = &d->items[F_LIST];
    const struct du_file_item *src = j->mode == JOB_FILTER ? d->entries : j->mode == JOB_PARTIAL ? j->entries : x->acc.v;
    int active = 0, anchor = -1, keep = j->carry || j->by_name || j->user_selected, follow = j->carry || j->user_selected;
    if (follow && j->map) {   /* a partial list followed, or a row chosen meanwhile: the focused row and the anchor follow their entries */
        if (list->active < f->shown) { int at = row_find(j->map, j->n, src, &d->entries[f->map[list->active]]); if (at >= 0) active = at; }
        if (f->anchor >= 0 && (unsigned)f->anchor < f->shown) anchor = row_find(j->map, j->n, src, &d->entries[f->map[f->anchor]]);
    } else if (j->by_name) { active = j->last_selected >= 0 ? j->last_selected : 0; anchor = j->first_selected; }
    int scroll = list->scroll, hscroll = list->hscroll, selection_input = f->selection_input, mode = j->mode;
    int widest = j->count > ROWS_SYNC && j->map ? j->widest : -1;
    if (mode == JOB_FINAL) {
        free(d->entries); du_names_free(&d->entry_names);
        d->entries = x->acc.v; d->entry_capacity = x->acc.capacity; d->entry_names = x->acc.names;
        d->entry_count = x->kept;
        memset(&x->acc, 0, sizeof(x->acc));
        if (!d->entries && (d->entries = malloc(sizeof(*d->entries)))) d->entry_capacity = 1;
        f->view_hid = x->listed - x->kept;
    } else if (mode == JOB_PARTIAL) {   /* the names stay in the fill's pool, which the complete list takes over */
        free(d->entries); du_names_free(&d->entry_names);
        d->entries = j->entries; d->entry_capacity = j->cap; d->entry_count = j->count; j->entries = NULL;
        f->view_hid = x->listed - x->kept;
        x->published++;
        while (x->publish_at <= x->kept && x->publish_at < DU_FILE_LIST_MAX) x->publish_at *= FILL_GROWTH;
    }
    if (j->map) {
        free(f->map); free(d->rows);
        f->map = j->map; f->map_capacity = j->cap; d->rows = j->rows; d->row_capacity = j->cap; f->shown = j->n;
        j->map = NULL; j->rows = NULL;
    } else f->shown = 0;   /* no memory for the rows */
    for (unsigned k = 0; k < FILE_TEXT_RING; k++) f->texts[k].row = 0;
    uint8_t *tints=realloc(f->tints,f->shown ? f->shown : 1);
    if (tints) { f->tints=tints; memset(tints,0,f->shown); }
    list->tints=tints;
    list->items = d->rows; list->count = f->shown; list->item_shown = file_row_shown; list->item_ctx = NULL;
    /* a large list's List layout takes the widest label measured with the rows, not 50,000 measures per layout (Windows:
     * LVM_SETCOLUMNWIDTH from an owner-data list's owner); a small one measures its labels */
    du_list_labels_widest(list, widest);
    if (keep && f->shown) {
        list->active = (unsigned)active; f->anchor = anchor; list->scroll = scroll;
        list->hscroll = follow ? hscroll : 0; f->selection_input = follow ? selection_input : 0;
        if (j->by_name || d->rows[active].selected) du_list_ensure(list, list->active);
    } else {
        list->active = 0; list->scroll = list->hscroll = 0; f->anchor = -1; f->selection_input = 0;
        for (unsigned i = 0; i < f->shown && i < FILE_EAGER_ROWS; i++) { row_icons(d, f, i); row_texts(d, f, i); }
    }
    job_cancel(j);
    if (mode == JOB_FINAL) fill_close(x);
    if (sync) dialog_damage(u); else du_invalidate(u, list->box);
}
/* One turn of the job (all: to its end); the swap is a turn of its own, so the turn that paints the new rows does
 * little else. */
static void job_service(struct du_ui *u, int all)
{
    struct file_state *f = FILE_STATE(&u->dialog); struct rows_job *j = &f->job;
    if (j->swap && j->sel_gen == f->sel_gen) { job_swap(u, all); return; }
    job_rows(u, all ? ~0u : ROWS_STEP);
    if (all && j->swap) job_swap(u, 1);
}
static void job_finish(struct du_ui *u) { while (FILE_STATE(&u->dialog)->job.active) job_service(u, 1); }
/* One turn of the fill: rows being made; or the next batch read and merge work, and a list started once the runs are
 * one. all: no partial list, no budget (the folder is wanted complete now). */
static void fill_turn(struct du_ui *u, int all)
{
    struct file_state *f = FILE_STATE(&u->dialog); struct file_fill *x = &f->fill; struct rows_job *j = &f->job;
    if (j->active) { job_service(u, all); return; }
    if (!x->active) return;
    if (all && x->publish == JOB_PARTIAL) x->publish = 0;
    if (!x->publish) {
        if (!x->ended && x->run_count < FILL_RUNS) x->ended = fill_step(f, all ? FILL_STEP * 16 : FILL_STEP);
        if (x->ended) x->publish = JOB_FINAL;
        else if (!all && !x->refresh && x->kept >= x->publish_at) x->publish = JOB_PARTIAL;
    }
    unsigned units = all ? ~0u : FILL_MERGE_UNITS;
    merge_service(x, &units, x->publish != 0);
    if (x->publish && x->run_count <= 1 && !x->merge.active) { int mode = x->publish; x->publish = 0; job_start(u, mode); }
}
static void fill_tick(struct du_ui *u) { fill_turn(u, 0); }
/* Complete the folder being read now: what follows needs every entry (a name looked up, an item action). */
static void fill_drain(struct du_ui *u) { while (file_filling(&u->dialog)) fill_turn(u, 1); }

/* refresh: path is the folder shown and its rows stay until the new listing is complete (only: the one name selected
 * then; NULL keeps the selection). */
static void folder_text(struct du_dialog *d)
{
    if (!d->folder[0]) { du_set_text(&d->items[F_FOLDER],_("My Computer")); return; }
    char shown[DU_TEXT_MAX]; const char *tail=d->folder+1; char drive='C';
    if (!strncmp(d->folder,"/mnt/",5) && d->folder[5]>='a' && d->folder[5]<='z' &&
        (!d->folder[6] || d->folder[6]=='/')) {
        drive=(char)(d->folder[5]-'a'+'A'); tail=d->folder+6; if (*tail=='/') tail++;
    }
    int n=!strncmp(d->folder,"//",2) ? snprintf(shown,sizeof(shown),"%s",d->folder) :
        snprintf(shown,sizeof(shown),"%c:\\%s",drive,tail);
    if (n<0 || (size_t)n>=sizeof(shown)) { du_set_text(&d->items[F_FOLDER],d->folder); return; }
    for (char *p=shown;*p;p++) if (*p=='/') *p='\\';
    du_set_text(&d->items[F_FOLDER],shown);
}
static int navigate_fill(struct du_ui *u, const char *path, int refresh, const char *only)
{
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d);
    /* An empty private location identifies the virtual My Computer view. fx-bigfolders: the folder's entries of any
     * number arrive as compact records, progressively (struct file_fill). A folder that cannot be listed leaves the
     * dialog as it was, a fill in progress included. */
    struct file_fill next; memset(&next, 0, sizeof(next));
    if (path[0]) {
        int r = fill_open(d, &next, path);
        if (r) return r;
        if (refresh && only) {
            size_t n = strlen(only) + 1;
            if ((next.only = malloc(n))) memcpy(next.only, only, n);
        }
        next.refresh = refresh; next.active = 1;
    }
    job_cancel(&f->job); fill_close(&f->fill);
    if (strcmp(d->folder, path)) f->typed[0] = 0;
    if (d->folder != path) snprintf(d->folder, sizeof(d->folder), "%s", path);
    if (path[0]) {
        f->fill = next;
        f->fill.ended = fill_step(f, FILL_FIRST);
        if (f->fill.ended) fill_drain(u);
        else if (!refresh) { job_start(u, JOB_PARTIAL); job_finish(u); }   /* the first rows, now */
    } else { computer_refresh(u); du_set_text(&d->items[F_NAME], ""); }
    look_build(d);
    folder_text(d);
    d->items[F_NEWDIR].disabled = !d->folder[0];
    d->items[F_UP].disabled = !strcmp(d->folder, f->desktop);
    places_select(d);
    dialog_damage(u);
    return 0;
}
#include "network_password.inc"
static int navigate(struct du_ui *u, const char *path)
{
    int r=navigate_fill(u,path,0,NULL);
    return (r==-EACCES||r==-ENOTCONN) && network_password_prompt(u,path)?-EINPROGRESS:r;
}

static void look_add(struct file_state *f, const char *label, const uint32_t *icon, unsigned depth, int place, unsigned end)
{
    if (f->look_count >= LOOK_MAX) return;
    unsigned i = f->look_count++;
    f->look_rows[i] = (struct du_item){0};
    f->look_rows[i].text[0] = label;
    f->look_rows[i].icon16 = icon;
    f->look_rows[i].depth = depth > 255 ? 255 : (uint8_t)depth;
    f->look_target[i].place = place; f->look_target[i].end = end;
}
static void look_ancestors(struct du_dialog *d, const char *root, unsigned depth, int *current)
{
    struct file_state *f = FILE_STATE(d);
    if (!below(d->folder, root)) return;
    char *p = f->look_names + strlen(root);
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        char *end = p; while (*end && *end != '/') end++;
        int more = *end != 0; *end = 0;
        look_add(f, p, du_icon_argb(du_icon_name("folder-open"), 16), depth++, LOOK_ANCESTOR, (unsigned)(end - f->look_names));
        *current = (int)f->look_count - 1;
        p = more ? end + 1 : end;
    }
}
static void look_build(struct du_dialog *d)
{
    struct file_state *f = FILE_STATE(d);
    struct du_widget *w = &d->items[F_FOLDER];
    f->look_count = 0;
    snprintf(f->look_names, sizeof(f->look_names), "%s", d->folder);
    int desktop = below(d->folder, f->desktop), current = !d->folder[0] ? 1 : 0;
    look_add(f, _("Desktop"), du_icon_argb(du_icon_name("place:desktop"), 16), 0, LOOK_DESKTOP, 0);
    if (desktop) look_ancestors(d, f->desktop, 1, &current);
    unsigned computer = f->look_count;
    look_add(f, _("My Computer"), du_icon_argb(du_icon_name("place:computer"), 16), 1, LOOK_COMPUTER, 0);
    if (!d->folder[0]) current = (int)computer;
    int selected_drive = 2;
    for (unsigned i = 0; i < d->places->count; i++) {
        int drive = drive_place(d->places->entries[i].path);
        if (drive >= 0 && drive != 2 && below(d->folder, d->places->entries[i].path)) selected_drive = drive;
    }
    for (int drive = 0; drive < 26; drive++) {
        int place = LOOK_ROOT;
        for (unsigned i = 0; i < d->places->count; i++)
            if (drive_place(d->places->entries[i].path) == drive) { place = (int)i; break; }
        if (place == LOOK_ROOT && drive != 2) continue;
        const char *root = place == LOOK_ROOT ? "/" : d->places->entries[place].path;
        look_add(f, place == LOOK_ROOT ? "CiukiOS (C:)" : d->places->entries[place].label, /* l10n-ignore */
                 place == LOOK_ROOT ? du_icon_argb(du_icon_name("drive-harddisk"), 16) : d->places->rows[place].icon16, 2, place, 0);
        if (d->folder[0] && !desktop && selected_drive == drive) {
            current = (int)f->look_count - 1;
            look_ancestors(d, root, 3, &current);
        }
    }
    du_combo_set(w, f->look_rows, f->look_count, -1);
    w->value = current;
    w->icon = du_icon_argb(du_icon_name(d->folder[0] ? "type:folder" : "place:computer"), 16);
}

static void look_path(const struct du_dialog *d, unsigned index, char *out)
{
    const struct file_state *f = FILE_STATE(d);
    int p = f->look_target[index].place;
    if (p == LOOK_ANCESTOR) snprintf(out, DU_TEXT_MAX, "%.*s", (int)f->look_target[index].end, d->folder);
    else snprintf(out, DU_TEXT_MAX, "%s", p == LOOK_DESKTOP ? f->desktop : p == LOOK_COMPUTER ? "" : p == LOOK_ROOT ? "/" : d->places->entries[p].path);
}

static void join(char *out, const char *folder, const char *name)
{
    if (name[0] == '/') snprintf(out, DU_TEXT_MAX, "%s", name);
    else snprintf(out, DU_TEXT_MAX, "%s%s%s", folder, folder[0] && folder[strlen(folder) - 1] == '/' ? "" : "/", name);
}

int du_file_open(struct du_ui *u, int id, const struct du_file_options *o)
{
    int save = (o->flags & DU_FILE_SAVE) != 0;
    if (!save && (o->flags & DU_FILE_ALLOW_MULTIPLE) && (!o->result || !o->result->files)) return -EINVAL;
    if (o->result) { o->result->count = 0; o->result->required = 0; o->result->read_only = 0; }
    const char *title = o->title ? o->title : save ? _("Save As") : _("Open");
    int refused = begin(u, save ? DU_DLG_SAVE : DU_DLG_OPEN, id, title, "");
    if (refused < 0) return DU_DIALOG_REFUSED;
    struct du_dialog *d = &u->dialog;
    d->lister = o->lister ? o->lister : du_posix_lister; d->lister_ctx = o->lister_ctx; d->list_each = o->list_each;
    /* fx-bigfolders: entries and rows grow with the folder listed (navigate, refilter) */
    d->entries = calloc(32, sizeof(*d->entries)); d->entry_capacity = d->entries ? 32 : 0;
    d->rows = calloc(32, sizeof(*d->rows)); d->row_capacity = d->rows ? 32 : 0;
    d->places = calloc(2, sizeof(*d->places)); /* published list + poll scratch */
    struct file_state *f = calloc(1, sizeof(*f));
    if (d->places) d->places->fd = -1;
    if (!d->entries || !d->rows || !d->places || !f) {
        free(f);
        if (refused) return DU_DIALOG_REFUSED;   /* the scratch releases the rest */
        release(u); memset(d, 0, sizeof(*d)); d->capture = -1; return -ENOMEM;
    }
    d->state = f; d->free_state = file_free;
    profile_child(f->desktop, sizeof(f->desktop), "Desktop");
    f->rename_item = o->rename_item ? o->rename_item : posix_rename;
    f->remove_item = o->remove_item ? o->remove_item : posix_remove;
    f->operation_ctx = o->operation_ctx;
    du_folder_view_read(&f->view);
    f->plain_ntfs=du_plain_ntfs_read();
    f->flags = o->flags; f->result = o->result; f->anchor = -1; f->make_dir = o->make_dir ? o->make_dir : posix_mkdir; f->make_dir_ctx = o->make_dir ? o->make_dir_ctx : NULL;
    snprintf(f->title, sizeof(f->title), "%s", title);
    const char *ext = o->default_ext;
    while (ext && *ext == '.') ext++;
    for (size_t n = 0; ext && n < 3 && ext[n]; n++) f->default_ext[n] = ext[n];   /* only the first three characters, as OPENFILENAME */
    for (unsigned i = 0; i < o->filter_count && i < FILTER_MAX; i++) {
        snprintf(f->filters[i].label, sizeof(f->filters[i].label), "%s", o->filters[i].label ? o->filters[i].label : "");
        snprintf(f->filters[i].pattern, sizeof(f->filters[i].pattern), "%s", o->filters[i].pattern ? o->filters[i].pattern : "*.*");
        f->filter_count++;
    }
    if (!f->filter_count) {
        snprintf(f->filters[0].label, sizeof(f->filters[0].label), _("All Files (*.*)")); snprintf(f->filters[0].pattern, sizeof(f->filters[0].pattern), "*.*");
        f->filter_count = 1;
    }
    f->filter = o->filter_index < f->filter_count ? (int)o->filter_index : 0;
    d->result = f->filter;
    for (unsigned i = 0; i < f->filter_count; i++) f->type_rows[i].text[0] = f->filters[i].label;
    d->buttons = 2; d->cancel = 1; d->focus = F_NAME;
    d->on_event = file_event; d->on_key = file_key; d->on_press = file_press; d->on_draw = file_draw; d->overlay = F_SUB_YES;
    place(u, 540, (o->flags & DU_FILE_READONLY_BOX) ? 418 : 392);
    struct du_rect b = d->box; int y = body_y(d) + 10, right = b.x + b.w - 14;
    int row2 = b.y + b.h - 3 - 10 - BTN_H - ((o->flags & DU_FILE_READONLY_BOX) ? 26 : 0), row1 = row2 - BTN_H - 6;
    item(d, F_ACCEPT, DU_BUTTON, ID_BUTTON, save ? C_("dialog:file","&Save") : C_("dialog:file","&Open"))->box = (struct du_rect){right - BTN_W, row1, BTN_W, BTN_H};
    item(d, F_CANCEL, DU_BUTTON, ID_BUTTON - 1, _("Cancel"))->box = (struct du_rect){right - BTN_W, row2, BTN_W, BTN_H};
    /* Toolbar row (Win98): "Look in" drop-down, then icon buttons Up, New Folder | List, Details, Icons. */
    int x = right, tb_w = 24;
    int hide_new = (o->flags & DU_FILE_NO_NEW_FOLDER) != 0;
    static const struct { int slot, id; const char *icon, *tip; } tools[5] = {
        {F_VICONS, ID_VICONS, "applications-other", N_("Large Icons")}, {F_VDETAILS, ID_VDETAILS, "format-justify-fill", N_("Details")},
        {F_VLIST, ID_VLIST, "format-justify-left", N_("List")}, {F_NEWDIR, ID_NEWDIR, "folder-new", N_("Create New Folder")},
        {F_UP, ID_UP, "go-up", N_("Up One Level")} };
    for (int i = 0; i < 5; i++) {
        x -= tb_w;
        struct du_widget *t = item(d, tools[i].slot, DU_TOOLBUTTON, tools[i].id, "");
        t->box = (struct du_rect){x, y, tb_w, 22};
        t->icon = du_icon_argb(du_icon_name(tools[i].icon), 16); t->icon_size = t->icon ? 16 : 0;
        du_set_tip(t, _(tools[i].tip));
        x -= 1;
        if (i == 2) x -= 5;   /* group separator between the view buttons and Up / New Folder */
    }
    d->items[F_NEWDIR].hidden = (uint8_t)hide_new;
    x -= 3;
    struct du_widget *ro = item(d, F_READONLY, DU_CHECKBOX, ID_READONLY, C_("dialog:file","Open as &read-only"));
    ro->box = (struct du_rect){b.x + 94, row2 + 26, 200, 22};
    ro->hidden = !(o->flags & DU_FILE_READONLY_BOX); ro->value = !!(o->flags & DU_FILE_READONLY);
    int folder_w = x - (b.x + 80); if (folder_w < 40) folder_w = 40;
    item(d, F_FOLDER, DU_COMBO, ID_FOLDER, o->folder)->box = (struct du_rect){b.x + 80, y, folder_w, 22};
    d->items[F_FOLDER].editable = 1;
    d->items[F_FOLDER].icon = du_icon_argb(du_icon_name("type:folder"), 16);
    struct du_widget *list = item(d, F_LIST, DU_LISTVIEW, ID_LIST, "");
    list->view = DU_LIST; list->inactive_selection = 1; list->selection_external = 1;
    /* fx-bigfolders: List view's column width is the widest label: measured once per label (the names are pooled and
     * never change under their pointers), not 50,000 text measurements per layout */
    list->list_options |= DU_LIST_LABEL_CACHE;
    int pane = b.w >= 460 ? 150 : 120;
    list->box = (struct du_rect){b.x + 14 + pane + 8, y + 30, b.w - 36 - pane, row1 - 8 - (y + 30)};
    file_columns(list, 0); list->view = DU_LIST;
    struct du_widget *places = item(d, F_PLACES, DU_TREE, ID_PLACES, "");
    places->inactive_selection = 1;
    places->box = (struct du_rect){b.x + 14, y + 30, pane, list->box.h};   /* the Places bar spans the list height, as Win98 */
    item(d, F_PLACES_TITLE, DU_HEADER, 0, _("Places"))->hidden = 1;
    item(d, F_NAME, DU_EDIT, ID_NAME, o->name)->box = (struct du_rect){b.x + 94, row1, right - BTN_W - 10 - (b.x + 94), 22};
    d->items[F_NAME].anchor = 0;
    item(d, F_LOOK, DU_LABEL, 0, C_("dialog:file","Look &in:"))->box = (struct du_rect){b.x + 14, y, 64, 22};
    item(d, F_FILE, DU_LABEL, 0, C_("dialog:file","File &name:"))->box = (struct du_rect){b.x + 14, row1, 78, 22};
    item(d, F_TYPE_LABEL, DU_LABEL, 0, C_("dialog:file","Files of &type:"))->box = (struct du_rect){b.x + 14, row2, 78, 22};
    d->items[F_LOOK].buddy = ID_FOLDER;
    d->items[F_FILE].buddy = ID_NAME;
    d->items[F_TYPE_LABEL].buddy = ID_TYPE;
    struct du_widget *type = item(d, F_TYPE, DU_COMBO, ID_TYPE, "");
    type->box = (struct du_rect){b.x + 94, row2, right - BTN_W - 10 - (b.x + 94), 22};
    du_combo_set(type, f->type_rows, f->filter_count, f->filter);
    item(d, F_SUB_YES, DU_BUTTON, ID_SUB_YES, _("&Yes"))->hidden = 1;
    item(d, F_SUB_NO, DU_BUTTON, ID_SUB_NO, _("&No"))->hidden = 1;
    item(d, F_SUB_EDIT, DU_EDIT, ID_SUB_EDIT, "")->hidden = 1;
    item(d, F_SUB_CANCEL, DU_BUTTON, ID_SUB_CANCEL, _("Cancel"))->hidden = 1;
    if (refused) return DU_DIALOG_REFUSED;   /* never shown: not listed */
    char documents[161];
    const char *initial=o->folder && o->folder[0] ? o->folder : profile_documents(documents);
    if (!strcmp(initial,profile_home())) initial=profile_documents(documents);
    int r = navigate(u, initial);
    if(r==-EINPROGRESS)return 0;
    if (r && navigate(u, "/")) { du_dialog_close(u); return r; }
    du_dialog_tick(u);
    return 0;
}

int du_file_dialog(struct du_ui *u, int id, int save, const char *title, const char *folder,
                   const char *name, du_lister lister, void *ctx)
{
    struct du_file_options o = {.flags = save ? DU_FILE_SAVE | DU_FILE_OVERWRITE_PROMPT : 0,
                                .title = title, .folder = folder, .name = name, .lister = lister, .lister_ctx = ctx};
    return du_file_open(u, id, &o);
}

int du_property_sheet(struct du_ui *u, int id, const char *title, int width, int height,
                      const struct du_item *pages, unsigned count)
{
    int refused = begin(u, DU_DLG_PROGRESS, id, title, "");
    if (refused < 0) return DU_DIALOG_REFUSED;
    struct du_dialog *d = &u->dialog;
    d->sheet = 1; d->buttons = 3; d->cancel = 1; d->focus = 0;
    place(u, width, height);
    item(d, 0, DU_BUTTON, ID_BUTTON, C_("dialog:properties","&OK"));
    item(d, 1, DU_BUTTON, ID_BUTTON - 1, C_("dialog:properties","&Cancel"));
    item(d, 2, DU_BUTTON, ID_BUTTON - 2, C_("dialog:properties","&Apply"));
    button_row(d, 3, d->box.y + d->box.h - BTN_H - 12);
    struct du_widget *tabs = item(d, 3, DU_TABS, ID_BAR, "");
    tabs->items = (struct du_item *)pages; tabs->count = count;
    tabs->box = (struct du_rect){d->box.x + 10, body_y(d) + 6, d->box.w - 20, d->box.h - 74};
    return refused ? DU_DIALOG_REFUSED : 0;
}
struct du_widget *du_property_control(struct du_ui *u, unsigned slot, enum du_kind kind, int id,
                                     struct du_rect box, const char *text)
{
    if (!u->dialog.sheet || slot < 4 || slot >= DU_DIALOG_ITEMS) return NULL;
    struct du_widget *w = item(&u->dialog, slot, kind, id, text);
    box.x += u->dialog.box.x; box.y += body_y(&u->dialog);
    w->box = box;
    return w;
}

/* fx-bc-fm1 round 2: a modal form without tabs (Add Favorite, Organize
 * Favorites): text at the top, caller-owned controls in slots 4.. placed
 * with du_property_control, closing buttons at the bottom right. */
int du_form_dialog(struct du_ui *u, int id, const char *title, const char *text, int width, int height,
                   const char *const *buttons, unsigned count, int cancel)
{
    int refused = begin(u, DU_DLG_PROGRESS, id, title, text);
    if (refused < 0) return DU_DIALOG_REFUSED;
    struct du_dialog *d = &u->dialog;
    if (count < 1) count = 1;
    if (count > 3) count = 3;
    d->sheet = 2; d->buttons = count; d->cancel = cancel >= 0 && (unsigned)cancel < count ? cancel : (int)count - 1; d->focus = 0;
    /* fx-l10nfit: a one-line instruction wider than the form widens the form (place() keeps it on the window). */
    if (text && !strchr(text, '\n') && du_text_width(text) + 28 > width) width = du_text_width(text) + 28;
    place(u, width, height);
    for (unsigned i = 0; i < count; i++) item(d, i, DU_BUTTON, ID_BUTTON - (int)i, buttons[i]);
    button_row(d, count, d->box.y + d->box.h - BTN_H - 12);
    item(d, 3, DU_LABEL, 0, "")->hidden = 1;
    return refused ? DU_DIALOG_REFUSED : 0;
}

void du_dialog_icon(struct du_ui *u, const uint32_t *argb32)
{ if (u->dialog.kind == DU_DLG_MESSAGE && u->dialog.icon) { u->dialog.icon_pixels = argb32; dialog_damage(u); } }

int du_dialog_id(const struct du_ui *u) { return u->dialog.kind ? u->dialog.id : 0; }
struct du_rect du_dialog_button(const struct du_ui *u, unsigned i)
{ return i < u->dialog.count ? u->dialog.items[i].box : (struct du_rect){0, 0, 0, 0}; }

void du_dialog_close(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog;
    if (u->dialog_parked) {
        /* Closing a refused dialog closes only its scratch: the open dialog
         * and the ones below it stay. */
        release_parts(d); memset(d, 0, sizeof(*d)); d->capture = -1;
        return;
    }
    if (u->dialog.kind) dialog_damage(u);
    u->dialog_flash = 0;
    release(u);
    memset(d,0,sizeof(*d)); d->capture=-1;
    if (u->dialog_depth) {
        /* fx-owned-dialogs-2: the parent comes back as it was. Its window
         * still exists; the glue closes the child's at its next turn. */
        if (u->dialog_view) du_view_leave(u, 1);
        struct du_dialog_level *l = u->dialog_stack[--u->dialog_depth];
        u->dialog_stack[u->dialog_depth] = NULL;
        memcpy(d, &l->dialog, sizeof(*d));
        u->dialog_canvas = l->canvas; u->dialog_shown = l->shown; u->dialog_focused = l->focused; u->dialog_dirty = 1;
        u->view_mouse_x = u->view_mouse_y = -1; u->view_capture = u->view_hover = -1;
        u->popup_in_dialog = u->help_tip_in_dialog = 0;
        free(l);
        dialog_damage(u);
        if (!u->dialog_owned && u->dirty != 1) u->dirty = 1;   /* in the window: the parent is drawn again whole */
        return;
    }
    if (u->focus>=0 && (unsigned)u->focus<u->count) du_invalidate(u,u->widgets[u->focus].box);
}
void du_dialog_close_all(struct du_ui *u)
{
    du_dialog_unpark(u);
    while (u->dialog.kind || u->dialog_depth) du_dialog_close(u);
}

static int file_result(struct du_ui *u, const char *path);

static void finish(struct du_ui *u, int index)
{
    struct du_dialog *d = &u->dialog;
    unsigned me = d->serial;
    int kept = 0;
    if (d->accept) FROM_DIALOG(u, DU_APP_CALL(u, kept = d->accept(u, index, d->accept_ctx)));
    if (d->serial != me) {
        /* fx-owned-dialogs-2: the callback closed, replaced or stacked on its
         * dialog. A dialog it opened on top keeps this one; a dialog it closed
         * reports as before (DU_EV_DIALOG of a cleared dialog), and nothing
         * else that is open now is closed in its place. */
        if (kept || stacked(u, me)) { dialog_damage(u); return; }
        du_emit(u, (struct du_event){.type = DU_EV_DIALOG, .id = 0, .index = index, .text = ""});
        return;
    }
    if (kept) { dialog_damage(u); return; }
    char text[DU_TEXT_MAX] = "";
    if (d->kind == DU_DLG_INPUT) snprintf(text, sizeof(text), "%s", d->items[2].text);
    if ((d->kind == DU_DLG_OPEN || d->kind == DU_DLG_SAVE) && index == 0) {
        struct file_state *f = d->state;
        if (f && f->pending[0]) snprintf(text, sizeof(text), "%s", f->pending);
        else join(text, d->folder, d->items[F_NAME].text);
        if (file_result(u, text)) return;
    }
    int id = d->id; unsigned key = (unsigned)d->result;
    unsigned mods = (d->kind == DU_DLG_OPEN || d->kind == DU_DLG_SAVE) && d->items[F_READONLY].value ? DU_FILE_READONLY : 0;
    void (*result)(struct du_ui *, int, const char *, void *) = d->on_result; void *ctx = d->result_ctx;
    du_dialog_close(u);
    /* A nested dialog's result goes to its owner, now current again: what it
     * opens there stacks on that owner (fx-nestdlg, the owner's dialog
     * procedure handling DialogBox's return value). */
    if (result) { FROM_DIALOG(u, result(u, index, text, ctx)); return; }
    du_emit(u, (struct du_event){.type = DU_EV_DIALOG, .id = id, .index = index, .key = key, .modifiers = mods, .text = text});
}

void du_dialog_finish(struct du_ui *u, int index, const char *text)
{
    if (u->dialog_parked) { du_dialog_close(u); return; }   /* a refused dialog reports nothing */
    int id = u->dialog.id; unsigned key = (unsigned)u->dialog.result;
    void (*result)(struct du_ui *, int, const char *, void *) = u->dialog.on_result; void *ctx = u->dialog.result_ctx;
    du_dialog_close(u);
    if (result) { FROM_DIALOG(u, result(u, index, text, ctx)); return; }
    du_emit(u, (struct du_event){.type = DU_EV_DIALOG, .id = id, .index = index, .key = key, .text = text});
}

static void parent_folder(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d);
    if (!d->folder[0]) { navigate(u, f->desktop); return; }
    if (!strcmp(d->folder, f->desktop)) return;
    if (drive_place(d->folder) >= 0) { navigate(u, ""); return; }
    char path[DU_TEXT_MAX]; snprintf(path, sizeof(path), "%s", u->dialog.folder);
    char *slash = strrchr(path, '/');
    if (!slash) return;
    if (slash == path) path[1] = 0; else *slash = 0;
    navigate(u, path);
}

/* ---- file dialog: name validation, confirmations, new folder ---- */
/* Collapse "." and ".." components and repeated slashes of an absolute path. */
static void normalize(char *path)
{
    char out[DU_TEXT_MAX]; size_t n = 1; out[0] = '/'; out[1] = 0;
    for (const char *p = path; *p;) {
        while (*p == '/') p++;
        const char *seg = p; while (*p && *p != '/') p++;
        size_t len = (size_t)(p - seg);
        if (!len || (len == 1 && seg[0] == '.')) continue;
        if (len == 2 && seg[0] == '.' && seg[1] == '.') {
            while (n > 1 && out[n - 1] != '/') n--;
            if (n > 1) n--;
            out[n] = 0; if (!n) { out[0] = '/'; out[1] = 0; n = 1; }
            continue;
        }
        if (n + len + 2 >= sizeof(out)) return;
        if (n > 1) out[n++] = '/';
        memcpy(out + n, seg, len); n += len; out[n] = 0;
    }
    snprintf(path, DU_TEXT_MAX, "%s", out);
}
static int ci_equal(const char *a, const char *b)
{
    while (*a && fold((unsigned char)*a) == fold((unsigned char)*b)) { a++; b++; }
    return !*a && !*b;
}
static int entry_index(const struct du_dialog *d, const char *name)
{
    for (unsigned i = 0; i < d->entry_count; i++) if (ci_equal(d->entries[i].name, name)) return (int)i;
    return -1;
}

static void sub_close(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog;
    d->sub = SUB_NONE;
    d->items[F_SUB_YES].hidden = d->items[F_SUB_NO].hidden = d->items[F_SUB_EDIT].hidden = d->items[F_SUB_CANCEL].hidden = 1;
    d->focus = F_NAME; dialog_damage(u);
}

static void sub_open(struct du_ui *u, int kind, const char *text, int icon, const char *edit)
{
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d);
    d->sub = kind; f->sub_icon = icon;
    snprintf(f->sub_text, sizeof(f->sub_text), "%s", text);
    f->deferred = kind; snprintf(f->deferred_edit, sizeof(f->deferred_edit), "%s", edit ? edit : "");
}

static void sub_message(struct du_ui *u, int icon, const char *fmt, const char *name)
{
    char text[320]; snprintf(text, sizeof(text), fmt, name);
    sub_open(u, SUB_MESSAGE, text, icon, NULL);
}

#if defined(__i386__) || defined(DU_NATIVE_MEDIA)
/* fx-usbstick round 2: the Place of drive is a removable disk (a USB card
 * reader's empty letter lists as one; a CD-ROM drive reports its discs
 * itself and is never asked). */
static int removable_place(const struct du_dialog *d, unsigned drive)
{
    char path[16]; snprintf(path, sizeof(path), "/mnt/%c", 'a' + drive);
    const uint32_t *icon = du_icon_argb(du_icon_name("drive-removable-media"), 16);
    for (unsigned i = 0; d->places && i < d->places->count; i++)
        if (!strcmp(d->places->entries[i].path, path)) return icon && d->places->rows[i].icon16 == icon;
    return 0;
}
#endif
/* fx-emptydrive: a drive letter without a medium (an empty CD-ROM or floppy
 * drive, ENXIO) asks for one, as Windows 98 does. A floppy is read on
 * access first (fx-17b MEDIA_FLOPPY_LOAD: there is no insertion event);
 * fx-usbstick round 2: so is a card reader's empty letter (the kernel polls
 * the reader for a card). */
static int open_folder(struct du_ui *u, const char *path)
{
    char native[DU_TEXT_MAX];
    if (((path[0]>='A' && path[0]<='Z') || (path[0]>='a' && path[0]<='z')) && path[1]==':' && (path[2]=='/' || path[2]=='\\')) {
        unsigned drive=fold((unsigned char)path[0]);
        int n=drive=='c' ? snprintf(native,sizeof(native),"/%s",path+3) : snprintf(native,sizeof(native),"/mnt/%c/%s",drive,path+3);
        if (n<0 || (size_t)n>=sizeof(native)) return -ENAMETOOLONG;
        for (char *p=native;*p;p++) if (*p=='\\') *p='/';
        normalize(native); path=native;
    }
    if (path[0]=='\\' && path[1]=='\\') {
        if (strlen(path)>=sizeof(native)) return -ENAMETOOLONG;
        snprintf(native,sizeof(native),"%s",path);
        for (char *p=native;*p;p++) if (*p=='\\') *p='/';
        path=native;
    }
    int r = navigate(u, path);
    if (r != -ENXIO || strncmp(path, "/mnt/", 5) || path[5] < 'a' || path[5] > 'z') return r;
    unsigned drive = (unsigned)(path[5] - 'a');
#if defined(__i386__) || defined(DU_NATIVE_MEDIA)
    struct du_dialog *d = &u->dialog;
    if ((drive < 2 || (drive >= 3 && removable_place(d, drive))) && d->places && d->places->fd >= 0) {
        struct ciuki_media_remove load = {CIUKI_MEDIA_VERSION, sizeof(load), drive, 0};
        if (!ciuki_devctl(d->places->fd, MEDIA_FLOPPY_LOAD, &load, sizeof(load)) && !(r = navigate(u, path))) return 0;
    }
#endif
    char name[3] = {(char)('A' + drive), ':', 0};
    sub_message(u, DU_DLG_ICON_WARNING, _("Please insert a disk into drive %s"), name);
    return r;
}

/* Publish only on acceptance, while the owned list and names still exist. */
static int file_result(struct du_ui *u, const char *path)
{
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d);
    struct du_file_result *r = f->result;
    if (!r) return 0;
    unsigned n = 0;
    if (d->kind == DU_DLG_OPEN && (f->flags & DU_FILE_ALLOW_MULTIPLE) && f->selection_input)
        for (unsigned i = 0; i < f->shown; i++) n += d->rows[i].selected && !d->entries[f->map[i]].directory;
    size_t required = strlen(n > 1 ? d->folder : path) + 2;
    if (n > 1) for (unsigned i = 0; i < f->shown; i++)
        if (d->rows[i].selected && !d->entries[f->map[i]].directory) required += strlen(d->entries[f->map[i]].name) + 1;
    r->required = required;
    if (!r->files || r->capacity < required) {
        sub_message(u, DU_DLG_ICON_WARNING, "%s", _("The selection is too large for the application's file buffer."));
        return 1;
    }
    size_t at = strlen(n > 1 ? d->folder : path) + 1;
    memcpy(r->files, n > 1 ? d->folder : path, at);
    if (n > 1) for (unsigned i = 0; i < f->shown; i++) if (d->rows[i].selected && !d->entries[f->map[i]].directory) {
        const char *name = d->entries[f->map[i]].name; size_t len = strlen(name) + 1;
        memcpy(r->files + at, name, len); at += len;
    }
    r->files[at] = 0; r->count = n > 1 ? n : 1;
    r->read_only = d->items[F_READONLY].value != 0;
    return 0;
}

/* Look a path up: 1 file, 2 folder, 0 absent, -errno when its folder cannot be listed. */
static int lookup(struct du_ui *u, const char *path)
{
    struct du_dialog *d = &u->dialog;
    const char *base = base_name(path);
    char parent[DU_TEXT_MAX]; size_t n = (size_t)(base - path);
    if (n > 1) n--;
    snprintf(parent, sizeof(parent), "%.*s", (int)n, path);
    if (!parent[0]) strcpy(parent, "/");
    /* fx-bigfolders round 2: a name not among the rows of a folder still being read is looked up once all of it is */
    if (!strcmp(parent, d->folder) && FILE_STATE(d)->fill.active && !FILE_STATE(d)->fill.refresh) {
        int found = 0;
        for (unsigned i = 0; i < d->entry_count && !found; i++) if (ci_equal(d->entries[i].name, base)) found = d->entries[i].directory ? 2 : 1;
        if (found) return found;
        fill_drain(u);
    }
    const struct du_file_item *list = d->entries; unsigned count = d->entry_count;
    struct du_file_list scratch = {0};
    /* round 4: the shown entries omit what Folder Options hide; a name typed
     * in full is looked up among all of them, as Windows opens a hidden file
     * named in the box */
    if (strcmp(parent, d->folder) || FILE_STATE(d)->view_hid) {
        int r = du_file_list_read(d->lister, d->list_each, d->lister_ctx, parent, &scratch);
        if (r) return r < 0 ? r : -r;
        list = scratch.v; count = scratch.count;
    }
    int found = 0;
    for (unsigned i = 0; i < count && !found; i++) if (ci_equal(list[i].name, base)) found = list[i].directory ? 2 : 1;
    du_file_list_free(&scratch);
    return found;
}

static void selected_names(struct du_dialog *d)
{
    struct file_state *f = FILE_STATE(d); char text[DU_TEXT_MAX] = ""; size_t at = 0; unsigned count = 0;
    for (unsigned i = 0; i < f->shown; i++) if (d->rows[i].selected && !d->entries[f->map[i]].directory) count++;
    for (unsigned i = 0; i < f->shown; i++) if (d->rows[i].selected && !d->entries[f->map[i]].directory) {
        const char *name = d->entries[f->map[i]].name;
        int n = snprintf(text + at, sizeof(text) - at, count > 1 ? "%s\"%s\"" : "%s%s", at ? " " : "", name);
        if (n < 0 || (size_t)n >= sizeof(text) - at) break;
        at += (size_t)n;
    }
    du_set_text(&d->items[F_NAME], text);
}

/* Quoted names entered in the edit follow Explorer's multiple-file syntax.
 * Resolve the whole input before changing the visible selection. */
static int quoted_names(struct du_ui *u, const char *text)
{
    fill_drain(u);   /* the names are looked up among all the rows */
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d);
    unsigned char *chosen = calloc(f->shown ? f->shown : 1, 1); unsigned count = 0;   /* fx-bigfolders: one flag per shown row */
    if (!chosen) return -ENOMEM;
    const char *p = text;
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (*p++ != '\"') { free(chosen); return -EINVAL; }
        const char *start = p; while (*p && *p != '\"') p++;
        size_t n = (size_t)(p - start);
        if (!*p || !n || n >= 256) { free(chosen); return -EINVAL; }
        char name[256]; memcpy(name, start, n); name[n] = 0; p++;
        if (*p && *p != ' ') { free(chosen); return -EINVAL; }
        int found = -1;
        for (unsigned i = 0; i < f->shown; i++)
            if (!d->entries[f->map[i]].directory && ci_equal(d->entries[f->map[i]].name, name)) { found = (int)i; break; }
        if (found < 0) { free(chosen); return -ENOENT; }
        chosen[found] = 1; count++;
    }
    if (!count) { free(chosen); return -EINVAL; }
    for (unsigned i = 0; i < f->shown; i++) d->rows[i].selected = chosen[i];
    free(chosen); f->sel_gen++;
    f->selection_input = 1; du_invalidate(u, d->items[F_LIST].box); return 0;
}

static void accept_file(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d);
    if (!d->folder[0] && !d->items[F_NAME].text[0]) {
        struct du_widget *list = &d->items[F_LIST];
        if (list->active < f->shown) {
            char path[DU_TEXT_MAX];
            snprintf(path, sizeof(path), "%s", d->places->entries[f->drive_place[f->map[list->active]]].path);
            open_folder(u, path);
        }
        return;
    }
    int save = d->kind == DU_DLG_SAVE;
    char name[DU_TEXT_MAX]; snprintf(name, sizeof(name), "%s", d->items[F_NAME].text);
    /* One quoted missing name is still a single file, even in multiple mode.
     * Lists of quoted names continue through the existing selection validator. */
    if (!save && (f->flags & DU_FILE_CREATE_PROMPT) && name[0] == '"') {
        char *end = strchr(name + 1, '"');
        if (end) {
            const char *tail = end + 1; while (*tail == ' ') tail++;
            if (!*tail) { size_t n = (size_t)(end - name - 1); memmove(name, name + 1, n); name[n] = 0; }
        }
    }
    if (!save && (f->flags & DU_FILE_ALLOW_MULTIPLE) && !f->selection_input && name[0] == '\"') {
        int error = quoted_names(u, name);
        if (error) {
            sub_message(u, DU_DLG_ICON_WARNING, "%s", error == -ENOENT ? _("File not found. Please verify the correct file name was given.") : _("The file name is not valid."));
            return;
        }
    }
    if (!save && (f->flags & DU_FILE_ALLOW_MULTIPLE) && f->selection_input) {
        int first = -1;
        for (unsigned i = 0; i < f->shown; i++) if (d->rows[i].selected) { first = (int)i; break; }
        if (first < 0) return;
        snprintf(name, sizeof(name), "%s", d->entries[f->map[first]].name);
    }
    char *start = name; while (*start == ' ') start++;
    size_t len = strlen(start); while (len && start[len - 1] == ' ') start[--len] = 0;
    if (!*start) return;
    if (!d->folder[0] && start[0] != '/' && !(start[0] && start[1] == ':')) {
        sub_message(u, DU_DLG_ICON_WARNING, "%s", _("Select a folder first.")); return;
    }
    /* A name with wildcards is a filter, not a file (classic file dialogs). */
    if (strpbrk(start, "*?")) {
        copy_str(f->typed, sizeof(f->typed), start);
        refilter(u); du_set_text(&d->items[F_NAME], ""); return;
    }
    /* A typed absolute drive path (D:\dir\file) names a volume the picker cannot list: it is returned as typed and
     * the caller (the Run dialog's Browse) resolves it. */
    if (((start[0] >= 'A' && start[0] <= 'Z') || (start[0] >= 'a' && start[0] <= 'z')) && start[1] == ':' &&
        (start[2] == '\\' || start[2] == '/') && !strpbrk(start + 2, "\"<>|:")) {
        /* A typed mapped-drive filename needs the same authentication as
         * selecting that drive in Look in, before the picker returns it. */
        if(fold((unsigned char)start[0])!='c'){
            char translated[DU_TEXT_MAX];
            int n=snprintf(translated,sizeof(translated),"/mnt/%c/%s",fold((unsigned char)start[0]),start+3);
            if(n<0||(size_t)n>=sizeof(translated))return;
            for(char *p=translated;*p;p++)if(*p=='\\')*p='/';
            int probe=lookup(u,translated);
            if(probe==-EACCES||probe==-ENOTCONN){char *tail=strrchr(translated,'/');if(tail)*tail=0;
                if(network_password_prompt(u,translated))return;}
        }
        if (!save && (f->flags & DU_FILE_CREATE_PROMPT)) {
            /* Create-prompt validation must not use the Run/Browse pass-through. */
            char translated[DU_TEXT_MAX]; unsigned drive = fold((unsigned char)start[0]);
            int n = drive == 'c' ? snprintf(translated, sizeof(translated), "/%s", start + 3) :
                                  snprintf(translated, sizeof(translated), "/mnt/%c/%s", drive, start + 3);
            if (n < 0 || (size_t)n >= sizeof(translated)) return;
            for (char *p = translated; *p; p++) if (*p == '\\') *p = '/';
            snprintf(name, sizeof(name), "%s", translated); start = name;
        } else {
            snprintf(f->pending, sizeof(f->pending), "%s", start);
            d->result = f->filter;
            finish(u, 0);
            return;
        }
    }
    for (const char *c = start; *c; c++)
        if (*c == '"' || *c == '<' || *c == '>' || *c == '|' || *c == ':' || (unsigned char)*c < 32) {
            sub_message(u, DU_DLG_ICON_WARNING, _("%s\nThe file name is not valid."), start); return;
        }
    char path[DU_TEXT_MAX]; join(path, d->folder, start); normalize(path);
    int kind = lookup(u, path);
    if (kind == 2) { if (!navigate(u, path)) du_set_text(&d->items[F_NAME], ""); return; }
    if (kind < 0) {
        if(kind==-EACCES||kind==-ENOTCONN){char parent[DU_TEXT_MAX];snprintf(parent,sizeof(parent),"%s",path);char *tail=strrchr(parent,'/');if(tail)*tail=0;
            if(network_password_prompt(u,parent))return;}
        sub_message(u, DU_DLG_ICON_WARNING, _("%s\nThe path does not exist.\nPlease verify that the path is correct and try again."), start); return;
    }
    /* The default extension is appended when the user types none; a name that
     * exists exactly as typed is opened as it is. */
    if (f->default_ext[0] && !has_extension(start) && (save || !kind)) {
        char with[DU_TEXT_MAX];
        if (snprintf(with, sizeof(with), "%s.%s", path, f->default_ext) < (int)sizeof(with)) {
            int k = lookup(u, with);
            if (k == 2) { sub_message(u, DU_DLG_ICON_WARNING, _("%s\nThat name is a folder."), start); return; }
            if (k >= 0) { snprintf(path, sizeof(path), "%s", with); kind = k; }
        }
    }
    const char *shown = base_name(path);
    if (!kind && !save && (f->flags & DU_FILE_FILE_MUST_EXIST)) {
        sub_message(u, DU_DLG_ICON_WARNING, _("%.200s\nFile not found.\nPlease verify the correct file name was given."), shown); return;
    }
    snprintf(f->pending, sizeof(f->pending), "%s", path);
    d->result = f->filter;
    if (kind == 1 && save && (f->flags & DU_FILE_OVERWRITE_PROMPT)) {
        char text[320]; snprintf(text, sizeof(text), _("%.200s already exists.\nDo you want to replace it?"), shown);
        sub_open(u, SUB_CONFIRM, text, DU_DLG_ICON_WARNING, NULL);
        return;
    }
    if (!kind && !save && (f->flags & DU_FILE_CREATE_PROMPT)) {
        sub_open(u, SUB_CREATE, _("This file does not exist. Create the file?"), DU_DLG_ICON_QUESTION, NULL);
        return;
    }
    finish(u, 0);
}

static void file_newdir(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog;
    fill_drain(u);
    char name[64]; snprintf(name, sizeof(name), "%s", _("New Folder"));
    for (unsigned n = 2; entry_index(d, name) >= 0 && n < 1000; n++) snprintf(name, sizeof(name), _("New Folder (%u)"), n);
    sub_open(u, SUB_NEWDIR, _("Name of the new folder:"), 0, name);
}

static void file_newdir_accept(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d);
    char name[DU_TEXT_MAX]; snprintf(name, sizeof(name), "%s", d->items[F_SUB_EDIT].text);
    char *start = name; while (*start == ' ') start++;
    size_t len = strlen(start); while (len && start[len - 1] == ' ') start[--len] = 0;
    sub_close(u);
    fill_drain(u);
    if (!*start || strpbrk(start, "/\\*?\"<>|") ) { sub_message(u, DU_DLG_ICON_WARNING, _("%s\nThe folder name is not valid."), *start ? start : _("(empty)")); return; }
    if (entry_index(d, start) >= 0) { sub_message(u, DU_DLG_ICON_WARNING, _("%s\nA file or folder with that name already exists."), start); return; }
    char path[DU_TEXT_MAX]; join(path, d->folder, start);
    int r = f->make_dir(f->make_dir_ctx, path);
    if (r) {
        char text[320]; snprintf(text, sizeof(text), _("The folder could not be created:\n%.100s\n%.100s"), start, ciuki_strerror(r < 0 ? -r : r));
        sub_open(u, SUB_MESSAGE, text, DU_DLG_ICON_ERROR, NULL); return;
    }
    char folder[DU_TEXT_MAX]; snprintf(folder, sizeof(folder), "%s", d->folder);
    if (navigate(u, folder)) return;
    fill_drain(u);
    struct du_widget *list = &d->items[F_LIST];
    f->sel_gen++;
    for (unsigned k = 0; k < f->shown; k++) {
        d->rows[k].selected = ci_equal(d->entries[f->map[k]].name, start);
        if (d->rows[k].selected) { list->active = k; du_list_ensure(list, k); }
    }
}

/* Refresh (F5, menu, after an item action) uses names as identities, never
 * row indices across a new listing. selected NULL keeps the current
 * selection; otherwise only that name is selected. The typed filter and the
 * scroll position survive; the virtual My Computer view is rebuilt. */
static void file_refresh(struct du_ui *u, const char *selected)
{
    struct du_dialog *d=&u->dialog;
    if (!d->folder[0]) { computer_refresh(u); dialog_damage(u); return; }
    /* fx-bigfolders round 2: the listed rows stay while the folder is read again (progressively, struct rows_job); a
     * folder still being read for the first time is completed first, so the refresh starts from all of its rows. */
    fill_drain(u);
    char folder[DU_TEXT_MAX];
    snprintf(folder,sizeof(folder),"%s",d->folder);
    int r=navigate_fill(u,folder,1,selected);
    if (r) sub_message(u,DU_DLG_ICON_ERROR,_("The folder could not be refreshed:\n%s"),ciuki_strerror(-r));
}

static void file_item_begin(struct du_ui *u, int command)
{
    struct du_dialog *d=&u->dialog; struct file_state *f=FILE_STATE(d);
    fill_drain(u);   /* the action's target is identified among all the entries */
    unsigned row=d->items[F_LIST].active;
    if (!d->folder[0] || row>=f->shown) return;
    const struct du_file_item *entry=&d->entries[f->map[row]];
    unsigned selected=0; uint64_t bytes=0;
    for (unsigned k=0;k<f->shown;k++) if (d->rows[k].selected) { selected++; bytes+=d->entries[f->map[k]].size; }
    if (selected>1) {
        if (command==FILE_PROPERTIES) {
            char text[160];snprintf(text,sizeof(text),_("%u items selected\nSize: %llu bytes"),selected,(unsigned long long)bytes);
            sub_open(u,SUB_MESSAGE,text,DU_DLG_ICON_INFO,NULL);
        }
        return; /* Rename/removal target one item; never silently change a subset. */
    }
    snprintf(f->action_name,sizeof(f->action_name),"%s",entry->name);
    f->action_directory=entry->directory;f->action_size=entry->size;
    if (command==FILE_RENAME) sub_open(u,SUB_RENAME,_("New name:"),0,f->action_name);
    else if (command==FILE_DELETE) {
        /* Windows 98 asks about a folder "and all its contents"; the picker
         * has no Recycle Bin path, so the removal is labelled permanent. */
        char text[320];
        if (entry->directory) snprintf(text,sizeof(text),_("Permanently delete the folder \"%.200s\" and all its contents?\nThis action cannot be undone."),entry->name);
        else snprintf(text,sizeof(text),_("Permanently delete \"%.200s\"?\nThis action cannot be undone."),entry->name);
        sub_open(u,SUB_DELETE,text,DU_DLG_ICON_WARNING,NULL);
    } else if (command==FILE_PROPERTIES) {
        char text[320]; snprintf(text,sizeof(text),_("Name: %.200s\nType: %s\nSize: %llu bytes"),entry->name,entry->directory ? _("Folder") : _("File"),(unsigned long long)entry->size);
        sub_open(u,SUB_MESSAGE,text,DU_DLG_ICON_INFO,NULL);
    }
}

static void file_item_accept(struct du_ui *u)
{
    struct du_dialog *d=&u->dialog; struct file_state *f=FILE_STATE(d);
    int kind=d->sub;
    char old[DU_TEXT_MAX],path[DU_TEXT_MAX],name[DU_TEXT_MAX];
    snprintf(name,sizeof(name),"%s",d->items[F_SUB_EDIT].text);
    int too_long=strlen(d->items[F_SUB_EDIT].text)>=DU_FILE_NAME, control=0;
    for (const unsigned char *p=(const unsigned char *)name;*p;p++) if (*p<32 || *p==127) control=1;
    sub_close(u);
    /* Refresh before mutation: an item removed or changed while the prompt
     * was open must not silently become another row's action target. */
    file_refresh(u,f->action_name); fill_drain(u);
    if (d->sub) return;
    int found=entry_index(d,f->action_name);
    if (found<0 || d->entries[found].directory!=f->action_directory || d->entries[found].size!=f->action_size) {
        sub_message(u,DU_DLG_ICON_ERROR,_("The selected item has changed or no longer exists: %s"),f->action_name); return;
    }
    /* fx-gaps-b D09: never let a truncated source path name another item. */
    if (strlen(d->folder)+strlen(f->action_name)+2>sizeof(old)) { sub_message(u,DU_DLG_ICON_WARNING,"%s",_("The path is too long.")); return; }
    join(old,d->folder,f->action_name);
    int r;
    if (kind==SUB_RENAME) {
        if (too_long || control || !name[0] || !strcmp(name,".") || !strcmp(name,"..") || strpbrk(name,"/\\:*?\"<>|") || name[strlen(name)-1]==' ' || name[strlen(name)-1]=='.' || strlen(d->folder)+strlen(name)+2>sizeof(path)) {
            sub_message(u,DU_DLG_ICON_WARNING,_("The name is not valid: %s"),name); return;
        }
        int existing=entry_index(d,name);
        if (existing>=0 && existing!=found) { sub_message(u,DU_DLG_ICON_WARNING,_("A file or folder with that name already exists: %s"),name); return; }
        join(path,d->folder,name);
        r=!strcmp(old,path) ? 0 : f->rename_item(f->operation_ctx,old,path);
    } else r=f->remove_item(f->operation_ctx,old);
    if (r) { sub_message(u,DU_DLG_ICON_ERROR,_("The item could not be changed:\n%s"),ciuki_strerror(r<0 ? -r : r)); return; }
    if (kind==SUB_RENAME && !strcmp(d->items[F_NAME].text,f->action_name)) du_set_text(&d->items[F_NAME],name);
    if (kind==SUB_DELETE && !strcmp(d->items[F_NAME].text,f->action_name)) du_set_text(&d->items[F_NAME],"");
    file_refresh(u,kind==SUB_RENAME ? name : NULL); fill_drain(u); d->focus=F_LIST;
}

static void file_context(struct du_ui *u, const struct du_event *e)
{
    struct du_dialog *d=&u->dialog; struct file_state *f=FILE_STATE(d);
    int item=e->index>=0 && (unsigned)e->index<f->shown;
    if (item) {
        d->items[F_LIST].active=(unsigned)e->index;
        /* The picker operates on one context target; preserve a selection
         * when right-clicking within it, replace it outside it. */
        if (!d->rows[e->index].selected) {
            for (unsigned i=0;i<f->shown;i++) d->rows[i].selected=i==(unsigned)e->index;
            job_select_single(d,f,(unsigned)e->index);
        }
    }
    unsigned n=0;
    unsigned selected=0;for(unsigned k=0;k<f->shown;k++)selected+=!!d->rows[k].selected;
    unsigned single=selected>1 ? DU_ITEM_DISABLED : 0;
    if (item) f->menu[n++]=(struct du_menu_item){.label=_("&Open"),.id=FILE_OPEN,.flags=DU_ITEM_DEFAULT};
    if (item && d->folder[0]) {
        f->menu[n++]=(struct du_menu_item){.label=_("&Rename..."),.id=FILE_RENAME,.flags=single};
        f->menu[n++]=(struct du_menu_item){.label=_("&Delete Permanently..."),.id=FILE_DELETE,.flags=single};
        f->menu[n++]=(struct du_menu_item){.label=_("Propert&ies"),.id=FILE_PROPERTIES};
    }
    if (d->folder[0] && !(f->flags&DU_FILE_NO_NEW_FOLDER)) f->menu[n++]=(struct du_menu_item){.label=_("&New Folder..."),.id=ID_NEWDIR};
    f->menu[n++]=(struct du_menu_item){.label=_("Re&fresh"),.id=FILE_REFRESH};
    f->menu[n++]=(struct du_menu_item){.label=_("&List"),.id=ID_VLIST};
    f->menu[n++]=(struct du_menu_item){.label=_("De&tails"),.id=ID_VDETAILS};
    du_popup(u,f->menu,n,e->x,e->y,ID_LIST);
    u->popup_in_dialog=1;
    dialog_damage(u);
}

static void sub_yes(struct du_ui *u);
static void sub_no(struct du_ui *u);
/* fx-owned-dialogs-2: the owned prompt answered; the file dialog is current again. */
static void sub_result(struct du_ui *u, int index, const char *text, void *ctx)
{
    (void)ctx;
    struct du_dialog *d = &u->dialog;
    if (d->kind != DU_DLG_OPEN && d->kind != DU_DLG_SAVE) return;
    struct file_state *f = FILE_STATE(d);
    int kind = d->sub;
    f->sub_window = 0;
    if ((kind == SUB_NEWDIR || kind==SUB_RENAME) && index == 0) du_set_text(&d->items[F_SUB_EDIT], text ? text : "");
    if (index == 0 && kind != SUB_MESSAGE) sub_yes(u);
    else if (kind == SUB_CONFIRM || kind == SUB_CREATE) { f->pending[0] = 0; d->sub = SUB_NONE; dialog_damage(u); }
    else { d->sub = SUB_NONE; dialog_damage(u); }
}
static void sub_flush(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog;
    if ((d->kind != DU_DLG_OPEN && d->kind != DU_DLG_SAVE) || !d->state) return;
    struct file_state *f = FILE_STATE(d);
    int kind = f->deferred;
    if (!kind) return;
    f->deferred = 0;
    char title[96]; snprintf(title, sizeof(title), "%s", d->title);
    unsigned parent = d->serial;
    f->sub_window = 1;
    du_dialog_nest(u);
    int result;
    if (kind == SUB_NEWDIR || kind==SUB_RENAME) result=du_input_box(u, ID_SUB_EDIT, kind==SUB_NEWDIR ? _("New Folder") : _("Rename"), f->sub_text, f->deferred_edit);
    else if (kind == SUB_MESSAGE) result=du_message(u, ID_SUB_YES, title, f->sub_text, f->sub_icon, NULL, 0, 0, 0);
    else {
        const char *yes_no[3]; yes_no[0] = _("&Yes"); yes_no[1] = _("&No"); yes_no[2] = _("Cancel");
        result=du_message(u, ID_SUB_YES, title, f->sub_text, f->sub_icon, yes_no, kind == SUB_CREATE ? 3 : 2, 1, kind == SUB_CREATE ? 2 : 1);
    }
    if (result==DU_DIALOG_REFUSED) {
        du_dialog_unpark(u);
        f->sub_window=0; f->pending[0]=0; d->sub=SUB_NONE;
        dialog_damage(u);
        return;
    }
    if (u->dialog_depth && u->dialog_stack[u->dialog_depth - 1]->dialog.serial == parent)
        u->dialog.on_result = sub_result;   /* answers come back to the file dialog, not the program */
}

static void sub_yes(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog;
    if (d->sub == SUB_CONFIRM || d->sub == SUB_CREATE) finish(u, 0);
    else if (d->sub == SUB_NEWDIR) file_newdir_accept(u);
    else if (d->sub==SUB_RENAME || d->sub==SUB_DELETE) file_item_accept(u);
    else sub_close(u);
}
static void sub_no(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog;
    if (d->sub == SUB_CONFIRM || d->sub == SUB_CREATE) FILE_STATE(d)->pending[0] = 0;
    sub_close(u);
}

static void dialog_event(struct du_ui *u, const struct du_event *e, void *arg)
{
    (void)u;
    struct du_dialog *d = arg;
    if (d->pending_count < 4) d->pending[d->pending_count++] = *e;
}

static void process(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog;
    struct du_event pending[4]; unsigned n = d->pending_count;
    memcpy(pending, d->pending, sizeof(pending)); d->pending_count = 0;
    unsigned me = d->serial;
    for (unsigned k = 0; k < n && d->kind && d->serial == me; k++) {
        struct du_event *e = &pending[k];
        if (d->changed) FROM_DIALOG(u, DU_APP_CALL(u, d->changed(u, e, d->sheet_ctx)));
        if (d->serial != me) {
            /* fx-owned-dialogs-2: the application closed or stacked on this
             * dialog. Its remaining events never reach whatever dialog is
             * current now; a closing button of the dialog it closed still
             * reports as before (DU_EV_DIALOG of a cleared dialog). */
            if (!stacked(u, me) && ((e->type == DU_EV_ACTIVATE && e->id <= ID_BUTTON && e->id > ID_BUTTON - 4) ||
                                   e->type == DU_EV_CANCEL || (e->type == DU_EV_COMMIT && e->id == ID_EDIT)))
                du_emit(u, (struct du_event){.type = DU_EV_DIALOG, .id = 0,
                                             .index = e->type == DU_EV_ACTIVATE ? ID_BUTTON - e->id : 0, .text = ""});
            break;
        }
        int consumed = 0;
        if (d->on_event) FROM_DIALOG(u, consumed = d->on_event(u, e));
        if (consumed) continue;
        int file = d->kind == DU_DLG_OPEN || d->kind == DU_DLG_SAVE;
        if (e->type == DU_EV_ACTIVATE && e->id <= ID_BUTTON && e->id > ID_BUTTON - 4) {
            int index = ID_BUTTON - e->id;
            if (file && index == 0) accept_file(u); else finish(u, index);
        } else if (e->type == DU_EV_ACTIVATE && e->id == ID_UP) parent_folder(u);
        else if ((e->type==DU_EV_SELECT || e->type==DU_EV_OPEN) && e->id==ID_PLACES && e->index>=0 && d->places && (unsigned)e->index<d->places->count) {
            if (!open_folder(u,d->places->entries[e->index].path)) du_set_text(&d->items[F_NAME],"");
            places_select(d);
        }
        else if (e->type == DU_EV_COMMIT && e->id == ID_NAME) accept_file(u);
        else if (e->type == DU_EV_COMMIT && e->id == ID_FOLDER) {
            const char *path = d->items[F_FOLDER].text;
            if (!strcmp(path, _("My Computer")) || !strcmp(path, "My Computer")) path = "";
            int r=open_folder(u,path);if(r && r!=-EINPROGRESS)folder_text(d);
        }
        else if (e->type == DU_EV_COMMIT && e->id == ID_EDIT) finish(u, 0);
        else if (e->type == DU_EV_COMMIT && d->accept) finish(u, 0);
        else if (e->type == DU_EV_CANCEL) finish(u, d->cancel);
    }
    sub_flush(u);
}

#define DIALOG_CALL(stmt) do { \
        void (*saved)(struct du_ui *, const struct du_event *, void *) = u->event; void *user = u->user; \
        u->event = dialog_event; u->user = &u->dialog; u->dialog.pending_count = 0; \
        stmt; \
        u->event = saved; u->user = user; process(u); \
    } while (0)

static int focusable(const struct du_widget *w) { return du_focusable(w) || (w->kind == DU_BUTTON && !w->disabled && !w->hidden); }

void du_dialog_route(struct du_ui *u, void (*fn)(struct du_ui *, struct du_widget *, int), struct du_widget *w, int arg)
{ DIALOG_CALL(fn(u, w, arg)); }

/* Menus raised inside a dialog deliver commands to that dialog controller. */
void du_dialog_menu_key(struct du_ui *u, unsigned code)
{ DIALOG_CALL(du_menu_key(u, code)); }
void du_dialog_menu_button(struct du_ui *u, int button, int down)
{ DIALOG_CALL(if (down) du_menu_press(u, button); else du_menu_release(u, button)); }

/* ---- file dialog hooks ---- */
static int file_event(struct du_ui *u, const struct du_event *e)
{
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d);
    struct du_widget *list = &d->items[F_LIST];
    if (e->type==DU_EV_CONTEXT && e->id==ID_LIST && !d->sub) { file_context(u,e); return 1; }
    if (e->type == DU_EV_ACTIVATE) {
        if (e->id==FILE_REFRESH) { file_refresh(u,NULL); return 1; }
        if (e->id==FILE_RENAME || e->id==FILE_DELETE || e->id==FILE_PROPERTIES) { file_item_begin(u,e->id); return 1; }
        if (e->id==FILE_OPEN) {
            struct du_event open={.type=DU_EV_OPEN,.id=ID_LIST,.index=(int)list->active};
            return file_event(u,&open);
        }
        if (e->id == ID_SUB_YES) { sub_yes(u); return 1; }
        if (e->id == ID_SUB_NO) { sub_no(u); return 1; }
        if (e->id == ID_SUB_CANCEL) { sub_no(u); return 1; }
        if (e->id == ID_NEWDIR) { file_newdir(u); return 1; }
        if (e->id == ID_VLIST || e->id == ID_VDETAILS || e->id == ID_VICONS) {
            list->view = e->id == ID_VLIST ? DU_LIST : e->id == ID_VICONS ? DU_ICONS : DU_DETAILS; list->scroll = list->hscroll = 0;
            du_invalidate(u, list->box); return 1;
        }
    }
    if (e->type == DU_EV_COMMIT && e->id == ID_SUB_EDIT) { sub_yes(u); return 1; }
    if (e->type == DU_EV_CANCEL && e->id == ID_SUB_EDIT) { sub_no(u); return 1; }
    if (e->type == DU_EV_CHANGE && e->id == ID_NAME) { f->selection_input = 0; return 0; }
    if (e->type == DU_EV_SELECT && e->id == ID_FOLDER) {
        if ((unsigned)e->index < f->look_count) {
            char path[DU_TEXT_MAX]; look_path(d, (unsigned)e->index, path);
            int r=open_folder(u,path);if(r && r!=-EINPROGRESS) {
                look_build(d);
                folder_text(d);
            }
        }
        return 1;
    }
    if (e->type == DU_EV_SELECT && e->id == ID_TYPE) {
        f->filter = e->index; d->result = e->index; f->typed[0] = 0;
        if (d->folder[0]) refilter(u); else computer_refresh(u);
        return 1;
    }
    if ((e->type == DU_EV_SELECT || e->type == DU_EV_OPEN) && e->id == ID_LIST) {
        if (e->index < 0 || (unsigned)e->index >= f->shown) return 1;
        if (!d->folder[0]) {
            if (e->type == DU_EV_SELECT) {
                for (unsigned i = 0; i < f->shown; i++) d->rows[i].selected = i == (unsigned)e->index;
                du_invalidate(u, list->box);
            } else {
                char path[DU_TEXT_MAX];
                snprintf(path, sizeof(path), "%s", d->places->entries[f->drive_place[f->map[e->index]]].path);
                open_folder(u, path);
            }
            return 1;
        }
        const struct du_file_item *entry = &d->entries[f->map[e->index]];
        if (e->type == DU_EV_SELECT) {
            int multi = d->kind == DU_DLG_OPEN && (f->flags & DU_FILE_ALLOW_MULTIPLE);
            if (multi && (u->modifiers & DU_SHIFT) && f->anchor >= 0) {
                unsigned lo = (unsigned)f->anchor < (unsigned)e->index ? (unsigned)f->anchor : (unsigned)e->index;
                unsigned hi = (unsigned)f->anchor > (unsigned)e->index ? (unsigned)f->anchor : (unsigned)e->index;
                for (unsigned i = 0; i < f->shown; i++) d->rows[i].selected = i >= lo && i <= hi;
                f->sel_gen++;   /* round 4: rows being made in turns are made again from this selection */
            } else if (multi && (u->modifiers & DU_CTRL)) {
                if (!e->keyboard || e->key == DU_KEY_SPACE) { d->rows[e->index].selected ^= 1; f->sel_gen++; }
                f->anchor = e->index;
            } else {
                for (unsigned i = 0; i < f->shown; i++) d->rows[i].selected = i == (unsigned)e->index;
                f->anchor = e->index;
                job_select_single(d, f, (unsigned)e->index);   /* round 4: and in the rows being made */
            }
            f->selection_input = 1;
            if (multi) selected_names(d);
            else if (!entry->directory) du_set_text(&d->items[F_NAME], entry->name);
            du_invalidate(u, list->box);
        } else if (entry->directory) {
            char path[DU_TEXT_MAX]; join(path, d->folder, entry->name); navigate(u, path);
        } else { du_set_text(&d->items[F_NAME], entry->name); accept_file(u); }
        return 1;
    }
    return 0;
}

static int file_key(struct du_ui *u, unsigned code)
{
    struct du_dialog *d = &u->dialog;
    struct file_state *f=FILE_STATE(d);
    if (!d->sub) {
        if (code == DU_KEY_F5) { file_refresh(u, NULL); return 1; }
        if (d->focus == F_LIST && (code == DU_KEY_MENU || (code == DU_KEY_F10 && u->modifiers == DU_SHIFT))) {
            struct du_widget *list = &d->items[F_LIST];
            struct du_rect at = f->shown && list->active < list->count ? du_list_label(list, list->active) : du_list_body(list);
            struct du_event context = {.type = DU_EV_CONTEXT, .id = ID_LIST, .index = f->shown ? (int)list->active : -1,
                                       .x = at.x + 8, .y = at.y + (f->shown ? at.h : 8), .keyboard = 1};
            file_context(u, &context); return 1;
        }
        if (d->focus == F_LIST && code == DU_KEY_F2) { file_item_begin(u, FILE_RENAME); return 1; }
        /* Delete and Shift+Delete both raise the explicitly permanent prompt
         * (the picker has no Recycle Bin path); No is the default answer. */
        if (d->focus == F_LIST && code == DU_KEY_DELETE) { file_item_begin(u, FILE_DELETE); return 1; }
        if (code == DU_KEY_F4) { du_combo_drop(u, &d->items[F_FOLDER], 1); return 1; }
        if (code == DU_KEY_BACKSPACE && (d->focus == F_LIST || d->focus == F_PLACES)) { parent_folder(u); return 1; }
        return 0;
    }
    struct du_widget *fw = d->focus >= 0 && (unsigned)d->focus < d->count ? &d->items[d->focus] : NULL;
    if (code == DU_KEY_ESC) { sub_no(u); return 1; }
    int two = !d->items[F_SUB_NO].hidden;
    if (code == DU_KEY_TAB) {
        static const int order[4] = {F_SUB_EDIT, F_SUB_YES, F_SUB_NO, F_SUB_CANCEL};
        int at = 0; for (int i = 0; i < 4; i++) if (order[i] == d->focus) at = i;
        for (int n = 1; n <= 4; n++) {
            int next = order[(at + (u->modifiers & DU_SHIFT ? 4 - n : n)) % 4];
            if (!d->items[next].hidden) { d->focus = next; break; }
        }
        dialog_damage(u); return 1;
    }
    if (fw && fw->kind == DU_EDIT) {
        if (code == DU_KEY_ENTER) { sub_yes(u); return 1; }
        int handled = 0; DIALOG_CALL(handled = du_widget_key(u, fw, code)); (void)handled; return 1;
    }
    if (code == DU_KEY_ENTER || code == DU_KEY_SPACE) { if (d->focus == F_SUB_NO || d->focus == F_SUB_CANCEL) sub_no(u); else sub_yes(u); return 1; }
    if (two && (code == DU_KEY_LEFT || code == DU_KEY_RIGHT || code == DU_KEY_UP || code == DU_KEY_DOWN)) {
        if (d->sub == SUB_CREATE) {
            const int order[] = {F_SUB_YES, F_SUB_NO, F_SUB_CANCEL};
            int at = d->focus == F_SUB_YES ? 0 : d->focus == F_SUB_NO ? 1 : 2;
            d->focus = order[(at + (code == DU_KEY_LEFT || code == DU_KEY_UP ? 2 : 1)) % 3];
        } else d->focus = d->focus == F_SUB_YES ? F_SUB_NO : F_SUB_YES;
        dialog_damage(u); return 1;
    }
    unsigned saved = u->modifiers; u->modifiers &= ~DU_ALT;
    unsigned ch = du_key_char(u, code); u->modifiers = saved;
    if (ch >= 'A' && ch <= 'Z') ch += 32;
    if (ch == 'y' || ch == 'o') sub_yes(u); else if ((ch == 'n' && two) || (ch == 'c' && d->sub == SUB_CREATE)) sub_no(u);
    return 1;
}

int du_file_menu_command(struct du_ui *u, int command, int owner)
{
    if (owner!=ID_LIST || (u->dialog.kind!=DU_DLG_OPEN && u->dialog.kind!=DU_DLG_SAVE)) return 0;
    struct du_event event={.type=DU_EV_ACTIVATE,.id=command,.index=owner};
    int consumed=0;
    FROM_DIALOG(u, consumed=file_event(u,&event));
    sub_flush(u);
    return consumed;
}

static int file_press(struct du_ui *u, int button, int x, int y)
{
    (void)button;
    struct du_dialog *d = &u->dialog;
    if (!d->sub) return 0;
    for (unsigned i = F_SUB_YES; i <= F_SUB_CANCEL; i++)
        if (!d->items[i].hidden && du_contains(d->items[i].box, x, y)) return 0;
    return 1;   /* the panel is modal over the dialog */
}

static void file_draw(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog; struct file_state *f = FILE_STATE(d);
    struct du_canvas *c = &u->canvas;
    if (f->fill.active) {
        /* fx-bigfolders round 2: rows shown, more being read: Files' status text, in the list's corner (the picker
         * has no status bar), clear of the scroll bars */
        const char *text = _("Loading...");
        struct du_rect list = d->items[F_LIST].box;
        int w = du_text_width(text) + 12, h = desk_font_line(desk_theme->font_ui) + 6;
        struct du_rect tag = {list.x + list.w - w - 22, list.y + list.h - h - 22, w, h};
        if (tag.x > list.x && tag.y > list.y) {
            du_fill(c, tag, DU_FACE); du_edge(c, tag, DU_RAISED_THIN);
            du_text(c, tag.x + 6, tag.y + 3, text, DU_INK);
        }
    }
    if (!d->sub || f->sub_window || f->deferred) return;   /* fx-owned-dialogs-2: the prompt has its own window */
    struct du_rect pr = {d->box.x + f->panel_dx, d->box.y + f->panel_dy, f->panel_w, f->panel_h};
    du_shadow(c, pr, 4);
    du_fill(c, pr, DU_FACE); du_edge(c, pr, DU_RAISED);
    int icon = f->sub_icon, tx = pr.x + 14 + (icon ? 46 : 0);
    if (icon && du_message_icon_name(icon)) du_icon_draw(c, pr.x + 14, pr.y + 16, du_icon_for(du_message_icon_name(icon), 32), DU_ICON_NORMAL);
    struct du_rect body = {tx, pr.y + 16, pr.x + pr.w - 14 - tx, pr.h};
    int lines = du_text_wrap(NULL, body, f->sub_text, 0), th = lines * (desk_font_line(desk_theme->font_ui) + 1);
    if (icon && th < 32) body.y += (32 - th) / 2;
    du_text_wrap(c, body, f->sub_text, DU_INK);
    for (unsigned i = F_SUB_YES; i <= F_SUB_CANCEL; i++) {
        struct du_widget *w = &d->items[i];
        if (w->hidden) continue;
        if (w->kind == DU_BUTTON) w->def = d->sub == SUB_CONFIRM || d->sub == SUB_CREATE || d->sub==SUB_DELETE ? i == F_SUB_NO : i == F_SUB_YES;
        struct du_rect old = c->clip; c->clip = du_intersection(old, w->box);
        du_draw_widget(u, w, d->focus == (int)i && u->focused_window);
        c->clip = old;
    }
}

void du_dialog_wheel(struct du_ui *u, int detents)
{
    struct du_dialog *d=&u->dialog;
    if (d->dragging || d->capture>=0 || !du_contains(d->box,u->mouse_x,u->mouse_y)) return;
    for (unsigned i=d->count;i>0;i--) {
        struct du_widget *w=&d->items[i-1];
        if (w->hidden || !du_contains(w->box,u->mouse_x,u->mouse_y)) continue;
        DIALOG_CALL(du_widget_wheel(u,w,detents));
        return;
    }
}

static void dialog_key(struct du_ui *u, unsigned code);
void du_dialog_key(struct du_ui *u, unsigned code) { dialog_key(u, code); sub_flush(u); }
static void dialog_key(struct du_ui *u, unsigned code)
{
    struct du_dialog *d = &u->dialog;
    struct du_widget *f = d->focus >= 0 && (unsigned)d->focus < d->count ? &d->items[d->focus] : NULL;
    if (f && !du_focusable(f)) f = NULL;
    int consumed = 0;
    if (d->on_key) FROM_DIALOG(u, consumed = d->on_key(u, code));
    if (consumed) return;
    if (f && f->hotkey_capture) {
        int handled=0;DIALOG_CALL(handled=du_hotkey_key(u,f,code));if(handled)return;
    }
    if (code == DU_KEY_ESC) { finish(u, d->cancel); return; }
    if (d->sheet && code == DU_KEY_TAB && (u->modifiers & DU_CTRL) && !(u->modifiers & DU_ALT)) {
        struct du_widget *tabs = &d->items[3];
        if (tabs->count) {
            tabs->active = (tabs->active + ((u->modifiers & DU_SHIFT) ? tabs->count - 1 : 1)) % tabs->count;
            if (d->changed) FROM_DIALOG(u, DU_APP_CALL(u, d->changed(u, &(struct du_event){.type=DU_EV_SELECT, .id=ID_BAR, .index=(int)tabs->active}, d->sheet_ctx)));
            dialog_damage(u);
        }
        return;
    }
    if (code == DU_KEY_TAB && !(u->modifiers & (DU_CTRL | DU_ALT)) &&
        !(f && f->accepts_tab && (f->kind == DU_TEXTAREA || f->kind == DU_CANVAS))) {
        int next = du_nav_next(d->items,d->count,d->focus,(u->modifiers & DU_SHIFT) != 0);
        if (next >= 0) { d->focus = next; du_nav_select(&d->items[next]); }
        dialog_damage(u); return;
    }
    unsigned saved = u->modifiers; u->modifiers &= ~DU_ALT;
    unsigned ch = du_key_char(u, code); u->modifiers = saved;
    if (!(u->modifiers & DU_CTRL) && !u->keys[DU_KEY_RALT] &&
        ((u->modifiers & DU_ALT) || !f || (f->kind != DU_EDIT && f->kind != DU_TEXTAREA &&
          f->kind != DU_LISTVIEW && f->kind != DU_TREE && f->kind != DU_COMBO))) {
        int next = du_nav_mnemonic(d->items,d->count,d->focus,ch);
        if (next >= 0) {
            d->focus = next;
            struct du_widget *w = &d->items[next];
            du_nav_select(w);
            /* fx-w98audit (Win32 dialog keyboard interface): a mnemonic shared
             * by several controls only moves the focus; a button is pressed
             * when its mnemonic is unique or it is the default button. */
            unsigned sharing = 0;
            for (unsigned k = 0; k < d->count; k++)
                if (!d->items[k].hidden && !d->items[k].disabled && du_mnemonic(d->items[k].text) == (ch >= 'A' && ch <= 'Z' ? ch + 32 : ch)) sharing++;
            if (sharing > 1 && !w->def && (w->kind == DU_BUTTON || w->kind == DU_TOOLBUTTON || w->kind == DU_CHECKBOX || w->kind == DU_RADIO)) {
                dialog_damage(u); return;
            }
            if (w->kind == DU_BUTTON && (unsigned)next < d->buttons) {
                if ((d->kind == DU_DLG_OPEN || d->kind == DU_DLG_SAVE) && next == 0) accept_file(u);
                else finish(u,next);
            } else if (w->kind == DU_BUTTON || w->kind == DU_TOOLBUTTON || w->kind == DU_CHECKBOX || w->kind == DU_RADIO) {
                DIALOG_CALL(du_widget_key(u,w,DU_KEY_SPACE));
            }
            dialog_damage(u); return;
        }
    }
    /* fx-w98audit: Enter in a list inside a dialog presses the default button
     * (Win32 dialog manager: a list box or list view does not want Enter;
     * IsDialogMessage sends it to the default push button). File dialogs keep
     * Enter on the list: it opens a folder or accepts the file there. */
    int list_enter = code == DU_KEY_ENTER && f && f->kind == DU_LISTVIEW && d->kind != DU_DLG_OPEN && d->kind != DU_DLG_SAVE;
    if (list_enter) {
        list_enter = 0;
        for (unsigned i = 0; i < d->buttons; i++) if (d->items[i].def && du_focusable(&d->items[i])) list_enter = 1;
    }
    if (f && !list_enter && !(code == DU_KEY_ENTER && f->kind == DU_EDIT) && (f->kind == DU_TOOLBUTTON || f->kind == DU_EDIT || f->kind == DU_TEXTAREA || f->kind == DU_LISTVIEW || f->kind == DU_TREE || f->kind == DU_TABS ||
              f->kind == DU_COMBO || f->kind == DU_TRACKBAR)) {
        int handled = 0; DIALOG_CALL(handled = du_widget_key(u, f, code)); if (handled) return;
    }
    if (f && (f->kind == DU_CHECKBOX || f->kind == DU_RADIO)) {
        int handled = 0; DIALOG_CALL(handled = du_widget_key(u, f, code)); if (handled) return;
    }
    if ((code == DU_KEY_ENTER || code == DU_KEY_SPACE) && f && f->kind == DU_BUTTON && (unsigned)d->focus >= d->buttons && f->id != ID_UP) {
        DIALOG_CALL(du_post(u, DU_EV_ACTIVATE, f->id, 0)); return;   /* a button that is not one of the closing buttons */
    }
    if (code == DU_KEY_ENTER || (code == DU_KEY_SPACE && f && f->kind == DU_BUTTON)) {
        if (d->sheet && f && f->kind==DU_BUTTON && (unsigned)d->focus>=d->buttons) {
            DIALOG_CALL(du_widget_key(u,f,code)); return;
        }
        int index = f && f->kind == DU_BUTTON ? (f->id == ID_UP ? -1 : ID_BUTTON - f->id) : 0;
        if (!f || f->kind != DU_BUTTON)
            for (unsigned i = 0; i < d->buttons; i++) if (d->items[i].def) { index = (int)i; break; }
        if (index >= 0 && (unsigned)index < d->buttons && !du_focusable(&d->items[index])) return;
        if (f && f->id == ID_UP) { parent_folder(u); return; }
        if ((d->kind == DU_DLG_OPEN || d->kind == DU_DLG_SAVE) && index == 0) accept_file(u); else finish(u, index);
        return;
    }
    if ((code == DU_KEY_LEFT || code == DU_KEY_RIGHT || code == DU_KEY_UP || code == DU_KEY_DOWN) && f && f->kind == DU_BUTTON && (unsigned)d->focus < d->buttons) {
        int step = code == DU_KEY_LEFT || code == DU_KEY_UP ? -1 : 1;
        for (unsigned n = 0; n < d->buttons; n++) {
            d->focus = (d->focus + step + (int)d->buttons) % (int)d->buttons;
            if (du_focusable(&d->items[d->focus])) break;
        }
        dialog_damage(u); return;
    }

}

/* The close button's hit box: the same place and size as on every window (theme.c). */
static struct du_rect close_box(const struct du_dialog *d)
{
    int b[4];
    desk_title_button_box(d->box.x, d->box.y, d->box.w, DESK_TB_CLOSE, b);
    return (struct du_rect){b[0], b[1], b[2], b[3]};
}

/* G15: the "?" button takes the slot of minimise, as in a WS_EX_CONTEXTHELP frame. */
struct du_rect du_dialog_help_box(const struct du_ui *u)
{
    const struct du_dialog *d = &u->dialog;
    int b[4] = {0, 0, 0, 0};
    if (d->kind && d->help_button) desk_title_button_box(d->box.x, d->box.y, d->box.w, DESK_TB_HELP, b);
    return (struct du_rect){b[0], b[1], b[2], b[3]};
}
void du_dialog_help_button(struct du_ui *u, int on)
{
    struct du_dialog *d = &u->dialog;
    if (!d->kind) return;
    d->help_button = on != 0; d->help_hot = 0; dialog_damage(u);
}
struct du_widget *du_dialog_item_at(struct du_ui *u, int x, int y)
{
    struct du_dialog *d = &u->dialog;
    for (unsigned i = d->count; i > 0; i--)
        if (!d->items[i - 1].hidden && du_contains(d->items[i - 1].box, x, y)) return &d->items[i - 1];
    return NULL;
}

static void dialog_press(struct du_ui *u, int button);
void du_dialog_press(struct du_ui *u, int button) { dialog_press(u, button); sub_flush(u); }
static void dialog_press(struct du_ui *u, int button)
{
    struct du_dialog *d = &u->dialog;
    int x = u->mouse_x, y = u->mouse_y;
    /* A control-free custom surface owns its entire pointer route, including
     * clicks outside its bounds (Help context popups dismiss on any click). */
    int consumed = 0;
    if (!d->count && d->on_draw && d->on_press) FROM_DIALOG(u, consumed = d->on_press(u,button,x,y));
    if (consumed) return;
    if (!du_contains(d->box, x, y)) {
        /* fx-nestdlg: a press on the window or on a dialog below this one,
         * all disabled by this modal dialog (in its own window the desktop
         * does this, desk_modal_alert). */
        if (!u->dialog_shown && !d->modeless && !d->popup) modal_alert(u);
        return;
    }
    if (button == 1 && du_contains(close_box(d), x, y)) { finish(u, d->cancel); return; }
    if (button == 1 && d->help_button && du_contains(du_dialog_help_box(u), x, y)) { du_context_help(u, 1); dialog_damage(u); return; }
    if (button == 1 && y < body_y(d)) { d->dragging = 1; d->drag_x = x - d->box.x; d->drag_y = y - d->box.y; return; }
    if (d->on_press) FROM_DIALOG(u, consumed = d->on_press(u, button, x, y));
    if (consumed) return;
    for (unsigned i = d->count; i > 0; i--) {
        struct du_widget *w = &d->items[i - 1];
        if (w->hidden || !du_contains(w->box, x, y)) continue;
        if (focusable(w) && w->kind != DU_TOOLBUTTON) d->focus = (int)i - 1;
        if (button == 1) d->capture = (int)i - 1;
        DIALOG_CALL(du_widget_press(u, w, button, x, y));
        dialog_damage(u);
        return;
    }
}

void du_dialog_motion(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog;
    int hot = !d->dragging && du_contains(close_box(d), u->mouse_x, u->mouse_y);
    if (hot != d->close_hot) { d->close_hot = hot; dialog_damage(u); }
    {   /* tooltips of the control under the pointer */
        struct du_widget *under = NULL;
        if (!d->dragging && d->capture < 0)
            for (unsigned i = d->count; i > 0 && !under; i--)
                if (!d->items[i - 1].hidden && du_contains(d->items[i - 1].box, u->mouse_x, u->mouse_y)) under = &d->items[i - 1];
        du_tip_motion(u, under);
    }
    int help_hot = !d->dragging && d->help_button && du_contains(du_dialog_help_box(u), u->mouse_x, u->mouse_y);
    if (help_hot != d->help_hot) { d->help_hot = help_hot; dialog_damage(u); }
    if (d->dragging) {
        int nx = u->mouse_x - d->drag_x, ny = u->mouse_y - d->drag_y;
        if (nx < -d->box.w + 40) nx = -d->box.w + 40;
        if (nx > u->canvas.width - 40) nx = u->canvas.width - 40;
        if (ny < 0) ny = 0;
        if (ny > u->canvas.height - 20) ny = u->canvas.height - 20;
        dialog_damage(u);
        int dx = nx - d->box.x, dy = ny - d->box.y;
        d->box.x += dx; d->box.y += dy;
        for (unsigned i = 0; i < d->count; i++) { d->items[i].box.x += dx; d->items[i].box.y += dy; }
        dialog_damage(u); return;
    }
    if (d->capture >= 0 && (unsigned)d->capture < d->count) {
        struct du_widget *w = &d->items[d->capture];
        DIALOG_CALL(du_widget_motion(u, w, u->mouse_x, u->mouse_y));
    }
}

void du_dialog_release(struct du_ui *u, int button)
{
    struct du_dialog *d = &u->dialog;
    if (button == 1 && d->dragging) { d->dragging = 0; return; }
    if (d->capture >= 0 && (unsigned)d->capture < d->count) {
        struct du_widget *w = &d->items[d->capture];
        if (button == 1) d->capture = -1;
        DIALOG_CALL(du_widget_release(u, w, button, u->mouse_x, u->mouse_y));
    }
}

void du_draw_dialog(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog;
    if (!d->kind) return;
    if (!d->count && d->on_draw) { struct du_rect keep=u->canvas.clip; d->on_draw(u); u->canvas.clip=keep; return; }
    struct desk_theme role; const struct desk_theme *saved=desk_theme;
    if(d->kind==DU_DLG_MESSAGE) saved=desk_theme_role(&role,AP_MESSAGE);
    struct du_canvas *c = &u->canvas;
    struct du_rect b = d->box;
    const struct desk_theme *t = desk_theme;
    if (!u->dialog_view) {   /* fx-owned-dialogs: an owned window's frame is the desktop's */
        if (t->shadow_size) du_shadow(c, b, t->shadow_size);
        /* The frame of every window (theme.c desk_paint_frame): same title bar,
         * height, close button, outline and corners; a modal dialog has only
         * the close button (it cannot be minimised or rolled up on its own). */
        struct du_rect v = du_intersection(c->clip, (struct du_rect){0, 0, c->width, c->height});
        struct desk_paint p = {c->pixels, c->width, c->height, v.x, v.y, v.w, v.h};
        struct desk_frame_style style = {.title = d->title, .active = !!u->focused_window != du_dialog_flash_inverted(u), .buttons = DESK_TB_CLOSE,
                                         .hot = d->close_hot && du_contains(close_box(d), u->mouse_x, u->mouse_y) ? DESK_TB_CLOSE : 0};
        if (d->help_button) style.buttons |= DESK_TB_HELP;
        if (d->help_button && d->help_hot) style.hot = DESK_TB_HELP;
        desk_paint_frame(&p, b.x, b.y, b.w, b.h, &style);
    }
    int top = body_y(d);
#ifdef CIUKI_TEXT_AUDIT
    extern void ciuki_layout_audit(const struct du_widget *, unsigned, struct du_rect);
    ciuki_layout_audit(d->items,d->count,(struct du_rect){b.x+DESK_FRAME_BORDER,top,
        b.w-2*DESK_FRAME_BORDER,b.h-(top-b.y)-DESK_FRAME_BORDER});
#endif
    if (d->kind == DU_DLG_MESSAGE) {
        int ix = b.x + 16, tx = ix + (d->icon ? 46 : 0);
        int bottom = d->items[0].box.y - 18;
        struct du_rect body = {tx, top + 16, b.x + b.w - 16 - tx, bottom - top - 16};
        int lines = du_text_wrap(NULL,body,d->text,0);
        int th = lines * (desk_font_line(t->font_ui)+1);
        if (d->icon && th<32) { body.y+=(32-th)/2; body.h-=(32-th)/2; }
        if (d->icon_pixels) du_icon_blit(c, ix, top + 16, d->icon_pixels, 32, DU_ICON_NORMAL);
        else if (du_message_icon_name(d->icon)) du_icon_draw(c, ix, top + 16, du_icon_for(du_message_icon_name(d->icon), 32), DU_ICON_NORMAL);
        du_text_wrap(c,body,d->text,DU_INK);
    } else if (d->sheet) {
        /* The tab control draws its page background before the body; a form
         * (du_form_dialog) has no tabs and its text starts at the top. */
        if (d->sheet == 1) {
            du_draw_widget(u, &d->items[3], d->focus == 3 && u->focused_window);
            draw_text(c, b.x + 24, top + 42, b.w - 48, d->text);
        } else draw_text(c, b.x + 14, top + 12, b.w - 28, d->text);
        if (d->paint) d->paint(u, d->sheet_ctx);
    } else if (d->kind == DU_DLG_INPUT || d->kind == DU_DLG_PROGRESS) {
        draw_text(c, b.x + 14, top + 12, b.w - 28, d->text);
    }
    int focus_button = d->focus >= 0 && (unsigned)d->focus < d->buttons;
    for (unsigned i = 0; i < d->count; i++) {
        struct du_widget *w = &d->items[i];
        if (w->hidden || (d->sheet && i == 3) || (d->overlay && i >= d->overlay)) continue;
        uint8_t declared_default = w->def;
        if (w->kind == DU_BUTTON && i < d->buttons && focus_button) w->def = (int)i == d->focus;
        struct du_rect old = c->clip;
        c->clip = du_intersection(old, w->box);
        du_draw_widget(u, w, d->focus == (int)i && u->focused_window);
        w->def = declared_default;
        c->clip = old;
    }
    if (d->on_draw) { struct du_rect keep = c->clip; d->on_draw(u); c->clip = keep; }
    du_draw_masked_caret(u);
    desk_theme=saved;
}

/* ---- fx-owned-dialogs: the dialog's own window ----
 * Windows 98 (docs/design/owned-windows.md): DialogBox, MessageBox,
 * PropertySheet and the common dialogs create top-level windows owned by
 * the calling window. The window glue (client.c) creates that window for
 * u->dialog and calls du_dialog_window with its client canvas; the toolkit
 * then handles the window's input and paint in the dialog's view. */
void du_dialog_window(struct du_ui *u, uint32_t *pixels, int width, int height)
{
    if (u->dialog_view) du_view_leave(u, 1);
    if (!pixels) {
        if (u->popup && u->popup_in_dialog) du_menu_close(u);
        u->popup_in_dialog = 0;
        u->dialog_shown = 0; u->dialog_dirty = 0; u->dialog_focused = 0;
        u->dialog_canvas = (struct du_canvas){0};
        return;
    }
    u->dialog_canvas = (struct du_canvas){pixels, width, height, {0, 0, width, height}};
    u->dialog_shown = 1; u->dialog_dirty = 1; u->dialog_focused = 0;
    u->view_mouse_x = u->view_mouse_y = -1; u->view_capture = u->view_hover = -1;
}
/* Move the dialog and its controls by (dx, dy): an owned dialog that has to
 * be drawn inside the window after all (the desktop refused its window). */
void du_dialog_shift(struct du_ui *u, int dx, int dy)
{
    struct du_dialog *d = &u->dialog;
    d->box.x += dx; d->box.y += dy;
    for (unsigned i = 0; i < d->count && i < DU_DIALOG_ITEMS; i++) { d->items[i].box.x += dx; d->items[i].box.y += dy; }
}
int du_view_enter(struct du_ui *u)
{
    if (!u->dialog_shown || u->dialog_view) return 0;
    struct du_canvas c = u->canvas; u->canvas = u->dialog_canvas; u->view_canvas = c;
    int x = u->mouse_x, y = u->mouse_y; u->mouse_x = u->view_mouse_x; u->mouse_y = u->view_mouse_y; u->view_mouse_x = x; u->view_mouse_y = y;
    int capture = u->capture, hover = u->hover; u->capture = u->view_capture; u->hover = u->view_hover;
    u->view_capture = capture; u->view_hover = hover;
    u->view_focused = u->focused_window; u->focused_window = u->dialog_focused;
    u->dialog_view = 1;
    return 1;
}
void du_view_leave(struct du_ui *u, int entered)
{
    if (!entered || !u->dialog_view) return;
    u->dialog_canvas = u->canvas; u->canvas = u->view_canvas;
    int x = u->mouse_x, y = u->mouse_y; u->mouse_x = u->view_mouse_x; u->mouse_y = u->view_mouse_y; u->view_mouse_x = x; u->view_mouse_y = y;
    int capture = u->capture, hover = u->hover; u->capture = u->view_capture; u->hover = u->view_hover;
    u->view_capture = capture; u->view_hover = hover;
    u->dialog_focused = u->focused_window; u->focused_window = u->view_focused;
    u->dialog_view = 0;
}
int du_view_main(struct du_ui *u)
{
    if (!u->dialog_view) return 0;
    du_view_leave(u, 1);
    return 1;
}
void du_view_restore(struct du_ui *u, int left)
{ if (left) (void)du_view_enter(u); }
/* The dialog window's Close (caption button, Alt+F4, the desktop's close):
 * as its close button inside the window, IDCANCEL (WM_CLOSE of a dialog). */
void du_dialog_cancel(struct du_ui *u)
{
    struct du_dialog *d = &u->dialog;
    if (!d->kind) return;
    if (u->dialog_parked) { du_dialog_close(u); return; }   /* a refused dialog reports nothing */
    if (!d->count && d->on_draw) { du_dialog_close(u); return; }
    finish(u, d->cancel);
}
