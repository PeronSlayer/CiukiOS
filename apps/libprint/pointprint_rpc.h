/* Fixed, read-only spoolss discovery. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_RPC_H
#define CIUKI_POINTPRINT_RPC_H
#include "pointprint.h"
/* A private byte-mode spoolss pipe, already authenticated as the initiating
 * user. The owner supplies blocking-I/O deadlines through its transport.
 * poll also rejects logoff/cancellation. No generic RPC entry is exported. */
struct pp_rpc_io {
    void *ctx;
    int (*write)(void *, const void *, unsigned);
    int (*read)(void *, void *, unsigned);
    int (*poll)(void *);
};
/* Does not own/close the pipe. Owns the remote printer handle and closes it
 * before returning; an unusable pipe is subsequently closed by its owner.
 * Returns 0 for a downloadable set, PP_MODEL_ONLY for source selection, or
 * negative errno. Model-only is read from GetPrinter level 2 without importing
 * NT defaults/settings. Only these fixed read operations are exposed. */
int pp_rpc_discover_nt(const struct pp_rpc_io *, const char *printer_unc,
                       const char *source_root, struct pp_metadata *);
#endif
