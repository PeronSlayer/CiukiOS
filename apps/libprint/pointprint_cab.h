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
 * PP_FILES folders/members. Only NONE, MSZIP and standard-frame LZX. A cabinet
 * with link flags/continued members or non-ASCII names, and Quantum, return
 * EOPNOTSUPP here; cabinet sets use pp_cab_open_set. */
int pp_cab_open(const void *, uint32_t, void *, int (*poll)(void *), struct pp_cab **out);
/* Charge full folder work before allocation/decoding, including unrequested
 * members. A shared media attempt uses its remaining aggregate work budget. */
int pp_cab_open_limit(const void *, uint32_t, uint32_t work_limit, void *, int (*poll)(void *), struct pp_cab **out);
#define PP_CAB_SET 32u
/* CFHEADER link fields of one cabinet, with no folder/data validation.
 * flags bit0 = previous cabinet present, bit1 = next. Cabinet names are
 * canonical (case-folded plain names, never paths); disk labels are printable
 * ASCII text of up to 255 bytes and only ever informational. */
struct pp_cab_link {
    unsigned flags;
    uint16_t set_id, index;
    char prev[PP_NAME], next[PP_NAME], prev_disk[256], next_disk[256];
};
int pp_cab_link(const void *, uint32_t, struct pp_cab_link *);
struct pp_cab_part { const void *data; uint32_t bytes; };
/* Decode a complete linked cabinet set (count in set order, first without a
 * previous link, last without a next link, same set ID, consecutive index,
 * at most PP_CAB_SET). Continued CFFILE entries must repeat the earlier entry
 * exactly, the last folder of a cabinet merges with the first folder of the
 * next when a member or a split CFDATA block (cbUncomp==0, only the last block
 * of a cabinet's folder) crosses, and the pieces are joined within the 38 KiB
 * block bound. Each piece keeps its own checksum. Same bounds, methods,
 * polling and failure behavior as pp_cab_open_limit; count==1 is that call.
 * The cabinet layer never names or locates the other cabinets. */
int pp_cab_open_set(const struct pp_cab_part *, unsigned count, uint32_t work_limit,
                    void *, int (*poll)(void *), struct pp_cab **out);
uint32_t pp_cab_work(const struct pp_cab *);
void pp_cab_close(struct pp_cab *);
/* name is a canonical, relative, case-folded cabinet member, never a path to
 * create. Exact names only; subdirectories are not stripped or guessed. */
int pp_cab_size(const struct pp_cab *, const char *name, uint32_t *);
int pp_cab_read(const struct pp_cab *, const char *name, uint32_t offset, void *, unsigned);
#endif
