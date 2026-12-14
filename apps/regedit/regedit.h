/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_REGEDIT_H
#define CIUKI_REGEDIT_H
#include "../libdeskui/deskui.h"
#include <ciuki/registry.h>
#define RE_WIDTH 620
#define RE_HEIGHT 380
enum { RE_TREE = 1, RE_VALUES, RE_PATH, RE_STATUS, RE_POLL,
       RE_IMPORT = 20, RE_EXPORT, RE_REFRESH, RE_NEW_KEY, RE_NEW_STRING,
       RE_NEW_INT, RE_NEW_BOOL, RE_NEW_BINARY, RE_EDIT, RE_DELETE, RE_FIND, RE_NEXT,
       RE_ABOUT, RE_RENAME, RE_COPY_KEY, RE_STATUS_BAR, RE_EXIT, RE_TOGGLE,
       RE_NAME = 50, RE_DATA, RE_CONFIRM, RE_FILE, RE_SEARCH, RE_ERROR, RE_DONE };
struct re_node { char *path; unsigned root, depth, parent; int expanded, children; };
struct re_value { struct reg_value_info info; char *text; };
struct re_startup;
struct re_app {
    struct re_startup *startup;
    struct du_ui *ui;
    struct reg_root *roots[5]; int errors[5]; uint64_t generations[5];
    struct re_node *nodes; unsigned count, selected;
    struct du_item *tree_rows; unsigned *visible; unsigned visible_count;
    struct re_value *values; struct du_item *value_rows; unsigned value_count, value_selected;
    /* fx-area-accessories: Windows 98 menus (Registry, Edit, View, Help) and the three context menus. */
    struct du_menu menus[4];
    struct du_menu_item file_menu[3], edit_menu[14], view_menu[2], help_menu[1], tree_popup[7], value_popup[4], blank_popup[4];
    int status_visible;
    void (*quit)(void *host); void *host;
    const char *directory;
    int operation, value_type, deleting_value, defer_icons;
    unsigned pending_root;
    char *pending_key, *pending_text;
    char pending_name[REG_NAME_BYTES + 1], search[DU_TEXT_MAX];
};
int re_attach_lazy(struct re_app *, struct du_ui *, const char *directory);
void re_startup_poll(struct re_app *);
int re_attach(struct re_app *, struct du_ui *, const char *directory);
void re_destroy(struct re_app *);
int re_refresh(struct re_app *);
int re_select(struct re_app *, const char *path);
int re_find(struct re_app *, const char *text, int next);
void re_event(struct du_ui *, const struct du_event *, void *);
/* fx-rtfm round 3 (XF-5): the Windows 98 command line, cmdline.c. RE_CMD_GUI: no command line, open the window. */
enum { RE_CMD_GUI, RE_CMD_IMPORT, RE_CMD_EXPORT, RE_CMD_DELETE, RE_CMD_CREATE, RE_CMD_USAGE };
#define RE_CMD_ITEMS 16u
/* fx-rtfm round 4: inside a desktop session the messages are message boxes, as Windows 98's (Microsoft KB 310516):
 * box(ctx, kind, text) shows one and returns 1 for Yes, 0 for No or a dismissed box, -1 when no box can be shown
 * (then the messages go to standard output and error, and an import is not confirmed). NULL: never a box. */
enum { RE_BOX_INFO, RE_BOX_ERROR, RE_BOX_QUESTION };
struct re_cmd {
    int action, silent, missing, windows_mode;
    unsigned count;
    const char *items[RE_CMD_ITEMS];
    const char *key, *bad;
    int channel;   /* --channel-fd=N of the launcher, else 3 (accessories' acc_args) */
    int (*box)(void *ctx, int kind, const char *text);
    void *box_ctx;
};
int re_cmd_parse(int argc, char **argv, struct re_cmd *);   /* 0, or -1 (action RE_CMD_USAGE) */
int re_cmd_run(const struct re_cmd *, const char *directory);   /* the exit status: 0, 1 failed, 2 usage */
int re_cmd_file_root(const char *path);   /* index into System, Desktop, Programs, Users, or -errno */
#endif
