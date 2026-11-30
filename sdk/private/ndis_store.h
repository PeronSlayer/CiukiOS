/* SYSTEM REGISTRY's private call-99 snapshot seam. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PRIVATE_NDIS_STORE_H
#define CIUKI_PRIVATE_NDIS_STORE_H
#include <stdint.h>
#include <stddef.h>
#define NDS_OPEN 3u
#define NDS_READ 4u
#define NDS_CLOSE 5u
/* Trusted REGISTRY checkpoint transport. These are not client RPC opcodes.
 * CHECKPOINT appends contiguous pages; SEAL publishes immutable BEGIN.
 * Recovery needs only the sealed SYSTEM service, never a dead client link.
 * RECOVER_FINISH acknowledges durable registry replay. Live APPLY/COMMIT/
 * FINISH retain the verified snapshot through ownership publication, exact
 * participant flushes and retirement. RECOVER_OPEN
 * returns the exact payload extent in manifest_bytes and its BEGIN-bound
 * SHA-256 in name[0..31] (name[32..63] are zero). */
#define NDS_CHECKPOINT 6u
#define NDS_SEAL 7u
#define NDS_RECOVER_OPEN 8u
#define NDS_RECOVER_READ 9u
#define NDS_RECOVER_FINISH 10u
#define NDS_RECOVER_CLOSE 11u
#define NDS_APPLY 12u
#define NDS_COMMIT 13u
#define NDS_FINISH 14u
/* fx-ndis round 33 (agent D, lead decision 5): after OPEN of an
 * installation, the companion package of a two-package transaction
 * (manifest, sources and root as OPEN's); READ which 2 and 3 read its staged
 * and installed records. The checkpoint is then NDJ2. */
#define NDS_COMPANION 15u
/* SEAL only: version-3 BEGIN derives final ownership from its checkpoint. */
#define NDS_LIVE 16u
/* SEAL only (fx-ndis round 28, lead decision 2): the REGISTRY participant
 * found the next package's setup class not installed, so its
 * [ClassInstall32] files (NDP_DEST_CLASS_INSTALL) are applied. */
#define NDS_CLASS 32u
#define NDS_RECOVER_COMMITTED 8u
#define NDS_RECOVERY_ACTION(a) ((a)>=NDS_RECOVER_OPEN && (a)<=NDS_RECOVER_CLOSE)
/* NDJ1's existing three 4 MiB hive images, two manifests and one plan (a
 * v3 plan record of at most 4 MiB, fx-ndis round 15); NDJ2 (round 33) two
 * more manifests and a second plan, the companion's. This is installer
 * scratch/storage, not an increase to the F6 budget. */
#define NDS_CHECKPOINT_MAX (3u*(4u*1024u*1024u+40u)+4u*(4u*1024u*1024u)+2u*(4u*1024u*1024u)+1024u)
#define NDS_NEXT 1u
#define NDS_OLD 2u
#define NDS_REMOVE 4u
#define NDS_NEXT2 64u   /* round 33: the companion's staged record */
#define NDS_OLD2 128u   /* round 33: the companion's installed record */
#define NDS_PAGE 4096u
struct nds_request {
    uint32_t version,size,action,flags;
    int32_t endpoint;
    uint32_t generation,token_lo,token_hi;
    uint32_t manifest,manifest_bytes,sources,source_bytes;
    uint32_t root,root_bytes,which,offset;
    uint32_t buffer,bytes,uid,reserved0;
    char name[64];
    uint32_t reserved[4];
};
_Static_assert(sizeof(struct nds_request)==160,"private store request size");
_Static_assert(offsetof(struct nds_request,token_lo)==24,"store token offset");
_Static_assert(offsetof(struct nds_request,manifest)==32,"store manifest offset");
_Static_assert(offsetof(struct nds_request,name)==80,"store filename offset");
#endif
