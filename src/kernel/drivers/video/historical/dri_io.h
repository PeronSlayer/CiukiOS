/* SPDX-License-Identifier: MIT
 * Private x86 MMIO access on the physical display owner's retained UC map.
 * No discovery, mappings, register policy or completion/idle proof here.
 * Device-I/O ordering and the binding decision: gpu-historical-ports.md.
 */
#ifndef CIUKI_GPUHIST_DRI_IO_H
#define CIUKI_GPUHIST_DRI_IO_H
#include <stdint.h>
#include <ciuki/abi.h>

static inline int gpuhist_dri_io_extent(const volatile uint8_t *map, unsigned bytes,
                                       unsigned offset)
{
    return map && !((uintptr_t)map & 3u) && bytes >= 4 && !(offset & 3u) &&
        offset <= bytes - 4 ? 0 : -EINVAL;
}
/* Original native 2D hooks also use byte/word MMIO. These width-preserving
 * accessors apply only inside the retained restoration scope. No register
 * policy is inferred for a client, and no device completion is claimed. */
static inline int gpuhist_dri_io_native_extent(const volatile uint8_t *map, unsigned bytes,
                                              unsigned offset, unsigned width)
{
    if (width != 8 && width != 16 && width != 32) return -EINVAL;
    unsigned size = width / 8;
    return map && !((uintptr_t)map & (size - 1)) && bytes >= size &&
        !(offset & (size - 1)) && offset <= bytes - size ? 0 : -EINVAL;
}
static inline int gpuhist_dri_io_native_read(const volatile uint8_t *map, unsigned bytes,
                                            unsigned offset, unsigned width, uint32_t *value)
{
    if (!value || gpuhist_dri_io_native_extent(map, bytes, offset, width)) return -EINVAL;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    *value = width == 8 ? map[offset] : width == 16 ?
        *(const volatile uint16_t *)(map + offset) : *(const volatile uint32_t *)(map + offset);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return 0;
}
static inline int gpuhist_dri_io_native_write(volatile uint8_t *map, unsigned bytes,
                                             unsigned offset, unsigned width, uint32_t value)
{
    if (gpuhist_dri_io_native_extent(map, bytes, offset, width)) return -EINVAL;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (width == 8) map[offset] = (uint8_t)value;
    else if (width == 16) *(volatile uint16_t *)(map + offset) = (uint16_t)value;
    else *(volatile uint32_t *)(map + offset) = value;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return 0;
}
static inline int gpuhist_dri_io_read32(const volatile uint8_t *map, unsigned bytes,
                                      unsigned offset, uint32_t *value)
{
    if (!value || gpuhist_dri_io_extent(map, bytes, offset)) return -EINVAL;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    *value = *(const volatile uint32_t *)(map + offset);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    return 0;
}
static inline int gpuhist_dri_io_write32(volatile uint8_t *map, unsigned bytes,
                                       unsigned offset, uint32_t value)
{
    if (gpuhist_dri_io_extent(map, bytes, offset)) return -EINVAL;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    *(volatile uint32_t *)(map + offset) = value;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    /* PCI writes may still be posted. Only the mandatory family idle
     * provider's device read/completion proof permits retirement. */
    return 0;
}
#endif
