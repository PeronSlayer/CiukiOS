/* SPDX-License-Identifier: GPL-2.0-only
 * DSP byte arrays retain their upstream provenance; not driver source code. */
#include "internal.h"
#include <ciuki/sha256.h>
#include "firmware.inc"
int crystal_firmware(const struct firmware **out,const char *name,struct device *dev)
{
    (void)dev;
    if(!out || !name)return -EINVAL;
    for(unsigned i=0;i<ARRAY_SIZE(crystal_images);i++) {
        if(strcmp(name,crystal_images[i].name))continue;
        uint8_t hash[32];
        sha256(crystal_images[i].image.data,crystal_images[i].image.size,hash);
        if(memcmp(hash,crystal_images[i].hash,32))return -EIO;
        *out=&crystal_images[i].image;return 0;
    }
    return -ENOENT;
}
