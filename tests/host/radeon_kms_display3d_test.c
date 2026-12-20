/* Round 9: the production update CLI's AGP policy and settings preservation.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
/* update_main.c includes the machine trust store (trust_store.h: <dirent.h>)
 * after <ciuki/abi.h>; on the host C library the DT_* enumerators must be
 * declared before abi.h defines the same names as macros. */
#include <dirent.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
/* fx-hostfix: update_main.c includes the machine trust store (trust_store.h,
 * fx-updatedist round 3), which includes <dirent.h>. Under _GNU_SOURCE glibc
 * declares DT_* as enumerators, which <ciuki/abi.h>'s DT_* macros (same
 * values: 0, 2, 4, 8) would rename; the host header goes first. */
#include <dirent.h>
#include <ciuki/abi.h>
#include "sdk/private/machine_folders.h"

static const char *current;
static char written[128];
static unsigned writes;
static FILE *settings_open(const char *path, const char *mode)
{
    (void)path;
    assert(!strcmp(mode, "r"));
    return current ? fmemopen((void *)current, strlen(current), "r") : NULL;
}
static const char *settings_path(const char *path, char *out, size_t size)
{ (void)out; (void)size; return path; }
static int settings_set(unsigned setting, const char *text, size_t bytes)
{
    assert(setting == CIUKI_SYSTEM_SETTING_DISPLAY3D && bytes < sizeof(written));
    memcpy(written, text, bytes);
    written[bytes] = 0;
    writes++;
    return 0;
}
#define fopen settings_open
#define ciuki_settings_path settings_path
#define ciuki_system_setting_set settings_set
#define main unused_update_main
#include "apps/update/update_main.c"
#undef main
/* The update CLI's repair command (libciuki recovery.c) is not part of the
 * display3d setting under test: a call fails the test. */
int ciuki_update_cache(struct ciuki_update_cache *job)
{
    (void)job;
    assert(!"ciuki_update_cache is outside the display3d test");
    return -1;
}

int main(void)
{
    char *automatic[] = {"agp=auto"}, *off[] = {"agp=0"}, *on[] = {"agp=1"};
    char *overlap[] = {"present_overlap=1"}, *bad[] = {"agp=2"};
    assert(!display3d(0, NULL) && !strcmp(written, "agp=auto\npresent_overlap=0\n"));
    current = "agp=0\npresent_overlap=1\nshadow=1\n";
    assert(!display3d(1, automatic) && !strcmp(written, "agp=auto\npresent_overlap=1\nshadow=1\n"));
    assert(!display3d(1, on) && !strcmp(written, "agp=1\npresent_overlap=1\nshadow=1\n"));
    current = "agp=auto\npresent_overlap=0\nshadow=0\n";
    assert(!display3d(1, overlap) && !strcmp(written, "agp=auto\npresent_overlap=1\nshadow=0\n"));
    assert(!display3d(1, off) && !strcmp(written, "agp=0\npresent_overlap=0\nshadow=0\n"));
    unsigned before = writes;
    assert(display3d(1, bad) == 2 && writes == before);
    /* fx-i740 round 5: agp_rate=auto|1x (Intel's Force1XRate), written only
     * when not auto, kept when another key changes, invalid values refused. */
    char *force[] = {"agp_rate=1x"}, *rate_auto[] = {"agp_rate=auto"}, *rate_bad[] = {"agp_rate=2x"};
    current = "agp=auto\npresent_overlap=0\n";
    assert(!display3d(1, force) && !strcmp(written, "agp=auto\npresent_overlap=0\nagp_rate=1x\n"));
    current = "agp=1\npresent_overlap=0\nshadow=0\nagp_rate=1x\n";
    assert(!display3d(1, overlap) && !strcmp(written, "agp=1\npresent_overlap=1\nshadow=0\nagp_rate=1x\n"));
    assert(!display3d(1, rate_auto) && !strcmp(written, "agp=1\npresent_overlap=0\nshadow=0\n"));
    before = writes;
    assert(display3d(1, rate_bad) == 2 && writes == before);
    puts("round 9 display3d CLI: auto/on/off, default, preserve overlap/shadow/agp_rate, agp_rate=auto|1x, invalid value refused PASS");
    /* fx-hlshell round 2 (H6): panel=expand|center. A rewrite for another
     * key dropped panel=center (it rebuilt the file from the keys it knew);
     * now it is kept as read, written only when center, and settable. */
    char *center[] = {"panel=center"}, *expand[] = {"panel=expand"}, *panel_bad[] = {"panel=stretch"};
    current = "agp=1\npresent_overlap=0\npanel=center\n";
    assert(!display3d(1, overlap) && !strcmp(written, "agp=1\npresent_overlap=1\npanel=center\n"));
    assert(!display3d(1, automatic) && !strcmp(written, "agp=auto\npresent_overlap=0\npanel=center\n"));
    current = "agp=auto\npresent_overlap=0\n";
    assert(!display3d(1, center) && !strcmp(written, "agp=auto\npresent_overlap=0\npanel=center\n"));
    current = "agp=auto\npresent_overlap=0\nshadow=1\nagp_rate=1x\npanel=center\ncapture=120\n";
    assert(!display3d(1, force) && !strcmp(written, "agp=auto\npresent_overlap=0\nshadow=1\nagp_rate=1x\npanel=center\ncapture=120\n"));
    assert(!display3d(1, expand) && !strcmp(written, "agp=auto\npresent_overlap=0\nshadow=1\nagp_rate=1x\ncapture=120\n"));
    before = writes;
    assert(display3d(1, panel_bad) == 2 && writes == before);
    puts("fx-hlshell round 2 display3d CLI: panel=center kept when another key is rewritten, panel=expand|center set, invalid value refused PASS");
}
