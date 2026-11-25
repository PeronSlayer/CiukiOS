/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "internal.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#pragma clang diagnostic ignored "-Wunused-const-variable"
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "../../../../third_party/linux-audiotrident/port/sound/pci/trident/trident.c"
#pragma clang diagnostic pop

bool at_ids_trident(const struct pci_func *p)
{
    u32 cls=(u32)p->class_code<<16 | (u32)p->subclass<<8 | p->prog_if;
    for(const struct pci_device_id *id=snd_trident_ids;id->vendor;id++)
        if(p->vendor==id->vendor && p->device==id->device &&
           (cls&id->class_mask)==id->class)return true;
    return false;
}
