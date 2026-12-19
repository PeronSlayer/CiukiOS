/* Installed 16-bit PC Card NICs. Private kernel interface. GPL-2.0-only */
#ifndef CIUKI_NDIS_PCCARD_H
#define CIUKI_NDIS_PCCARD_H
#include "isa_cm.h"
#include "package.h"
#include "vxd_backend.h"
#include "card_services.h"
#include "../drivers/pcmcia/pccard_client.h"
struct ndis_nonpci_package;
struct ndis_pccard {
    struct ndis_pccard *next;
    struct pcc_dev *device;
    struct pcc_state state;
    struct ndis_isa_identity identity; /* common non-PCI ID lists; origin PCCARD */
    struct ndp_device key;
    uint32_t generation;
    bool present,starting,retained,configured,io;
    void *installed;
    struct ndis_card_services services;
    struct ndis_vxd_backend backend;
};
/* Windows 98SE's IDs for one function (ndis-fullmac-host.md, part 18):
 * PCMCIA\Mfr-Prod[-DEVn]-CRC first, then the MANFID form
 * PCMCIA\Mfr-Prod[-DEVn]-mmmm-cccc when the card has one (code not FFFF),
 * the manufacturer is known and both fit the 200-byte list. */
int ndis_pccard_identity(const struct pcc_state *,const struct pcc_windows_cis *,struct ndis_isa_identity *,struct ndp_device *);
int ndis_pccard_package(const struct ndis_pccard *,const struct ndis_nonpci_package *,unsigned);
/* Borrowed inventory pointer: hold IRQ exclusion while inspecting it, or
 * an installed/starting hold across a sleeping operation. */
struct ndis_pccard *ndis_pccard_get(unsigned);
bool ndis_pccard_admit(unsigned,const struct ndp_manifest *);
unsigned ndis_pccard_count(void);
int ndis_pccard_register(void);
int ndis_pccard_configure(struct ndis_pccard *);
int ndis_pccard_cleanup(struct ndis_pccard *);
struct ndis_native;
int ndis_pccard_provider(struct ndis_pccard *,struct ndis_native *,uint32_t);
int ndis_pccard_grants(struct ndis_native *);
unsigned ndis_pccard_attribute(void *,bool write,uint32_t offset,void *,unsigned bytes);
bool ndis_pccard_claim(struct ndis_native *,int,uint32_t);
/* Called synchronously inside the socket driver's bound remove interval. */
int ndis_installed_pccard_remove(struct ndis_pccard *);
/* fx-ndis round 2: system standby (pccard.c suspend_card, resumed_card;
 * installed.c). Suspend: 0 or a negative errno that refuses the standby. */
int ndis_installed_pccard_suspend(struct ndis_pccard *);
void ndis_installed_pccard_resumed(struct ndis_pccard *);
#endif
