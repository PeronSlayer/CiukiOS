/* SPDX-License-Identifier: MIT
 * Setup screens 2-10 and 12, the summary, failure, status, rescue and text
 * pages at the 640x480 design size. Copy marked "mockup" is the approved
 * English text of the "CiukiOS Setup from CD" artboards, verbatim; other
 * copy is listed in build/codex/f9-03-report.md for the lead. Layout follows
 * the artboards: 28 px wallpaper margin, the wizard frame with its title
 * bar, the 164 px Ciuki sidebar and a 376 px content column. */
#include "../../src/shared/device_text.h"
#include "setup.h"
#include "../../sdk/private/setup_network.h"
#include "../accounts/account_rules.h"
#include "../libdeskui/internal.h"
#include "../desktop/theme.h"
#include "l10n.h"
#include "../hwreport/report_destination.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define FX 28
#define FY 28
#define FW 584
#define FH 405
#define TITLE_H 20
#define BODY_Y (FY + 2 + TITLE_H)
#define BODY_B (FY + FH - 2)
#define SIDE_X (FX + 2)
#define SIDE_W 164
#define CX (SIDE_X + SIDE_W + 20)
#define CY (BODY_Y + 18)
#define CW (FX + FW - 2 - 20 - CX)
#define CB (BODY_B - 18)
#define BTN_W 75
#define BTN_H 23
#define BTN_Y (CB - BTN_H)
#define FOOT_Y (FY + FH + 6)
#define H1 22
#define LP 16
#define LS 15
#define COMP_LINE 13
#define F_UI DESK_FONT_UI
#define F_BOLD DESK_FONT_BOLD
#define F_H1 DESK_FONT_TITLE
#define GREY 0x808080u
#define SILVER 0xc0c0c0u
#define WARN_RED 0x800000u
#define SECONDARY 0x404040u
#define LINK 0x000080u
#define WHITE 0xffffffu
#define EN "\xe2\x80\x93"
#define EM "\xe2\x80\x94"
#define MID "\xc2\xb7"

/* ---- copy ---- */
static const char *const steps[8] = {N_("Welcome"), N_("License"), N_("Hardware check"), N_("Destination disk"), N_("Components"),
                                     N_("User and computer"), N_("Network"), N_("Copy files")};          /* mockup */
static const char F_KEYS[] = N_("F1 Help " "\xc2\xb7" " F3 Exit Setup " "\xc2\xb7" " F10 Continue");       /* mockup */
static const char F_LOG[] = N_("Setup log kept in memory until installation");                        /* mockup */
static const char F_COPY[] = N_("Canceling now leaves the disk unbootable; Setup can be restarted from the CD."); /* mockup */
static const char F_DONE[] = N_("Thank you for trying CiukiOS.");                                /* mockup */
static const char F_STOP[] = N_("F1 Help · F10 Restart"); /* mockup */
static const char F_MEMORY[] = N_("Setup log kept in memory only");                              /* mockup */
static const char F_RESCUE[] = N_("F1 Help " "\xc2\xb7" " Esc Close");
static const char TAGLINE[] = "Classic computing, one woof at a time."; /* l10n-ignore */

#ifndef CIUKI_HUMAN_NAME
#define CIUKI_HUMAN_NAME "CiukiOS"
#endif

static const char W_H[] = N_("Welcome to CiukiOS Setup");
static const char W_P1[] = N_("Setup installs " "%s" " on this computer: the Ciuki kernel, the desktop, the DOS and Windows game personalities, the NetSurf browser and the bundled shareware games.");
static const char W_P2[] = N_("The whole installation takes about 15 minutes on a 1998" "\xe2\x80\x93" "2004 PC. Setup will restart the computer once; remove the CD when asked.");
static const char W_BOX[] = N_("\001" "Before you begin" "\001" "\n" "\xc2\xb7" " Back up any data on the destination disk.\n" "\xc2\xb7"
                            " Connect the network cable if you want LAN play and Internet.\n" "\xc2\xb7" " Keep the CD in the drive until Setup asks to remove it.");
static const char L_H[] = N_("License agreements");
static const char L_P[] = N_("CiukiOS is free software. Read the licenses of the system and of the bundled components; Setup installs the full texts in \\System\\Licenses.");
static const char *const L_LINES[] = {
    N_("\001" "CiukiOS kernel, desktop and tools " "\xe2\x80\x94" " GNU GPL v2.0 only" "\001"),
    N_("Unified DOS kernel (FreeDOS 1.3 fork) " "\xe2\x80\x94" " GNU GPL v2.0 or later; source archive on the CD in \\SOURCES."),
    N_("lwIP 2.2.1 " "\xe2\x80\x94" " BSD-3-Clause " "\xc2\xb7" " NetSurf 3.11 " "\xe2\x80\x94" " GPL v2 with OpenSSL exception " "\xc2\xb7" " BearSSL " "\xe2\x80\x94" " MIT"),
    N_("FreeType " "\xe2\x80\x94" " FTL " "\xc2\xb7" " TinyGL " "\xe2\x80\x94" " BSD " "\xc2\xb7" " zlib, libpng " "\xe2\x80\x94" " zlib/libpng " "\xc2\xb7" " Tango icons " "\xe2\x80\x94" " Public Domain"),
    N_("Reused Wine DLLs " "\xe2\x80\x94" " LGPL v2.1 or later " "\xc2\xb7" " jitterentropy " "\xe2\x80\x94" " BSD-3-Clause"),
    N_("Shareware games: DOOM, Quake, Wolfenstein 3D " "\xe2\x80\x94" " unchanged shareware packages; see each VENDOR.DOC / license file.")
};
static const char L_SOURCES[] = N_("Corresponding source on this CD: \\SOURCES\\CIUKIOS.ZIP (CiukiOS), \\SOURCES\\UNIDOS.ZIP (unified DOS kernel) and \\SOURCES\\WINE100.TXZ (Wine 10.0); \\LICENSES\\SOURCES.TXT says which archive belongs to which program.");
static const char L_NOTICE[] = N_("CiukiOS comes with ABSOLUTELY NO WARRANTY. It is free software, and you are welcome to redistribute it under the terms of the GNU General Public License version 2.");
static const char L_LIST[] = N_("Full texts (select a document and press Enter):");
static const char L_ACCEPT[] = N_("I have read the licenses and accept them.");
static const char H_H[] = N_("Hardware check");
static const char H_P[] = N_("Setup detected this hardware. Items marked with a warning still work with a fallback; a stop sign would prevent installation.");
static const char H_LINK[] = N_("Save hardware report to USB\xe2\x80\xa6");
static const char D_H[] = N_("Where do you want to install CiukiOS?");
static const char D_WHOLE[] = N_("\001" "Use the entire disk" "\001" " (recommended): MBR, one FAT32 system volume");
static const char D_FREE[] = N_("\001" "Use the free space" "\001" " after the existing partitions (needs 2 GB free) " "\xe2\x80\x94" " Not available in this Beta");
static const char D_ADV[] = N_("\001" "Advanced" "\001" ": choose or create a partition, keep NTFS read-only volumes " "\xe2\x80\x94" " Not available in this Beta");
static const char D_ERASE[] = N_("Everything on this disk will be erased, including every partition and volume listed below.");
static const char D_INCOMPLETE[] = N_("A previous installation did not complete.");
static const char C_H[] = N_("Choose the components");
static const char C_P[] = N_("The system itself is always installed. Everything here can be added or removed later from Control Panel \xe2\x80\xba Programs.");
static const char C_DEFAULTS[] = N_("Restore defaults");
static const char U_H[] = N_("User and computer");
static const char U_P[] = N_("The computer name identifies this PC to the other players on the LAN. The keyboard layout and clock apply to the whole system.");
static const char U_BOX[] = N_("\001" "Why the clock matters" "\001" "\nSecure web sites (HTTPS) are refused when the clock is not set from the battery-backed RTC. Setup writes the time you confirm here to the RTC.");
static const char U_UTC[] = N_("The battery-backed clock keeps UTC");
static const char N_H[] = N_("Network");
static const char N_DHCP[] = N_("\001" "Automatic (DHCP)" "\001" " " "\xe2\x80\x94" " recommended for home routers and LAN parties with a router");
static const char N_MANUAL[] = N_("\001" "Manual" "\001" " " "\xe2\x80\x94" " for a direct crossover cable or a switch without a router");
static const char N_IPX[] = N_("Enable IPX for DOS games (DOOM, Duke 3D, Warcraft II\xe2\x80\xa6) on this adapter");
static const char N_LOBBY[] = N_("Enable the Windows game lobby (DirectPlay class, TCP/IP) on the LAN");
static const char N_NONE[] = N_("No network adapter was found. CiukiOS is installed without network settings; LAN play and Internet can be set up later.");
static const char S_H[] = N_("Ready to install");
static const char S_P[] = N_("Check the summary. Nothing has been written to any disk yet; Install erases the disk below and starts copying.");
static const char K_H[] = N_("Installing CiukiOS\xe2\x80\xa6");
static const char R_H[] = N_("Setup is complete");
static const char R_STEPS[3][200] = {
    N_("Remove the Setup CD from the drive."),
    N_("Press " "\001" "Restart" "\001" ". The computer starts from the hard disk; the first boot takes about a minute while the hardware is checked."),
    N_("If the screen stays black after the restart, press " "\001" "S" "\001" " at the boot menu for safe video.")
};
static const char E_H[] = N_("This computer does not meet the minimum requirements");
static const char E_P[] = N_("Setup checked the hardware and found a problem that no fallback can solve. Nothing has been written to the disk.");
static const char X_H[] = N_("Setup did not complete");
static const char X_STATE[] = N_("The disk is not bootable; restart Setup from the CD to install again.");
static const char X_UNTOUCHED[] = N_("Nothing has been written to the disk.");
static const char Q_H[] = N_("Setup stopped");
static const char Q_P[] = N_("Setup is installing from an answer file and stopped because an answer is missing or does not match this computer. Nothing has been written to the disk.");
static const char RC_H[] = N_("Rescue console");
static const char RC_P[] = N_("Read-only tools: nothing is written to the hard disks. Logs and the hardware report are copied to the first USB drive.");
static const char RC_REPAIR[] = N_("Reset the recovery password of an installation\xe2\x80\xa6");
/* sec-user-02: Passwords page and the confirmed account repair. */
static const char A_H[] = N_("Passwords");
static const char A_P[] = N_("Choose the password for your account: any password up to 127 characters, also a short one; capitals count. Without a password, logon works only at this computer.");
static const char A_R[] = N_("CiukiAdministrator is the hidden recovery account. Its password lets you sign in to Safe Mode if you forget your own: write it down and keep it safe.");
static const char A_BOX[] = N_("Setup never shows a password or writes it to the disk or the log: it stores only a salted hash. The summary says " "\001" "Password set" "\001" ".");
static const char *const A_LABELS[ST_SECRET_FIELDS] = {N_("Your password"), N_("Confirm password"), N_("Recovery password"), N_("Confirm password")};
/* fx-bc-st2: System Recovery (recovery.c). */
static const char RC_RECOVERY[] = N_("Restore an installation from a System Recovery set\xe2\x80\xa6");
static const char RV_H[] = N_("System Recovery");
static const char RV_P[] = N_("Restore the registry, the accounts and the user profiles of an installation from the System Recovery set that Backup saved on it, in the protected folder \\System\\SysBckup. Setup restores the files now; CiukiOS finishes the accounts and the profiles at its next start, before the logon screen appears.");
static const char RV_SETS[] = N_("Recovery set");
static const char RV_TARGETS[] = N_("Installation to restore");
static const char RV_NO_SET[] = N_("No System Recovery set (\\System\\SysBckup\\SYSTEM.CRS) was found on the installations.");
static const char RV_NO_TARGET[] = N_("No CiukiOS installation was found on the hard disks.");
static const char RP_H[] = N_("Reset the recovery password");
static const char RP_P[] = N_("Use this only when nobody can sign in as an administrator. Setup sets a new password for CiukiAdministrator, the hidden recovery account, on the installation you choose. Then start CiukiOS in Safe Mode, sign in as CiukiAdministrator and reset the other passwords in User Accounts.");
static const char RP_WARN[] = N_("\001" "Back up your data first if you can." "\001" " Setup changes only the account files of the chosen installation; no other file is touched and no account is unlocked.");
static const char RP_NONE[] = N_("No CiukiOS installation with user accounts was found on the hard disks.");

/* ---- helpers ---- */
/* fx-l10n: the welcome sentence names the release (CIUKI_HUMAN_NAME). */
static const char *welcome_p1(void)
{
    static char text[512];
    snprintf(text, sizeof(text), _(W_P1), CIUKI_HUMAN_NAME);
    return text;
}
static int para(int font, int w, int lh, const char *s) { return st_text_wrap(NULL, font, (struct du_rect){0, 0, w, 0}, lh, s, 0); }
static struct du_widget *button(struct st_app *a, int id, int x, int w, const char *label, int def, int disabled)
{
    struct du_widget *b = du_add(a->ui, DU_BUTTON, id, (struct du_rect){x, BTN_Y, w, BTN_H}, label);
    if (b) { b->def = (uint8_t)def; b->disabled = (uint8_t)disabled; }
    return b;
}
static void wizard_buttons(struct st_app *a, const char *next, int back_disabled, int next_disabled)
{
    int x = CX + CW - BTN_W;
    button(a, ST_ID_BACK, x - 2 * (BTN_W + 6), BTN_W, _("< Back"), 0, back_disabled);
    button(a, ST_ID_NEXT, x - (BTN_W + 6), BTN_W, next, 1, next_disabled);
    button(a, ST_ID_EXIT, x, BTN_W, _("Exit"), 0, 0);
}
static struct du_widget *add(struct st_app *a, enum du_kind k, int id, struct du_rect r, const char *text)
{ return du_add(a->ui, k, id, r, text ? text : ""); }

static uint64_t fat32_sectors(uint64_t sectors)
{   /* Microsoft FAT specification: FAT32 FATSz for 8 sectors per cluster, 2 FATs. */
    uint64_t v1 = sectors - 160, v2 = (256u * 8u + 2u) / 2u;
    return (v1 + v2 - 1) / v2;
}
static uint64_t available_bytes(const struct st_app *a)
{
    const struct st_disk *d = st_selected_disk(a);
    if (!d) return 0;
    uint64_t part = st_partition_sectors(d->sectors);
    if (part < 160 + 2) return 0;
    uint64_t fat = fat32_sectors(part);
    return part > 160 + 2 * fat ? (part - 160 - 2 * fat) * 512 : 0;
}
static void comma(char *out, size_t cap, uint64_t v)
{   /* "1 284": a space groups thousands as on the mockup's Copy screen. */
    char digits[32]; int n = snprintf(digits, sizeof(digits), "%" PRIu64, v), k = 0;
    for (int i = 0; i < n && k + 2 < (int)cap; i++) {
        if (i && (n - i) % 3 == 0) out[k++] = ' ';
        out[k++] = digits[i];
    }
    out[k] = 0;
}

int st_page_primary(enum st_page p)
{
    switch (p) {
    case ST_PAGE_COPY: return ST_ID_CANCEL;
    case ST_PAGE_RESTART: case ST_PAGE_STOP: case ST_PAGE_FAILED: case ST_PAGE_STATUS: return ST_ID_RESTART;
    case ST_PAGE_RESCUE: case ST_PAGE_TEXT: return ST_ID_CLOSE;
    case ST_PAGE_RECOVERY: return ST_ID_RECOVERY_RUN;   /* fx-bc-st2 */
    default: return ST_ID_NEXT;
    }
}

const char *st_help(enum st_page p)
{
    switch (p) {
    case ST_PAGE_WELCOME: return _("Setup installs CiukiOS on the selected hard disk. Use Tab and Shift+Tab to move, Enter for the highlighted button, Esc to go back, F3 to exit and F10 for the primary action.");
    case ST_PAGE_LICENCE: return _("Use the arrow keys to scroll the licenses and Enter to read a full text. Select the check box with Space to accept the licenses; Setup continues only after you accept them.");
    case ST_PAGE_HARDWARE: return _("A warning means the device works with a fallback. Setup stops only when the display, the selected disk, the CD drive or the disk itself cannot be used. The report can be saved to a USB drive.");
    case ST_PAGE_DISK: return _("This Beta installs only on the whole of the selected disk: every partition on it is erased. Nothing is written until you choose Install on the summary page.");
    case ST_PAGE_COMPONENTS: return _("Select components with Space. The games need the DOS personality. Sizes include the space the FAT32 file system needs.");
    case ST_PAGE_USER: return _("Type your user name (up to 20 characters, spaces and accented letters allowed; it becomes the first administrator account) and a computer name for the LAN (letters, digits and hyphens, up to 15 characters). Use the arrow keys to choose the keyboard layout and the time zone. The clock is written to the RTC only while Setup copies the files.");
    case ST_PAGE_ACCOUNT: return _("Type each password twice. A password can have up to 127 characters, or none, and capitals count. Tab moves between the fields and Backspace deletes. Back clears the passwords; nothing is written to the disk until Install.");
    case ST_PAGE_REPAIR: return _("Choose the installation with the arrow keys or the mouse, type the new recovery password twice and choose Reset password. Setup asks for confirmation before it writes anything. Afterwards start CiukiOS in Safe Mode and sign in as CiukiAdministrator.");
    case ST_PAGE_RECOVERY: return _("Choose the recovery set and the installation with the arrow keys or the mouse, then choose Restore. Setup verifies the whole set before it writes anything and asks for confirmation. Logon stays closed until CiukiOS has finished the restore at its next start.");
    case ST_PAGE_NETWORK: return _("Choose Automatic (DHCP) when a router assigns addresses. Choose Manual for a crossover cable or a switch without a router; the gateway and the DNS server may be left empty.");
    case ST_PAGE_SUMMARY: return _("Install erases the selected disk and installs CiukiOS. Back returns to the previous pages; nothing has been written yet.");
    case ST_PAGE_COPY: return _("Setup is copying the files. Cancel stops at the next safe point and leaves the disk unbootable; restart Setup from the CD to install again.");
    case ST_PAGE_RESTART: return _("Remove the CD and restart. The first boot finishes the hardware setup.");
    case ST_PAGE_RESCUE: {
        static char help[1024];
        snprintf(help,sizeof(help),_("The rescue console reads the disks without writing to them. Collect logs to USB saves CIUKILOG.ZIP on the first USB drive after removing names, addresses and typed log text. The send box is checked by default. Only this open window with the box checked sends the scrubbed ZIP and your optional description over verified HTTPS after saving. Cancel or Esc stops collection or upload; a saved ZIP is kept. If offline or sending fails, open %s and upload the ZIP by hand through the form, with a description of the problem."),CIUKI_REPORT_URL);
        return help;
    }
    case ST_PAGE_TEXT: return _("Use the arrow keys, Page Up and Page Down to read the document. Esc closes it and returns to the previous page.");
    case ST_PAGE_STATUS: return _("Setup stopped on an answer-file status. Check the status and key, correct SETUP.INF and restart Setup. Rescue can save the diagnostics to USB.");
    case ST_PAGE_FAILED: return _("The page states whether the disk was changed. When installation did not complete, restart Setup from the CD to install again. Rescue can save the logs to USB.");
    default: return _("The hardware report explains why Setup cannot continue. Read the report or choose Restart to start the computer again.");
    }
}

/* ---- build ---- */
static void build_welcome(struct st_app *a)
{
    int y = CY;
    a->r[0] = (struct du_rect){CX, y, CW, H1}; y += H1 + 12;
    int h = para(F_UI, CW, LP, welcome_p1()); a->r[1] = (struct du_rect){CX, y, CW, h}; y += h + 12;
    h = para(F_UI, CW, LP, _(W_P2)); a->r[2] = (struct du_rect){CX, y, CW, h}; y += h + 12;
    h = para(F_UI, CW - 20, LP, _(W_BOX)); a->r[3] = (struct du_rect){CX, y, CW, h + 16};
    /* fx-l10n: Setup asks the language first (localization.md D7): each
     * language named in itself; the choice switches Setup at once and
     * becomes the installed system's display language. */
    y = a->r[3].y + a->r[3].h + 10;
    int italian = ciuki_intl_language() == CIUKI_LANG_IT, lx = CX + st_text_width(F_UI, _("Language:")) + 12;
    a->r[5] = (struct du_rect){CX, y, lx - CX, LS};
    static const char *const languages[2] = {"English", "Italiano"};   /* l10n-ignore: names in their own language */
    for (int i = 0; i < 2; i++) {
        int w = st_text_width(F_UI, languages[i]);
        a->r[6 + i] = (struct du_rect){lx + 18, y, w, LS};
        struct du_widget *radio = add(a, DU_RADIO, ST_ID_LANG_EN + i, (struct du_rect){lx, y, 16, LS}, NULL);
        if (radio) { radio->total = 2; radio->value = i == italian; }
        lx += 18 + w + 20;
    }
    a->r[4] = (struct du_rect){CX, y + LS, 0, 0};
    add(a, DU_BUTTON, ST_ID_REPORT, (struct du_rect){CX, BTN_Y - 28, 125, BTN_H}, _("Hardware report"));
    wizard_buttons(a, _("Next >"), 1, 0);
    struct du_widget *back = du_get(a->ui, ST_ID_BACK);
    if (back) { back->id = ST_ID_RESCUE; back->disabled = 0; du_set_text(back, _("Rescue")); }
    du_focus(a->ui, ST_ID_NEXT);
}

static void build_licence(struct st_app *a)
{
    int y = CY;
    a->r[0] = (struct du_rect){CX, y, CW, H1}; y += H1 + 10;
    int h = para(F_UI, CW, LP, _(L_P)); a->r[1] = (struct du_rect){CX, y, CW, h}; y += h + 10;
    int check = BTN_Y - 10 - 17;
    a->r[2] = (struct du_rect){CX, y, CW, check - 10 - y};
    st_view_reset(&a->view, ST_ID_VIEW, a->r[2]);
    if(a->licence_lines) { a->view.lines=a->licence_lines;a->view.capacity=a->licence_capacity+16; }
    for (unsigned i = 0; i < sizeof(L_LINES) / sizeof(L_LINES[0]); i++) st_view_add(&a->view, _(L_LINES[i]), 0, F_UI, DU_INK, 0);
    st_view_add(&a->view, _(L_SOURCES), 0, F_UI, DU_INK, 0);
    st_view_add(&a->view, _(L_NOTICE), 0, F_UI, DU_INK, 0);
    if (a->licence_count) st_view_add(&a->view, _(L_LIST), 0, F_UI, GREY, 0);
    for (unsigned i = 0; i < a->licence_count; i++) st_view_add(&a->view, a->licence_labels[i], 1, F_UI, DU_INK, 0);
    st_view_layout(&a->view);
    add(a, DU_CANVAS, ST_ID_VIEW, a->r[2], NULL);
    struct du_widget *w = add(a, DU_CHECKBOX, ST_ID_ACCEPT, (struct du_rect){CX, check, du_label_width(_(L_ACCEPT)) + 30, 17}, _(L_ACCEPT));
    if (w) w->value = a->answers.accept_licences;
    a->r[3] = (struct du_rect){CX, check, CW, 17};
    wizard_buttons(a, _("Next >"), 0, !a->answers.accept_licences);
    du_focus(a->ui, ST_ID_VIEW);
}

static int hw_row_height(const struct st_hw_row *r, int width)
{
    int h = para(F_UI, width, LS, r->shown);
    return h < 18 ? 18 : h + 3;
}

static void build_hardware(struct st_app *a)
{
    int y = CY;
    a->r[0] = (struct du_rect){CX, y, CW, H1}; y += H1 + 10;
    int h = para(F_UI, CW, LP, _(H_P)); a->r[1] = (struct du_rect){CX, y, CW, h}; y += h + 10;
    a->r[2] = (struct du_rect){CX, y, CW, BTN_Y - 38 - y};
    a->r[3] = (struct du_rect){CX, BTN_Y - 10, 0, 0};
    st_view_reset(&a->view, ST_ID_VIEW, a->r[2]);
    for (unsigned i = 0; i < a->row_count; i++)
        st_view_add(&a->view, st_pool(a, ST_B "%s:" ST_B " %s", _(a->rows[i].name), a->rows[i].shown),
                    0, F_UI, DU_INK, a->rows[i].mark + 1);
    st_view_layout(&a->view);
    add(a, DU_CANVAS, ST_ID_VIEW, a->r[2], NULL);
    int lw = st_text_width(F_UI, _(H_LINK)) + 4;
    add(a, DU_CANVAS, ST_ID_LINK_SAVE, (struct du_rect){CX, BTN_Y - 30, lw, 17}, NULL);
    wizard_buttons(a, _("Next >"), 0, a->stop != ST_STOP_NONE);
    du_focus(a->ui, ST_ID_VIEW);
}

/* The red paragraph above the list: what Next does to the selected disk, or
 * why Setup refuses it (then nothing is erased and Next is disabled). */
static const char D_REFUSED[] = N_("Setup cannot install on this disk: %s.");
static const char *disk_notice(const struct st_disk *d)
{
    static char text[192];
    if (!d) return "";
    if (d->installable) return _(D_ERASE);
    if (!d->refusal[0]) return st_refusal_text(d); /* the generic line, whole */
    snprintf(text, sizeof(text), _(D_REFUSED), st_refusal_text(d));
    return text;
}
static void build_disk(struct st_app *a)
{
    const struct st_disk *d=st_selected_disk(a);
    int y=CY;
    a->r[0]=(struct du_rect){CX,y,CW,H1};y+=H1+6;
    add(a,DU_BUTTON,ST_ID_DISK_PREV,(struct du_rect){CX,y,110,24},_("< Previous disk"));
    add(a,DU_BUTTON,ST_ID_DISK_NEXT,(struct du_rect){CX+116,y,110,24},_("Next disk >")); y+=28;
    /* fx-vmpolish: the notice is its own wrapped paragraph, above the
     * list it speaks of. Inside the scrolling view a disk name of two lines
     * pushed it half out of sight (rc17-vbox/s05.png). */
    a->r[8]=(struct du_rect){CX,y,CW,d?para(F_BOLD,CW,LS,disk_notice(d)):0};
    if(d)y+=a->r[8].h+4;
    const char *labels[3]={_(D_WHOLE),_(D_FREE),_(D_ADV)};
    int heights[3],group=20;
    for(int i=0;i<3;i++){heights[i]=para(F_UI,CW-40,COMP_LINE,labels[i]);group+=heights[i]+3;}
    int group_y=BTN_Y-6-group;
    a->r[2]=(struct du_rect){CX,group_y,CW,group};
    a->r[3]=(struct du_rect){CX,group_y-46,CW,40};
    a->r[1]=(struct du_rect){CX,y,CW,a->r[3].y-6-y};
    st_view_reset(&a->view,ST_ID_VIEW,a->r[1]);
    if(d){
        char size[24];st_disk_size(size,sizeof(size),d->sectors*512);
        char model[41], serial[21];
        device_text_display(model,sizeof(model),d->model,40);
        device_text_display(serial,sizeof(serial),d->serial,20);
        st_view_add(&a->view,st_pool(a,_("\001ATA %u:%u %s\001, serial %s, %s"),d->slot,d->unit,model,serial,size),0,F_UI,DU_INK,0);
        if(d->controller) {
            uint32_t bdf=d->controller-1;
            st_view_add(&a->view,st_pool(a,_("PCI %02X:%02X.%u (%04X:%04X), port %u, device %u"),
                bdf>>8,(bdf>>3)&31,bdf&7,d->hardware&65535,d->hardware>>16,d->channel,d->unit),0,F_UI,DU_INK,0);
        } else st_view_add(&a->view,st_pool(a,_("Legacy IDE channel %u, device %u"),d->channel,d->unit),0,F_UI,DU_INK,0);
        if(d->install==ST_INSTALL_INCOMPLETE)st_view_add(&a->view,_(D_INCOMPLETE),0,F_BOLD,WARN_RED,0);
        if(!d->part_count)st_view_add(&a->view,_("The disk holds no partitions."),0,F_UI,DU_INK,0);
        for(unsigned i=0;i<d->part_count&&i<ST_PARTS;i++){
            const struct st_part *p=&d->parts[i];st_disk_size(size,sizeof(size),p->count*512);
            const char *fs=p->fs[0]?p->fs:st_part_name(p->type);
            st_view_add(&a->view,st_pool(a,_("Partition %u: %c%s %s, %s (type %02Xh), %s, LBA %llu, %llu sectors"),
                i+1,p->letter?p->letter:'-',p->letter?":":"",p->label,fs?fs:_("unknown filesystem"),p->type,size,(unsigned long long)p->start,(unsigned long long)p->count),0,F_UI,WARN_RED,0);
        }
        if(d->part_count>ST_PARTS)st_view_add(&a->view,st_pool(a,_("And %u more partitions will be erased."),d->part_count-ST_PARTS),0,F_UI,WARN_RED,0);
        if(d->sectors>((uint64_t)1<<28))st_view_add(&a->view,_("The disk is larger than 128 GB: CiukiOS uses the first 128 GB and the rest stays unallocated."),0,F_UI,DU_INK,0);
    }
    for(int i=0;i<a->disk_count;i++)if(&a->disks[i]!=d){
        char size[24];st_disk_size(size,sizeof(size),a->disks[i].sectors*512);
        char model[41]; device_text_display(model,sizeof(model),a->disks[i].model,40);
        st_view_add(&a->view,st_pool(a,_("ATA %u:%u %s, %s (not selected)"),a->disks[i].slot,a->disks[i].unit,model,size),0,F_UI,GREY,0);
    }
    for(int i=0;i<a->volume_count;i++)if(a->volumes[i].usb)
        st_view_add(&a->view,st_pool(a,_("USB %c: %s, %s (not selected)"),a->volumes[i].letter,a->volumes[i].label,a->volumes[i].fs),0,F_UI,GREY,0);
    st_view_layout(&a->view);add(a,DU_CANVAS,ST_ID_VIEW,a->r[1],NULL);
    int fy=group_y+16;
    for(int i=0;i<3;i++){
        a->r[5+i]=(struct du_rect){CX+28,fy,CW-40,heights[i]};
        struct du_widget *w=add(a,DU_RADIO,ST_ID_WHOLE+i,(struct du_rect){CX+10,fy,16,LS},NULL);
        if(w){w->total=1;w->value=i==0;w->disabled=i!=0;}fy+=heights[i]+3;
    }
    a->r[4]=(struct du_rect){CX,group_y+group,0,0};
    wizard_buttons(a,_("Next >"),0,a->stop!=ST_STOP_NONE || !d || !d->installable);du_focus(a->ui,ST_ID_VIEW);
}

static int comp_label_width(void) { return CW - 4 - 8 - 16 - 8 - 8 - 56 - 8; }
static void build_components(struct st_app *a)
{
    int y = CY;
    a->r[0] = (struct du_rect){CX, y, CW, H1}; y += H1 + 10;
    int h = para(F_UI, CW, LP, _(C_P)); a->r[1] = (struct du_rect){CX, y, CW, h}; y += h + 10;
    int line = BTN_Y - 8 - 2 * LS, ry = y + 4;
    for (unsigned i = 0; i < SETUP_COMP_COUNT; i++) {
        if(!(st_components_available(a)&st_components[i].bit))continue;
        int rh = para(F_UI, comp_label_width(), COMP_LINE, _(st_components[i].label));
        if (rh < 19) rh = 19;
        struct du_widget *w = add(a, DU_CHECKBOX, ST_ID_COMP + (int)i, (struct du_rect){CX + 8, ry, 16, 17}, NULL);
        if (w) {
            w->value = (a->answers.components & st_components[i].bit) != 0;
            w->disabled = i == 0 || ((st_components[i].requires & ~a->answers.components) != 0);
        }
        a->r[8 + i] = (struct du_rect){CX + 8 + 16 + 8, ry, comp_label_width(), rh};
        ry += rh;
    }
    a->r[2] = (struct du_rect){CX, y, CW, ry - y + 4};
    a->r[3] = (struct du_rect){CX, line, CW, 2 * LS};
    int lw = st_text_width(F_UI, _(C_DEFAULTS)) + 4;
    /* Restore defaults shares the heading row, leaving the full footer
     * width for the localized two-line space estimate. */
    add(a, DU_CANVAS, ST_ID_DEFAULTS, (struct du_rect){CX + CW - lw, CY + 2, lw, LS + 2}, NULL);
    a->r[4] = (struct du_rect){CX, ry + 4, 0, 0};
    wizard_buttons(a, _("Next >"), 0, 0);
    du_focus(a->ui, ST_ID_COMP + 1);
}

int64_t st_clock_basis(struct st_app *a, int64_t utc)
{
    int32_t offset;
    if (!a->clock_utc && a->h.rtc_offset && !a->h.rtc_offset(a->h.ctx, &offset))
        return st_zone_local_to_utc(a->tz, st_zones[a->tz].minutes, utc + offset);
    return utc;
}

static void clock_refresh(struct st_app *a)
{
    if (a->clock_edited) return;
    int64_t now = a->h.realtime ? a->h.realtime(a->h.ctx) : 0;
    now = st_clock_basis(a, now);
    time_t local = (time_t)(now + st_zone_offset(a->tz, st_zones[a->tz].minutes, now));   /* G1: with DST */
    struct tm tm; gmtime_r(&local, &tm);
    snprintf(a->clock_text, sizeof(a->clock_text), "%04d-%02d-%02d %02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1,
             tm.tm_mday, tm.tm_hour, tm.tm_min);
    a->clock_shown = now;
    struct du_widget *w = du_get(a->ui, ST_ID_CLOCK);
    if (w) du_set_text(w, a->clock_text);
}

static void build_user(struct st_app *a)
{
    int y = CY;
    a->r[0] = (struct du_rect){CX, y, CW, H1}; y += H1 + 8;
    int h = para(F_UI, CW, LP, _(U_P)); a->r[1] = (struct du_rect){CX, y, CW, h}; y += h + 8;
    int fx = CX + 130, fw = CW - 130;
    a->r[2] = (struct du_rect){CX, y, 120, 21};
    add(a, DU_EDIT, ST_ID_USER, (struct du_rect){fx, y, fw, 21}, a->answers.user_name); y += 27;
    a->r[3] = (struct du_rect){CX, y, 120, 21};
    add(a, DU_EDIT, ST_ID_COMPUTER, (struct du_rect){fx, y, fw, 21}, a->answers.computer_name); y += 27;
    a->r[4] = (struct du_rect){CX, y, 120, 21};
    add(a, DU_CANVAS, ST_ID_KBD, (struct du_rect){fx, y, fw, 21}, NULL); y += 27;
    a->r[5] = (struct du_rect){CX, y, 120, 21};
    add(a, DU_EDIT, ST_ID_CLOCK, (struct du_rect){fx, y, 130, 21}, a->clock_text); y += 27;
    a->r[8] = (struct du_rect){CX, y, 120, 21};
    add(a, DU_CANVAS, ST_ID_TZ, (struct du_rect){fx, y, fw, 21}, NULL); y += 27;
    struct du_widget *w = add(a, DU_CHECKBOX, ST_ID_UTC, (struct du_rect){fx, y, du_label_width(_(U_UTC)) + 30, 17}, _(U_UTC));
    if (w) w->value = a->clock_utc;
    y += 17 + 8;
    h = para(F_UI, CW - 16, LS, _(U_BOX));
    a->r[6] = (struct du_rect){CX, y, CW, h + 12};
    a->r[7] = (struct du_rect){CX, y + h + 12, 0, 0};
    clock_refresh(a);
    wizard_buttons(a, _("Next >"), 0, 0);
    du_focus(a->ui, ST_ID_USER);
}

static const char *adapter_sentence(struct st_app *a)
{
    const struct ciuki_device_record *nic = a->devices_ok ? st_network_adapter(&a->devices) : NULL;
    if (!nic) return NULL;
    const char *cable = a->net_ok && a->net.link == CIUKI_NET_LINK_DOWN ? _(", cable not connected") :
                        a->net_ok && a->net.link == CIUKI_NET_LINK_UP ? _(", cable connected") : "";
    snprintf(a->adapter_text, sizeof(a->adapter_text), _("Adapter found: \001%.60s\001%s. Choose how this computer gets its address."), nic->name, cable);
    return a->adapter_text;
}

void st_network_refresh(struct st_app *a)
{
    memset(&a->net, 0, sizeof(a->net));
    a->net.version = CIUKI_NET_VERSION; a->net.size = sizeof(a->net);
    a->net_ok = a->h.network && !a->h.network(a->h.ctx, &a->net);
    memset(&a->devices, 0, sizeof(a->devices));
    a->devices.version = CIUKI_DEVICES_VERSION; a->devices.size = sizeof(a->devices);
    a->devices_ok = a->h.devices && !a->h.devices(a->h.ctx, &a->devices);
    a->adapter = adapter_sentence(a);
    a->adapter_none = !a->adapter;
    if (!a->adapter) a->adapter = _(N_NONE);
    /* Keep widgets, edits and focus; only their availability changes. */
    for (int id = ST_ID_DHCP; id <= ST_ID_MANUAL; id++) {
        struct du_widget *w = du_get(a->ui, id);
        if (w) w->disabled = (uint8_t)a->adapter_none;
    }
    for (int i = 0; i < 4; i++) {
        struct du_widget *w = du_get(a->ui, ST_ID_IP + i);
        if (w) w->disabled = (uint8_t)(a->adapter_none || !a->net_manual);
    }
    a->ui->dirty = 1;
}

static void build_network(struct st_app *a)
{
    a->net_ok = a->h.network && !a->h.network(a->h.ctx, &a->net);
    const char *sentence = adapter_sentence(a);
    int none = !sentence;
    if (none) sentence = _(N_NONE);
    a->adapter = sentence; a->adapter_none = none;
    int y = CY;
    a->r[0] = (struct du_rect){CX, y, CW, H1}; y += H1 + 8;
    /* Reserve the maximum sentence height for cable connect/disconnect. */
    int h = para(F_UI, CW, LP, sentence);
    if (h < 3 * LP) h = 3 * LP;
    a->r[1] = (struct du_rect){CX, y, CW, h}; y += h + 8;
    int lw = CW - 22 - 18, fy = y + 16;
    const char *labels[2] = {_(N_DHCP), _(N_MANUAL)};
    for (int i = 0; i < 2; i++) {
        int lh = para(F_UI, lw, LS, labels[i]);
        a->r[5 + i] = (struct du_rect){CX + 10 + 18, fy, lw, lh};
        struct du_widget *w = add(a, DU_RADIO, ST_ID_DHCP + i, (struct du_rect){CX + 10, fy, 16, LS}, NULL);
        if (w) { w->total = 2; w->value = i == a->net_manual; w->disabled = (uint8_t)none; }
        fy += lh + 6;
    }
    char text[4][20] = {"", "", "", ""};
    if (a->answers.network == SETUP_NET_STATIC) {
        uint32_t mask = a->answers.prefix ? 0xffffffffu << (32 - a->answers.prefix) : 0;
        snprintf(text[0], 20, "%u.%u.%u.%u", a->answers.ip[0], a->answers.ip[1], a->answers.ip[2], a->answers.ip[3]);
        snprintf(text[1], 20, "%u.%u.%u.%u", mask >> 24, (mask >> 16) & 255, (mask >> 8) & 255, mask & 255);
        if (a->answers.gateway[0]) snprintf(text[2], 20, "%u.%u.%u.%u", a->answers.gateway[0], a->answers.gateway[1], a->answers.gateway[2], a->answers.gateway[3]);
        if (a->answers.dns[0]) snprintf(text[3], 20, "%u.%u.%u.%u", a->answers.dns[0], a->answers.dns[1], a->answers.dns[2], a->answers.dns[3]);
    }
    for (int i = 0; i < 4; i++) {
        int col = i & 1, rowy = fy + (i / 2) * 25, x = CX + 10 + col * 182;
        a->r[10 + i] = (struct du_rect){x, rowy, 70, 19};
        struct du_widget *w = add(a, DU_EDIT, ST_ID_IP + i, (struct du_rect){x + 74, rowy, 96, 19}, text[i]);
        if (w) w->disabled = (uint8_t)(!a->net_manual || none);
    }
    fy += 50;
    a->r[2] = (struct du_rect){CX, y, CW, fy - y + 2}; y += a->r[2].h + 8;
    fy = y + 16;
    const char *checks[2] = {_(N_IPX), _(N_LOBBY)};
    for (int i = 0; i < 2; i++) {
        int lh = para(F_UI, lw, LS, checks[i]);
        a->r[7 + i] = (struct du_rect){CX + 10 + 18, fy, lw, lh};
        struct du_widget *w = add(a, DU_CHECKBOX, ST_ID_IPX + i, (struct du_rect){CX + 10, fy, 16, LS}, NULL);
        if (w) {
            w->value = i ? a->answers.lobby && (a->answers.components & SETUP_COMP_WINDOWS) : a->answers.ipx;
            w->disabled = i && !(a->answers.components & SETUP_COMP_WINDOWS);
        }
        fy += lh + 4;
    }
    a->r[3] = (struct du_rect){CX, y, CW, fy - y + 4};
    a->r[4] = (struct du_rect){CX, y + a->r[3].h, 0, 0};
    wizard_buttons(a, _("Next >"), 0, 0);
    du_focus(a->ui, none ? ST_ID_IPX : ST_ID_DHCP + a->net_manual);
}

static void hex16(char *out, const uint8_t *b) { for (int i = 0; i < 32; i++) snprintf(out + 2 * i, 3, "%02x", b[i]); }

static void build_summary(struct st_app *a)
{
    int y = CY;
    a->r[0] = (struct du_rect){CX, y, CW, H1}; y += H1 + 8;
    int h = para(F_UI, CW, LP, _(S_P)); a->r[1] = (struct du_rect){CX, y, CW, h}; y += h + 8;
    a->r[2] = (struct du_rect){CX, y, CW, BTN_Y - 10 - y};
    st_view_reset(&a->view, ST_ID_VIEW, a->r[2]);
    const struct setup_plan *p = &a->plan;
    char size[24], size2[24], size3[24], size4[24], size5[24], fp[65], model[48], serial[21];
    device_text_display(model,sizeof(model),p->disk.model,40);
    device_text_display(serial,sizeof(serial),p->disk.serial,20);
    st_disk_size(size, sizeof(size), p->disk.sectors * 512);
    st_view_add(&a->view, st_pool(a, _("\001Disk:\001 ATA %u %s, serial %.20s, %s (%llu sectors)"), p->destination_disk, model,
                serial[0] ? serial : _("none"), size, (unsigned long long)p->disk.sectors), 0, F_UI, DU_INK, 0);
    hex16(fp, p->disk.table_fingerprint);
    st_view_add(&a->view, st_pool(a, _("\001Partition table fingerprint:\001 %s (SHA-256)"), fp), 0, F_UI, DU_INK, 0);
    if (!p->erased_partitions) st_view_add(&a->view, st_pool(a, "%s", _("\001Erased:\001 nothing; the disk holds no partition")), 0, F_UI, DU_INK, 0);
    for (unsigned i = 0; i < p->erased_partitions && i < 16; i++) {
        const char *fs = st_part_name(p->erased[i].type);
        st_disk_size(size2, sizeof(size2), p->erased[i].count * 512);
        st_view_add(&a->view, st_pool(a, _("\001Erased:\001 partition %u, type %02Xh%s%s%s, %s at LBA %llu%s%.11s"),
                    i + 1, p->erased[i].type, fs ? " (" : "", fs ? fs : "", fs ? ")" : "", size2, (unsigned long long)p->erased[i].start,
                    p->erased[i].label[0] ? _(", label ") : "", p->erased[i].label), 0, F_UI, WARN_RED, 0);
    }
    if (p->erased_total>p->erased_partitions) st_view_add(&a->view,st_pool(a,_("\001Erased:\001 and %u more"),p->erased_total-p->erased_partitions),0,F_UI,WARN_RED,0);
    st_disk_size(size, sizeof(size), p->partition_count * 512);
    st_view_add(&a->view, st_pool(a, _("\001New layout:\001 one FAT32 partition of %s at LBA %llu, volume CIUKIOS, Ciuki loader in LBA 1\xe2\x80\x93" "1023"),
                size, (unsigned long long)p->partition_start), 0, F_UI, DU_INK, 0);
    st_disk_size(size, sizeof(size), p->payload_bytes); st_disk_size(size2, sizeof(size2), p->overhead_bytes);
    st_disk_size(size3, sizeof(size3), p->reserve_bytes); st_disk_size(size4, sizeof(size4), p->free_after_bytes);
    st_disk_size(size5, sizeof(size5), p->required_bytes);
    st_view_add(&a->view, st_pool(a, _("\001Space:\001 %s of files + %s FAT allocation + %s pagefile reserve = %s; %s free after installation"),
                size, size2, size3, size5, size4), 0, F_UI, DU_INK, 0);
    char list[200]; size_t k = 0; list[0] = 0;
    for (unsigned i = 0; i < SETUP_COMP_COUNT; i++) if (p->components & st_components[i].bit) {
        int n = snprintf(list + k, sizeof(list) - k, "%s%s", k ? ", " : "", setup_component_names[i]);
        if (n > 0 && (size_t)n < sizeof(list) - k) k += (size_t)n;
    }
    st_view_add(&a->view, st_pool(a, _("\001Components:\001 %s"), list), 0, F_UI, DU_INK, 0);
    st_view_add(&a->view, st_pool(a, _("\001Sources:\001 C: boot image %s, D: CD manifest %s"),
                p->source_image_sha[0] ? p->source_image_sha : _("unknown"), p->source_iso_sha[0] ? p->source_iso_sha : _("unknown")), 0, F_UI, DU_INK, 0);
    const struct setup_answers *s = &p->answers;
    const char *kbd = s->keyboard;
    for (unsigned i = 0; i < st_keyboard_count; i++) if (!strcmp(st_keyboards[i].id, s->keyboard)) kbd = _(st_keyboards[i].label);
    st_view_add(&a->view, st_pool(a, _("\001User:\001 %s \xc2\xb7 computer %s \xc2\xb7 keyboard %s"), s->user_name, s->computer_name, kbd), 0, F_UI, DU_INK, 0);
    st_view_add(&a->view, st_pool(a, _("\001Accounts:\001 %s, administrator, %s \xc2\xb7 CiukiAdministrator (hidden recovery account), %s \xc2\xb7 Guest disabled"),
                s->user_name, s->account_seed ? _("Password set") : _("no password"), s->account_seed ? _("Password set") : _("no password")), 0, F_UI, DU_INK, 0);
    int zone = st_zone_find(s->tz_zone);
    const char *where = zone >= 0 ? st_pool(a, "%s%s", st_zone_label((unsigned)zone), st_zones[zone].daylight[0] ? _(", daylight saving automatic") : "") :
        st_pool(a, _("UTC%c%02d:%02d fixed offset"), s->tz_minutes < 0 ? '-' : '+',
                (s->tz_minutes < 0 ? -s->tz_minutes : s->tz_minutes) / 60, (s->tz_minutes < 0 ? -s->tz_minutes : s->tz_minutes) % 60);
    st_view_add(&a->view, st_pool(a, _("\001Clock:\001 %s, the RTC keeps %s%s"), where,
                s->clock == SETUP_CLOCK_UTC ? "UTC" : _("local time"), s->clock_adjust_s ? st_pool(a, _(", set to %s when the files are copied"), a->clock_text) : ""),
                0, F_UI, DU_INK, 0);
    if (s->network == SETUP_NET_STATIC)
        st_view_add(&a->view, st_pool(a, _("\001Network:\001 manual %u.%u.%u.%u/%u, gateway %u.%u.%u.%u, DNS %u.%u.%u.%u \xc2\xb7 IPX %s \xc2\xb7 game lobby %s"),
                    s->ip[0], s->ip[1], s->ip[2], s->ip[3], s->prefix, s->gateway[0], s->gateway[1], s->gateway[2], s->gateway[3],
                    s->dns[0], s->dns[1], s->dns[2], s->dns[3], s->ipx ? _("on") : _("off"), s->lobby ? _("on") : _("off")), 0, F_UI, DU_INK, 0);
    else st_view_add(&a->view, st_pool(a, _("\001Network:\001 %s \xc2\xb7 IPX %s \xc2\xb7 game lobby %s"), s->network == SETUP_NET_DHCP ? _("automatic (DHCP)") : _("none"),
                     s->ipx ? _("on") : _("off"), s->lobby ? _("on") : _("off")), 0, F_UI, DU_INK, 0);
    st_view_add(&a->view, s->unattended ? st_pool(a, _("\001Answers:\001 %s (unattended)"), s->source)
                                        : st_pool(a, "%s", _("\001Answers:\001 entered on these pages")), 0, F_UI, DU_INK, 0);
    st_view_layout(&a->view);
    add(a, DU_CANVAS, ST_ID_VIEW, a->r[2], NULL);
    wizard_buttons(a, _("Install"), 0, 0);
    du_focus(a->ui, ST_ID_VIEW);
}

static void build_restart(struct st_app *a)
{
    button(a, ST_ID_RESTART, CX + CW - 2 * BTN_W - 6, BTN_W, _("Restart"), 1, 0);
    button(a, ST_ID_SHUTDOWN, CX + CW - BTN_W, BTN_W, _("Shut down"), 0, 0);
    du_focus(a->ui, ST_ID_RESTART);
}

static void build_stop(struct st_app *a)
{
    if (a->page == ST_PAGE_STOP) button(a, ST_ID_REPORT, CX + CW - BTN_W - 6 - 130, 130, _("Hardware report"), 0, 0);
    if (a->page == ST_PAGE_FAILED || a->page == ST_PAGE_STATUS) button(a, ST_ID_RESCUE, CX + CW - 2 * BTN_W - 6, BTN_W, _("Rescue"), 0, 0);
    button(a, ST_ID_RESTART, CX + CW - BTN_W, BTN_W, _("Restart"), 1, 0);
    du_focus(a->ui, ST_ID_RESTART);
}

/* ---- sec-user-02: masked password fields ---- */
static size_t secret_len(const char *s) { const char *end = memchr(s, 0, ST_SECRET_BYTES); return end ? (size_t)(end - s) : ST_SECRET_BYTES - 1; }
static void secret_field(struct st_app *a, int index, int x, int y, int w)
{
    add(a, DU_CANVAS, ST_ID_SECRET + index, (struct du_rect){x, y, w, 21}, NULL);
}

static void build_account(struct st_app *a)
{
    int y = CY;
    a->r[0] = (struct du_rect){CX, y, CW, H1}; y += H1 + 8;
    int h = para(F_UI, CW, LP, _(A_P)); a->r[1] = (struct du_rect){CX, y, CW, h}; y += h + 8;
    int fx = CX + 130, fw = CW - 130;
    for (int i = 0; i < 2; i++) { a->r[2 + i] = (struct du_rect){CX, y, 120, 21}; secret_field(a, i, fx, y, fw); y += 27; }
    h = para(F_UI, CW, LP, _(A_R)); a->r[4] = (struct du_rect){CX, y + 2, CW, h}; y += h + 10;
    for (int i = 2; i < 4; i++) { a->r[3 + i] = (struct du_rect){CX, y, 120, 21}; secret_field(a, i, fx, y, fw); y += 27; }
    h = para(F_UI, CW - 16, LS, _(A_BOX));
    a->r[7] = (struct du_rect){CX, y + 2, CW, h + 12};
    a->r[8] = (struct du_rect){CX, y + 2 + h + 12, 0, 0};
    wizard_buttons(a, _("Next >"), 0, 0);
    du_focus(a->ui, ST_ID_SECRET);
}

static void build_repair(struct st_app *a)
{
    int y = CY;
    a->r[0] = (struct du_rect){CX, y, CW, H1}; y += H1 + 8;
    int h = para(F_UI, CW, LP, _(RP_P)); a->r[1] = (struct du_rect){CX, y, CW, h}; y += h + 6;
    h = para(F_UI, CW - 16, LS, _(RP_WARN)); a->r[2] = (struct du_rect){CX, y, CW, h + 10}; y += h + 16;
    int count = a->repair_volumes;
    if (!count) { h = para(F_UI, CW, LS, _(RP_NONE)); a->r[3] = (struct du_rect){CX, y, CW, h}; y += h + 6; }
    for (int i = 0; i < count && i < 4; i++) {
        a->r[10 + i] = (struct du_rect){CX + 22, y, CW - 22, LS};
        struct du_widget *w = add(a, DU_RADIO, ST_ID_REPAIR_VOLUME + i, (struct du_rect){CX + 4, y, 16, LS}, NULL);
        if (w) { w->total = count; w->value = i == a->repair_choice; }
        y += LS + 4;
    }
    a->r[4] = (struct du_rect){CX, y + 2, CW, LS * 2}; y += LS * 2 + 6;
    int fx = CX + 130, fw = CW - 130, disabled = !count || a->repair_state != 0;
    for (int i = 0; i < 2; i++) {
        a->r[5 + i] = (struct du_rect){CX, y, 120, 21};
        struct du_widget *w = add(a, DU_CANVAS, ST_ID_SECRET + i, (struct du_rect){fx, y, fw, 21}, NULL);
        if (w) w->disabled = (uint8_t)disabled;
        y += 27;
    }
    a->r[7] = (struct du_rect){CX, y, 0, 0};
    int x = CX + CW - BTN_W;
    button(a, ST_ID_REPAIR_RUN, x - 6 - 110, 110, _("Reset password"), 1, disabled);
    button(a, ST_ID_CLOSE, x, BTN_W, _("Close"), 0, 0);
    if (!disabled) du_focus(a->ui, ST_ID_SECRET);
    else du_focus(a->ui, ST_ID_CLOSE);
}

/* fx-bc-st2: System Recovery page. */
static void build_recovery(struct st_app *a)
{
    const struct st_recovery *r = &a->recovery;
    int y = CY;
    a->r[0] = (struct du_rect){CX, y, CW, H1}; y += H1 + 8;
    int h = para(F_UI, CW, LP, _(RV_P)); a->r[1] = (struct du_rect){CX, y, CW, h}; y += h + 8;
    a->r[2] = (struct du_rect){CX, y, CW, LS}; y += LS + 2;
    if (!r->set_count) { h = para(F_UI, CW, LS, _(RV_NO_SET)); a->r[3] = (struct du_rect){CX + 22, y, CW - 22, h}; y += h + 4; }
    int busy = r->state == 1;
    for (unsigned i = 0; i < r->set_count && i < 4; i++) {
        a->r[10 + i] = (struct du_rect){CX + 22, y, CW - 22, LS};
        struct du_widget *w = add(a, DU_RADIO, ST_ID_RECOVERY_SET + (int)i, (struct du_rect){CX + 4, y, 16, LS}, NULL);
        if (w) { w->total = 1; w->value = (int)i == r->set_choice; w->disabled = (uint8_t)(busy || r->pending); }
        y += LS + 3;
    }
    y += 4;
    a->r[4] = (struct du_rect){CX, y, CW, LS}; y += LS + 2;
    if (!r->target_count) { h = para(F_UI, CW, LS, _(RV_NO_TARGET)); a->r[5] = (struct du_rect){CX + 22, y, CW - 22, h}; y += h + 4; }
    for (unsigned i = 0; i < r->target_count && i < 4; i++) {
        a->r[14 + i] = (struct du_rect){CX + 22, y, CW - 22, LS};
        struct du_widget *w = add(a, DU_RADIO, ST_ID_RECOVERY_TARGET + (int)i, (struct du_rect){CX + 4, y, 16, LS}, NULL);
        if (w) { w->total = 2; w->value = (int)i == r->target_choice; w->disabled = (uint8_t)busy; }
        y += LS + 3;
    }
    a->r[6] = (struct du_rect){CX, y + 6, CW, BTN_Y - 10 - (y + 6)};
    a->r[7] = (struct du_rect){CX, y + 6 + LS * 3, 0, 0};
    int x = CX + CW - BTN_W;
    int disabled = busy || !r->target_count || (!r->set_count && !r->pending) || r->pending == 3;
    int wide = r->pending >= 4 ? 150 : 110;   /* fx-sfix-r7: Cancel import of a first-start import that cannot finish */
    button(a, ST_ID_RECOVERY_RUN, x - 6 - wide, wide, r->pending >= 4 ? _("Cancel import") : r->pending ? _("Continue") : _("Restore"), 1, disabled);
    button(a, ST_ID_CLOSE, x, BTN_W, _("Close"), 0, 0);
    du_focus(a->ui, disabled ? ST_ID_CLOSE : ST_ID_RECOVERY_RUN);
}

static void build_rescue(struct st_app *a)
{
    int y = CY;
    a->r[0] = (struct du_rect){CX, y, CW, H1}; y += H1 + 8;
    int h = para(F_UI, CW, LP, _(RC_P)); a->r[1] = (struct du_rect){CX, y, CW, h}; y += h + 8;
    struct du_widget *upload=add(a,DU_CHECKBOX,ST_ID_UPLOAD,(struct du_rect){CX,y,CW,19},_("Send to ciukios.com when connected"));
    if (upload) { upload->value=!a->upload_disabled; upload->disabled=(uint8_t)a->collecting; }
    y+=23;
    add(a,DU_LABEL,ST_ID_UPLOAD_DESCRIPTION+1,(struct du_rect){CX,y,CW,17},_("Description (optional):")); y+=19;
    upload=add(a,DU_EDIT,ST_ID_UPLOAD_DESCRIPTION,(struct du_rect){CX,y,CW,21},a->upload_description);
    if (upload) upload->disabled=(uint8_t)a->collecting;
    y+=27;
    a->r[3] = (struct du_rect){CX, BTN_Y - 10 - LS * 2, CW, LS * 2};
    a->r[4] = (struct du_rect){CX, a->r[3].y - 6 - LS - 2, du_label_width(_(RC_REPAIR)) + 8, LS + 2};  /* sec-user-02 */
    a->r[5] = (struct du_rect){CX, a->r[4].y - 2 - LS - 2, du_label_width(_(RC_RECOVERY)) + 8, LS + 2};  /* fx-bc-st2 */
    a->r[2] = (struct du_rect){CX, y, CW, a->r[5].y - 6 - y};
    st_view_reset(&a->view, ST_ID_VIEW, a->r[2]);
    char size[24], model[48];
    for (int i = 0; i < a->disk_count; i++) {
        const struct st_disk *d = &a->disks[i];
        device_text_display(model,sizeof(model),d->model,40);
        st_disk_size(size, sizeof(size), d->sectors * (d->sector_size ? d->sector_size : 512));
        st_view_add(&a->view, st_pool(a, ST_B "ATA %u:%u" ST_B " %s, %s%s", d->slot, d->unit, model, size, /* l10n-ignore */
                    d->install == ST_INSTALL_DONE ? _(", CiukiOS installed") : d->install == ST_INSTALL_INCOMPLETE ? _(", installation incomplete") : ""), 0, F_UI, DU_INK, 0);
        for (unsigned p = 0; p < d->part_count && p < ST_PARTS; p++) {
            const struct st_part *q = &d->parts[p];
            const char *fs = q->fs[0] ? q->fs : st_part_name(q->type);
            st_disk_size(size, sizeof(size), q->count * 512);
            st_view_add(&a->view, st_pool(a, "    %c%s partition %u, %s, %s%s%s", q->letter ? q->letter : '-', q->letter ? ":" : "", p + 1,
                        fs ? fs : _("unknown type"), size, q->label[0] ? ", " : "", q->label), 0, F_UI, DU_INK, 0);
        }
    }
    if (!a->disk_count) st_view_add(&a->view, _("No ATA hard disk was found."), 0, F_UI, DU_INK, 0);
    for (int i = 0; i < a->volume_count; i++) {
        const struct st_volume *v = &a->volumes[i];
        st_view_add(&a->view, st_pool(a, ST_B "%c:" ST_B " %s%s%s%s", v->letter, v->usb ? _("USB drive") : v->letter == 'C' ? _("Setup CD boot image") :
                    v->letter == 'D' ? _("Setup CD") : "volume", v->label[0] ? ", " : "", v->label, v->usb && !v->writable ? _(", read-only") : ""), 0, F_UI, DU_INK, 0);
    }
    st_view_layout(&a->view);
    add(a, DU_CANVAS, ST_ID_VIEW, a->r[2], NULL);
    add(a, DU_CANVAS, ST_ID_REPAIR, a->r[4], NULL);
    add(a, DU_CANVAS, ST_ID_RECOVERY, a->r[5], NULL);   /* fx-bc-st2 */
    int x = CX + CW - BTN_W;
    /* fx-testerlogs round 3 (P2-12): while the logs are collected the button cancels. */
    button(a, ST_ID_COPY_LOGS, x - 6 - 110 - 6 - 120, 120, a->collecting ? _("Cancel") : _("Collect logs to USB"), 0, 0);
    button(a, ST_ID_REPORT, x - 6 - 110, 110, _("Hardware report"), 0, 0);
    button(a, ST_ID_CLOSE, x, BTN_W, _("Close"), 1, 0);
    du_focus(a->ui, ST_ID_COPY_LOGS);
}

static void build_text(struct st_app *a)
{
    int y = CY;
    a->r[0] = (struct du_rect){CX, y, CW, H1}; y += H1 + 8;
    a->r[1] = (struct du_rect){CX, y, CW, BTN_Y - 10 - y};
    struct du_widget *w = add(a, DU_TEXTAREA, ST_ID_TEXT, a->r[1], NULL);
    if (w) w->data = &a->text;
    if (a->text_ready) du_ta_fit(&a->text, a->r[1]);
    int x = CX + CW - BTN_W;
    if (a->back_page == ST_PAGE_RESCUE || a->back_page == ST_PAGE_STOP || a->back_page == ST_PAGE_HARDWARE)
        button(a, ST_ID_SAVE_REPORT, x - 6 - 130, 130, _("Save report to USB"), 0, 0);
    button(a, ST_ID_CLOSE, x, BTN_W, _("Close"), 1, 0);
    du_focus(a->ui, ST_ID_TEXT);
}

void st_page_build(struct st_app *a)
{
    struct du_ui *u = a->ui;
    u->count = 0; u->focus = -1; u->capture = -1; u->hover = -1;
    a->pool_used = 0; a->popup = 0;
    memset(a->r, 0, sizeof(a->r));
    switch (a->page) {
    case ST_PAGE_WELCOME: build_welcome(a); break;
    case ST_PAGE_LICENCE: build_licence(a); break;
    case ST_PAGE_HARDWARE: build_hardware(a); break;
    case ST_PAGE_DISK: build_disk(a); break;
    case ST_PAGE_COMPONENTS: build_components(a); break;
    case ST_PAGE_USER: build_user(a); break;
    case ST_PAGE_ACCOUNT: build_account(a); break;
    case ST_PAGE_NETWORK: build_network(a); break;
    case ST_PAGE_SUMMARY: build_summary(a); break;
    case ST_PAGE_COPY:
        button(a, ST_ID_CANCEL, CX + CW - BTN_W, BTN_W, _("Cancel"), 0, 0);
        du_focus(u, ST_ID_CANCEL);
        break;
    case ST_PAGE_RESTART: build_restart(a); break;
    case ST_PAGE_STOP: case ST_PAGE_FAILED: case ST_PAGE_STATUS: build_stop(a); break;
    case ST_PAGE_RESCUE: build_rescue(a); break;
    case ST_PAGE_TEXT: build_text(a); break;
    case ST_PAGE_REPAIR: build_repair(a); break;
    case ST_PAGE_RECOVERY: build_recovery(a); break;   /* fx-bc-st2 */
    case ST_PAGES: break;
    }
    u->dirty = 1;
}

/* Content bottom of the page's own layout: the layout test checks that every
 * page's content ends above the button row at 640x480. */
int st_page_height(struct st_app *a, enum st_page p)
{
    switch (p) {
    case ST_PAGE_WELCOME: case ST_PAGE_DISK: case ST_PAGE_COMPONENTS: case ST_PAGE_NETWORK: return a->r[4].y;
    case ST_PAGE_HARDWARE: return a->r[3].y;
    case ST_PAGE_USER: return a->r[7].y;
    case ST_PAGE_ACCOUNT: return a->r[8].y;
    case ST_PAGE_REPAIR: return a->r[7].y;
    case ST_PAGE_RECOVERY: return a->r[7].y;   /* fx-bc-st2 */
    default: return 0;
    }
}

/* ---- collect: widgets -> answers ---- */
static const char *text_of(struct st_app *a, int id) { struct du_widget *w = du_get(a->ui, id); return w ? w->text : ""; }
static int value_of(struct st_app *a, int id) { struct du_widget *w = du_get(a->ui, id); return w ? w->value : 0; }

void st_page_collect(struct st_app *a)
{
    struct setup_answers *s = &a->answers;
    switch (a->page) {
    case ST_PAGE_LICENCE: s->accept_licences = (uint8_t)value_of(a, ST_ID_ACCEPT); break;
    case ST_PAGE_COMPONENTS: {
        uint32_t c = SETUP_COMP_SYSTEM;
        for (unsigned i = 1; i < SETUP_COMP_COUNT; i++) if (value_of(a, ST_ID_COMP + (int)i)) c |= st_components[i].bit;
        s->components = st_components_select(a,c);
        if (!(c & SETUP_COMP_WINDOWS)) s->lobby = 0;
        break;
    }
    case ST_PAGE_USER: {
        const char *name = text_of(a, ST_ID_USER);
        while (*name == ' ') name++;
        snprintf(s->user_name, sizeof(s->user_name), "%s", name);
        for (size_t n = strlen(s->user_name); n && s->user_name[n - 1] == ' '; n--) s->user_name[n - 1] = 0;
        snprintf(s->computer_name, sizeof(s->computer_name), "%.15s", text_of(a, ST_ID_COMPUTER));
        for (char *p = s->computer_name; *p; p++) if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
        snprintf(s->keyboard, sizeof(s->keyboard), "%s", st_keyboards[a->kbd].id);
        s->tz_minutes = (int16_t)st_zones[a->tz].minutes;
        snprintf(s->tz_zone, sizeof(s->tz_zone), "%s", st_zones[a->tz].id);
        a->clock_utc = value_of(a, ST_ID_UTC);
        s->clock = a->clock_utc ? SETUP_CLOCK_UTC : SETUP_CLOCK_LOCAL;
        snprintf(a->clock_text, sizeof(a->clock_text), "%s", text_of(a, ST_ID_CLOCK));
        break;
    }
    case ST_PAGE_NETWORK:
        a->net_manual = value_of(a, ST_ID_MANUAL);
        s->ipx = (uint8_t)value_of(a, ST_ID_IPX);
        s->lobby = (uint8_t)(value_of(a, ST_ID_LOBBY) && (s->components & SETUP_COMP_WINDOWS));
        break;
    default: break;
    }
}

/* ---- painting ---- */
static void text_at(struct du_canvas *c, int font, int x, int y, int lh, const char *s, uint32_t ink) { st_text_line(c, font, x, y, lh, s, ink); }
static int wrap(struct du_canvas *c, int font, struct du_rect r, int lh, const char *s, uint32_t ink) { return st_text_wrap(c, font, r, lh, s, ink); }
static void right_text(struct du_canvas *c, int font, int right, int y, int lh, const char *s, uint32_t ink)
{ text_at(c, font, right - st_text_width(font, s), y, lh, s, ink); }

static int step_of(const struct st_app *a)
{
    enum st_page p = a->page == ST_PAGE_TEXT ? a->back_page : a->page;
    /* The Passwords page belongs to the "User and computer" step. */
    if (p <= ST_PAGE_USER) return (int)p;
    if (p == ST_PAGE_ACCOUNT) return 5;
    if (p == ST_PAGE_NETWORK) return 6;
    if (p == ST_PAGE_SUMMARY || p == ST_PAGE_COPY) return 7;
    return -1;
}

static void portrait(struct st_app *a, struct du_canvas *c, int x, int y)
{
    du_fill(c, (struct du_rect){x, y, ST_PORTRAIT + 4, ST_PORTRAIT + 4}, SILVER);
    if (!a->h.portrait) { du_fill(c, (struct du_rect){x + 2, y + 2, ST_PORTRAIT, ST_PORTRAIT}, 0x375564u); return; }
    for (int row = 0; row < ST_PORTRAIT; row++) {
        int py = y + 2 + row;
        if (py < c->clip.y || py >= c->clip.y + c->clip.h) continue;
        const uint32_t *src = a->h.portrait + (row * 256 / ST_PORTRAIT) * 256;
        uint32_t *dst = c->pixels + (size_t)py * (size_t)c->width + x + 2;
        for (int col = 0; col < ST_PORTRAIT; col++) {
            int px = x + 2 + col;
            if (px >= c->clip.x && px < c->clip.x + c->clip.w) dst[col] = src[col * 256 / ST_PORTRAIT] & 0xffffffu;
        }
    }
}

static void frame(struct st_app *a, struct du_canvas *c)
{
    du_fill(c, (struct du_rect){0, 0, c->width, c->height}, ST_BACKGROUND);
    struct du_rect f = {FX, FY, FW, FH};
    du_fill(c, f, DU_FACE);
    du_edge(c, f, DU_RAISED);
    struct desk_paint p = {c->pixels, c->width, c->height, c->clip.x, c->clip.y, c->clip.w, c->clip.h};
    desk_paint_hgradient(&p, FX + 2, FY + 2, FW - 4, TITLE_H, desk_theme->title[0], desk_theme->title[1]);
    text_at(c, F_BOLD, FX + 8, FY + 2, TITLE_H, _("CiukiOS Setup"), WHITE);
    const char *right = NULL; char step[24];
    int s = step_of(a);
    if (s >= 0) { snprintf(step, sizeof(step), _("Step %d of 8"), s + 1); right = step; }
    else if (a->page == ST_PAGE_RESTART) right = _("Finished");
    else if (a->page == ST_PAGE_STOP) right = _("Setup cannot continue");
    else if (a->page == ST_PAGE_FAILED) right = _("Setup did not complete");
    else if (a->page == ST_PAGE_STATUS) right = _("Setup stopped");
    else if (a->page == ST_PAGE_REPAIR) right = _("Account repair");
    else if (a->page == ST_PAGE_RECOVERY) right = _("System Recovery");
    else right = _("Rescue console");
    right_text(c, F_UI, FX + FW - 8, FY + 2, TITLE_H, right, WHITE);
    /* Sidebar: the approved Ciuki portrait, the release, the tagline, the steps. */
    du_fill(c, (struct du_rect){SIDE_X, BODY_Y, SIDE_W, BODY_B - BODY_Y}, ST_SIDEBAR);
    int px = SIDE_X + (SIDE_W - ST_PORTRAIT - 4) / 2, py = BODY_Y + 18;
    portrait(a, c, px, py);
    int y = py + ST_PORTRAIT + 4 + 12;
    const char *release = "CiukiOS 1.0 Beta"; /* l10n-ignore */
    text_at(c, F_H1, SIDE_X + (SIDE_W - st_text_width(F_H1, release)) / 2, y, 17, release, WHITE);
    y += 17 + 12;
    if (a->page == ST_PAGE_WELCOME || a->page == ST_PAGE_RESTART) {
        /* Centred two-line tagline. */
        const char *t = TAGLINE, *space = NULL;
        for (const char *q = t; *q; q++) if (*q == ' ' && st_text_width(F_UI, t) > SIDE_W - 20) {
            char head[64]; size_t n = (size_t)(q - t); if (n >= sizeof(head)) break;
            memcpy(head, t, n); head[n] = 0;
            if (st_text_width(F_UI, head) <= SIDE_W - 20) space = q;
        }
        if (space) {
            char head[64]; size_t n = (size_t)(space - t); memcpy(head, t, n); head[n] = 0;
            text_at(c, F_UI, SIDE_X + (SIDE_W - st_text_width(F_UI, head)) / 2, y, LS, head, SILVER);
            text_at(c, F_UI, SIDE_X + (SIDE_W - st_text_width(F_UI, space + 1)) / 2, y + LS, LS, space + 1, SILVER);
        } else text_at(c, F_UI, SIDE_X + (SIDE_W - st_text_width(F_UI, t)) / 2, y, LS, t, SILVER);
    }
    if (s >= 0) {
        int sy = BODY_B - 18 - 8 * 17;
        for (int i = 0; i < 8; i++) {
            uint32_t ink = i == s ? WHITE : SILVER;
            if (i == s) du_triangle(c, SIDE_X + 13, sy + i * 17 + 8, 3, 7, WHITE);
            text_at(c, F_UI, SIDE_X + 10 + (i == s ? 10 : 0), sy + i * 17, 17, _(steps[i]), ink);
        }
    }
    /* Footer on the wallpaper. */
    const char *left = _(F_KEYS), *log = _(F_LOG);
    if (a->page == ST_PAGE_COPY) left = _(F_COPY);
    else if (a->page == ST_PAGE_RESTART) { left = _(F_DONE); log = NULL; }
    else if (a->page == ST_PAGE_STOP || a->page == ST_PAGE_FAILED || a->page == ST_PAGE_STATUS) { left = _(F_STOP); log = _(F_MEMORY); }
    else if (a->page == ST_PAGE_RESCUE || a->page == ST_PAGE_REPAIR || a->page == ST_PAGE_RECOVERY || (a->page == ST_PAGE_TEXT && s < 0)) { left = _(F_RESCUE); log = _(F_MEMORY); }
    text_at(c, F_UI, FX, FOOT_Y, LS, left, SILVER);
    if (log) right_text(c, F_UI, FX + FW, FOOT_Y + LS, LS, log, SILVER);
}

static void heading(struct du_canvas *c, struct du_rect r, const char *s) { text_at(c, F_H1, r.x, r.y, r.h, s, DU_INK); }
static void well(struct du_canvas *c, struct du_rect r) { du_well(c, r, DU_WINDOW); }
static void legend(struct du_canvas *c, struct du_rect r, const char *s)
{
    du_edge(c, (struct du_rect){r.x, r.y + 7, r.w, r.h - 7}, DU_ETCHED);
    int w = st_text_width(F_UI, s);
    du_fill(c, (struct du_rect){r.x + 6, r.y, w + 8, LS}, DU_FACE);
    text_at(c, F_UI, r.x + 10, r.y, LS, s, DU_INK);
}

static void paint_welcome(struct st_app *a, struct du_canvas *c)
{
    heading(c, a->r[0], _(W_H));
    wrap(c, F_UI, a->r[1], LP, welcome_p1(), DU_INK);
    wrap(c, F_UI, a->r[2], LP, _(W_P2), DU_INK);
    well(c, a->r[3]);
    wrap(c, F_UI, (struct du_rect){a->r[3].x + 10, a->r[3].y + 8, CW - 20, a->r[3].h - 16}, LP, _(W_BOX), DU_INK);
    text_at(c, F_UI, a->r[5].x, a->r[5].y, LS, _("Language:"), DU_INK);
    text_at(c, F_UI, a->r[6].x, a->r[6].y, LS, "English", DU_INK);   /* l10n-ignore */
    text_at(c, F_UI, a->r[7].x, a->r[7].y, LS, "Italiano", DU_INK);  /* l10n-ignore */
}

/* fx-itnames: the Stop page's "Everything else" line, as translatable text (index = row order Firmware, Hard disk,
 * CD-ROM, Display, Input). Italian cannot be built from English "is"/"are" and lower-case words: the nouns have
 * genders ("la scheda video è supportata", "i dispositivi di input sono supportati"). */
static const char *stop_category_name(unsigned n)
{
    switch (n) {
    case 0: return C_("hardware categories that passed", "firmware");
    case 1: return C_("hardware categories that passed", "disk");
    case 2: return C_("hardware categories that passed", "CD-ROM");
    case 3: return C_("hardware categories that passed", "display");
    default: return C_("hardware categories that passed", "input");
    }
}
static const char *stop_category_supported(unsigned n)
{
    switch (n) {
    case 0: return C_("hardware categories that passed", "Firmware is supported.");
    case 1: return C_("hardware categories that passed", "Disk is supported.");
    case 2: return C_("hardware categories that passed", "CD-ROM is supported.");
    case 3: return C_("hardware categories that passed", "Display is supported.");
    default: return C_("hardware categories that passed", "Input is supported.");
    }
}

static void paint_hardware_rows(struct st_app *a, struct du_canvas *c, struct du_rect box, int name_w)
{
    struct du_rect old = c->clip;
    c->clip = du_intersection(old, (struct du_rect){box.x + 2, box.y + 2, box.w - 4, box.h - 4});
    int y = box.y + 4, tw = box.w - 4 - 8 - 18 - 6 - name_w - 6 - 8;
    for (unsigned i = 0; i < a->row_count; i++) {
        const struct st_hw_row *r = &a->rows[i];
        if (a->page == ST_PAGE_STOP && r->mark != ST_MARK_STOP) continue;
        st_mark_paint(c, box.x + 6, y + 3, 12, (enum st_mark)r->mark);
        text_at(c, F_BOLD, box.x + 6 + 18 + 6, y, 18, _(r->name), DU_INK);
        int h = wrap(c, F_UI, (struct du_rect){box.x + 6 + 18 + 6 + name_w + 6, y + 1, tw, 0x7fff}, LS, r->shown, DU_INK);
        y += h < 18 ? 18 : h + 3;
    }
    if (a->page == ST_PAGE_STOP) {
        /* "Everything else": the categories that passed. fx-itnames: the whole sentence is translatable. One category gets
         * its own sentence (gender and number agree in every language); two or more share "%s are supported." with the
         * list joined by commas and a translatable last conjunction, headed by a capital letter. */
        char list[160] = ""; size_t k = 0;
        static const char *const names[] = {"Firmware", "Hard disk", "CD-ROM", "Display", "Input"};   /* l10n-ignore: row keys (hw.c) */
        unsigned ok = 0, total = 0, only = 0;
        for (unsigned n = 0; n < 5; n++) for (unsigned i = 0; i < a->row_count; i++)
            if (!strcmp(a->rows[i].name, names[n]) && a->rows[i].mark != ST_MARK_STOP) { ok++; only = n; }
        for (unsigned n = 0; n < 5; n++) for (unsigned i = 0; i < a->row_count; i++) {
            if (strcmp(a->rows[i].name, names[n]) || a->rows[i].mark == ST_MARK_STOP) continue;
            total++;
            int w = snprintf(list + k, sizeof(list) - k, "%s%s", total == 1 ? "" : total == ok ? C_("hardware categories that passed", " and ") : ", ",
                             stop_category_name(n));
            if (w > 0 && (size_t)w < sizeof(list) - k) k += (size_t)w;
        }
        if (k) {
            char line[200];
            if (ok == 1) snprintf(line, sizeof(line), "%s", stop_category_supported(only));
            else {
                list[0] = (char)(list[0] >= 'a' && list[0] <= 'z' ? list[0] - 32 : list[0]);
                snprintf(line, sizeof(line), C_("hardware categories that passed", "%s are supported."), list);
            }
            st_mark_paint(c, box.x + 6, y + 3, 12, ST_MARK_OK);
            text_at(c, F_BOLD, box.x + 6 + 18 + 6, y, 18, _("Everything else"), DU_INK);
            wrap(c, F_UI, (struct du_rect){box.x + 6 + 18 + 6 + name_w + 6, y + 1, tw, 0x7fff}, LS, line, DU_INK);
        }
    }
    c->clip = old;
}

static void paint_licence(struct st_app *a, struct du_canvas *c)
{
    heading(c, a->r[0], _(L_H));
    wrap(c, F_UI, a->r[1], LP, _(L_P), DU_INK);
}

static void paint_hardware(struct st_app *a, struct du_canvas *c)
{
    heading(c, a->r[0], _(H_H));
    wrap(c, F_UI, a->r[1], LP, _(H_P), DU_INK);

}

static void paint_disk(struct st_app *a, struct du_canvas *c)
{
    heading(c,a->r[0],_(D_H));
    const struct st_disk *d=st_selected_disk(a);struct du_rect l=a->r[3];well(c,l);
    int x=l.x+8,y=l.y+3,w=l.w-16;
    text_at(c,F_BOLD,x,y,LS,_("Resulting layout on the selected disk"),DU_INK);y+=LS+2;
    uint64_t sectors=d?d->sectors:0,part=st_partition_sectors(sectors);
    int used=sectors>part+2048?(int)((uint64_t)(w-4)*(part+2048)/sectors):w-4;
    if(used<40)used=40;
    du_outline(c,(struct du_rect){x,y,w,14},0);
    du_fill(c,(struct du_rect){x+1,y+1,2,12},0);
    du_fill(c,(struct du_rect){x+3,y+1,used-2,12},0x000080u);
    if(used<w-4)du_fill(c,(struct du_rect){x+used+1,y+1,w-used-2,12},SILVER);
    char size[24],bar[120];st_disk_size(size,sizeof(size),part*512);
    snprintf(bar,sizeof(bar),"CIUKIOS  FAT32  %s",size); /* l10n-ignore */
    struct du_rect old=c->clip;c->clip=du_intersection(old,(struct du_rect){x+5,y+1,used-8,12});
    text_at(c,F_UI,x+7,y,14,bar,WHITE);c->clip=old;
    legend(c,a->r[2],_("Installation type"));
    const char *labels[3]={_(D_WHOLE),_(D_FREE),_(D_ADV)};
    for(int i=0;i<3;i++)wrap(c,F_UI,a->r[5+i],COMP_LINE,labels[i],i?GREY:DU_INK);
    if(a->r[8].h)wrap(c,F_BOLD,a->r[8],LS,disk_notice(st_selected_disk(a)),WARN_RED);
}

static void component_size(char *out, size_t cap, uint64_t bytes)
{
    /* A real component can consist of small files (the shared DOS image
     * belongs to DOS). Do not truncate a nonzero installed size to 0 MB. */
    if (bytes && bytes < (1u << 20)) {
        if (bytes < 1024) snprintf(out, cap, "%" PRIu64 " B", bytes);
        else snprintf(out, cap, "%" PRIu64 " KB", (bytes + 1023) / 1024);
    } else st_disk_size(out, cap, bytes);
}

static void paint_components(struct st_app *a, struct du_canvas *c)
{
    heading(c, a->r[0], _(C_H));
    wrap(c, F_UI, a->r[1], LP, _(C_P), DU_INK);
    well(c, a->r[2]);
    uint32_t chosen = 0;
    for (unsigned i = 0; i < SETUP_COMP_COUNT; i++) {
        struct du_widget *w = du_get(a->ui, ST_ID_COMP + (int)i);
        if(!w)continue;
        if (w && w->value) chosen |= st_components[i].bit;
        uint32_t ink = w && w->disabled ? GREY : DU_INK;
        struct du_rect r = a->r[8 + i];
        wrap(c, F_UI, (struct du_rect){r.x, r.y + 1, r.w, r.h}, COMP_LINE, _(st_components[i].label), ink);
        if (a->sizes_ok && a->sizes[i].known) {
            char size[24];
            component_size(size, sizeof(size), a->sizes[i].alloc_bytes ? a->sizes[i].alloc_bytes : a->sizes[i].bytes);
            right_text(c, F_UI, a->r[2].x + a->r[2].w - 8, r.y + 1, LS, size, ink);
        }
    }
    char line[160], need[24], avail[24];
    st_disk_size(avail, sizeof(avail), available_bytes(a));
    if (a->sizes_ok) {
        st_disk_size(need, sizeof(need), st_required_estimate(a, chosen | SETUP_COMP_SYSTEM));
        snprintf(line, sizeof(line), _("Space required: \001%s\001 \xc2\xb7 available on the selected disk: %s"), need, avail);
    } else snprintf(line, sizeof(line), _("Space required: \001\xe2\x80\x94\001 \xc2\xb7 available on the selected disk: %s"), avail);
    wrap(c, F_UI, a->r[3], LS, line, DU_INK);
}

static void paint_user(struct st_app *a, struct du_canvas *c)
{
    heading(c, a->r[0], _(U_H));
    wrap(c, F_UI, a->r[1], LP, _(U_P), DU_INK);
    static const char *const labels[4] = {N_("Your name"), N_("Computer name"), N_("Keyboard layout"), N_("Clock")};
    for (int i = 0; i < 4; i++) text_at(c, F_UI, a->r[2 + i].x, a->r[2 + i].y, 21, _(labels[i]), DU_INK);
    text_at(c, F_UI, a->r[8].x, a->r[8].y, 21, _("Time zone"), DU_INK);
    well(c, a->r[6]);
    wrap(c, F_UI, (struct du_rect){a->r[6].x + 8, a->r[6].y + 6, CW - 16, a->r[6].h - 12}, LS, _(U_BOX), DU_INK);
}

static void paint_account(struct st_app *a, struct du_canvas *c)
{
    heading(c, a->r[0], _(A_H));
    wrap(c, F_UI, a->r[1], LP, _(A_P), DU_INK);
    for (int i = 0; i < 2; i++) text_at(c, F_UI, a->r[2 + i].x, a->r[2 + i].y, 21, _(A_LABELS[i]), DU_INK);
    wrap(c, F_UI, a->r[4], LP, _(A_R), DU_INK);
    for (int i = 2; i < 4; i++) text_at(c, F_UI, a->r[3 + i].x, a->r[3 + i].y, 21, _(A_LABELS[i]), DU_INK);
    well(c, a->r[7]);
    wrap(c, F_UI, (struct du_rect){a->r[7].x + 8, a->r[7].y + 6, CW - 16, a->r[7].h - 12}, LS, _(A_BOX), DU_INK);
}

static const char *repair_sentence(struct st_app *a)
{
    if (!a->repair_volumes) return "";
    char letter = a->repair_letters[a->repair_choice];
    switch (a->repair_state) {
    case 1: return st_pool(a, _("Done. Start CiukiOS from drive %c: in Safe Mode and sign in as CiukiAdministrator."), letter);
    case 2: return a->repair_status;
    default: break;
    }
    return a->repair_status[0] ? a->repair_status : "";
}

/* fx-bc-st2 */
static void paint_recovery(struct st_app *a, struct du_canvas *c)
{
    const struct st_recovery *r = &a->recovery;
    heading(c, a->r[0], _(RV_H));
    wrap(c, F_UI, a->r[1], LP, _(RV_P), DU_INK);
    text_at(c, F_UI, a->r[2].x, a->r[2].y, LS, st_pool(a, ST_B "%s" ST_B, _(RV_SETS)), DU_INK);
    if (!r->set_count) wrap(c, F_UI, a->r[3], LS, _(RV_NO_SET), GREY);
    for (unsigned i = 0; i < r->set_count && i < 4; i++) {
        const struct st_recovery_set *s = &r->sets[i];
        char size[24]; st_disk_size(size, sizeof(size), s->bytes);
        text_at(c, F_UI, a->r[10 + i].x, a->r[10 + i].y, LS,
                st_pool(a, _("Drive %c:  SYSTEM.CRS, %s, set %08llx"), s->letter, size,
                        (unsigned long long)(s->manifest.identity.transaction & 0xffffffffu)), r->pending ? GREY : DU_INK);
    }
    text_at(c, F_UI, a->r[4].x, a->r[4].y, LS, st_pool(a, ST_B "%s" ST_B, _(RV_TARGETS)), DU_INK);
    if (!r->target_count) wrap(c, F_UI, a->r[5], LS, _(RV_NO_TARGET), GREY);
    for (unsigned i = 0; i < r->target_count && i < 4; i++)
        text_at(c, F_UI, a->r[14 + i].x, a->r[14 + i].y, LS,
                st_pool(a, _("Drive %c: CiukiOS installation"), r->targets[i]), DU_INK);
    char status[320]; st_recovery_status(a, status, sizeof(status));
    wrap(c, F_UI, a->r[6], LS, status, r->state == 3 || r->pending == 3 || r->pending == 5 ? WARN_RED : DU_INK);
}

static void paint_repair(struct st_app *a, struct du_canvas *c)
{
    heading(c, a->r[0], _(RP_H));
    wrap(c, F_UI, a->r[1], LP, _(RP_P), DU_INK);
    well(c, a->r[2]);
    wrap(c, F_UI, (struct du_rect){a->r[2].x + 8, a->r[2].y + 5, CW - 16, a->r[2].h - 10}, LS, _(RP_WARN), DU_INK);
    if (!a->repair_volumes) wrap(c, F_UI, a->r[3], LS, _(RP_NONE), DU_INK);
    for (int i = 0; i < a->repair_volumes && i < 4; i++)
        text_at(c, F_UI, a->r[10 + i].x, a->r[10 + i].y, LS,
                st_pool(a, _("Drive %c: CiukiOS installation"), a->repair_letters[i]), DU_INK);
    wrap(c, F_UI, a->r[4], LS, repair_sentence(a), a->repair_state == 2 ? WARN_RED : DU_INK);
    int disabled = !a->repair_volumes || a->repair_state != 0;
    static const char *const labels[2] = {N_("New password"), N_("Confirm password")};
    for (int i = 0; i < 2; i++) text_at(c, F_UI, a->r[5 + i].x, a->r[5 + i].y, 21, _(labels[i]), disabled ? GREY : DU_INK);
}

static void paint_network(struct st_app *a, struct du_canvas *c)
{
    static const char *const names[4] = {N_("IP address"), N_("Subnet mask"), N_("Gateway"), N_("DNS server")};
    heading(c, a->r[0], _(N_H));
    wrap(c, F_UI, a->r[1], LP, a->adapter ? a->adapter : "", DU_INK);
    int none = a->adapter_none;
    legend(c, a->r[2], _("Address"));
    wrap(c, F_UI, a->r[5], LS, _(N_DHCP), none ? GREY : DU_INK);
    wrap(c, F_UI, a->r[6], LS, _(N_MANUAL), none ? GREY : DU_INK);
    for (int i = 0; i < 4; i++) text_at(c, F_UI, a->r[10 + i].x, a->r[10 + i].y, 19, _(names[i]), a->net_manual && !none ? DU_INK : GREY);
    legend(c, a->r[3], _("Games on the LAN"));
    struct du_widget *lobby = du_get(a->ui, ST_ID_LOBBY);
    wrap(c, F_UI, a->r[7], LS, _(N_IPX), DU_INK);
    wrap(c, F_UI, a->r[8], LS, _(N_LOBBY), lobby && lobby->disabled ? GREY : DU_INK);
}

static void paint_summary(struct st_app *a, struct du_canvas *c)
{
    heading(c, a->r[0], _(S_H));
    wrap(c, F_UI, a->r[1], LP, _(S_P), DU_INK);
}

static const char *const copy_rows[7] = {
    N_("Partition table written, system volume formatted FAT32 (8 sectors per cluster)"),
    N_("Copying system files"),
    N_("Copying programs and games"),
    N_("Verifying copied files"),
    N_("Writing registry, user and network settings"),
    N_("Creating the pagefile and verifying the installation"),
    N_("Boot sector and Ciuki loader installed (LBA 1\xe2\x80\x93" "1023), verified by read-back"),
};

static enum st_mark copy_mark(const struct st_app *a, int row)
{
    enum setup_phase p = a->progress.phase;
    switch (row) {
    case 0: return p > SETUP_PHASE_FORMAT ? ST_MARK_OK : p >= SETUP_PHASE_PARTITION ? ST_MARK_ACTIVE : ST_MARK_PENDING;
    case 1: case 2: {
        unsigned group = (unsigned)row - 1;
        if (p == SETUP_PHASE_COPY && !a->copy.verifying && a->copy.active == group + 1) return ST_MARK_ACTIVE;
        if (p > SETUP_PHASE_COPY || (p == SETUP_PHASE_COPY && a->copy.done[group] == a->copy.total[group])) return ST_MARK_OK;
        return ST_MARK_PENDING;
    }
    case 3: return p > SETUP_PHASE_COPY ? ST_MARK_OK : p == SETUP_PHASE_COPY && a->copy.verifying ? ST_MARK_ACTIVE : ST_MARK_PENDING;
    case 4: return p > SETUP_PHASE_CONFIGURE ? ST_MARK_OK : p == SETUP_PHASE_CONFIGURE ? ST_MARK_ACTIVE : ST_MARK_PENDING;
    case 5: return p > SETUP_PHASE_PUBLISH ? ST_MARK_OK : p == SETUP_PHASE_PUBLISH ? ST_MARK_ACTIVE : ST_MARK_PENDING;
    default: return p == SETUP_PHASE_COMPLETE ? ST_MARK_OK : ST_MARK_PENDING;
    }
}

static void paint_copy(struct st_app *a, struct du_canvas *c)
{
    int y = CY;
    heading(c, (struct du_rect){CX, y, CW, H1}, _(K_H)); y += H1 + 8;
    int tw = CW - 24;
    for (int i = 0; i < 7; i++) {
        enum st_mark m = copy_mark(a, i);
        const char *text = _(copy_rows[i]);
        char line[400];
        if (m == ST_MARK_ACTIVE && (i == 1 || i == 2) && a->copy.active == (unsigned)i && a->step[0]) {
            snprintf(line, sizeof(line), ST_B "%s" ST_B " " EM " %s", _(copy_rows[i]), a->step);
            text = line;
        } else if (m == ST_MARK_ACTIVE) { snprintf(line, sizeof(line), ST_B "%s" ST_B, _(copy_rows[i])); text = line; }
        st_mark_paint(c, CX + 2, y + 2, 12, m);
        y += wrap(c, F_UI, (struct du_rect){CX + 24, y, tw, 0x7fff}, 13, text, m == ST_MARK_PENDING ? SECONDARY : DU_INK) + 1;
    }
    y += 6;
    struct setup_progress shown = a->progress;
    int verifying = shown.phase == SETUP_PHASE_COPY && a->copy.verifying;
    if (verifying) {
        shown.bytes_done = a->copy.verified_bytes; shown.bytes_total = a->progress.bytes_total;
        shown.files_done = a->copy.verified_files; shown.files_total = a->progress.files_total;
        shown.eta_ms = 0;
    }
    const struct setup_progress *p = &shown;
    unsigned percent = p->bytes_total ? (unsigned)(p->bytes_done * 100 / p->bytes_total) : 0;
    char right[96], files_done[24], files_total[24], line[160], done[24], total[24];
    unsigned minutes = (p->eta_ms + 59999u) / 60000u;
    if (verifying || !p->bytes_total || (!p->eta_ms && percent < 100)) snprintf(right, sizeof(right), "%u %%", percent);
    else if (minutes <= 1) snprintf(right, sizeof(right), _("%u %% \xc2\xb7 less than a minute left"), percent);
    else snprintf(right, sizeof(right), _("%u %% \xc2\xb7 about %u minutes left"), percent, minutes);
    text_at(c, F_UI, CX, y, LS, verifying ? _("Verification progress") : _("Overall progress"), DU_INK);
    right_text(c, F_UI, CX + CW, y, LS, right, DU_INK);
    y += LS + 3;
    struct du_rect bar = {CX, y, CW, 16};
    du_well(c, bar, DU_WINDOW);
    int fill = p->bytes_total ? (int)((uint64_t)(bar.w - 6) * (p->bytes_done > p->bytes_total ? p->bytes_total : p->bytes_done) / p->bytes_total) : 0;
    if (fill > 0) du_fill(c, (struct du_rect){bar.x + 3, bar.y + 3, fill, bar.h - 6}, 0x000080u);
    y += 16 + 3;
    comma(files_done, sizeof(files_done), p->files_done); comma(files_total, sizeof(files_total), p->files_total);
    st_disk_size(done, sizeof(done), p->bytes_done); st_disk_size(total, sizeof(total), p->bytes_total);
    if (verifying) snprintf(line, sizeof(line), _("%s of %s files verified"), files_done, files_total);
    else snprintf(line, sizeof(line), _("%s of %s files \xc2\xb7 %s of %s"), files_done, files_total, done, total);
    text_at(c, F_UI, CX, y, LS, line, SECONDARY);
    unsigned s = p->elapsed_ms / 1000u;
    if (verifying) snprintf(right, sizeof(right), _("Elapsed %u:%02u"), s / 60u, s % 60u);
    else snprintf(right, sizeof(right), _("CD %u.%u MB/s \xc2\xb7 elapsed %u:%02u"), p->throughput_kbps / 1000u, (p->throughput_kbps % 1000u) / 100u, s / 60u, s % 60u);
    right_text(c, F_UI, CX + CW, y, LS, right, SECONDARY);
    y += LS + 8;
    struct du_rect tip = {CX, y, CW, BTN_Y - 8 - y};
    if (tip.h > 30) {
        well(c, tip);
        du_fill(c, (struct du_rect){tip.x + 10, tip.y + 8, 3, tip.h - 16}, 0x000080u);
        struct du_rect old = c->clip;
        c->clip = du_intersection(old, (struct du_rect){tip.x + 2, tip.y + 2, tip.w - 4, tip.h - 4});
        text_at(c, F_BOLD, tip.x + 23, tip.y + 6, LS, _("Did you know?"), DU_INK);
        wrap(c, F_UI, (struct du_rect){tip.x + 23, tip.y + 6 + LS, tip.w - 33, tip.h}, LS, _(st_tips[a->tip % st_tip_count]), DU_INK);
        c->clip = old;
    }
}

static void paint_restart(struct st_app *a, struct du_canvas *c)
{
    int y = CY;
    heading(c, (struct du_rect){CX, y, CW, H1}, _(R_H)); y += H1 + 12;
    char files[24], p[300];
    comma(files, sizeof(files), a->verified_files);
    snprintf(p, sizeof(p), _("CiukiOS 1.0 Beta has been installed on \001%c:\001 and the disk is bootable. The installation was verified: %s files read back with matching sizes and checksums."), 'C', files);
    y += wrap(c, F_UI, (struct du_rect){CX, y, CW, 0x7fff}, LP, p, DU_INK) + 12;
    int h = 10;
    for (int i = 0; i < 3; i++) h += para(F_UI, CW - 24 - 28, 18, _(R_STEPS[i])) + 6;
    struct du_rect box = {CX, y, CW, h + 4};
    well(c, box);
    int sy = y + 10;
    for (int i = 0; i < 3; i++) {
        char n[4]; snprintf(n, sizeof(n), "%d.", i + 1);
        text_at(c, F_BOLD, CX + 12, sy, 18, n, DU_INK);
        sy += wrap(c, F_UI, (struct du_rect){CX + 12 + 28, sy, CW - 24 - 28, 0x7fff}, 18, _(R_STEPS[i]), DU_INK) + 6;
    }
    y += box.h + 12;
    char logs[240];
    snprintf(logs, sizeof(logs), _("Setup log saved to %c:\\SYSTEM\\SETUP.LOG. A copy of the hardware report is in %c:\\SYSTEM\\HARDWARE.TXT."), 'C', 'C');
    wrap(c, F_UI, (struct du_rect){CX, y, CW, 0x7fff}, LS, logs, SECONDARY);
    char left[96];
    uint64_t now = a->now, left_s = a->countdown_deadline > now ? (a->countdown_deadline - now + 999999999ull) / 1000000000ull : 0;
    if (a->restart_state == 0) snprintf(left, sizeof(left), P_("Restarting automatically in \001%llu\001 second", "Restarting automatically in \001%llu\001 seconds", left_s), (unsigned long long)left_s);
    else if (a->restart_state == 1) snprintf(left, sizeof(left), "%s", _("Remove the Setup CD from the drive."));
    else snprintf(left, sizeof(left), "%s", _("Restarting\xe2\x80\xa6"));
    text_at(c, F_UI, CX, BTN_Y, BTN_H, left, DU_INK);
}

static void stop_header(struct du_canvas *c, const char *title, const char *text, int *y)
{
    int cx = CX + 16, cy = *y + 16;
    for (int dy = -16; dy < 16; dy++) for (int dx = -16; dx < 16; dx++) {
        int d2 = (2 * dx + 1) * (2 * dx + 1) + (2 * dy + 1) * (2 * dy + 1);
        if (d2 <= 32 * 32) du_fill(c, (struct du_rect){cx + dx, cy + dy, 1, 1}, 0xc00000u);
    }
    for (int k = -6; k <= 6; k++) {
        du_fill(c, (struct du_rect){cx + k - 1, cy + k - 1, 3, 2}, WHITE);
        du_fill(c, (struct du_rect){cx - k - 1, cy + k - 1, 3, 2}, WHITE);
    }
    int h = wrap(c, F_H1, (struct du_rect){CX + 44, *y, CW - 44, 0x7fff}, 19, title, DU_INK);
    h += 6 + wrap(c, F_UI, (struct du_rect){CX + 44, *y + h + 6, CW - 44, 0x7fff}, LP, text, DU_INK);
    *y += (h > 32 ? h : 32) + 12;
}

static const char *status_text(struct st_app *a)
{
    const char *r = a->status.reason, *k = a->status.key;
    if (!strcmp(r, SETUP_ST_SYNTAX)) return st_pool(a, _("Line %u is not a [Section] header, a comment or a key=value line."), a->status.line);
    if (!strcmp(r, SETUP_ST_VERSION)) return _("This Setup reads answer files of version 1 only.");
    if (!strcmp(r, SETUP_ST_SECTION)) return k[0] ? st_pool(a, _("The section [%s] is not part of the answer file."), k) : _("The answer file has no [Setup] section.");
    if (!strcmp(r, SETUP_ST_UNKNOWN_KEY)) return st_pool(a, _("The key %s is not part of the answer file."), k);
    if (!strcmp(r, SETUP_ST_DUPLICATE)) return st_pool(a, _("%s appears more than once."), k);
    if (!strcmp(r, SETUP_ST_VALUE)) return st_pool(a, _("The value of %s is not valid."), k);
    if (!strcmp(r, SETUP_ST_DEPENDENCY)) return _("The shareware games need the DOS personality: add dos to Components.");
    if (!strcmp(r, SETUP_ST_MISSING)) return st_pool(a, _("The answer file has no value for %s."), k);
    if (!strcmp(r, SETUP_ST_CONSENT)) return _("The selected disk is not empty: EraseDisk=yes is required before Setup erases it.");
    if (!strcmp(r, SETUP_ST_AMBIGUOUS)) return "Disk=auto needs exactly one ATA disk; this computer has more. Use Disk=ataN or the disk's model and serial.";
    if (!strcmp(r, SETUP_ST_NOT_FOUND)) return _("The disk named by Disk= was not found.");
    if (!strcmp(r, SETUP_ST_INSTALLED)) return _("This CiukiOS release is already installed on the selected disk. Remove the CD and restart, or set Reinstall=yes to install it again.");
    if (!strcmp(r, SETUP_ST_TOO_LARGE)) return _("The answer file is larger than 16 KB.");
    if (!strcmp(r, SETUP_ST_READ)) return _("The answer file could not be read.");
    return _("The answer file cannot be used.");
}

static void info_rows(struct du_canvas *c, struct du_rect box, const char *const *names, const char *const *texts, unsigned n)
{
    well(c, box);
    int y = box.y + 6, tw = box.w - 4 - 8 - 100 - 6 - 8;
    for (unsigned i = 0; i < n; i++) {
        if (!texts[i]) continue;
        text_at(c, F_BOLD, box.x + 8, y, 17, names[i], DU_INK);
        /* fx-l10nfit: a row is as tall as info_height() counted it; rows without a value take no
         * room (the State row used to be drawn below the box, over the next paragraph). */
        int used = wrap(c, F_UI, (struct du_rect){box.x + 8 + 100 + 6, y + 1, tw, 0x7fff}, LS, texts[i], DU_INK) + 2;
        y += used < 17 ? 17 : used;
    }
}

static int info_height(const char *const *texts, unsigned n, int w)
{
    int h = 12;
    for (unsigned i = 0; i < n; i++) if (texts[i]) { int t = para(F_UI, w - 4 - 8 - 100 - 6 - 8, LS, texts[i]) + 2; h += t < 17 ? 17 : t; }
    return h;
}

static void paint_stop(struct st_app *a, struct du_canvas *c)
{
    int y = CY;
    if (a->page == ST_PAGE_STOP) {
        stop_header(c, _(E_H), _(E_P), &y);
        int rows = 12;
        for (unsigned i = 0; i < a->row_count; i++) if (a->rows[i].mark == ST_MARK_STOP) rows += hw_row_height(&a->rows[i], CW - 4 - 8 - 18 - 6 - 100 - 6 - 8);
        rows += 18 + 15;
        struct du_rect box = {CX, y, CW, rows};
        well(c, box);
        paint_hardware_rows(a, c, box, 100);
        y += rows + 12;
        char text[400];
        snprintf(text, sizeof(text), _("Error code \001%s\001. The full report is on the CD-ROM screen behind this message and can be saved to a USB drive. The hardware baseline is documented at ciukios.alcybercloud.it/hardware."), st_stop_code(a->stop));
        wrap(c, F_UI, (struct du_rect){CX, y, CW, 0x7fff}, LS, text, DU_INK);
        return;
    }
    if (a->page == ST_PAGE_FAILED) {
        enum setup_error_class cls = (enum setup_error_class)a->failed_class;
        stop_header(c, _(X_H), st_error_text(cls), &y);
        static const char *const phases[] = {N_("plan"), N_("partition table"), N_("format"), N_("copy"), N_("configuration"), N_("publication"), N_("complete")};
        enum setup_phase reached = SETUP_PHASE_PLAN;
        int state_ok = !setup_txn_state(&reached);
        const char *names[5] = {_("Phase"), _("File"), _("Sector"), _("Attempts"), _("State")};
        const char *texts[5] = {0};
        if (a->error_valid) {
            texts[0] = _(phases[a->error.phase <= SETUP_PHASE_COMPLETE ? a->error.phase : 0]);
            if (a->error.path[0]) texts[1] = a->error.path;
            if (a->error.count) texts[2] = st_pool(a, _("LBA %llu, %llu sectors"), (unsigned long long)a->error.lba, (unsigned long long)a->error.count);
            if (a->error.attempt) texts[3] = st_pool(a, _("%u of %u"), a->error.attempt, SETUP_RETRY_MAX);
        }
        texts[4] = state_ok && reached == SETUP_PHASE_PLAN ? _(X_UNTOUCHED) : _(X_STATE);
        struct du_rect box = {CX, y, CW, info_height(texts, 5, CW)};
        info_rows(c, box, names, texts, 5);
        y += box.h + 12;
        wrap(c, F_UI, (struct du_rect){CX, y, CW, 0x7fff}, LS, st_pool(a, "Error " ST_B "%s" ST_B ". Rescue copies the in-memory Setup log to a USB drive.", st_error_id(cls)), DU_INK);
        return;
    }
    stop_header(c, _(Q_H), _(Q_P), &y);
    const char *names[4] = {_("Answer file"), "Status", "Key", "Reason"};
    const char *texts[4] = {a->answers.source[0] ? a->answers.source : "none", a->status.reason, a->status.key[0] ? a->status.key : "-", status_text(a)};
    struct du_rect box = {CX, y, CW, info_height(texts, 4, CW)};
    info_rows(c, box, names, texts, 4);
    y += box.h + 12;
    wrap(c, F_UI, (struct du_rect){CX, y, CW, 0x7fff}, LS, a->status_line, SECONDARY);
}

/* Plaintext stays in the wiped account store; libdeskui sees only stars. */
static void masked_edit(struct st_app *a, const struct du_widget *w, struct du_widget *edit)
{
    *edit = *w; edit->kind = DU_EDIT;
    unsigned field = (unsigned)(w->id - ST_ID_SECRET);
    size_t chars = 0, n = field < ST_SECRET_FIELDS ? secret_len(a->acct.secret[field]) : 0;
    for (size_t i = 0; i < n; i++) chars += ((unsigned char)a->acct.secret[field][i] & 0xc0) != 0x80;
    memset(edit->text, '*', chars); edit->text[chars] = 0;
    edit->cursor = edit->anchor = (unsigned)chars;
}
struct du_rect st_text_caret(struct du_ui *u, const struct du_widget *w, void *ctx)
{
    (void)u;
    if ((unsigned)(w->id - ST_ID_SECRET) >= ST_SECRET_FIELDS) return (struct du_rect){0};
    struct du_widget edit; masked_edit(ctx, w, &edit);
    return du_edit_caret(&edit);
}
static void paint_secret(struct st_app *a, struct du_canvas *c, struct du_widget *w, int focused)
{
    (void)c;
    struct du_widget edit; masked_edit(a, w, &edit);
    du_draw_widget(a->ui, &edit, focused);
    w->offset = edit.offset;
}

static void paint_rescue(struct st_app *a, struct du_canvas *c)
{
    heading(c, a->r[0], _(RC_H));
    wrap(c, F_UI, a->r[1], LP, _(RC_P), DU_INK);
    if (a->status_line[0]) wrap(c, F_UI, a->r[3], LS, a->status_line, DU_INK);
}

static void paint_link(struct du_canvas *c, const struct du_widget *w, const char *s, int focused)
{
    int width = st_text_line(c, F_UI, w->box.x + 2, w->box.y + 1, LS, s, LINK);
    du_hline(c, w->box.x + 2, w->box.y + 1 + LS - 2, width, LINK);
    if (focused) du_dotted(c, (struct du_rect){w->box.x, w->box.y, width + 4, w->box.h});
}

static void paint_combo(struct st_app *a, struct du_canvas *c, const struct du_widget *w, int focused)
{
    const char *label = w->id == ST_ID_KBD ? _(st_keyboards[a->kbd].label) : st_zone_label((unsigned)a->tz);
    du_well(c, w->box, w->disabled ? DU_FACE : DU_WINDOW);
    struct du_rect arrow = {w->box.x + w->box.w - w->box.h + 2, w->box.y + 2, w->box.h - 4, w->box.h - 4};
    du_raised(c, arrow, a->popup == w->id, 0);
    du_triangle(c, arrow.x + arrow.w / 2, arrow.y + arrow.h / 2, 1, 4, DU_INK);
    struct du_rect text = {w->box.x + 3, w->box.y + 3, arrow.x - w->box.x - 5, w->box.h - 6};
    uint32_t ink = DU_INK;
    if (focused && a->popup != w->id) { du_fill(c, text, DU_SELECT); ink = DU_SELECT_INK; du_dotted(c, text); }
    struct du_rect old = c->clip;
    c->clip = du_intersection(old, text);
    text_at(c, F_UI, text.x + 2, text.y, text.h, label, ink);
    c->clip = old;
}

static void canvas_paint(struct st_app *a, struct du_canvas *c, struct du_widget *w, int focused)
{
    switch (w->id) {
    case ST_ID_VIEW: st_view_paint(c, &a->view, focused); break;
    case ST_ID_LINK_SAVE: paint_link(c, w, _(H_LINK), focused); break;
    case ST_ID_DEFAULTS: paint_link(c, w, _(C_DEFAULTS), focused); break;
    case ST_ID_KBD: case ST_ID_TZ: paint_combo(a, c, w, focused); break;
    case ST_ID_REPAIR: paint_link(c, w, _(RC_REPAIR), focused); break;
    case ST_ID_RECOVERY: paint_link(c, w, _(RC_RECOVERY), focused); break;   /* fx-bc-st2 */
    default:
        if (w->id >= ST_ID_SECRET && w->id < ST_ID_SECRET + ST_SECRET_FIELDS) paint_secret(a, c, w, focused);
        break;
    }
}

/* The open drop-down list of a combo box. */
#define POPUP_ROWS 8
static struct du_rect popup_box(struct st_app *a, unsigned *count)
{
    struct du_widget *w = du_get(a->ui, a->popup);
    *count = a->popup == ST_ID_KBD ? st_keyboard_count : st_zone_count;
    if (!w) return (struct du_rect){0, 0, 0, 0};
    unsigned rows = *count < POPUP_ROWS ? *count : POPUP_ROWS;
    struct du_rect r = {w->box.x, w->box.y + w->box.h, w->box.w, (int)rows * 16 + 4};
    if (r.y + r.h > ST_H - 4) r.y = w->box.y - r.h;
    return r;
}

static void paint_popup(struct st_app *a, struct du_canvas *c)
{
    unsigned count; struct du_rect r = popup_box(a, &count);
    if (!r.w) return;
    du_fill(c, r, DU_WINDOW); du_outline(c, r, 0x000000u);
    unsigned rows = count < POPUP_ROWS ? count : POPUP_ROWS;
    struct du_rect old = c->clip;
    c->clip = du_intersection(old, (struct du_rect){r.x + 1, r.y + 1, r.w - 2, r.h - 2});
    for (unsigned i = 0; i < rows; i++) {
        unsigned item = (unsigned)a->popup_top + i;
        if (item >= count) break;
        const char *label = a->popup == ST_ID_KBD ? _(st_keyboards[item].label) : st_zone_label((unsigned)item);
        struct du_rect row = {r.x + 2, r.y + 2 + (int)i * 16, r.w - 4, 16};
        uint32_t ink = DU_INK;
        if ((int)item == a->popup_sel) { du_fill(c, row, DU_SELECT); ink = DU_SELECT_INK; }
        text_at(c, F_UI, row.x + 3, row.y, 16, label, ink);
    }
    c->clip = old;
}

void st_page_paint(struct st_app *a)
{
    struct du_canvas *c = &a->ui->canvas;
    frame(a, c);
    switch (a->page) {
    case ST_PAGE_WELCOME: paint_welcome(a, c); break;
    case ST_PAGE_LICENCE: paint_licence(a, c); break;
    case ST_PAGE_HARDWARE: paint_hardware(a, c); break;
    case ST_PAGE_DISK: paint_disk(a, c); break;
    case ST_PAGE_COMPONENTS: paint_components(a, c); break;
    case ST_PAGE_USER: paint_user(a, c); break;
    case ST_PAGE_ACCOUNT: paint_account(a, c); break;
    case ST_PAGE_NETWORK: paint_network(a, c); break;
    case ST_PAGE_SUMMARY: paint_summary(a, c); break;
    case ST_PAGE_COPY: paint_copy(a, c); break;
    case ST_PAGE_RESTART: paint_restart(a, c); break;
    case ST_PAGE_STOP: case ST_PAGE_FAILED: case ST_PAGE_STATUS: paint_stop(a, c); break;
    case ST_PAGE_RESCUE: paint_rescue(a, c); break;
    case ST_PAGE_TEXT: heading(c, a->r[0], a->text_title); break;
    case ST_PAGE_REPAIR: paint_repair(a, c); break;
    case ST_PAGE_RECOVERY: paint_recovery(a, c); break;   /* fx-bc-st2 */
    case ST_PAGES: break;
    }
}

void st_render(struct st_app *a)
{
    struct du_ui *u = a->ui;
    struct du_canvas *c = &u->canvas;
    struct du_rect caret=du_active_text_caret(u);
    if(u->dirty==3 && u->update_count==1 && !memcmp(&u->invalid,&caret,sizeof(caret))) {
        c->clip=caret;
        if(u->dialog.kind)du_draw_dialog(u);
        else if(u->focus>=0 && (unsigned)u->focus<u->count) {
            struct du_widget *w=&u->widgets[u->focus];
            if(w->kind==DU_CANVAS)canvas_paint(a,c,w,u->focused_window);
            else du_draw_widget(u,w,u->focused_window);
        }
        c->clip=(struct du_rect){0,0,c->width,c->height};u->dirty=0;u->update_count=0;return;
    }
    c->clip = (struct du_rect){0, 0, c->width, c->height};
    du_fit_labels(u);       /* fx-l10nfit: Setup draws its controls itself; buttons still take the room of their labels */
    st_page_paint(a);
    for (unsigned i = 0; i < u->count; i++) {
        struct du_widget *w = &u->widgets[i];
        if (w->hidden) continue;
        int focused = u->focus == (int)i && !u->dialog.kind;
        c->clip = du_intersection((struct du_rect){0, 0, c->width, c->height}, w->box);
        if (w->kind == DU_CANVAS) {
            c->clip = (struct du_rect){0, 0, c->width, c->height};
            canvas_paint(a, c, w, focused);
        } else du_draw_widget(u, w, focused);
    }
    c->clip = (struct du_rect){0, 0, c->width, c->height};
    if (a->popup) paint_popup(a, c);
    du_draw_dialog(u);
    c->clip = (struct du_rect){0, 0, c->width, c->height};
    u->dirty = 0;
}

/* ---- page events: canvases, check boxes, radios, edits ---- */
static void combo_set(struct st_app *a, int id, int index)
{
    unsigned count = id == ST_ID_KBD ? st_keyboard_count : st_zone_count;
    if (index < 0) index = 0;
    if (index >= (int)count) index = (int)count - 1;
    if (id == ST_ID_KBD) {
        a->kbd = index;
        /* A keyboard change must not undo Language=it's Rome default. */
        if (!a->tz_chosen) {
            int zone = st_zone_find(tz_default_zone(a->answers.language, st_keyboards[index].id));
            if (zone >= 0 && zone != a->tz) { a->tz = zone; clock_refresh(a); }
        }
    }
    else { a->tz = index; a->tz_chosen = 1; clock_refresh(a); }
    a->ui->dirty = 1;
}
static int combo_value(struct st_app *a, int id) { return id == ST_ID_KBD ? a->kbd : a->tz; }
static void popup_open(struct st_app *a, int id)
{
    a->popup = id; a->popup_sel = combo_value(a, id);
    unsigned count = id == ST_ID_KBD ? st_keyboard_count : st_zone_count;
    a->popup_top = a->popup_sel - POPUP_ROWS / 2;
    if (a->popup_top > (int)count - POPUP_ROWS) a->popup_top = (int)count - POPUP_ROWS;
    if (a->popup_top < 0) a->popup_top = 0;
    a->ui->dirty = 1;
}

/* Keys while a drop-down list is open; 1 when consumed. */
int st_popup_key(struct st_app *a, unsigned code)
{
    unsigned count = a->popup == ST_ID_KBD ? st_keyboard_count : st_zone_count;
    int sel = a->popup_sel;
    switch (code) {
    case DU_KEY_UP: sel--; break;
    case DU_KEY_DOWN: sel++; break;
    case DU_KEY_PGUP: sel -= POPUP_ROWS; break;
    case DU_KEY_PGDN: sel += POPUP_ROWS; break;
    case DU_KEY_HOME: sel = 0; break;
    case DU_KEY_END: sel = (int)count - 1; break;
    case DU_KEY_ENTER: case DU_KEY_SPACE: case DU_KEY_TAB: case DU_KEY_F4:
        combo_set(a, a->popup, a->popup_sel); a->popup = 0; a->ui->dirty = 1;
        return code != DU_KEY_TAB;
    case DU_KEY_ESC: a->popup = 0; a->ui->dirty = 1; return 1;
    default: return 1;
    }
    if (sel < 0) sel = 0;
    if (sel >= (int)count) sel = (int)count - 1;
    a->popup_sel = sel;
    if (sel < a->popup_top) a->popup_top = sel;
    if (sel >= a->popup_top + POPUP_ROWS) a->popup_top = sel - POPUP_ROWS + 1;
    a->ui->dirty = 1;
    return 1;
}

/* Pointer while a drop-down list is open: a row selects, outside closes. */
int st_popup_click(struct st_app *a, int x, int y)
{
    unsigned count; struct du_rect r = popup_box(a, &count);
    if (du_contains(r, x, y)) {
        int row = (y - r.y - 2) / 16, item = a->popup_top + row;
        if (row >= 0 && item < (int)count) combo_set(a, a->popup, item);
    }
    a->popup = 0; a->ui->dirty = 1;
    return 1;
}

static int canvas_key(struct st_app *a, int id, unsigned code)
{
    switch (id) {
    case ST_ID_VIEW:
        if (code == DU_KEY_ENTER && a->page == ST_PAGE_LICENCE && a->view.selected >= 0) {
            unsigned index = 0;
            for (int i = 0; i < a->view.selected; i++) index += a->view.lines[i].entry;
            st_licence_open(a, index);
            return 1;
        }
        if (st_view_key(&a->view, code)) { a->ui->dirty = 1; return 1; }
        return 0;
    case ST_ID_LINK_SAVE: case ST_ID_DEFAULTS: case ST_ID_REPAIR: case ST_ID_RECOVERY:
        if (code == DU_KEY_ENTER || code == DU_KEY_SPACE) { st_action(a, id); return 1; }
        return 0;
    case ST_ID_KBD: case ST_ID_TZ: {
        unsigned count = id == ST_ID_KBD ? st_keyboard_count : st_zone_count;
        int v = combo_value(a, id);
        if ((code == DU_KEY_DOWN && (a->ui->modifiers & DU_ALT)) || code == DU_KEY_F4 || code == DU_KEY_SPACE) { popup_open(a, id); return 1; }
        if (code == DU_KEY_UP) v--; else if (code == DU_KEY_DOWN) v++;
        else if (code == DU_KEY_PGUP) v -= POPUP_ROWS; else if (code == DU_KEY_PGDN) v += POPUP_ROWS;
        else if (code == DU_KEY_HOME) v = 0; else if (code == DU_KEY_END) v = (int)count - 1;
        else return 0;
        combo_set(a, id, v);
        return 1;
    }
    }
    return 0;
}

static void components_changed(struct st_app *a)
{
    uint32_t selected=SETUP_COMP_SYSTEM;
    for(unsigned i=1;i<SETUP_COMP_COUNT;i++){
        struct du_widget *w=du_get(a->ui,ST_ID_COMP+(int)i);
        if(w && w->value)selected|=st_components[i].bit;
    }
    selected=st_components_select(a,selected);
    for(unsigned i=1;i<SETUP_COMP_COUNT;i++){
        struct du_widget *w=du_get(a->ui,ST_ID_COMP+(int)i);
        if(w){w->disabled=!!(st_components[i].requires & ~selected);w->value=!!(selected&st_components[i].bit);}
    }
    a->ui->dirty = 1;
}

/* sec-user-02: typing into a masked field. fx-accounts2: any printable
 * character as UTF-8, up to 127 characters (account_rules.h); the text never
 * reaches a widget, the log or the clipboard. Enter is left to the page's
 * default button. */
static int secret_key(struct st_app *a, int id, unsigned code, unsigned ch)
{
    unsigned field = (unsigned)(id - ST_ID_SECRET);
    if (field >= ST_SECRET_FIELDS) return 0;
    char *s = a->acct.secret[field];
    size_t n = secret_len(s);
    if (code == DU_KEY_BACKSPACE) { size_t k = acct_rule_last(s, n); while (k--) s[--n] = 0; a->ui->dirty = 1; return 1; }
    if (code == DU_KEY_ENTER || code == DU_KEY_TAB || code == DU_KEY_ESC) return 0;
    char utf8[4]; unsigned len = acct_rule_encode(ch, utf8);
    if (len) {
        size_t chars=0; (void)acct_rule_text(s,ST_SECRET_BYTES,NULL,&chars);
        if (n + len < ST_SECRET_BYTES && chars<ACCT_RULE_PASSWORD_MAX) { memcpy(s + n, utf8, len); s[n + len] = 0; }
        a->ui->dirty = 1;
        return 1;
    }
    return 0;
}

int st_page_event(struct st_app *a, const struct du_event *e)
{
    switch (e->type) {
    case DU_EV_KEY:
        if (e->id >= ST_ID_SECRET && e->id < ST_ID_SECRET + ST_SECRET_FIELDS) return secret_key(a, e->id, e->key, e->ch);
        return canvas_key(a, e->id, e->key);
    case DU_EV_POINTER:
        if (e->id == ST_ID_VIEW) {
            int was = a->view.selected, hit = st_view_pointer(&a->view, e);
            if (hit >= 0 && hit == was && a->page == ST_PAGE_LICENCE) canvas_key(a, ST_ID_VIEW, DU_KEY_ENTER);
            a->ui->dirty = 1;
        } else if (e->index == DU_POINTER_UP) {
            if (e->id == ST_ID_LINK_SAVE || e->id == ST_ID_DEFAULTS || e->id == ST_ID_REPAIR || e->id == ST_ID_RECOVERY) st_action(a, e->id);
            else if (e->id == ST_ID_KBD || e->id == ST_ID_TZ) popup_open(a, e->id);
        }
        return 1;
    case DU_EV_CHANGE:
        if (e->id==ST_ID_UPLOAD) { a->upload_disabled=!e->index; return 1; }
        if (e->id==ST_ID_UPLOAD_DESCRIPTION) {
            snprintf(a->upload_description,sizeof(a->upload_description),"%s",text_of(a,ST_ID_UPLOAD_DESCRIPTION));
            return 1;
        }
        if (e->id == ST_ID_ACCEPT) {
            a->answers.accept_licences = (uint8_t)e->index;
            struct du_widget *next = du_get(a->ui, ST_ID_NEXT);
            if (next) next->disabled = !e->index;
            a->ui->dirty = 1;
            return 1;
        }
        if (e->id >= ST_ID_COMP && e->id < ST_ID_COMP + (int)SETUP_COMP_COUNT) { components_changed(a); return 1; }
        if (e->id == ST_ID_LANG_EN || e->id == ST_ID_LANG_IT) {
            /* fx-l10n: rebuild the page in the chosen language. */
            st_language_choose(a, e->id == ST_ID_LANG_IT ? "it" : "en");
            st_page_build(a);
            du_focus(a->ui, e->id);
            a->ui->dirty = 1;
            return 1;
        }
        if (e->id == ST_ID_DHCP || e->id == ST_ID_MANUAL) {
            a->net_manual = e->id == ST_ID_MANUAL;
            for (int i = 0; i < 4; i++) { struct du_widget *w = du_get(a->ui, ST_ID_IP + i); if (w) w->disabled = !a->net_manual; }
            a->ui->dirty = 1;
            return 1;
        }
        if (e->id == ST_ID_COMPUTER) {
            struct du_widget *w = du_get(a->ui, ST_ID_COMPUTER);
            if (w) for (char *p = w->text; *p; p++) if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 32);
            return 1;
        }
        if (e->id >= ST_ID_REPAIR_VOLUME && e->id < ST_ID_REPAIR_VOLUME + 4) {
            a->repair_choice = e->id - ST_ID_REPAIR_VOLUME; a->repair_state = 0;
            st_secret_wipe(a->acct.secret, sizeof(a->acct.secret));
            st_action(a, ST_ID_REPAIR); return 1;
        }
        if (e->id >= ST_ID_RECOVERY_SET && e->id < ST_ID_RECOVERY_SET + 4) {   /* fx-bc-st2 */
            a->recovery.set_choice = e->id - ST_ID_RECOVERY_SET; a->recovery.state = 0; st_page_build(a); return 1;
        }
        if (e->id >= ST_ID_RECOVERY_TARGET && e->id < ST_ID_RECOVERY_TARGET + 4) {
            a->recovery.target_choice = e->id - ST_ID_RECOVERY_TARGET; a->recovery.state = 0;
            st_action(a, ST_ID_RECOVERY); return 1;     /* checks that installation for an interrupted run */
        }
        if (e->id == ST_ID_CLOCK) { a->clock_edited = 1; return 1; }
        if (e->id == ST_ID_UTC) { a->clock_utc = e->index; clock_refresh(a); return 1; }
        return 0;
    default: return 0;
    }
}

/* Restore defaults on screen 6. */
void st_components_defaults(struct st_app *a)
{
    struct setup_answers d; setup_answers_defaults(&d);
    for (unsigned i = 1; i < SETUP_COMP_COUNT; i++) {
        struct du_widget *w = du_get(a->ui, ST_ID_COMP + (int)i);
        if (w) w->value = (d.components & st_components[i].bit) != 0;
    }
    components_changed(a);
}
