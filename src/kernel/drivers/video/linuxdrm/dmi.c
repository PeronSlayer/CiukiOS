/* SPDX-License-Identifier: GPL-2.0-only
 * Complete pinned firmware decoder/matcher on a binding-owned snapshot.
 * There is one shared Linux service, never a per-GPU quirk implementation. */
#include "port.h"
#include <linux/dmi.h>

struct dmi_block { struct dmi_block *next; };
static struct dmi_block *dmi_blocks;
static int dmi_memdev_saved;
static bool dmi_oom;

static void *dmi_alloc(size_t bytes)
{
    if (bytes > (size_t)-1 - sizeof(struct dmi_block)) { dmi_oom = true; return NULL; }
    struct dmi_block *b = kzalloc(sizeof(*b) + bytes, GFP_KERNEL);
    if (!b) { dmi_oom = true; return NULL; }
    b->next = dmi_blocks;
    dmi_blocks = b;
    return b + 1;
}

static void *dmi_early_remap(phys_addr_t bus, size_t bytes)
{
    if (!bytes || !ldrm.platform->dmi_read) return NULL;
    void *p = kmalloc(bytes, GFP_KERNEL);
    if (!p) { dmi_oom = true; return NULL; }
    int e = ldrm.platform->dmi_read(ldrm.platform->ctx, bus, p, bytes);
    if (e) { kfree(p); return NULL; }
    return p;
}
#define dmi_early_unmap(p, bytes) kfree(p)
#define dmi_remap dmi_early_remap
#define dmi_unmap(p) kfree(p)
/* No entropy or task-stack consumer is installed by the native display
 * personality; these calls do not grant any driver operation. */
#define add_device_randomness(p, n) ((void)0)
#define dump_stack_set_arch_desc(...) ((void)0)
#define FW_BUG "firmware: "
/* The BIOS branch is selected in the view; EFI state is unreachable on the
 * project's BIOS boot contract. Keep its original source type-checked. */
static const struct { phys_addr_t smbios3, smbios; } efi;
#define EFI_INVALID_TABLE_ADDR (~(phys_addr_t)0)
#define get_unaligned_be24(p) (((u32)((const u8 *)(p))[0] << 16) | ((u32)((const u8 *)(p))[1] << 8) | ((const u8 *)(p))[2])
#define get_unaligned(p) ({ const struct { __typeof__(*(p)) value; } __packed *ptr = (const void *)(p); ptr->value; })
#define get_unaligned_le16(p) get_unaligned((const u16 *)(p))
#define get_unaligned_le32(p) get_unaligned((const u32 *)(p))
#define get_unaligned_le64(p) get_unaligned((const u64 *)(p))
#define get_unaligned_be16(p) (((u16)((const u8 *)(p))[0] << 8) | ((const u8 *)(p))[1])

static void ldrm_dmi_uuid(char *out, const u8 *uuid, bool little)
{
    /* printk %pUl/%pUb byte ordering (Linux lib/vsprintf.c uuid_string).
     * The caller allocated exactly 37 bytes, as the original decoder does. */
    static const u8 le[16] = {3,2,1,0,5,4,7,6,8,9,10,11,12,13,14,15};
    static const char digits[] = "0123456789abcdef";
    for (unsigned i = 0, at = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out[at++] = '-';
        u8 b = uuid[little ? le[i] : i];
        out[at++] = digits[b >> 4]; out[at++] = digits[b & 15];
        if (i == 15) out[at] = 0;
    }
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Waddress-of-packed-member"
#pragma clang diagnostic ignored "-Wpointer-sign"
#include "dmi_scan.inc"
#pragma clang diagnostic pop

void ldrm_dmi_release(void)
{
    while (dmi_blocks) {
        struct dmi_block *b = dmi_blocks;
        dmi_blocks = b->next;
        kfree(b);
    }
    memset(dmi_ident, 0, sizeof(dmi_ident));
    INIT_LIST_HEAD(&dmi_devices);
    dmi_available = dmi_num = dmi_len = dmi_ver = dmi_base = 0;
    dmi_memdev = NULL; dmi_memdev_nr = dmi_memdev_saved = 0;
    smbios_entry_point_size = 0; dmi_oom = false;
}

int ldrm_dmi_setup(void)
{
    ldrm_dmi_release();
    if (!ldrm.platform->dmi_read) return 0; /* no firmware data on this platform */
    dmi_setup();
    if (dmi_oom) { ldrm_dmi_release(); return -ENOMEM; }
    return 0;
}
