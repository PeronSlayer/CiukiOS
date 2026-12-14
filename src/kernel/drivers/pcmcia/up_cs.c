/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: the complete, unmodified Linux v6.12 drivers/pcmcia/cs.c
 * (third_party/linux-pcmcia-6.12, git blob c75f55e1250a), compiled under the
 * port's private Linux API (pcmcia_linux.h). No upstream line is changed;
 * the warnings below are those Linux's own build does not enable
 * (scripts/Makefile.extrawarn, Makefile: -Wno-pointer-sign,
 * -Wno-sign-compare, -Wno-unused-*). */
#define PCL_UNIT cs
#include "pcmcia_linux.h"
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
#pragma clang diagnostic ignored "-Wgnu-variable-sized-type-not-at-end"
#include "../../../../third_party/linux-pcmcia-6.12/drivers/pcmcia/cs.c"
#pragma clang diagnostic pop

/* CiukiOS event reason, outside the unchanged donor. Linux v6.12 cs.c
 * __pcmcia_pm_op takes skt_mutex before invoking socket_complete_resume.
 * Mark exactly the old functions that callback will remove, after taking
 * the mutex. A surprise shutdown already holding it must report removal;
 * neither it nor fresh functions allocated by cb_alloc inherit this reason. */
static void mark_resume_functions(struct pci_bus *bus)
{
    struct pci_dev *d;
    list_for_each_entry(d, &bus->devices, bus_list) {
        d->pcl_resume_rebind = true;
        if (d->subordinate) mark_resume_functions(d->subordinate);
    }
}
static int complete_rebind(struct pcmcia_socket *s)
{
    if ((s->state & SOCKET_CARDBUS) && s->cb_dev && s->cb_dev->subordinate)
        mark_resume_functions(s->cb_dev->subordinate);
    return socket_complete_resume(s);
}
void pcl_socket_resume_complete(struct device *dev)
{
    WARN(__pcmcia_pm_op(dev, complete_rebind), "failed to complete resume");
}
