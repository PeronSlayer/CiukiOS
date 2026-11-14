/* SPDX-License-Identifier: MIT; private copied MGA state protocol. */
#ifndef CIUKI_MGA_WIRE_H
#define CIUKI_MGA_WIRE_H
#include <stdint.h>
#define CM_MGA_FAMILY 2u
#define CM_MGA_BUFFER_BYTES 65536u
struct cm_mga_wire {
    uint32_t argument_bytes;
    uint32_t state_bytes;
    uint32_t vertex_bytes;
    uint32_t reserved;
};
/* Native pointer-free state and ioctl arguments follow this header, then
 * immutable vertex/texture payload. No DMA address crosses this boundary. */
#endif
