/* SPDX-License-Identifier: GPL-2.0-only
 * Compile-check Linux's full PCI publication unit. Native admission replaces
 * this probe: it must not publish optional ALSA endpoints through the shim. */
#include "internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "../../../../third_party/linux-crystal/ciuki/cs46xx/cs46xx.c"
#pragma clang diagnostic pop
