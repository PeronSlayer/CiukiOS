/* SPDX-License-Identifier: MIT -- private Files view and address state. */
#ifndef CIUKI_FILES_NAVIGATION_H
#define CIUKI_FILES_NAVIGATION_H
#include "model.h"
#define FM_ADDRESSES 25
#define FM_FOLDER_VIEWS 64
#define FM_VIEW_COLUMNS 7
struct fm_folder_view {
    char path[FM_PATH];
    unsigned search, auto_arrange;
    unsigned mode, sort, descending, columns; /* classic view id, sort key, direction, visible column bits */
    int widths[FM_VIEW_COLUMNS]; /* Name, Size, Type, Modified, Attributes, Location; bin uses its own order */
};
enum { FM_HIDE_TREE=1, FM_HIDE_TOOLBAR=2, FM_HIDE_ADDRESS=4, FM_HIDE_STATUS=8,
       /* fx-bc-fm1: View > Toolbars > Text Labels off, Folder Options' "Show
        * Map Network Drive button in toolbar", and the Explorer Bar shown
        * when FM_HIDE_TREE is clear (All Folders, Favorites or History). */
       FM_HIDE_LABELS=16, FM_SHOW_MAP_DRIVE=32,
       FM_BAR_FOLDERS=0, FM_BAR_FAVORITES=64, FM_BAR_HISTORY=128, FM_BAR_MASK=192,
       /* fx-bc-fm1 round 2: View > Toolbars > Links. */
       FM_SHOW_LINKS=256, FM_HIDE_INFOTIPS=512,
       /* fx-ntfswrite round 4: Folder Options' "Show encrypted or compressed
        * NTFS files in color" cleared (Windows XP: on by default). */
       FM_PLAIN_NTFS=1024 };
/* Valid persisted flags: every bit above, any Explorer Bar but the unused fourth. */
#define FM_NAVIGATION_FLAGS_VALID(h) (!((h)&~2047u) && ((h)&FM_BAR_MASK)!=FM_BAR_MASK)
/* fx-bc-fm1 round 2: the History bar's dated visits (Internet Explorer's
 * History: folders and documents opened, one entry per item and day, kept
 * FM_HISTORY_DAYS days, the Internet Options default). Newest first. */
#define FM_VISITS 96
#define FM_HISTORY_DAYS 20
struct fm_visit { int64_t when; unsigned document; char path[FM_PATH]; };
enum { FM_SINGLE_CLICK=1, FM_FULL_TITLE=2, FM_FORGET_VIEWS=4, FM_WEB_VIEW=8, FM_DEFAULT_VIEW=16 };
#define FM_FOLDER_OPTIONS 31u
struct fm_navigation {
    unsigned options, style; /* Classic 0, Web 1, Custom 2 */
    struct fm_folder_view defaults;
    unsigned hidden;
    unsigned count, folders;
    char addresses[FM_ADDRESSES][FM_PATH]; /* newest first, canonical paths */
    struct fm_folder_view folder[FM_FOLDER_VIEWS];
    unsigned visits;
    struct fm_visit visit[FM_VISITS];
};
struct fm_completions { unsigned count; char paths[FM_ADDRESSES][FM_PATH]; };
struct fm_folder_view *fm_folder_view(struct fm_navigation *, const char *, int search);
void fm_address_visit(struct fm_navigation *, const char *);
/* Records a visit at `when` (seconds): the same item seen the same local day
 * moves to the front; visits older than FM_HISTORY_DAYS go. */
void fm_history_visit(struct fm_navigation *, const char *, int document, int64_t when);
/* Local day number of `when` (days since 1970-01-01 of the local date) and
 * its weekday (0 Sunday). */
long fm_local_day(int64_t when, int *weekday);
int fm_navigation_infotips(const struct fm_vfs *); /* worker-side shared Folder/Desktop preference */
/* fx-explorer: icons placed by hand stay where they were put, per folder
 * (Windows 98 keeps each folder's icon positions with its view settings).
 * Large and Small Icons positions are separate; FM_POSITION_FOLDERS
 * folders are kept, the most recently arranged first. */
#define FM_POSITION_FOLDERS 64
#define FM_POSITION_ITEMS 1024
enum { FM_POSITION_LARGE = 1, FM_POSITION_SMALL = 2 };
struct fm_position { char name[FM_NAME]; int x, y, small_x, small_y; unsigned flags; };
/* The record read once and kept while its size and time are unchanged. */
struct fm_position_cache { char *text; unsigned used; uint64_t size, ino; int64_t modified; };
void fm_position_cache_free(struct fm_position_cache *);
int fm_positions_load(const struct fm_vfs *, struct fm_position_cache *, const char *folder, struct fm_entry *, unsigned count);
int fm_positions_save(const struct fm_vfs *, const char *folder, const struct fm_position *, unsigned count);
int fm_navigation_load(const struct fm_vfs *, struct fm_navigation *);
int fm_navigation_save(const struct fm_vfs *, const struct fm_navigation *);
int fm_complete(const struct fm_model *, const char *, struct fm_completions *);
int fm_address_resolve(const struct fm_model *, const char *, char *, int *directory);
int fm_extension_changes(const struct fm_model *, unsigned, const char *);
#endif
