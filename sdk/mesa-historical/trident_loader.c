/* SPDX-License-Identifier: MIT
 * Preserve the complete original unit exactly once. The private loader uses
 * the same driver API as the original exported DRI screen bootstrap. */
#include "trident_context.h"
/* The implementation exists upstream but its prototype was omitted. */
extern void tridentFreeVB(GLcontext *);
#include "trident_context.c"

const struct __DriverAPIRec *gpuhist_trident_api(void)
{
    return &tridentAPI;
}
