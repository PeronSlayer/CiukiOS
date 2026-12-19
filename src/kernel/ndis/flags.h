/* Kernel-private binary flag sites. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_FLAGS_H
#define CIUKI_NDIS_FLAGS_H
#include <stdint.h>
#include <stdbool.h>
#define NDIS_FLAG_SITES 2048u /* inline records; allocator-backed overflow */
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
    /* VxD control transfers trap before execution; retain every original
     * byte, including indirect addressing and RET's stack adjustment. */
    uint8_t control[15], control_bytes;
};
struct ndis_flag_table {
    uint8_t image_hash[32];
    uint32_t base, size, count;
    bool sealed;
    bool graph;
    uint32_t *imports, import_bytes;
    void *import_context; /* shared owner/allocator for snapshot and overflow */
    void (*import_release)(void *,void *,uint32_t);
    void *(*site_allocate)(void *,uint32_t);
    struct ndis_flag_site *extra;
    uint32_t extra_capacity;
    struct ndis_flag_site site[NDIS_FLAG_SITES];
};
static inline const struct ndis_flag_site *ndis_flags_site(const struct ndis_flag_table *t,unsigned i)
{ return i<NDIS_FLAG_SITES?&t->site[i]:&t->extra[i-NDIS_FLAG_SITES]; }
static inline struct ndis_flag_site *ndis_flags_site_mut(struct ndis_flag_table *t,unsigned i)
{ return i<NDIS_FLAG_SITES?&t->site[i]:&t->extra[i-NDIS_FLAG_SITES]; }
/* Scratch is needed only before entry and is charged to the F6 reservation.
 * fx-ndis round 20: the relocation operands start in the fixed initial
 * array; an image with more (Intel PRO/Wireless w29n5x/w70n5x carry over
 * 8,192 HIGHLOW records) grows them through the optional allocator, bounded
 * only by the memory it returns (the loader's own rule for image data), as
 * Windows' loader applies any relocation table. Without an allocator the
 * initial array is the limit. The grown array is released when the patch
 * ends (sealed or refused) or the image unloads. */
struct ndis_flag_operand { uint32_t rva, bytes; };
struct ndis_flag_workspace {
    struct ndis_flag_operand initial[NDIS_RELOC_OPERANDS];
    struct ndis_flag_operand *operand; /* initial, or grown */
    struct ndis_flag_operand *grown;   /* the allocator's array, released once */
    unsigned count, capacity;
    void *context;
    void *(*allocate)(void *,uint32_t bytes);
    void (*release)(void *,void *,uint32_t bytes);
    uint32_t error_rva;
    const char *error_reason;
    const uint8_t *prepared_image; /* one load, consumed by patch */
    /* fx-ndis round 21: the linker's merged read-only block at the head of
     * an executable section (flags.c leading_block); no swept direct branch
     * may land in [block_start, block_end). Zero when absent. */
    uint32_t block_start, block_end;
    unsigned strings, records; /* data recognised by round 21's rules */
    bool vxd_graph; /* set only by ntimage after successful LE conversion */
    uint32_t vxd_exit;
};
/* Return a grown operand array to the allocator (idempotent). */
void ndis_flags_workspace_release(struct ndis_flag_workspace *);
void ndis_flags_release(struct ndis_flag_table *);
int ndis_flags_prepare(struct pe_image *,struct ndis_flag_workspace *);
int ndis_flags_patch(struct pe_image *,struct ndis_flag_table *,struct ndis_flag_workspace *,const uint8_t hash[32]);
/* Prepare an actual callback/indirect destination before foreign execution.
 * NT images retain their existing whole-section preparation. */
int ndis_flags_reach(struct ntimage *,uint32_t address);
int ndis_flags_resume(struct ndis_user_host *,uint32_t address);
/* fx-ndis round 33: the patch's linear sweep of the executable sections
 * (relocation operands, import/debug data, switch tables and data islands
 * excluded exactly as the patch excludes them). `visit` sees each decoded
 * instruction with the RVA of the next relocation operand (UINT32_MAX when
 * none) and returns NULL or a refusal reason. Prepares the workspace when
 * needed; on failure the workspace is released and error_rva/error_reason
 * name the refusal. On success the caller releases the workspace. */
typedef const char *(*ndis_flags_visit)(void *ctx,const struct pe_image *p,uint32_t rva,uint32_t length,uint32_t next_operand);
int ndis_flags_sweep(struct pe_image *,struct ndis_flag_workspace *,ndis_flags_visit,void *ctx);
struct ndis_flag_access {
    void *context;
    int (*read)(void *,uint32_t,void *,uint32_t);
    int (*write)(void *,uint32_t,const void *,uint32_t);
    /* Nonmutating, complete resident write-permission check. Protected PE
     * bytes use their original section permissions, never temporary PTE_W. */
    int (*probe_write)(void *,uint32_t,uint32_t);
    /* Checked live native port service. Failure performs no I/O. */
    int (*input)(void *,uint16_t,unsigned,uint32_t *);
    /* fx-ndis round 33: what SLDT (0), STR (1), SGDT (2), SIDT (3) and SMSW
     * (4) store when the faulting thread executes them at CPL3 on this CPU
     * (2 bytes, or 6 for SGDT/SIDT: the limit, then the base). operand16:
     * the instruction's 66 prefix, which decides SGDT/SIDT's last byte on
     * some processors (older SDMs: a 24-bit base and a zero byte; the current
     * SDM: the full base), so the service executes the same operand size.
     * Optional: without it these stores refuse. Must refuse when the CPU
     * would fault them at CPL3 (CR4.UMIP). */
    int (*system)(void *,unsigned which,bool operand16,uint8_t out[6]);
    /* Stage an x87 store from this task's saved state, without importing
     * the result yet. 2 means a prior unmasked #MF, 0 an invalid form.
     * commit cannot fail; it runs only after the entire PE write succeeds. */
    int (*x87)(void *,unsigned opcode,unsigned modrm,bool operand16,const struct trap_frame *,
               uint32_t address,uint8_t state[108],uint8_t data[108]);
    void (*x87_commit)(void *,const uint8_t state[108]);
};
/* A failed emulation has no virtual-state change. Caller quarantines. */
int ndis_flags_breakpoint(struct ndis_user_host *,struct trap_frame *,const struct ndis_flag_access *);
int ndis_flags_valid(const struct ntimage *);
/* fx-ndis round 24: the host image (its driver or an export driver of its
 * module set) holding address, or NULL; every image's sites intact. */
struct ndis_user_host;
struct ntimage *ndis_host_image_at(const struct ndis_user_host *,uint32_t address);
int ndis_host_flags_valid(const struct ndis_user_host *);
int ndis_flags_store(struct ndis_user_host *,uint32_t,const void *,uint32_t);
int ndis_flags_writable(struct ndis_user_host *,uint32_t,uint32_t);
/* One bounded element of a restartable CPL3 protection-write fault. */
int ndis_flags_page_fault(struct ndis_user_host *,struct trap_frame *,uint32_t,
                          const struct ndis_flag_access *);
#endif
