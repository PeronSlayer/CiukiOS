/* Platform accesses for the complete, generated upstream routines.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_NAPALM_PLATFORM_H
#define CIUKI_NAPALM_PLATFORM_H
#include "napalm.h"
#include <stddef.h>
typedef uint8_t FxU8;
typedef uint16_t FxU16;
typedef uint32_t FxU32;
typedef int32_t FxI32;
typedef int FxBool;
typedef float FxFloat;
#include "../glide3x/h5/incsrc/h3defs.h"
#include "../glide3x/h5/incsrc/h3regs.h"
typedef struct {
    struct { FxU32 pciBaseAddr[4], numChips; } pciInfo;
    struct { FxU32 ioPortBase, slaveIOBase[3], slaveIOPortBase[3], rawLfbBase; } regInfo;
    struct {
        FxU32 colBuffStart0[1], colBuffStart1[1], lfbBuffAddr0[1];
        FxU32 bufStrideInTiles, bufLfbStride, enable2ndbuffer;
    } buffInfo;
    FxU32 h3pixelSample, h3nwaySli, h3pixelSize;
} hwcBoardInfo;
struct np_context {
    const struct tdfx_napalm_io *io;
    int error;
    unsigned chips, selected;
    uint32_t *render_masks;
    uint32_t *aa_controls;
    const struct tdfx_napalm_aa_request *aa_request;
    struct {
        FxU32 aaXOffset[15][8], aaYOffset[15][8];
        FxBool forceOldAA;
    } environment;
    const struct tdfx_napalm_gather *gather;
    const struct tdfx_napalm_sample_gather *sample_gather;
    unsigned sample;
    const struct tdfx_napalm_readback_io *readback_io;
    uint32_t readback_format, readback_stride_bits, temporary_bar;
    struct {
        FxU32 chipCount, grPixelSample, sliBandHeight, chipmask;
        FxU32 sliCount, grSamplesPerChip, sampleOffsetIndex;
        FxBool enableSecondaryBuffer;
        struct { struct { FxU32 fbzMode; } shadow; } state;
    } glide;
};
extern struct np_context *tdfx_napalm_current;
uint32_t tdfx_napalm_read(unsigned, unsigned, bool);
void tdfx_napalm_write(unsigned, unsigned, uint32_t, bool);
uint32_t tdfx_napalm_port_read(unsigned, unsigned, unsigned);
void tdfx_napalm_port_write(unsigned, unsigned, unsigned, uint32_t);
void tdfx_napalm_room(unsigned);
void tdfx_napalm_render_write(unsigned, uint32_t);
uint32_t tdfx_napalm_jitter(const char *, uint32_t);
uint32_t tdfx_napalm_lfb_read(uintptr_t, unsigned);
void *tdfx_napalm_zero(void *, int, size_t);
#define FXFALSE 0
#define LOG(x) ((void)0)
#define GDBG_INFO(...) ((void)0)
#define GDBG_INFO_MORE(...) ((void)0)
#define GrErrorCallback(...) ((void)0)
#define GETENV(name) (tdfx_napalm_current->aa_request->legacy_offsets ? "1" : (const char *)0)
#define _GlideRoot (*tdfx_napalm_current)
#define INVALIDATE(reg) ((void)0) /* capture has no Glide context cache */
#define GLIDE_34GETENV(name, value) tdfx_napalm_jitter((name), (value))
#define FXTRUE 1
#define CHECKFORROOM tdfx_napalm_room(regBase)
/* regBase is a chip index, never a process or physical address. */
#define IGET32(reg) tdfx_napalm_read(regBase, offsetof(SstIORegs, reg), false)
#define ISET32(reg, val) tdfx_napalm_write(regBase, offsetof(SstIORegs, reg), (val), false)
#define IGET8PHYS(reg) tdfx_napalm_port_read(regBase, (reg), 8)
#define ISET8PHYS(reg, val) tdfx_napalm_port_write(regBase, (reg), 8, (val))
#define ISET16PHYS(reg, val) tdfx_napalm_port_write(regBase, (reg), 16, (val))
#define HWC_IO_LOAD(info, reg, val) ((val) = tdfx_napalm_read(0, offsetof(SstIORegs, reg), false))
#define HWC_IO_STORE(info, reg, val) tdfx_napalm_write(0, offsetof(SstIORegs, reg), (val), false)
#define HWC_IO_LOAD_SLAVE(chip, info, reg, val) ((val) = tdfx_napalm_read((chip), offsetof(SstIORegs, reg), false))
#define HWC_IO_STORE_SLAVE(chip, info, reg, val) tdfx_napalm_write((chip), offsetof(SstIORegs, reg), (val), false)
#define hwcReadConfigRegister(b, chip, offset) tdfx_napalm_read((chip), (offset), true)
#define hwcWriteConfigRegister(b, chip, offset, val) tdfx_napalm_write((chip), (offset), (val), true)
/* Keep upstream names local to this port, including the two h3cinit
 * routines that also exist in the user-space Glide archive. */
#define h3InitVga tdfx_napalm_up_vga
#define h3InitResetAll tdfx_napalm_up_reset
#define mapSlavePhysical tdfx_napalm_up_map
#define initSlave tdfx_napalm_up_slave
#define hwcSetSLIAAMode tdfx_napalm_up_mode
#define _grEnableSliCtrl tdfx_napalm_up_sli_enable
#define _grDisableSliCtrl tdfx_napalm_up_sli_disable
#define _grAAOffsetValue tdfx_napalm_up_aa_offset
#define hwcAAReadRegion16 tdfx_napalm_up_read_region
#define HWC_RAW_LFB_STRIDE (tdfx_napalm_current->readback_stride_bits)
#define GR_BEGIN_NOFIFOCHECK(...) __typeof__(tdfx_napalm_current->glide) *gc = &tdfx_napalm_current->glide
#define _grChipMask(mask) (tdfx_napalm_current->selected = (mask))
#define REG_GROUP_BEGIN(...) ((void)0)
#define REG_GROUP_SET(hw, reg, value) tdfx_napalm_render_write(offsetof(SstRegs, reg), (value))
#define REG_GROUP_END() ((void)0)
void mapSlavePhysical(hwcBoardInfo *, FxU32);
void initSlave(hwcBoardInfo *, FxU32);
void h3InitResetAll(FxU32);
void hwcSetSLIAAMode(hwcBoardInfo *, FxU32, FxU32, FxU32, FxU32, FxU32, FxU32,
                     FxU32, FxU32, FxU32, FxU32, FxU32);
void _grEnableSliCtrl(void);
void _grDisableSliCtrl(void);
void _grAAOffsetValue(FxU32 *, FxU32 *, FxU32, FxU32, FxBool, FxBool);
FxU32 tdfx_napalm_up_aa_configure(void);
FxU32 hwcAAReadRegion16(hwcBoardInfo *, FxU32, FxU32, FxU32, FxU32, FxU32, FxU16 *);
void tdfx_napalm_up_read565(hwcBoardInfo *, FxU32, FxU32, FxU32, FxU32, FxU32, FxU32, FxU16 *, FxU32, FxU32);
void tdfx_napalm_up_read1555(hwcBoardInfo *, FxU32, FxU32, FxU32, FxU32, FxU32, FxU32, FxU16 *, FxU32, FxU32);
void tdfx_napalm_up_read8888(hwcBoardInfo *, FxU32, FxU32, FxU32, FxU32, FxU32, FxU32, FxU16 *, FxU32, FxU32);
#endif
