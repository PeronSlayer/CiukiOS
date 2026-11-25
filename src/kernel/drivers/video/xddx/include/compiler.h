/* CiukiOS X server service shim shared by the DDX ports (xddx). SPDX-License-Identifier: MIT */
#include "xddx_dix.h"

#ifndef XDDX_UNALIGNED_ACCESS_H
#define XDDX_UNALIGNED_ACCESS_H
/* compiler.h's unaligned little-endian loads and stores, through bytes so
 * the host's alignment sanitizer also exercises the ATOM interpreter. */
static inline uint16_t ldw_u(const void *p) {
    const uint8_t *b = p;
    return (uint16_t)b[0] | (uint16_t)b[1] << 8;
}
static inline uint32_t ldl_u(const void *p) {
    const uint8_t *b = p;
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}
static inline void stw_u(uint16_t v, void *p) {
    uint8_t *b = p;
    b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8);
}
static inline void stl_u(uint32_t v, void *p) {
    uint8_t *b = p;
    b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); b[2] = (uint8_t)(v >> 16); b[3] = (uint8_t)(v >> 24);
}
#endif
