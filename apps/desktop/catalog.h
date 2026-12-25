/* SPDX-License-Identifier: MIT
 * Launcher catalogue of the accessories recovered from the 0.8 line:
 * /Programs name, launcher label, Tango Icon Theme 0.8.90 icon name (Public
 * Domain, assets/icons; resolved by du_icon(name, size) from the icons
 * branch) and whether the program opens a file given as its argument
 * (LAUNCH from Files). Every entry is a graphical desktop client. */
#ifndef CIUKI_DESKTOP_CATALOG_H
#define CIUKI_DESKTOP_CATALOG_H
#include <string.h>
struct desk_catalog_entry { const char *name, *label, *tango; int takes_file; const char *extensions; };
static const struct desk_catalog_entry desk_catalog[] = {
    {"gfxdemo", "Graphics Demo", "tango-graphics-demo", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"hwreport", "Hardware Report", "tango-hardware-report", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"scandisk", "ScanDisk", "tango-scandisk", 1, ""},
    {"msconfig", "System Configuration", "tango-system-configuration", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"printers", "Printers", "printer", 0, ""},
    {"netshare", "Network Neighborhood and Sharing", "network-workgroup", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    /* G30 system tools (apps/systools). */
    {"resmeter", "Resource Meter", "tango-resource-meter", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"schedtask", "Scheduled Tasks", "x-office-calendar", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"sysinfo", "System Information", "tango-system-information", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"diskmgmt", "Disk Management", "tango-disk-management", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"sysmon", "System Monitor", "tango-system-monitor", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"regedit", "Registry Editor", "tango-registry-editor", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"logview", "Log Viewer", "tango-log-viewer", 0, ""},   /* G13: boot, NetSurf, Setup and crash logs */ /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"quickview", "Quick View", "document-print-preview", 1, ""},   /* FM-32: opened from a file's context menu, no file types */ /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"clipbrd", "Clipboard Viewer", "tango-clipboard-viewer", 1, "clp"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"briefcase", "Briefcase", "tango-briefcase", 1, ""},
    {"calc", "Calculator", "accessories-calculator", 0, ""},
    {"charmap", "Character Map", "accessories-character-map", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"clock", "Clock", "haiku-clock", 0, ""},   /* Haiku clock; Settings > Date & Time keeps the Tango calendar */
    /* fx-bc-acc1 HP-5: WinHelp (.hlp) and HTML Help (.chm) files open in Help, as Winhlp32 and HH.EXE do. */
    {"help", "CiukiOS Help", "help-browser", 1, "hlp|chm"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"mixer", "Volume Control", "audio-volume-high", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"recorder", "Sound Recorder", "tango-sound-recorder", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"mplayer", "Media Player", "tango-media-player", 1, "mid|rmi|avi"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"music", "Music Player", "tango-music-player", 1, "wav|mp3|ogg|m3u"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"viewer", "Image Viewer", "tango-image-viewer", 1, "bmp|png|jpg|jpeg|jpe|gif|xrgb|tif|tiff"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    /* G27 card and board games (Programs > Games). */
    {"mines", "Minesweeper", "haiku-mines", 0, ""},
    {"solitaire", "Solitaire", "applications-games", 0, ""},
    {"freecell", "FreeCell", "tango-freecell", 0, ""},
    {"hearts", "Hearts", "tango-hearts", 0, ""},
    {"serial", "Serial Terminal", "tango-serial-terminal", 1, "cserial"},   /* Native direct-COM/modem connection files. */ /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    /* fx-bc-ux1: System Tools > Welcome to CiukiOS (BT-14) and the update centre of Start > CiukiOS Update (SY-14). */
    {"welcome", "Welcome to CiukiOS", "start-here", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"update", "CiukiOS Update", "system-software-update", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    /* fx-bc-net7: Mail and News (NW-9) and Telnet (NW-10); system programs like the other accessories. */
    {"mail", "Mail and News", "internet-mail", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"telnet", "Telnet", "tango-telnet", 0, ""}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"dcc", "Direct Cable Connection", "tango-direct-cable", 0, ""},   /* fx-net-scope: null-modem host/guest link */ /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    /* Viewer is the default; keep Paint available in the shell's Open With. */
    {"paint", "CiukPaint", "applications-graphics", 1, "bmp|png"},
    /* G28: WordPad opens Rich Text Format, and since G28b Word 6/95/97 (.doc) and Write (.wri) documents (text files stay with CiukNote). */
    {"wordpad", "WordPad", "tango-wordpad", 1, "rtf|doc|wri"},
};
#define DESK_CATALOG_COUNT (sizeof(desk_catalog) / sizeof(desk_catalog[0]))
/* Native applications with their own desktop window (f6-19). The program
 * record, not a test gate, grants the desktop window channel: every launch
 * route (Programs menu, desktop icon, Run, Terminal, ShellExecute) starts
 * the program with --channel-fd=3. Each record carries the launcher label,
 * the Tango 0.8.90 icon name (16/22/32 px in the store, 48 px derived) and
 * the description. NetSurf is the browser application (owner 2026-10-21):
 * Programs root, never the Developer folder. */
struct desk_application_entry { const char *name, *label, *tango, *description; };
static const struct desk_application_entry desk_applications[] = {
    {"netsurf", "NetSurf", "internet-web-browser", "Web browser"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
};
#define DESK_APPLICATION_COUNT (sizeof(desk_applications) / sizeof(desk_applications[0]))
/* Pre-installed DOS games (owner decision 2026-10-12): the shareware
 * releases on the bundled games disk (C:\GAMES\CIUKIGAM.IMG, built by
 * scripts/build_games_disk.py), which every /Programs/dosbox window boots.
 * Programs > Games starts "/Programs/dosbox --name=<title> <command>"; dosbox
 * applies its Full-screen default before typing at the DOS prompt
 * (apps/dosbox/autorun.h). Commands
 * use only characters autorun.h can type; title is the window title.
 * Icon: tango-dos-game (Tango input-gaming with the media-floppy MS-DOS
 * badge, fx-iconaudit), distinct from the Game controllers applet
 * (input-gaming), the Games folder and the Ciuki Demo. */
struct desk_game_entry { const char *label, *title, *command, *tango; int fullscreen; };
static const struct desk_game_entry desk_games[] = {
    {"Wolfenstein 3D (shareware)", "Wolfenstein 3D", "\\WOLF3D\\WOLF3D.EXE", "tango-dos-game", 1}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"DOOM (shareware)", "DOOM", "\\DOOM\\DOOM.EXE -config CIUKI.CFG", "tango-dos-game", 1}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"Quake (shareware)", "Quake", "\\QUAKE\\QUAKE.EXE", "tango-dos-game", 1}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    /* Blizzard's Warcraft II demo (owner 2026-10-25). WAR2.BAT starts WAR2.EXE, which uses the DOS VM's
     * VESA BIOS (640x480x256 in the window, war2vbe); DIG.INI/MDI.INI are generated for the VM's Sound Blaster. */
    {"Warcraft II (demo)", "Warcraft II", "\\WAR2\\WAR2.BAT", "tango-dos-game", 1}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"Duke Nukem 3D (shareware)", "Duke Nukem 3D", "\\DUKE3D\\DUKE3D.BAT", "tango-dos-game", 1}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
};
#define DESK_GAME_COUNT (sizeof(desk_games) / sizeof(desk_games[0]))
static inline const struct desk_catalog_entry *desk_catalog_find(const char *name)
{
    for (unsigned i = 0; i < DESK_CATALOG_COUNT; i++) if (!strcmp(desk_catalog[i].name, name)) return &desk_catalog[i];
    return 0;
}
static inline const struct desk_application_entry *desk_application_find(const char *name)
{
    for (unsigned i = 0; i < DESK_APPLICATION_COUNT; i++) if (!strcmp(desk_applications[i].name, name)) return &desk_applications[i];
    return 0;
}
/* Default file association, shared by Files and the shell. Case-insensitive
 * extension tokens; the first matching catalogue entry wins. */
static inline int desk_catalog_supports(const struct desk_catalog_entry *entry, const char *path)
{
    const char *ext = strrchr(path, '.');
    if (!ext || !ext[1] || strchr(ext, '/')) return 0;
    ext++;
    {
        const char *token = entry->extensions;
        while (*token) {
            const char *end = strchr(token, '|'); size_t n = end ? (size_t)(end - token) : strlen(token);
            if (strlen(ext) == n) {
                size_t k;
                for (k = 0; k < n; k++) {
                    unsigned c = (unsigned char)ext[k]; if (c >= 'A' && c <= 'Z') c += 32;
                    if (c != (unsigned char)token[k]) break;
                }
                if (k == n) return 1;
            }
            if (!end) break;
            token = end + 1;
        }
    }
    return 0;
}
/* fx-bc-acc1 AC-7: document types opened by system programs that are not launcher-catalogue accessories.
 * Accessibility Wizard settings files open in Accessibility Options, which asks before applying them
 * (Windows: accwiz.exe opens .acw; Microsoft KB 256956). */
/* fx-updatedist: a CiukiOS update package opens in CiukiOS Update with the package selected (HKCR\.cup =
 * CiukiOS.Update, apps/w32srv/defaults.c; this row is the fallback of a hive without it). */
static const struct desk_catalog_entry desk_document_types[] = {
    {.name = "control", .label = "Control Panel", .tango = "preferences-system", .takes_file = 1, .extensions = "acw"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {.name = "update", .label = "CiukiOS Update", .tango = "system-software-update", .takes_file = 1, .extensions = "cup"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
};
static inline const struct desk_catalog_entry *desk_catalog_file(const char *path)
{
    for (unsigned i=0;i<DESK_CATALOG_COUNT;i++) if (desk_catalog_supports(&desk_catalog[i],path)) return &desk_catalog[i];
    for (unsigned i=0;i<sizeof(desk_document_types)/sizeof(*desk_document_types);i++)
        if (desk_catalog_supports(&desk_document_types[i],path)) return &desk_document_types[i];
    return 0;
}
/* 1 when `name` is the system program that opens the document `path` (desk_document_types). */
static inline int desk_document_program(const char *name, const char *path)
{
    for (unsigned i=0;i<sizeof(desk_document_types)/sizeof(*desk_document_types);i++)
        if (!strcmp(desk_document_types[i].name,name) && path[0]=='/' && desk_catalog_supports(&desk_document_types[i],path)) return 1;
    return 0;
}
#endif
