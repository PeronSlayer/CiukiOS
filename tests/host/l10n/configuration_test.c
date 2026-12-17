/* fx-l10n: Setup's configuration writer stores the chosen UI language as the
 * machine default (desktop.cfg ui_language=) with the Italian formats, and an
 * English installation leaves the file as before. In-memory store.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/control/configuration.h"
#include "../../../apps/desktop/settings.h"
#include "../../../sdk/libciuki/intl_model.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct rt;
struct rt *reg_hardware(uint64_t previous);   /* libreg's live hardware tree: not used by an offline store */
struct rt *reg_hardware(uint64_t previous) { (void)previous; errno = ENODEV; return NULL; }

#define FILES 16
static struct { char path[96]; char *data; unsigned size; } files[FILES];
static unsigned used;

static int find(const char *path)
{ for (unsigned i = 0; i < used; i++) if (!strcmp(files[i].path, path)) return (int)i; return -1; }
static int rd(void *ctx, const char *path, void *out, unsigned cap, unsigned *n)
{
    (void)ctx; int i = find(path);
    if (i < 0) return -ENOENT;
    if (files[i].size > cap) return -E2BIG;
    memcpy(out, files[i].data, files[i].size); *n = files[i].size; return 0;
}
static int wr(void *ctx, const char *path, const void *data, unsigned n)
{
    (void)ctx; int i = find(path);
    if (i < 0) { assert(used < FILES); i = (int)used++; snprintf(files[i].path, sizeof(files[i].path), "%s", path); }
    free(files[i].data); files[i].data = malloc(n + 1u); memcpy(files[i].data, data, n); files[i].data[n] = 0; files[i].size = n;
    return 0;
}
static int mk(void *ctx, const char *path) { (void)ctx; (void)path; return 0; }
static int net(void *ctx, struct net_config_identity ids[2], bool *usable) { (void)ctx; memset(ids, 0, 2 * sizeof(*ids)); *usable=false; return 0; }
static int clk(void *ctx, int64_t s, int16_t o, bool l) { (void)ctx; (void)s; (void)o; (void)l; return 0; }
static int64_t now(void *ctx) { (void)ctx; return 1700000000; }
static const char *desktop_cfg(void) { int i = find("system/settings/desktop.cfg"); assert(i >= 0); return files[i].data; }
static void reset(void) { for (unsigned i = 0; i < used; i++) free(files[i].data); memset(files, 0, sizeof(files)); used = 0; }

int main(int argc, char **argv)
{
    struct cp_configuration_store s = {NULL, rd, wr, mk, net, clk, now};
    struct setup_answers a;
    memset(&a, 0, sizeof(a));                         /* the fields setup_answers_defaults sets for this writer */
    snprintf(a.keyboard, sizeof(a.keyboard), "us"); snprintf(a.language, sizeof(a.language), "en");
    a.network = SETUP_NET_DHCP; a.components = SETUP_COMP_SYSTEM;
    snprintf(a.user_name, sizeof(a.user_name), "Ciuki"); snprintf(a.computer_name, sizeof(a.computer_name), "CIUKI-PC");
    assert(!cp_configuration_write(&s, &a));
    char english[CFG_TEXT_MAX]; snprintf(english, sizeof(english), "%s", desktop_cfg());
    assert(!strstr(english, "ui_language=") && strstr(english, "regional_locale=en_US"));
    reset();
    /* fx-vmpolish: the installed image's own settings file (Italian region,
     * English interface) is there before Setup writes; the bytes are those of
     * config/desktop-defaults.cfg. */
    assert(argc == 2);
    char seeded[1024]; FILE *seed = fopen(argv[1], "rb"); assert(seed);
    size_t seeded_bytes = fread(seeded, 1, sizeof(seeded), seed); assert(seeded_bytes && seeded_bytes < sizeof(seeded) && !fclose(seed));
    assert(!wr(NULL, "system/settings/desktop.cfg", seeded, (unsigned)seeded_bytes));
    assert(strstr(desktop_cfg(), "regional_locale=it_IT"));
    assert(!cp_configuration_write(&s, &a));
    assert(strstr(desktop_cfg(), "regional_locale=en_US\n") && strstr(desktop_cfg(), "regional_decimal=.\n") &&
           strstr(desktop_cfg(), "regional_thousand=,\n") && !strstr(desktop_cfg(), "it_IT"));
    reset();
    assert(!wr(NULL, "system/settings/desktop.cfg", seeded, (unsigned)seeded_bytes));
    snprintf(a.language, sizeof(a.language), "it");
    snprintf(a.keyboard, sizeof(a.keyboard), "it");
    assert(!cp_configuration_write(&s, &a));
    const char *italian = desktop_cfg();
    assert(cim_cfg_language(italian, strlen(italian)) == 1);
    assert(strstr(italian, "regional_locale=it_IT") && strstr(italian, "keyboard=it"));
    assert(strstr(italian, "regional_decimal=,\n") && strstr(italian, "regional_thousand=.\n"));
    struct ciuki_settings *parsed = malloc(sizeof(*parsed));
    cfg_defaults(parsed); cfg_parse(parsed, italian, strlen(italian));
    assert(parsed->regional.italian && cim_cfg_language(parsed->extra, strlen(parsed->extra)) == 1);
    /* Reinstalling in English over an Italian machine removes the line. */
    snprintf(a.language, sizeof(a.language), "en");
    assert(!cp_configuration_write(&s, &a));
    assert(cim_cfg_language(desktop_cfg(), strlen(desktop_cfg())) == -1 && strstr(desktop_cfg(), "regional_decimal=.\n"));
    free(parsed); reset();
    puts("PASS fx-l10n Setup configuration: machine ui_language and its regional formats, over the image's seeded settings");
    return 0;
}
