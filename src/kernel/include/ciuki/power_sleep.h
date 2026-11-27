/* Reversible device power transaction; kernel private. */
#ifndef CIUKI_POWER_SLEEP_H
#define CIUKI_POWER_SLEEP_H
#include <stdbool.h>
#include <stdint.h>
bool net_power_resume_ready(void);
int net_power_suspend(void);
int net_power_resume(void);
bool audio_power_resume_ready(void);
int audio_power_suspend(void);
int audio_power_resume(void);
bool usb_power_resume_ready(void);
int usb_power_suspend(void);
int usb_power_resume(void);
bool ata_power_resume_ready(void);
int ata_power_suspend(void);
int ata_power_quiesce(void); /* storage fence: submissions refused, bus mastering and IRQ stopped or revoked; terminal */
int power_devices_quiesce_terminal(void); /* core/power_quiesce.c: the platform stop plus the ATA fence (call 73 only) */
/* fx-hlautorun: the step of the last terminal quiesce that refused, as a
 * CIUKI_POWER_COMPONENT_* code with its instance (the ATA channel) and
 * negative errno; all zero when it completed. */
struct power_refusal { uint32_t component, instance; int error; };
void power_devices_refusal(struct power_refusal *);
int power_devices_quiesce_preflight(struct power_refusal *); /* read-only; the step expected to refuse */
/* The read-only preflight predicates of each terminal quiesce step (no
 * lock, no state change; the errno of a refusal that is certain, else 0),
 * defined by each owner beside its *_power_quiesce, and the ATA channel
 * that refused the last fence (UINT32_MAX when none; drivers/ata.c). */
int net_power_quiesce_blocked(void);
int audio_power_quiesce_blocked(void);
int usb_power_quiesce_blocked(void);
int ata_power_quiesce_blocked(uint32_t *channel);
uint32_t ata_power_refused_channel(const char **cause);
void ata_power_context_lost(void);
int ata_power_resume(void);
int power_devices_suspend(void);
int power_devices_resume(void);
void power_devices_resume_failed(void);
int power_devices_display_prepare(void);
void power_devices_display_finish(void);
uint32_t acpi_arch_wake_prepare(void);
int acpi_arch_sleep_enter(int (*enter)(void *),void *arg);
#endif
