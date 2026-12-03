/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2: the PC Card port's interface for 16-bit client drivers
 * compiled outside the port's private Linux API (docs/design/pccard-cardbus.md
 * 9): the unchanged Linux v6.12 pcnet_cs.c and 3c589_cs.c run in the network
 * layer's Linux environment (src/kernel/drivers/netlinux), whose net_device,
 * sk_buff and lib8390 they need, while ds.c, cistpl.c and pcmcia_resource.c
 * stay in the port's. Plain C: no Linux type crosses this header.
 *
 * A client describes its struct pcmcia_driver (name, id table, callbacks);
 * pcc_driver_register gives ds.c a real one, and each bound struct
 * pcmcia_device (P) becomes a struct pcc_dev handle. The client keeps its
 * own struct pcmcia_device (X, the proxy its driver sees); the fields a
 * driver reads and writes travel as a struct pcc_state, which every call
 * below takes from the client (X -> P) and gives back (P -> X), so each
 * Linux function the client calls runs unchanged on P:
 *   pcc_loop_config   pcmcia_loop_config (pcmcia_cis.c); the client's
 *                     callback sees the state of each configuration entry;
 *   pcc_request_io, pcc_enable_device, pcc_disable_device,
 *   pcc_request_window, pcc_map_mem_page, pcc_release_window,
 *   pcc_read_config_byte, pcc_write_config_byte  (pcmcia_resource.c);
 *   pcc_get_tuple     pcmcia_get_tuple (pcmcia_cis.c), copied out;
 *   pcc_dev_present   pcmcia_dev_present (ds.c);
 *   pcc_ioremap       the port's ioremap of a window it assigned;
 *   pcc_irq_attach    the card's interrupt (P->irq, the line
 *                     pcmcia_setup_irq chose) through the port's line
 *                     ownership (platform.h pcp_irq_attach, shared).
 * Calls are made in task context, from the client's probe/remove/suspend/
 * resume callbacks or from the driver's own open/close paths. */
#ifndef CIUKI_PCCARD_CLIENT_H
#define CIUKI_PCCARD_CLIENT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PCC_RESOURCES 6                 /* PCMCIA_NUM_RESOURCES */
struct pcc_resource { uint32_t start, end, flags; };  /* struct resource on i386 */
struct pcc_state {
    struct pcc_resource resource[PCC_RESOURCES];
    uint32_t card_addr, irq, vpp, config_flags, config_base, config_index, config_regs, io_lines;
    uint32_t vcc; /* the socket's actual supply, in 0.1 volt units */
    uint32_t func_id, manf_id, card_id, func, device_no;
    uint32_t socket, functions;
    bool has_manf_id, has_card_id, has_func_id, suspended;
    const char *prod_id[4];             /* the port's strings, valid while bound */
    const char *devname;
};
struct pcc_dev;
/* id_table: struct pcmcia_device_id[] (include/linux/mod_devicetable.h,
 * the same layout in both environments; checked on each side). */
struct pcc_driver {
    const char *name;
    const void *id_table;
    int (*probe)(struct pcc_dev *, const struct pcc_state *);
    void (*remove)(struct pcc_dev *);
    int (*suspend)(struct pcc_dev *);
    int (*resume)(struct pcc_dev *);
    void *port;                         /* the port's record (pcc_driver_register) */
};
/* include/linux/mod_devicetable.h struct pcmcia_device_id, field for field
 * (52 bytes on i386): each environment checks its own against it. */
struct pcc_device_id_layout {
    uint16_t match_flags, manf_id, card_id;
    uint8_t func_id, function, device_no;
    uint32_t prod_id_hash[4];
    const char *prod_id[4];
    unsigned long driver_info;
    char *cisfile;
};
#define PCC_DEVICE_ID_SIZE sizeof(struct pcc_device_id_layout)
int pcc_driver_register(struct pcc_driver *);
void pcc_driver_unregister(struct pcc_driver *);
struct pcc_driver *pcc_driver_of(struct pcc_dev *);
void *pcc_client(struct pcc_dev *);
void pcc_set_client(struct pcc_dev *, void *);
const char *pcc_name(struct pcc_dev *);  /* dev_name(&P->dev), "0.0" */
/* A reference pins this exact insertion/function, including its Linux device
 * and CIS storage. Removal invalidates the generation before remove(), but
 * keeps the storage until the last reference is returned. A reference does
 * not authorize hardware access after removal. Task context only. */
uint32_t pcc_generation(struct pcc_dev *);
unsigned pcc_socket_count(void);
bool pcc_retain(struct pcc_dev *, uint32_t generation);
bool pcc_owned(struct pcc_dev *, uint32_t generation);
void pcc_release(struct pcc_dev *);
int pcc_snapshot(struct pcc_dev *, uint32_t generation, struct pcc_state *);
/* Resource cleanup is allowed during the bound driver's remove callback,
 * including surprise loss, but never after that callback returns and a
 * replacement insertion could have reused the socket's windows. */
int pcc_cleanup_snapshot(struct pcc_dev *,uint32_t generation,struct pcc_state *);

/* Stateful CIS iteration: repeated tuples and multifunction/link chains use
 * Linux's real tuple walker, rather than repeatedly fetching the first tuple.
 * Each cursor retains its insertion. No tuple state or kernel pointer comes
 * from the guest. read returns the full tuple length separately from the
 * bounded copied length. All operations fail with -ENODEV after removal. */
struct pcc_tuple;
int pcc_tuple_open(struct pcc_dev *, uint32_t generation, uint8_t code,
                   unsigned attributes, struct pcc_tuple **);
int pcc_tuple_next(struct pcc_tuple *, uint8_t *code, uint8_t *length);
/* Copy a cursor's position for a caller that copied its Card Services
 * packet. The copy retains the same insertion, never guest-owned state. */
int pcc_tuple_clone(struct pcc_tuple *,uint8_t code,unsigned attributes,struct pcc_tuple **);
int pcc_tuple_read(struct pcc_tuple *, unsigned offset, void *, size_t capacity,
                   size_t *copied, size_t *length);
void pcc_tuple_close(struct pcc_tuple *);

/* A native host borrows only a window assigned to this function. The
 * socket retains its registry claim until the host's mappings have drained.
 * This proves the existing loan's lifetime even after detect loss; new
 * hardware/resource admission still requires pcc_owned(). */
int pcc_resource_lease(struct pcc_dev *,uint32_t generation,unsigned resource,int *claim,uint32_t *claim_generation);
/* IRQ-safe socket-source gate. It never masks the shared physical PIC line.
 * A multi-function socket is gated as one card; each gate must be returned
 * before any of its functions can rearm. */
bool pcc_irq_gate(struct pcc_dev *,uint32_t generation,bool masked);
int pcc_loop_config(struct pcc_dev *, struct pcc_state *, int (*check)(struct pcc_state *, void *), void *);
int pcc_loop_config_owned(struct pcc_dev *,uint32_t,struct pcc_state *,int (*)(struct pcc_state *,void *),void *);
int pcc_request_io(struct pcc_dev *, struct pcc_state *);
int pcc_release_io(struct pcc_dev *,uint32_t generation,struct pcc_state *);
int pcc_release_configuration(struct pcc_dev *,uint32_t generation,struct pcc_state *);
/* Foreign service callers pass their insertion generation. Removal closes
 * new requests and waits for these sleeping operations before remove(). */
int pcc_request_io_owned(struct pcc_dev *,uint32_t generation,struct pcc_state *);
int pcc_enable_device_owned(struct pcc_dev *,uint32_t generation,struct pcc_state *);
/* Explicit Windows configuration-register initial values: COR, CCSR,
 * PRR, SCR. One removal-protected operation, including the donor's wait. */
int pcc_configure_owned(struct pcc_dev *,uint32_t generation,struct pcc_state *,const uint8_t values[4]);
int pcc_enable_device(struct pcc_dev *, struct pcc_state *);
void pcc_disable_device(struct pcc_dev *, struct pcc_state *);
int pcc_request_window(struct pcc_dev *, struct pcc_state *, unsigned resource, unsigned speed);
int pcc_map_mem_page(struct pcc_dev *, struct pcc_state *, unsigned resource, unsigned offset);
int pcc_release_window(struct pcc_dev *, struct pcc_state *, unsigned resource);
int pcc_request_window_owned(struct pcc_dev *,uint32_t,struct pcc_state *,unsigned resource,unsigned speed);
int pcc_release_window_owned(struct pcc_dev *,uint32_t,struct pcc_state *,unsigned resource);
int pcc_map_mem_page_owned(struct pcc_dev *,uint32_t,struct pcc_state *,unsigned resource,unsigned offset);
int pcc_modify_window_owned(struct pcc_dev *,uint32_t,struct pcc_state *,unsigned resource,unsigned flags,unsigned speed);
int pcc_read_config_byte(struct pcc_dev *, struct pcc_state *, unsigned where, uint8_t *);
int pcc_write_config_byte(struct pcc_dev *, struct pcc_state *, unsigned where, uint8_t);
/* Compacted attribute-memory bytes (physical offset/2), including memory
 * beyond the CIS tuple area. No cache; exact insertion, ops_mutex held. */
unsigned pcc_attribute_transfer(struct pcc_dev *,uint32_t generation,bool write,
                                 uint32_t offset,void *buffer,unsigned bytes);
/* The first tuple of `code` copied into out (at most `max` bytes): its
 * length, 0 when there is none. */
size_t pcc_get_tuple(struct pcc_dev *, uint8_t code, uint8_t *out, size_t max);
bool pcc_dev_present(struct pcc_dev *);
/* The card is still in its socket: the socket's card-detect status (the
 * socket driver's get_status, SS_DETECT), so a client can tell a removed
 * card (reads float to all ones) from a fault, also before pccardd
 * processes the removal. pcc_dev_present is ds.c's view: false from the
 * moment ds.c starts removing the card's devices (pcmcia_bus_remove), on
 * Stop as on a removal. */
bool pcc_card_detect(struct pcc_dev *);
/* The card's registers and the clock through the port's platform: the
 * network layer's net_io of a PC Card interface. */
uint32_t pcc_port_read(unsigned port, unsigned width);
void pcc_port_write(unsigned port, unsigned width, uint32_t value);
uint64_t pcc_now_ms(void);
void pcc_sleep_ms(unsigned ms);
void pcc_delay_us(unsigned us);
void *pcc_ioremap(uint32_t phys, uint32_t bytes);
void pcc_iounmap(void *virt);
/* The card's interrupt line (P->irq) for the client's handler, shared with
 * the port's other members: 0 or -errno. */
int pcc_irq_attach(struct pcc_dev *, bool (*handler)(unsigned irq, void *cookie), void *cookie, const char *owner);
void pcc_irq_detach(struct pcc_dev *, void *cookie);
#endif
