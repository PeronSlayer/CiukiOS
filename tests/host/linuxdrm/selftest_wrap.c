/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2, host tests only: the vendored dma-buf selftest
 * framework (drivers/dma-buf/selftest.c, unchanged, included here) plus a
 * setter for its st_filter module parameter, which module_param would set
 * at load time in Linux. */
#include "selftest.c"
void ciuki_selftest_filter(char *filter) { __st_filter = filter; }
