/* fx-safedisc round 4: ntdll's shim set of the process for the ADVAPI32 SCM
 * test in registry_test.c (kept apart: ciuki/abi.h and the host libc headers
 * of that file do not mix). SPDX-License-Identifier: LGPL-2.1-or-later */
#include <ciuki/w32_diagnostics.h>
static struct ciuki_w32_compat shims;
const struct ciuki_w32_compat *w32_shim_current(void) { return &shims; }
/* secdrv@1 with the Windows XP version answer, or no shim. */
void registry_test_secdrv(int on)
{
    shims.mask = on ? W32_SHIM_BIT(W32_SH_SECDRV) | W32_SHIM_BIT(W32_SH_VERSION) : 0;
    shims.version = on ? 5 : 0;
}
