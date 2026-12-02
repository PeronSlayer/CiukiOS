/* PIF execution and the properties-only authored witness are separate.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_PIF_LAUNCH_H
#define CIUKI_DOSBOX_PIF_LAUNCH_H
static inline int dosbox_pif_requires_waited(int shell,int pif,int ask,int areatest,int properties)
{
    return shell || ask || (pif && !(areatest && properties));
}
#endif
