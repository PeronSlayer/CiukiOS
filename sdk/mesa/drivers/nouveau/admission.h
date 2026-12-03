/* SPDX-License-Identifier: MIT
 * Private native/PE bootstrap boundary; never installed in the public SDK. */
#ifndef CM_NOUVEAU_ADMISSION_H
#define CM_NOUVEAU_ADMISSION_H
struct cm_context;
struct cm_display;
/* Run on a NEW, nonshared nouveau context backed by hidden DRI2 BOs for
 * the requested width/height (1..2048), before exposing a usable provider.
 * The caller owns the generation-bound provisional DRM context and attempt
 * transaction; it must serialize this call with all other GL operations,
 * destroy this temporary GL context, then close/drain the DRM context.
 * No swap/present, no disk I/O, no admission-state mutation. Leaves this
 * temporary context current and changes its GL state. A nonzero result
 * refuses admission; transport faults retain the usual quarantine semantics.
 * Success is functional RGB interior/exterior read-back plus actual Mesa
 * submission and no SWRAST fallback, not a bit-exact rasterization oracle.
 * A dimension below 16 uses a covering triangle and two successive colours
 * (a 1x1 drawable has no separate exterior pixel). */
int cm_nouveau_admission_triangle(struct cm_context *, unsigned width, unsigned height);
/* Client half of the transaction: create/check/destroy a fresh nonshared
 * temporary GL context before the application context is allocated. The
 * kernel DRM client stays open; its generation, attempt and final CLOSE are
 * the provider's responsibility. No usable context is returned on failure. */
int cm_nouveau_admission_bootstrap(const struct cm_display *);
#endif
