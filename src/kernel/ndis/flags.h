/* Kernel-private binary flag sites. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_FLAGS_H
#define CIUKI_NDIS_FLAGS_H
#include <stdint.h>
#include <stdbool.h>
#define NDIS_FLAG_SITES 2048u
#define NDIS_RELOC_OPERANDS 8192u
struct pe_image;
struct ntimage;
struct ndis_user_host;
struct trap_frame;
/* INS patches its first byte, before any port side effect. Other sites patch
 * the opcode after their optional 66 prefix. Prefix bytes stay immutable. */
struct ndis_flag_site {
    uint32_t rva;
    uint8_t opcode, width, prefix, reserved; /* INS: bit 0 REP, bit 1 address16 */
    uint8_t prefixes[4];
};
struct ndis_flag_table {
    uint8_t image_hash[32];
    uint32_t base, size, count;
    bool sealed;
    struct ndis_flag_site site[NDIS_FLAG_SITES];
};
/* Scratch is needed only before entry and is charged to the F6 reservation. */
struct ndis_flag_workspace {
    struct { uint32_t rva, bytes; } operand[NDIS_RELOC_OPERANDS];
    unsigned count;
    uint32_t error_rva;
    const char *error_reason;
    const uint8_t *prepared_image; /* one load, consumed by patch */
};
int ndis_flags_prepare(struct pe_image *,struct ndis_flag_workspace *);
int ndis_flags_patch(struct pe_image *,struct ndis_flag_table *,struct ndis_flag_workspace *,const uint8_t hash[32]);
struct ndis_flag_access {
    void *context;
    int (*read)(void *,uint32_t,void *,uint32_t);
    int (*write)(void *,uint32_t,const void *,uint32_t);
    /* Nonmutating, complete resident write-permission check. Protected PE
     * bytes use their original section permissions, never temporary PTE_W. */
    int (*probe_write)(void *,uint32_t,uint32_t);
    /* Checked live native port service. Failure performs no I/O. */
    int (*input)(void *,uint16_t,unsigned,uint32_t *);
};
/* A failed emulation has no virtual-state change. Caller quarantines. */
int ndis_flags_breakpoint(struct ndis_user_host *,struct trap_frame *,const struct ndis_flag_access *);
int ndis_flags_valid(const struct ntimage *);
int ndis_flags_store(struct ndis_user_host *,uint32_t,const void *,uint32_t);
int ndis_flags_writable(struct ndis_user_host *,uint32_t,uint32_t);
/* One bounded element of a restartable CPL3 protection-write fault. */
int ndis_flags_page_fault(struct ndis_user_host *,struct trap_frame *,uint32_t,
                          const struct ndis_flag_access *);
#endif
