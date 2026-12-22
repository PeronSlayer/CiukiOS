/* F2 user mappings. Provisional reservations protect voluntary allocation points.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_UADDR_H
#define CIUKI_UADDR_H
#include <ciuki/abi.h>
#include <ciuki/mm.h>
#include <ciuki/ckm_export.h>

enum ua_kind { UA_ANON, UA_IMAGE, UA_HEAP, UA_STACK, UA_GUARD, UA_TLS, UA_SHARED, UA_W32 };
/* Shared page probes never block; every split extent owns one ref.
 * ua_map_shared is supplied by the uaddr integration patch (f2-05).
 * A weak import lets the lead build before installing that out-of-scope hook;
 * surface_map fails closed while it is absent. */
struct ua_shared {
    void *object;
    void (*retain)(void *object);
    void (*release)(void *object);
    uint32_t (*page)(void *object, uint32_t index);
    /* Optional first-touch fault, originally fx-gpuplat round 4:
     * a device area whose pages its owner may revoke (ua_revoke_shared) and
     * fault in again, as Linux's VM_PFNMAP|VM_IO vmas of a DRM buffer object
     * (docs/design/gpu-platform-complete.md 13.1). With it, page() and
     * fault() may return PTE_PCD/PTE_PWT in the frame's low bits (the
     * page's memory type, vmm_cache_pte), page() may return 0 for an absent
     * page, fault() runs in the faulting thread (it may sleep), returns 0
     * with the frame or -errno (the access then faults: SIGSEGV), and the
     * revocable area is never pinned (ua_pin: -EFAULT, as get_user_pages
     * refuses VM_IO|VM_PFNMAP, Linux mm/gup.c check_vma_flags). Ordinary
     * surfaces use the same fault mechanism; uaddr recognises that built-in
     * nonblocking zero-fault callback and permits stable RAM pins. */
    int (*fault)(void *object, uint32_t index, uint32_t *frame);
};
struct memory_object;
struct ua_extent {
    uint32_t base, end, prot, maximum, owner;
    uint64_t generation;
    bool preparing; /* reserved range, backing not yet published */
    uint32_t w32_allocation, w32_allocation_protect, w32_protect, w32_state, w32_type;
    bool w32_locked;
    enum ua_kind kind;
    struct ua_extent *next;
    /* Internal AVL index and ordered-list predecessor; never ABI records. */
    struct ua_extent *previous, *left, *right, *parent;
    uint8_t height;
    struct ua_shared shared;
    struct memory_object *backing;
    uint32_t page_index;
    struct uaddr *space;
    struct ua_extent *object_next;
    uint32_t revokes;   /* fx-gpuplat round 4: ua_revoke_shared calls on this device area */
};
struct ua_pin {
    uint32_t base, end, prepared_end;
    bool mutation; /* blocks new pins while a protection transaction yields */
    bool write; /* ua_pin prepared private writable pages */
    struct task *task;
    struct ua_pin *next;
};
struct uaddr {
    struct aspace as;
    struct ua_extent *head;
    struct ua_extent *root, *last_hit;
    struct ua_pin *pins;
    uint32_t heap_base, brk, extents, arena_extents, backing;
    uint32_t peak_backing;
    void *identity;
    bool win32, closing;
    /* fx-hlplay round 3: frames of recently decommitted private Win32 pages
     * (struct ua_frame, uaddr.c), each still holding its commit charge, that
     * the next commit in this space reuses (UA_SPARE_PAGES at most). */
    void *spare;
    uint32_t spares, spares_kept, spares_reused;
    /* fx-hlplay round 4: spaces holding spares (ua_spare_trim's list) and
     * the spares given back to the memory manager under pressure. */
    struct uaddr *spare_space_next;
    bool spare_listed;
    uint32_t spares_trimmed;
    /* fx-tdfxfin Part 13 (review r1 finding 5): a display add-in's trapped
     * window (ciuki/user_trap.h, ua_trap_set), 0 bytes when none. */
    uint32_t trap_base, trap_bytes;
};
#define UA_SPARE_PAGES 64u
/* fx-hlplay round 4: the memory manager's low-water notification (the
 * ledger's pressure crossing wakes the reclaim worker, which calls this
 * first): every space's kept pages go back to the free frame list with their
 * commit charge. Task context, may be preempted; returns the pages freed. */
uint32_t ua_spare_trim(void);
/* Internal Win32 transactions: page-aligned ranges, one allocation. */
int ua_w32_change(struct uaddr *u, uint32_t base, uint32_t bytes,
                  uint32_t operation, uint32_t protect, uint32_t native, bool internal);
int ua_w32_release(struct uaddr *u, uint32_t base, bool internal);
int ua_init(struct uaddr *u, void *identity);
void ua_destroy(struct uaddr *u);
int ua_protection(uint32_t prot);
int ua_map_at(struct uaddr *u, uint32_t base, uint32_t bytes, uint32_t prot,
              uint32_t maximum, enum ua_kind kind, uint32_t owner);
int32_t ua_map_shared(struct uaddr *u, uint32_t bytes,
                       uint32_t prot, uint32_t maximum, const struct ua_shared *shared)
    __attribute__((weak));
int32_t ua_mmap(struct uaddr *u, const struct ciuki_mmap_args *args);
/* Internal object aliases; no syscall/ABI change. One source area, page aligned. */
int32_t ua_alias(struct uaddr *dst, struct uaddr *src, uint32_t base,
                 uint32_t bytes, uint32_t prot, bool private_copy);
/* #PF error semantics: only valid user accesses can demand-populate. */
int ua_fault(struct uaddr *, uint32_t address, uint32_t error);
struct vfs_file_identity;
/* Section adapter retains the C5 identity for the lifetime of these areas. */
void ua_backing_identity(struct uaddr *, uint32_t base, uint32_t bytes,
                          struct vfs_file_identity *, uint64_t generation, uint64_t page);
int ua_munmap(struct uaddr *u, uint32_t base, uint32_t bytes);
/* fx-gpuplat round 4: the pages of [base, base + bytes) that belong to the
 * device areas of `object` (ua_shared.fault set) become absent; a later
 * access faults them in again through fault(). Never waits and never
 * allocates (interrupts off for the walk, so the caller may be any thread
 * holding the owner's lock: Linux unmap_mapping_range). The pages revoked,
 * or -EINVAL. */
int ua_revoke_shared(struct uaddr *u, uint32_t base, uint32_t bytes, const void *object);
int ua_mprotect(struct uaddr *u, uint32_t base, uint32_t bytes, uint32_t prot);
int32_t ua_brk(struct uaddr *u, uint32_t end);
/* Internal release after a thread is stopped; never bypasses I/O pins. */
void ua_release_owner(struct uaddr *u, uint32_t owner);
struct ua_extent *ua_find(const struct uaddr *u, uint32_t address);
/* Containing extent, or the first following extent when address is a hole. */
struct ua_extent *ua_lower_bound(const struct uaddr *u, uint32_t address);
/* Backing ownership, not access protection; inspect while the extent is pinned. */
bool ua_extent_private(const struct ua_extent *extent);
bool ua_range(const struct uaddr *u, uint32_t address, uint32_t bytes, uint32_t prot);
int ua_pin(struct uaddr *u, struct ua_pin *pin, uint32_t base, uint32_t bytes, bool write);
void ua_unpin(struct uaddr *u, struct ua_pin *pin);
/* fx-hlplay round 2: the direct-map address of the pinned user byte at VA
 * and the number of bytes contiguous from it (to its page end or the pin
 * end); NULL when VA is outside PIN or its page is not resident. The pin
 * keeps the frame; the caller reads only while it holds the pin. */
const void *ua_pinned_view(struct uaddr *u, const struct ua_pin *pin, uint32_t va, uint32_t *bytes);
/* fx-safedisc round 8 (M1): an NT-version Win32 process's WriteProcessMemory
 * to its own PAGE_EXECUTE/PAGE_EXECUTE_READ pages. The caller has checked the
 * Win32 protection (proc/win32/system.c). ua_pin_private pins
 * [base, base+bytes) like a write pin without the extent's PROT_WRITE: every
 * page becomes a private, resident, dirty frame (a section view's page
 * through its copy-on-write credit, w32_view_private) while its PTE keeps
 * the extent's protection, so no thread ever sees the page writable and no
 * protection is changed or restored. Another task's pin on a view page that
 * still maps the section's shared frame is waited out, with no pin of the
 * range held (round 9: the transaction starts again after it), until the
 * process stops (-EINTR); a view being unmapped refuses (-EBUSY), as do a
 * locked area and private memory whose maximum protection forbids writes
 * (-EACCES). ua_pin_store writes through such a pin (no PTE_W needed).
 * Both return 0 or a negative errno; a failure writes nothing. */
int ua_pin_private(struct uaddr *u, struct ua_pin *pin, uint32_t base, uint32_t bytes);
int ua_pin_store(struct uaddr *u, const struct ua_pin *pin, uint32_t va, const void *src, uint32_t bytes);
void ua_cancel_pins(struct uaddr *u, const struct task *task);
/* fx-i915 round 9: long-lived pins of user memory, Linux mm/gup.c
 * pin_user_pages_fast(FOLL_PIN | FOLL_LONGTERM) as gem/i915_gem_userptr.c
 * takes a USERPTR object's pages (the kernel platform's user_pin,
 * drivers/video/linuxdrm/kernel.c). ua_user_pin pins `pages` pages from the
 * page-aligned BASE (WRITE: FOLL_WRITE, the range must be writable); every
 * page becomes the space's own private frame (a zero or copy-on-write frame
 * is copied first, as FOLL_PIN breaks COW) and its frame address is stored
 * in PHYS[i]. The frames stay allocated, resident and never reused (no
 * reclaim, no Win32 spare) until ua_user_unpin, also after their range is
 * unmapped or the space destroyed (a pinned page outlives its mapping until
 * unpin_user_pages). Only private object memory is pinned: a device area, a
 * shared area, an eager frame without a backing object or a hole answers
 * -EFAULT (get_user_pages refuses VM_IO|VM_PFNMAP); -ENOMEM; the waits of
 * ua_pin (-EBUSY). All or nothing. ua_user_unpin may run in any task, after
 * the space is gone. ua_user_plain: 1 when [BASE, BASE + BYTES) is memory
 * ua_user_pin accepts (I915_USERPTR_PROBE's VMA walk), 0 otherwise. */
struct ua_user_pin;
int ua_user_pin(struct uaddr *u, uint32_t base, uint32_t pages, bool write, uint32_t *phys,
                struct ua_user_pin **out);
void ua_user_unpin(struct ua_user_pin *pin);
int ua_user_plain(struct uaddr *u, uint32_t base, uint32_t bytes);
/* The memory-change notifier (Linux include/linux/mmu_notifier.h): called,
 * in the mutating task before anything changes and with no space lock held,
 * for every range whose user memory a space is about to remove or change:
 * munmap, mprotect, brk shrink, Win32 decommit/protect/release, a thread's
 * own mappings, a private-copy alias of the source range (Linux notifies
 * the COW write-protect), and the destroy (EXITING true, the whole range:
 * exit_mmap's mmu_notifier_release). IDENTITY is ua_init's. One notifier;
 * NULL removes it. Counts in ua_user_get_stats. */
typedef void (*ua_user_notifier)(void *identity, uint32_t base, uint32_t end, bool exiting);
void ua_set_user_notifier(ua_user_notifier fn);
struct ua_user_stats {
    uint32_t pins, unpins, refused, pages_pinned, pages_live, pages_orphaned, notifications;
};
void ua_user_get_stats(struct ua_user_stats *out);
/* Supervisor transfer via direct-map backing, including original RX loads. */
CKM_EXPORT int ua_read(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes);
CKM_EXPORT int ua_write(const struct uaddr *u, uint32_t dst, const void *src, uint32_t bytes);
/* Permission-checked transfers. Reserve only for the copy, without a separate
 * residency pin walk; no reservation survives the return to the caller. */
int ua_user_read(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes);
/* Optional observations only: at most 256 bytes, already-present owned RAM,
 * with user read permissions. No faults, pins, allocations or scheduling.
 * Failure leaves DST untouched; guard and accessed/dirty state are unchanged. */
int ua_user_read_resident(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes);
/* UP only, interrupts off. Mask user access for one user interval. Restore
 * the returned nonzero token at the next trap, before ordinary kernel work. */
uint32_t ua_sample_page(struct uaddr *u, uint32_t va, uint32_t restore);
/* Only for the page-aligned export directory of the fixed RX ntdll. */
uint32_t ua_sample_export_page(struct uaddr *u, uint32_t va);
int ua_user_write(const struct uaddr *u, uint32_t dst, const void *src, uint32_t bytes);
/* fx-tdfxfin Part 14 (review r2 finding 2): ua_user_read/ua_user_write
 * that on failure also store in *at the linear address of the first byte
 * they could not reach: the operand's own first byte, or the first byte of
 * the later page that is not accessible (the whole range's permissions are
 * checked first) or could not be made resident (pages are resolved in
 * ascending order). That is the address the processor's own access would
 * name in CR2 (Intel SDM Vol. 3A 4.7); vm/user_trap.c reports it so the
 * kernel resolves exactly that page. */
int ua_user_read_at(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes, uint32_t *at);
int ua_user_write_at(const struct uaddr *u, uint32_t dst, const void *src, uint32_t bytes, uint32_t *at);
/* fx-tdfxfin Part 15 (review r3 finding 2): 0 when every page of [va, va +
 * bytes) is ordinary user memory the caller may write and is resident and
 * writable now (each page resolved in ascending order, nothing copied);
 * else the error a transfer would return, with *at the first byte that
 * failed as above. A trapped window's pages fail (no extent rights).
 * Under a preemption hold, where pages are not made resident
 * (resolve_page: -EBUSY), a store checked first writes all of its bytes or
 * none; ua_user_write_at runs it before it copies (all or nothing, as the
 * processor's store, Intel SDM Vol. 3A 6.5; it therefore writes ordinary
 * memory only: vm/user_trap.c, its one caller, never stores to a window
 * through it), and vm/user_trap.c runs it on the ordinary part of a store
 * before the window part is made. */
int ua_user_write_ready(const struct uaddr *u, uint32_t va, uint32_t bytes, uint32_t *at);
/* Part 14 (review r2 finding 4): copy_from_user, copy_to_user, ua_read,
 * ua_write, ua_user_read and ua_user_write move all or nothing of a range
 * that reaches a trapped window (ua_trap_set): its ordinary runs are
 * checked whole first (an inaccessible page: -EFAULT, nothing moved), and
 * an error of the window (gone mid-copy) is -EFAULT; their other errors
 * are those of ordinary memory (ua_pin's -EBUSY/-EINTR/-ENOMEM). */
int copy_from_user(void *dst, uint32_t src, uint32_t bytes);
int copy_to_user(uint32_t dst, const void *src, uint32_t bytes);
/* fx-tdfxfin Part 13 (review r1 finding 5). A display add-in that hands a
 * process a pointer to device memory it does not map (Glide's grLfbLock
 * pointer, ciuki/user_trap.h) records that window here: page aligned,
 * inside the user range (0 or -EINVAL; 0 bytes clears it). The page faults
 * of the process's own instructions there reach the add-in's user_fault
 * hook; kernel copies of syscall buffers (transfer: ua_read/ua_write/
 * ua_user_read/ua_user_write, copy_from_user/copy_to_user, and ua_pin,
 * which skips those pages) give every page of the window the process
 * cannot access to the add-in's user_access hook
 * (display_addin_user_access, ciuki/display_addin.h) instead of failing
 * with -EFAULT, as the processor's own access would reach the device on
 * Windows 98. The record is advisory: the add-in checks its own session
 * on every access, so a stale record only refuses (-EFAULT).
 * Part 14 (review r2 finding 1): the hook polls the board for each operand,
 * so a copy that reaches the window runs with no lock held (no preemption
 * hold), where the hook's preemption points between its bounded runs take
 * effect; a copy made under a hold may reach at most USER_TRAP_ELEMENTS
 * window operands (one hold of the board, about 1 ms), and a longer one is
 * refused with -EFAULT and logged once (display_addin_user_access_refused).
 * ua_trap_overlap: whether [va, va + bytes) meets the recorded window, for
 * callers that must then copy outside their locks (proc/win32/files.c). */
CKM_EXPORT int ua_trap_set(struct uaddr *u, uint32_t base, uint32_t bytes);
bool ua_trap_overlap(const struct uaddr *u, uint32_t va, uint32_t bytes);
/* The same copies reporting progress: *done is the bytes copied before an
 * error. The ordinary runs are checked whole first, as above; an error of
 * the window after some bytes arrived (-ENODEV or -EACCES: it went away
 * mid-copy) is returned as such with *done counting them, which a caller
 * reports as a short count (Part 14: no other error does). */
int copy_from_user_part(void *dst, uint32_t src, uint32_t bytes, uint32_t *done);
int copy_to_user_part(uint32_t dst, const void *src, uint32_t bytes, uint32_t *done);
#endif
