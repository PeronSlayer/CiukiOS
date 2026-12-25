/* Native PS/2 lifecycle and F1 probe boundary.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_I8042_H
#define CIUKI_I8042_H

#include "input.h"

#define I8042_REPLY_MS 200u
#define I8042_SETUP_MS 500u
#define I8042_RESENDS 2u
/* Driver-local errors; no additions to the frozen F0 syscall ABI. */
#define I8042_EIO 5
#define I8042_ETIMEDOUT 110
#define I8042_EPROTO 71
#define I8042_ENODEV 19             /* fx-e500in: no controller (Linux i8042_flush) */
/* Bounded, retained native activation evidence. Repeated step names describe
 * separate sequence phases; index is their chronological order. reset_* are
 * device configuration stages; FF/BAT is qualified AUX recovery only. */
#define I8042_INIT_STEPS 19u   /* native-first stages plus AUX reset/reprobe evidence */
#define I8042_INIT_LINE 192u
enum i8042_init_step {
    I8042_INIT_SELF_TEST, I8042_INIT_IFACE_KBD, I8042_INIT_IFACE_AUX,
    I8042_INIT_CONFIG_READ, I8042_INIT_CONFIG_WRITE, I8042_INIT_FLUSH,
    I8042_INIT_ENABLE, I8042_INIT_RESET_KBD, I8042_INIT_RESET_AUX,
    I8042_INIT_IRQ_PROOF,               /* fx-e500in: D2h/D3h loopback raised IRQ1/IRQ12 */
};
struct i8042_init_record {
    enum i8042_init_step step;
    uint32_t elapsed_ms, bytes;
    int result;
    uint8_t command, reply, first, status_before, status_after, status_reply;
    uint8_t stray_ack;                  /* controller ACK drained before device I/O */
};
/* Read-only replay: a boot-time quarantine must never be retried by a probe.
 * Records exist only for attempted hardware stages. No live port reads. */
bool i8042_init_record(unsigned index, struct i8042_init_record *out);
const char *i8042_init_step_name(enum i8042_init_step step);
void i8042_init_format(char out[I8042_INIT_LINE], unsigned index,
                      const struct i8042_init_record *record);
struct i8042_stats {
    uint64_t reads, writes, commands, resends, timeouts, stalled, drained;
    uint32_t last_elapsed_ms;
    gen_t generation;
    int last_error;
    uint8_t initial_config, config, aux_id; /* last proven PS/2 protocol: 0/3/4 */
    bool active, pending_command, quarantined, firmware;
    /* fx-e500in: a native-first failure released the claims to the firmware
     * path; handback_error is the CTR restore/keyboard F4 result. */
    bool handback;
    int handback_error;
};

/* Thread context with IF=1, after registry/scheduler initialization.
 * Firmware-first returns -ENOSYS before claims, PIC changes or port I/O.
 * Native activation transfers only the registry's exact "input" leases.
 * Mouse failure permits keyboard-only activation with AUX inhibited and
 * IRQ12 masked. Keyboard/controller failure retains claims in quarantine, except on
 * the native-first path (fx-e500in), where the initial CTR is restored and
 * the claims are released for the firmware input fallback (stats.handback). */
int i8042_init(void);
int i8042_stop(gen_t generation);
const char *i8042_backend(void);
void i8042_snapshot(struct i8042_stats *out);
int probe_input(void);
int probe_input_fault(void);

/* Supervisor-only, runtime-selected input-fault fixture. There is no hook
 * installed in normal operation. A fixture has private state and no physical
 * claims/IRQs: callbacks MUST be fake I/O, never firmware or physical ports.
 * It exercises the same command engine, capture and queue as the native
 * backend. Begin requires the complete valid f1:input-fault selector.
 * A single fixture uses reserved private storage, independent of the small
 * kernel heap and native activation. End clears that storage and callbacks;
 * it cannot recover/reset the physical backend.
 * now returns nominal millisecond ticks; pause must return with IF=1 and
 * permit other tasks to run. Callback storage is pinned until end. */
struct i8042_test_io {
    uint8_t (*read)(void *arg, uint16_t port);
    void (*write)(void *arg, uint16_t port, uint8_t byte);
    uint64_t (*now)(void *arg);
    void (*pause)(void *arg);
};
int i8042_fault_begin(const struct i8042_test_io *io, void *arg);
int i8042_fault_command(bool aux, uint8_t byte);
int i8042_fault_capture(uint8_t status, uint8_t byte);
bool i8042_fault_read(struct input_event *out);
void i8042_fault_snapshot(struct i8042_stats *driver, struct input_stats *queue);
void i8042_fault_end(void);

#endif
