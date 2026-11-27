/* SPDX-License-Identifier: MIT
 * fx-syscolor: prints "tag=hex;..." appearance records for the Win32 scheme
 * frames (tests/host/win32/dialogs/schemes.inc), each made by the desktop's
 * own mapping (settings.c cfg_win32_appearance): the two skins as a fresh
 * profile has them, High Contrast Black chosen as the scheme (the dark one:
 * no other CiukiOS scheme has dark faces), and accessibility High Contrast
 * White over Ciuki Blue (with USER's contrast step applied). */
#include <assert.h>
#include <stdio.h>
#include "settings.h"
#include "theme.h"
/* fx-xprocwin round 4: "tag=hex:N", N the record's DESK_INPUT_SKIN_CAPTION flag (cfg_win32_appearance's
 * DESK_WIN32_SKIN_CAPTION), which the desktop sends with the record. */
static void dump(const char *tag, const struct ciuki_settings *s, int contrast, int last)
{
    struct appearance a; char hex[AP_HEX_BYTES+1];
    int skin=cfg_win32_appearance(s,&a,contrast); assert(ap_valid(&a)); ap_encode(&a,hex);
    printf("%s=%s:%d%s",tag,hex,skin==DESK_WIN32_SKIN_CAPTION,last ? "\n" : ";");
}
int main(void)
{
    static struct ciuki_settings s;
    cfg_defaults(&s); assert(!cfg_skin_use(&s,"Ciuki Blue")); dump("ciuki-blue",&s,0,0);   /* l10n-ignore: identity */
    cfg_defaults(&s); assert(!cfg_skin_use(&s,"Platinum")); dump("platinum",&s,0,0);       /* l10n-ignore: identity */
    cfg_defaults(&s); assert(!cfg_scheme_use(&s,"High Contrast Black")); dump("hc-black",&s,0,0);   /* l10n-ignore: identity */
    cfg_defaults(&s); assert(!cfg_skin_use(&s,"Ciuki Blue"));   /* l10n-ignore: identity */
    s.access.contrast|=ACC_ON; snprintf(s.access.scheme,sizeof(s.access.scheme),"%s","High Contrast White");   /* l10n-ignore: identity */
    dump("hc-white",&s,1,1);
    return 0;
}
