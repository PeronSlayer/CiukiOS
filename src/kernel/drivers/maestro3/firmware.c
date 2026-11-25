/* SPDX-License-Identifier: GPL-2.0-only
 * ESS ASSP byte arrays keep their linux-firmware provenance (WHENCE entry
 * retained in third_party/linux-maestro3/firmware); they are not driver code. */
#include "internal.h"
#include <ciuki/sha256.h>
#include "firmware.inc"
int maestro3_firmware(const struct firmware **out,const char *name,struct device *dev)
{
    (void)dev;
    if(!out || !name)return -EINVAL;
    for(unsigned i=0;i<ARRAY_SIZE(maestro3_images);i++) {
        if(strlen(name)!=strlen(maestro3_images[i].name) || strncmp(name,maestro3_images[i].name,strlen(name)))continue;
        uint8_t hash[32];
        sha256(maestro3_images[i].image.data,maestro3_images[i].image.size,hash);
        if(memcmp(hash,maestro3_images[i].hash,32))return -EIO;
        *out=&maestro3_images[i].image;return 0;
    }
    return -ENOENT;
}
void maestro3_firmware_release(const struct firmware *fw)
{ (void)fw; } /* embedded, read-only images */
