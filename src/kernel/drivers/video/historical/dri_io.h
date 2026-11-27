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
