/* X server extension vocabulary; native profile has no X protocol clients.
 * Signatures follow xorg-server 1.7.7 include/extnsionst.h. SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_EXTNSIONST_H
#define CIUKI_XDDX_EXTNSIONST_H
#include "xddx_dix.h"
typedef struct _ExtensionEntry {
    int index;
    void (*CloseDown)(struct _ExtensionEntry *);
    char *name;
    int base, eventBase, eventLast, errorBase, errorLast;
    int num_aliases;
    char **aliases;
    pointer extPrivate;
} ExtensionEntry;
ExtensionEntry *AddExtension(char *, int, int, int (*)(ClientPtr), int (*)(ClientPtr),
                            void (*)(ExtensionEntry *), unsigned short (*)(ClientPtr));
ExtensionEntry *CheckExtension(const char *);
unsigned short StandardMinorOpcode(ClientPtr);
#endif
