/* fx-l10n: host test of the message-catalog runtime (sdk/libciuki/intl_runtime.h).
 * argv[1] is a locale folder holding it/LC_MESSAGES/{test,bad,unsorted}.mo
 * built by test_l10n.py; argv[2] a desktop.cfg with ui_language=it.
 * SPDX-License-Identifier: MIT */
#define CIUKI_TEXT_DOMAIN "test"
#include "../../../sdk/libciuki/intl_runtime.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EQ(a, b) do { const char *x_ = (a), *y_ = (b); if (strcmp(x_, y_)) { \
    fprintf(stderr, "%s:%d: '%s' != '%s'\n", __FILE__, __LINE__, x_, y_); exit(1); } } while (0)

static void *worker(void *arg)
{
    (void)arg;
    for (int i = 0; i < 2000; i++) EQ(_("&Open"), "&Apri");
    return NULL;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    unsetenv("LC_ALL"); unsetenv("LC_MESSAGES"); unsetenv("CIUKI_PROFILE_SETTINGS"); unsetenv("CIUKI_SETTINGS");
    setenv("LANG", "it_IT", 1);                       /* LANG is the formats locale only */
    ciuki_intl_set_directory(argv[1]);
    /* Default: English (no machine settings file on the host), msgid returned. */
    EQ(_("&Open"), "&Open");
    assert(ciuki_intl_language() == CIUKI_LANG_EN && ciuki_intl_lcid() == 0x0409u);
    EQ(ciuki_intl_posix_name(), "en_US");
    /* LC_MESSAGES selects Italian; LC_ALL wins over it. */
    setenv("LC_MESSAGES", "it_IT.UTF-8", 1); ciuki_intl_set_language(NULL);
    EQ(_("&Open"), "&Apri");
    assert(ciuki_intl_lcid() == 0x0410u);
    EQ(ciuki_intl_language_code(), "it"); EQ(ciuki_intl_posix_name(), "it_IT");
    /* An explicit LC_ALL language wins; the kernel's session LC_ALL=C is the
     * POSIX formatting locale, not a UI language choice (57ed2c6df). */
    setenv("LC_ALL", "en_US", 1); ciuki_intl_set_language(NULL);
    EQ(_("&Open"), "&Open");
    setenv("LC_ALL", "C", 1); ciuki_intl_set_language(NULL);
    EQ(_("&Open"), "&Apri");
    unsetenv("LC_ALL"); unsetenv("LC_MESSAGES");
    /* The session's desktop.cfg (CIUKI_SETTINGS) when no variable is set. */
    setenv("CIUKI_SETTINGS", argv[2], 1); ciuki_intl_set_language(NULL);
    assert(ciuki_intl_language() == CIUKI_LANG_IT);
    unsetenv("CIUKI_SETTINGS");
    /* Explicit language. */
    assert(ciuki_intl_set_language("xx_YY") == -1);
    assert(!ciuki_intl_set_language("it"));
    EQ(_("&Open"), "&Apri");
    EQ(C_("menu:file", "Close"), "Chiudi");
    EQ(C_("toolbar", "Close"), "Chiudi barra");
    EQ(_("Close"), "Close");                          /* no context-less entry: English */
    EQ(_("Not translated"), "Not translated");
    EQ(_("Utilità"), "Utilità");                     /* UTF-8 msgid */
    EQ(_("Accented"), "àèéìòù ÀÈÉÌÒÙ € «»");
    char text[64];
    snprintf(text, sizeof(text), P_("%u file", "%u files", 1), 1u); EQ(text, "1 file");
    snprintf(text, sizeof(text), P_("%u file", "%u files", 0), 0u); EQ(text, "0 file");
    snprintf(text, sizeof(text), P_("%u file", "%u files", 3), 3u); EQ(text, "3 file");
    EQ(P_("%u folder", "%u folders", 1), "%u cartella");
    EQ(P_("%u folder", "%u folders", 2), "%u cartelle");
    EQ(PC_("status", "%u item", "%u items", 5), "%u elementi");
    EQ(P_("%u disk", "%u disks", 5), "%u disks");    /* missing: English plural rule */
    EQ(P_("%u disk", "%u disks", 1), "%u disk");
    EQ(ciuki_dgettext("missing-domain", "&Open"), "&Open");
    EQ(ciuki_dgettext("../test", "&Open"), "&Open");   /* never a path */
    EQ(ciuki_dgettext("bad", "&Open"), "&Open");       /* corrupt catalog: English */
    EQ(ciuki_dgettext("unsorted", "&Open"), "&Open");  /* unsorted catalog refused */
    EQ(_(""), "");
    unsigned country = 0, page = 0;
    ciuki_intl_dos_country(&country, &page); assert(country == 39 && page == 850);
    /* Concurrent lookups after a reload. */
    ciuki_intl_set_language("it");
    pthread_t t[4];
    for (int i = 0; i < 4; i++) assert(!pthread_create(&t[i], NULL, worker, NULL));
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    ciuki_intl_set_language("en");
    ciuki_intl_dos_country(&country, &page); assert(country == 1 && page == 437);
    EQ(C_("menu:file", "Close"), "Close");
    /* Accelerators. */
    char out[32]; unsigned mark = 9;
    assert(ciuki_intl_accel("&File", out, sizeof(out), &mark) == 4); EQ(out, "File"); assert(mark == 1);
    ciuki_intl_accel("Sh&ut Down...", out, sizeof(out), &mark); EQ(out, "Shut Down..."); assert(mark == 3);
    ciuki_intl_accel("Tas&kbar && Start", out, sizeof(out), &mark); EQ(out, "Taskbar & Start"); assert(mark == 4);
    ciuki_intl_accel("No key", out, sizeof(out), &mark); EQ(out, "No key"); assert(mark == 0);
    ciuki_intl_accel("&Proprietà", out, sizeof(out), &mark); EQ(out, "Proprietà"); assert(mark == 1);
    ciuki_intl_accel("Trailing&", out, sizeof(out), &mark); EQ(out, "Trailing"); assert(mark == 0);
    ciuki_intl_accel("Long &label", out, 5, &mark); EQ(out, "Long"); assert(mark == 0);
    /* Settings model. */
    assert(cim_cfg_language("theme=x\nui_language=it\n", 23) == CIUKI_LANG_IT);
    assert(cim_cfg_language("ui_language=it\nui_language=en\n", 30) == CIUKI_LANG_EN);
    assert(cim_cfg_language("ui_language=xx\n", 15) == -1);
    assert(cim_cfg_language("  ui_language=it_IT.UTF-8\r\n", 27) == CIUKI_LANG_IT);
    assert(cim_cfg_language("# ui_language=it\n", 17) == -1);
    char extra[64] = "a=1\nui_language=en\nb=2\n";
    assert(!cim_cfg_store(extra, sizeof(extra), "it")); EQ(extra, "a=1\nb=2\nui_language=it\n");
    assert(!cim_cfg_store(extra, sizeof(extra), NULL)); EQ(extra, "a=1\nb=2\n");
    char tiny[12] = "a=1\n";
    assert(cim_cfg_store(tiny, sizeof(tiny), "it") == -1);
    assert(cim_language("it-IT") == 1 && cim_language("en_GB") == 0 && cim_language("POSIX") == 0 &&
           cim_language("i") == -1 && cim_language("ita") == -1 && cim_language("") == -1);
    puts("PASS fx-l10n intl runtime: resolution order, contexts, plurals, fallbacks, corrupt catalogs, threads, accelerators, settings");
    return 0;
}
