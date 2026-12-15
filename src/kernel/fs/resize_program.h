/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_RESIZE_PROGRAM_H
#define CIUKI_RESIZE_PROGRAM_H
#include "blkdev.h"
#include <ciuki/abi.h>

/* Buffer is a kernel-owned bounce buffer, never a user pointer. Executing a
 * utility is synchronous and serialized; no callback survives its return. */
typedef int (*resize_program_io)(void *, struct ciuki_block_job *, void *);
int resize_program_run(struct blkdev *, struct ciuki_block_job *, resize_program_io, void *);
struct process;
/* Kernel-only: strip ambient authority before this private worker has a
 * thread. No public credential setter or new ABI is exposed. */
int security_resize_prepare(struct process *);
#endif
