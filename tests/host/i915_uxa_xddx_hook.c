/* fx-intelops round 10 (review r3 findings 8 and 9b): a fault latched in
 * the X server outside an operation, written where the native execution
 * scope and the server's own checks write it (struct xddx's fault, e.g.
 * xddx/drm.c "xddx_drm_retry_timeout"). Test-only; compiled with the
 * server's flags by tests/host/test_intel_uxa.py.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "xddx.h"
void uxa_test_latch_fault(struct xddx *p, const char *why);
void uxa_test_latch_fault(struct xddx *p, const char *why) { if (p && !p->fault) p->fault = why; }
