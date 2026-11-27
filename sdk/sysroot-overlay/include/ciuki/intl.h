/* fx-l10n: CiukiOS message catalogs for native C programs (gettext model).
 *
 * Source strings stay English in the code and are marked; the compiled
 * catalogs (GNU MO files) live in /System/Locale/<lang>/LC_MESSAGES/<domain>.mo.
 * Lookup uses the process UI language; a missing catalog or entry returns
 * the English source string. Contract and how-to: docs/design/localization.md.
 *
 * Usage: define the text domain of the source file, then include this
 * header (in-tree programs include their directory's "l10n.h"):
 *
 *     #define CIUKI_TEXT_DOMAIN "desktop"
 *     #include <ciuki/intl.h>
 *     label = _("&Programs");                       // translated now
 *     static const char *const t[] = {N_("Open")};  // marked, translated at use: _(t[i])
 *     C_("menu:start", "&Help");                     // context (ambiguous word or accelerator group)
 *     P_("%u file", "%u files", n);                  // plural, Italian nplurals=2, plural=(n != 1)
 *
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_INTL_H
#define CIUKI_INTL_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

#define CIUKI_LOCALE_DIR "/System/Locale"          /* <dir>/<code>/LC_MESSAGES/<domain>.mo */
#define CIUKI_UI_LANGUAGE_KEY "ui_language"        /* desktop.cfg line: ui_language=it|en */
#define CIUKI_MACHINE_SETTINGS "/system/settings/desktop.cfg"
enum { CIUKI_LANG_EN = 0, CIUKI_LANG_IT = 1, CIUKI_LANG_COUNT };

/* Lookups. Never NULL; the result is the translation or the source string
 * (for plurals: msgid when n == 1, plural otherwise). Translations live for
 * the life of the process. Thread-safe. */
#if defined(__GNUC__) || defined(__clang__)
#define CIUKI_INTL_FORMAT_ARG(n) __attribute__((format_arg(n)))
#else
#define CIUKI_INTL_FORMAT_ARG(n)
#endif
/* format_arg: the compiler checks a printf call's arguments against the
 * English msgid; scripts/l10n.py check keeps the translations equal. */
const char *ciuki_dgettext(const char *domain, const char *msgid) CIUKI_INTL_FORMAT_ARG(2);
const char *ciuki_dpgettext(const char *domain, const char *context, const char *msgid) CIUKI_INTL_FORMAT_ARG(3);
const char *ciuki_dngettext(const char *domain, const char *msgid, const char *plural, unsigned long n)
    CIUKI_INTL_FORMAT_ARG(2) CIUKI_INTL_FORMAT_ARG(3);
const char *ciuki_dnpgettext(const char *domain, const char *context, const char *msgid,
                             const char *plural, unsigned long n) CIUKI_INTL_FORMAT_ARG(3) CIUKI_INTL_FORMAT_ARG(4);

/* The UI language of this process. Resolved once, on first use:
 * ciuki_intl_set_language(), else LC_ALL, else LC_MESSAGES ("C"/"POSIX" =
 * English), else ui_language= in the session's desktop.cfg
 * (CIUKI_PROFILE_SETTINGS, then CIUKI_SETTINGS), else in the machine
 * default /system/settings/desktop.cfg, else English. LANG selects the
 * regional formats only (G24), never the UI language. */
int ciuki_intl_language(void);                 /* CIUKI_LANG_* */
const char *ciuki_intl_language_code(void);    /* "en", "it" */
const char *ciuki_intl_posix_name(void);       /* "en_US", "it_IT": the LC_MESSAGES value for children */
unsigned ciuki_intl_lcid(void);                /* Windows LANGID/LCID: 0x0409, 0x0410 */
/* "it", "it_IT", "it_IT.UTF-8", "it-IT", "en", "en_US", "C", "POSIX";
 * NULL resolves again from the environment and settings. 0 or -1. */
int ciuki_intl_set_language(const char *code);
/* Catalog folder; NULL restores CIUKI_LOCALE_DIR (or $CIUKI_LOCALE_DIR).
 * Loaded catalogs are dropped. For tests and tools. */
void ciuki_intl_set_directory(const char *directory);
/* The language's code (CIUKI_LANG_*) of a "code" string, or -1. */
int ciuki_intl_parse_language(const char *code);

/* DOS VMs (the CiukiDOS switch): COUNTRY and OEM code page of the UI
 * language: Italian 39 / 850, English 1 / 437. */
void ciuki_intl_dos_country(unsigned *country, unsigned *code_page);

/* Accelerators: "&File" -> "File" with *mark = 1 (1-based byte index of
 * the underlined character, 0 = none); "&&" is a literal '&'. Returns the
 * stripped length (out is always terminated when size > 0). */
size_t ciuki_intl_accel(const char *label, char *out, size_t size, unsigned *mark);

/* strerror() for text shown to the user: Italian when the UI language is Italian and the domain's
 * catalog is loaded (the table of sdk/libciuki/intl_strerror.h), otherwise the C library's English
 * message. Never NULL. ciuki_strerror(n) uses the file's CIUKI_TEXT_DOMAIN. */
const char *ciuki_dstrerror(const char *domain, int number);
#define ciuki_strerror(number) ciuki_dstrerror(CIUKI_TEXT_DOMAIN, (number))

/* Marking macros. CIUKI_TEXT_DOMAIN must be defined by the source file
 * (or its l10n.h) before _(), C_() or P_() expand; scripts/l10n.py checks
 * that it matches config/l10n.json. */
#define _(msgid) ciuki_dgettext(CIUKI_TEXT_DOMAIN, (msgid))
#define N_(msgid) msgid
#define C_(context, msgid) ciuki_dpgettext(CIUKI_TEXT_DOMAIN, (context), (msgid))
#define NC_(context, msgid) msgid
#define P_(msgid, plural, n) ciuki_dngettext(CIUKI_TEXT_DOMAIN, (msgid), (plural), (unsigned long)(n))
#define PC_(context, msgid, plural, n) ciuki_dnpgettext(CIUKI_TEXT_DOMAIN, (context), (msgid), (plural), (unsigned long)(n))
/* A string of another domain (a shared table translated by its owner). */
#define D_(domain, msgid) ciuki_dgettext((domain), (msgid))

#ifdef __cplusplus
}
#endif
#endif
