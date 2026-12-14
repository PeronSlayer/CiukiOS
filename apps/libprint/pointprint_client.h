/* Point and Print installer broker client: the initiating user's side of the PRINT service
 * (docs/design/printing-point-and-print.md, "Continuation 17"). It records the user's consent with the kernel,
 * re-stages the verified package snapshot in a fresh sealed directory of the user's own profile Temp, asks the SYSTEM
 * broker to commit it and, because the broker never writes a user's profile, creates the printer itself and reports
 * the outcome (FINISH). SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_CLIENT_H
#define CIUKI_POINTPRINT_CLIENT_H
#include "pointprint_install.h"
#include "pointprint_stage.h"
#include "pointprint_wire.h"
#include "../logon/logon_proto.h"

struct ppc {
    const struct lgn_client_sys *sys;
    struct lgn_client link;
    int open;
};
void ppc_init(struct ppc *, const struct lgn_client_sys *);
void ppc_close(struct ppc *);
/* The kernel consent record for this user, queue and manifest digest (call 101 operation 25 GRANT). */
int ppc_consent(struct ppc *, const char *target, const uint8_t manifest[32], uint64_t *ticket);
int ppc_revoke(struct ppc *, const char *target, const uint8_t manifest[32], uint64_t ticket);
/* Writes the package snapshot into a new sealed attempt directory below parent (the profile's Temp) and returns it;
 * pp_stage_abort removes it. nonce: 16 random bytes. */
int ppc_restage(const struct pp_package *, const char *parent, const uint8_t nonce[16], struct pp_stage *out);
/* Creates the printer in the user's own profile: 0 and *index, or a negative errno. */
typedef int (*ppc_create_fn)(void *ctx, const struct pp_install_request *, unsigned *index);
/* One whole installation: COMMIT, then the printer is created by `create` (the broker never writes the user's profile),
 * then FINISH. Returns 0 (installed; result filled), the broker's refusal as negative errno (with *reply holding the
 * signature verdict when the policy asked for a warning: -EAGAIN) or the transport error. A failed `create` makes the
 * broker remove a driver key it wrote and returns that error. */
int ppc_install(struct ppc *, const struct pp_install_request *, const struct pp_metadata *, const struct pp_stage *,
                unsigned acknowledged, ppc_create_fn create, void *ctx, struct pp_install_result *result,
                struct ppw_reply *reply);
/* The printer was removed by its owner: releases its reference to the generation. */
int ppc_remove(struct ppc *, const uint8_t manifest[32], const char *printer_name);
/* The Win32 error code Windows returns for a broker or installer errno at the API boundary (winspool AddPrinter,
 * AddPrinterDriver, Add Printer Wizard failures); see the table in the design document. 0 for 0. */
uint32_t pp_win32_error(int err);
#endif
