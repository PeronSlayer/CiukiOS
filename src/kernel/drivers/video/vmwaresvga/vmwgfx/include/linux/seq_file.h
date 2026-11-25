/* SPDX-License-Identifier: GPL-2.0-only
 * seq_file (debugfs output): declared for the vendored headers; no debugfs
 * in CiukiOS, so no seq_file is ever created (port.c discards output). */
#ifndef CIUKI_VMW_SEQ_FILE_H
#define CIUKI_VMW_SEQ_FILE_H
#include <ciuki_vmwgfx_linux.h>
struct seq_file { void *private; };
__printf(2, 3) void seq_printf(struct seq_file *, const char *, ...);
void seq_puts(struct seq_file *, const char *);
#endif
