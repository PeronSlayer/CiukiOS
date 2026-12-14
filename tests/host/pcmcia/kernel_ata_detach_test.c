/* SPDX-License-Identifier: GPL-2.0-only
 * Separate TU: Linux libata and native ATA intentionally have private types.
 * Execute the production void detach caller, with a replacement detected.
 * Only allocator, lock and socket-status services are faked. */
#include "../../../src/kernel/drivers/pcmcia/libata.c"
extern void *calloc(size_t, size_t);
extern void free(void *);
extern void abort(void) __attribute__((noreturn));

void *pcl_kmalloc(size_t n, gfp_t flags) { (void)flags; return calloc(1, n); }
void pcl_kfree(const void *p) { free((void *)p); }
void pcl_mutex_lock(struct mutex *m) { if (m->depth++) abort(); }
void pcl_mutex_unlock(struct mutex *m) { if (m->depth-- != 1) abort(); }
bool pcl_warn(bool condition, const char *where)
{ (void)where; if (condition) abort(); return condition; }
uint32_t pcp_port_read(unsigned port, unsigned width)
{ (void)port; (void)width; abort(); } /* detach must not access the new card */
static int replacement_present(struct pcmcia_socket *s, unsigned int *status)
{ (void)s; *status = SS_DETECT; return 0; }
void test_ata_detach_replaced(void *channel)
{
    struct pccard_operations ops = { .get_status = replacement_present };
    struct pcmcia_socket socket = { .ops = &ops };
    struct pcmcia_device card = { .socket = &socket };
    struct ata_host *h = ata_host_alloc(&card.dev, 1);
    if (!h) abort();
    h->ports[0]->pcl_channel = channel;
    ata_host_detach(h);
}
