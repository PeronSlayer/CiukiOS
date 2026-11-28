/* fx-ndis round 13: the REGISTRY broker's device co-installer capture
 * record. Private to the broker (which produces and retains it) and to the
 * importer's comparison (apps/control/driver_pack.c); never written to disk
 * and never accepted from a client. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PRIVATE_NDIS_CAPTURE_H
#define CIUKI_PRIVATE_NDIS_CAPTURE_H
#include "../../src/kernel/ndis/package.h"
/* The net change a co-installer run left on the package's private views
 * (adapter/ = the driver key HKR, service/, eventlog/, device/ = the device
 * instance key), compared with what SetupAPI's default handlers alone
 * produce: SET a value, DELETE a value, KEY create a key, TREE delete a key
 * and everything below it. */
enum { NDC_SET = 1, NDC_DELETE = 2, NDC_KEY = 3, NDC_TREE = 4 };
struct ndc_private { uint32_t op; struct ndp_parameter value; };
/* One DIF request as the helper ran it: code, the result SetupAPI's
 * sequence returned, the device co-installer calls made. Diagnostics. */
#define NDC_DIF_MAX 8u
struct ndc_dif { uint32_t code, result, calls, post; };
#define NDC_VERSION 1u
struct ndp_capture {
    char magic[4];                 /* "NDC1" */
    uint32_t version, size;
    uint8_t base_seal[32];         /* the INF-only manifest the run was prepared for */
    uint32_t effect_count, private_count, dif_count, reserved;   /* reserved: NDC_REMOVAL or 0 */
    struct ndc_dif dif[NDC_DIF_MAX];
    /* Global changes: declared effects appended after the INF's own, with
     * inf = the package INF, section = "CoInstallers32", line = 1..n. */
    struct ndp_reg_effect effects[NDP_EFFECTS];
    struct ndc_private privates[NDP_PARAMS];
    uint8_t seal[32];              /* SHA-256 of every byte before it */
};
_Static_assert(sizeof(struct ndc_private) == 460, "capture private record");
_Static_assert(sizeof(struct ndp_capture) == 4 + 8 + 32 + 16 + NDC_DIF_MAX * 16 + NDP_EFFECTS * 632 + NDP_PARAMS * 460 + 32,
               "capture record layout");
#define NDC_SECTION "CoInstallers32"
/* fx-ndis round 14 (lead decision 5): a DIF_REMOVE run's record (global
 * changes only, no private ones), applied by the removal's EXECUTE as
 * unowned changes; never applicable to an installation. */
#define NDC_REMOVAL 1u
#endif
