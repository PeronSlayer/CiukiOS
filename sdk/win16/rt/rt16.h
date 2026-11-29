/* SPDX-License-Identifier: MIT
 * f5-19b wave 1 (fx-bc-w16rt): the Win16 host runtime's internal interfaces
 * over the frozen records of abi16.h: the selector manager (sel16.c), the
 * LDT and RUN backends (ldt16.c), the global and local heaps, atoms
 * (heap16.c, local16.c), stub tables and MakeProcInstance thunks
 * (thunk16.c) and NE module instantiation (ldr16.c).
 *
 * Freestanding: no libc header, so the same objects build for the i686 host
 * image and for the host tests. Every function that can fail returns a
 * Win32 error code (0 on success), the convention of the kernel records.
 * See docs/validation/fx-bc-w16rt.md for the sources of each rule. */
#ifndef CIUKI_WIN16_RT16_H
#define CIUKI_WIN16_RT16_H
#include <stddef.h>
#include "abi16.h"
#include "desc16.h"
#include "../ne/ne.h"

#define W16_OK 0u
#define W16_ERROR_ACCESS_DENIED 5u
#define W16_ERROR_INVALID_HANDLE 6u
#define W16_ERROR_NOT_ENOUGH_MEMORY 8u
#define W16_ERROR_BAD_FORMAT 11u
#define W16_ERROR_NOT_SUPPORTED 50u
#define W16_ERROR_INVALID_PARAMETER 87u
#define W16_ERROR_LOCKED 158u          /* ERROR_NOT_LOCKED's sibling: object in use */
#define W16_ERROR_MOD_NOT_FOUND 126u
#define W16_ERROR_PROC_NOT_FOUND 127u
#define W16_ERROR_BUSY 170u

static inline void w16_zero(void *p, uint32_t n) { uint8_t *q = p; while (n--) *q++ = 0; }
static inline void w16_copy(void *d, const void *s, uint32_t n)
{
    uint8_t *a = d; const uint8_t *b = s;
    if (a < b) while (n--) *a++ = *b++;
    else { a += n; b += n; while (n--) *--a = *--b; }
}
static inline uint16_t w16_get16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline void w16_put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline char w16_upper(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
static inline uint32_t w16_far(uint16_t selector, uint16_t offset) { return ((uint32_t)selector << 16) | offset; }

/* ---- linear memory of the host (P3) ----
 * Real: VirtualAlloc/VirtualFree in the host process. Mock: an emulated
 * 32-bit linear space (ldt16.c). `pointer` translates a committed linear
 * range for the runtime's own reads and writes; it returns NULL for any
 * byte that is not committed. `meta_alloc` holds runtime bookkeeping that
 * 16-bit code never sees (NE plans, relocation workspaces). */
struct w16_memory_ops {
    uint32_t (*commit)(void *cookie, uint32_t bytes, uint32_t *linear);   /* page multiple, zeroed */
    uint32_t (*commit_at)(void *cookie, uint32_t linear, uint32_t bytes); /* arena pages, zeroed */
    uint32_t (*release)(void *cookie, uint32_t linear, uint32_t bytes);
    uint8_t *(*pointer)(void *cookie, uint32_t linear, uint32_t bytes);
    void *(*meta_alloc)(void *cookie, uint32_t bytes);                    /* zeroed */
    void (*meta_free)(void *cookie, void *block);
};
#define W16_PAGE 4096u
static inline uint32_t w16_pages(uint32_t bytes) { return (bytes + W16_PAGE - 1u) & ~(W16_PAGE - 1u); }

/* ---- selector manager (sel16.c; contract §7, P1, P6 selector discipline) ---- */
#define W16_SELF_CODE 0x20u           /* local flag: the entry's descriptor is code */
#define W16_SELF_PRESENT 0x40u        /* local flag: the descriptor has P=1 */
#define W16_SEL_INDEX(sel) ((uint32_t)(sel) >> 3)
#define W16_SEL_OF(index) ((uint16_t)(((index) << 3) | 7u))
#define W16_DESC_DATA_RW 0x3u         /* read/write, accessed */
#define W16_DESC_DATA_RO 0x1u         /* read-only, accessed */
#define W16_DESC_CODE_ER 0xbu         /* execute/read, accessed */
#define W16_TILE 0x10000u
#define W16_HUGE_MAX (W16_SELECTOR_RUN_MAX * W16_TILE) /* one run: 256 tiles, 16 MiB */

uint32_t w16_sel_init(struct w16_selector_manager *m, const struct w16_ldt_ops *ops, void *cookie,
                      uint32_t capacity, uint32_t window_low, uint32_t window_high);
/* A run of ceil(bytes / 64 KiB) selectors 8 apart (__AHINCR); tile i has base
 * base + i*64 KiB and the remaining size bytes - i*64 KiB as its extent
 * (byte granular up to 1 MiB, page granular above). bytes == 0 gives one
 * not-present placeholder. Rolls back completely on any failure. */
uint32_t w16_sel_alloc(struct w16_selector_manager *m, uint32_t base, uint32_t bytes, bool code,
                       bool writable, uint16_t owner, uint16_t *selector);
uint32_t w16_sel_alloc_array(struct w16_selector_manager *m, uint32_t count, uint16_t owner, uint16_t *selector);
uint32_t w16_sel_free(struct w16_selector_manager *m, uint16_t selector);
uint32_t w16_sel_copy(struct w16_selector_manager *m, uint16_t source, uint16_t *selector);   /* AllocSelector */
uint32_t w16_sel_alias(struct w16_selector_manager *m, uint16_t source, bool code, uint16_t *selector);
uint32_t w16_sel_presto(struct w16_selector_manager *m, uint16_t source, uint16_t destination);
uint32_t w16_sel_get_base(const struct w16_selector_manager *m, uint16_t selector, uint32_t *base);
uint32_t w16_sel_set_base(struct w16_selector_manager *m, uint16_t selector, uint32_t base);
uint32_t w16_sel_get_limit(const struct w16_selector_manager *m, uint16_t selector, uint32_t *limit);
uint32_t w16_sel_set_limit(struct w16_selector_manager *m, uint16_t selector, uint32_t limit);
uint32_t w16_sel_access_rights(struct w16_selector_manager *m, uint16_t selector, unsigned op,
                               uint16_t value, uint16_t *rights);
/* Moves or resizes the block behind a run. Aliases follow the new base and
 * extent. Growing past the run's tiles allocates a new run when the next
 * entries are not free; *selector receives the (possibly new) head. */
uint32_t w16_sel_rebase(struct w16_selector_manager *m, uint16_t head, uint32_t base, uint32_t bytes,
                        uint16_t *selector);
/* Not-present for every tile and alias, the index kept (discarded blocks). */
uint32_t w16_sel_invalidate(struct w16_selector_manager *m, uint16_t head);
/* Would a rebase to `bytes` keep the head selector (no new run)? */
bool w16_sel_fits_in_place(const struct w16_selector_manager *m, uint16_t head, uint32_t bytes);
uint32_t w16_sel_pin(struct w16_selector_manager *m, uint16_t selector);
uint32_t w16_sel_unpin(struct w16_selector_manager *m, uint16_t selector);
uint32_t w16_sel_specific(struct w16_selector_manager *m, uint16_t selector, bool allocate); /* INT 31h 000Dh */
const struct w16_selector *w16_sel_entry(const struct w16_selector_manager *m, uint16_t selector);
uint32_t w16_sel_descriptor(const struct w16_selector_manager *m, uint16_t selector, uint32_t *low, uint32_t *high);

/* ---- LDT and RUN backends (ldt16.c) ---- */
typedef uint32_t (*w16_gate_fn)(uint32_t number, uintptr_t a, uint32_t b, uint32_t c);
#define W16_SYS_W32 96u               /* CIUKI_SYS_W32 */
#define W16_STATUS_ACCESS_DENIED 0xc0000022u
struct w16_gate { w16_gate_fn gate; };
extern const struct w16_ldt_ops w16_ldt_real_ops;   /* cookie: struct w16_gate */
extern const struct w16_run_ops w16_run_real_ops;   /* cookie: struct w16_gate */

/* The mock: the P1 LDT state machine of the kernel (same validator, same
 * lowest-free-run allocation, same errors) over an emulated linear space. */
#define W16_MOCK_LINEAR_BASE 0x10000u
#define W16_MOCK_LINEAR_BYTES 0x02000000u    /* 32 MiB emulated: 10000h..0200FFFFh */
#define W16_MOCK_PAGES (W16_MOCK_LINEAR_BYTES / W16_PAGE)
struct w16_mock {
    /* memory */
    uint8_t *space;                     /* W16_MOCK_LINEAR_BYTES, host-allocated by the test */
    uint8_t committed[W16_MOCK_PAGES];  /* 1 = committed, 2 = committed read-only */
    uint32_t commit_bytes, commit_peak, commit_budget; /* budget 0 = unlimited */
    uint32_t next_fit;                  /* lowest page index above the arena for commit() */
    uint32_t fail_commit_after;         /* fault injection: fail the Nth commit (1-based), 0 off */
    uint32_t commits;
    void *(*host_alloc)(uint32_t);      /* metadata allocator (test supplies calloc) */
    void (*host_free)(void *);
    uint32_t meta_live;
    /* LDT */
    uint32_t capacity, allocated_count, generation, ldt_creates;
    uint32_t fail_set_after;            /* fault injection: fail the Nth SET with 8 */
    uint32_t sets;
    uint64_t ldt[W32_LDT_CAPACITY_MAX];
    uint8_t allocated[W32_LDT_CAPACITY_MAX];
    /* RUN script */
    const struct ciuki_w32_win16_args *script; uint32_t script_count, script_next;
};
extern const struct w16_memory_ops w16_mock_memory_ops; /* cookie: struct w16_mock */
extern const struct w16_ldt_ops w16_ldt_mock_ops;       /* cookie: struct w16_mock */
extern const struct w16_run_ops w16_run_mock_ops;       /* cookie: struct w16_mock */
void w16_mock_init(struct w16_mock *mock, uint8_t *space, void *(*host_alloc)(uint32_t), void (*host_free)(void *));
bool w16_mock_lookup(void *mock, uint16_t selector, uint32_t *low, uint32_t *high);

/* ---- global heap (heap16.c; contract §7, C03, P3) ---- */
#define W16_GLOBAL_GRANULE 32u        /* sizes round to 32 bytes (Wine global.c GLOBAL_Alloc) */
#define W16_GLOBAL_MAX_BYTES 0x00ff0000u /* 16 MiB - 64 KiB (Wine GLOBAL_MAX_ALLOC_SIZE) */
#define W16_GMEM_NODISCARD 0x0020u
#define W16_GMEM_MODIFY 0x0080u
#define W16_GMEM_NOCOMPACT 0x0010u
#define W16_GBLOCK_LIVE 0x01u         /* w16_global_block.kind bits */
#define W16_GBLOCK_CODE 0x02u
#define W16_GBLOCK_DGROUP 0x04u       /* lock counts meaningful (Q61285) */
#define W16_GBLOCK_ARENA 0x08u
#define W16_GBLOCK_READONLY 0x10u
#define W16_GBLOCK_NOTIFYING 0x20u
#define W16_GBLOCK_DISCARDED 0x40u
#define W16_GBLOCK_BUSY 0x80u          /* being resized: never discarded by its own allocation */
#define W16_ARENA_PAGES ((W16_ARENA_END - W16_ARENA_BASE) / W16_PAGE)
typedef bool (*w16_global_notify_fn)(void *cookie, uint16_t handle); /* false: keep the block */
struct w16_global_heap {
    struct w16_selector_manager *sel;
    const struct w16_memory_ops *mem; void *mem_cookie;
    struct w16_global_block blocks[W16_GLOBAL_BLOCKS_MAX];
    uint16_t by_index[W32_LDT_CAPACITY_MAX]; /* LDT index of a head -> block + 1 */
    uint32_t lru[W16_GLOBAL_BLOCKS_MAX];     /* last GlobalLock/LockResource stamp */
    uint32_t stamp, live, committed, peak, budget; /* budget 0 = unlimited */
    uint16_t arena_refs[W16_ARENA_PAGES];
    uint8_t arena_used[(W16_ARENA_PARAGRAPH_END - W16_ARENA_PARAGRAPH_FIRST) / 8];
    w16_global_notify_fn notify; void *notify_cookie;
};
uint32_t w16_global_init(struct w16_global_heap *g, struct w16_selector_manager *sel,
                         const struct w16_memory_ops *mem, void *mem_cookie);
uint32_t w16_global_alloc(struct w16_global_heap *g, uint16_t flags, uint32_t bytes, uint16_t owner, uint16_t *handle);
/* Code blocks for the loader and the stub/thunk segments. */
uint32_t w16_global_alloc_ex(struct w16_global_heap *g, uint16_t flags, uint32_t bytes, uint16_t owner,
                             uint8_t kind, uint16_t *handle);          /* kind: W16_GBLOCK_CODE/DGROUP/READONLY */
uint32_t w16_global_alloc_code(struct w16_global_heap *g, uint16_t flags, uint32_t bytes, uint16_t owner, uint16_t *handle);
uint32_t w16_global_free(struct w16_global_heap *g, uint16_t handle);
uint32_t w16_global_realloc(struct w16_global_heap *g, uint16_t handle, uint32_t bytes, uint16_t flags, uint16_t *result);
uint32_t w16_global_grow_segment(struct w16_global_heap *g, uint16_t handle, uint32_t bytes, uint16_t *result);
uint32_t w16_global_lock(struct w16_global_heap *g, uint16_t handle, uint32_t *farptr);
uint32_t w16_global_unlock(struct w16_global_heap *g, uint16_t handle, bool *still_locked);
uint32_t w16_global_fix(struct w16_global_heap *g, uint16_t handle, bool fix);
uint32_t w16_global_page_lock(struct w16_global_heap *g, uint16_t handle, bool lock, uint16_t *count);
uint32_t w16_global_size(const struct w16_global_heap *g, uint16_t handle);
uint16_t w16_global_flags(const struct w16_global_heap *g, uint16_t handle);
uint32_t w16_global_handle(const struct w16_global_heap *g, uint16_t selector); /* DX:AX = selector:handle */
uint32_t w16_global_discard(struct w16_global_heap *g, uint16_t handle);
uint32_t w16_global_compact(struct w16_global_heap *g, uint32_t wanted);
uint32_t w16_global_dos_alloc(struct w16_global_heap *g, uint32_t bytes, uint16_t owner, uint32_t *dx_ax);
uint32_t w16_global_dos_free(struct w16_global_heap *g, uint16_t selector);
uint32_t w16_global_free_owner(struct w16_global_heap *g, uint16_t owner);
struct w16_global_block *w16_global_block_of(struct w16_global_heap *g, uint16_t handle_or_selector);
uint8_t *w16_global_pointer(struct w16_global_heap *g, uint16_t handle, uint32_t *bytes);

/* ---- local heap and atoms (local16.c; Wine local.c/atom.c reference) ---- */
#define W16_LMEM_NOCOMPACT 0x0010u
#define W16_LMEM_NODISCARD 0x0020u
#define W16_LMEM_MODIFY 0x0080u
#define W16_LMEM_DISCARDED 0x4000u
#define W16_LMEM_LOCKCOUNT 0x00ffu
#define W16_LN_OUTOFMEM 0u
#define W16_LN_MOVE 1u
#define W16_LN_DISCARD 2u
#define W16_LOCAL_HANDLE_DELTA 32u    /* handle entries per table (LocalHandleDelta default) */
#define W16_LHE_FREE 0xffu            /* flags byte of a free handle entry */
#define W16_LHE_DISCARDED 0x40u
#define W16_LHE_DISCARDABLE 0x0fu
/* A movable handle is the DGROUP offset of a 4-byte entry {addr, flags,
 * lock}, offset = 2 mod 4; a fixed handle is its block's offset, 0 mod 4. */
struct w16_local_entry { uint16_t addr; uint8_t flags, lock; };
struct w16_local_block { uint16_t offset, bytes, handle; uint8_t flags, used; };
#define W16_LOCAL_BLOCKS_MAX 1024u
typedef bool (*w16_local_notify_fn)(void *cookie, unsigned message, uint16_t handle, uint16_t arg);
typedef uint32_t (*w16_local_grow_fn)(void *cookie, uint32_t bytes, uint8_t **segment); /* grow DGROUP in place */
struct w16_local_heap {
    uint8_t *segment;                   /* the DGROUP bytes, as the runtime sees them */
    uint32_t segment_bytes;
    uint16_t start, end;                /* [start, end) of the heap; end may grow */
    uint16_t selector, tables;          /* DGROUP selector; first handle table (0 none) */
    uint16_t blocks_used, stack_top, stack_bottom;
    uint32_t moves, discards;
    struct w16_local_block blocks[W16_LOCAL_BLOCKS_MAX]; /* sorted by offset */
    w16_local_notify_fn notify; void *notify_cookie; uint32_t notify_proc;
    w16_local_grow_fn grow; void *grow_cookie;
    uint8_t in_notify;
};
uint32_t w16_local_init(struct w16_local_heap *h, uint8_t *segment, uint32_t segment_bytes, uint16_t selector,
                        uint16_t start, uint16_t end);
uint16_t w16_local_alloc(struct w16_local_heap *h, uint16_t flags, uint32_t bytes);
uint16_t w16_local_free(struct w16_local_heap *h, uint16_t handle);          /* 0 or the handle */
uint16_t w16_local_realloc(struct w16_local_heap *h, uint16_t handle, uint32_t bytes, uint16_t flags);
uint16_t w16_local_lock(struct w16_local_heap *h, uint16_t handle);          /* near pointer or 0 */
bool w16_local_unlock(struct w16_local_heap *h, uint16_t handle);            /* true while locked */
uint16_t w16_local_size(const struct w16_local_heap *h, uint16_t handle);
uint16_t w16_local_flags(const struct w16_local_heap *h, uint16_t handle);
uint16_t w16_local_handle(const struct w16_local_heap *h, uint16_t address);
uint16_t w16_local_compact(struct w16_local_heap *h, uint32_t wanted);       /* largest free block */
uint16_t w16_local_count_free(const struct w16_local_heap *h);
uint32_t w16_local_set_notify(struct w16_local_heap *h, uint32_t proc);      /* LocalNotify: old proc */
bool w16_local_check(const struct w16_local_heap *h);                        /* invariants (tests) */

#define W16_ATOM_TABLE_DEFAULT 37u    /* InitAtomTable default bucket count */
uint32_t w16_atom_init(struct w16_local_heap *h, uint16_t buckets);           /* sets INSTANCEDATA 08h */
uint16_t w16_atom_add(struct w16_local_heap *h, const char *name);
uint16_t w16_atom_find(const struct w16_local_heap *h, const char *name);
uint16_t w16_atom_delete(struct w16_local_heap *h, uint16_t atom);           /* 0 or the atom */
uint32_t w16_atom_name(const struct w16_local_heap *h, uint16_t atom, char *buffer, uint32_t bytes);

/* ---- stubs and MakeProcInstance thunks (thunk16.c; P4 transitions) ---- */
#define W16_STUB_INITIAL 1024u
struct w16_stub_table {
    struct w16_global_heap *heap;
    uint16_t handle, selector;          /* the host-owned stub code segment */
    uint32_t count, capacity;
    struct w16_stub_entry *entries;     /* capacity entries, metadata memory */
    uint32_t refused_ordinal_calls;
};
uint32_t w16_stubs_init(struct w16_stub_table *t, struct w16_global_heap *heap);
void w16_stubs_destroy(struct w16_stub_table *t);
uint32_t w16_stubs_bind(struct w16_stub_table *t, uint16_t module_index, const struct w16_export *e, uint32_t *farptr);
/* An import nothing exports: a stub whose call is the named undefined-dynalink fault. */
uint32_t w16_stubs_bind_undefined(struct w16_stub_table *t, uint16_t module_index, uint16_t ordinal, uint32_t *farptr);
/* An INT F0h #GP event at CS:IP: the stub index, or -1 when CS:IP is no stub. */
int32_t w16_stubs_lookup(const struct w16_stub_table *t, uint16_t cs, uint16_t ip);
uint32_t w16_stubs_return_address(const struct w16_stub_table *t);
uint32_t w16_exports_check(const struct w16_export *exports, uint32_t count, uint32_t *bad_index);
const struct w16_export *w16_exports_find(const struct w16_export *exports, uint32_t count, uint16_t ordinal,
                                          const char *name, uint32_t name_bytes);
extern const struct w16_export w16_kernel_equates[];
extern const uint32_t w16_kernel_equate_count;

struct w16_thunk_segment {
    struct w16_global_heap *heap;
    uint16_t handle, selector, count;   /* live thunks */
    uint8_t used[W16_PROC_THUNKS_MAX / 8], freed[W16_PROC_THUNKS_MAX / 8];
};
uint32_t w16_thunks_init(struct w16_thunk_segment *s, struct w16_global_heap *heap, uint16_t owner);
uint32_t w16_thunk_make(struct w16_thunk_segment *s, uint32_t proc, uint16_t instance, bool library, uint32_t *thunk);
uint32_t w16_thunk_free(struct w16_thunk_segment *s, uint32_t thunk);
bool w16_thunk_stale(const struct w16_thunk_segment *s, uint16_t cs, uint16_t ip);
void w16_thunks_destroy(struct w16_thunk_segment *s);

/* ---- NE modules (ldr16.c; contract §5, P4) ---- */
#define W16_MODULE_NAME 9u
#define W16_MODULE_PATH 128u
#define W16_LDR_ALLOW_SELFLOAD 0x01u
#define W16_LDR_ALLOW_USE32 0x02u
#define W16_LDR_ALLOW_OSFIXUP 0x04u   /* NE_POLICY_OSFIXUP: x87 emulator fixups recorded, not applied */
/* Loader-wide (struct w16_loader.dynalink): bind unresolved imports to
 * undefined-dynalink stubs as Windows 3.x/9x do, instead of refusing the
 * load. The production host sets it; the census/parser default refuses. */
#define W16_LDR_UNDEFINED_DYNALINK 0x04u
enum w16_module_state { W16_MOD_FREE = 0, W16_MOD_LOADING, W16_MOD_READY, W16_MOD_SELFLOAD };
enum w16_segment_state { W16_SEG_ABSENT = 0, W16_SEG_LOADED, W16_SEG_DISCARDED };
struct w16_builtin { const char *name; const struct w16_export *exports; uint32_t count; };
struct w16_module {
    uint8_t state, data_model, library, selfload;
    uint16_t handle, usage, instances, dgroup;  /* module DB handle; DGROUP segment number */
    char name[W16_MODULE_NAME];
    char path[W16_MODULE_PATH];
    const uint8_t *bytes; uint32_t size;        /* immutable snapshot, kept by the caller */
    struct ne_image *image;                     /* metadata memory */
    uint16_t seg_handle[NE_MAX_SEGMENTS], seg_selector[NE_MAX_SEGMENTS];
    uint8_t seg_state[NE_MAX_SEGMENTS];
    uint16_t *bindings;                         /* per import module: 0x8000|builtin or module slot + 1 */
    uint32_t policy;                            /* NE_POLICY_* the module was admitted with */
    uint16_t instance[W16_TASKS_MAX];           /* DGROUP handles of live instances; [0] the segment's */
    uint16_t *res_handle, *res_usage;           /* per resource (image->resource_count, at least one); fx-pointprint c31: sized by the module */
    /* fx-inst-win16: offsets of the Windows module database tables (Wine
     * 10.0 build_module), kept here so a guest edit of the database header
     * never moves what the loader reads; the self-loaded DGROUP handed to
     * the first task. */
    uint16_t db_segtab, db_modtab, db_bytes;
    uint8_t selfload_instance;
    uint8_t first_instance_taken;               /* fx-inst-win16: the module's own DGROUP went to the first task */
};
struct w16_load_error {
    uint32_t error;                             /* Win32 error */
    uint32_t rule;                              /* enum ne_rule when the NE plan refused */
    uint16_t module_index, ordinal, segment;    /* for import-unresolved */
    char module[W16_MODULE_NAME], name[W16_EXPORT_NAME_MAX];
};
typedef uint32_t (*w16_open_fn)(void *cookie, const char *module, const uint8_t **bytes, uint32_t *size,
                                char *path, uint32_t path_bytes);
struct w16_loader {
    struct w16_global_heap *heap;
    struct w16_stub_table *stubs;
    const struct w16_builtin *builtins; uint32_t builtin_count;
    w16_open_fn open; void *open_cookie;        /* finds a DLL by module name (f5-05 search order) */
    struct w16_module modules[W16_MODULES_MAX];
    struct ne_workspace *work;                  /* metadata memory, one per loader */
    uint32_t depth;
    uint8_t releasing[W16_MODULES_MAX];         /* appended: members being collected or rolled back */
    uint32_t born[W16_MODULES_MAX];             /* appended: creation sequence of each slot */
    uint32_t births;                            /* appended: next creation sequence (from 1) */
    /* appended: called for every module the loader frees on a release (its
     * last use gone, or its import cycle collected), before its imports are
     * released and before it is destroyed: the host runs WEP and drops its
     * own per-module state. Not called by a failed load's rollback. */
    void (*retire)(void *cookie, uint32_t slot);
    void *retire_cookie;
    uint32_t dynalink;                          /* appended (fx-bc-w16c): W16_LDR_UNDEFINED_DYNALINK or 0 */
    uint32_t undefined_imports;                 /* appended: imports bound to undefined-dynalink stubs */
};
uint32_t w16_ldr_init(struct w16_loader *l, struct w16_global_heap *heap, struct w16_stub_table *stubs,
                      const struct w16_builtin *builtins, uint32_t builtin_count, w16_open_fn open, void *cookie);
void w16_ldr_destroy(struct w16_loader *l);
/* Instantiates an NE image (or adds a use to a module of the same name).
 * On failure nothing it allocated survives: selectors, blocks, stubs and
 * the uses it added to dependencies are rolled back. */
uint32_t w16_ldr_load(struct w16_loader *l, const uint8_t *bytes, uint32_t size, const char *path,
                      uint32_t flags, uint32_t *slot, struct w16_load_error *error);
/* Drops one use; at 0 the caller has already run WEP; frees every segment
 * and releases dependencies. Returns the remaining use count. */
uint32_t w16_ldr_release(struct w16_loader *l, uint32_t slot);
uint32_t w16_ldr_find(const struct w16_loader *l, const char *name, uint32_t *slot);
/* By module name, else by the base name of the module file (GetModuleHandle16). */
uint32_t w16_ldr_find_loaded(const struct w16_loader *l, const char *name, uint32_t *slot);
uint32_t w16_ldr_entry(const struct w16_loader *l, uint32_t slot, uint16_t ordinal, uint32_t *farptr);
uint32_t w16_ldr_proc(const struct w16_loader *l, uint32_t slot, const char *name, uint32_t *farptr);
uint32_t w16_ldr_new_instance(struct w16_loader *l, uint32_t slot, uint16_t *instance);
uint32_t w16_ldr_free_instance(struct w16_loader *l, uint32_t slot, uint16_t instance);
uint32_t w16_ldr_discard_segment(struct w16_loader *l, uint32_t slot, uint16_t segment);
uint32_t w16_ldr_reload_segment(struct w16_loader *l, uint32_t slot, uint16_t segment);
/* Entry registers per P4 (program, library, WEP target). */
uint32_t w16_entry_regs(const struct w16_loader *l, uint32_t slot, enum w16_entry_kind kind, uint16_t instance,
                        uint16_t prev_instance, uint16_t psp, struct w16_regs *regs);
/* Self-loading modules (P4, §5.2): segment 1 loaded and relocated, the
 * MyAlloc/EntryAddrProc/SetOwner pointers written; BootApp and LoadAppSeg
 * read back from the relocated header. */
uint32_t w16_ldr_selfload_entries(const struct w16_loader *l, uint32_t slot, uint32_t *boot_app,
                                  uint32_t *load_app_seg, uint32_t *exit_proc);
uint32_t w16_ldr_selfload_accept(struct w16_loader *l, uint32_t slot, uint16_t segment, uint16_t handle);
/* fx-inst-win16 (Wine 10.0 ne_segment.c NE_LoadAllSegments/NE_LoadSegment,
 * ne_module.c build_module/NE_LoadDLLs, MyAlloc/EntryAddrProc/
 * PatchCodeHandle): the self-loader allocates segments 2..n itself and
 * stores their handles in the module database's segment table. `adopt`
 * takes one such block for a segment (live, owned by the module or by
 * `task_owner`, of the segment's type and size, not another segment's) and
 * makes the module its owner; `complete` turns a fully adopted module
 * READY. db_segment reads/writes a 10-byte segment entry; db_entry is
 * EntryAddrProc on the database. W16_BUILTIN_HANDLE + index is the module
 * handle of a builtin (GetModuleHandle, module-reference table). */
#define W16_BUILTIN_HANDLE 0xff00u
#define W16_NE_SEG_ALLOCATED 0x0002u
#define W16_NE_SEG_LOADED 0x0004u
uint32_t w16_ldr_selfload_adopt(struct w16_loader *l, uint32_t slot, uint16_t segment, uint16_t handle, uint16_t task_owner);
uint32_t w16_ldr_selfload_complete(struct w16_loader *l, uint32_t slot);
uint32_t w16_ldr_db_segment(struct w16_loader *l, uint32_t slot, uint16_t segment, uint16_t *handle, uint16_t *flags,
                            int write);
uint32_t w16_ldr_db_entry(const struct w16_loader *l, uint32_t slot, uint16_t ordinal, uint32_t *farptr);
uint32_t w16_ldr_db_sync(struct w16_loader *l, uint32_t slot);
uint32_t w16_ldr_patch_prologs(struct w16_loader *l, uint32_t slot, uint16_t segment); /* PatchCodeHandle */
/* Resources (FindResource/LoadResource/LockResource/FreeResource/SizeofResource). */
uint32_t w16_res_find(const struct w16_loader *l, uint32_t slot, uint32_t type, const char *type_name,
                      uint32_t name, const char *name_text, uint16_t *hrsrc);
uint32_t w16_res_size(const struct w16_loader *l, uint32_t slot, uint16_t hrsrc);
uint32_t w16_res_locate(const struct w16_loader *l, uint32_t slot, uint16_t hrsrc, uint32_t *file_offset, uint32_t *bytes);
uint32_t w16_res_load(struct w16_loader *l, uint32_t slot, uint16_t hrsrc, uint16_t *handle);
uint32_t w16_res_lock(struct w16_loader *l, uint32_t slot, uint16_t handle, uint32_t *farptr); /* reloads if discarded */
uint32_t w16_res_free(struct w16_loader *l, uint32_t slot, uint16_t handle);
#endif
