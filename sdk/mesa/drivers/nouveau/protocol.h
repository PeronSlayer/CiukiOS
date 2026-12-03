/* Private native/PE/kernel nouveau transport envelope. Not installed as
 * a public SDK header. SPDX-License-Identifier: MIT */
#ifndef CM_NOUVEAU_PROTOCOL_H
#define CM_NOUVEAU_PROTOCOL_H
#include <stdint.h>
#define CM_NOUVEAU_WIRE_VERSION 1u
/* int32_t errno, after the disposable triangle context and screen have
 * been destroyed. DRM binds it to this client's lease and generation. */
#define CM_NOUVEAU_ADMISSION 0xa1u
struct cm_nouveau_wire {
    uint32_t version;
    uint32_t command;
    uint32_t bytes;
    uint32_t reserved;
};
#endif
