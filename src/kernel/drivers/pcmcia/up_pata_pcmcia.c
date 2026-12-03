/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2: the complete, unmodified Linux v6.12
 * drivers/ata/pata_pcmcia.c (third_party/linux-pcmcia-6.12, git blob
 * 5b602206c522), compiled under the port's private Linux API
 * (pcmcia_linux.h) with the libata subset it uses (libata.h, libata.c: the
 * ATA protocol is CiukiOS's ATA layer). No upstream line is changed; the
 * warnings below are those Linux's own build does not enable
 * (scripts/Makefile.extrawarn, Makefile: -Wno-pointer-sign,
 * -Wno-sign-compare, -Wno-unused-*). */
#define PCL_UNIT pata_pcmcia
#include "libata.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#pragma clang diagnostic ignored "-Wpointer-sign"
#include "../../../../third_party/linux-pcmcia-6.12/drivers/ata/pata_pcmcia.c"
#pragma clang diagnostic pop
