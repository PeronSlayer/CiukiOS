/* SPDX-License-Identifier: MIT
 * f5-19b: the P1 descriptor validator, one header-only unit shared by the
 * kernel (W32_LDT SET, RUN frame checks) and the host mock backend, so both
 * apply the same table (win16-subsystem-contract.md P1 "Descriptor states",
 * "RUN entry"). Encoding per Intel SDM Vol. 3A 3.4.5 (segment descriptors)
 * and 5.5 (privilege levels). No kernel dependency: the mapping question is
 * answered by the caller's callback. */
#ifndef CIUKI_WIN16_DESC16_H
#define CIUKI_WIN16_DESC16_H
#include <stdbool.h>
#include <stdint.h>

#define W16_DESC_ERROR_NOT_SUPPORTED 50u   /* D/B = 1 */
#define W16_DESC_ERROR_INVALID 87u

/* Raw descriptor fields (low = bytes 0-3, high = bytes 4-7). */
static inline uint32_t w16_desc_base(uint32_t low, uint32_t high)
{
    return (low >> 16) | ((high & 0xffu) << 16) | (high & 0xff000000u);
}
static inline uint32_t w16_desc_limit_raw(uint32_t low, uint32_t high)
{
    return (low & 0xffffu) | (high & 0xf0000u);
}
static inline uint32_t w16_desc_limit_bytes(uint32_t low, uint32_t high)
{
    uint32_t limit = w16_desc_limit_raw(low, high);
    return (high & 0x800000u) ? (limit << 12) | 0xfffu : limit;
}
static inline unsigned w16_desc_type(uint32_t high) { return (high >> 8) & 0xfu; }
static inline bool w16_desc_present(uint32_t high) { return (high >> 15) & 1u; }
static inline bool w16_desc_system(uint32_t high) { return !((high >> 12) & 1u); }
static inline unsigned w16_desc_dpl(uint32_t high) { return (high >> 13) & 3u; }
static inline bool w16_desc_big(uint32_t high) { return (high >> 22) & 1u; }
static inline bool w16_desc_long(uint32_t high) { return (high >> 21) & 1u; }
static inline bool w16_desc_granular(uint32_t high) { return (high >> 23) & 1u; }
#define W16_DESC_PAGE 4096u
static inline bool w16_desc_code(uint32_t high) { return (w16_desc_type(high) & 8u) != 0; }
static inline bool w16_desc_conforming(uint32_t high) { return (w16_desc_type(high) & 0xcu) == 0xcu; }
static inline bool w16_desc_expand_down(uint32_t high) { return (w16_desc_type(high) & 0xcu) == 4u; }
static inline bool w16_desc_writable_data(uint32_t high)
{
    return !w16_desc_code(high) && (w16_desc_type(high) & 2u);
}
static inline bool w16_desc_readable_code(uint32_t high)
{
    return w16_desc_code(high) && (w16_desc_type(high) & 2u);
}
/* Builds the two words of a 16-bit descriptor: `type` is the 4-bit type
 * field, DPL 3, S=1, P as given, D/B=0, L=0, G chosen so the limit fits. */
static inline void w16_desc_build(uint32_t base, uint32_t bytes, unsigned type,
                                  bool present, uint32_t *low, uint32_t *high)
{
    uint32_t limit = bytes ? bytes - 1u : 0u, g = 0;
    if (limit > 0xfffffu) { limit >>= 12; g = 1; }
    *low = (base << 16) | (limit & 0xffffu);
    *high = (base & 0xff000000u) | ((base >> 16) & 0xffu) | (limit & 0xf0000u) |
            ((type & 0xfu) << 8) | (1u << 12) | (3u << 13) |
            ((present ? 1u : 0u) << 15) | (g << 23);
}

/* Linear bytes a loadable descriptor covers, with granularity and the
 * expand direction applied. Returns false when the range is empty. */
static inline bool w16_desc_extent(uint32_t low, uint32_t high, uint32_t *start, uint32_t *bytes)
{
    uint32_t base = w16_desc_base(low, high), limit = w16_desc_limit_bytes(low, high);
    if (w16_desc_expand_down(high)) {
        /* D/B = 0: valid offsets are limit + 1 .. FFFFh (SDM 3.4.5). */
        uint32_t top = w16_desc_big(high) ? UINT32_MAX : 0xffffu;
        if (limit >= top || base > UINT32_MAX - limit - 1u) return false;
        *start = base + limit + 1u; *bytes = top - limit;
    } else {
        *start = base; *bytes = limit + 1u;
    }
    return *bytes != 0 && *start + (*bytes - 1u) >= *start; /* no 32-bit wrap */
}

typedef bool (*w16_desc_mapped_fn)(void *cookie, uint32_t start, uint32_t bytes, bool write);
/* The SET rule of P1. ABI v2 accepts D/B=1. Returns 0 or 87. A P=0 placeholder must
 * still be S=1, DPL 3; it covers nothing and its extent is not checked. */
static inline uint32_t w16_desc_check(uint32_t low, uint32_t high, uint32_t window_low,
                                      uint32_t window_high, w16_desc_mapped_fn mapped, void *cookie)
{
    if (w16_desc_system(high) || w16_desc_dpl(high) != 3u) return W16_DESC_ERROR_INVALID;
    if (!w16_desc_present(high)) return 0;
    /* f5-19e: D/B is valid for owned protected-mode segments. */
    if (w16_desc_long(high) || w16_desc_conforming(high)) return W16_DESC_ERROR_INVALID;
    uint32_t start, bytes;
    if (!w16_desc_extent(low, high, &start, &bytes)) return W16_DESC_ERROR_INVALID;
    if (start < window_low || start > window_high - 1u || bytes > window_high - start)
        return W16_DESC_ERROR_INVALID;
    /* fx-bc-w16c: the page at the base must be mapped; the rest of the
     * extent need not be. Windows 3.x/9x DPMI never checks a limit against
     * the backing memory: Watcom's Win386 supervisor presets 64 KiB alias
     * selectors over the tail of its block and maps its whole heap through
     * one flat 4 GiB selector (OW 1.9 bld/win386/c/windpmi.c,
     * InitSelectorCache/InitFlatAddrSpace), and Windows gives each tile of a
     * huge block the remaining size (Wine selector.c). Paging protects every
     * page; an access to an unmapped page ends RUN with a #PF event. The
     * window rule above still bounds the extent to the application space. */
    uint32_t first = W16_DESC_PAGE - (start & (W16_DESC_PAGE - 1u));
    if (mapped && !mapped(cookie, start, bytes < first ? bytes : first, w16_desc_writable_data(high)))
        return W16_DESC_ERROR_INVALID;
    return 0;
}

/* RUN entry/resume frame rules (P1 "RUN entry"). The caller supplies a
 * lookup from a selector to its live descriptor words; a selector outside
 * the LDT, not TI=1 or not RPL 3 fails the lookup. */
typedef bool (*w16_desc_lookup_fn)(void *cookie, uint16_t selector, uint32_t *low, uint32_t *high);
static inline bool w16_desc_selector_ldt3(uint16_t selector) { return (selector & 7u) == 7u; }
static inline bool w16_frame_code_ok(uint16_t cs, uint32_t eip, w16_desc_lookup_fn lookup, void *cookie)
{
    uint32_t low, high;
    if (!w16_desc_selector_ldt3(cs) || !lookup(cookie, cs, &low, &high)) return false;
    if (!w16_desc_present(high) || w16_desc_system(high) || w16_desc_dpl(high) != 3u ||
        !w16_desc_code(high) || w16_desc_conforming(high) || w16_desc_long(high)) return false;
    return (w16_desc_big(high) || eip <= 0xffffu) && eip <= w16_desc_limit_bytes(low, high);
}
static inline bool w16_frame_stack_ok(uint16_t ss, uint32_t esp, w16_desc_lookup_fn lookup, void *cookie)
{
    uint32_t low, high;
    if (!w16_desc_selector_ldt3(ss) || !lookup(cookie, ss, &low, &high)) return false;
    if (!w16_desc_present(high) || w16_desc_system(high) || w16_desc_dpl(high) != 3u ||
        w16_desc_code(high) || !w16_desc_writable_data(high) || w16_desc_long(high)) return false;
    uint32_t sp = w16_desc_big(high) ? esp : esp & 0xffffu;
    uint32_t limit = w16_desc_limit_bytes(low, high);
    return w16_desc_expand_down(high) ? (sp > limit) : (sp <= limit);
}
/* DS/ES/FS/GS: null or a loadable (present, readable, DPL 3) LDT selector.
 * fx-inst-win16: of any RPL. A data-segment load checks max(CPL, RPL) <=
 * DPL (Intel SDM Vol. 3A 5.7, "Privilege Level Checking When Accessing Data
 * Segments"), which RPL 0-3 all pass for DPL 3; Windows moveable global
 * handles are the selector minus one (RPL 2; Wine 10.0 krnl386.exe16/
 * global.c GLOBAL_CreateBlock) and programs load them into DS/ES. The
 * entry is looked up through its RPL 3 selector. */
static inline bool w16_frame_data_ok(uint16_t selector, w16_desc_lookup_fn lookup, void *cookie)
{
    uint32_t low, high;
    if ((selector & ~3u) == 0) return true;
    if (!(selector & 4u) || !lookup(cookie, (uint16_t)(selector | 3u), &low, &high)) return false;
    if (!w16_desc_present(high) || w16_desc_system(high) || w16_desc_dpl(high) != 3u) return false;
    return !w16_desc_code(high) || w16_desc_readable_code(high);
}
#endif
