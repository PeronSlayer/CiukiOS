/* xf86-video-intel 2.21.15 src/intel_list.h for the CiukiOS UXA composition
 * (fx-intelops round 4; PATCHES.md item U2). The upstream header is
 * included unchanged; this file, searched before upstream/src for intel.h's
 * quoted include, then redefines its three iteration macros.
 *
 * Upstream's list_for_each_entry family derives each element from the
 * iterator itself (__container_of(ptr, sample, member) computes
 * &sample->member - sample) before the iterator holds a value. Reading the
 * uninitialised iterator is undefined; clang 23 folds it to poison at the
 * kernel's -O2 and drops the first element's address computation, so the
 * first iteration dereferences address offsetof(type, field) (found by
 * tests/host/test_intel_uxa.py test_owner_on_i915: intel_mode_pre_init's
 * intel_compute_possible_clones read 0xc; the same code at the kernel's
 * exact CFLAGS reproduces it). Mesa fixed the same xorg list in
 * src/util/list.h by setting the iterator to NULL first (Mesa 21.3.9
 * src/util/list.h LIST_FOR_EACH_ENTRY, _SAFE, _SAFE_REV, _FROM,
 * _FROM_REV, lines 189-214); the macros below are upstream's with that
 * initialisation, nothing else changed. SPDX-License-Identifier: MIT */
#ifndef CIUKI_UXA_INTEL_LIST_H
#define CIUKI_UXA_INTEL_LIST_H
#include_next "intel_list.h"

#if XORG_VERSION_CURRENT < XORG_VERSION_NUMERIC(1,9,0,0,0) || XORG_VERSION_CURRENT >= XORG_VERSION_NUMERIC(1,11,99,903,0)
#undef list_for_each_entry
#undef list_for_each_entry_reverse
#undef list_for_each_entry_safe
#define list_for_each_entry(pos, head, member)				\
    for (pos = NULL, pos = __container_of((head)->next, pos, member);	\
	 &pos->member != (head);					\
	 pos = __container_of(pos->member.next, pos, member))

#define list_for_each_entry_reverse(pos, head, member)			\
    for (pos = NULL, pos = __container_of((head)->prev, pos, member);	\
	 &pos->member != (head);					\
	 pos = __container_of(pos->member.prev, pos, member))

#define list_for_each_entry_safe(pos, tmp, head, member)		\
    for (pos = NULL, pos = __container_of((head)->next, pos, member),	\
	 tmp = __container_of(pos->member.next, pos, member);		\
	 &pos->member != (head);					\
	 pos = tmp, tmp = __container_of(pos->member.next, tmp, member))
#endif
#endif
