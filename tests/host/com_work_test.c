/* fx-w32wake round 3: the COM driver's whole host suite (com_test.c) on the
 * production device work queue (core/work.c) instead of the harness's model:
 * the UART continuation is that queue's latch, and the ring-full cases fill
 * its 64 slots (com_test.c ring_fill, continuation_ring_full).
 * SPDX-License-Identifier: GPL-2.0-only */
#define COM_PRODUCTION_WORK
#include "com_test.c"
