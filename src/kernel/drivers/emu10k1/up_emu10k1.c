/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#include "../../../../third_party/linux-emu10k1/upstream/sound/pci/emu10k1/emu10k1.c"
#pragma clang diagnostic pop

int emu_linux_pm(struct emu_linux_context *c,bool asleep)
{
    return asleep?snd_emu10k1_suspend(&c->pci.dev):snd_emu10k1_resume(&c->pci.dev);
}
