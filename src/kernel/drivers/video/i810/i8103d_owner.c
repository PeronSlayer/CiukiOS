/* Read-only boot gate until production memory/precision prerequisites close.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "driver.h"
#include "i8103d.h"
void i8103d_boot_diagnostic(struct i810_engine *engine)
{
    static bool reported;
    if (reported || !engine || !engine->native.ready) return;
    for (unsigned i=0;i<sizeof(g_boot.options) && g_boot.options[i];) {
        unsigned first=i;
        while (i<sizeof(g_boot.options) && g_boot.options[i] && g_boot.options[i]!=' ' &&
            g_boot.options[i]!='\t' && g_boot.options[i]!='\r' && g_boot.options[i]!='\n') i++;
        if (i-first==8 && !memcmp(g_boot.options+first,"3d=probe",8)) {
            reported=true;
            klog("[3d] probe result=blocked reason=owner_layout_precision_required hardware=0 generation=%u",
                engine->native.fb.generation);
            return;
        }
        if (i<sizeof(g_boot.options) && g_boot.options[i]) i++;
    }
}
