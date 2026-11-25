/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "compat/awe_linux.h"
#include "internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#include "../../../../third_party/linux-audiomore/upstream/sound/isa/sb/emu8000_callback.c"
#pragma clang diagnostic pop
