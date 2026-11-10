/* Keyboard queue/focus machinery migrated from cvgp; BIOS stays synthetic.
 * Research: f3-acceptance.md. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/timing.h>
#include "dosvm_internal.h"

/* fx-dosvm-beta1: the 8042 output buffer (IBM PS/2 Technical Reference,
 * keyboard/auxiliary controller; DOSBox keyboard.cpp read_p60/KEYDELAY). A
 * read of port 60h clears OBF but leaves the byte in the data register; the
 * controller loads the next byte from the keyboard's FIFO only later, which
 * raises IRQ 1 again. A handler that reads 60h twice, or chains to the BIOS
 * INT 9 that reads it again, therefore sees the same byte; the queue never
 * hands it the next one. "Later" is the end of the IRQ 1 handler here (its
 * IRET, dosvm_kbd_settle), or at once when no handler is running. */
static bool kbd_obf(const struct dosvm_kbd *k) { return k->count && !k->consumed && !k->hold_until; }
static void kbd_signal(struct dosvm *v)
{
    if (kbd_obf(&v->kbd) && (v->kbd.command & 1)) {
        if (!(v->monitor.pic[0].irr & 2u)) v->kbd.stats.raised++;
        dosvm_irq_raise(v->info.key, 1);
    }
}
/* fx-keyhold: a key's make and break can reach the guest back to back when
 * the VM did not run while the host key was down (descheduled, or IRQ 1
 * deferred): Raptor (DOS/4GW, f3fbac42 run be88e53e) read 15h and 95h in
 * one record interval and never saw Y at "Abort Mission?", because it polls
 * its INT 9 key table once per frame. A break whose make the guest read less
 * than DOSVM_KBD_HOLD_US of guest time ago therefore waits in the keyboard
 * (no OBF, no IRQ 1) until the hold has elapsed; dosvm_kbd_clock releases it
 * as the PIT timeline advances. Only a make that guest code read from port
 * 60h (the game's own handler, or a poll) after its release was already
 * queued is paced. fx-acc21 also counts a make read in IRQ1 when no
 * foreground CPU interval occurred before its break reaches the head:
 * executing the handler or descheduling it is not an application sample.
 * A live press with foreground progress keeps its later release timing.
 * Otherwise a synthetic hold
 * can carry the triggering make into a dialog's next-key wait (Duke II,
 * fx-acc19). When only the ROM INT 9
 * translated it, the key is a character in the BIOS buffer and nothing in
 * the guest tracks its press, so DOS typing keeps its speed. fx-acc18:
 * 200 ms matches the acceptance driver's press duration and covers the
 * sampled last-scan overwrite found by fx-wackyesc, whose fix had not
 * reached img18. It stays below the minimum typematic delay (250 ms,
 * keyboard command F3h). A naturally longer press is unchanged; a short
 * press can be lengthened, without generating repeats. This is a bounded
 * input policy, not a guarantee for arbitrarily slow pollers. Makes,
 * typematic repeats and command replies are never held; a held sequence is
 * the whole break (E0 included), and nothing behind it moves ahead. */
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
static void kbd_pace(struct dosvm *v)
{
    struct dosvm_kbd *k = &v->kbd;
    k->hold_until = 0;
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
            d->catchup = true; d->since = (uint32_t)v->pit.exec_us;
        }
        uint32_t held = (uint32_t)v->pit.exec_us - d->since;
        if (d->made && d->catchup && held < DOSVM_KBD_HOLD_US) {
            k->hold_until = v->pit.exec_us + (DOSVM_KBD_HOLD_US - held); k->stats.paced++;
        }
        if (k->exposure_count == DOSVM_KBD_EXPOSURES) {
            k->exposure_head = (k->exposure_head + 1) % DOSVM_KBD_EXPOSURES;
            k->exposure_count--; k->exposure_lost++;
        }
        struct dosvm_key_exposure *e = &k->exposure[(k->exposure_head + k->exposure_count++) % DOSVM_KBD_EXPOSURES];
        *e = (struct dosvm_key_exposure){.foreground = foreground,
            .excluded = v->perf.return_unproven_cycles + v->perf.return_pending_cycles,
            .seq = k->head_seq, .us = exposure,
            .hold = k->hold_until ? (uint32_t)(k->hold_until - v->pit.exec_us) : 0,
            .code = d->code, .bits = d->bits,
            .return_bits = (uint8_t)kbd_stack_bits(v, &v->perf.return_frame), .reason = (uint8_t)reason};
        return;
    }
}
static void kbd_unhold(struct dosvm *v)
{
    if (!v->kbd.hold_until) return;
    v->kbd.hold_until = 0; v->kbd.obf_tick = g_ticks;
    kbd_signal(v);
}
void dosvm_kbd_clock(struct dosvm *v)
{
    if (v->kbd.hold_until && v->pit.exec_us >= v->kbd.hold_until) kbd_unhold(v);
}
static void kbd_advance(struct dosvm *v)
{
    struct dosvm_kbd *k = &v->kbd;
    if (!k->count) return;
    k->head = (k->head + 1) % DOSVM_KBD_BYTES; k->count--; k->head_seq++;
    k->consumed = k->bios_seen = false; k->serial++;
    k->obf_tick = g_ticks;
    kbd_pace(v);
    kbd_signal(v);
}
static bool kbd_queue(struct dosvm *v, const uint8_t *bytes, unsigned n)
{
    struct dosvm_kbd *k = &v->kbd;
    if (n > DOSVM_KBD_BYTES - k->count) { k->overflows++; k->stats.drops += n; return false; }
    bool empty = !k->count;
    if (empty) k->obf_tick = g_ticks;
    for (unsigned i = 0; i < n; i++) k->bytes[(k->head + k->count++) % DOSVM_KBD_BYTES] = bytes[i];
    k->stats.queued += n;
    if (empty) kbd_pace(v);
    kbd_signal(v);
    return true;
}
/* A command reply follows any held break at once: the guest is talking to
 * the keyboard and waits for the reply. */
static bool kbd_queue_reply(struct dosvm *v, const uint8_t *bytes, unsigned n)
{
    kbd_unhold(v);
    return kbd_queue(v, bytes, n);
}
static uint8_t kbd_pop(struct dosvm *v, bool guest)
{
    struct dosvm_kbd *k = &v->kbd;
    /* The 8042 data register keeps its last byte after OBF clears: a game
     * that polls port 60h outside IRQ1 for "key held" sees the last make
     * code (Cosmo's title loop; QEMU hw/input/ps2.c ps2_read_data). A held
     * break has not reached the controller yet. */
    if (!k->count || k->hold_until) return k->last;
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
    v->monitor.pic[0].irr &= ~2u;
    v->irq.owed &= ~2u;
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
}
static bool kbd_emit(struct dosvm *v, unsigned code, bool down)
{
    struct dosvm_kbd *k = &v->kbd;
    uint8_t b[6]; unsigned n = 0;
    if (code == 0x200) {
        if (!down) return true;
        const uint8_t pause[] = {0xE1,0x1D,0x45,0xE1,0x9D,0xC5};
        return kbd_queue(v, pause, sizeof(pause));
    }
    if (code == 0x137) {
        if (down) { b[n++] = 0xE0; b[n++] = 0x2A; b[n++] = 0xE0; b[n++] = 0x37; }
        else { b[n++] = 0xE0; b[n++] = 0xB7; b[n++] = 0xE0; b[n++] = 0xAA; }
    } else {
        if (code & 0x100) b[n++] = 0xE0;
        b[n++] = (code & 127) | (down ? 0 : 0x80);
    }
    /* fx-keyhold: register before queueing, so an empty queue paces the
     * break it is given. A typematic repeat keeps the first make's slot. */
    uint32_t first = k->head_seq + k->count;
    struct dosvm_kbd_down *d = kbd_down(k, code), saved = {0};
    if (d) saved = *d;
    if (down && !d && (d = kbd_down(k, 0))) {
        saved = *d; *d = (struct dosvm_kbd_down){.code = (uint16_t)code, .make_seq = first + n - 1};
    } else if (!down && d) { d->released = true; d->break_seq = first; }
    if (kbd_queue(v, b, n)) return true;
    if (d) *d = saved;
    return false;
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
    if (k->enabled && k->scanning && !kbd_emit(v, code, value != 0)) return false;
    if (value) k->held[code >> 3] |= bit; else k->held[code >> 3] &= ~bit;
    k->stats.events++;
    return true;
}
/* A keyboard reset or disable (F5h, FFh) empties the keyboard's buffer. */
static void kbd_flush(struct dosvm *v)
{
    struct dosvm_kbd *k = &v->kbd;
    k->stats.flushed += k->count;
    k->head_seq += k->count; k->hold_until = 0; memset(k->down, 0, sizeof(k->down));
    k->head = k->count = 0; k->consumed = k->bios_seen = false;
    v->monitor.pic[0].irr &= ~2u;
    v->irq.owed &= ~2u;
    k->bios_prefix = 0;
}
void dosvm_kbd_release(struct dosvm *v)
{
    /* fx-dosvm-beta1: a focus or full-screen change is not a keyboard
     * reset. Bytes the guest has not read stay queued and the held keys'
     * breaks follow them. Whole sequences fit even with all valid
     * ordinary/extended keys held; only if they would not, the unread
     * input is given up (counted as drops). fx-keyhold: no break stays
     * held across the change; the pending and synthesized breaks load in
     * order. */
    kbd_unhold(v); memset(v->kbd.down, 0, sizeof(v->kbd.down));
    unsigned need = 0;
    for (unsigned code = 1; code < 512; code++) if (v->kbd.held[code >> 3] & (1u << (code & 7)))
        need += code == 0x137 ? 4 : code & 0x100 ? 2 : 1;
    if (need > DOSVM_KBD_BYTES - v->kbd.count) { v->kbd.stats.drops += v->kbd.count; kbd_flush(v); }
    v->kbd.alt_value=0; v->kbd.alt_digits=false;
    for (unsigned code = 1; code < 512; code++) if (v->kbd.held[code >> 3] & (1u << (code & 7)))
        kbd_emit(v, code, false);
    memset(v->kbd.held, 0, sizeof(v->kbd.held));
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
        case 0xAE: k->enabled = true; k->command &= ~0x10u; kbd_signal(v); return 0;
        case 0xA7: case 0xA8: return 0; /* AUX absent; INT33 is the mouse */
        case 0xD0: return kbd_reply(v, (k->output & ~2u) | (v->a20 ? 2 : 0)) ? 0 : -ENOSPC;
        case 0xFE: return dosvm_stop(v->info.key, DOSVM_RESET);
        default: return -V86_EPERM;
        }
    }
    if (k->controller_pending) {
        uint8_t cmd = k->controller_pending; k->controller_pending = 0;
        if (cmd == 0x60) { k->command = b; k->enabled = !(b & 0x10); kbd_signal(v); return 0; }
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
static uint16_t bios_word(unsigned scan, bool extended, uint8_t s)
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
    if (!k->count || k->bios_seen || k->hold_until) return 0;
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
        if ((k->shift&8) && digit>=0) {
            k->alt_value=(uint8_t)(k->alt_value*10+(unsigned)digit); k->alt_digits=true;
        } else {
            uint16_t word = bios_word(scan, extended, k->shift);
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
 * counts breaks fx-keyhold held for the minimum key-down time; partial
 * counts live makes rescued before any foreground execution (fx-acc21). */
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
        now.flushed != last.flushed, stuck = pending && age >= 500 && !k->hold_until;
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
