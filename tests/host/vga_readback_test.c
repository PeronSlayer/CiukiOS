/* fx-trust-hw: DOS full-screen VGA readback is diagnostics unless the gate
 * is set; a floating bus or a display kept off still refuses. SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../src/kernel/vm/vga_hardware.h"
void kpreempt_point(void);
void kpreempt_point(void) { }
static struct {
    uint8_t misc, seq[5], gc[9], crtc[25], attr[21];
    unsigned seq_index, gc_index, crtc_index, attr_index;
    bool flip, floating;
} card;
static uint8_t in(void *arg, uint16_t port)
{
    (void)arg;
    if (card.floating) return 0xFF;
    switch (port) {
    case 0x3CC: return card.misc;
    case 0x3C4: return (uint8_t)card.seq_index;
    case 0x3C5: return card.seq_index<5 ? card.seq[card.seq_index] : 0;
    case 0x3CE: return (uint8_t)card.gc_index;
    case 0x3CF: return card.gc_index<9 ? card.gc[card.gc_index] : 0;
    case 0x3D4: return (uint8_t)card.crtc_index;
    case 0x3D5: return card.crtc_index<25 ? card.crtc[card.crtc_index] : 0;
    case 0x3DA: card.flip=false; return 0;
    case 0x3C0: return (uint8_t)card.attr_index;
    case 0x3C1: return card.attr_index<21 ? card.attr[card.attr_index] : 0;
    }
    return 0;
}
static void out(void *arg, uint16_t port, uint8_t value)
{
    (void)arg;
    if (card.floating) return; /* nothing decodes the write either */
    switch (port) {
    case 0x3C2: card.misc=value; break;
    case 0x3C4: card.seq_index=value; break;
    case 0x3C5: if (card.seq_index<5) card.seq[card.seq_index]=value; break;
    case 0x3CE: card.gc_index=value; break;
    case 0x3CF: if (card.gc_index<9) card.gc[card.gc_index]=value; break;
    case 0x3D4: card.crtc_index=value; break;
    case 0x3D5: if (card.crtc_index<25) card.crtc[card.crtc_index]=value; break;
    case 0x3C0:
        if (!card.flip) card.attr_index=value&31;
        else if (card.attr_index<21) card.attr[card.attr_index]=value;
        card.flip=!card.flip; break;
    }
}
int main(void)
{
    static cvga_state model;
    cvga_init(&model); assert(cvga_set_bios_mode(&model,3,0));
    const struct vga_hardware_bus bus={0,in,out,0,0,false};
    card.misc=model.misc; memcpy(card.seq,model.seq,5); memcpy(card.gc,model.gc,9);
    memcpy(card.crtc,model.crtc,25); memcpy(card.attr,model.attr,21);
    for (unsigned gate=0;gate<2;gate++) {
        vga_readback_gate=gate;
        assert(!vga_hardware_verify(&model,&bus) && !vga_hardware_verify_decide(0,&model,&bus));
        /* An SVGA chip that keeps a reserved CRTC bit its own way. */
        card.crtc[0x11]^=0x40;
        unsigned bad=vga_hardware_verify(&model,&bus);
        assert(bad==8);
        assert(vga_hardware_verify_decide(bad,&model,&bus)==(gate ? 8u : 0u));
        card.crtc[0x11]^=0x40;
        /* The adapter keeps Screen Off (SR01 bit 5): a black screen, a real fault. */
        card.seq[1]|=0x20;
        bad=vga_hardware_verify(&model,&bus);
        assert(bad==2 && (vga_hardware_verify_decide(bad,&model,&bus)&(gate ? 2u : VGA_HARDWARE_DISPLAY_OFF)));
        card.seq[1]=model.seq[1];
        /* Nothing decodes the VGA ports: a real fault either way. */
        card.floating=true;
        bad=vga_hardware_verify(&model,&bus);
        assert(bad && (vga_hardware_verify_decide(bad,&model,&bus)&(gate ? bad : VGA_HARDWARE_FLOATING)));
        card.floating=false;
    }
    puts("PASS VGA readback, owner decision 2026-11-10: register differences are diagnostics, a floating bus or a display kept off still refuses");
    return 0;
}
