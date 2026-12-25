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

/* fx-ndis round 2 (CiukiOS, outside the unchanged donor): Linux v6.12
 * pcmcia_reset_card, above, for one exact insertion. Same steps (every
 * function of the socket suspended through ds.c's callback, socket_reset
 * waits for READY, the functions resumed), with three differences:
 * skt_mutex is only tried (-EAGAIN when held) and the caller's insertion
 * check runs after it is taken, so neither a removal nor a replacement
 * card can run between the check and the reset (pccardd holds skt_mutex
 * while it removes functions, and that removal can wait for the caller's
 * isolated host, which must not block on the mutex); the reset's result
 * is returned (the donor returns 0 even when socket_reset fails, leaving
 * the functions suspended, as they stay here too); the caller's
 * restoration runs after the resume, before skt_mutex is released. */
int pcl_reset_card_checked(struct pcmcia_socket *skt, bool (*still)(void *), void *context,
                           void (*restore)(struct pcmcia_socket *))
{
    int ret;
    /* Never wait for skt_mutex: its holder (pccardd removing the card)
     * can be waiting for the caller's own host. -EAGAIN: try again. */
    if (!mutex_trylock(&skt->skt_mutex)) return -EAGAIN;
    if (!still(context) || !(skt->state & SOCKET_PRESENT)) ret = -ENODEV;
    else if (skt->state & SOCKET_SUSPEND) ret = -EBUSY;
    else if (skt->state & SOCKET_CARDBUS) ret = -EPERM;
    else {
        if (skt->callback) skt->callback->suspend(skt);
        mutex_lock(&skt->ops_mutex);
        ret = socket_reset(skt);
        mutex_unlock(&skt->ops_mutex);
        if (ret == 0 && skt->callback) {
            skt->callback->resume(skt);
            if (restore) restore(skt);
        }
    }
    mutex_unlock(&skt->skt_mutex);
    return ret;
}
