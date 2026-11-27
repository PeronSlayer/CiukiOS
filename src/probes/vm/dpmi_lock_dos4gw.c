/* Independent Apogee-style DPMI lock sequence in a real DOS/4GW LE client.
 * No game bytes. Built like dpmi_dos4gw.c with the pinned Open Watcom tools.
 * Report via virtual E9h; the host runner need not emulate x87 arithmetic.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <conio.h>
#include <i86.h>
#include <stdio.h>
#include <string.h>

static volatile unsigned char sound_data[8192 + 32];
static unsigned failures;
static void line(const char *s)
{
    while (*s) outp(0xe9, *s++);
    outp(0xe9, '\n');
}
static void sound_handler(void) { sound_data[0]++; }

static unsigned call(unsigned ax, union REGS *r)
{
    r->w.ax = ax;
    int386(0x31, r, r);
    return r->w.cflag;
}
static unsigned long base(unsigned selector)
{
    union REGS r;
    memset(&r, 0, sizeof(r)); r.w.bx = selector;
    if (call(0x0006, &r)) { failures++; return 0; }
    return ((unsigned long)r.w.cx << 16) | r.w.dx;
}
static unsigned region(unsigned ax, unsigned long address, unsigned long bytes)
{
    union REGS r;
    char text[80];
    memset(&r, 0, sizeof(r));
    r.w.bx = address >> 16; r.w.cx = address;
    r.w.si = bytes >> 16; r.w.di = bytes;
    if (!call(ax, &r)) return 0;
    sprintf(text, "DPMILOCK REFUSED %04X %08lX %08lX AX=%04X", ax, address, bytes, r.w.ax);
    line(text);
    return 1;
}
static void pair(unsigned long address, unsigned long bytes, unsigned count)
{
    unsigned locked = 0;
    char text[80];
    sprintf(text, "DPMILOCK REGION %08lX %08lX nest=%u", address, bytes, count);
    line(text);
    while (locked < count && !region(0x0600, address, bytes)) locked++;
    if (locked != count) failures++;
    while (locked) { failures += region(0x0601, address, bytes); locked--; }
}
int main(void)
{
    union REGS r;
    struct SREGS segments;
    unsigned si, di;
    unsigned long block;
    line("DPMILOCK BEGIN");
    segread(&segments);
    /* DOS/4GW has already relocated this executable's LE code/data objects.
     * Query selector bases instead of assuming that near offsets are linear. */
    pair(base(segments.cs) + (unsigned long)sound_handler, 0x84, 2);
    pair(base(segments.ds) + (unsigned long)&sound_data[17], 8192, 2);
    pair(0x00000410UL, 2, 2); /* conventional memory, containing BIOS equipment */
    memset(&r, 0, sizeof(r)); r.w.bx = 2; r.w.cx = 0;
    if (call(0x0501, &r)) failures++;
    else {
        block = ((unsigned long)r.w.bx << 16) | r.w.cx;
        si = r.w.si; di = r.w.di;
        /* Untouched committed pages: locking must fault them resident.
         * Unaligned edges and a size high word exercise all four halves. */
        pair(block + 0x620, 0x10084UL, 2);
        pair(block + 0x620, 0x84, 260);
        memset(&r, 0, sizeof(r)); r.w.si = si; r.w.di = di;
        if (call(0x0502, &r)) failures++;
    }
    sound_handler();
    line(failures ? "DPMILOCK FAIL" : "DPMILOCK PASS");
    return failures ? 1 : 0;
}
