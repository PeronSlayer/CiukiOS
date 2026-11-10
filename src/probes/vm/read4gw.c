/* READ4GW.EXE (fx-t34-dos): a DOS/4GW client's file loading pattern, built
 * by tests/host/dos/dos_fileio.py with Open Watcom wcl386 (-bt=dos
 * -l=dos4g) against the pinned binw/dos4gw.exe, like DPMI4GW.EXE. BUILD's
 * kread (Duke Nukem 3D, cache1d.c) seeks the group file only when the
 * position changed and reads each item with one read(): headers of a few
 * bytes, palettes of 768, tiles and sounds of several KiB up to whole
 * lumps; the C library's read() is INT 21h AH=3Fh with a 32-bit buffer,
 * which the extender passes to DOS through its real-mode transfer buffer.
 * The first argument is the number of passes over the table (default 4).
 * Every byte is checked against b(o) = (7o + (o >> 8)) mod 256 of
 * C:\READPAT.DAT (262144 bytes). Record on port E9h:
 *   READ4GW calls=N (the read/lseek calls made), then READ4GW PASS,
 *   or READ4GW FAIL <what> <n>; each line is also printed on the screen.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <conio.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned calls;
static unsigned char imr;
static int masked;

static void line(const char *s)
{
    printf("%s\n", s);
    while (*s) outp(0xE9, *s++);
    outp(0xE9, '\n');
}
static int fail(const char *what, unsigned long n)
{
    char text[48];
    if (masked) outp(0x21, imr);
    sprintf(text, "READ4GW FAIL %s %lu", what, n);
    line(text);
    return 1;
}
static int check(const unsigned char *p, unsigned long at, unsigned long n)
{
    unsigned long i;
    for (i = 0; i < n; i++)
        if (p[i] != (unsigned char)((at + i) * 7 + ((at + i) >> 8))) return 0;
    return 1;
}

static const unsigned long table[][3] = {
    {0, 16, 16}, {16, 768, 768}, {0x1000, 4096, 4096}, {10000, 40000, 40000},
    {65530, 12, 12}, {65536, 100000, 100000}, {131071, 1, 1}, {100000, 2, 2},
    {150000, 20000, 20000}, {33333, 4444, 4444}, {0, 0x40000, 0x40000},
    {250000, 12144, 12144}, {0x3FFF0, 64, 16}, {7, 3, 3},
};

int main(int argc, char **argv)
{
    unsigned char *buffer = malloc(0x40000);
    unsigned pass, passes = argc > 1 ? (unsigned)atoi(argv[1]) : 4, i;
    long at;
    int fd;
    char text[48];

    if (!buffer) return fail("malloc", 0);
    fd = open("C:\\READPAT.DAT", O_RDONLY | O_BINARY);
    if (fd < 0) return fail("open", 0);
    if (!passes || passes > 64) passes = 4;
    /* IRQ 0 masked while the table runs: the harness compares runs of 1
     * and 9 passes, and the clock's own exits would grow with the length. */
    imr = (unsigned char)inp(0x21);
    outp(0x21, imr | 1);
    masked = 1;
    for (pass = 0; pass < passes; pass++) {
        for (i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
            ++calls;
            if (lseek(fd, (long)table[i][0], SEEK_SET) != (long)table[i][0]) return fail("seek", i);
            ++calls;
            if ((unsigned long)read(fd, buffer, (unsigned)table[i][1]) != table[i][2]) return fail("read", i);
            if (!check(buffer, table[i][0], table[i][2])) return fail("data", i);
        }
    }
    outp(0x21, imr);
    masked = 0;
    /* kdfread: 2-byte chunk lengths read one after the other. */
    ++calls;
    if (lseek(fd, 0x1000L, SEEK_SET) != 0x1000L) return fail("seek2", 0);
    for (i = 0; i < 512; i++) {
        ++calls;
        if (read(fd, buffer, 2) != 2 || !check(buffer, 0x1000UL + 2 * i, 2)) return fail("small", i);
    }
    ++calls;
    at = lseek(fd, -0x100L, SEEK_CUR);
    if (at != 0x1300L) return fail("cur", (unsigned long)at);
    ++calls;
    at = lseek(fd, -0x10L, SEEK_END);
    if (at != 0x3FFF0L) return fail("end", (unsigned long)at);
    ++calls;
    if (read(fd, buffer, 0x20) != 0x10 || !check(buffer, 0x3FFF0UL, 0x10)) return fail("tail", 0);
    ++calls;
    if (read(fd, buffer, 0x20) != 0) return fail("eof", 0);
    close(fd);
    free(buffer);
    sprintf(text, "READ4GW calls=%u", calls);
    line(text);
    line("READ4GW PASS");
    return 0;
}
