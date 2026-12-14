/* SPDX-License-Identifier: MIT
 * Internal folder-backed shell snapshots. Not a public SDK interface. */
#ifndef CIUKI_CUSTOMIZE_H
#define CIUKI_CUSTOMIZE_H
#include "settings.h"
#include "profile.h"
#include "file_item.h"
#define SH_START_FOLDER "/Windows/Start Menu"
#define SH_PROGRAMS_FOLDER SH_START_FOLDER "/Programs"
#define SH_QUICK_FOLDER "/Windows/Application Data/Microsoft/Internet Explorer/Quick Launch"
#define SH_FAVORITES_FOLDER "/Windows/Favorites"
/* One shared Favorites store for shell and Files. */
static inline void sh_favorites_path(char *out, size_t cap)
{
    const char *root=profile_root_path();
    if (root) snprintf(out,cap,"%s/Favorites",root);
    else snprintf(out,cap,"%s",SH_FAVORITES_FOLDER);
}
#define SH_LINKS_FOLDER "/Windows/Favorites/Links"
#define SH_DESKTOP_FOLDER "/Documents/Desktop"
#define SH_RECENT_FILE "/Documents/recent.lst"
/* fx-layout L5: the All Users shell folders of this session by contract
 * folder ID (profile.h). The macros above are the layout-0 spellings and
 * are what a layout-0 or profile-less desktop still gets, unchanged; a
 * native session gets C:\CiukiOS\Shared\... (Start Menu 35, Programs 36,
 * Desktop 34, Quick Launch below common AppData 44, Links below common
 * Favorites 42). */
static inline const char *sh_start_folder(void) { return profile_machine_folder(35,SH_START_FOLDER); }
static inline const char *sh_programs_folder(void) { return profile_machine_folder(36,SH_PROGRAMS_FOLDER); }
static inline const char *sh_desktop_folder(void) { return profile_machine_folder(34,SH_DESKTOP_FOLDER); }
static inline const char *sh_quick_folder(char *out,size_t cap)
{ return profile_machine_child(44,"Microsoft/Internet Explorer/Quick Launch",SH_QUICK_FOLDER,out,cap); } /* l10n-ignore: filesystem path, not UI text */
static inline const char *sh_links_folder(char *out,size_t cap)
{ return profile_machine_child(42,"Links",SH_LINKS_FOLDER,out,cap); }
/* fx-startmenu: one snapshot holds every folder of the Start menu, the
 * toolbars and Favorites. 32 folders (21 after the roots) and one global
 * "truncated" flag dropped the deepest installer groups (trial upd13s,
 * Programs\Rockstar Games\GTAIII) and put "More... Open Folder" in every
 * menu. Windows 98 enumerates a Start menu folder when it opens and has no
 * capacity limit (Resource Kit wrkapph_5: "custom scrolling menus"); these
 * bounds are sized past any realistic Start menu instead (the trial machine
 * had 37 folders and 111 entries; the snapshot is 273 KiB on i686, 126 KiB
 * before), and a folder that still exceeds them marks only itself (cut[]). */
#define SH_FOLDERS 128
#define SH_ENTRIES 512
#define SH_FOLDER_ITEMS 24   /* one edit request (drop, reorder) */
/* fx-iconaudit: entries one Start-menu folder scans and its menu shows (the
 * menu scrolls); beyond it the folder is truncated and offers Open Folder. */
#define SH_MENU_FOLDER_ITEMS 72
/* fx-startmenu: rows one merged menu orders (its All Users and personal folders). */
#define SH_MENU_MERGED_ITEMS (2*SH_MENU_FOLDER_ITEMS)
/* root slots stay stable across refreshes, children are assigned after them.
 * SH_ROOT_USER_PROGRAMS (fx-acc4): the logged-on user's own Start Menu\Programs
 * (<profile>/Start Menu/Programs, sec-user-05), empty without a profile; the
 * Programs menu merges it with SH_ROOT_PROGRAMS (All Users), recursively by
 * case-insensitive relative group name; personal shortcuts win collisions.
 * Installers write their groups there (CSIDL_PROGRAMS).
 * SH_ROOT_USER_START (fx-startmenu): the user's own Start Menu, the parent of
 * that Programs (CSIDL_STARTMENU; Resource Kit wrkc07_3: the profile's "Start
 * Menu folder that contains the contents of the Start menu and includes the
 * Programs folder"). The Start menu's top merges it with SH_ROOT_START as
 * Programs merges its two roots; setups put shortcuts there (Half-Life's
 * "Utility Sierra"). */
enum { SH_ROOT_START, SH_ROOT_PROGRAMS, SH_ROOT_QUICK, SH_ROOT_LINKS, SH_ROOT_DESKTOP, SH_ROOT_CUSTOM, SH_ROOT_FAVORITES=SH_ROOT_CUSTOM+CFG_TOOLBARS, SH_ROOT_USER_PROGRAMS, SH_ROOT_USER_START, SH_ROOTS };
/* icon: the du_icon_name() object of the entry ("program:calc", "menu:games", "type:.txt"), resolved by
 * sh_folder_scan from the shortcut target; empty means the generic folder/program icon. */
/* own_icon (fx-exeicons): the entry shows its own icon (a shortcut's
 * IconLocation or target program, a program, an icon file); the shell asks
 * libdeskui's file icon cache for it by path, icon stays its default. */
struct sh_folder_item { char label[64], path[CFG_PATH_MAX], icon[40]; int folder, parent, own_icon; struct fm_meta meta; int meta_known; };
struct sh_folder_snapshot {
    char folders[SH_FOLDERS][CFG_PATH_MAX];
    struct sh_folder_item entries[SH_ENTRIES];
    struct fm_meta folder_meta[SH_FOLDERS];
    int folder_meta_known[SH_FOLDERS];
    unsigned count, folders_count;
    int truncated,native_seeded;   /* truncated: some folder is cut (cut[] says which) */
    unsigned char ordered[SH_FOLDERS];   /* fx-iconaudit: the folder has the user's own .order */
    /* fx-startmenu: the folder lists less than it holds (an entry or a
     * sub-folder past the bounds above); only its own menu offers Open Folder. */
    unsigned char cut[SH_FOLDERS];
};
enum { SH_EDIT_NONE, SH_EDIT_REFRESH, SH_EDIT_ADD, SH_EDIT_DELETE, SH_EDIT_RENAME, SH_EDIT_ORDER, SH_EDIT_CLEAR, SH_EDIT_TOOLBAR };
struct sh_edit_request {
    int operation;
    struct desk_file_item item, destination_item, source_items[SH_FOLDER_ITEMS];
    char path[CFG_PATH_MAX], destination[CFG_PATH_MAX], name[64], arguments[512];   /* arguments: the shortcut's command line (SH_EDIT_ADD of one program) */
    unsigned count;
    char order[SH_FOLDER_ITEMS][CFG_PATH_MAX];
    unsigned sources_count;
    char sources[SH_FOLDER_ITEMS][CFG_PATH_MAX];
};
#endif
