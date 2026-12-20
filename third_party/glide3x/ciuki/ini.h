/* SPDX-License-Identifier: MIT
 * Private platform boundary of the original Voodoo Graphics/2 INI parser.
 * Parsed state owns its text and all nodes. No process or device pointer is
 * retained by the parser. Callers serialize operations on one instance;
 * separate instances share no mutable state (including tokenization/stack).
 * Hardware callbacks must enforce the DAC remap/reset/idle transaction. */
#ifndef CIUKI_GLIDE_INI_H
#define CIUKI_GLIDE_INI_H
#include <stddef.h>
#include <stdint.h>
struct cg_ini;
struct cg_ini_memory {
    void *ctx;
    void *(*alloc)(void *, size_t);
    void (*free)(void *, void *);
};
struct cg_ini_dac {
    void *ctx;
    int (*read)(void *, unsigned address, uint32_t *value);
    int (*write)(void *, unsigned address, uint32_t value);
};
/* Resource bounds, not truncation: larger input/allocation fails atomically.
 * The upstream documented 256-command sequences fit these bounds. */
#define CG_INI_MAX_TEXT (1024u * 1024u)
#define CG_INI_MAX_MEMORY (16u * 1024u * 1024u)
/* sst1 != 0 selects original [CFG]/upper-case names; 0 selects original
 * cvg [VOODOO2]/lower-case names. *out is NULL on every failure. */
int cg_ini_parse(const struct cg_ini_memory *, int sst1, const char *, size_t, struct cg_ini **out);
void cg_ini_destroy(struct cg_ini *);
/* File fallback only: caller applies process environment/registry first.
 * Returned storage remains valid until destroy. First duplicate wins, as
 * the original list search. */
const char *cg_ini_get(const struct cg_ini *, const char *name);
/* Immutable original input, for the copied kernel configuration request. */
const char *cg_ini_source(const struct cg_ini *, size_t *bytes);
int cg_ini_has_dac(const struct cg_ini *);
/* The complete original detect search and six-operation interpreter.
 * A read-check mismatch returns -19; callback errors retain their errno.
 * Successful sequences preserve the original cross-call stack semantics;
 * failed sequences restore their prior stack before a possible detect retry.
 * No selected DAC after a failed detect. */
int cg_ini_detect(struct cg_ini *, const struct cg_ini_dac *);
enum cg_ini_program { CG_INI_VIDEO, CG_INI_MEMCLOCK, CG_INI_VIDEOMODE };
/* VIDEO keys: width,height,refresh,video16; MEMCLOCK: MHz in width;
 * VIDEOMODE: video16 in width. Missing key/selection is -19. */
int cg_ini_run(struct cg_ini *, const struct cg_ini_dac *, enum cg_ini_program,
               unsigned width, unsigned height, unsigned refresh, unsigned video16);
const char *cg_ini_manufacturer(const struct cg_ini *);
const char *cg_ini_device(const struct cg_ini *);
/* Kernel-owned register interface. No client address is accepted. The
 * original DAC transactions bracket remapping/reset/refresh and use these
 * checked callbacks for every access. An error suppresses later accesses;
 * the owner must then perform its relay-safe fault exit, never resume it. */
struct cg_ini_hardware {
    void *ctx;
    int (*read)(void *, unsigned offset, uint32_t *);
    int (*write)(void *, unsigned offset, uint32_t);
    int (*config_read)(void *, unsigned offset, uint32_t *);
    int (*config_write)(void *, unsigned offset, uint32_t);
    int (*idle)(void *);
    /* Optional monotonic microseconds. The kernel supplies this to retain
     * its 500 ms settling deadline in addition to the original read cap. */
    uint64_t (*now)(void *);
};
int cg_ini_hardware_detect(struct cg_ini *, const struct cg_ini_hardware *);
/* Complete original built-in ICS/ATT/TI search, without a custom file.
 * Output is the original SST_FBI_DACTYPE (ATT=0, ICS=1, TI=2), published
 * only after successful detection and register restoration. */
int cg_ini_hardware_default_detect(int sst1, const struct cg_ini_hardware *, unsigned *type);
/* Integer outputs of the original host clock search. No PLL arithmetic or
 * arbitrary device address crosses this private boundary. */
struct cg_ini_clock {
    unsigned m, n, p, l, ib;
};
/* Original type ATT=0, ICS=1, TI=2. VIDEO/MEMCLOCK consume the clock;
 * VIDEOMODE consumes video16 (0 or 1). Invalid inputs touch no hardware. */
int cg_ini_hardware_default_program(int sst1, const struct cg_ini_hardware *, unsigned type,
                                    enum cg_ini_program, const struct cg_ini_clock *, unsigned video16);
int cg_ini_hardware_run(struct cg_ini *, const struct cg_ini_hardware *, enum cg_ini_program,
                        unsigned width, unsigned height, unsigned refresh, unsigned video16);
#endif
