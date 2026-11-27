/* SPDX-License-Identifier: MIT
 * fx-bc-acc1 AC-6: the SerialKeys GIDEI receiver (apps/desktop/serialkeys.c).
 * Commands and examples: GIDEI Draft 2.0 (Trace R&D Center) and Microsoft KB 260739. */
#include "../../../apps/desktop/serialkeys.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct serialkeys sk;
static struct sk_out out;
static int px = 100, py = 200;
static void feed(const char *bytes)
{
    memset(&out, 0, sizeof(out));
    for (const char *b = bytes; *b; b++) sk_byte(&sk, (uint8_t)*b, px, py, 0, &out);
}
static void feed_n(const uint8_t *bytes, unsigned n)
{
    memset(&out, 0, sizeof(out));
    for (unsigned i = 0; i < n; i++) sk_byte(&sk, bytes[i], px, py, 0, &out);
}
/* The events as text: K+1c K-1c B+1 M5,-3 G10,20 R300 E S X */
static const char *trace(void)
{
    static char t[1024]; size_t n = 0; t[0] = 0;
    for (unsigned i = 0; i < out.count; i++) {
        const struct sk_event *e = &out.ev[i];
        switch (e->type) {
        case SK_EV_KEY: n += (size_t)snprintf(t + n, sizeof(t) - n, "K%c%x ", e->value ? '+' : '-', e->code); break;
        case SK_EV_BUTTON: n += (size_t)snprintf(t + n, sizeof(t) - n, "B%c%d ", e->value ? '+' : '-', e->code); break;
        case SK_EV_MOVE: n += (size_t)snprintf(t + n, sizeof(t) - n, "M%d,%d ", e->x, e->y); break;
        case SK_EV_GOTO: n += (size_t)snprintf(t + n, sizeof(t) - n, "G%d,%d ", e->x, e->y); break;
        case SK_EV_BAUD: n += (size_t)snprintf(t + n, sizeof(t) - n, "R%d ", e->code); break;
        case SK_EV_STATUS: n += (size_t)snprintf(t + n, sizeof(t) - n, "S "); break;
        case SK_EV_RESET: n += (size_t)snprintf(t + n, sizeof(t) - n, "X "); break;
        case SK_EV_ERROR: n += (size_t)snprintf(t + n, sizeof(t) - n, "E "); break;
        }
    }
    if (n) t[n - 1] = 0;
    return t;
}
#define EXPECT(input, text) do { feed(input); if (strcmp(trace(), text)) { fprintf(stderr, "%s: got '%s' want '%s'\n", #input, trace(), text); assert(0); } } while (0)

static void names(void)
{
    assert(sk_key_code("lshift") == 0x2a && sk_key_code("shiftright") == 0x36 && sk_key_code("kpright") == 0x4d);
    assert(sk_key_code("enter") == 0x1c && sk_key_code("ret") == 0x1c && sk_key_code("kpenter") == 0x11c);
    assert(sk_key_code("f1") == 0x3b && sk_key_code("f10") == 0x44 && sk_key_code("f12") == 0x58 && sk_key_code("f13") < 0);
    assert(sk_key_code("pgdn") == 0x151 && sk_key_code("del") == 0x153 && sk_key_code("kpdel") == 0x53 && sk_key_code("pause") == 0x200);
    assert(sk_key_code("a") == 0x1e && sk_key_code("0") == 0x0b && sk_key_code("A") < 0 && sk_key_code("nosuchkey") < 0 && sk_key_code("") < 0);
    int shift;
    assert(sk_char_code('A', &shift) == 0x1e && shift && sk_char_code('a', &shift) == 0x1e && !shift);
    assert(sk_char_code('?', &shift) == 0x35 && shift && sk_char_code('|', &shift) == 0x2b && shift && sk_char_code('`', &shift) == 0x29 && !shift);
    assert(sk_char_code(0x80, &shift) < 0 && sk_char_code(0x7f, &shift) < 0);
}
static void keyboard(void)
{
    sk_init(&sk);
    EXPECT("aB", "K+1e K-1e K+2a K+30 K-30 K-2a");
    EXPECT("\r\n\n", "K+1c K-1c K+1c K-1c");                       /* CR LF is one Enter, a lone LF is another */
    EXPECT("\033enter.", "K+1c K-1c");                             /* implied press */
    EXPECT("\033 E N t E r .", "K+1c K-1c");                       /* lower case, spaces ignored */
    /* KB 260739: combine up to five keys, pressed in order and released in reverse */
    EXPECT("\033,combine,shift,ctrl,enter.", "K+2a K+1d K+1c K-1c K-1d K-2a");
    EXPECT("\033,combine,a,b,c,d,e,f.", "E");                     /* six keys: refused */
    /* hold: until the next key */
    EXPECT("\033,hold,ctrl.", "K+1d");
    EXPECT("c", "K+2e K-2e K-1d");
    EXPECT("c", "K+2e K-2e");
    /* lock until rel; a locked Shift makes the shifted character need no extra Shift */
    EXPECT("\033,lock,kpright.", "K+4d");
    EXPECT("\033,lock,shift.x", "K+2a K+2d K-2d");
    EXPECT("X", "K+2d K-2d");
    EXPECT("\033,rel,shift.", "K-2a");
    EXPECT("\033,rel.", "K-4d");
    EXPECT("\033,rel.", "");
    /* a new escape restarts the sequence; an unknown name or command beeps and types nothing */
    EXPECT("\033,comb\033,combine,alt,f4.", "K+38 K+3e K-3e K-38");
    EXPECT("\033,combine,alt,nokey.", "E");
    EXPECT("\033,frobnicate.", "E");
    EXPECT("\033.", "E");
    /* GIDEI: after a bad byte the interface is back in character mode and types what follows */
    EXPECT("\033,combine\001,a.b", "E K+33 K-33 K+1e K-1e K+34 K-34 K+30 K-30");
    char longseq[200] = "\033,";
    for (int i = 2; i < 150; i++) longseq[i] = 'a';
    longseq[150] = '.'; longseq[151] = 0;
    unsigned total = 0, errors = 0;                               /* too long: refused, the rest is typed */
    for (const char *b = longseq; *b; b++) {
        memset(&out, 0, sizeof(out)); sk_byte(&sk, (uint8_t)*b, px, py, 0, &out);
        total += out.count; errors += out.count && out.ev[0].type == SK_EV_ERROR;
    }
    assert(errors == 1 && total == 1 + 2 * 53 + 2);   /* 94 bytes fit, the 95th is refused, 53 a and the period are typed */
}
static void mouse(void)
{
    sk_init(&sk);
    EXPECT("\033,move,+1,0.", "M1,0");                            /* KB 260739 examples */
    EXPECT("\033,move,0,-100.", "M0,-100");
    EXPECT("\033,move,1.", "E");
    EXPECT("\033,click.", "B+1 B-1");
    EXPECT("\033,click,but2.", "B+2 B-2");
    EXPECT("\033,dblclick,left.", "B+1 B-1 B+1 B-1");
    EXPECT("\033,click,but6.", "E");
    EXPECT("\033,moulock.", "B+1");
    EXPECT("\033,moulock,but1,but3.", "B+3");
    EXPECT("\033,mourel,but3.", "B-3");
    EXPECT("\033,mourel.", "B-1");
    EXPECT("\033,moureset.", "G0,0");
    EXPECT("\033,goto,+20,+25.", "G20,25");
    EXPECT("\033,goto,-1,5.", "E");
    /* KB 260739: mouanchor toggles; named anchors a..z */
    EXPECT("\033,mouanchor.", "");
    px = 300; py = 40;
    EXPECT("\033,mouanchor.", "G100,200");
    EXPECT("\033,anchor,q.", "");
    EXPECT("\033,goto,q.", "G300,40");
    EXPECT("\033,goto,r.", "E");
    /* continuous motion: speed 5 is 100 px/s */
    feed("\033,mougo,right,5.");
    memset(&out, 0, sizeof(out)); sk_tick(&sk, 100000000ull, &out);
    assert(out.count == 1 && out.ev[0].type == SK_EV_MOVE && out.ev[0].x == 10 && out.ev[0].y == 0);
    assert(sk_wake_ns(&sk, 5) == 5 + 20000000ull);
    EXPECT("\033,moustop.", "");
    assert(!sk_wake_ns(&sk, 5));
    EXPECT("\033,mougo,sideways.", "E");
    EXPECT("\033,mougo,up,11.", "E");
}
static void interface(void)
{
    sk_init(&sk);
    EXPECT("\033,baudrate,9600.", "R9600");
    EXPECT("\033,baudrate,9601.", "E");
    const uint8_t one[] = {0};
    feed_n(one, 1); assert(!strcmp(trace(), "S"));
    /* three NULs reset to 300 baud and release what was locked */
    feed("\033,lock,alt.");
    const uint8_t three[] = {0, 0, 0};
    feed_n(three, 3); assert(!strcmp(trace(), "S S K-38 X R300"));
    /* a NUL also cancels a partial sequence */
    const uint8_t partial[] = {27, ',', 'r', 'e', 0, 'a'};
    feed_n(partial, 6); assert(!strcmp(trace(), "S K+1e K-1e"));
    /* release_all: held keys, locked keys and buttons */
    feed("\033,hold,shift.\033,lock,ctrl.\033,moulock,but2.");
    memset(&out, 0, sizeof(out)); sk_release_all(&sk, &out);
    assert(!strcmp(trace(), "K-2a K-1d B-2"));
    /* bytes 128..255 type nothing */
    const uint8_t high[] = {0xe0, 0xff};
    feed_n(high, 2); assert(!strcmp(trace(), ""));
}
int main(void)
{
    names(); keyboard(); mouse(); interface();
    puts("PASS fx-bc-acc1 serialkeys");
    return 0;
}
