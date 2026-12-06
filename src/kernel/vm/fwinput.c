/* Research: SeaBIOS rel-1.16.3 kbd.c, dequeue_key / __process_key:
 * https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/kbd.c
 * BDA: 417/418 flags, 41A/41C head/tail, 41E buffer, 480/482 bounds,
 * 496 enhanced flags, 497 LEDs. INT16 AH=11 sets ZF; AH=10 consumes a
 * translated word only. Ordinary releases are discarded by firmware.
 * Mouse protocol reference: mouse_15c2*, invoke_mouse_handler,
 * https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/mouse.c
 * https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/std/bda.h
 * Verified against the supplied rel-1.16.3 sources for f1-07b.
 * EBDA: far handler +22h, packet flags +26h/+27h, packet bytes +28h.
 * No SeaBIOS implementation is copied.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/sync.h>
#include <ciuki/biosvm.h>
#include <ciuki/fwinput.h>
#include <ciuki/timing.h>

static struct fwinput_decoder decoder;
static uint64_t logged_rejections; /* fx-e500in: rate limit of the rejected-packet record */
static struct fwinput_backend_state backend;
static bool started;
static bool keyboard_ready;
static uint64_t service_reflections;

void fwinput_decoder_loss(struct fwinput_decoder *d, unsigned lost)
{
    d->stats.loss += lost;
    d->stats.resyncs++;
    d->resync_pending = true;
    d->resync_tick = d->last_tick;
    d->count = d->head = d->mouse_count = d->pause = 0;
    d->e0 = false;
    d->buttons = 0;
    memset(d->held, 0, sizeof(d->held));
    memset(d->extended_held, 0, sizeof(d->extended_held));
    memset(d->pending_makes, 0, sizeof(d->pending_makes));
}

static void event(struct fwinput_decoder *d, unsigned type, unsigned code, int32_t value, uint64_t tick)
{
    d->last_tick = tick;
    if (d->count == FWINPUT_CAPACITY)
        fwinput_decoder_loss(d, d->count);
    unsigned i = (d->head + d->count++) % FWINPUT_CAPACITY;
    d->events[i] = (struct fwinput_event){(uint16_t)type, (uint16_t)code, value, tick};
}

void fwinput_decode_scan(struct fwinput_decoder *d, uint8_t byte, uint64_t tick)
{
    d->last_tick = tick;
    /* This consumes an already-observed byte, never reads 60/64 itself. */
    static const uint8_t pause[] = {0x1D, 0x45, 0xE1, 0x9D, 0xC5};
    if (d->pause) {
        if (byte != pause[d->pause - 1]) {
            fwinput_decoder_loss(d, 1);
            return;
        }
        if (++d->pause == 6) {
            d->pause = 0;
            if (d->count > FWINPUT_CAPACITY - 2)
                fwinput_decoder_loss(d, d->count);
            event(d, FWINPUT_KEY, 0x145, 1, tick);
            event(d, FWINPUT_KEY, 0x145, 0, tick);
            d->stats.keys += 2;
            d->stats.makes++;
        }
        return;
    }
    if (byte == 0xE1) {
        d->pause = 1;
        d->e0 = false;
        return;
    }
    if (byte == 0xE0) {
        d->e0 = true;
        return;
    }
    /* ACK/RESEND/error bytes are never key transitions. AA is also left
     * Shift's break, so BAT responses require command-context classification
     * by the qualified observer before this scan-only entry point. */
    if (byte == 0xFA || byte == 0xFE)
        return;
    if (byte == 0xFC || byte == 0xFD || byte == 0xFF || !byte) {
        d->stats.malformed++;
        fwinput_decoder_loss(d, 1);
        return;
    }
    unsigned code = byte & 0x7F;
    bool e0 = d->e0;
    d->e0 = false;
    if (e0 && (code == 0x2A || code == 0x36))
        return; /* extended PrintScreen fake shift */
    bool *held = e0 ? &d->extended_held[code] : &d->held[code];
    bool down = !(byte & 0x80);
    if (*held != down) {
        event(d, FWINPUT_KEY, code | (e0 ? 0x100 : 0), down, tick);
        *held = down; /* event overflow can have cleared the held-state arrays */
        d->stats.keys++;
    }
    /* Record after event(): a resync must not erase this surviving make.
     * Typematic supplies another text opportunity, without another KEY. */
    if (down) {
        d->stats.makes++;
        if (d->pending_makes[code] != UINT16_MAX)
            d->pending_makes[code]++;
        else
            d->stats.agreement_overflow++;
    }
}

void fwinput_decode_bios(struct fwinput_decoder *d, uint16_t ax, uint64_t tick)
{
    d->last_tick = tick;
    unsigned ascii = ax & 0xFF;
    /* AH is a BIOS-translated code, NOT a raw scan byte: e.g. F11=85h
     * is a make, not an 05h release. INT16 cannot establish transitions. */
    if (ascii && ascii != 0xE0 && ascii != 0xF0) {
        unsigned scan = ax >> 8;
        /* SeaBIOS uses AH=E0 for keypad Enter and slash. Other translated
         * AH values without a raw position are counted as unmatched. */
        if (scan == 0xE0)
            scan = ascii == '/' ? 0x35 : (ascii == '\r' || ascii == '\n') ? 0x1C : scan;
        if (scan < ARRAY_SIZE(d->pending_makes) && d->pending_makes[scan]) {
            d->pending_makes[scan]--;
            d->stats.text_matched++;
        } else {
            d->stats.text_unmatched++;
        }
        event(d, FWINPUT_TEXT, 0, (int32_t)ascii, tick);
        d->stats.text++;
    }
}

static void mouse_packet(struct fwinput_decoder *d, uint64_t tick);
void fwinput_decode_mouse(struct fwinput_decoder *d, uint8_t byte, uint64_t tick)
{
    d->last_tick = tick;
    if (!d->mouse_count && !(byte & 8)) {
        d->stats.malformed++;
        d->stats.resyncs++;
        return;
    }
    d->mouse_bytes[d->mouse_count++] = byte;
    if (d->mouse_count != 3)
        return;
    d->mouse_count = 0;
    mouse_packet(d, tick);
}

/* fx-e500in: the BIOS frames packets (INT 15h C207 far call with status, X,
 * Y words; RBIL, SeaBIOS mouse.c, which forwards bytes unchecked). A status
 * without the always-one bit 3 is published only as a button-only packet:
 * button bits alone and zero motion, the shape a keyboard controller that
 * merges a touchpad's physical buttons can emit (Linux psmouse_process_byte
 * does not check bit 3 either). Anything else is rejected and recorded. */
void fwinput_decode_packet(struct fwinput_decoder *d, const uint8_t packet[3], uint64_t tick)
{
    d->last_tick = tick;
    d->mouse_count = 0;
    if (!(packet[0] & 8)) {
        if ((packet[0] & 0xF8) || packet[1] || packet[2]) {
            d->stats.malformed++;           /* framed: no stream resync */
            d->stats.rejected_packets++;
            d->stats.last_rejected = packet[0] | (uint32_t)packet[1] << 8 | (uint32_t)packet[2] << 16;
            return;
        }
        d->stats.nobit3_packets++;
    }
    memcpy(d->mouse_bytes, packet, 3);
    mouse_packet(d, tick);
}

static void mouse_packet(struct fwinput_decoder *d, uint64_t tick)
{
    uint8_t flags = d->mouse_bytes[0];
    if (flags & 0xC0) {
        d->stats.malformed++;
        d->stats.rejected_packets++;
        d->stats.last_rejected = d->mouse_bytes[0] | (uint32_t)d->mouse_bytes[1] << 8 |
                                 (uint32_t)d->mouse_bytes[2] << 16;
        fwinput_decoder_loss(d, 1);
        return;
    }
    /* Reserve a whole packet's worst case (two axes, three buttons) so
     * overflow cannot split transitions around a state reset. */
    if (d->count > FWINPUT_CAPACITY - 5)
        fwinput_decoder_loss(d, d->count);
    /* PS/2 deltas have NINE signed bits. 0x10/0x20 supply bit 8,
     * independently of bit 7 in the data byte. Screen Y points down. */
    int32_t x = d->mouse_bytes[1] - ((flags & 0x10) ? 256 : 0);
    int32_t y = d->mouse_bytes[2] - ((flags & 0x20) ? 256 : 0);
    if (x)
        event(d, FWINPUT_REL, FWINPUT_X, x, tick);
    if (y)
        event(d, FWINPUT_REL, FWINPUT_Y, -y, tick);
    uint8_t buttons = flags & 7;
    for (unsigned n = 0; n < 3; n++)
        if ((buttons ^ d->buttons) & (1u << n))
            event(d, FWINPUT_BUTTON, n, !!(buttons & (1u << n)), tick);
    d->buttons = buttons;
    d->stats.packets++;
}

unsigned fwinput_decode_poll(struct fwinput_decoder *d, struct fwinput_event *out, unsigned max)
{
    if (!out || !max)
        return 0;
    unsigned n = 0;
    if (d->resync_pending) {
        out[n++] = (struct fwinput_event){FWINPUT_RESYNC, 0, 0, d->resync_tick};
        d->resync_pending = false;
    }
    while (n < max && d->count) {
        out[n++] = d->events[d->head];
        d->head = (d->head + 1) % FWINPUT_CAPACITY;
        d->count--;
    }
    return n;
}

static void observe_input(uint8_t status, uint8_t byte, bool keyboard_irq)
{
    decoder.stats.observed_bytes++;
    if (status & 0x20) {
        decoder.stats.aux_bytes++;
        return; /* Mouse packets arrive once, via the firmware far callback. */
    }
    if (!keyboard_irq)
        return; /* INT16 LED command replies / controller replies, not scans. */
    decoder.last_tick = deadline_after_ms(0);
    if (!(status & 1) || (status & 0xC0)) {
        decoder.stats.malformed++;
        fwinput_decoder_loss(&decoder, 1);
        return;
    }
    decoder.stats.scan_bytes++;
    fwinput_decode_scan(&decoder, byte, decoder.last_tick);
}

static void service_input(void)
{
    uint64_t reflected = biosvm_input_reflections();
    bool keyboard = backend.keyboard && biosvm_keyboard_pending();
    bool mouse = backend.mouse && biosvm_mouse_pending();
    if (!keyboard && !mouse && reflected == service_reflections) return;
    service_reflections = reflected; /* preserve IRQs arriving during a drain */
    uint64_t start = ktime_cycles(), tick = deadline_after_ms(0);
    unsigned produced = 0;
    /* The mapped BDA prevents an empty status call. Preserve a successful
     * AH=11 across steps if that single firmware call consumed the budget.
     * Firmware itself retains its 100ms deadline; it cannot be preempted by
     * this cooperative 1ms budget. Never start another call after expiry. */
    while (keyboard && produced < 16 && decoder.count < 16) {
        if (ktime_elapsed_us(start, 1000) || deadline_after_ms(0) - tick >= 1) break;
        struct biosvm_regs r = {.eax = 0x1100, .interrupt = 0x16};
        if (!keyboard_ready) {
            uint64_t makes = decoder.stats.makes;
            if (biosvm_call(&r, 100)) break;
            if (r.flags & V86_ZF) {
                if (makes == decoder.stats.makes)
                    memset(decoder.pending_makes, 0, sizeof(decoder.pending_makes));
                break;
            }
            keyboard_ready = true;
            if (ktime_elapsed_us(start, 1000) || deadline_after_ms(0) - tick >= 1) break;
        }
        if (!biosvm_keyboard_pending()) { keyboard_ready = false; break; }
        r.eax = 0x1000;
        if (biosvm_call(&r, 100)) break;
        keyboard_ready = false;
        fwinput_decode_bios(&decoder, (uint16_t)r.eax, deadline_after_ms(0));
        produced++;
        keyboard = biosvm_keyboard_pending();
    }
    /* One packet can publish five events. Leave later packets in the callback
     * ring rather than overflowing or splitting a packet at the step limit. */
    while (mouse && produced <= 11 && decoder.count <= 11) {
        if (ktime_elapsed_us(start, 1000) || deadline_after_ms(0) - tick >= 1) break;
        uint8_t packet[1][3];
        unsigned lost = 0;
        unsigned n = biosvm_mouse_packets(packet, 1, &lost);
        if (lost) fwinput_decoder_loss(&decoder, lost);
        if (!n) break;
        fwinput_decode_packet(&decoder, packet[0], deadline_after_ms(0));
        produced += 5;
        /* fx-e500in: rejected BIOS packets, first eight then every 256th. */
        uint64_t rejected = decoder.stats.rejected_packets;
        if (rejected != logged_rejections && (rejected <= 8 || !(rejected % 256))) {
            logged_rejections = rejected;
            uint32_t b = decoder.stats.last_rejected;
            klog("[fwinput] mouse packet rejected bytes=%02x,%02x,%02x count=%llu nobit3_accepted=%llu",
                 b & 0xFF, (b >> 8) & 0xFF, (b >> 16) & 0xFF, rejected, decoder.stats.nobit3_packets);
        }
        mouse = biosvm_mouse_pending();
    }
    if (!biosvm_keyboard_pending() && !keyboard_ready)
        memset(decoder.pending_makes, 0, sizeof(decoder.pending_makes));
    uint64_t us = g_cpu_tsc && g_tsc_per_ms ? (ktime_cycles() - start) * 1000 / g_tsc_per_ms :
                                           (deadline_after_ms(0) - tick) * 1000;
    if (us > decoder.stats.max_service_us) decoder.stats.max_service_us = us;
    if (us > 1000) {
        decoder.stats.service_budget_violations++;
        klog("[fwinput] budget exceeded site=service us=%llu pending=%u violations=%llu",
             us, decoder.count, decoder.stats.service_budget_violations);
    }
}

static int mouse_setup(uint8_t function, uint16_t bx, uint16_t es, uint32_t ms)
{
    struct biosvm_regs r = {.eax = 0xC200u | function, .ebx = bx, .es = es, .interrupt = 0x15};
    uint64_t start = deadline_after_ms(0);
    int rc = biosvm_call(&r, ms);
    uint64_t elapsed = deadline_after_ms(0) - start;
    /* Log failures only inside the shared budget: successful serial output
     * at 38400 baud must not consume the next setup function's deadline. */
    if (rc || (r.flags & V86_CF) || (r.eax & 0xFF00)) {
        klog("[fwinput] step=mouse_setup regs=in int=15 function=%04x bx=%04x es=%04x deadline_ms=%u",
             0xC200u | function, bx, es, ms);
        klog("[fwinput] step=mouse_setup regs=out int=15 function=%04x eax=%08x ebx=%08x ecx=%08x edx=%08x es=%04x flags=%04x result=%d elapsed=%llu",
             0xC200u | function, r.eax, r.ebx, r.ecx, r.edx, r.es, r.flags, rc, elapsed);
    }
    if (rc)
        return rc;
    if ((r.flags & V86_CF) || (r.eax & 0xFF00)) {
        klog("[fwinput] step=mouse_service int=15 function=%04x error=%d ah=%02x cf=%u keyboard=kept",
             0xC200u | function, -ENOSYS, (r.eax >> 8) & 0xFF, !!(r.flags & V86_CF));
        return -ENOSYS;
    }
    decoder.stats.mouse_functions |= 1u << function;
    return 0;
}

int fwinput_init(void)
{
    if (started) {
        if (biosvm_backend_state() != BIOSVM_DISABLED_BACKEND)
            return 0;
        klog("[fwinput] step=already_disabled error=%d setup_error=%d", -V86_EIO, backend.setup_error);
        return -V86_EIO;
    }
    int rc = biosvm_init();
    if (rc) {
        klog("[fwinput] step=biosvm_init error=%d", rc);
        return rc;
    }
    started = true;
    keyboard_ready = false;
    service_reflections = biosvm_input_reflections();
    backend.keyboard = true;
    backend.key_releases = true;
    biosvm_set_input_observer(observe_input);
    /* C205/BH=3 initializes packet length AND performs the documented reset.
     * C201 alone leaves packet length unspecified. One 500ms setup budget,
     * not a fresh 500ms per step. Unsupported mouse service leaves keyboard. */
    static const struct { uint8_t fn; uint16_t bx, es; } setup[] = {
        {5, 0x0300, 0}, {2, 0x0500, 0}, {3, 0x0200, 0},
        {7, BIOSVM_MOUSE_OFFSET, BIOSVM_SCRATCH >> 4}, {0, 0x0100, 0},
    };
    uint64_t end = deadline_after_ms(500);
    for (unsigned i = 0; i < ARRAY_SIZE(setup); i++) {
        uint64_t now = deadline_after_ms(0);
        if (now - end < (1ull << 63)) {
            rc = -V86_ETIMEDOUT;
            klog("[fwinput] step=setup_budget int=15 function=%04x error=%d elapsed=%llu deadline_ms=500",
                 0xC200u | setup[i].fn, rc, now - (end - 500));
            break;
        }
        rc = mouse_setup(setup[i].fn, setup[i].bx, setup[i].es, (uint32_t)(end - now));
        if (rc)
            break;
    }
    backend.mouse = !rc;
    backend.setup_error = rc;
    biosvm_set_input_service(service_input);
    bool disabled = biosvm_backend_state() == BIOSVM_DISABLED_BACKEND;
    klog("[fwinput] step=setup_done error=%d setup_error=%d keyboard=%u mouse=%u disabled=%u functions=%02x elapsed=%llu deadline_ms=500",
         disabled ? -V86_EIO : 0, rc, !disabled, backend.mouse && !disabled, disabled,
         decoder.stats.mouse_functions, deadline_after_ms(0) - (end - 500));
    return disabled ? -V86_EIO : 0;
}

bool fwinput_pending(void)
{
    return decoder.count || decoder.resync_pending ||
           (!backend.disabled && biosvm_backend_state() == BIOSVM_DISABLED_BACKEND);
}

unsigned fwinput_poll(struct fwinput_event *out, unsigned max)
{
    /* The worker publishes either from the trapped-read observer or after a
     * firmware call. Neither decoder path blocks or schedules midway. */
    if (!backend.disabled && biosvm_backend_state() == BIOSVM_DISABLED_BACKEND) {
        backend.disabled = true;
        decoder.last_tick = deadline_after_ms(0);
        fwinput_decoder_loss(&decoder, decoder.count);
    }
    return fwinput_decode_poll(&decoder, out, max);
}

void fwinput_stats(struct fwinput_stats *out) { *out = decoder.stats; }

void fwinput_backend_state(struct fwinput_backend_state *out)
{
    *out = backend;
    out->disabled = biosvm_backend_state() == BIOSVM_DISABLED_BACKEND;
    if (out->disabled)
        out->keyboard = out->mouse = out->key_releases = false;
}
