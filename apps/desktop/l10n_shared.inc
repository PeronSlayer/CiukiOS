/* fx-l10n: the user-visible labels of the desktop's shared tables, marked here
 * for the "desktop" text domain. The tables stay plain English data in their
 * headers (identities stored in settings, parsed by tools and shared with
 * other components); every program that shows one translates it at use:
 * _(label) in the desktop, D_("desktop", label) elsewhere (Control Panel,
 * Files, Task Manager). tests/host/l10n/test_desktop_lane.py checks that
 * every label of these tables is listed here. Included by shell.c only.
 * SPDX-License-Identifier: MIT */
static const char *const desk_l10n_shared[] __attribute__((unused)) = {
    /* Settings categories and applets (settings_catalog.h) */
    N_("Appearance"), N_("Sound"), N_("Input"), N_("Time"), N_("Connections"), N_("Power and devices"), N_("System"),
    N_("Display"), N_("Taskbar & Start Menu"), N_("Sounds and Audio"), N_("Multimedia"), N_("Keyboard"), N_("Mouse"),
    N_("Game controllers"), N_("PC Card (PCMCIA)"), N_("Accessibility Options"), N_("Date and Time"), N_("Regional Settings"), N_("Internet"),
    N_("Network"), N_("Modems"), N_("Telephony"), N_("Power"), N_("Storage and removable devices"),
    N_("Add New Hardware"), N_("Add/Remove Programs"), N_("User Accounts"), N_("Notifications"),
    N_("Appearance and Personalization"), N_("Hardware and Sound"), N_("Network and Internet"),
    N_("User Accounts and Security"), N_("Clock, Language and Region"), N_("Accessibility"),
    N_("Programs"), N_("System and Maintenance"), N_("Desktop Themes"), N_("Desktop Web"), N_("Visual Effects"), N_("Fonts"),
    N_("System Sounds"), N_("Sounds and Audio Devices"), N_("Internet Options"), N_("Power Management"),
    N_("Drivers"), N_("Performance"), N_("Default Programs"),
    /* Launcher labels (catalog.h) */
    N_("Graphics Demo"), N_("Hardware Report"), N_("System Configuration"), N_("Printers"),
    N_("Network Neighborhood and Sharing"), N_("Resource Meter"), N_("Scheduled Tasks"), N_("System Information"),
    N_("Disk Management"), N_("System Monitor"), N_("Registry Editor"), N_("Log Viewer"), N_("Quick View"),
    N_("Clipboard Viewer"), N_("Briefcase"), N_("Calculator"), N_("Character Map"), N_("Clock"), N_("CiukiOS Help"), N_("Control Panel"),
    N_("Volume Control"), N_("Sound Recorder"), N_("Media Player"), N_("Music Player"), N_("Image Viewer"),
    N_("Minesweeper"), N_("Solitaire"), N_("Serial Terminal"), N_("Direct Cable Connection"), N_("Web browser"),
    N_("Welcome to CiukiOS"), N_("CiukiOS Update"),   /* fx-bc-ux1 */
    N_("Mail and News"), N_("Telnet"),   /* fx-bc-net7 */
    /* Appearance items (appearance.h) */
    N_("Desktop"), N_("Active title bar"), N_("Inactive title bar"), N_("Menu"), N_("Message box"), N_("Icon"),
    N_("Icon spacing (horizontal)"), N_("Icon spacing (vertical)"), N_("Scrollbar"), N_("Selected items"),
    N_("Tooltip"), N_("Window"), N_("Active window border"), N_("Inactive window border"), N_("3D objects"),
    N_("Disabled items"), N_("Small caption"), N_("Palette title"), N_("Application background"), N_("Hot tracking"),
    /* Classic schemes (classic_schemes_data.h) */
    N_("Windows Standard"), N_("High Contrast Black"), N_("High Contrast White"), N_("Desert"), N_("Rainy Day"),
    N_("Ciuki Blue"), N_("Brick"), N_("Eggplant"), N_("High Contrast #1"), N_("High Contrast #2"),
    N_("High Contrast Black (large)"), N_("High Contrast Black (extra large)"), N_("High Contrast White (large)"),
    N_("High Contrast White (extra large)"), N_("High Contrast #1 (large)"), N_("High Contrast #1 (extra large)"),
    N_("High Contrast #2 (large)"), N_("High Contrast #2 (extra large)"), N_("Lilac"), N_("Lilac (large)"), N_("Maple"),
    N_("Marine (high color)"), N_("Plum (high color)"), N_("Pumpkin (large)"), N_("Red, White, and Blue (VGA)"),
    N_("Rose"), N_("Rose (large)"), N_("Slate"), N_("Spruce"), N_("Storm (VGA)"), N_("Teal (VGA)"), N_("Wheat"),
    N_("Windows Standard (large)"), N_("Windows Standard (extra large)"),
    N_("Previous settings"),   /* fx-themes: the desktop theme saved before another one is chosen (settings.h CFG_PREVIOUS_THEME) */
    /* High Contrast palettes (high_contrast.h) */
    N_("High Contrast Black"), N_("White on black, purple selection"), N_("High Contrast White"),
    N_("Black on white, black selection"), N_("High Contrast #1"), N_("Yellow on black, green selection"),
    N_("High Contrast #2"), N_("Green on black, blue selection"), N_("High Contrast Black (large)"),
    N_("White on black, large fonts"), N_("High Contrast Black (extra large)"), N_("White on black, extra large fonts"),
    N_("High Contrast White (large)"), N_("Black on white, large fonts"), N_("High Contrast White (extra large)"),
    N_("Black on white, extra large fonts"), N_("High Contrast #1 (large)"), N_("Yellow on black, large fonts"),
    N_("High Contrast #1 (extra large)"), N_("Yellow on black, extra large fonts"), N_("High Contrast #2 (large)"),
    N_("Green on black, large fonts"), N_("High Contrast #2 (extra large)"), N_("Green on black, extra large fonts"),
    /* Keyboard layouts (layout_catalog.h) */
    N_("English (United States)"), N_("Italian"), N_("United Kingdom"), N_("German"), N_("French"), N_("Spanish"),
    N_("Portuguese"), N_("Swiss German"), N_("Swiss French"), N_("Belgian French"), N_("Dutch"), N_("Swedish"),
    N_("Norwegian"), N_("Danish"), N_("Finnish"), N_("Canadian French"), N_("Latin American"), N_("Brazilian ABNT"),
    N_("United States-International"),
    /* Pointer schemes (access.h) */
    N_("Ciuki Standard"), N_("Ciuki Large"), N_("Ciuki Inverted"), N_("Ciuki Large Inverted"),
    /* About > Credits groups (credits.inc) */
    N_("System"), N_("DOS"), N_("Windows compatibility"), N_("Network and browser"), N_("Media"), N_("Tools"),
    N_("Icons"),
    /* USB notice (shell.h DESK_USB_UNRECOGNIZED_*) */
    N_("USB Device Not Recognized"),
    N_("One of the USB devices attached to this computer has malfunctioned, "
       "and CiukiOS does not recognize it. Unplug the device, wait a few seconds and plug it in again. "
       "If the problem continues, try another USB port."),
};
