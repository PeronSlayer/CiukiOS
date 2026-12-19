/* fx-ndis round 32 (agent G): system (subordinate, "slave") DMA for NDIS
 * miniports through the ISA 8237A controllers: NdisMRegisterDmaChannel,
 * NdisSetupDmaTransfer, NdisCompleteDmaTransfer, NdisMReadDmaCounter,
 * NdisMDeregisterDmaChannel (smcirda.sys, the SMC IrDA FIR miniport, is the
 * owner's pack driver that imports them).
 *
 * Sources (copies in build/codex/r32/g/):
 *   ReactOS 0.4.15 drivers/network/ndis/ndis/io.c (NdisMRegisterDmaChannel:
 *     the DEVICE_DESCRIPTION from NDIS_DMA_DESCRIPTION, the channel taken
 *     from DmaDescription->DmaChannel, NULL adapter -> NDIS_STATUS_RESOURCES;
 *     NdisMSetupDmaTransfer / NdisMCompleteDmaTransfer: MapTransfer /
 *     FlushAdapterBuffers; NdisMReadDmaCounter; NdisMDeregisterDmaChannel);
 *   ReactOS 0.4.15 hal/halx86/generic/dma.c (HalpDmaInitializeEisaAdapter:
 *     the primary controller serves 8-bit channels 0-3, the secondary 16-bit
 *     channels 5-7, anything else is refused for a subordinate device;
 *     IoMapTransfer: the map buffer below 16 MiB when the buffer is out of
 *     the controller's reach, then clear byte pointer, mode, address,
 *     page, count-1, unmask; HalReadDmaCounter: count+1, 16-bit channels in
 *     words; IoFlushAdapterBuffers) and include/haldma.h (DMA_MODE: channel
 *     bits 0-1, READ_TRANSFER 1 / WRITE_TRANSFER 2 in bits 2-3,
 *     AutoInitialize bit 4, DEMAND 0 / SINGLE 1 request mode in bits 6-7;
 *     DMA_SETMASK 4);
 *   Intel 8237A datasheet and the IBM PC AT Technical Reference (page
 *     registers 0x87, 0x83, 0x81, 0x82, -, 0x8B, 0x89, 0x8A; the 16-bit
 *     controller's address register holds A16-A1 and its page register
 *     A23-A17, so a 16-bit transfer stays inside a 128 KiB block, an 8-bit
 *     one inside a 64 KiB block);
 *   Microsoft windows-driver-docs-ddi ndis NdisMRegisterDmaChannel
 *     (DmaChannel ignored, NDIS_DMA_DESCRIPTION, NDIS_STATUS_RESOURCE_CONFLICT
 *     with an error log when the channel is claimed by another device),
 *     NdisMSetupDmaTransfer (NDIS_STATUS_RESOURCES when the channel is busy
 *     or the length invalid), NdisMCompleteDmaTransfer, NdisMReadDmaCounter
 *     (bytes remaining), NdisMDeregisterDmaChannel.
 *
 * The host never receives the controllers' ports: the kernel programs its
 * own channel on its behalf, under its RES_DMA claim, through a map buffer
 * of its own (contiguous, below 16 MiB, never crossing the channel's
 * block), copying the driver's buffer in before an outbound transfer and
 * out after an inbound one, as IoMapTransfer/IoFlushAdapterBuffers do when
 * the map registers are used. Freestanding: host tests drive it with a
 * model controller. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_SYSDMA_H
#define CIUKI_NDIS_SYSDMA_H
#include <stdbool.h>
#include <stdint.h>
#define NDIS_SYSDMA_CHANNELS 2u
#define NDIS_SYSDMA_BLOCK_8 65536u
#define NDIS_SYSDMA_BLOCK_16 131072u
#define NDIS_SYSDMA_SUCCESS 0u
#define NDIS_SYSDMA_RESOURCES 0xc000009au
#define NDIS_SYSDMA_RESOURCE_CONFLICT 0xc001001eu
struct ndis_sysdma_ops {
    void *context;
    void (*out)(void *,uint16_t port,uint8_t value);
    uint8_t (*in)(void *,uint16_t port);
    uint32_t (*exclude)(void *);                    /* the controllers are shared: interrupts off */
    void (*restore)(void *,uint32_t);
    /* The channel's RES_DMA claim for this host: 0 (handle, generation), or
     * -EBUSY when another owner holds it. release: the channel is masked;
     * quarantine keeps it from any later owner (a stopped host). */
    int (*claim)(void *,unsigned channel,int *handle,uint32_t *generation);
    void (*release)(void *,unsigned channel,int handle,uint32_t generation,bool quarantine);
    /* A map buffer of bytes (a power of two, 4 KiB to 128 KiB), physically
     * contiguous below 16 MiB and aligned to bytes; its kernel address, or
     * NULL. free returns it (quarantine: kept, the device may still write). */
    void *(*buffer)(void *,uint32_t bytes,uint32_t *physical);
    void (*buffer_free)(void *,void *,uint32_t bytes,uint32_t physical,bool quarantine);
};
struct ndis_sysdma_channel {
    uint32_t handle;                 /* the NDIS handle the driver holds */
    uint8_t *buffer;uint32_t physical,bytes;
    int claim;uint32_t generation;
    uint8_t channel,mode;            /* mode: request and auto-initialize bits */
    bool live,wide,busy,write,cascade;
    uint32_t mdl,offset,length;      /* the transfer set up */
};
struct ndis_sysdma {
    struct ndis_sysdma_ops ops;
    struct ndis_sysdma_channel channel[NDIS_SYSDMA_CHANNELS];
};
/* NDIS_DMA_DESCRIPTION (x86, 20 bytes) as the driver passes it. */
struct ndis_sysdma_description {
    uint8_t demand,auto_initialize,channel_specified,pad;
    uint32_t width,speed,port,channel;
};
/* NdisMRegisterDmaChannel: NDIS_SYSDMA_SUCCESS with *index, or
 * NDIS_SYSDMA_RESOURCES (no adapter for that description: channel 4 or out
 * of range, an 8-bit channel above 3 or a 16-bit one below 5, an MCA port,
 * no map buffer, no free record) or NDIS_SYSDMA_RESOURCE_CONFLICT (the
 * channel is claimed by another owner). maximum: the NIC's largest single
 * transfer (0xffffffff unlimited); the map buffer is that, rounded up to a
 * power of two, at most the channel's block. The channel is left masked. */
uint32_t ndis_sysdma_register(struct ndis_sysdma *,const struct ndis_sysdma_description *,uint32_t maximum,uint32_t handle,
                              unsigned *index);
/* Win9x full-MAC ISA bus-master grant: claim the assigned channel, mask it,
 * select 8237 cascade mode, then unmask. No subordinate map buffer exists.
 * Masking withdraws the grant; it is not proof that an independent master
 * has stopped. The native host retains that fact across deregistration. */
uint32_t ndis_sysdma_register_master(struct ndis_sysdma *,unsigned channel,uint32_t handle,unsigned *index);
int ndis_sysdma_find(const struct ndis_sysdma *,uint32_t handle);
/* Setup: NDIS_SYSDMA_RESOURCES when a transfer is in progress or length is
 * 0 or larger than the map buffer; otherwise the controller is programmed
 * for length bytes from the map buffer (write: memory to device; the caller
 * filled the buffer first) and the transfer recorded. */
uint32_t ndis_sysdma_setup(struct ndis_sysdma *,unsigned index,uint32_t mdl,uint32_t offset,uint32_t length,bool write);
/* Complete: the channel masked and the transfer ended; NDIS_SYSDMA_SUCCESS
 * when it matches the setup (*copy: bytes the caller copies out of the map
 * buffer for an inbound transfer), NDIS_SYSDMA_RESOURCES otherwise (no
 * transfer, or other buffer, offset, length or direction: the controller
 * was released, the data may be incoherent, as Microsoft documents). */
uint32_t ndis_sysdma_complete(struct ndis_sysdma *,unsigned index,uint32_t mdl,uint32_t offset,uint32_t length,bool write,
                              uint32_t *copy);
/* Bytes remaining in the channel's current transfer (HalReadDmaCounter). */
uint32_t ndis_sysdma_counter(struct ndis_sysdma *,unsigned index);
/* Masked, claim released, map buffer freed, record cleared. */
void ndis_sysdma_deregister(struct ndis_sysdma *,unsigned index);
/* Host stop: every channel masked (the DMA idle proof); quarantine also
 * keeps their claims and map buffers out of reuse. Returns how many. */
unsigned ndis_sysdma_fence(struct ndis_sysdma *);
void ndis_sysdma_stop(struct ndis_sysdma *,bool quarantine);
/* The 8237A operations themselves (exclusion held by the caller). */
void ndis_sysdma_mask(const struct ndis_sysdma_ops *,unsigned channel,bool masked);
void ndis_sysdma_program(const struct ndis_sysdma_ops *,unsigned channel,uint8_t mode,uint32_t physical,uint32_t bytes);
uint32_t ndis_sysdma_read_count(const struct ndis_sysdma_ops *,unsigned channel);
#endif
