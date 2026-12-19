/* fx-ndis round 33 (agent E, lead decision 6): the non-PCI device path for
 * NDIS, following the Windows 98 Configuration Manager model.
 *
 * Windows 98's Configuration Manager asks the bus enumerators for every
 * device and its resource requirements, lets the I/O, memory, IRQ and DMA
 * arbitrators allocate them without conflict, and tells the driver the
 * result (Windows 98 Resource Kit ch. 28 "Configuration Manager"). A
 * device's requirements are logical configurations: the basic ones an INF
 * gives a non-PnP device (LogConfig sections, ch. 24 / appendix C "[Logical
 * Configuration] Sections"; Microsoft "INF LogConfig directive"), the boot
 * configuration a PnP card or the firmware reports, and the forced one the
 * user sets in Device Manager's Resources tab ("Use automatic settings"
 * cleared, "Change Setting", RK ch. 24 "Configuring Device Settings"). Every
 * resource entry of a configuration gets exactly one value; configurations
 * are tried in priority order (LCPRI_*, Windows SDK cfg.h); none fitting
 * is CM_PROB_NORMAL_CONFLICT (Device Manager code 12; cfg.h).
 *
 * This file is freestanding: the identity of a non-PCI device (the IDs the
 * Windows enumerators report), the INF LogConfig parser, the allocator
 * against a caller's view of claimed resources, the CM_RESOURCE_LIST the
 * miniport receives (NdisMQueryAdapterResources, InterfaceType Isa) and the
 * persistent record of a forced/allocated configuration. Kernel glue is
 * isa_kernel.c. */
#ifndef CIUKI_NDIS_ISA_CM_H
#define CIUKI_NDIS_ISA_CM_H
#include <stdbool.h>
#include <stdint.h>

/* Resource types: Windows 9x CONFIGMG ResType_Mem/IO/DMA/IRQ, which are
 * also the codes of the Windows 98 network INFs' "resc" parameter values
 * (netcable.inf: HKR,NDI\params\IObaseAddress,resc,1,02,00,00,00). */
enum { NDIS_CM_MEM=1, NDIS_CM_IO=2, NDIS_CM_DMA=3, NDIS_CM_IRQ=4 };
/* Logical configuration priorities (Windows SDK shared/cfg.h LCPRI_*). */
#define NDIS_LCPRI_FORCECONFIG   0x0000u
#define NDIS_LCPRI_BOOTCONFIG    0x0001u
#define NDIS_LCPRI_DESIRED       0x2000u
#define NDIS_LCPRI_NORMAL        0x3000u
#define NDIS_LCPRI_SUBOPTIMAL    0x5000u
#define NDIS_LCPRI_RESTART       0x8000u
#define NDIS_LCPRI_REBOOT        0x9000u
#define NDIS_LCPRI_POWEROFF      0xa000u
#define NDIS_LCPRI_HARDRECONFIG  0xc000u
#define NDIS_LCPRI_HARDWIRED     0xe000u
#define NDIS_LCPRI_IMPOSSIBLE    0xf000u
#define NDIS_LCPRI_DISABLED      0xffffu
/* Device Manager problem codes (cfg.h CM_PROB_*). */
#define NDIS_CM_PROB_BOOT_CONFIG_CONFLICT 6u
#define NDIS_CM_PROB_NORMAL_CONFLICT      12u
#define NDIS_CM_PROB_NO_VALID_LOG_CONF    27u
/* Entry flags. I/O: the decode the device uses (aliases every 0x400 or
 * 0x1000 bytes up to 0xFFFF), memory: the attribute letters; IRQ: level,
 * shareable; DMA: width and bus master (INF LogConfig directive). */
#define NDIS_CM_DECODE_16       0x00u
#define NDIS_CM_DECODE_10       0x01u
#define NDIS_CM_DECODE_12       0x02u
#define NDIS_CM_DECODE_POSITIVE 0x03u
#define NDIS_CM_IO_MEMORY       0x04u   /* attr M: the range is in memory space */
#define NDIS_CM_IRQ_LEVEL       0x01u
#define NDIS_CM_IRQ_SHARE       0x02u
#define NDIS_CM_DMA_8           0x00u
#define NDIS_CM_DMA_16          0x01u
#define NDIS_CM_DMA_32          0x02u
#define NDIS_CM_DMA_MASTER      0x04u
/* Requirement only: an ISA PnP 8/16-bit descriptor; concrete assignments
 * select 8-bit on AT channels 0..3, 16-bit on 5..7. Never serialized. */
#define NDIS_CM_DMA_CHANNEL_WIDTH 0x80u
#define NDIS_CM_MEM_READONLY    0x01u
#define NDIS_CM_MEM_WRITEONLY   0x02u
#define NDIS_CM_MEM_COMBINED    0x04u
#define NDIS_CM_MEM_CACHEABLE   0x08u
#define NDIS_CM_MEM_PREFETCH    0x10u
#define NDIS_CM_MEM_32BIT       0x20u
/* Bounds of one device's requirements (the Windows 98 SE network INFs
 * need at most 9 configurations, 19 entries in one section and 16
 * alternatives in one entry; measured round 33). */
#define NDIS_CM_CONFIGS 16u
#define NDIS_CM_ENTRIES 96u
#define NDIS_CM_RANGES 256u
#define NDIS_CM_ASSIGNED 24u
/* One alternative of an I/O or memory entry: length bytes at a base that
 * is a multiple of align (a power of two: the lowest set bit of the INF's
 * align-mask), with base >= min and base+length-1 <= max (Type 1 start-end:
 * min = start, max = end, one base; Type 2 size@min-max: max is the
 * highest ending address). flags: its decode or memory attributes. IRQ
 * and DMA entries use the entry's mask and flags. */
struct ndis_cm_range { uint32_t min,max,length,align,flags; };
struct ndis_cm_entry { uint8_t type,flags; uint16_t mask; uint16_t first,count; };
struct ndis_cm_config { uint16_t priority; uint16_t first,count; };
struct ndis_cm_requirements {
    unsigned configs,entries,ranges;
    struct ndis_cm_config config[NDIS_CM_CONFIGS];
    struct ndis_cm_entry entry[NDIS_CM_ENTRIES];
    struct ndis_cm_range range[NDIS_CM_RANGES];
};
/* An allocated (or forced, or boot) configuration: one value per entry, in
 * the configuration's entry order. config: the basic configuration's index
 * (NDIS_CM_NO_CONFIG for a boot configuration without one). */
#define NDIS_CM_NO_CONFIG 0xffffu
struct ndis_cm_item { uint8_t type,flags; uint16_t reserved; uint32_t start,length; };
struct ndis_cm_assignment { uint16_t config,count; struct ndis_cm_item item[NDIS_CM_ASSIGNED]; };
/* The caller's arbitrator view: 1 when [start, start+length) of type is
 * held by another owner (shared: the device can share it, an IRQ only). */
struct ndis_cm_claims {
    int (*busy)(void *context,unsigned type,uint32_t start,uint32_t length,bool shared);
    void *context;
};

/* --- Requirements --- */
void ndis_cm_requirements_init(struct ndis_cm_requirements *);
/* Start a logical configuration (one INF log-config section); the
 * ConfigPriority line sets its priority (default NORMAL). 1, or 0 full. */
int ndis_cm_config_begin(struct ndis_cm_requirements *);
/* One line of the section: key (ConfigPriority, IOConfig/I/OConfig,
 * MemConfig, IRQConfig, DMAConfig, OptionDesc) and its value, as the INF
 * gives them. 1, or 0 with *why naming the refusal. PcCardConfig and
 * MfCardConfig belong to PC Card overrides (fx-cardbus) and are refused;
 * any other key is not a resource and is ignored (1, *why
 * "logconfig-key-ignored"). */
int ndis_cm_config_line(struct ndis_cm_requirements *,const char *key,const char *value,const char **why);
/* Add entries directly (a PnP card's dependent function, a firmware
 * description): an I/O or memory entry with its alternatives, an IRQ or
 * DMA entry with its mask. 1, or 0 when full or malformed. */
int ndis_cm_add_ranges(struct ndis_cm_requirements *,unsigned type,unsigned flags,const struct ndis_cm_range *,unsigned count);
int ndis_cm_add_mask(struct ndis_cm_requirements *,unsigned type,unsigned flags,uint16_t mask);
/* A priority value from its INF name (DESIRED ... DISABLED); 0 unknown. */
int ndis_cm_priority(const char *name,uint16_t *out);

/* --- Allocation --- */
/* Windows 98's order: a forced configuration first (it must fit its
 * entries and conflict with nothing), then the boot configuration when it
 * conflicts with nothing, then the basic configurations by priority (ties
 * in INF order), skipping DISABLED and IMPOSSIBLE ones; within one entry
 * the alternatives in their order, IRQ and DMA numbers ascending (the CM
 * records them as masks). IRQ 2 of the ISA bus is line 9 on an AT. A
 * 10/12-bit decoding range also conflicts through its aliases. The search
 * is bounded (NDIS_CM_STEPS); exhausting it is a conflict. 1 with out, or
 * 0 with *problem (NDIS_CM_PROB_*) and *why. forced/boot may be NULL. */
#define NDIS_CM_STEPS 20000u
int ndis_cm_allocate(const struct ndis_cm_requirements *,const struct ndis_cm_assignment *forced,
                     const struct ndis_cm_assignment *boot,const struct ndis_cm_claims *,
                     struct ndis_cm_assignment *out,uint32_t *problem,const char **why);
/* The assignment fits configuration a->config's entries exactly (a forced
 * configuration the Resources tab set): 1, or 0 with *why. */
int ndis_cm_fits(const struct ndis_cm_requirements *,const struct ndis_cm_assignment *,const char **why);
/* The Resources tab: the possible values of entry e of configuration c,
 * from cursor *at (start at 0): 1 with *start, *length and *conflict (1
 * when another owner holds it: Windows 98 marks it '*'); 0 at the end. */
int ndis_cm_value(const struct ndis_cm_requirements *,unsigned c,unsigned e,const struct ndis_cm_claims *,
                  uint32_t *at,uint32_t *start,uint32_t *length,int *conflict);
/* The full candidate (including the selected alternative's flags). */
int ndis_cm_choice(const struct ndis_cm_requirements *,unsigned c,unsigned e,uint32_t cursor,struct ndis_cm_item *);
/* A Windows 98 "resc" parameter (Ndi\params\<name>\resc = type): the
 * value NdisReadConfiguration returns for it, the index-th resource of
 * that type in the assignment (I/O and memory: the base; IRQ, DMA: the
 * number). 1, or 0 when absent. */
int ndis_cm_resc_value(const struct ndis_cm_assignment *,unsigned type,unsigned index,uint32_t *value);

/* --- Resource lists --- */
/* The CM_RESOURCE_LIST of an assignment (one full descriptor, Isa, bus 0;
 * descriptors as ReactOS 0.4.15 drivers/bus/isapnp/isapnp.c builds them:
 * ports CM_RESOURCE_PORT_IO with the 10- or 16-bit decode flag, latched
 * exclusive interrupts (level shared when the entry says so), DMA_8/16/32,
 * MEMORY_24 read/write). 1 with *bytes, 0 when larger than capacity. */
#define NDIS_CM_INTERFACE_ISA 1u
int ndis_cm_resource_list(const struct ndis_cm_assignment *,uint8_t *out,uint32_t capacity,uint32_t *bytes);
/* Its partial list (Version, Revision, Count, descriptors), the bytes
 * NdisMQueryAdapterResources returns. 1 with *bytes. */
int ndis_cm_partial_list(const struct ndis_cm_assignment *,uint8_t *out,uint32_t capacity,uint32_t *bytes);

/* --- Persistent record --- */
/* "CKCM" version 1: flags (NDIS_CM_RECORD_FORCED: the user's forced
 * configuration, kept until "Use automatic settings" is set again), the
 * device's ID, the assignment; a checksum. Windows 98 keeps ForcedConfig in
 * the device's hardware key; this is that value's content. */
#define NDIS_CM_RECORD_FORCED 1u
#define NDIS_CM_RECORD_BYTES (24u+64u+NDIS_CM_ASSIGNED*12u)
int ndis_cm_record_write(const char *device_id,uint32_t flags,const struct ndis_cm_assignment *,uint8_t out[NDIS_CM_RECORD_BYTES]);
int ndis_cm_record_read(const uint8_t *record,uint32_t bytes,char device_id[64],uint32_t *flags,struct ndis_cm_assignment *);

/* --- Device identity (the IDs Windows' enumerators report) --- */
enum { NDIS_ISA_PNP=1, NDIS_ISA_ACPI=2, NDIS_ISA_BIOS=3, NDIS_ISA_ROOT=4, NDIS_ISA_PCCARD=5 };
#define NDIS_ISA_ID_BYTES 200u
struct ndis_isa_identity {
    uint8_t origin;
    char device_id[64];                       /* "ISAPNP\AWL4800", "ACPI\SMCF010", "ROOT\NET\0000" */
    char instance[24];                        /* the card serial number, the firmware node, the root instance */
    char hardware_ids[NDIS_ISA_ID_BYTES];     /* multi-string, best first */
    char compatible_ids[NDIS_ISA_ID_BYTES];   /* multi-string, best first */
};
/* An EISA/PnP ID (three letters, four hex digits) from its compressed form
 * (ISA PnP serial identifier bytes 0-3, vendor ID first, big-endian
 * letters) and back. 1, or 0 when malformed. */
int ndis_isa_eisa_text(const uint8_t compressed[4],char out[8]);
int ndis_isa_eisa_valid(const char *id);
/* ISA PnP (ReactOS 0.4.15 drivers/bus/isapnp/pdo.c IsaPdoQueryId; the
 * Windows 98 INFs' ISAPNP\TCM5090 and ISAPNP\ADP1522_DEV0001 forms):
 * device ID ISAPNP\<card ID>[_DEV<LDN 4 hex>] (the suffix when the card
 * has several logical devices), hardware IDs that and *<logical device
 * ID>, compatible IDs *<compatible ID> each; instance the serial number. */
int ndis_isa_pnp_identity(struct ndis_isa_identity *,const char card[8],unsigned ldn,bool multiple,uint32_t serial,
                          const char logical[8],const char compatible[][8],unsigned compatible_count);
/* ACPI (ReactOS 0.4.15 drivers/bus/acpi/buspdo.c): ACPI\<HID>, hardware IDs
 * ACPI\<HID> and *<HID>, compatible ACPI\<CID> and *<CID> for each _CID.
 * PnP BIOS (Windows 98 BIOS enumerator): BIOS\*<ID>, hardware ID *<ID>.
 * node: the firmware node number (instance). */
int ndis_isa_firmware_identity(struct ndis_isa_identity *,bool acpi,const char *hid,const char cid[][32],unsigned cid_count,unsigned node);
/* A non-PnP device installed from an INF (Windows 98 Add New Hardware):
 * ROOT\NET\<instance 4 digits>, its hardware ID the INF model's ID. */
int ndis_isa_root_identity(struct ndis_isa_identity *,const char *inf_id,unsigned instance);
/* Windows 98's driver ranking for these devices: an INF ID matching the
 * device's n-th hardware ID ranks above every compatible ID, earlier IDs
 * above later ones (case-insensitive). 0 no match; otherwise larger is
 * better, hardware-ID matches above 16 as ndp_id_rank's scale. */
unsigned ndis_isa_id_rank(const struct ndis_isa_identity *,const char *inf_id);
/* The device fields a package installed on this device records (package.h
 * struct ndp_device, in its order: bus, slot, function, vendor, device,
 * sub_vendor, sub_device, revision): bus NDIS_ISA_DEVICE_BUS (above every
 * PCI bus number), slot the enumerator (NDIS_ISA_PNP ... NDIS_ISA_ROOT);
 * ISA PnP: function the logical device number, vendor/device the card ID
 * compressed (EISA form), sub_vendor/sub_device the card serial number;
 * ACPI and PnP BIOS: function the firmware node, vendor/device the EISA
 * form of the hardware ID (0xffff each when it has another form); root:
 * function the instance, vendor/device the INF ID's EISA form when it has
 * one. Stable across boots for the same card, slot or firmware node.
 * 1, or 0 when the identity is not one this file made. */
#define NDIS_ISA_DEVICE_BUS 0x100u
int ndis_isa_device_key(const struct ndis_isa_identity *,uint32_t out[8]);
/* The attempt-record key of the device (keyed_attempt.h: KATTEMPT_ISAPNP,
 * the EISA vendor and product, an ID of at most 15 characters of the DM8
 * grammar): "ndisp<LDN 2 hex><serial 8 hex>" for an ISA PnP card,
 * "ndisa<node 4 hex>" (ACPI), "ndisb<node 4 hex>" (PnP BIOS),
 * "ndisr<instance 4 digits>" (root), so a card that hung the previous boot
 * is skipped next boot whatever slot or I/O address it has, as the PCI
 * path keys by bus/device/function. 1, or 0 when the identity has no key. */
int ndis_isa_attempt_id(const struct ndis_isa_identity *,char out[16],uint16_t *vendor,uint16_t *product);
#endif
