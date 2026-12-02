/* SPDX-License-Identifier: MIT
 * Isolated toolkit fixtures have no client service or presentation lease.
 * Lease transitions belong to the fixtures that link desktop/client.c.
 */
#ifndef CIUKI_HOST_PRESENT_STUB_H
#define CIUKI_HOST_PRESENT_STUB_H
#include "../../../apps/desktop/desktop.h"
#include <assert.h>

void desk_v3_present_update(struct desktop *d)
{
    assert(!d->v3_lease_state);
}
#endif
