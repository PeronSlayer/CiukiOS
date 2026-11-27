/* Private in-memory source cabinets; no extraction paths or trust verdict.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_CAB_H
#define CIUKI_POINTPRINT_CAB_H
#include "pointprint.h"
struct pp_cab;
/* Decode and validate the whole cabinet before returning any member. Inputs
 * need remain stable only during this call. poll is required, called throughout
 * parsing/decompression and after the final work; it enforces the caller's
 * monotonic deadline, cancellation and retained session. No callbacks execute
 * cabinet code, perform IO or close this object. Failure clears *out.
 * Bounds: PP_FILE_BYTES raw/member, PP_PACKAGE_BYTES expanded folder aggregate,
 * PP_FILES folders/members. Only NONE, MSZIP and standard-frame LZX. Linked or
 * split cabinets, Quantum and non-ASCII names return EOPNOTSUPP. */
int pp_cab_open(const void *, uint32_t, void *, int (*poll)(void *), struct pp_cab **out);
/* Charge full folder work before allocation/decoding, including unrequested
 * members. A shared media attempt uses its remaining aggregate work budget. */
int pp_cab_open_limit(const void *, uint32_t, uint32_t work_limit, void *, int (*poll)(void *), struct pp_cab **out);
uint32_t pp_cab_work(const struct pp_cab *);
void pp_cab_close(struct pp_cab *);
/* name is a canonical, relative, case-folded cabinet member, never a path to
 * create. Exact names only; subdirectories are not stripped or guessed. */
int pp_cab_size(const struct pp_cab *, const char *name, uint32_t *);
int pp_cab_read(const struct pp_cab *, const char *name, uint32_t offset, void *, unsigned);
#endif
