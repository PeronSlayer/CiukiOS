/* SPDX-License-Identifier: MIT
 * Private libdeskui interfaces shared by the widget modules. */
#ifndef CIUKI_DESKUI_INTERNAL_H
#define CIUKI_DESKUI_INTERNAL_H
/* Call after du_clipboard_get: transport failure must not replace selection. */
int du_clipboard_paste_ready(void);
/* fx-sshchk round 5: a DESK_SETTING_CHANGED the window received (section
 * 1..DESK_SETTING_LAST, flags DESK_SETTING_NOTIFY for a change, value). */
void du_setting_note(unsigned section, unsigned flags, unsigned value);
unsigned du_shell_state_bits(void);   /* the desktop's DESK_SHELLSTATE_* bits, 0 before the first */
/* fx-uiperf round 2: how many SHELLSTATE records (a change or the current value a new window receives) this
 * process's windows took; Files' folder windows share the value only after one came (apps/files/app.c). */
unsigned du_shell_state_serial(void);
#include "deskui.h"
/* Cancel pointer interaction without inventing keyboard releases. */
void du_pointer_release(struct du_ui *);
int du_file_menu_command(struct du_ui *, int command, int owner);
void du_control_help(struct du_widget *);
int du_tree_command(struct du_ui *, struct du_widget *, unsigned);

#define DU_MENUBAR (desk_appearance_active ? desk_menu_bar() : 20)   /* fx-xprocwin round 6: iMenuHeight + 2 */
#define DU_DOUBLE_CLICK_NS 500000000ull

void du_region_add(struct du_rect *, unsigned *, struct du_rect);
void du_caret_restart(struct du_ui *);
/* Custom append-only secret controls publish only measured mask geometry.
 * Canvas cursor records its width, offset the inset; text stays private. */
void du_masked_field(struct du_widget *,const char *mask,unsigned inset);
void du_draw_masked_caret(struct du_ui *);
void du_emit(struct du_ui *, struct du_event);
int du_focusable(const struct du_widget *);
int du_nav_next(const struct du_widget *, unsigned count, int focus, int back);
int du_nav_mnemonic(const struct du_widget *, unsigned count, int focus, unsigned ch);
unsigned du_mnemonic(const char *);
void du_nav_select(struct du_widget *);
void du_draw_widget(struct du_ui *, struct du_widget *, int focused);
int du_widget_key(struct du_ui *, struct du_widget *, unsigned code);
int du_widget_wheel(struct du_ui *, struct du_widget *, int detents);
int du_widget_hwheel(struct du_ui *, struct du_widget *, int detents);   /* fx-usbhid */
int du_widget_press(struct du_ui *, struct du_widget *, int button, int x, int y);
void du_widget_motion(struct du_ui *, struct du_widget *, int x, int y);
void du_widget_release(struct du_ui *, struct du_widget *, int button, int x, int y);
void du_edit_insert(struct du_widget *, const char *);
int du_hotkey_key(struct du_ui *, struct du_widget *, unsigned code);
int du_edit_key(struct du_ui *, struct du_widget *, unsigned code);
void du_edit_press(struct du_widget *, int x, int extend);
void du_edit_press_at(struct du_widget *, int x, int y, int extend);   /* fx-renameedit: a wrapped label editor's line */
void du_draw_edit(struct du_canvas *, struct du_widget *, int focused);
struct du_rect du_edit_caret(struct du_widget *);
void du_text_font_n(struct du_canvas *, int font, int x, int y, const char *, size_t cells, uint32_t);   /* fx-renameedit: a label editor's font */
void du_draw_button(struct du_canvas *, const struct du_widget *, int focused);
/* fx-vmpolish: where a push button's label starts: centred in the box with an
 * icon of `icon` pixels before it (0: none), the capitals centred in height. */
void du_button_text_at(struct du_rect box, const char *text, int icon, int *x, int *y);

/* list.c */
size_t du_label_wrap_line(int font, const char *s, int room);   /* fx-renameedit: the icon label's line break */
void du_draw_list(struct du_canvas *, struct du_widget *, int focused, int window_focused);
void du_draw_tree(struct du_canvas *, struct du_widget *, int focused, int window_focused);
int du_list_key(struct du_ui *, struct du_widget *, unsigned code);
int du_list_press(struct du_ui *, struct du_widget *, int button, int x, int y);
void du_list_motion(struct du_ui *, struct du_widget *, int x, int y);
void du_list_release(struct du_ui *, struct du_widget *);
#define DU_TIMER_BAND (-0x4642)   /* fx-19: toolkit-owned marquee auto-scroll timer */
void du_list_band_tick(struct du_ui *, struct du_widget *);
void du_list_scrolled(struct du_ui *, struct du_widget *, int old_v, int old_h);
int du_list_wheel(struct du_widget *, int detents);
int du_list_hwheel(struct du_widget *, int detents);   /* fx-usbhid */

/* Scrollbar geometry shared by standalone and embedded scrollbars. */
struct du_sb { struct du_rect box; int vertical, value, total, page; };
void du_sb_draw(struct du_canvas *, const struct du_sb *, int pressed_part);
int du_sb_part(const struct du_sb *, int x, int y);   /* 1 dec, 2 page dec, 3 thumb, 4 page inc, 5 inc */
int du_sb_apply(const struct du_sb *, int part);
int du_sb_drag(const struct du_sb *, int x, int y, int grab);
int du_sb_grab(const struct du_sb *, int x, int y);
int du_sb_clamp(int value, int total, int page);
int du_wheel_value(int value, int detents, int total, int page);

int du_text_menu(struct du_ui *, struct du_widget *, int keyboard, int x, int y);
void du_text_menu_command(struct du_ui *, unsigned command);

/* menu.c */
void du_draw_menus(struct du_ui *);
int du_menu_key(struct du_ui *, unsigned code);
int du_menu_press(struct du_ui *, int button);
void du_menu_motion(struct du_ui *);
int du_menu_release(struct du_ui *, int button);
int du_menu_accelerator(struct du_ui *, unsigned code);
int du_menu_mnemonic(struct du_ui *, unsigned ch);

/* controls.c (G16) */
#define DU_TIMER_REPEAT (-0x4650)   /* held up-down arrow or trackbar page click */
void du_draw_combo(struct du_canvas *, struct du_widget *, int focused, int window_focused);
int du_combo_key(struct du_ui *, struct du_widget *, unsigned code);
int du_combo_press(struct du_ui *, struct du_widget *, int button, int x, int y);
void du_combo_overlay_key(struct du_ui *, unsigned code);
void du_combo_overlay_motion(struct du_ui *);
void du_combo_overlay_button(struct du_ui *, int button, int down);
void du_combo_overlay_wheel(struct du_ui *, int detents);
void du_draw_trackbar(struct du_canvas *, struct du_widget *, int focused);
int du_trackbar_key(struct du_ui *, struct du_widget *, unsigned code);
int du_trackbar_wheel(struct du_ui *, struct du_widget *, int detents);
int du_trackbar_press(struct du_ui *, struct du_widget *, int button, int x, int y);
void du_trackbar_motion(struct du_ui *, struct du_widget *, int x, int y);
void du_trackbar_release(struct du_ui *, struct du_widget *);
void du_draw_updown(struct du_canvas *, struct du_widget *);
int du_updown_press(struct du_ui *, struct du_widget *, int button, int x, int y);
void du_updown_motion(struct du_ui *, struct du_widget *, int x, int y);
void du_updown_release(struct du_ui *, struct du_widget *);
int du_updown_buddy_key(struct du_ui *, struct du_widget *edit, unsigned code);
void du_repeat_tick(struct du_ui *);
void du_undo_note(struct du_ui *, struct du_widget *, const char *old_text, size_t old_cursor, size_t old_anchor, int kind);
void du_tip_hide(struct du_ui *);
void du_help_tip_hide(struct du_ui *);
void du_help_tip_show(struct du_ui *, const char *text);
void du_tip_motion(struct du_ui *, struct du_widget *under);
void du_tip_tick(struct du_ui *);
uint64_t du_tip_deadline(const struct du_ui *);
void du_draw_overlays(struct du_ui *);
void du_overlays_forget(struct du_ui *, const struct du_widget *items, unsigned count);

/* dialog.c */
/* Run fn(u, w, arg) with the dialog's event capture, as for a control of the dialog. */
void du_dialog_route(struct du_ui *, void (*fn)(struct du_ui *, struct du_widget *, int), struct du_widget *, int arg);
struct du_widget *du_dialog_item(struct du_ui *, unsigned index, enum du_kind, int id, const char *text);
/* 0 built as the current dialog; 1 refused (DU_DIALOG_DEPTH), built in the
 * scratch that du_dialog_unpark discards; -1 refused, build nothing. */
int du_dialog_begin(struct du_ui *, enum du_dialog_kind, int id, const char *title, const char *text);
void du_dialog_unpark(struct du_ui *);
void du_dialog_place(struct du_ui *, int w, int h);
void du_dialog_damage(struct du_ui *);
int du_dialog_body_y(const struct du_dialog *);
void du_dialog_finish(struct du_ui *, int index, const char *text);   /* close, then DU_EV_DIALOG */
void du_draw_dialog(struct du_ui *);
void du_dialog_key(struct du_ui *, unsigned code);
void du_dialog_menu_key(struct du_ui *, unsigned code);
void du_dialog_menu_button(struct du_ui *, int button, int down);
void du_dialog_wheel(struct du_ui *, int detents);
void du_dialog_press(struct du_ui *, int button);
void du_dialog_motion(struct du_ui *);
void du_dialog_release(struct du_ui *, int button);
void du_dialog_tick(struct du_ui *);
uint64_t du_dialog_deadline(const struct du_ui *);
/* fx-owned-dialogs (docs/design/owned-windows.md). The input or paint at hand
 * concerns the dialog: always for a dialog drawn inside the window, and for
 * a dialog in its own owned window only while the toolkit handles that
 * window (dialog_view). */
static inline int du_dialog_active(const struct du_ui *u)
{ return u->dialog.kind && (!u->dialog_shown || u->dialog_view); }
/* The dialog window's view: its canvas, pointer, active state; and back. A
 * nested enter is a no-op (returns 0); du_view_leave(u, the result). */
#define DU_OWNED_MAX 2048
/* The owned window's client canvas (NULL: the window is gone). */
void du_dialog_window(struct du_ui *, uint32_t *pixels, int width, int height);
void du_dialog_shift(struct du_ui *, int dx, int dy);
void du_dialog_cancel(struct du_ui *);
int du_view_enter(struct du_ui *);
void du_view_leave(struct du_ui *, int entered);
/* Application code (event handler, sheet and accept callbacks) always runs
 * in the main window's view: its invalidations and canvas are the main
 * window's even while it handles a dialog window's input. */
int du_view_main(struct du_ui *);
void du_view_restore(struct du_ui *, int left);
#define DU_APP_CALL(u, stmt) do { int du_left_ = du_view_main(u); stmt; du_view_restore((u), du_left_); } while (0)
/* fx-nestdlg: the in-window modal dialog's caption is drawn inverted now
 * (desk_modal_alert's phases: inverted at once, then while the count is odd). */
static inline int du_dialog_flash_inverted(const struct du_ui *u)
{ return u->dialog_flash == 6 || (u->dialog_flash & 1); }
/* The widget lives in the dialog (its items). */
static inline int du_in_dialog(const struct du_ui *u, const struct du_widget *w)
{ return w >= u->dialog.items && w < u->dialog.items + DU_DIALOG_ITEMS; }
/* fx-owned-dialogs-2 (docs/design/owned-windows.md): exchange the current
 * dialog with dialog `level` below it; pop-up identities and the place the
 * desktop gave one; a menu level's pop-up and its paint at a canvas origin. */
void du_dialog_level_swap(struct du_ui *, unsigned level);
uintptr_t du_popup_key(int kind, int level, const void *content, unsigned count, struct du_rect r);
int du_popup_at(const struct du_ui *, int kind, int level, uintptr_t key, int *x, int *y);
int du_menu_popup(const struct du_ui *, unsigned level, struct du_popup_box *out);
void du_menu_render_level(struct du_ui *, unsigned level, struct du_canvas *);
/* The overlay belongs to the view being painted (owned dialog windows only). */
static inline int du_overlay_here(const struct du_ui *u, int in_dialog)
{ return !u->dialog_shown || in_dialog == (u->dialog_view != 0); }
/* fx-bigfolders (dialog.c): a folder's entries as compact records (struct du_file_item, names in a chunk pool) from a
 * streaming lister (du_lister_each; du_posix_list_each for du_posix_lister or none) or a fixed-buffer du_lister asked
 * again with a larger array (DU_FILE_ENTRIES .. DU_FILE_LEGACY_MAX). 0 or -errno; -E2BIG past DU_FILE_LIST_MAX. */
struct du_name_chunk { struct du_name_chunk *next; size_t used, size; char text[]; };
const char *du_names_put(struct du_name_chunk **pool, const char *text);
void du_names_free(struct du_name_chunk **pool);
struct du_file_list { struct du_file_item *v; unsigned count, capacity; struct du_name_chunk *names; };
int du_file_list_read(du_lister lister, du_lister_each each, void *ctx, const char *path, struct du_file_list *out);
void du_file_list_free(struct du_file_list *);
int du_plain_ntfs_read(void); /* Explorer Advanced ShowCompColor; default colour on */
/* fx-bigfolders round 2, host tests only: the directory that du_posix_list_each and the dialogs' progressive fill read
 * in place of opendir/readdir (NULL in every program). open: a handle, or NULL with *error = -errno; next: 1 with an
 * entry, 0 at the end. */
struct du_dir_reader {
    void *(*open)(const char *path, int *error);
    int (*next)(void *dir, struct du_file_entry *out);
    void (*close)(void *dir);
};
extern const struct du_dir_reader *du_dir_reader_test;
/* The default lister's directory, an entry at a time (dialog.c; both dialogs' progressive fill): open (NULL with
 * *error = -errno), the next entry of path's directory into *out (1, or 0 at the end; full: DU_TEXT_MAX bytes of
 * scratch), close (NULL allowed). */
void *du_dir_open(const char *path, int *error);
int du_dir_next(void *dir, const char *path, struct du_file_entry *out, char *full);
void du_dir_close(void *dir);
/* commdlg.c: Browse For Folder reads a folder progressively; du_dialog_tick gives it its turns. The operations are
 * installed by du_folder_dialog (NULL until one opens), so dialog.c does not depend on commdlg.c's code: a program
 * or test that links the dialogs without the common dialogs still links. filling: nonzero while d reads a folder;
 * tick: the next batch. */
struct du_folder_fill_ops { int (*filling)(const struct du_dialog *); void (*tick)(struct du_ui *); };
extern const struct du_folder_fill_ops *du_folder_fill;
#endif
