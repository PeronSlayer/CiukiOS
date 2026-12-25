/* SPDX-License-Identifier: MIT
 * One settings hierarchy for the panel, Start and tray shortcuts. */
#ifndef CIUKI_SETTINGS_CATALOG_H
#define CIUKI_SETTINGS_CATALOG_H
#define DESK_SETTINGS_RESTART 14u /* fx-ndis round 33 (lead decision 7): values zero; Control Panel only: restart the computer as Windows' RestartDialog Yes does (ExitWindowsEx(EWX_REBOOT): programs are asked first) */
#define DESK_SETTINGS_SHELLSTATE 13u /* fx-sshchk round 5: values zero; Folder Options were written to the registry: announce DESK_SETTING_CHANGED(SHELLSTATE); Files only */
#define DESK_SETTINGS_FOLDER_CLICK 12u /* fx-explorer: values[0] 1 single-click (Web style), 0 double-click; Files only */
#define DESK_SETTINGS_PASSWORD_SET 11u /* sec-user-04: values zero; the owner set his password (LOGON notice) */
#define DESK_SETTINGS_SAVER_PREVIEW 10u /* kind 0..2, full-screen until input */
#define DESK_SETTINGS_PROGRAMS 9u /* values zero; program and launcher inventory changed */
#define DESK_SETTINGS_DISPLAY_PREVIEW 8u /* mode id; Control Panel owns persistence */
#define DESK_SETTINGS_OPEN_POWER 7u /* values zero; open the shell confirmation */
enum { CP_HOME = -1, CP_DISPLAY, CP_MOUSE, CP_KEYBOARD, CP_SOUNDS, CP_DATETIME, CP_SYSTEM,
       CP_DEVICES, CP_DRIVERS, CP_NETWORK, CP_POWER, CP_ADAPTER, CP_FONTS, CP_AUTOPLAY, CP_UNINSTALL,
       CP_JOYSTICK, CP_MULTIMEDIA, CP_USERS, CP_PASSWORDS, CP_REGIONAL, CP_INTERNET, CP_ADDHW, CP_ACCESS, CP_TASKBAR,
       CP_MODEMS, CP_TELEPHONY, CP_NOTIFICATIONS /* fx-notify */, CP_DESKTOP_THEMES, CP_VISUAL_EFFECTS, CP_DESKTOP_WEB, CP_PRINTERS_PAGE,
       CP_PERFORMANCE, CP_DEFAULT_PROGRAMS, CP_ACCESS_WIZARD, CP_PCCARD /* fx-cardbus */, CP_UPDATE /* fx-updatedist */, CP_PAGES };   /* appended navigation routes to existing pages */
enum { CP_CAT_APPEARANCE, CP_CAT_HARDWARE, CP_CAT_CONNECTIONS, CP_CAT_ACCOUNTS,
       CP_CAT_TIME, CP_CAT_ACCESS, CP_CAT_PROGRAMS, CP_CAT_SYSTEM, CP_CATEGORIES };
/* Private source aliases; category selection is never persisted. */
#define CP_CAT_SOUND CP_CAT_HARDWARE
#define CP_CAT_INPUT CP_CAT_HARDWARE
#define CP_CAT_DEVICES CP_CAT_HARDWARE
struct cp_category { const char *label, *icon; };
static const struct cp_category cp_categories[CP_CATEGORIES] = {
    {"Appearance and Personalization", "preferences-desktop-theme"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {"Hardware and Sound", "audio-card"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {"Network and Internet", "network-wired"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {"User Accounts and Security", "system-users"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {"Clock, Language and Region", "office-calendar"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {"Accessibility", "preferences-desktop-accessibility"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {"Programs", "system-installer"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {"System and Maintenance", "ciuki"} /* l10n-ignore: shared data; translated through l10n_shared.inc */
};
static inline int cp_display_page(int page)
{
    return page==CP_DISPLAY || page==CP_DESKTOP_THEMES ||
           page==CP_VISUAL_EFFECTS || page==CP_DESKTOP_WEB;
}
/* fx-areafix1: every applet its own icon, distinct from the Start menu's programs and commands (the trial
 * census, shell.menu): Visual Effects (was CiukPaint's), Accessibility Wizard (was Control Panel's), Internet
 * Options (was NetSurf's) and Power Management (was Shut Down's) are Tango compositions (system_icons.py). */
struct cp_applet { int page, category; const char *name, *label, *icon; };
static const struct cp_applet cp_applets[] = {
    {CP_DISPLAY, CP_CAT_APPEARANCE, "display", "Display", "preferences-desktop-wallpaper"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_TASKBAR, CP_CAT_APPEARANCE, "taskbar", "Taskbar & Start Menu", "preferences-system-windows"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_DESKTOP_THEMES, CP_CAT_APPEARANCE, "themes", "Desktop Themes", "preferences-desktop-theme"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_VISUAL_EFFECTS, CP_CAT_APPEARANCE, "effects", "Visual Effects", "tango-visual-effects"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_FONTS, CP_CAT_APPEARANCE, "fonts", "Fonts", "preferences-desktop-font"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_PRINTERS_PAGE, CP_CAT_HARDWARE, "printers", "Printers", "printer"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_SOUNDS, CP_CAT_SOUND, "sounds", "System Sounds", "audio-card"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_MULTIMEDIA, CP_CAT_SOUND, "multimedia", "Sounds and Audio Devices", "preferences-desktop-multimedia"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_KEYBOARD, CP_CAT_INPUT, "keyboard", "Keyboard", "preferences-desktop-keyboard-shortcuts"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_MOUSE, CP_CAT_INPUT, "mouse", "Mouse", "input-mouse"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_JOYSTICK, CP_CAT_INPUT, "joystick", "Game controllers", "input-gaming"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_ACCESS, CP_CAT_ACCESS, "access", "Accessibility Options", "preferences-desktop-accessibility"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_ACCESS_WIZARD, CP_CAT_ACCESS, "accwiz", "Accessibility Wizard", "tango-accessibility-wizard"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_DATETIME, CP_CAT_TIME, "datetime", "Date and Time", "office-calendar"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_REGIONAL, CP_CAT_TIME, "regional", "Regional Settings", "preferences-desktop-locale"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_INTERNET, CP_CAT_CONNECTIONS, "internet", "Internet Options", "tango-internet-options"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_DESKTOP_WEB, CP_CAT_CONNECTIONS, "desktop-web", "Desktop Web", "user-desktop"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_NETWORK, CP_CAT_CONNECTIONS, "network", "Network", "network-wired"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    /* fx-tapi: tapi32's Modems Properties and Dialing Properties (Windows 98
     * modem.cpl and telephon.cpl), started as /System/Win32/telephon.exe. */
    {CP_MODEMS, CP_CAT_CONNECTIONS, "modems", "Modems", "network-transmit-receive"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_TELEPHONY, CP_CAT_CONNECTIONS, "telephony", "Telephony", "x-office-address-book"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_POWER, CP_CAT_DEVICES, "power", "Power Management", "tango-power-management"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_AUTOPLAY, CP_CAT_DEVICES, "storage", "Storage and removable devices", "drive-removable-media"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_ADDHW, CP_CAT_DEVICES, "addhw", "Add New Hardware", "preferences-desktop-peripherals"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    /* fx-cardbus: Windows 98's PC Card (PCMCIA) applet (docs/design/pccard-cardbus.md 8). */
    {CP_PCCARD, CP_CAT_DEVICES, "pccard", "PC Card (PCMCIA)", "media-flash"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_UNINSTALL, CP_CAT_PROGRAMS, "programs", "Add/Remove Programs", "system-installer"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    /* cpaudit: its own Tango subject (categories/applications-other, the
     * choice of programs), not the generic executable icon it used to wear. */
    {CP_DEFAULT_PROGRAMS, CP_CAT_PROGRAMS, "default-programs", "Default Programs", "applications-other"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    /* sec-user-04: Users and Passwords merged into User Accounts (contract
     * 7.1); "passwords" stays a launch alias (app.c page_names). */
    {CP_USERS, CP_CAT_ACCOUNTS, "users", "User Accounts", "system-users"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    /* fx-notify section 7: show, sounds, do not disturb, hidden applications. */
    {CP_NOTIFICATIONS, CP_CAT_APPEARANCE, "notifications", "Notifications", "dialog-information"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_SYSTEM, CP_CAT_SYSTEM, "system", "System", "ciuki"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_DEVICES, CP_CAT_SYSTEM, "devices", "Device Manager", "applications-system"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_DRIVERS, CP_CAT_SYSTEM, "drivers", "Drivers", "package-x-generic"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    {CP_PERFORMANCE, CP_CAT_SYSTEM, "performance", "Performance", "utilities-system-monitor"}, /* l10n-ignore: shared data; translated through l10n_shared.inc */
    /* fx-updatedist: CiukiOS Update, where Windows Me's Control Panel has Automatic Updates (wuaucpl.cpl). */
    {CP_UPDATE, CP_CAT_SYSTEM, "update", "CiukiOS Update", "system-software-update"} /* l10n-ignore: shared data; translated through l10n_shared.inc */
};
#define CP_APPLETS (sizeof(cp_applets) / sizeof(cp_applets[0]))
#endif
