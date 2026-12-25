/* SPDX-License-Identifier: MIT
 * CiukiOS: independent kernel decoder of the Trident Blade XP command-DMA
 * scene grammar (BladeXP 9910, CyberBlade XPAi1 8820), fx-tridentxp round 2.
 * Grammar and evidence: docs/design/trident-blade-3d-commands.md ("XP
 * engine"). No FP, no client authority: the binding comes from the display
 * owner. A stream verifies whole or not at all; no pointer is retained. */
#ifndef CIUKI_HISTORICAL_TRIDENT_XP_VERIFY_H
#define CIUKI_HISTORICAL_TRIDENT_XP_VERIFY_H
#include <stdint.h>
#include "trident_verify.h"

#define GPUHIST_TRIDENT_XP_MAX_WORDS 16384u

static inline int gpuhist_trident_xp_engine(unsigned device)
{
    return device == 0x9910 || device == 0x8820;
}
/* Length in dwords of the record at words[0], or a negative errno. */
int gpuhist_trident_xp_record_words(const struct gpuhist_trident_binding *,
                                    const uint32_t *words, unsigned left);
/* 0 when every record of the stream is valid for the binding; -EINVAL (or
 * -EOPNOTSUPP for a binding of another engine) refuses the whole stream. */
int gpuhist_trident_xp_verify(const struct gpuhist_trident_binding *,
                              const uint32_t *words, unsigned count);
#endif
