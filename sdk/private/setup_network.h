/* SPDX-License-Identifier: MIT -- private Setup/configuration policy. */
#ifndef ST_NETWORK_H
#define ST_NETWORK_H
#include <stddef.h>
#include <ciuki/abi.h>
/* A retained failed/quarantined identity is not a usable adapter. Cable
 * state does not affect whether Setup can configure the device. */
static inline const struct ciuki_device_record *st_network_adapter(const struct ciuki_devices_info *devices)
{
    for (unsigned i=0;i<devices->count && i<CIUKI_DEVICES_MAX;i++)
        if (devices->devices[i].class_id==CIUKI_DEVICE_NETWORK && devices->devices[i].state==CIUKI_DEVICE_READY)
            return &devices->devices[i];
    return NULL;
}
#endif
