/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_COM_H
#define CIUKI_COM_H
#include <ciuki/abi.h>
#include <ciuki/registry.h>
#include <ciuki/arch.h>
#include <ciuki/firmware_abi.h>
struct file_description;
struct process;
struct com_io {
    uint8_t (*read)(void *, uint16_t);
    void (*write)(void *, uint16_t, uint8_t);
    void (*pause)(void *); /* thread context, one millisecond in the real adapter */
    void *context;
};
/* Assigned resources only. ISA routes are edge IRQ3/4; PCI requires route proof.
 * No arbitrary clock/stride probing: callers supply facts from an exact layout. */
struct com_resource {
    uint32_t number, base, irq, origin, clock, stride;
    bool routed;
};
/* fx-cardbus round 2: a UART on a 16-bit PC Card (Linux serial_cs through
 * the PC Card port's serial8250 glue, drivers/pcmcia/serial8250.c). The I/O
 * window is the PC Card port's registry lease (lease/generation): borrowed,
 * neither claimed again nor released here. The line is an ISA line (edge,
 * this driver's handler and one exclusive claim, shared by the card's
 * UARTs as Linux's UPF_SHARE_IRQ) or, pci set, the socket's qualified PCI
 * line (a shared claim and a chain member, as a PCI UART). Returns the COM
 * index (COMn = index + 1), -errno when no slot is free or the arguments are
 * wrong; a UART that fails its probe stays listed with its reason. */
int com_pccard_add(uint32_t base, unsigned irq, bool pci, uint32_t clock, int lease, gen_t lease_generation);
/* The card left or its driver stopped (serial8250_unregister_port): the
 * handler and IRQ lease go now; an open owner sees -ENODEV from now on and
 * the slot is freed when it closes. */
void com_pccard_remove(unsigned index);
/* Standby (serial8250_suspend_port / serial8250_resume_port): the card
 * loses power; an open port is reprogrammed with its line settings. */
void com_pccard_suspend(unsigned index);
int com_pccard_resume(unsigned index);
void com_init(void);
int com_admit(const struct com_resource *, const struct com_io *);
/* f1-109 producer submits assigned PNP0500/PNP0501 resources; no ISA isolation. */
int com_pnp_assigned(const char *id, uint32_t base, uint32_t length, unsigned irq);
void com_bda_discover(const uint16_t bases[4]);
void com_pci_discover(const struct pci_func *);
bool com_snapshot(unsigned index, struct ciuki_com_status *, const char **reason);
bool com_legacy_attach(unsigned irq, irq_handler_t logger) __attribute__((weak));
int com_open(unsigned index, uint32_t *generation);
int com_lease_open(unsigned index, unsigned owner, uint32_t id,
                   uint32_t *generation, const char **reason);
bool com_owner_snapshot(unsigned index, struct ciuki_com_owner *);
/* Consume immutable, assigned f1-109 facts. No firmware evaluation here. */
int com_firmware_assigned(const struct ciuki_firmware_record *);
void com_peripherals_start(void);
int com_mouse_attach(unsigned index, unsigned protocol, const char **reason);
void com_mouse_detach(unsigned index);
void com_close(unsigned index, uint32_t generation);
int com_transfer(unsigned index, uint32_t generation, void *, unsigned bytes, bool write);
bool com_transmitter_idle(unsigned index, uint32_t generation);
/* Exclusive VM consumer acknowledges the native sticky line-error summary. */
int com_vm_line_errors(unsigned index, uint32_t generation);
int com_wait(unsigned index, uint32_t generation, bool write, unsigned timeout_ms,
             bool (*cancelled)(void));
/* fx-gap61 w32r2: WaitCommEvent; timeout_ms 0 polls, CIUKI_COM_WAIT_FOREVER
 * waits until an event, a mask change (events 0), close or cancellation. */
int com_wait_event(unsigned index, uint32_t generation, struct ciuki_com_event *, bool (*cancelled)(void));
int com_control(unsigned index, uint32_t generation, uint32_t op, void *record, unsigned size, bool writable);
/* fx-gap61 w32r4: one bounded step of a Win32 COM ReadFile/WriteFile (COM_TRANSFER);
 * data is a kernel buffer of t->bytes (<= CIUKI_COM_QUEUE). */
int com_transfer_step(unsigned index, uint32_t generation, struct ciuki_com_transfer *t, void *data,
                      bool (*cancelled)(void));
int com_device_open(struct file_description *, uint32_t flags);
void com_device_close(struct file_description *);
int com_rw_user(struct file_description *, uint32_t address, uint32_t bytes, bool write);
int com_transfer_user(struct file_description *, struct ciuki_com_transfer *, bool (*cancelled)(void));
int com_devctl(struct process *, int32_t fd, uint32_t op, uint32_t address, uint32_t bytes);
#endif
