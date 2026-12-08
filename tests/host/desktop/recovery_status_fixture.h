/* SPDX-License-Identifier: MIT
 * fx-followups9: the boot-status call of startup recovery (ciuki_recovery_status, sdk/libciuki/recovery.c)
 * for the host harnesses that compile apps/desktop/desktop.c (shell launch and footprint, gate, replay).
 * desktop.c declares <ciuki/recovery.h> only for i686 and, since fx-followups8 (9ea415ed5), reads the
 * start number from this call to stamp the display-default record (display_start_preferred). The model
 * keeps the kernel's contract: the number bumps once per start, never reuses, and a status the system
 * volume does not hold (flags without CIUKI_RECOVERY_VALID) or a kernel without the call reads as boot 0.
 * One start is one process of a harness: the counter begins at recovery_fixture.boots and a test moves it
 * (a new start) or breaks the call (recovery_fixture.error) before the function under test runs.
 * Include it once per harness, before desktop.c. */
#ifndef DESKTOP_RECOVERY_STATUS_FIXTURE_H
#define DESKTOP_RECOVERY_STATUS_FIXTURE_H
#include <ciuki/abi.h>
#include <errno.h>
#include <string.h>
int ciuki_recovery_status(struct ciuki_recovery_status *status);
struct recovery_status_fixture {
    uint32_t boots;   /* the boot number this start carries */
    uint32_t flags;   /* CIUKI_RECOVERY_* of the record (VALID unless the volume has none) */
    int error;        /* an errno the call fails with (ENOSYS: a kernel without it); 0: it answers */
    unsigned calls;
};
/* Weak: a harness with its own boot-status model keeps it. */
__attribute__((weak)) struct recovery_status_fixture recovery_fixture = {.boots = 1, .flags = CIUKI_RECOVERY_VALID};
__attribute__((weak)) int ciuki_recovery_status(struct ciuki_recovery_status *status)
{
    recovery_fixture.calls++;
    memset(status, 0, sizeof(*status));
    if (recovery_fixture.error) { errno = recovery_fixture.error; return -1; }
    status->version = CIUKI_RECOVERY_VERSION;
    status->size = sizeof(*status);
    status->flags = recovery_fixture.flags;
    status->boots = recovery_fixture.boots;
    return 0;
}
#endif
