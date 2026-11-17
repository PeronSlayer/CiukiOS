/* parted 3.6 include/parted/debug.h: PED_ASSERT. CiukiOS: a failed
 * assertion abandons the resize through the glue's guard (port note C2);
 * no write after the failure reaches the disk and nothing is committed.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef CIUKI_PED_DEBUG_H
#define CIUKI_PED_DEBUG_H
#include <parted/parted.h>
#define PED_ASSERT(cond) \
    do { if (!(cond)) ped_abort_operation (__FILE__, __LINE__, #cond); } while (0)
#endif
