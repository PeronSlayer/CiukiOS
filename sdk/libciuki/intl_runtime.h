/* fx-l10n: the message-catalog runtime (docs/design/localization.md).
 *
 * Header-only on purpose: every definition is a weak external symbol, so a
 * program that includes it from several translation units links one copy
 * (the SDK links with --gc-sections, which drops the duplicates) and the
 * host test builds need no extra source file. libciuki.a carries the same
 * definitions (intl.c) for SDK programs that include only <ciuki/intl.h>.
 * In-tree programs include their directory's l10n.h, which defines
 * CIUKI_TEXT_DOMAIN and includes this file.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_INTL_RUNTIME_H
#define CIUKI_INTL_RUNTIME_H
#include "../sysroot-overlay/include/ciuki/intl.h"
#include "intl_model.h"
#include "intl_strerror.h"
#include "../private/machine_folders.h" /* fx-folderids */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CIUKI_INTL_WEAK __attribute__((weak))
#define CIUKI_INTL_CATALOGS 24u
#define CIUKI_INTL_SETTINGS_MAX 65536u

struct ciuki_intl_catalog {
    char domain[32];
    int language;
    int failed;                 /* missing or invalid: English for this domain */
    uint32_t count;
    uint8_t *data;
};
struct ciuki_intl_state {
    volatile char lock;
    int resolved, language;
    char directory[160];
    unsigned used;
    struct ciuki_intl_catalog catalogs[CIUKI_INTL_CATALOGS];
};
extern struct ciuki_intl_state ciuki_intl_state_;
CIUKI_INTL_WEAK struct ciuki_intl_state ciuki_intl_state_;

static inline void ciuki_intl_lock_(void)
{ while (__atomic_test_and_set(&ciuki_intl_state_.lock, __ATOMIC_ACQUIRE)) {} }
static inline void ciuki_intl_unlock_(void)
{ __atomic_clear(&ciuki_intl_state_.lock, __ATOMIC_RELEASE); }

/* Bounded whole-file read; NULL when absent, unreadable or larger than max. */
static inline uint8_t *ciuki_intl_read_(const char *path, size_t max, size_t *size)
{
    FILE *f = path && *path ? fopen(path, "rb") : NULL;
    if (!f) return NULL;
    uint8_t *data = NULL; size_t used = 0, capacity = 0; int ok = 1;
    for (;;) {
        if (used == capacity) {
            size_t next = capacity ? capacity * 2 : 4096;
            if (next > max + 1) next = max + 1;
            if (next <= capacity) { ok = 0; break; }
            uint8_t *grown = realloc(data, next);
            if (!grown) { ok = 0; break; }
            data = grown; capacity = next;
        }
        size_t got = fread(data + used, 1, capacity - used, f);
        used += got;
        if (used > max) { ok = 0; break; }
        if (!got) { if (ferror(f)) ok = 0; break; }
    }
    fclose(f);
    if (!ok) { free(data); return NULL; }
    *size = used;
    return data;
}

static inline int ciuki_intl_settings_language_(const char *path)
{
    size_t n = 0;
    uint8_t *text = ciuki_intl_read_(path, CIUKI_INTL_SETTINGS_MAX, &n);
    if (!text) return -1;
    int id = cim_cfg_language((const char *)text, n);
    free(text);
    return id;
}

static inline int ciuki_intl_resolve_(void)
{
    static const char *const variables[] = {"LC_ALL", "LC_MESSAGES"};
    for (unsigned i = 0; i < 2; i++) {
        const char *v = getenv(variables[i]);
        /* The kernel gives every session LC_ALL=C, the C locale of the
         * POSIX formatting functions (spawn.c credential_environment). It
         * is not a UI language choice: the user's and the machine's
         * desktop.cfg ui_language decide, as Windows' UI language is apart
         * from the C runtime locale (owner trial 2026-11-13: an Italian
         * image showed English everywhere). */
        if (v && (!strcmp(v, "C") || !strncmp(v, "C.", 2) || !strcmp(v, "POSIX"))) continue;
        int id = v && *v ? cim_language(v) : -1;
        if (id >= 0) return id;
    }
    static const char *const files[] = {"CIUKI_PROFILE_SETTINGS", "CIUKI_SETTINGS"};
    for (unsigned i = 0; i < 2; i++) {
        int id = ciuki_intl_settings_language_(getenv(files[i]));
        if (id >= 0) return id;
    }
    char spelled[96]; /* fx-folderids: the machine desktop.cfg in this session's SETTINGS folder */
    int id = ciuki_intl_settings_language_(ciuki_settings_path(CIUKI_MACHINE_SETTINGS, spelled, sizeof(spelled)));
    return id >= 0 ? id : CIUKI_LANG_EN;
}

static inline void ciuki_intl_drop_(void)
{
    for (unsigned i = 0; i < ciuki_intl_state_.used; i++) free(ciuki_intl_state_.catalogs[i].data);
    memset(ciuki_intl_state_.catalogs, 0, sizeof(ciuki_intl_state_.catalogs));
    ciuki_intl_state_.used = 0;
}

static inline int ciuki_intl_language_locked_(void)
{
    if (!ciuki_intl_state_.resolved) {
        ciuki_intl_state_.language = ciuki_intl_resolve_();
        ciuki_intl_state_.resolved = 1;
    }
    return ciuki_intl_state_.language;
}

/* The loaded catalog of the current language and domain, or NULL (English). */
static inline const struct ciuki_intl_catalog *ciuki_intl_catalog_locked_(const char *domain)
{
    int language = ciuki_intl_language_locked_();
    if (language == CIUKI_LANG_EN || !domain || !*domain || strlen(domain) >= sizeof(ciuki_intl_state_.catalogs[0].domain) ||
        strchr(domain, '/') || strchr(domain, '.'))
        return NULL;
    for (unsigned i = 0; i < ciuki_intl_state_.used; i++) {
        struct ciuki_intl_catalog *c = &ciuki_intl_state_.catalogs[i];
        if (c->language == language && !strcmp(c->domain, domain)) return c->failed ? NULL : c;
    }
    if (ciuki_intl_state_.used == CIUKI_INTL_CATALOGS) return NULL;
    struct ciuki_intl_catalog *c = &ciuki_intl_state_.catalogs[ciuki_intl_state_.used++];
    snprintf(c->domain, sizeof(c->domain), "%s", domain);
    c->language = language; c->failed = 1;
    const char *directory = ciuki_intl_state_.directory[0] ? ciuki_intl_state_.directory : getenv("CIUKI_LOCALE_DIR");
    if (!directory || !*directory) directory = CIUKI_LOCALE_DIR;
    static const char *const codes[CIUKI_LANG_COUNT] = {"en", "it"};
    char path[256];
    int n = snprintf(path, sizeof(path), "%s/%s/LC_MESSAGES/%s.mo", directory, codes[language], domain);
    if (n <= 0 || (size_t)n >= sizeof(path)) return NULL;
    size_t size = 0;
    uint8_t *data = ciuki_intl_read_(path, CIM_MAX_BYTES, &size);
    long count = data ? cim_check(data, size) : -1;
    if (count < 0) { free(data); return NULL; }
    c->data = data; c->count = (uint32_t)count; c->failed = 0;
    return c;
}

static inline const char *ciuki_intl_lookup_(const char *domain, const char *context, const char *msgid,
                                             const char *plural, unsigned long n)
{
    const char *fallback = plural && cim_plural(n) ? plural : msgid;
    if (!msgid) return "";
    if (!*msgid) return fallback;          /* "" is the catalog header */
    ciuki_intl_lock_();
    const struct ciuki_intl_catalog *c = ciuki_intl_catalog_locked_(domain);
    const char *found = NULL; uint32_t length = 0;
    if (c) found = cim_find(c->data, c->count, context, msgid, &length);
    ciuki_intl_unlock_();
    if (!found) return fallback;
    if (plural) { const char *form = cim_form(found, length, cim_plural(n)); return form ? form : fallback; }
    return found;
}

CIUKI_INTL_WEAK const char *ciuki_dgettext(const char *domain, const char *msgid)
{ return ciuki_intl_lookup_(domain, NULL, msgid, NULL, 1); }
CIUKI_INTL_WEAK const char *ciuki_dpgettext(const char *domain, const char *context, const char *msgid)
{ return ciuki_intl_lookup_(domain, context, msgid, NULL, 1); }
CIUKI_INTL_WEAK const char *ciuki_dngettext(const char *domain, const char *msgid, const char *plural, unsigned long n)
{ return ciuki_intl_lookup_(domain, NULL, msgid, plural ? plural : msgid, n); }
CIUKI_INTL_WEAK const char *ciuki_dnpgettext(const char *domain, const char *context, const char *msgid,
                                             const char *plural, unsigned long n)
{ return ciuki_intl_lookup_(domain, context, msgid, plural ? plural : msgid, n); }

CIUKI_INTL_WEAK int ciuki_intl_language(void)
{ ciuki_intl_lock_(); int id = ciuki_intl_language_locked_(); ciuki_intl_unlock_(); return id; }
CIUKI_INTL_WEAK const char *ciuki_intl_language_code(void)
{ return ciuki_intl_language() == CIUKI_LANG_IT ? "it" : "en"; }
CIUKI_INTL_WEAK const char *ciuki_intl_posix_name(void)
{ return ciuki_intl_language() == CIUKI_LANG_IT ? "it_IT" : "en_US"; }
CIUKI_INTL_WEAK unsigned ciuki_intl_lcid(void)
{ return ciuki_intl_language() == CIUKI_LANG_IT ? 0x0410u : 0x0409u; }
CIUKI_INTL_WEAK int ciuki_intl_parse_language(const char *code) { return cim_language(code); }
CIUKI_INTL_WEAK int ciuki_intl_set_language(const char *code)
{
    int id = code ? cim_language(code) : -1;
    if (code && id < 0) return -1;
    ciuki_intl_lock_();
    ciuki_intl_drop_();
    ciuki_intl_state_.resolved = code != NULL;
    ciuki_intl_state_.language = id < 0 ? CIUKI_LANG_EN : id;
    ciuki_intl_unlock_();
    return 0;
}
CIUKI_INTL_WEAK void ciuki_intl_set_directory(const char *directory)
{
    ciuki_intl_lock_();
    ciuki_intl_drop_();
    snprintf(ciuki_intl_state_.directory, sizeof(ciuki_intl_state_.directory), "%s", directory ? directory : "");
    ciuki_intl_unlock_();
}
CIUKI_INTL_WEAK void ciuki_intl_dos_country(unsigned *country, unsigned *code_page)
{
    int italian = ciuki_intl_language() == CIUKI_LANG_IT;
    if (country) *country = italian ? 39u : 1u;
    if (code_page) *code_page = italian ? 850u : 437u;
}
/* strerror() for user-visible texts: the Italian table when the UI language is Italian and the
 * caller's catalog is loaded (a missing catalog means English, like every other text), else the C
 * library's message. Never NULL; valid until the next call (like strerror). */
CIUKI_INTL_WEAK const char *ciuki_dstrerror(const char *domain, int number)
{
    ciuki_intl_lock_();
    int italian = ciuki_intl_catalog_locked_(domain) != NULL;
    ciuki_intl_unlock_();
    if (italian) {
        const char *text = cim_errno_text_it(number);
        if (text) return text;
    }
    const char *english = cim_errno_text_en(number);
    return english ? english : strerror(number);
}
CIUKI_INTL_WEAK size_t ciuki_intl_accel(const char *label, char *out, size_t size, unsigned *mark)
{ return cim_accel(label, out, size, mark); }
#endif
