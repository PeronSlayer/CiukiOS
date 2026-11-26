/* fx-irqstall: boundary between the shared-IRQ chain side
 * (audioroute_irqchain_test.c: production registry.c/work.c/irq_budget.c)
 * and the device side (audioroute_irqchain_device.c: production native.c and
 * intel8x0 over ich_irq_model.inc). */
#ifndef CIUKI_AUDIOROUTE_IRQCHAIN_H
#define CIUKI_AUDIOROUTE_IRQCHAIN_H
#include <stdbool.h>
#include <stdint.h>
/* Chain side. */
void irqchain_pio(void);              /* one port access: charge the model TSC */
void irqchain_thread_sleep(void);     /* a thread sleep with IF=1: take the asserted line */
void irqchain_release_claim(int handle, uint32_t generation);
/* Device side. */
void irqchain_device_setup(void);
void irqchain_device_prove(void);
void irqchain_device_start(void);
int irqchain_device_halt(void);
void irqchain_device_complete(void);
bool irqchain_device_level(void);
bool irqchain_device_running(void);
unsigned irqchain_device_lvi(void);
unsigned irqchain_device_sr(void);
bool irqchain_device_ack(void);
void irqchain_device_release(void);
unsigned irqchain_device_checks(void);
#endif
