/* SPDX-License-Identifier: MIT
 * fx-nv30 round 3: the CiukiOS pushbuffer verifier for NV30/NV40 channels
 * (docs/design/f7-family-nvidia-nv30.md section 15; fx-gpuplat decision D5:
 * a family whose upstream kernel has no command verifier gets one built from
 * the upstream method definitions).
 *
 * Linux 6.1.100 nouveau_gem_ioctl_pushbuf (nouveau_gem.c:719-945) validates
 * the buffer list and applies relocations, then makes the GPU CALL (NV25+)
 * or JMP straight into the client's push buffer: on pre-NV50 boards every
 * channel's VRAM context DMA covers [0, ram_user) and the GART one the whole
 * aperture (nouveau_chan.c:405-445), so an unverified client can make PGRAPH
 * read or write any VRAM, including other clients' buffers and the owner's
 * scanout. This verifier runs on the kernel's own copy of every pushed range
 * after the relocations are applied and before anything is queued; the GPU
 * then executes that verified copy, never the client's memory.
 *
 * Every word is either a method header or method data. Admitted: NV04 method
 * headers (incrementing and non-incrementing) and, as the last two words of
 * a range, the kernel's suffix (RET on NV25+). Refused: jumps, calls, returns
 * elsewhere, subchannel/FIFO methods 0x0004-0x00fc (reference counter,
 * semaphores), binding an object the channel does not own or of a class
 * without rules here, and any method outside the class group's table in
 * methods.h (generated from the Mesa 21.3.9 rnndb headers by
 * gen_methods.py). Methods with memory effects are checked when they take
 * effect: context-DMA methods name one of the channel's DMA objects; draws,
 * clears, M2MF and SIFM operations, fences, queries and notifies may only
 * reach memory inside a buffer of the same submission (or inside a notifier
 * object's own range).
 *
 * The state the hardware keeps between submissions (bound subchannels, the
 * 3D/M2MF/SIFM/surface registers) is shadowed per channel; a refused
 * submission leaves the shadow and the hardware as they were at its last
 * sync point (see nv61_vfy_reader), or untouched when it had none. All storage is
 * in struct nv61_vfy (allocate it on the heap; never on the kernel stack). */
#ifndef CIUKI_NV61_VERIFY_H
#define CIUKI_NV61_VERIFY_H
#ifndef CIUKI_LINUXDRM_LINUX_H   /* the module side has the kernel's uintN_t (ciuki_linuxdrm.h) */
#include <stdint.h>
#endif

#define NV61_VFY_MAX_OBJECTS 24
#define NV61_VFY_MAX_DMAS 16
/* Round 7: the texture units the verifier checks (upstream's 16 fragment
 * samplers, nv30_screen.c:399-401; owner correction "trust the hardware"). */
#define NV61_VFY_TEX_UNITS 16u
#define NV61_VFY_VRAM 1u
#define NV61_VFY_GART 2u
/* Round 4 review: the value a shadow register takes when the object it
 * named is freed (nv61_vfy_remove); never a valid handle. */
#define NV61_VFY_POISON 0xffffffffu

/* A buffer of the submission: its placement after validation (domain and
 * GPU offset within that domain) and size. */
struct nv61_vfy_buffer {
    uint32_t domain;
    uint64_t offset, size;
};
/* Reads GPU memory as the GPU will see it (the kernel's own view: VRAM
 * through the owner's mapping, GART through the pages it bound). Used for
 * the fragment program scan and for index data in memory. Returns 0.
 *
 * Memory the GPU reads at a draw may be written by commands earlier in the
 * same submission (upstream uploads fragment programs and index data with
 * M2MF copies, nouveau_buffer.c), so before such a read the verifier calls
 * sync: the kernel executes every verified word before (range, word) - word
 * is the index of the method header that holds the draw - and waits until
 * the GPU is idle. The shadow is committed at that point, so a refusal later
 * in the submission leaves the shadow equal to what the GPU executed. sync
 * may be NULL when nothing can have run yet (then the read sees memory as
 * the submission found it). */
struct nv61_vfy_reader {
    void *ctx;
    /* 0 or an error (the submission is refused). Round 10 (design 22.2):
     * -11 (EAGAIN) means the reader moved the object to read it (VRAM above
     * BAR1, nouveau's CPU access rule): the submission returns -11 at once,
     * not counted as refused, and its client restarts it. */
    int (*read)(void *ctx, uint32_t domain, uint64_t address, void *out, uint32_t bytes);
    int (*sync)(void *ctx, uint32_t range, uint32_t word);
    /* Round 4 (lead decision 3; design section 16.5): kernel-owned copies of
     * the fragment programs the draws fetch. own_begin starts a copy;
     * own_append adds the next 16 bytes exactly as the scan read them
     * (instructions and their inline constants), so the copy is what was
     * checked; own_end completes it for the draw burst whose header is word
     * `word` of range `range` on 3D subchannel `subc`: the kernel places
     * the copy where one of the channel's whole DMA objects reaches it,
     * takes the selector naming that object among dma0 (DMA_TEXTURE0) and
     * dma1 (DMA_TEXTURE1), and makes FP_ACTIVE_PROGRAM name the copy before
     * the burst, so the GPU never fetches the client's program. 0 or an
     * error (the submission is refused). All three NULL: the GPU fetches the
     * client's memory (section 15.1 limit 1). */
    int (*own_begin)(void *ctx);
    int (*own_append)(void *ctx, const uint32_t w[4]);
    int (*own_end)(void *ctx, uint32_t range, uint32_t word, uint32_t subc, uint32_t dma0, uint32_t dma1);
    /* Round 5 (round-4 lead decision 3, its second half; design section
     * 17.1): kernel-owned copies of the index data VB_INDEX_BATCH fetches.
     * idx_area gives the channel's index area: its domain, GPU address and
     * size (created at its first use and never moved while the channel
     * lives, because the GPU's IDXBUF_OFFSET keeps naming it between
     * submissions). rewrite replaces data word `word` of range `range` in
     * the kernel's copy of the stream with `value`; that word has not been
     * executed yet (it belongs to the burst being checked or a later one).
     * idx_copy writes `bytes` of index data, exactly as the scan read them,
     * at byte `at` of the area. With the three set, the client's
     * IDXBUF_OFFSET is rewritten to the area, its IDXBUF_FORMAT DMA bit to
     * the DMA_VTXBUF slot that names the channel's whole DMA object of the
     * area's domain, and every VB_INDEX_BATCH word to its copy in the area
     * (the burst's sync has waited for the GPU to be idle, so the area is
     * free again at each drawing burst). All three NULL: the GPU fetches the
     * client's index buffer (section 15.1 limit 1). */
    int (*idx_area)(void *ctx, uint32_t *domain, uint64_t *address, uint32_t *bytes);
    int (*rewrite)(void *ctx, uint32_t range, uint32_t word, uint32_t value);
    int (*idx_copy)(void *ctx, uint32_t at, const void *data, uint32_t bytes);
};
struct nv61_vfy_fault {
    int error;          /* -EINVAL malformed stream, -EACCES refused access */
    uint32_t range, word, subc, oclass, mthd, data;
    const char *rule;
};
struct nv61_vfy_stats {
    uint64_t words, methods, binds, launches, ranges, refused, syncs;
    uint64_t owned_programs;   /* round 4: fragment programs fetched from a kernel copy */
    uint64_t owned_indices;    /* round 5: VB_INDEX_BATCH words fetched from the kernel's index area */
    uint64_t restarts;         /* round 10: submissions answered -EAGAIN (an object moved below BAR1) */
};
struct nv61_vfy_object {
    uint32_t handle, oclass;
    /* Surfaces keep their compact layout; DDX objects use method/4 up to
     * 0x4fc. IFC data is consumed, not stored; 0x4fc tracks its word cursor. */
    uint32_t reg[0x500 / 4];
};
struct nv61_vfy_dma {
    uint32_t handle, domain;
    uint8_t whole;      /* the channel's VRAM/GART DMA object: offsets are GPU addresses */
    uint64_t start, limit;
};
struct nv61_vfy_state {
    uint32_t subc_handle[8], subc_class[8];
    /* The objects whose registers r3d, m2mf and sifm hold (one of each per
     * channel, as the nv30 Gallium driver creates them; 0: none bound yet). */
    uint32_t obj3d, objm2mf, objsifm;
    uint8_t has3d, hasm2mf, hassifm;
    /* Round 4 review: one SURFACE_2D and one SURFACE_SWZ object per channel
     * (NV61_VFY_POISON once freed: the group is retired). */
    uint32_t objsurf2d, objswz;
    uint8_t hassurf2d, hasswz;
    uint32_t ddx_object[8]; /* singleton groups, POISON after deletion */
    uint32_t r3d[0x2000 / 4];
    uint32_t m2mf[0x400 / 4];
    uint32_t sifm[0x420 / 4];
    uint32_t prim, max_index;
    /* Round 5: what the GPU holds after the kernel's rewrites (idx_area):
     * idxown, its IDXBUF_OFFSET names the channel's index area; idxfmt, its
     * IDXBUF_FORMAT DMA bit is the kernel's idxsel (0 DMA_VTXBUF0, 1
     * DMA_VTXBUF1). The client's own values stay in r3d (the scan reads the
     * client's index buffer through them). */
    uint8_t idxown, idxfmt, idxsel;
    struct nv61_vfy_object objects[NV61_VFY_MAX_OBJECTS];
    uint32_t nobjects;
};
struct nv61_vfy {
    uint32_t chipset;
    uint32_t suffix0, suffix1;  /* the kernel suffix of every range (nouveau_gem.c:932-943) */
    struct nv61_vfy_dma dmas[NV61_VFY_MAX_DMAS];
    uint32_t ndmas;
    struct nv61_vfy_state live, work;
    struct nv61_vfy_stats stats;
};
struct nv61_vfy_range {
    const uint32_t *words;
    uint32_t count;
};

void nv61_vfy_init(struct nv61_vfy *, uint32_t chipset);
/* The channel's objects as the kernel created them (GROBJ_ALLOC,
 * NOTIFIEROBJ_ALLOC, the channel's own VRAM/GART DMA objects); 0 or -ENOSPC. */
int nv61_vfy_add_object(struct nv61_vfy *, uint32_t handle, uint32_t oclass);
int nv61_vfy_add_dma(struct nv61_vfy *, uint32_t handle, uint32_t domain, int whole, uint64_t start,
                     uint64_t limit);
/* GPUOBJ_FREE: the handle is no longer the channel's; a subchannel still
 * bound to it is unbound in the shadow (the next use must bind again), every
 * register naming it is poisoned (its next use must send the method again),
 * and a freed 3D/M2MF/SIFM object retires its group on the channel. The
 * handle NV61_VFY_POISON is refused by add_object and add_dma. */
void nv61_vfy_remove(struct nv61_vfy *, uint32_t handle);
/* Verifies the ranges of one submission in order; 0 commits the shadow. */
int nv61_vfy_submit(struct nv61_vfy *, const struct nv61_vfy_buffer *, uint32_t nbuffers,
                    const struct nv61_vfy_range *, uint32_t nranges, const struct nv61_vfy_reader *,
                    struct nv61_vfy_fault *);
#endif
