/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "internal.h"
/* Closed disassembler fragments are at most 17 bytes, within buf[100]. */
#undef sprintf
#define sprintf(b,...) ksnprintf(b,32,__VA_ARGS__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#include "patched/emuproc.c"
#pragma clang diagnostic pop
