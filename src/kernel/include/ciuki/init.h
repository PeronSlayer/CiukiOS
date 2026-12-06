/* F1 boot activation and firmware queue bridge.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_INIT_H
#define CIUKI_INIT_H
#include <stdint.h>
#include <stdbool.h>
#include "sync.h"

#define ACTIVATION_LEDGER_MAX 32u
enum activation_kind { ACTIVATION_DEVICE, ACTIVATION_STORAGE, ACTIVATION_MOUNT, ACTIVATION_STORAGE_IDENTITY };
struct activation_entry {
    enum activation_kind kind;
    uint32_t seq;
    const char *device, *result, *reason;
    uint64_t tick;
    bool safe_flag_before;
    int error;
    bool required, present, quarantined;
    unsigned disk, partition, drive, type;
    uint32_t reasons, read_sequence;
    uint64_t writes, writes_before_gate;
    bool readonly, read_gate, qualified;
};

struct drivers_state {
    uint32_t boot_flags, flag_sequence, fb_sequence, input_sequence, ata_sequence;
    unsigned optional_activations;
    int fb_error, input_error, ata_error, firmware_error;
    bool initialized, safe, fb_called, ata_called, firmware;
    bool input_fallback;
    /* fx-e500in: platform-detected input probes native first; handback is
     * the firmware fallback after the native driver released the 8042. */
    bool native_first, input_handback;
    int native_error;
};
void drivers_init(void);
void drivers_snapshot(struct drivers_state *out);
/* Effective input owner during and after activation. The copied loader
 * request/flags remain unchanged, including when native fallback is used. */
bool drivers_input_firmware(void);
/* fx-e500in: native-first activation (loader platform match without FORCED
 * or Safe mode) and whether the native driver handed the 8042 back. */
bool drivers_input_native_first(void);
bool drivers_input_handback(void);
/* Boot-task-owned, append-only ledger; immutable after drivers_init returns.
 * The flag snapshot precedes its driver entries in activation sequence. */
unsigned drivers_activation_count(void);
const struct activation_entry *drivers_activation_get(unsigned index);
bool drivers_activation_ordered(void);
void drivers_storage_add(struct activation_entry entry);
const struct activation_entry *drivers_mount_get(unsigned drive);
uint32_t rec_premature_records(void);
/* Called before the scheduler creates any resumable protected frames. */
void stackprot_init(void);

struct fwinput_event;
int fwinput_adapter_init(void);
gen_t fwinput_adapter_generation(void);
unsigned fwinput_adapter_step(void); /* bounded thread-context poll */
bool input_firmware_begin(gen_t generation);
void input_firmware_event(const struct fwinput_event *event, gen_t generation);
void input_firmware_loss(uint64_t lost);
void input_firmware_disable(gen_t generation);
#endif
