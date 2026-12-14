/* Per-VM device state; no physical I/O. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOSVM_DEVICES_H
#define CIUKI_DOSVM_DEVICES_H
#include <ciuki/dosvm.h>
#define DOSVM_KBD_BYTES 1152u /* legacy cvgp capacity: all held-key releases fit */
/* Bounded observational make-to-break exposure records (dosvm_kbd.c). */
#define DOSVM_KBD_DOWN 8u
#define DOSVM_KBD_AHEAD 256u /* fx-b2acc: key events typed before the guest's DOS can read (half kept for breaks) */
#define DOSVM_KBD_EXPOSURES 8u
enum dosvm_key_reason { DOSVM_KEY_BIOS, DOSVM_KEY_UNCALIBRATED, DOSVM_KEY_QUEUED,
    DOSVM_KEY_NO_FOREGROUND, DOSVM_KEY_LIVE };
/* INT 33h callback continuation F000:1020 (INT FD; HLT). F000:1000-1011 is the
 * f3-03 EMS entry and its EMMXXXX0 name: sharing 1000h sent every callback
 * RETF into the EMS service (f3-01 host finding, 2026-10-11). */
#define DOSVM_MOUSE_RETURN 0x1020u
struct dosvm_pit_channel {
    uint32_t reload, phase, pending;
    uint16_t latch;
    uint8_t access, mode, write_phase, read_phase, latch_phase, write_byte, status;
    bool latched, status_latched, null_count, bcd, gate, running, out, load;
};
/* One PIC request and at most one following coalesced request. HLT may
 * wait for a future edge. fx-duke-t23: the oscillator follows wall time, so
 * an off-CPU runnable VM finds at most these two requests when it resumes. */
#define DOSVM_PIT_OWED_MAX 2u
#define DOSVM_PIT_HZ 1193182u
struct dosvm_pit {
    struct dosvm_pit_channel channel[3];
    uint8_t speaker;
    uint32_t owed, owed_max;
    uint64_t edges, dropped_ticks, clocks, reinjected, lost_edges, irq0_clock; /* dropped_ticks: retained legacy statistic */
    uint64_t foreground_cycles, irq0_guest;
    uint64_t guest_at, cycle_fraction, us, halt_stamp, halt_edges;
    uint32_t clock_fraction;
    bool irq0_paced, halted;
    uint8_t refresh; /* fx-port61: 61h bit 4 flip-flop, one change per read */
    uint64_t refresh_edges; /* counter 1 periods since that read */
    uint32_t io_delay_us;   /* fx-exitcost: ISA cycle time retired, applied at the next sync */
    /* fx-duke-t23: the oscillator follows wall time (TSC) while the VM is
     * not parked; wall_at is the last sync's stamp, lead the cycles the
     * oscillator ran ahead of wall time through the CPU+ISA floor. */
    uint64_t wall_at, lead;
    bool wall_set;          /* wall_at holds a calibrated stamp */
    /* fx-duke-t23: the VM's own time, the previous oscillator clock (native
     * guest and I/O execution, ISA credit, HLT, parked I/O credit): keyboard
     * diagnostics measure guest exposure, not wall time. */
    uint64_t exec_us, exec_fraction;
};
struct dosvm_kbd {
    uint8_t bytes[DOSVM_KBD_BYTES], held[64];
    unsigned head, count;
    /* fx-b2acc: type-ahead (dosvm_kbd.c kbd_emit). Host key events wait here,
     * in order, from the VM's creation until its DOS reports ready or
     * something blocks for keyboard input; then they load into the 8042 as
     * if typed at that moment. Entry: scan code | 0x8000 for a make.
     * ahead_open: the wait is over (events pass once the queue is empty);
     * ahead_events/ahead_dropped/ahead_tick feed the one [dosvm] type-ahead
     * record of a VM that held any. */
    uint16_t ahead[DOSVM_KBD_AHEAD];
    uint16_t ahead_head, ahead_count;
    bool ahead_open;
    uint32_t ahead_events, ahead_dropped;
    uint64_t ahead_tick;
    uint8_t command, output, controller_pending, keyboard_pending, scan_set, leds, last;
    bool scanning, enabled;
    uint8_t bios_prefix, shift;
    uint8_t alt_value;
    bool alt_digits, altgr;
    uint32_t reads; /* bytes consumed from port 60h, including synthetic INT 9 */
    uint64_t overflows;
    /* fx-dosvm-beta1: the 8042 output buffer. A byte read while its IRQ 1
     * handler runs stays in the data register (repeat reads and a chained
     * BIOS INT 9 see it) until the handler returns; then the next byte
     * loads. serial numbers each loaded byte; bios_seen marks the current
     * one as translated by the synthetic INT 9. Counters feed [dosvm] kbd. */
    bool consumed, bios_seen, signaled; /* one IRQ request per output byte */
    uint32_t serial;
    struct dosvm_kbd_stats {
        uint32_t events, queued, reads60, reads64, repeats, bios, raised, delivered, eoi, drops, flushed, paced, partial;
    } stats, logged;
    uint64_t obf_tick, log_tick;
    /* fx-keyhold: head_seq numbers the byte at the head of the queue. A key
     * pressed on the host has a slot from its make until the guest reads its
     * break: make_seq/break_seq locate the two in the queue, since is the
     * guest time (PIT timeline, low 32 bits of us) the make was read. catchup
     * means guest code first read it from port 60h (not only the ROM INT 9)
     * after the release was already queued, collapsing the physical press.
     * guest/foreground also detect a make read in IRQ1 with no foreground
     * execution before its break reaches the head (fx-acc21). A live press
     * with foreground progress is recorded separately. These fields only
     * classify exposure; they never delay a break (fx-dukekeys). */
    uint32_t head_seq;
    /* One decision per break reaching the head, never per poll/IRQ.
     * IRQ-side producers only copy scalars; the ordinary reporter drains
     * this bounded FIFO, counting overwritten diagnostics separately. */
    struct dosvm_key_exposure {
        uint64_t foreground, excluded;
        uint32_t seq, us, hold;
        uint16_t code;
        uint8_t bits, return_bits, reason; /* 0 V86, 1 unknown PM stack, 16/32 SS.B */
    } exposure[DOSVM_KBD_EXPOSURES];
    unsigned exposure_head, exposure_count;
    uint32_t exposure_lost;
    struct dosvm_kbd_down {
        uint16_t code;
        bool made, released, catchup, guest;
        uint8_t bits;
        uint32_t make_seq, break_seq, since;
        uint64_t foreground;
    } down[DOSVM_KBD_DOWN];
    /* fx-stuckfire: modifiers (INPUT_SHIFT_CODES bits) pressed by the shift
     * re-synchronisation of a VM that regained the window input, and the
     * relayed stream position then (dosvm_input_shift_sync). A relayed event
     * after the physical release ends one whose break the desktop kept. */
    uint8_t synced;
    uint32_t synced_seq;
};
struct dosvm_mouse {
    int32_t x, y, motion_x, motion_y, fraction_x, fraction_y, visible;
    uint16_t min_x, max_x, min_y, max_y, ratio_x, ratio_y;
    uint16_t mask, callback_cs, callback_ip, pending_mask, screen_mask, cursor_mask;
    uint8_t buttons, text_type;
    int16_t wheel, callback_wheel;
    uint16_t wheel_x, wheel_y;
    uint16_t pressed[3], released[3], press_x[3], press_y[3], release_x[3], release_y[3];
    bool active, callback_pm;
    uint16_t callback_ss, callback_sp;
    unsigned callback_depth;
    struct v86_frame saved;
};
/* fx-stuckfire: one session's input ledger, reported once when the VM is
 * destroyed ([dosvm] input-audit, dosvm_input_audit_report). Mouse counters
 * are per button (left, right, middle), keyboard counters per key class
 * (DOSVM_KEYCLASS_*). Every field only counts; none changes delivery. */
enum { DOSVM_KEYCLASS_MOD, DOSVM_KEYCLASS_EXT, DOSVM_KEYCLASS_STD, DOSVM_KEYCLASSES };
enum dosvm_release_why { DOSVM_RELEASE_FOCUS, DOSVM_RELEASE_FULLSCREEN, DOSVM_RELEASE_RESYNC, DOSVM_RELEASE_WHYS };
struct dosvm_input_audit {
    uint32_t presses[3], releases[3];   /* button edges applied to the INT 33h state */
    uint32_t forced[3];                 /* releases a focus/full-screen/resync release synthesized */
    uint32_t merged[3];                 /* a release applied before any guest read saw its press */
    uint32_t refused[3];                /* a release refused while the VM held the button (0 by design) */
    uint32_t makes[DOSVM_KEYCLASSES], breaks[DOSVM_KEYCLASSES], repeats[DOSVM_KEYCLASSES];
    uint32_t key_forced[DOSVM_KEYCLASSES];   /* breaks a release synthesized for held keys */
    uint32_t key_dropped[DOSVM_KEYCLASSES];  /* breaks refused by a full keyboard (0 by design) */
    uint32_t make_dropped;              /* makes refused (full FIFO, scanning disabled) */
    uint32_t deferred;                  /* events the keyboard kept while the guest inhibited it (8042 ADh) */
    uint32_t relay_ignored;             /* desktop copies of full-screen input not applied twice */
    uint32_t restore_kept;              /* INT 33h 17h restores that kept the live button state */
    uint32_t releases_at[DOSVM_RELEASE_WHYS];   /* releases run, by cause */
    uint32_t held_keys_at[DOSVM_RELEASE_WHYS], held_buttons_at[DOSVM_RELEASE_WHYS]; /* still held then */
    /* fx-stuckfire r2: the shift state re-synchronised to the physical one
     * when the VM regained the input (VKD), modifier makes it pressed, BIOS
     * toggle bytes it corrected, and synced modifiers released because the
     * desktop kept their break (dosvm_input_shift_sync). */
    uint32_t shift_runs, shift_pressed, toggles_set, shift_late;
    /* At the stop, before any release: keys and buttons the VM holds that
     * the device does not (a lost release), and bytes the guest has not read. */
    uint32_t held_keys_end, held_buttons_end, queued_end;
    uint32_t logged_sum;                /* counters at the last checkpoint record */
    uint8_t unread;                     /* buttons pressed since the guest's last button read */
    bool forcing, ended, reported;   /* reported: a retried destroy logs once */
};
unsigned dosvm_keyclass(unsigned code);
void dosvm_input_release(struct dosvm *, enum dosvm_release_why);
void dosvm_input_shift_sync(struct dosvm *);
void dosvm_input_shift_settle(struct dosvm *, uint32_t sequence);
void dosvm_input_audit_end(struct dosvm *);
void dosvm_input_audit_report(struct dosvm *);
void dosvm_input_audit_checkpoint(struct dosvm *, enum dosvm_release_why);
int dosvm_joystick_port(struct dosvm *, uint16_t, unsigned, bool, uint32_t *, void *) __attribute__((weak));
int dosvm_joystick_bios(struct dosvm *, struct v86_frame *) __attribute__((weak));
void dosvm_pit_init(struct dosvm *);
int dosvm_pit_port(struct dosvm *, uint16_t, unsigned, bool, uint32_t *, void *);
void dosvm_pit_advance(struct dosvm *, uint64_t host_ticks);
void dosvm_pit_complete(struct dosvm *);
void dosvm_pit_sync(struct dosvm *);
void dosvm_pit_io_delay(struct dosvm *, unsigned us);
void dosvm_pit_halt(struct dosvm *, bool);
uint64_t dosvm_guest_clock(const struct dosvm *);
uint64_t dosvm_io_clock(struct dosvm *);
uint64_t dosvm_foreground_clock(struct dosvm *);
void dosvm_kbd_init(struct dosvm *);
int dosvm_kbd_port(struct dosvm *, uint16_t, unsigned, bool, uint32_t *, void *);
bool dosvm_kbd_event(struct dosvm *, unsigned code, int value);
void dosvm_kbd_ahead_open(struct dosvm *);   /* fx-b2acc: the guest can read its keyboard now */
void dosvm_kbd_release(struct dosvm *);
void dosvm_kbd_settle(struct dosvm *);
void dosvm_kbd_report(struct dosvm *);
int dosvm_kbd_bios(struct dosvm *);
bool dosvm_kbd_irq_ready(const struct dosvm *);
void dosvm_mouse_init(struct dosvm *);
int dosvm_mouse_install(struct dosvm *);
void dosvm_mouse_callback_free(struct dosvm *, uint16_t cs, unsigned ip, unsigned bytes);
void dosvm_mouse_event(struct dosvm *, int32_t dx, int32_t dy, unsigned buttons);
void dosvm_mouse_absolute(struct dosvm *, int32_t x, int32_t y);
void dosvm_mouse_wheel(struct dosvm *, int32_t delta);
int dosvm_mouse_bios(struct dosvm *, struct v86_frame *);
int dosvm_mouse_dispatch(struct dosvm *, struct v86_frame *);
int dosvm_mouse_return(struct dosvm *, struct v86_frame *);
void dosvm_mouse_text(struct dosvm *);
#endif
