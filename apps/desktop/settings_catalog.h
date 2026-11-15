/* SPDX-License-Identifier: MIT
 * One settings hierarchy for the panel, Start and tray shortcuts. */
#ifndef CIUKI_SETTINGS_CATALOG_H
#define CIUKI_SETTINGS_CATALOG_H
#define DESK_SETTINGS_FOLDER_CLICK 12u /* fx-explorer: values[0] 1 single-click (Web style), 0 double-click; Files only */
#define DESK_SETTINGS_PASSWORD_SET 11u /* sec-user-04: values zero; the owner set his password (LOGON notice) */
#define DESK_SETTINGS_SAVER_PREVIEW 10u /* kind 0..2, full-screen until input */
#define DESK_SETTINGS_PROGRAMS 9u /* values zero; program and launcher inventory changed */
#define DESK_SETTINGS_DISPLAY_PREVIEW 8u /* mode id; Control Panel owns persistence */
#define DESK_SETTINGS_OPEN_POWER 7u /* values zero; open the shell confirmation */
enum { CP_HOME = -1, CP_DISPLAY, CP_MOUSE, CP_KEYBOARD, CP_SOUNDS, CP_DATETIME, CP_SYSTEM,
       CP_DEVICES, CP_DRIVERS, CP_NETWORK, CP_POWER, CP_ADAPTER, CP_FONTS, CP_AUTOPLAY, CP_UNINSTALL,
       CP_JOYSTICK, CP_MULTIMEDIA, CP_USERS, CP_PASSWORDS, CP_REGIONAL, CP_INTERNET, CP_ADDHW, CP_ACCESS, CP_TASKBAR,
       CP_MODEMS, CP_TELEPHONY, CP_NOTIFICATIONS /* fx-notify */, CP_PAGES };   /* fx-tapi: Win32 Modems/Telephony sheets */
enum { CP_CAT_APPEARANCE, CP_CAT_SOUND, CP_CAT_INPUT, CP_CAT_TIME,
       CP_CAT_CONNECTIONS, CP_CAT_DEVICES, CP_CAT_SYSTEM, CP_CATEGORIES };
struct cp_category { const char *label, *icon; };
static const struct cp_category cp_categories[CP_CATEGORIES] = {
    {"Appearance", "preferences-desktop-theme"}, {"Sound", "audio-card"},
    {"Input", "input-keyboard"}, {"Time", "office-calendar"},
    {"Connections", "network-wired"}, {"Power and devices", "drive-removable-media"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {"System", "ciuki"}
};
struct cp_applet { int page, category; const char *name, *label, *icon; };
static const struct cp_applet cp_applets[] = {
    {CP_DISPLAY, CP_CAT_APPEARANCE, "display", "Display", "preferences-desktop-wallpaper"},
    {CP_TASKBAR, CP_CAT_APPEARANCE, "taskbar", "Taskbar & Start Menu", "preferences-system-windows"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_SOUNDS, CP_CAT_SOUND, "sounds", "Sounds and Audio", "audio-card"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_MULTIMEDIA, CP_CAT_SOUND, "multimedia", "Multimedia", "preferences-desktop-multimedia"},
    {CP_KEYBOARD, CP_CAT_INPUT, "keyboard", "Keyboard", "input-keyboard"},
    {CP_MOUSE, CP_CAT_INPUT, "mouse", "Mouse", "input-mouse"},
    {CP_JOYSTICK, CP_CAT_INPUT, "joystick", "Game controllers", "input-gaming"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_ACCESS, CP_CAT_INPUT, "access", "Accessibility Options", "preferences-desktop-accessibility"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_DATETIME, CP_CAT_TIME, "datetime", "Date and Time", "office-calendar"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_REGIONAL, CP_CAT_TIME, "regional", "Regional Settings", "preferences-desktop-locale"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_INTERNET, CP_CAT_CONNECTIONS, "internet", "Internet", "internet-web-browser"},
    {CP_NETWORK, CP_CAT_CONNECTIONS, "network", "Network", "network-wired"},
    /* fx-tapi: tapi32's Modems Properties and Dialing Properties (Windows 98
     * modem.cpl and telephon.cpl), started as /System/Win32/telephon.exe. */
    {CP_MODEMS, CP_CAT_CONNECTIONS, "modems", "Modems", "network-transmit-receive"},
    {CP_TELEPHONY, CP_CAT_CONNECTIONS, "telephony", "Telephony", "x-office-address-book"},
    {CP_POWER, CP_CAT_DEVICES, "power", "Power", "system-shutdown"},
    {CP_AUTOPLAY, CP_CAT_DEVICES, "storage", "Storage and removable devices", "drive-removable-media"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_ADDHW, CP_CAT_DEVICES, "addhw", "Add New Hardware", "preferences-desktop-peripherals"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    {CP_UNINSTALL, CP_CAT_SYSTEM, "programs", "Add/Remove Programs", "system-installer"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    /* sec-user-04: Users and Passwords merged into User Accounts (contract
     * 7.1); "passwords" stays a launch alias (app.c page_names). */
    {CP_USERS, CP_CAT_SYSTEM, "users", "User Accounts", "system-users"}, /* l10n-ignore: shared data, msgid in l10n_shared.inc */
    /* fx-notify section 7: show, sounds, do not disturb, hidden applications. */
    {CP_NOTIFICATIONS, CP_CAT_SYSTEM, "notifications", "Notifications", "dialog-information"},
    {CP_SYSTEM, CP_CAT_SYSTEM, "system", "System", "ciuki"}
};
#define CP_APPLETS (sizeof(cp_applets) / sizeof(cp_applets[0]))
#endif
