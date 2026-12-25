/* Keyboard queue/focus machinery migrated from cvgp; BIOS stays synthetic.
 * Research: f3-acceptance.md. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/timing.h>
#include <ciuki/input.h>
#include "dosvm_internal.h"

/* fx-stuckfire r2: the merged physical input; absent in host builds that
 * link no input queue (no re-synchronisation then). */
#pragma weak input_physical_snapshot

/* fx-dosvm-beta1: the 8042 output buffer (IBM PS/2 Technical Reference,
 * keyboard/auxiliary controller; DOSBox keyboard.cpp read_p60/KEYDELAY). A
 * read of port 60h clears OBF but leaves the byte in the data register; the
 * controller loads the next byte from the keyboard's FIFO only later, which
 * raises IRQ 1 again. A handler that reads 60h twice, or chains to the BIOS
 * INT 9 that reads it again, therefore sees the same byte; the queue never
 * hands it the next one. "Later" is the end of the IRQ 1 handler here (its
 * IRET, dosvm_kbd_settle), or at once when no handler is running. */
static bool kbd_obf(const struct dosvm_kbd *k) { return k->count && !k->consumed; }
/* fx-dukeirq: IRQ 1 is the 8042's OBF output gated by the command byte's
 * INT bit, a level line (dosvm_irq_line): the port 60h read that clears
 * OBF, a flush or INT=0 withdraws a request not yet acknowledged. */
static void kbd_signal(struct dosvm *v)
{
    if (kbd_obf(&v->kbd) && (v->kbd.command & 1) && !v->kbd.signaled) {
        v->kbd.signaled = true;
        v->kbd.stats.raised++;
        dosvm_irq_line(v, 1, DOSVM_IRQ_KBD, true);
    }
}
/* fx-dukekeys: observe make-to-break exposure, never alter it. The former
 * 200 ms minimum stretched a tap into a held control in sampled-state
 * games. Breaks, including E0, follow the device stream at the next IRQ
 * completion boundary, without waiting for application CPU or a timer.
 * Research and the superseded policy: docs/validation/fx-dukekeys.md. */
static struct dosvm_kbd_down *kbd_down(struct dosvm_kbd *k, unsigned code)
{
    for (unsigned i = 0; i < DOSVM_KBD_DOWN; i++)
        if (k->down[i].code == code && (!code || !k->down[i].released)) return &k->down[i];
    return 0;
}
static unsigned kbd_stack_bits(struct dosvm *v, const struct trap_frame *f)
{
    struct dpmi_seg stack;
    return f->eflags & V86_VM ? 0 : dpmi_seg(v, (uint16_t)f->user_ss, &stack) ?
        (stack.big ? 32 : 16) : 1;
}
static void kbd_exposure(struct dosvm *v)
{
    struct dosvm_kbd *k = &v->kbd;
    if (!k->count || k->consumed) return;
    for (unsigned i = 0; i < DOSVM_KBD_DOWN; i++) {
        struct dosvm_kbd_down *d = &k->down[i];
        if (!d->code || !d->released || d->break_seq != k->head_seq) continue;
        uint64_t foreground = d->guest && g_tsc_per_ms ? dosvm_foreground_clock(v) - d->foreground : 0;
        unsigned reason = !d->guest ? DOSVM_KEY_BIOS : !g_tsc_per_ms ? DOSVM_KEY_UNCALIBRATED :
            d->catchup ? DOSVM_KEY_QUEUED : !foreground ? DOSVM_KEY_NO_FOREGROUND : DOSVM_KEY_LIVE;
        uint32_t exposure = (uint32_t)v->pit.exec_us - d->since;
        if (d->guest && g_tsc_per_ms && !foreground) {
            if (!d->catchup) k->stats.partial++;
        }
        if (k->exposure_count == DOSVM_KBD_EXPOSURES) {
            k->exposure_head = (k->exposure_head + 1) % DOSVM_KBD_EXPOSURES;
            k->exposure_count--; k->exposure_lost++;
        }
        struct dosvm_key_exposure *e = &k->exposure[(k->exposure_head + k->exposure_count++) % DOSVM_KBD_EXPOSURES];
        *e = (struct dosvm_key_exposure){.foreground = foreground,
            .excluded = v->perf.return_unproven_cycles + v->perf.return_pending_cycles,
            .seq = k->head_seq, .us = exposure,
            .hold = 0,
            .code = d->code, .bits = d->bits,
            .return_bits = (uint8_t)kbd_stack_bits(v, &v->perf.return_frame), .reason = (uint8_t)reason};
        return;
    }
}
static void kbd_ahead_drain(struct dosvm *v);   /* fx-b2acc, below */
static void kbd_advance(struct dosvm *v)
{
    struct dosvm_kbd *k = &v->kbd;
    if (!k->count) return;
    k->head = (k->head + 1) % DOSVM_KBD_BYTES; k->count--; k->head_seq++;
    k->consumed = k->bios_seen = k->signaled = false; k->serial++;
    k->obf_tick = g_ticks;
    kbd_exposure(v);
    kbd_signal(v);
    if (k->ahead_count && (k->ahead_open || v->info.dos_ready)) kbd_ahead_drain(v);   /* fx-b2acc: type-ahead behind a full queue */
}
/* All 127 ordinary and 127 E0 keys may need releases; Print Screen uses
 * four bytes instead of two. Reserve their complete sequences against
 * make/repeat/command floods, so a full queue cannot leave a key held. */
enum { KBD_RELEASE_RESERVE = 127u + 127u * 2u + 2u };
static bool kbd_queue(struct dosvm *v, const uint8_t *bytes, unsigned n, unsigned reserve)
{
    struct dosvm_kbd *k = &v->kbd;
    unsigned room = DOSVM_KBD_BYTES - k->count;
    if (n > room || reserve > room - n) { k->overflows++; k->stats.drops += n; return false; }
    bool empty = !k->count;
    if (empty) k->obf_tick = g_ticks;
    for (unsigned i = 0; i < n; i++) k->bytes[(k->head + k->count++) % DOSVM_KBD_BYTES] = bytes[i];
    k->stats.queued += n;
    if (empty) kbd_exposure(v);
    kbd_signal(v);
    return true;
}
/* Command replies share the ordered stream with scan codes. */
static bool kbd_queue_reply(struct dosvm *v, const uint8_t *bytes, unsigned n)
{
    return kbd_queue(v, bytes, n, KBD_RELEASE_RESERVE);
}
static uint8_t kbd_pop(struct dosvm *v, bool guest)
{
    struct dosvm_kbd *k = &v->kbd;
    /* The 8042 data register keeps its last byte after OBF clears: a game
     * that polls port 60h outside IRQ1 for "key held" sees the last make
     * code (Cosmo's title loop; QEMU hw/input/pckbd.c kbd_read_data). */
    if (!k->count) return k->last;
    uint8_t b = k->bytes[k->head];
    k->last = b;
    if (k->consumed) { k->stats.repeats++; return b; }
    k->consumed = true; k->reads++;
    for (unsigned i = 0; i < DOSVM_KBD_DOWN; i++) {
        struct dosvm_kbd_down *d = &k->down[i];
        if (!d->code) continue;
        if (!d->made && d->make_seq == k->head_seq) {
            d->made = true; d->guest = guest; d->catchup = guest && d->released;
            d->since = (uint32_t)v->pit.exec_us;
            if (guest) {
                d->foreground = dosvm_foreground_clock(v);
                /* Only a guest make without proven foreground execution
                 * needs the return-tail filter. Do not tax every later
                 * flag/port exit once that evidence has arrived. */
                if (g_tsc_per_ms) v->perf.return_watch = true;
            }
            d->bits = (uint8_t)kbd_stack_bits(v, &v->frame.tf);
        }
        else if (d->released && d->break_seq == k->head_seq) d->code = 0;
    }
    dosvm_irq_line(v, 1, DOSVM_IRQ_KBD, false); /* OBF cleared */
    if (!dosvm_irq_held(v, 1)) kbd_advance(v);
    return b;
}
void dosvm_kbd_settle(struct dosvm *v)
{
    if (v->kbd.consumed && !dosvm_irq_held(v, 1)) kbd_advance(v);
}
static bool kbd_reply(struct dosvm *v, uint8_t b) { return kbd_queue_reply(v, &b, 1); }
void dosvm_kbd_init(struct dosvm *v)
{
    memset(&v->kbd, 0, sizeof(v->kbd));
    v->kbd.command = 0x41; v->kbd.output = 3;
    v->kbd.scanning = v->kbd.enabled = true; v->kbd.scan_set = 1;
    v->kbd.last = 0xAA;   /* BAT completion: bit 7 set, no key held at start */
    v->kbd.ahead_open = true;   /* fx-b2acc: only a VM that boots its DOS waits (dosvm_boot) */
}
static bool kbd_load(struct dosvm *v, unsigned code, bool down)
{
    struct dosvm_kbd *k = &v->kbd;
    uint8_t b[6]; unsigned n = 0;
    if (code == 0x200) {
        if (!down) return true;
        const uint8_t pause[] = {0xE1,0x1D,0x45,0xE1,0x9D,0xC5};
        return kbd_queue(v, pause, sizeof(pause), KBD_RELEASE_RESERVE);
    }
    if (code == 0x137) {
        if (down) { b[n++] = 0xE0; b[n++] = 0x2A; b[n++] = 0xE0; b[n++] = 0x37; }
        else { b[n++] = 0xE0; b[n++] = 0xB7; b[n++] = 0xE0; b[n++] = 0xAA; }
    } else {
        if (code & 0x100) b[n++] = 0xE0;
        b[n++] = (code & 127) | (down ? 0 : 0x80);
    }
    /* Register before queueing for the exposure record at the break.
     * A device typematic repeat keeps the first make's slot. */
    uint32_t first = k->head_seq + k->count;
    struct dosvm_kbd_down *d = kbd_down(k, code), saved = {0};
    if (d) saved = *d;
    if (down && !d && (d = kbd_down(k, 0))) {
        saved = *d; *d = (struct dosvm_kbd_down){.code = (uint16_t)code, .make_seq = first + n - 1};
    } else if (!down && d) { d->released = true; d->break_seq = first; }
    if (kbd_queue(v, b, n, down ? KBD_RELEASE_RESERVE : 0)) return true;
    if (d) *d = saved;
    return false;
}
/* fx-b2acc: type-ahead. A Windows 98 MS-DOS Prompt is a virtual machine
 * of the running system ("Each MS-DOS-based application runs in its own
 * VM", Windows 98 Resource Kit, chapter 28, Virtual Machine Manager): DOS
 * was loaded when Windows started, the window opens at COMMAND.COM, and no
 * boot stage stands between the keys typed while it opens and the prompt.
 * A CiukiOS DOS Box boots its own DOS inside the VM, and the FreeDOS kernel
 * reads the keyboard while it does: SkipLine() calls
 * GetBiosKey(SkipConfigSeconds = 2, the kernel's default, kernel.asm),
 * which fetches any waiting key with INT 16h/00h and keeps it only when it
 * is F5 or F8 (FreeDOS kernel 2043, kernel/config.c). acc-t23 run
 * 97a28eb9 (acc-uninstall-dos, guest at 0.26 of the host's time): the
 * runner typed "MD C:\GAME" 1.6 guest seconds after the VM's creation,
 * inside that two-second check; the M was fetched and dropped, the shell
 * ran "D C:\GAME" ([dosvm] ifs-fail name=D.COM) and the case found no
 * program to remove. All 790 key events had reached the VM's keyboard.
 *
 * Key events of a VM that boots its DOS (dosvm_boot arms the wait)
 * therefore wait here, in order, until the guest's DOS reports
 * ready (dosvm_bios.c ready_record: DOSREADY.COM, the last line of
 * FDAUTO.BAT) or something blocks for keyboard input before that (INT 16h
 * 00h/10h, DOS character input through INT 28h: a question the boot asks),
 * and then load into the 8042 as if typed at that moment. F5 and F8 pressed
 * with nothing waiting go straight through, so the kernel's own boot keys
 * answer as before. Controller and keyboard command replies never wait
 * (kbd_queue_reply). The BIOS buffer keeps its 15 keys, as on any PC. */
/* fx-stuckfire: an inhibited interface (8042 ADh, or command byte bit 4)
 * holds the clock line low; the keyboard keeps scanning and keeps its make
 * and break codes in its own buffer until the controller enables it again
 * (OS/2 Museum, "IBM PC/AT 8042 Keyboard Controller Commands": "keystrokes
 * will not be lost unless the keyboard interface is disabled for extended
 * periods of time"; the disable is "typically used by keyboard interrupt
 * service routines"). Such events wait in this same ordered queue and
 * load when ADh is undone (AEh, or a command byte with bit 4 clear). Before
 * this a break typed while an IRQ 1 handler held the interface disabled
 * was dropped and its key stayed down in the game's key table. */
static bool kbd_ahead_waits(const struct dosvm *v, unsigned code)
{
    const struct dosvm_kbd *k = &v->kbd;
    if (k->ahead_count) return true;                   /* order: behind what waits */
    if (!k->enabled) return true;                      /* fx-stuckfire: the keyboard keeps it */
    if (k->ahead_open || v->info.dos_ready) return false;
    return code != 0x3F && code != 0x42;               /* F5, F8: the DOS kernel's boot keys */
}
static void kbd_ahead_drain(struct dosvm *v)
{
    struct dosvm_kbd *k = &v->kbd;
    if (!k->enabled) return;   /* fx-stuckfire: inhibited, AEh drains */
    while (k->ahead_count) {
        uint16_t e = k->ahead[k->ahead_head];
        if (!kbd_load(v, e & 0x3FFu, (e & 0x8000u) != 0)) break;   /* a full 8042: the rest follows it (kbd_advance) */
        k->ahead_head = (uint16_t)((k->ahead_head + 1u) % DOSVM_KBD_AHEAD); k->ahead_count--;
    }
}
static bool kbd_emit(struct dosvm *v, unsigned code, bool down)
{
    struct dosvm_kbd *k = &v->kbd;
    if (!kbd_ahead_waits(v, code)) return kbd_load(v, code, down);
    /* Half of the queue is kept for breaks: every make that waits can be released. */
    bool boot = !k->ahead_open && !v->info.dos_ready;
    if (k->ahead_count >= (down ? DOSVM_KBD_AHEAD / 2u : DOSVM_KBD_AHEAD)) {
        k->overflows++; k->stats.drops++;
        if (boot) k->ahead_dropped++;
        return false;
    }
    k->ahead[(k->ahead_head + k->ahead_count++) % DOSVM_KBD_AHEAD] = (uint16_t)(code | (down ? 0x8000u : 0u));
    /* The [dosvm] type-ahead record covers the boot wait only. */
    if (boot) { if (!k->ahead_events) k->ahead_tick = g_ticks; k->ahead_events++; }
    if (!k->enabled) v->input_audit.deferred++;
    if (k->ahead_open || v->info.dos_ready) kbd_ahead_drain(v);
    return true;
}
void dosvm_kbd_ahead_open(struct dosvm *v)
{
    struct dosvm_kbd *k = &v->kbd;
    if (k->ahead_open) return;
    uint32_t flags = irq_save();
    k->ahead_open = true;
    unsigned waiting = k->ahead_count, events = k->ahead_events, dropped = k->ahead_dropped;
    uint64_t held = events ? g_ticks - k->ahead_tick : 0;
    kbd_ahead_drain(v);
    irq_restore(flags);
    if (waiting) dosvm_idle_wake(v);
    if (events || dropped)
        klog("[dosvm] type-ahead vm=%u gen=%u events=%u waiting=%u dropped=%u held_ms=%llu ready=%u",
             v->info.key.id, v->info.key.generation, events, waiting, dropped,
             (unsigned long long)held, v->info.dos_ready ? 1u : 0u);
}
bool dosvm_kbd_event(struct dosvm *v, unsigned code, int value)
{
    struct dosvm_kbd *k = &v->kbd;
    if (value < 0 || value > 2 || (code != 0x200 &&
        (!code || code >= 0x180 || (code & 0x80) || !(code & 127)))) return false;
    if (code == 0x200) return value != 2 && kbd_emit(v, code, value == 1);
    unsigned bit = 1u << (code & 7);
    bool held = k->held[code >> 3] & bit;
    if ((value == 1 && held) || (!value && !held)) return true;
    if (value == 2 && !held) return false;
    /* fx-stuckfire: an inhibited interface no longer drops the event (the
     * keyboard buffers it, kbd_ahead_waits); disabled scanning (F5h) does,
     * as on the device, after the F5h release gave every held key its break. */
    struct dosvm_input_audit *a = &v->input_audit;
    unsigned kind = dosvm_keyclass(code);
    if (k->scanning && !kbd_emit(v, code, value != 0)) {
        if (value) a->make_dropped++; else a->key_dropped[kind]++;
        return false;
    }
    if (!k->scanning && value) a->make_dropped++;
    else if (value == 2) a->repeats[kind]++;
    else if (value) a->makes[kind]++;
    else a->breaks[kind]++;
    if (value) k->held[code >> 3] |= bit; else k->held[code >> 3] &= ~bit;
    k->stats.events++;
    return true;
}
/* A keyboard reset or disable (F5h, FFh) empties the keyboard's buffer. */
static void kbd_flush(struct dosvm *v)
{
    struct dosvm_kbd *k = &v->kbd;
    k->stats.flushed += k->count;
    k->head_seq += k->count; memset(k->down, 0, sizeof(k->down));
    k->head = k->count = 0; k->consumed = k->bios_seen = k->signaled = false;
    dosvm_irq_line(v, 1, DOSVM_IRQ_KBD, false);
    k->bios_prefix = 0;
}
void dosvm_kbd_release(struct dosvm *v)
{
    /* fx-dosvm-beta1: a focus or full-screen change is not a keyboard
     * reset. Bytes the guest has not read stay queued and the held keys'
     * breaks follow them. Whole sequences fit even with all valid
     * ordinary/extended keys held; only if they would not, the unread
     * input is given up (counted as drops). Pending and synthesized breaks
     * load in order; focus never synthesizes makes. */
    memset(v->kbd.down, 0, sizeof(v->kbd.down));
    unsigned need = 0;
    for (unsigned code = 1; code < 512; code++) if (v->kbd.held[code >> 3] & (1u << (code & 7)))
        need += code == 0x137 ? 4 : code & 0x100 ? 2 : 1;
    if (need > DOSVM_KBD_BYTES - v->kbd.count) { v->kbd.stats.drops += v->kbd.count; kbd_flush(v); }
    v->kbd.alt_value=0; v->kbd.alt_digits=false;
    for (unsigned code = 1; code < 512; code++) if (v->kbd.held[code >> 3] & (1u << (code & 7))) {
        unsigned kind = dosvm_keyclass(code);
        if (!v->kbd.scanning) continue;   /* F5h: the device sends nothing */
        if (kbd_emit(v, code, false)) { v->input_audit.breaks[kind]++; v->input_audit.key_forced[kind]++; }
        else v->input_audit.key_dropped[kind]++;
    }
    memset(v->kbd.held, 0, sizeof(v->kbd.held));
    v->kbd.synced = 0;   /* fx-stuckfire r2 */
}
/* fx-stuckfire: the controller enabled the interface again; the keyboard
 * sends what it kept while inhibited, in order (kbd_ahead_waits). */
static void kbd_inhibit_end(struct dosvm *v)
{
    if (v->kbd.enabled && v->kbd.ahead_count && (v->kbd.ahead_open || v->info.dos_ready)) kbd_ahead_drain(v);
}
int dosvm_kbd_port(struct dosvm *v, uint16_t port, unsigned width, bool write, uint32_t *value, void *arg)
{
    (void)arg;
    if (width != 1) return -V86_EPERM;
    struct dosvm_kbd *k = &v->kbd;
    uint8_t b = *value;
    if (!write) {
        if (port == 0x64) { k->stats.reads64++; *value = (kbd_obf(k) ? 1 : 0) | 4 | (k->controller_pending ? 8 : 0); }
        else { k->stats.reads60++; *value = kbd_pop(v, true); }
        return 0;
    }
    if (port == 0x64) {
        k->controller_pending = 0;
        switch (b) {
        case 0x20: return kbd_reply(v, k->command) ? 0 : -ENOSPC;
        case 0x60: case 0xD1: case 0xD2: k->controller_pending = b; return 0;
        case 0xAA: return kbd_reply(v, 0x55) ? 0 : -ENOSPC;
        case 0xAB: return kbd_reply(v, 0) ? 0 : -ENOSPC;
        case 0xAD: k->enabled = false; k->command |= 0x10; return 0;
        case 0xAE: k->enabled = true; k->command &= ~0x10u; kbd_inhibit_end(v); kbd_signal(v); return 0;
        case 0xA7: case 0xA8: return 0; /* AUX absent; INT33 is the mouse */
        case 0xD0: return kbd_reply(v, (k->output & ~2u) | (v->a20 ? 2 : 0)) ? 0 : -ENOSPC;
        case 0xFE: return dosvm_stop(v->info.key, DOSVM_RESET);
        default: return -V86_EPERM;
        }
    }
    if (k->controller_pending) {
        uint8_t cmd = k->controller_pending; k->controller_pending = 0;
        if (cmd == 0x60) {
            if (!(b & 1) && k->signaled && kbd_obf(k)) { /* INT=0 gates the line low */
                k->signaled = false;
                dosvm_irq_line(v, 1, DOSVM_IRQ_KBD, false);
            }
            k->command = b; k->enabled = !(b & 0x10); kbd_inhibit_end(v); kbd_signal(v); return 0;
        }
        if (cmd == 0xD2) return kbd_reply(v, b) ? 0 : -ENOSPC;
        k->output = b;
        if (!(b & 1)) return dosvm_stop(v->info.key, DOSVM_RESET);
        return dosvm_set_a20(v, b & 2);
    }
    if (k->keyboard_pending) {
        uint8_t cmd = k->keyboard_pending; k->keyboard_pending = 0;
        if (cmd == 0xF0 && b && b != 1) return kbd_reply(v, 0xFE) ? 0 : -ENOSPC;
        uint8_t reply[] = {0xFA, 1};
        if (cmd == 0xED) k->leds = b & 7; /* no physical LEDs */
        return kbd_queue_reply(v, reply, cmd == 0xF0 && !b ? 2 : 1) ? 0 : -ENOSPC;
    }
    uint8_t reply[3] = {0xFA,0xAB,0x83}; unsigned n = 1;
    switch (b) {
    case 0xED: case 0xF0: case 0xF3: k->keyboard_pending = b; break;
    case 0xEE: reply[0] = 0xEE; break;
    case 0xF2: n = 3; break;
    case 0xF4: k->scanning = true; break;
    case 0xF5: kbd_flush(v); dosvm_kbd_release(v); k->scanning = false; break;
    case 0xF6: k->scanning = true; k->leds = 0; break;
    case 0xFF: kbd_flush(v); dosvm_kbd_release(v); k->scanning = true; reply[1] = 0xAA; n = 2; break;
    case 0xFE: reply[0] = k->last; break;
    default: reply[0] = 0xFE; break;
    }
    return kbd_queue_reply(v, reply, n) ? 0 : -ENOSPC;
}
/* IBM PC AT INT 16h words for the synthetic INT 9 translation (f3-02,
 * from the window adapter it replaces): letters, Shift/Caps/Ctrl/Alt,
 * function keys with modifiers, F11/F12, Alt digits, Ctrl navigation and
 * punctuation, NumLock keypad, keypad Enter and slash. Grey keys use the 00h
 * form INT 16h AH=00h returns. https://stanislavs.org/helppc/scan_codes.html
 * s is the BIOS shift byte (0417h): 1/2 Shift, 4 Ctrl, 8 Alt, 20h Num, 40h Caps. */
static const char key_plain[0x3A] = {
    [0x01]=27, [0x02]='1', [0x03]='2', [0x04]='3', [0x05]='4', [0x06]='5', [0x07]='6',
    [0x08]='7', [0x09]='8', [0x0A]='9', [0x0B]='0', [0x0C]='-', [0x0D]='=', [0x0E]=8,
    [0x0F]=9, [0x10]='q', [0x11]='w', [0x12]='e', [0x13]='r', [0x14]='t', [0x15]='y',
    [0x16]='u', [0x17]='i', [0x18]='o', [0x19]='p', [0x1A]='[', [0x1B]=']', [0x1C]=13,
    [0x1E]='a', [0x1F]='s', [0x20]='d', [0x21]='f', [0x22]='g', [0x23]='h', [0x24]='j',
    [0x25]='k', [0x26]='l', [0x27]=';', [0x28]='\'', [0x29]='`', [0x2B]='\\', [0x2C]='z',
    [0x2D]='x', [0x2E]='c', [0x2F]='v', [0x30]='b', [0x31]='n', [0x32]='m', [0x33]=',',
    [0x34]='.', [0x35]='/', [0x37]='*', [0x39]=' ',
};
static const char key_shift[0x3A] = {
    [0x01]=27, [0x02]='!', [0x03]='@', [0x04]='#', [0x05]='$', [0x06]='%', [0x07]='^',
    [0x08]='&', [0x09]='*', [0x0A]='(', [0x0B]=')', [0x0C]='_', [0x0D]='+', [0x0E]=8,
    [0x10]='Q', [0x11]='W', [0x12]='E', [0x13]='R', [0x14]='T', [0x15]='Y', [0x16]='U',
    [0x17]='I', [0x18]='O', [0x19]='P', [0x1A]='{', [0x1B]='}', [0x1C]=13, [0x1E]='A',
    [0x1F]='S', [0x20]='D', [0x21]='F', [0x22]='G', [0x23]='H', [0x24]='J', [0x25]='K',
    [0x26]='L', [0x27]=':', [0x28]='"', [0x29]='~', [0x2B]='|', [0x2C]='Z', [0x2D]='X',
    [0x2E]='C', [0x2F]='V', [0x30]='B', [0x31]='N', [0x32]='M', [0x33]='<', [0x34]='>',
    [0x35]='?', [0x37]='*', [0x39]=' ',
};
static uint16_t navigation(unsigned scan, bool ctrl)
{
    static const uint8_t ctrl_scan[13] = {0x77, 0x8D, 0x84, 0x8E, 0x73, 0x8F, 0x74, 0x90,
                                          0x75, 0x91, 0x76, 0x92, 0x93};
    if (scan < 0x47 || scan > 0x53) return 0;
    if (scan == 0x4A) return ctrl ? 0x8E00 : 0x4A2D;
    if (scan == 0x4E) return ctrl ? 0x9000 : 0x4E2B;
    return (uint16_t)((ctrl ? ctrl_scan[scan - 0x47] : scan) << 8);
}
/* Italian 142/CP850 punctuation, matching KEYB IT (the bundled FreeDOS
 * MKEYB KEYDEFIT.H) and Microsoft's Italian layout. Letters and BIOS
 * navigation retain the existing modifier rules. No scancode is rewritten. */
static int italian_key(unsigned scan,uint8_t s,bool altgr)
{
    static const struct { uint8_t scan,plain,shift,control,altgr; } keys[]={
        {0x03,'2','"',0,0},{0x04,'3',0x9c,0,0},{0x07,'6','&',30,0},
        {0x08,'7','/',0,0},{0x09,'8','(',0,0},{0x0a,'9',')',0,0},
        {0x0b,'0','=',0,0},{0x0c,'\'','?',31,0},{0x0d,0x8d,'^',0,0},
        {0x1a,0x8a,0x82,27,'['},{0x1b,'+','*',29,']'},
        {0x27,0x95,0x87,0,'@'},{0x28,0x85,0xf8,0,'#'},
        {0x29,'\\','|',28,0},{0x2b,0x97,0xf5,0,0},
        {0x33,',',';',0,0},{0x34,'.',':',0,0},{0x35,'-','_',0,0},
        {0x56,'<','>',28,0}
    };
    if (altgr || (s&12)==12) {
        if (scan==1 || scan==0x0e || scan==0x1c)
            return (int)(scan<<8|(scan==1 ? 27 : scan==0x0e ? 8 : 13));
        if (s&3) return scan==0x1a ? 0x1a7b : scan==0x1b ? 0x1b7d : 0;
        for (unsigned i=0;i<ARRAY_SIZE(keys);i++)
            if (keys[i].scan==scan) return keys[i].altgr ? (int)(scan<<8|keys[i].altgr) : 0;
        return 0; /* CP850 has no euro sign */
    }
    /* Left Alt shortcuts use the BIOS number-row codes (7800h..8300h),
     * regardless of the installed punctuation layout. */
    if ((s&8) && scan>=0x02 && scan<=0x0d) return -1;
    for (unsigned i=0;i<ARRAY_SIZE(keys);i++) if (keys[i].scan==scan) {
        if (s&8) return (int)(scan<<8);
        if (s&4) return keys[i].control ? (int)(scan<<8|keys[i].control) : 0;
        return (int)(scan<<8|((s&3) ? keys[i].shift : keys[i].plain));
    }
    return -1;
}
static uint16_t bios_word(unsigned scan, bool extended, uint8_t s, bool italian, bool altgr)
{
    bool shift = s & 3, ctrl = s & 4, alt = s & 8;
    if (extended) {
        if (scan == 0x1C) return ctrl ? 0x1C0A : 0x1C0D;        /* keypad Enter */
        if (scan == 0x35) return 0x352F;                        /* keypad / */
        return navigation(scan, ctrl);
    }
    if (scan >= 0x3B && scan <= 0x44) {                         /* F1-F10 */
        unsigned base = alt ? 0x68 : ctrl ? 0x5E : shift ? 0x54 : 0x3B;
        return (uint16_t)((base + scan - 0x3B) << 8);
    }
    if (scan == 0x57 || scan == 0x58) {                         /* F11, F12 */
        unsigned base = alt ? 0x8B : ctrl ? 0x89 : shift ? 0x87 : 0x85;
        return (uint16_t)((base + scan - 0x57) << 8);
    }
    if (scan >= 0x47 && scan <= 0x53 && scan != 0x4A && scan != 0x4E) {
        static const char digits[] = "789-456+1230.";
        bool number = ((s & 0x20) != 0) != shift;
        return number && !ctrl && !alt ? (uint16_t)(scan << 8 | (uint8_t)digits[scan - 0x47]) : navigation(scan, ctrl);
    }
    if (scan == 0x4A || scan == 0x4E) return navigation(scan, ctrl);
    if (italian) { int word=italian_key(scan,s,altgr); if (word>=0) return (uint16_t)word; }
    if (scan >= sizeof(key_plain) || !key_plain[scan]) return 0;
    char c = key_plain[scan];
    if (alt) {
        if (scan >= 0x02 && scan <= 0x0D) return (uint16_t)((scan + 0x76) << 8); /* Alt 1..= */
        return (uint16_t)(scan << 8);
    }
    if (ctrl) {
        if (c >= 'a' && c <= 'z') return (uint16_t)(scan << 8 | (c - 'a' + 1));
        switch (scan) {
        case 0x1C: return 0x1C0A; case 0x0E: return 0x0E7F; case 0x03: return 0x0300;
        case 0x07: return 0x071E; case 0x0C: return 0x0C1F; case 0x1A: return 0x1A1B;
        case 0x2B: return 0x2B1C; case 0x1B: return 0x1B1D; default: return 0;
        }
    }
    if (scan == 0x0F) return shift ? 0x0F00 : 0x0F09;
    bool letter = c >= 'a' && c <= 'z';
    bool upper = letter ? shift != ((s & 0x40) != 0) : shift;
    return (uint16_t)(scan << 8 | (uint8_t)(upper ? key_shift[scan] : c));
}
/* f3-02: a key byte waits in the 8042 with IRQ1 requested, and the virtual
 * PIC would deliver an interrupt to an enabled guest now. The guest's INT 9
 * (the ROM stub below, or a DOS/TSR hook chained to it) is the only path from
 * the 8042 to the BIOS buffer, so a blocking INT 16h must let it run. */
bool dosvm_kbd_irq_ready(const struct dosvm *v)
{
    return kbd_obf(&v->kbd) && (v->monitor.pic[0].irr & 2u) && v86_irq_pending(&v->monitor) >= 0;
}
int dosvm_kbd_bios(struct dosvm *v)
{
    struct dosvm_kbd *k = &v->kbd;
    /* The ROM INT 9 reads port 60h as a BIOS does: behind a game handler
     * that read the byte and chained here it sees that same byte, and it
     * never translates one byte twice. */
    if (!k->count || k->bios_seen) return 0;
    uint32_t serial = k->serial;
    uint8_t b = kbd_pop(v, false); k->stats.bios++;
    if (k->serial == serial) k->bios_seen = true;
    if (b == 0xE0) { k->bios_prefix = 1; return 0; }
    if (b == 0xE1) { k->bios_prefix = 6; return 0; }
    if (k->bios_prefix > 1) { if (--k->bios_prefix == 1) { k->bios_prefix = 0; dosvm_keyboard(v->info.key,0x4500); } return 0; }
    bool extended = k->bios_prefix; k->bios_prefix = 0;
    unsigned scan = b & 127;
    bool up = b & 0x80;
    uint8_t mask = !extended && scan == 0x2A ? 2 : !extended && scan == 0x36 ? 1 : scan == 0x1D ? 4 : scan == 0x38 ? 8 : 0;
    if (mask) {
        if (extended && scan==0x38) k->altgr=!up;
        if (!extended && scan==0x38) {
            if (up && k->alt_digits && k->alt_value) dosvm_keyboard(v->info.key,k->alt_value);
            k->alt_value=0; k->alt_digits=false;
        }
        if (up) k->shift &= ~mask; else k->shift |= mask;
    }
    else if (!up && !extended && scan == 0x3A) k->shift ^= 0x40;   /* Caps Lock */
    else if (!up && !extended && scan == 0x45) k->shift ^= 0x20;   /* Num Lock */
    else if (!up && !extended && scan == 0x46) k->shift ^= 0x10;   /* Scroll Lock */
    else if (!up && b < 0x80 && !(extended && scan == 0x2A)) {
        /* Phoenix BIOS character tables: Alt+decimal keypad generates a
         * single scan-zero OEM character on release, using BDA 40:19. */
        static const int8_t digits[13]={7,8,9,-1,4,5,6,-1,1,2,3,0,-1};
        int digit=!extended && scan>=0x47 && scan<=0x53 ? digits[scan-0x47] : -1;
        if ((k->shift&8) && !k->altgr && digit>=0) {
            k->alt_value=(uint8_t)(k->alt_value*10+(unsigned)digit); k->alt_digits=true;
        } else {
            uint16_t word = bios_word(scan, extended, k->shift, v->country==39, k->altgr);
            if (word) dosvm_keyboard(v->info.key, word);
        }
    }
    int error=dosvm_write(v,0x419,&k->alt_value,1);
    return error ? error : dosvm_write(v, 0x417, &k->shift, 1);
}
/* fx-dosvm-beta1: one rate-limited record per serial window while keys
 * move, or while a byte waits unread in the output buffer for 500 ms:
 * host events, bytes queued, port 60h/64h reads (repeats: a re-read of
 * the byte a running IRQ 1 handler already took), INT 9
 * translations, IRQ 1 raised/delivered/completed (irq1=), the buffer and
 * PIC state. Drops count input given up (queue full, forced flush); paced
 * is retained as zero for log readers; partial counts live makes released
 * before any foreground execution (fx-acc21), without delaying them. */
void dosvm_kbd_report(struct dosvm *v)
{
    struct dosvm_kbd *k = &v->kbd;
    /* fx-claude-exitcost: the interval alone decides most calls (one per
     * ordinary exit); read it before the IRQ-off snapshot below. */
    if (g_ticks - k->log_tick < DOSVM_SERIAL_INTERVAL) return;
    uint32_t flags = irq_save();
    k->stats.delivered = v->monitor.stats.delivered[1];
    k->stats.eoi = k->stats.delivered - ((v->monitor.pic[0].isr & 2u) ? 1u : 0u);
    struct dosvm_kbd_stats now = k->stats, last = k->logged;
    unsigned pending = k->count;
    bool obf = kbd_obf(k), consumed = k->consumed, held = dosvm_irq_held(v, 1), vif = v86_vif(&v->monitor), pm = v->frame_pm;
    uint8_t irr = v->monitor.pic[0].irr, isr = v->monitor.pic[0].isr, imr = v->monitor.pic[0].imr, data = k->last;
    uint64_t age = pending ? g_ticks - k->obf_tick : 0;
    /* Key traffic or an unread byte opens a record; polling reads alone
     * (a delay loop on 60h) are reported only beside them. */
    bool moved = now.events != last.events || now.queued != last.queued || now.drops != last.drops ||
        now.flushed != last.flushed, stuck = pending && age >= 500;
    if ((!moved && !stuck && !k->exposure_count) || g_ticks - k->log_tick < DOSVM_SERIAL_INTERVAL) { irq_restore(flags); return; }
    struct dosvm_key_exposure exposure[DOSVM_KBD_EXPOSURES];
    unsigned count = k->exposure_count;
    uint32_t lost = k->exposure_lost;
    for (unsigned i = 0; i < count; i++) exposure[i] = k->exposure[(k->exposure_head + i) % DOSVM_KBD_EXPOSURES];
    k->exposure_head = k->exposure_count = k->exposure_lost = 0;
    k->logged = now; k->log_tick = g_ticks;
    irq_restore(flags);
    klog_periodic("[dosvm] kbd vm=%u gen=%u events=%u queued=%u in60=%u in64=%u repeats=%u int9=%u irq1=%u/%u/%u pending=%u obf=%u consumed=%u wait_ms=%llu data=%02x handler=%u irr=%02x isr=%02x imr=%02x vif=%u pm=%u drops=%u flushed=%u paced=%u partial=%u",
        v->info.key.id, v->info.key.generation, now.events - last.events, now.queued - last.queued,
        now.reads60 - last.reads60, now.reads64 - last.reads64, now.repeats - last.repeats,
        now.bios - last.bios, now.raised - last.raised, now.delivered - last.delivered, now.eoi - last.eoi,
        pending, obf, consumed, (unsigned long long)age, data, held, irr, isr, imr, vif, pm,
        now.drops - last.drops, now.flushed - last.flushed, now.paced - last.paced, now.partial - last.partial);
    static const char *const reasons[] = {"bios", "uncalibrated", "queued", "no-foreground", "live"};
    for (unsigned i = 0; i < count; i++) {
        const struct dosvm_key_exposure *e = &exposure[i];
        klog_periodic("[dosvm] key vm=%u gen=%u seq=%u code=%03x mbits=%u rbits=%u why=%s us=%u fg=%llu excluded=%llu hold=%u lost=%u",
            v->info.key.id, v->info.key.generation, e->seq, e->code, e->bits, e->return_bits, reasons[e->reason], e->us,
            (unsigned long long)e->foreground, (unsigned long long)e->excluded, e->hold, lost);
    }
}
/* fx-stuckfire: one session's input ledger. Key classes: modifiers (Ctrl,
 * Alt, Shift, Windows: Duke Nukem 3D's default Fire is Ctrl, Strafe Alt),
 * other E0 keys and Pause, and ordinary keys. */
unsigned dosvm_keyclass(unsigned code)
{
    switch (code) {
    case 0x1D: case 0x11D: case 0x38: case 0x138: case 0x2A: case 0x36: case 0x15B: case 0x15C:
        return DOSVM_KEYCLASS_MOD;
    default: return code & 0x300 ? DOSVM_KEYCLASS_EXT : DOSVM_KEYCLASS_STD;
    }
}
static bool input_key_held(const struct dosvm *v, unsigned code)
{ return code < 512 && (v->kbd.held[code >> 3] & (1u << (code & 7))); }
static bool input_physical_down(const struct input_physical *p, unsigned code)
{ return p && code < 512 && (p->down[code >> 3] & (1u << (code & 7))); }
static bool input_physical(struct input_physical *p)
{ return input_physical_snapshot && input_physical_snapshot(p); }
/* Keys and buttons the VM holds. With the physical state (p), only those
 * the device does not hold: a release that never reached the VM. */
static unsigned input_held_keys(const struct dosvm *v, const struct input_physical *p)
{
    unsigned n = 0;
    for (unsigned code = 1; code < 512; code++)
        if (input_key_held(v, code) && !input_physical_down(p, code)) n++;
    return n;
}
static unsigned input_held_buttons(const struct dosvm *v, const struct input_physical *p)
{
    unsigned n = 0;
    for (unsigned i = 0; i < 3; i++)
        if ((v->mouse.buttons & (1u << i)) && !(p && (p->buttons & (1u << i)))) n++;
    return n;
}
/* Focus loss, a full-screen entry or return, and a cut input stream end
 * every key and button the VM holds: the held keys' breaks follow the
 * unread bytes (dosvm_kbd_release), the buttons go up in the INT 33h state.
 * What was still held is counted per cause. A VM that keeps or regains the
 * input then gets the physical shift state (dosvm_input_shift_sync). */
void dosvm_input_release(struct dosvm *v, enum dosvm_release_why why)
{
    struct dosvm_input_audit *a = &v->input_audit;
    if (why < DOSVM_RELEASE_WHYS) {
        a->releases_at[why]++;
        a->held_keys_at[why] += input_held_keys(v, 0);
        a->held_buttons_at[why] += input_held_buttons(v, 0);
    }
    dosvm_kbd_release(v);
    a->forcing = true;
    dosvm_mouse_event(v, 0, 0, 0);
    a->forcing = false;
}
/* fx-stuckfire r2 (lead decision 3): a VM that regains the input gets the
 * global shift state, as Windows 98's VKD keeps it. VKD_Reflect_Hot_Key:
 * VKD "simulates key strokes to get the virtual machine to match the
 * current global shift state"; VKD_Get_Shift_State/VKD_Set_Shift_State keep
 * a shift state per VM, and setting one by hand "causes the shift state to
 * disagree with the physical state of the keyboard SHIFT keys" (Windows 95
 * DDK). A Shift, Ctrl or Alt the user still holds reaches the VM as a make,
 * in order behind what the guest has not read; nothing else is pressed
 * again (keys, buttons: the focus release stands). Caps, Num and Scroll Lock
 * are one global state on Windows 98 (VKD sets the LEDs for every keyboard,
 * Resource Kit ch. 28): the VM's BIOS toggle bits (0417h bits 4-6, and the
 * synthetic INT 9's copy) take the physical ones without a keystroke, since
 * a synthesized Caps Lock would reach a game's own IRQ 1 handler as a key
 * (Duke Nukem 3D's default Caps Lock is AutoRun). */
void dosvm_input_shift_sync(struct dosvm *v)
{
    static const uint16_t codes[INPUT_SHIFT_KEYS] = INPUT_SHIFT_CODES;
    struct input_physical p;
    if (!input_physical(&p)) return;
    struct dosvm_kbd *k = &v->kbd;
    struct dosvm_input_audit *a = &v->input_audit;
    uint32_t flags = irq_save();
    a->shift_runs++;
    for (unsigned i = 0; i < INPUT_SHIFT_KEYS; i++) {
        if (!input_physical_down(&p, codes[i]) || input_key_held(v, codes[i])) continue;
        if (dosvm_kbd_event(v, codes[i], 1) && input_key_held(v, codes[i])) {
            k->synced |= (uint8_t)(1u << i); a->shift_pressed++;
        }
    }
    k->synced_seq = p.sequence;
    uint8_t want = (uint8_t)((p.locks & 4 ? 0x40 : 0) | (p.locks & 2 ? 0x20 : 0) | (p.locks & 1 ? 0x10 : 0)), bda;
    bool mapped = !dosvm_read_resident(v, 0x417, &bda, 1);
    if ((mapped ? bda & 0x70 : k->shift & 0x70) != want) a->toggles_set++;
    k->shift = (uint8_t)((k->shift & ~0x70u) | want);
    if (mapped && (bda & 0x70) != want) {
        bda = (uint8_t)((bda & ~0x70u) | want);
        (void)dosvm_write_resident(v, 0x417, &bda, 1);
    }
    irq_restore(flags);
}
/* A modifier the re-synchronisation pressed through the window path ends
 * with its physical release, in stream order. The desktop routes a key's
 * release to the focus that received its press; this press came from the
 * kernel, so a shell that keeps the release (the Alt of an Alt+Tab that
 * landed on the DOS window) would leave it held. A relayed event later in
 * the merged queue than the release (sequence) ends it first. */
void dosvm_input_shift_settle(struct dosvm *v, uint32_t sequence)
{
    static const uint16_t codes[INPUT_SHIFT_KEYS] = INPUT_SHIFT_CODES;
    struct dosvm_kbd *k = &v->kbd;
    if (!k->synced || !sequence) return;
    struct input_physical p;
    if (!input_physical(&p)) return;
    for (unsigned i = 0; i < INPUT_SHIFT_KEYS; i++) {
        uint8_t bit = (uint8_t)(1u << i);
        if (!(k->synced & bit)) continue;
        if (!input_key_held(v, codes[i])) { k->synced &= (uint8_t)~bit; continue; }
        uint32_t up = p.modifier_up[i];
        if ((int32_t)(up - k->synced_seq) <= 0 || (int32_t)(sequence - up) <= 0) continue;
        k->synced &= (uint8_t)~bit;
        if (dosvm_kbd_event(v, codes[i], 0)) v->input_audit.shift_late++;
    }
}
/* The VM stops: keys and buttons it still holds that the device does not
 * (a key or button the user holds while the program ends is not a lost
 * release), before any return or focus release ends them, and the bytes
 * the guest has not read. */
void dosvm_input_audit_end(struct dosvm *v)
{
    struct dosvm_input_audit *a = &v->input_audit;
    if (a->ended) return;
    a->ended = true;
    struct input_physical p;
    bool physical = input_physical(&p);
    uint32_t flags = irq_save();
    a->held_keys_end = input_held_keys(v, physical ? &p : 0);
    a->held_buttons_end = input_held_buttons(v, physical ? &p : 0);
    a->queued_end = v->kbd.count + v->kbd.ahead_count;
    irq_restore(flags);
}
/* The input counters only grow: their sum changes with any of them. The
 * release and re-synchronisation runs are left out, so a focus change with
 * no input in between writes no record. */
static uint32_t input_audit_sum(const struct dosvm_input_audit *a)
{
    uint32_t sum = a->deferred + a->relay_ignored + a->make_dropped + a->restore_kept +
        a->shift_pressed + a->toggles_set + a->shift_late;
    for (unsigned i = 0; i < 3; i++)
        sum += a->presses[i] + a->releases[i] + a->forced[i] + a->merged[i] + a->refused[i];
    for (unsigned i = 0; i < DOSVM_KEYCLASSES; i++)
        sum += a->makes[i] + a->breaks[i] + a->repeats[i] + a->key_forced[i] + a->key_dropped[i];
    for (unsigned i = 0; i < DOSVM_RELEASE_WHYS; i++)
        sum += a->held_keys_at[i] + a->held_buttons_at[i];
    return sum;
}
static bool input_audit_any(const struct dosvm_input_audit *a)
{
    uint32_t any = a->deferred | a->relay_ignored | a->make_dropped | a->restore_kept;
    for (unsigned i = 0; i < 3; i++) any |= a->presses[i] | a->releases[i] | a->refused[i];
    for (unsigned i = 0; i < DOSVM_KEYCLASSES; i++) any |= a->makes[i] | a->breaks[i] | a->repeats[i] | a->key_dropped[i];
    for (unsigned i = 0; i < DOSVM_RELEASE_WHYS; i++) any |= a->releases_at[i];
    return any != 0;
}
static void input_audit_emit(struct dosvm *v, const char *at, unsigned held_keys, unsigned held_buttons, unsigned queued)
{
    const struct dosvm_input_audit *a = &v->input_audit;
    unsigned id = v->info.key.id, gen = v->info.key.generation;
    klog("[dosvm] input-audit vm=%u gen=%u at=%s part=mouse press=%u/%u/%u release=%u/%u/%u forced=%u/%u/%u merged=%u/%u/%u refused=%u/%u/%u held_end=%u restore_kept=%u",
         id, gen, at, a->presses[0], a->presses[1], a->presses[2], a->releases[0], a->releases[1], a->releases[2],
         a->forced[0], a->forced[1], a->forced[2], a->merged[0], a->merged[1], a->merged[2],
         a->refused[0], a->refused[1], a->refused[2], held_buttons, a->restore_kept);
    klog("[dosvm] input-audit vm=%u gen=%u at=%s part=keys make=%u/%u/%u break=%u/%u/%u repeat=%u/%u/%u",
         id, gen, at, a->makes[0], a->makes[1], a->makes[2], a->breaks[0], a->breaks[1], a->breaks[2],
         a->repeats[0], a->repeats[1], a->repeats[2]);
    klog("[dosvm] input-audit vm=%u gen=%u at=%s part=keyloss forced=%u/%u/%u dropped=%u/%u/%u make_dropped=%u deferred=%u relay_ignored=%u held_end=%u queued_end=%u",
         id, gen, at, a->key_forced[0], a->key_forced[1], a->key_forced[2],
         a->key_dropped[0], a->key_dropped[1], a->key_dropped[2], a->make_dropped, a->deferred,
         a->relay_ignored, held_keys, queued);
    klog("[dosvm] input-audit vm=%u gen=%u at=%s part=release focus=%u/%u/%u fullscreen=%u/%u/%u resync=%u/%u/%u shift=%u/%u/%u late=%u",
         id, gen, at, a->releases_at[0], a->held_keys_at[0], a->held_buttons_at[0],
         a->releases_at[1], a->held_keys_at[1], a->held_buttons_at[1],
         a->releases_at[2], a->held_keys_at[2], a->held_buttons_at[2],
         a->shift_runs, a->shift_pressed, a->toggles_set, a->shift_late);
}
/* fx-stuckfire r2 (lead decision 2): the same four lines, cumulative, at
 * each focus loss and full-screen return with new input since the last
 * record, so a session cut by a power-off or a crash still shows its counts
 * up to the last switch. Thread context, after the release. held_end here
 * counts what the VM still holds and the device does not (0 after a
 * release: anything else is a release that did not happen). */
void dosvm_input_audit_checkpoint(struct dosvm *v, enum dosvm_release_why why)
{
    struct dosvm_input_audit *a = &v->input_audit;
    if (a->ended || a->reported || !input_audit_any(a)) return;
    uint32_t sum = input_audit_sum(a);
    if (!sum || sum == a->logged_sum) return;
    a->logged_sum = sum;
    struct input_physical p;
    bool physical = input_physical(&p);
    uint32_t flags = irq_save();
    unsigned keys = input_held_keys(v, physical ? &p : 0), buttons = input_held_buttons(v, physical ? &p : 0);
    unsigned queued = v->kbd.count + v->kbd.ahead_count;
    irq_restore(flags);
    input_audit_emit(v, why == DOSVM_RELEASE_FOCUS ? "focus" : why == DOSVM_RELEASE_FULLSCREEN ? "fullscreen" : "resync",
                     keys, buttons, queued);
}
/* Four lines per session with any input, when the VM is destroyed. */
void dosvm_input_audit_report(struct dosvm *v)
{
    struct dosvm_input_audit *a = &v->input_audit;
    if (a->reported) return;
    a->reported = true;
    dosvm_input_audit_end(v);
    if (!input_audit_any(a)) return;
    input_audit_emit(v, "end", a->held_keys_end, a->held_buttons_end, a->queued_end);
}
