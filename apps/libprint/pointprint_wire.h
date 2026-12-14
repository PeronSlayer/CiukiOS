/* Point and Print broker wire records (service CIUKI_SECURITY_SERVICE_PRINT, CSC1 frames, one request, one reply,
 * body at most CIUKI_SECURITY_SERVICE_BODY_MAX bytes). Fixed little-endian layouts, no pointers; the subject of a
 * request is never in it: the kernel names it for the link. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_WIRE_H
#define CIUKI_POINTPRINT_WIRE_H
#include <stdint.h>

#define PPW_VERSION 1u
#define PPW_SERVICE 8u               /* CIUKI_SECURITY_SERVICE_PRINT */
#define PPW_ROLE 10u                 /* CIUKI_SECURITY_ROLE_PRINT */
#define PPW_TARGET 128u
#define PPW_STAGE 512u
enum ppw_op { PPW_COMMIT = 1, PPW_FINISH = 2, PPW_REMOVE = 3 };
#define PPW_FLAG_ACK 1u              /* the user pressed Continue on the signature warning */
#define PPW_FLAG_DRIVER_ONLY 2u      /* continuation 21: install the driver and no printer (target PP_LOCAL_TARGET, administrators only): no FINISH follows */
/* COMMIT: everything the broker needs to re-derive the candidate from the client's sealed staging directory. The
 * metadata here is only a proposal: the broker recomputes the manifest chain from the staged files and refuses any
 * disagreement with the consented manifest digest. The file list is the staged manifest's, not this record's. */
struct ppw_commit {
    uint32_t version, flags;
    uint64_t ticket;
    char target[PPW_TARGET];
    uint8_t manifest_digest[32], binding[32];
    uint32_t bound, existing, answer, make_default, capture, peer, revision, reserved;
    uint8_t existing_digest[32];
    char model[128], printer_name[64];
    char environment[32], driver[64], data[64], config[64], help[64], monitor[64], datatype[32];
    char source[512];
    char stage[PPW_STAGE];
};
struct ppw_reply {
    uint32_t version;
    int32_t status;              /* 0 or the broker's negative errno (the frame status carries the same) */
    uint32_t signature, reason, action, policy, reused, published, pending, replaced, printer_index, reserved;
};
/* FINISH: the answer of the user's own process after it tried to create the printer in its profile. */
struct ppw_finish {
    uint32_t version;
    int32_t printer_error;       /* 0: the printer exists; otherwise the negative errno of its creation */
    uint32_t printer_index, reserved;
};
/* REMOVE: the printer was deleted by its owner; its reference to the generation is released. */
struct ppw_remove {
    uint32_t version, reserved;
    uint8_t manifest_digest[32];
    char printer_name[64];
};
_Static_assert(sizeof(struct ppw_commit) < 8192, "COMMIT fits one CSC1 body");
#endif
