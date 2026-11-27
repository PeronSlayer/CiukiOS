/* Serial Terminal host tests (G27, AX-8): screen, XMODEM, the connection model and the window.
 * SPDX-License-Identifier: MIT */
#include "serial.h"
#include "serial_tapi.h"
#include "serial_registry.h"
#include "../win32/tapi/memreg.h"
#include "../win32/tapi/modem_fixture.h"
#include "../../../sdk/win32/include/w32/server.h"
#include <time.h>
#include <utime.h>
#include "../../../src/kernel/include/ciuki/sha256.h"
#include "acc_test.h"
#include <errno.h>
#include <sys/stat.h>
/* Avoid host headers redefining the freestanding ABI's fcntl constants. */
int fcntl(int, int, ...);

/* ---- a scripted UART: bytes pushed into rx are read by the program; tx collects its writes; peers cross-wire two ports ---- */
struct fake {
    uint8_t rx[1 << 17], tx[1 << 17]; size_t rx_len, rx_at, tx_len;
    int open_error, opened, opened_number, closes, configures, accept_limit, write_error, read_error, status_error;
    struct serial_line line; unsigned outputs, modem_inputs;
    struct fake *peer;
};
static int f_open(void *c, unsigned n) { struct fake *f = c; if (f->open_error) return f->open_error; f->opened = 1; f->opened_number = (int)n; return 0; }
static void f_close(void *c) { struct fake *f = c; f->opened = 0; f->closes++; }
static int f_configure(void *c, const struct serial_line *l) { struct fake *f = c; f->line = *l; f->configures++; return 0; }
static int f_read(void *c, uint8_t *b, size_t n)
{
    struct fake *f = c; if (f->read_error) return f->read_error;
    size_t have = f->rx_len - f->rx_at, k = have < n ? have : n; memcpy(b, f->rx + f->rx_at, k); f->rx_at += k; return (int)k;
}
static int f_write(void *c, const uint8_t *b, size_t n)
{
    struct fake *f = c; if (f->write_error) return f->write_error;
    if ((f->outputs & SERIAL_RTS_CTS) && !(f->modem_inputs & 0x10)) return 0;
    size_t k = f->accept_limit && n > (size_t)f->accept_limit ? (size_t)f->accept_limit : n;
    assert(f->tx_len + k < sizeof(f->tx)); memcpy(f->tx + f->tx_len, b, k); f->tx_len += k;
    if (f->peer) { assert(f->peer->rx_len + k < sizeof(f->peer->rx)); memcpy(f->peer->rx + f->peer->rx_len, b, k); f->peer->rx_len += k; }
    return (int)k;
}
static int f_modem(void *c, unsigned o) { struct fake *f = c; f->outputs = o; return 0; }
static int f_status(void *c, struct serial_status *s) { struct fake *f = c; if (f->status_error) return f->status_error; *s = (struct serial_status){.modem = f->modem_inputs}; return 0; }
static struct serial_ops ops_for(struct fake *f) { return (struct serial_ops){f_open, f_close, f_configure, f_read, f_write, f_modem, f_status, f}; }
static void push(struct fake *f, const char *s) { size_t n = strlen(s); memcpy(f->rx + f->rx_len, s, n); f->rx_len += n; }
static void write_file(const char *path, const void *data, size_t n) { FILE *f = fopen(path, "wb"); assert(f && fwrite(data, 1, n, f) == n && !fclose(f)); }
static size_t read_file(const char *path, uint8_t *out, size_t cap) { FILE *f = fopen(path, "rb"); if (!f) return (size_t)-1; size_t n = fread(out, 1, cap, f); fclose(f); return n; }

/* ---- screen ---- */
static struct screen S;
static void feed(const char *s) { screen_feed(&S, (const uint8_t *)s, strlen(s)); }
static void expect_row(int row, const char *want)
{
    char got[SCREEN_COLS + 1]; screen_row_text(&S, row, got);
    if (strcmp(got, want)) { fprintf(stderr, "screen row %d: [%s], want [%s]\n", row, got, want); abort(); }
}
/* net7 (NW-10, AX-8): the DEC VT100 control functions, ANSI colours and VT52 mode (VT100 User Guide chapter 3). */
static void vt100_tests(void)
{
    /* Scrolling region: LF at the bottom margin scrolls only the region; lines outside stay; no history from a partial region. */
    screen_init(&S, 1);
    feed("top\x1b[24;1Hbottom\x1b[5;10r"); assert(S.row == 0 && S.col == 0 && S.top == 4 && S.bottom == 9);
    feed("\x1b[10;1Hr10\nnew"); expect_row(0, "top"); expect_row(23, "bottom"); expect_row(8, "r10"); expect_row(9, "   new"); assert(!S.history_count);
    feed("\x1b[5;1H\x1bMrev"); expect_row(4, "rev"); expect_row(9, "r10");                                    /* reverse index at the top margin */
    /* Origin mode addresses inside the region; CPR reports region-relative positions. */
    feed("\x1b[?6h\x1b[2;3Ho\x1b[6n"); assert(S.row == 5 && S.col == 3 && S.reply_length == 6 && !memcmp(S.reply, "\x1b[2;4R", 6)); S.reply_length = 0;
    feed("\x1b[?6l\x1b[r\x1b[5n"); assert(S.top == 0 && S.bottom == 23 && !memcmp(S.reply, "\x1b[0n", 4)); S.reply_length = 0;
    /* Insert/delete lines and characters, erase characters, insert mode. */
    screen_init(&S, 1); feed("1\r\n2\r\n3\r\n4\x1b[2;1H\x1b[L"); expect_row(1, ""); expect_row(2, "2"); expect_row(4, "4");
    feed("\x1b[2M"); expect_row(1, "3"); expect_row(2, "4"); expect_row(3, "");
    screen_init(&S, 1); feed("abcdef\x1b[1;3H\x1b[2@"); expect_row(0, "ab  cdef"); feed("\x1b[3P"); expect_row(0, "abdef");
    feed("\x1b[1;2H\x1b[2X"); expect_row(0, "a  ef"); feed("\x1b[4h\x1b[1;2HZ\x1b[4l"); expect_row(0, "aZ  ef");
    /* Save/restore cursor keeps attributes; SGR colours; ED/EL keep the background colour. */
    screen_init(&S, 1); feed("\x1b[1;31mR\x1b" "7\x1b[0;42mG\x1b" "8x");
    assert(S.cells[0][0].color == 0xf1 && (S.cells[0][0].attr & SCREEN_BOLD) && S.cells[0][1].ch == 'x' && S.cells[0][1].color == 0xf1);
    feed("\x1b[44m\x1b[2K"); assert(S.cells[0][5].color == 0x4f);
    { uint32_t ink, paper; struct screen_cell c = {'x', SCREEN_BOLD, 0x41}; screen_cell_colors(&c, 0xc0c0c0, 0, &ink, &paper); assert(ink == 0xff5555 && paper == 0x0000aa); }
    /* Tab stops: HTS sets, TBC clears one or all. */
    screen_init(&S, 1); feed("\x1b[3g\x1b[1;5H\x1bH\r\tA"); assert(S.cells[0][4].ch == 'A'); feed("\x1b[1;5H\x1b[g\r\tB"); assert(S.cells[0][79].ch == 'B');
    /* Auto-wrap off: the last column is overwritten. */
    screen_init(&S, 1); feed("\x1b[?7l\x1b[1;79Habcd"); assert(S.row == 0 && S.cells[0][79].ch == 'd' && S.cells[0][78].ch == 'a');
    /* G0/G1 with DEC special graphics, SO/SI. */
    screen_init(&S, 1); feed("\x1b(0lqk\x1b(Bq\x1b)0\x0ex\x0fx"); expect_row(0, "+-+q|x");
    /* DECALN, RIS, keypad modes, DECID. */
    screen_init(&S, 1); feed("\x1b#8"); expect_row(23, "EEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEE");
    feed("\x1b=\x1b[?1h"); assert(S.keypad && S.cursor_keys); feed("\x1b" "c"); assert(!S.keypad && !S.cursor_keys); expect_row(23, "");
    /* Keys: cursor keys follow DECCKM, PF keys use SS3, VT52 uses ESC letter. */
    char key[8]; screen_init(&S, 1);
    assert(screen_key(&S, SCREEN_KEY_UP, key) == 3 && !memcmp(key, "\x1b[A", 3));
    feed("\x1b[?1h"); assert(screen_key(&S, SCREEN_KEY_LEFT, key) == 3 && !memcmp(key, "\x1bOD", 3));
    assert(screen_key(&S, SCREEN_KEY_PF1, key) == 3 && !memcmp(key, "\x1bOP", 3));
    /* VT52 mode: entered with DECANM reset, direct cursor address, identify, back to ANSI with ESC <. */
    feed("\x1b[?2l"); assert(S.ansi == SCREEN_VT52); assert(screen_key(&S, SCREEN_KEY_DOWN, key) == 2 && !memcmp(key, "\x1b" "B", 2));
    feed("\x1bY%(v\x1bZ\x1bH\x1bJ"); assert(!S.row && !S.col && S.cells[5][8].ch == ' ' && !memcmp(S.reply, "\x1b/Z", 3)); S.reply_length = 0;
    feed("\x1bY\"(v"); assert(S.cells[2][8].ch == 'v');
    feed("\x1b<"); assert(S.ansi == SCREEN_VT100);
    screen_init(&S, 0); assert(!screen_key(&S, SCREEN_KEY_UP, key));
    /* FF: LF in VT100 mode (Telnet), clears in ANSI-BBS and TTY use. */
    screen_init(&S, 1); S.form_feed_line = 1; feed("a\fb"); expect_row(0, "a"); expect_row(1, " b");
    /* Telnet's buffer size bounds the history. */
    screen_init(&S, 1); S.history_limit = 25; for (int i = 0; i < 100; i++) feed("y\r\n"); assert(S.history_count == 25);
}
static void screen_tests(void)
{
    screen_init(&S, 1);
    feed("Hello\r\nWorld"); expect_row(0, "Hello"); expect_row(1, "World"); assert(S.row == 1 && S.col == 5);
    feed("\b\bXY"); expect_row(1, "WorXY");
    feed("\r\n\tTab"); expect_row(2, "        Tab");
    /* Wrapping at column 80 and the deferred wrap of the last column. */
    screen_clear(&S); char eighty[81]; memset(eighty, 'a', 80); eighty[80] = 0; feed(eighty);
    assert(S.row == 0); feed("b"); assert(S.row == 1 && S.col == 1); expect_row(1, "b");
    /* Scrolling and the history. */
    screen_init(&S, 1);
    for (int i = 0; i < 30; i++) { char line[16]; snprintf(line, sizeof(line), "line%d\r\n", i); feed(line); }
    assert(S.history_count == 7 && S.row == SCREEN_ROWS - 1);
    char text[SCREEN_COLS + 1]; assert(screen_history_text(&S, 0, text) && !strcmp(text, "line6") && screen_history_text(&S, 6, text) && !strcmp(text, "line0") && !screen_history_text(&S, 7, text));
    expect_row(0, "line7"); expect_row(22, "line29");
    for (int i = 0; i < 400; i++) feed("x\r\n"); assert(S.history_count == SCREEN_SCROLLBACK);   /* bounded */
    /* ANSI sequences. */
    screen_init(&S, 1);
    feed("\x1b[2J\x1b[5;10Hhere"); assert(S.row == 4 && S.col == 13); char r5[SCREEN_COLS + 1]; screen_row_text(&S, 4, r5); assert(!strcmp(r5 + 9, "here"));
    feed("\x1b[2;3Hab\x1b[1;1H\x1b[0Kcd\x1b[3Bz"); assert(S.cells[0][0].ch == 'c' && S.cells[1][2].ch == 'a' && S.cells[3][2].ch == 'z');
    screen_init(&S, 1); feed("0123456789\x1b[5D\x1b[K"); expect_row(0, "01234");                          /* left 5 then erase to the end */
    screen_init(&S, 1); feed("0123456789\x1b[1;4H\x1b[1K"); expect_row(0, "    456789");                 /* erase to the cursor */
    screen_init(&S, 1); feed("abc\r\ndef\r\nghi\x1b[2;2H\x1b[J"); expect_row(0, "abc"); expect_row(1, "d"); expect_row(2, "");
    screen_init(&S, 1); feed("abc\r\ndef\r\nghi\x1b[2;2H\x1b[1J"); expect_row(0, ""); expect_row(1, "  f"); expect_row(2, "ghi");
    screen_init(&S, 1); feed("xy\x1b[s\x1b[10;10Hq\x1b[uz"); assert(S.cells[0][2].ch == 'z');            /* save and restore the cursor */
    screen_init(&S, 1); feed("\x1b[1mB\x1b[0mn\x1b[7mR\x1b[27mn\x1b[1;7mX");
    assert(S.cells[0][0].attr == SCREEN_BOLD && S.cells[0][1].attr == 0 && S.cells[0][2].attr == SCREEN_REVERSE && S.cells[0][3].attr == 0 && S.cells[0][4].attr == (SCREEN_BOLD | SCREEN_REVERSE));
    screen_init(&S, 1); feed("\x1b[1"); feed(";3Hx"); assert(S.cells[0][2].ch == 'x');                      /* a sequence split across reads */
    screen_init(&S, 1); feed("\x1b[99;99Hx"); assert(S.cells[SCREEN_ROWS - 1][SCREEN_COLS - 1].ch == 'x');   /* clamped */
    screen_init(&S, 1); feed("\x1b[Axy\x1b[Dz"); assert(S.row == 0);
    /* net7: a C0 control inside a sequence is executed and the sequence continues (VT100 User Guide 3.3; vt100.net DEC parser):
     * the LF moves down and "c" ends the CSI as Device Attributes, answered through reply. */
    screen_init(&S, 1); feed("ab\x1b[\nc"); assert(S.row == 1 && S.cells[1][2].ch == ' ' && S.reply_length == 7 && !memcmp(S.reply, "\x1b[?1;0c", 7));
    screen_init(&S, 1); feed("a\x1b" "Zb"); expect_row(0, "ab");                                            /* unknown ESC is ignored */
    screen_init(&S, 1); feed("junk"); feed("\x1b" "c"); expect_row(0, "");
    screen_init(&S, 1); feed("a\ab\ac"); assert(S.bells == 2);
    screen_init(&S, 1); feed("abc\fd"); expect_row(0, "d");
    screen_init(&S, 1); feed("a\x80z\xe8"); { char t2[SCREEN_COLS + 1]; screen_row_text(&S, 0, t2); assert(!strcmp(t2, "a?z\xe8")); }   /* C1 shown as ?, Latin-1 kept */
    /* Plain TTY: escape sequences are not interpreted (the escape byte is dropped, the rest is text). */
    screen_init(&S, 0); feed("\x1b[1mA"); expect_row(0, "[1mA");
    vt100_tests();
}

/* ---- XMODEM ---- */
struct xfile { uint8_t data[8192]; size_t length, at; uint8_t out[8192]; size_t out_length; int read_error, write_error; };
static int x_read(void *c, uint8_t *b, size_t n) { struct xfile *f = c; if (f->read_error) return -EIO; size_t k = f->length - f->at < n ? f->length - f->at : n; memcpy(b, f->data + f->at, k); f->at += k; return (int)k; }
static int x_write(void *c, const uint8_t *b, size_t n) { struct xfile *f = c; if (f->write_error) return -EIO; assert(f->out_length + n <= sizeof(f->out)); memcpy(f->out + f->out_length, b, n); f->out_length += n; return 0; }
/* Connects a sender and a receiver: `damage` flips a byte of every nth frame sent, `drop` loses every nth byte-run (answers included). */
struct wire { int corrupt_every, drop_every; unsigned frames, runs; };
static void run(struct xmodem *tx, struct xmodem *rx, struct wire *w, unsigned limit_ms)
{
    unsigned elapsed = 0;
    while (!(xmodem_finished(tx) && xmodem_finished(rx)) && elapsed <= limit_ms) {
        int moved = 0; uint8_t buf[XMODEM_OUT];
        for (int dir = 0; dir < 2; dir++) {
            struct xmodem *from = dir ? rx : tx, *to = dir ? tx : rx; size_t n;
            while ((n = xmodem_take(from, buf, sizeof(buf))) > 0) {
                moved = 1; w->runs++;
                if (w->drop_every && w->runs % (unsigned)w->drop_every == 0) continue;
                if (n > 100 && w->corrupt_every && ++w->frames % (unsigned)w->corrupt_every == 0) buf[n / 2] ^= 0x55;
                size_t used = 0; while (used < n) { size_t took = xmodem_input(to, buf + used, n - used); if (!took) break; used += took; }
            }
        }
        if (!moved) { elapsed += 1000; xmodem_tick(tx, 1000); xmodem_tick(rx, 1000); }
    }
}
static void transfer(size_t size, int one_k, int crc, int corrupt, int drop, int expect_done)
{
    static struct xfile src, dst; memset(&src, 0, sizeof(src)); memset(&dst, 0, sizeof(dst));
    for (size_t i = 0; i < size; i++) src.data[i] = (uint8_t)(i * 7 + (i >> 8) * 13 + 1);   /* never ends in the pad byte for these sizes */
    src.length = size;
    struct xmodem tx, rx; struct xmodem_io rd = {x_read, NULL, &src}, wr = {NULL, x_write, &dst};
    xmodem_send_init(&tx, &rd, one_k); xmodem_receive_init(&rx, &wr, crc);
    struct wire w = {corrupt, drop, 0, 0}; run(&tx, &rx, &w, 600000);
    if (expect_done) {
        if (!(tx.state == XM_DONE && rx.state == XM_DONE) || dst.out_length != size || memcmp(src.data, dst.out, size)) {
            fprintf(stderr, "xmodem size=%zu 1k=%d crc=%d corrupt=%d drop=%d: tx=%d [%s] rx=%d [%s] got %zu bytes\n", size, one_k, crc, corrupt, drop, tx.state, tx.message, rx.state, rx.message, dst.out_length);
            abort();
        }
    }
}
static void xmodem_tests(void)
{
    /* CRC reference: "123456789" is 0x31C3 (CRC-16/XMODEM). */
    assert(xmodem_crc16((const uint8_t *)"123456789", 9) == 0x31c3 && xmodem_crc16((const uint8_t *)"", 0) == 0);
    static const size_t sizes[] = {0, 1, 127, 128, 129, 255, 256, 1000, 1024, 1025, 5000};
    for (unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        transfer(sizes[i], 0, 1, 0, 0, 1);       /* XMODEM-CRC */
        transfer(sizes[i], 0, 0, 0, 0, 1);       /* the original checksum XMODEM: the receiver NAKs to start */
        transfer(sizes[i], 1, 1, 0, 0, 1);       /* XMODEM-1K */
    }
    /* Damaged frames are repeated; lost bytes are recovered by the timeouts. */
    transfer(3000, 0, 1, 3, 0, 1); transfer(3000, 0, 0, 4, 0, 1); transfer(4000, 1, 1, 2, 0, 1);
    transfer(2000, 0, 1, 0, 5, 1); transfer(2000, 0, 0, 0, 7, 1); transfer(3000, 1, 1, 3, 4, 1);
    /* Too many errors: every frame damaged. */
    { static struct xfile src, dst; memset(&src, 0, sizeof(src)); memset(&dst, 0, sizeof(dst)); src.length = 500; memset(src.data, 'q', 500);
      struct xmodem tx, rx; struct xmodem_io rd = {x_read, NULL, &src}, wr = {NULL, x_write, &dst};
      xmodem_send_init(&tx, &rd, 0); xmodem_receive_init(&rx, &wr, 1); struct wire w = {1, 0, 0, 0}; run(&tx, &rx, &w, 600000);
      assert(tx.state == XM_FAILED && strstr(tx.message, "Too many errors")); assert(rx.state == XM_FAILED || rx.state == XM_RUN || rx.state == XM_START); }
    /* The receiver's first requests: C every three seconds, then the checksum fallback. */
    { static struct xfile dst; memset(&dst, 0, sizeof(dst)); struct xmodem rx; struct xmodem_io wr = {NULL, x_write, &dst}; xmodem_receive_init(&rx, &wr, 1);
      uint8_t out[XMODEM_OUT]; xmodem_tick(&rx, 2999); assert(!xmodem_take(&rx, out, sizeof(out)));
      xmodem_tick(&rx, 1); assert(xmodem_take(&rx, out, sizeof(out)) == 1 && out[0] == 'C');
      for (int i = 0; i < 2; i++) { xmodem_tick(&rx, 3000); assert(xmodem_take(&rx, out, sizeof(out)) == 1 && out[0] == 'C'); }
      xmodem_tick(&rx, 3000); assert(xmodem_take(&rx, out, sizeof(out)) == 1 && out[0] == XMODEM_NAK && !rx.crc);   /* an old sender */
      for (int i = 0; i < 40 && !xmodem_finished(&rx); i++) xmodem_tick(&rx, 3000);
      assert(rx.state == XM_FAILED && strstr(rx.message, "did not answer")); }
    /* The sender gives up after a minute of silence, and stops on a double CAN. */
    { static struct xfile src; memset(&src, 0, sizeof(src)); src.length = 10; struct xmodem tx; struct xmodem_io rd = {x_read, NULL, &src}; xmodem_send_init(&tx, &rd, 0);
      xmodem_tick(&tx, 59000); assert(tx.state == XM_START); xmodem_tick(&tx, 1000); assert(tx.state == XM_FAILED && strstr(tx.message, "did not answer"));
      xmodem_send_init(&tx, &rd, 0); uint8_t can[2] = {XMODEM_CAN, XMODEM_CAN}; assert(xmodem_input(&tx, can, 2) == 2 && tx.state == XM_CANCELLED);
      xmodem_send_init(&tx, &rd, 0); uint8_t one[3] = {XMODEM_CAN, 'C', XMODEM_CAN}; xmodem_input(&tx, one, 3); assert(tx.state != XM_CANCELLED); }
    { static struct xfile dst; memset(&dst, 0, sizeof(dst)); struct xmodem rx; struct xmodem_io wr = {NULL, x_write, &dst}; xmodem_receive_init(&rx, &wr, 1);
      uint8_t can[2] = {XMODEM_CAN, XMODEM_CAN}; xmodem_input(&rx, can, 2); assert(rx.state == XM_CANCELLED);
      xmodem_receive_init(&rx, &wr, 1); xmodem_cancel(&rx); uint8_t out[8]; assert(xmodem_take(&rx, out, 8) == 2 && out[0] == XMODEM_CAN && rx.state == XM_CANCELLED && xmodem_finished(&rx)); }
    /* Out-of-sequence and duplicate blocks. */
    { static struct xfile dst; memset(&dst, 0, sizeof(dst)); struct xmodem rx; struct xmodem_io wr = {NULL, x_write, &dst}; xmodem_receive_init(&rx, &wr, 0);
      uint8_t frame[3 + 128 + 1] = {XMODEM_SOH}; frame[1] = 1; frame[2] = 0xfe; memset(frame + 3, 'a', 128); frame[131] = (uint8_t)(128 * 'a');
      uint8_t out[16];
      assert(xmodem_input(&rx, frame, sizeof(frame)) == sizeof(frame) && xmodem_take(&rx, out, 16) == 1 && out[0] == XMODEM_ACK);
      assert(xmodem_input(&rx, frame, sizeof(frame)) == sizeof(frame) && xmodem_take(&rx, out, 16) == 1 && out[0] == XMODEM_ACK && rx.blocks == 1);   /* a repeat: acknowledged, not stored twice */
      frame[1] = 5; frame[2] = 0xfa; xmodem_input(&rx, frame, sizeof(frame)); assert(xmodem_take(&rx, out, 16) == 2 && rx.state == XM_FAILED);
      uint8_t eot = XMODEM_EOT; xmodem_input(&rx, &eot, 1); }
    /* A file that cannot be written or read ends the transfer cleanly. */
    { static struct xfile src, dst; memset(&src, 0, sizeof(src)); memset(&dst, 0, sizeof(dst)); src.length = 300; memset(src.data, 'k', 300); dst.write_error = 1;
      struct xmodem tx, rx; struct xmodem_io rd = {x_read, NULL, &src}, wr = {NULL, x_write, &dst}; xmodem_send_init(&tx, &rd, 0); xmodem_receive_init(&rx, &wr, 1);
      struct wire w = {0, 0, 0, 0}; run(&tx, &rx, &w, 100000); assert(rx.state == XM_FAILED && strstr(rx.message, "could not be written"));
      memset(&dst, 0, sizeof(dst)); src.at = 0; src.read_error = 1; xmodem_send_init(&tx, &rd, 0); xmodem_receive_init(&rx, &wr, 1); run(&tx, &rx, &w, 100000);
      assert(tx.state == XM_FAILED && strstr(tx.message, "could not be read")); }
    /* The bytes of a pending answer are taken in pieces. */
    { static struct xfile src; memset(&src, 0, sizeof(src)); src.length = 300; memset(src.data, 'k', 300); struct xmodem tx; struct xmodem_io rd = {x_read, NULL, &src}; xmodem_send_init(&tx, &rd, 0);
      uint8_t c = 'C'; xmodem_input(&tx, &c, 1); uint8_t part[100]; size_t total = 0, n; while ((n = xmodem_take(&tx, part, sizeof(part))) > 0) total += n; assert(total == 133); }
}

/* ---- the connection model ---- */
static struct serial_term *new_term(struct fake *f) { static struct serial_term t; struct serial_ops o = ops_for(f); serial_init(&t, &o); return &t; }
static void format_tests(void)
{
    struct serial_line l; assert(!serial_parse_format("8N1", &l) && l.data_bits == 8 && l.parity == SERIAL_NONE && l.stop_bits == 1);
    assert(!serial_parse_format("7e2", &l) && l.data_bits == 7 && l.parity == SERIAL_EVEN && l.stop_bits == 2);
    assert(!serial_parse_format("5M1", &l) && l.parity == SERIAL_MARK && !serial_parse_format("6s1", &l) && l.parity == SERIAL_SPACE && !serial_parse_format("8o1", &l) && l.parity == SERIAL_ODD);
    assert(serial_parse_format("9N1", &l) && serial_parse_format("4N1", &l) && serial_parse_format("8X1", &l) && serial_parse_format("8N3", &l) && serial_parse_format("8N0", &l) && serial_parse_format("8N", &l) && serial_parse_format("", &l) && serial_parse_format(NULL, &l));
    char text[8]; serial_format_text(&(struct serial_line){9600, 7, SERIAL_ODD, 2}, text, sizeof(text)); assert(!strcmp(text, "7O2"));
    assert(serial_baud_valid(9600) && serial_baud_valid(115200) && serial_baud_valid(110) && !serial_baud_valid(0) && !serial_baud_valid(12345));
}
static void model_tests(const char *scratch)
{
    static struct fake f; memset(&f, 0, sizeof(f));
    struct serial_term *t = new_term(&f);
    assert(t->port == 1 && t->line.baud == 9600 && !t->connected && t->ansi);
    f.open_error = -EBUSY; assert(serial_connect(t) == -EBUSY && !t->connected && strstr(t->message, "in use")); f.open_error = -ENOENT; assert(serial_connect(t) == -ENOENT && strstr(t->message, "no such port"));
    f.open_error = 0; assert(!serial_connect(t) && t->connected && f.opened && f.opened_number == 1 && f.configures == 1 && f.line.baud == 9600 && f.outputs == (SERIAL_DTR | SERIAL_RTS));
    assert(!serial_set_modem(t, SERIAL_DTR | SERIAL_RTS));
    assert(!serial_connect(t));                                                                  /* connecting twice does nothing */
    char status[256]; serial_status_line(t, status, sizeof(status)); assert(strstr(status, "Connected   COM1 9600 8N1"));
    /* Port, line and modem changes while connected. */
    assert(!serial_set_port(t, 3) && f.opened_number == 3 && f.closes == 1 && t->connected);
    assert(serial_set_port(t, 0) == -EINVAL && serial_set_port(t, 9) == -EINVAL && t->port == 3);
    assert(!serial_set_line(t, &(struct serial_line){19200, 7, SERIAL_EVEN, 2}) && f.line.baud == 19200 && f.line.data_bits == 7 && f.line.parity == SERIAL_EVEN && f.line.stop_bits == 2);
    assert(serial_set_line(t, &(struct serial_line){1234, 8, 0, 1}) == -EINVAL && serial_set_line(t, &(struct serial_line){9600, 9, 0, 1}) == -EINVAL && serial_set_line(t, &(struct serial_line){9600, 8, 7, 1}) == -EINVAL && t->line.baud == 19200);
    assert(!serial_set_modem(t, SERIAL_DTR) && f.outputs == SERIAL_DTR && t->outputs == SERIAL_DTR && !serial_set_modem(t, 0xff) && f.outputs == (SERIAL_DTR | SERIAL_RTS | SERIAL_RTS_CTS));
    assert(!serial_set_modem(t, SERIAL_DTR | SERIAL_RTS));
    serial_disconnect(t); assert(!t->connected && !f.opened && f.closes == 2); serial_disconnect(t); assert(f.closes == 2);
    assert(!serial_set_port(t, 2) && !t->connected && t->port == 2);                              /* idle: only the number changes */
    assert(!serial_connect(t) && f.opened_number == 2);

    /* Keys. */
    f.tx_len = 0;
    assert(serial_key(t, 0x1e, 'a', 0) == 1 && serial_key(t, DU_KEY_ENTER, 0, 0) == 1 && serial_key(t, DU_KEY_BACKSPACE, 0, 0) == 1 && serial_key(t, DU_KEY_TAB, 0, 0) == 1);
    assert(serial_key(t, DU_KEY_ESC, 0, 0) == 1 && serial_key(t, DU_KEY_DELETE, 0, 0) == 1 && serial_key(t, DU_KEY_UP, 0, 0) == 3 && serial_key(t, DU_KEY_LEFT, 0, 0) == 3 && serial_key(t, DU_KEY_HOME, 0, 0) == 3);
    assert(serial_key(t, 0x2e, 0, DU_CTRL) == 1 && serial_key(t, 0x10, 0, DU_CTRL) == 1 && serial_key(t, 0x2c, 0, DU_CTRL) == 1 && serial_key(t, 0x1e, 0, DU_CTRL) == 1);
    assert(serial_key(t, 0x02, 0, DU_CTRL) == 0 && serial_key(t, DU_KEY_F1, 0, 0) == 3 && serial_key(t, 0, 0xe8, 0) == 1 && serial_key(t, 0, 0x100, 0) == 0);
    serial_pump(t, 20);
    /* net7: F1 is the VT100 PF1 key (ESC O P), as the emulation's keypad sends it. */
    static const uint8_t wanted[] = {'a', '\r', 8, 9, 0x1b, 0x7f, 0x1b, '[', 'A', 0x1b, '[', 'D', 0x1b, '[', 'H', 3, 17, 26, 1, 0x1b, 'O', 'P', 0xe8};
    assert(f.tx_len == sizeof(wanted) && !memcmp(f.tx, wanted, sizeof(wanted)) && t->transmitted == sizeof(wanted));
    t->send_lf = 1; f.tx_len = 0; serial_key(t, DU_KEY_ENTER, 0, 0); serial_pump(t, 20); assert(f.tx_len == 2 && f.tx[0] == '\r' && f.tx[1] == '\n'); t->send_lf = 0;
    /* Local echo goes to the screen; without it nothing does. */
    serial_clear(t); serial_key(t, 0x2d, 'x', 0); { char row[81]; screen_row_text(&t->screen, 0, row); assert(!row[0]); }
    t->local_echo = 1; serial_key(t, 0x2d, 'x', 0); { char row[81]; screen_row_text(&t->screen, 0, row); assert(!strcmp(row, "x")); } t->local_echo = 0;
    /* Receiving: the screen, the received count, the line-end option, scrolling the view back. */
    serial_clear(t); push(&f, "Hello\r\nline2"); serial_pump(t, 20); { char row[81]; screen_row_text(&t->screen, 1, row); assert(!strcmp(row, "line2") && t->received >= 12); }
    t->receive_lf = 1; serial_clear(t); push(&f, "a\rb\r\nc\r"); serial_pump(t, 20);
    { char r0[81], r1[81], r2[81]; screen_row_text(&t->screen, 0, r0); screen_row_text(&t->screen, 1, r1); screen_row_text(&t->screen, 2, r2); assert(!strcmp(r0, "a") && !strcmp(r1, "b") && !strcmp(r2, "c")); }
    t->receive_lf = 0;
    /* A full transmit queue accepts what fits, and a port that takes a few bytes at a time loses nothing. */
    f.tx_len = 0; f.accept_limit = 3; { uint8_t big[200]; for (int i = 0; i < 200; i++) big[i] = (uint8_t)('A' + i % 26); assert(serial_send(t, big, 200) == 200); for (int i = 0; i < 400 && t->tx_count; i++) serial_pump(t, 20); assert(f.tx_len == 200 && !memcmp(f.tx, big, 200)); }
    f.accept_limit = 0; { static uint8_t huge[SERIAL_TX + 500]; memset(huge, 'h', sizeof(huge)); f.tx_len = 0; assert(serial_send(t, huge, sizeof(huge)) == SERIAL_TX); serial_pump(t, 20); assert(f.tx_len == SERIAL_TX); }
    f.write_error = -EIO; serial_send(t, (const uint8_t *)"zz", 2); serial_pump(t, 20); assert(!t->tx_count && strstr(t->message, "write error")); f.write_error = 0; t->message[0] = 0;
    f.read_error = -EIO; serial_pump(t, 20); assert(strstr(t->message, "read error")); f.read_error = 0; t->message[0] = 0;
    f.modem_inputs = 0x30; serial_pump(t, 20); serial_status_line(t, status, sizeof(status)); assert(strstr(status, "CTS DSR"));
    /* Capture. */
    char path[1100]; snprintf(path, sizeof(path), "%s/capture.txt", scratch); remove(path);
    assert(!serial_capture_start(t, path) && t->capture); push(&f, "alpha\r\nbeta\x01\x1b[2J\t\r\n"); serial_pump(t, 20);
    serial_status_line(t, status, sizeof(status)); assert(strstr(status, "CAPTURE")); serial_capture_stop(t); assert(!t->capture);
    { uint8_t got[200]; size_t n = read_file(path, got, sizeof(got)); got[n] = 0; assert(!strcmp((char *)got, "alpha\r\nbeta[2J\t\r\n")); }   /* control bytes are not written */
    assert(!serial_capture_start(t, path)); push(&f, "more"); serial_pump(t, 20); serial_capture_stop(t);
    { uint8_t got[200]; size_t n = read_file(path, got, sizeof(got)); got[n] = 0; assert(strstr((char *)got, "[2J\t\r\nmore")); }   /* appended */
    assert(serial_capture_start(t, "/no-such-folder/x.txt") < 0 && !t->capture);
    char longpath[600]; memset(longpath, 'p', sizeof(longpath)); longpath[599] = 0; assert(serial_capture_start(t, longpath) == -ENAMETOOLONG);
    remove(path);
    /* Sending a text file: line ends become returns, large files go out over many turns. */
    char text_path[1100]; snprintf(text_path, sizeof(text_path), "%s/send.txt", scratch);
    write_file(text_path, "one\ntwo\r\nthree", 14); f.tx_len = 0;
    assert(!serial_send_text_file(t, text_path) && t->text && serial_send_text_file(t, text_path) == -EBUSY); serial_pump(t, 20);
    assert(!t->text && f.tx_len == 13 && !memcmp(f.tx, "one\rtwo\rthree", 13));
    t->send_lf = 1; f.tx_len = 0; assert(!serial_send_text_file(t, text_path)); serial_pump(t, 20); assert(f.tx_len == 15 && !memcmp(f.tx, "one\r\ntwo\r\nthree", 15)); t->send_lf = 0;
    { static char big[20000]; for (int i = 0; i < 20000; i++) big[i] = (char)('a' + i % 26); write_file(text_path, big, sizeof(big)); f.tx_len = 0;
      assert(!serial_send_text_file(t, text_path)); int turns = 0; while (t->text && turns++ < 100) serial_pump(t, 20); assert(!t->text && turns > 2 && f.tx_len == 20000 && !memcmp(f.tx, big, 20000)); }
    t->local_echo = 1; serial_clear(t); write_file(text_path, "xy", 2); serial_send_text_file(t, text_path); serial_pump(t, 20); { char row[81]; screen_row_text(&t->screen, 0, row); assert(!strcmp(row, "xy")); } t->local_echo = 0;
    assert(serial_send_text_file(t, "/no/such/file") < 0);
    serial_disconnect(t); assert(serial_send_text_file(t, text_path) == -ENOTCONN && serial_xmodem_send(t, text_path, 0) == -ENOTCONN && serial_xmodem_receive(t, text_path, 1) == -ENOTCONN);
    assert(serial_key(t, 0x1e, 'a', 0) == 0);                                                      /* not connected: nothing is sent */
    serial_pump(t, 20);
    serial_close_files(t);
}
/* Two terminals joined by a null-modem cable transfer a file by XMODEM through the whole stack. */
static void cable_tests(const char *scratch)
{
    static struct fake fa, fb; memset(&fa, 0, sizeof(fa)); memset(&fb, 0, sizeof(fb)); fa.peer = &fb; fb.peer = &fa;
    static struct serial_term a, b; struct serial_ops oa = ops_for(&fa), ob = ops_for(&fb); serial_init(&a, &oa); serial_init(&b, &ob);
    assert(!serial_connect(&a) && !serial_connect(&b));
    assert(!serial_set_modem(&a, SERIAL_DTR|SERIAL_RTS|SERIAL_RTS_CTS));
    assert(!serial_set_modem(&b, SERIAL_DTR|SERIAL_RTS|SERIAL_RTS_CTS));
    fa.modem_inputs=fb.modem_inputs=0x10;
    static uint8_t data[7000]; for (size_t i = 0; i < sizeof(data); i++) data[i] = (uint8_t)(i * 31 + 5);
    char src[1100], dst[1100]; snprintf(src, sizeof(src), "%s/xsrc.bin", scratch); snprintf(dst, sizeof(dst), "%s/xdst.bin", scratch);
    for (int mode = 0; mode < 2; mode++) {
        write_file(src, data, mode ? 7000 : 3333); remove(dst);
        assert(!serial_xmodem_receive(&b, dst, 1) && !serial_xmodem_send(&a, src, mode) && a.xm_active && b.xm_active);
        assert(serial_send_text_file(&a, src) == -EBUSY && serial_xmodem_send(&a, src, 0) == -EBUSY && serial_key(&a, 0x1e, 'a', 0) == 0);   /* busy: no typing mid-transfer */
        fa.modem_inputs=fb.modem_inputs=0;
        size_t stalled_a=fa.tx_len, stalled_b=fb.tx_len;
        for (int pause=0;pause<80;pause++) { serial_pump(&a,1000); serial_pump(&b,1000); }
        assert(a.xm_active && b.xm_active && fa.tx_len==stalled_a && fb.tx_len==stalled_b);
        fa.modem_inputs=fb.modem_inputs=0x10;
        for (int turn = 0; turn < 20000 && (a.xm_active || b.xm_active); turn++) { serial_pump(&a, 20); serial_pump(&b, 20); }
        assert(!a.xm_active && !b.xm_active && strstr(a.message, "Transfer complete") && strstr(b.message, "Transfer complete"));
        uint8_t got[8000]; size_t n = read_file(dst, got, sizeof(got)); assert(n == (mode ? 7000u : 3333u) && !memcmp(got, data, n));
    }
    /* Cancelling mid-way: the sender stops, the receiver sees CAN CAN, no half file stays behind. */
    write_file(src, data, 7000); remove(dst);
    assert(!serial_xmodem_receive(&b, dst, 1) && !serial_xmodem_send(&a, src, 0));
    for (int turn = 0; turn < 30; turn++) { serial_pump(&a, 20); serial_pump(&b, 20); }
    fa.modem_inputs=fb.modem_inputs=0;
    serial_xmodem_cancel(&a); serial_pump(&a,20);
    assert(!a.xm_active); /* local cancellation finishes even while CTS blocks CAN */
    fa.modem_inputs=fb.modem_inputs=0x10;
    for (int turn = 0; turn < 20 && (a.xm_active || b.xm_active); turn++) { serial_pump(&a, 20); serial_pump(&b, 20); }
    assert(!a.xm_active && !b.xm_active && strstr(a.message, "cancelled") && strstr(b.message, "cancelled"));
    serial_xmodem_cancel(&a);                                                                      /* nothing running: no effect */
    /* G27B protocols use the same UART pump, staged destinations and partial writes. */
    for(int protocol=TRANSFER_YMODEM;protocol<=TRANSFER_YMODEMG;protocol++) {
        data[6999]=0x1a;memset(data+20,24,8);write_file(src,data,sizeof(data));
        write_file(dst,"old destination",15);fa.accept_limit=7;fb.accept_limit=3;
        assert(!serial_transfer_start(&b,dst,protocol,0) && !serial_transfer_start(&a,src,protocol,1));
        fa.modem_inputs=fb.modem_inputs=0;
        size_t before_a=fa.tx_len, before_b=fb.tx_len;
        for (int pause=0;pause<80;pause++) { serial_pump(&a,1000); serial_pump(&b,1000); }
        assert(a.xm_active && b.xm_active && fa.tx_len==before_a && fb.tx_len==before_b);
        fa.modem_inputs=fb.modem_inputs=0x10;
        uint8_t got[8000];assert(read_file(dst,got,sizeof(got))==15 && !memcmp(got,"old destination",15));
        for(int turn=0;turn<20000 && (a.xm_active || b.xm_active);turn++) { serial_pump(&a,20);serial_pump(&b,20); }
        assert(!a.xm_active && !b.xm_active && strstr(a.message,"complete") && strstr(b.message,"complete"));
        assert(read_file(dst,got,sizeof(got))==sizeof(data) && !memcmp(got,data,sizeof(data)));
        write_file(dst,"preserve",8);
        assert(!serial_transfer_start(&b,dst,protocol,0) && !serial_transfer_start(&a,src,protocol,1));
        serial_pump(&a,20);serial_pump(&b,20);serial_xmodem_cancel(&a);
        for(int turn=0;turn<12000 && (a.xm_active || b.xm_active);turn++) { serial_pump(&a,20);serial_pump(&b,20); }
        assert(!a.xm_active && !b.xm_active);
        assert(read_file(dst,got,sizeof(got))==8 && !memcmp(got,"preserve",8));
        assert(!a.transfer && !b.transfer && !a.xm_file && !b.xm_file && !b.transfer_temp[0]);
    }
    serial_disconnect(&a); serial_disconnect(&b);
    /* Disconnecting a running transfer cancels it. */
    assert(!serial_connect(&a) && !serial_xmodem_send(&a, src, 0) && a.xm_active); serial_disconnect(&a); assert(!a.xm_active && !a.connected);
    serial_close_files(&a); serial_close_files(&b);
    assert(serial_xmodem_send(&a, "/no/such/file", 0) == -ENOTCONN);
    remove(src); remove(dst);
}

/* A quarantined UART cannot prevent local cancellation or retain open files. */
static void status_cancel_tests(const char *scratch)
{
    static struct fake f;
    static struct serial_term t;
    char path[512], staging[512]; uint8_t got[64];
    snprintf(path, sizeof(path), "%s/status-cancel.bin", scratch);
    for (int protocol = 0; protocol <= TRANSFER_YMODEMG; protocol++) {
        for (int sending = 0; sending <= 1; sending++) {
            for (int full = 0; full <= 1; full++) {
                memset(&f, 0, sizeof(f)); struct serial_ops o = ops_for(&f);
                serial_init(&t, &o);
                assert(!serial_set_modem(&t, SERIAL_DTR | SERIAL_RTS | SERIAL_RTS_CTS));
                assert(!serial_connect(&t));
                write_file(path, "keep destination", 16);
                int r = protocol ? serial_transfer_start(&t, path, protocol, sending) :
                    sending ? serial_xmodem_send(&t, path, 0) : serial_xmodem_receive(&t, path, 1);
                assert(!r && t.xm_active && t.xm_file);
                int fd = fileno(t.xm_file);
                snprintf(staging, sizeof(staging), "%s", t.transfer_temp);
                if (staging[0]) assert(read_file(staging, got, sizeof(got)) == 0);
                serial_pump(&t, 20); /* CTS low: protocol output stays queued. */
                f.status_error = -ENODEV;
                serial_pump(&t, 20);
                assert(t.xm_active && t.xm_file && !f.tx_len && strstr(t.message, "status"));
                if (full) { memset(t.tx, 'x', sizeof(t.tx)); t.tx_count = SERIAL_TX; }
                serial_xmodem_cancel(&t);
                serial_pump(&t, 20);
                assert(!t.xm_active && !t.xm_file && !t.transfer && !t.transfer_temp[0]);
                errno = 0; assert(fcntl(fd, F_GETFD) == -1 && errno == EBADF);
                if (staging[0]) { errno = 0; assert(!fopen(staging, "rb") && errno == ENOENT); }
                if (!sending && !protocol) { errno = 0; assert(!fopen(path, "rb") && errno == ENOENT); }
                else assert(read_file(path, got, sizeof(got)) == 16 && !memcmp(got, "keep destination", 16));
                assert(!f.tx_len && t.tx_count); /* cancellation bytes await a usable port */
                unsigned queued = t.tx_count;
                f.status_error = 0; f.modem_inputs = 0x10;
                serial_pump(&t, 20);
                assert(!t.tx_count && f.tx_len == queued);
                if (protocol != TRANSFER_KERMIT) {
                    assert(queued == (protocol ? 8u : 2u));
                    for (unsigned i = 0; i < queued; i++) assert(f.tx[i] == XMODEM_CAN);
                } else assert(queued < 64 && f.tx[0] == 1); /* Kermit error packet */
                serial_disconnect(&t); serial_close_files(&t); remove(path);
            }
        }
    }
}

/* ---- reusable connections ---- */
static void profile_tests(const char *scratch)
{
    static struct fake f, other;
    static struct serial_term t, independent;
    memset(&f,0,sizeof(f)); memset(&other,0,sizeof(other));
    struct serial_ops o=ops_for(&f), oo=ops_for(&other);
    serial_init(&t,&o); serial_init(&independent,&oo);
    t.port=6; t.line=(struct serial_line){19200,7,SERIAL_ODD,2};
    t.outputs=SERIAL_DTR|SERIAL_RTS|SERIAL_RTS_CTS;
    t.ansi=0; t.local_echo=t.send_lf=t.receive_lf=1;
    char path[512], second[512], staging[520];
    snprintf(path,sizeof(path),"%s/connection.cserial",scratch);
    snprintf(second,sizeof(second),"%s/other.cserial",scratch);
    assert(!serial_profile_save(&t,path));
    assert(!serial_profile_save(&independent,second));
    serial_profile_new(&t); assert(t.port==1 && !t.connected);
    assert(!serial_profile_open(&t,path) && t.connected && f.opened_number==6);
    assert(f.line.baud==19200 && f.line.data_bits==7 && f.line.parity==SERIAL_ODD && f.line.stop_bits==2);
    assert(t.outputs==11 && f.outputs==11 && !t.ansi && !t.screen.ansi && t.local_echo && t.send_lf && t.receive_lf);
    assert(!serial_profile_open(&independent,second) && independent.port==1 && independent.ansi && !independent.local_echo);
    assert(t.port==6); /* independent files and models */
    unsigned old_port=t.port;
    assert(serial_profile_open(&t,"/no/such/connection")==-ENOENT && t.connected && t.port==old_port);
    uint8_t original[256], got[256]; size_t len=read_file(path,original,sizeof(original));
    assert(len<sizeof(original));
    for (size_t n=0;n<len;n++) {
        write_file(path,original,n);
        assert(serial_profile_open(&t,path)==-EINVAL && t.connected && t.port==old_port);
    }
    const char *bad[]={"CiukiOS Serial 2\n", "CiukiOS Serial 1\nport=999999999999999999999\n", "CiukiOS Serial 1\nport=-1\n"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) { write_file(path,bad[i],strlen(bad[i])); assert(serial_profile_open(&t,path)==-EINVAL); }
    memcpy(got,original,len); got[0]=0; write_file(path,got,len); assert(serial_profile_open(&t,path)==-EINVAL);
    memcpy(got,original,len); got[len-2]='2'; write_file(path,got,len); assert(serial_profile_open(&t,path)==-EINVAL);
    memcpy(got,original,len); got[len]= 'x'; write_file(path,got,len+1); assert(serial_profile_open(&t,path)==-EINVAL);
    const char *keys[]={"port=", "baud=", "data=", "parity=", "stop=", "outputs=", "echo=", "send_lf=", "receive_lf=", "ansi="};
    const char *values[]={"9", "999999", "9", "9", "0", "4", "2", "2", "2", "2"};
    for (unsigned i=0;i<sizeof(keys)/sizeof(*keys);i++) {
        char invalid[256]; memcpy(invalid,original,len); invalid[len]=0;
        char *value=strstr(invalid,keys[i])+strlen(keys[i]), *end=strchr(value,'\n');
        size_t tail=len-(size_t)(end-invalid), replace=strlen(values[i]);
        memmove(value+replace,end,tail); memcpy(value,values[i],replace);
        write_file(path,invalid,(size_t)(value-invalid)+replace+tail);
        assert(serial_profile_open(&t,path)==-EINVAL && t.connected && t.port==old_port);
    }
    memset(got,'x',sizeof(got)); write_file(path,got,sizeof(got)); assert(serial_profile_open(&t,path)==-EINVAL);
    write_file(path,original,len);
    snprintf(staging,sizeof(staging),"%s.tmp",path); write_file(staging,"occupied",8);
    assert(serial_profile_save(&t,path)==-EEXIST);
    assert(read_file(path,got,sizeof(got))==len && !memcmp(got,original,len));
    remove(staging);
    assert(serial_profile_save(&t,"/no/such/directory/profile")==-ENOENT);
    assert(serial_profile_save(&t,scratch)<0); /* rename failure leaves destination intact */
    f.open_error=-EBUSY; assert(serial_profile_open(&t,path)==-EBUSY && !t.connected && strstr(t.message,"in use"));
    f.open_error=-ENODEV; assert(serial_profile_open(&t,path)==-ENODEV && strstr(t.message,"no such port"));
    f.open_error=0; assert(!serial_profile_open(&t,path));
    assert(!serial_xmodem_receive(&t,second,1)); serial_profile_new(&t);
    assert(!t.xm_active && !t.connected && !t.xm_file && !t.tx_count && t.port==1);
    serial_disconnect(&independent); serial_close_files(&independent); serial_close_files(&t);
    remove(path); remove(second);
}
static unsigned sound_calls, sound_event;
static void test_sound(void *ctx, unsigned event) { assert(ctx==&sound_calls); sound_calls++; sound_event=event; }
/* ---- the window ---- */
static uint32_t pixels[SERIAL_W * SERIAL_H];
static struct du_ui ui; static struct serial_app app;
static unsigned lit(struct du_rect r)    /* pixels of the grid area that differ from the black paper */
{
    unsigned n = 0; for (int y = r.y; y < r.y + r.h; y++) for (int x = r.x; x < r.x + r.w; x++) n += (pixels[y * SERIAL_W + x] & 0xffffff) != 0; return n;
}
static void window_tests(const char *scratch, const char *folder)
{
    static struct fake f; memset(&f, 0, sizeof(f));
    du_init(&ui, pixels, SERIAL_W, SERIAL_H);
    memset(&app, 0, sizeof(app)); struct serial_ops o = ops_for(&f); serial_init(&app.term, &o); app.folder = scratch;
    serial_attach(&app, &ui); du_render(&ui);
    at_save(folder, "serial-disconnected", &ui);
    struct serial_term *t = &app.term;
    assert((app.call_items[1].flags & DU_ITEM_DISABLED) && !(app.call_items[0].flags & DU_ITEM_DISABLED) && (app.transfer_items[0].flags & DU_ITEM_DISABLED));
    assert(strstr(du_get(&ui, SV_STATUS)->text, "Disconnected") && strstr(du_get(&ui, SV_STATUS)->text, "COM1 9600 8N1"));
    struct du_rect grid = {4, 24, 80 * 7, 24 * 16};
    assert(lit(grid) == 0);
    /* Keys do nothing while disconnected; Connect opens the port. */
    at_tap(&ui, 0x1e); assert(!t->tx_count && !f.tx_len);
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_CONNECT}, &app);
    assert(t->connected && f.opened && (app.call_items[0].flags & DU_ITEM_DISABLED) && !(app.call_items[1].flags & DU_ITEM_DISABLED) && !(app.transfer_items[0].flags & DU_ITEM_DISABLED));
    assert(strstr(du_get(&ui, SV_STATUS)->text, "Connected"));
    /* Typed keys go out through the pump; received text appears on the grid. */
    at_tap(&ui, 0x23); at_tap(&ui, 0x17); at_tap(&ui, DU_KEY_ENTER); serial_tick(&app, 20);
    assert(f.tx_len == 3 && f.tx[0] == 'h' && f.tx[1] == 'i' && f.tx[2] == '\r');
    push(&f, "login: \x1b[1mroot\x1b[0m\r\nPassword:"); serial_tick(&app, 20); du_render(&ui);
    assert(lit(grid) > 100); at_save(folder, "serial-connected", &ui);
    assert(strstr(du_get(&ui, SV_STATUS)->text, "RX ") && strstr(du_get(&ui, SV_STATUS)->text, "TX 3"));
    { char row[81]; screen_row_text(&t->screen, 0, row); assert(!strcmp(row, "login: root")); }
    /* The timer event runs a tick. */
    push(&f, "!"); serial_event(&ui, &(struct du_event){.type = DU_EV_TICK, .id = SV_TIMER}, &app); { char row[81]; screen_row_text(&t->screen, 1, row); assert(!strcmp(row, "Password:!")); }
    /* BEL dispatch follows the toolkit's configured policy callback, once per pump. */
    ui.sound=test_sound; ui.sound_ctx=&sound_calls;
    push(&f,"\a\a"); serial_tick(&app,20); assert(sound_calls==1 && sound_event==du_message_sound(DU_DLG_ICON_INFO));
    serial_tick(&app,20); assert(sound_calls==1);
    ui.sound=NULL; push(&f,"\a"); serial_tick(&app,20); assert(sound_calls==1);
    /* View options. */
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_ECHO}, &app); assert(t->local_echo && (app.view_items[0].flags & DU_ITEM_CHECKED));
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_SEND_LF}, &app); serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_RECEIVE_LF}, &app);
    assert(t->send_lf && t->receive_lf);
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_ANSI}, &app); assert(!t->ansi && !t->screen.ansi); serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_ANSI}, &app); assert(t->ansi);
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_ECHO}, &app); serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_SEND_LF}, &app); serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_RECEIVE_LF}, &app);
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_DTR}, &app); assert(f.outputs == SERIAL_RTS && !(app.view_items[5].flags & DU_ITEM_CHECKED) && (app.view_items[6].flags & DU_ITEM_CHECKED));
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_RTS}, &app); assert(f.outputs == 0);
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_DTR}, &app); serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_RTS}, &app); assert(f.outputs == 3);
    /* Scroll-back with Page Up. */
    for (int i = 0; i < 60; i++) { char line[24]; snprintf(line, sizeof(line), "scroll %d\r\n", i); push(&f, line); }
    serial_tick(&app, 20); serial_tick(&app, 20); serial_tick(&app, 20); serial_tick(&app, 20); assert(t->screen.history_count > 30);
    at_tap(&ui, DU_KEY_PGUP); assert(t->scroll_back == 12); at_tap(&ui, DU_KEY_PGUP); assert(t->scroll_back == 24);
    for (int i = 0; i < 10; i++) at_tap(&ui, DU_KEY_PGUP); assert(t->scroll_back == (int)t->screen.history_count);
    du_render(&ui); at_save(folder, "serial-scrollback", &ui);
    at_tap(&ui, DU_KEY_PGDN); assert(t->scroll_back < (int)t->screen.history_count); for (int i = 0; i < 10; i++) at_tap(&ui, DU_KEY_PGDN); assert(t->scroll_back == 0);
    at_tap(&ui, DU_KEY_PGUP); at_tap(&ui, 0x1e); assert(t->scroll_back == 0);                         /* typing returns to the live screen */
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_CLEAR}, &app); { char row[81]; screen_row_text(&t->screen, 0, row); assert(!row[0]); }
    /* fx-area-accessories: Edit menu. Copy needs a mouse selection; Select All takes the buffer; Paste is typed to the port. */
    assert(ui.menu_count == 6 && app.edit_items[2].id == SV_SELECT_ALL);
    push(&f, "alpha beta\r\ngamma\r\n"); serial_tick(&app, 20); du_render(&ui);
    assert(!app.sel.active && (app.edit_items[0].flags & DU_ITEM_DISABLED) && !(app.edit_items[1].flags & DU_ITEM_DISABLED));
    {
        struct ciuki_input_event down = {.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 1}, up = {.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 0};
        at_move(&ui, 4 + 6 * 7 + 2, 24 + 2); du_input(&ui, &down); at_move(&ui, 4 + 2 * 7 + 2, 24 + 16 + 2); du_input(&ui, &up);
        assert(app.sel.active && !(app.edit_items[0].flags & DU_ITEM_DISABLED));
        serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_COPY}, &app);
        assert(!strcmp(du_clipboard_get(), "beta\r\ngam"));
        du_render(&ui); at_save(folder, "serial-selection", &ui);
        at_click(&ui, 4 + 40 * 7, 24 + 12 * 16); assert(!app.sel.active);
        serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_SELECT_ALL}, &app); assert(app.sel.active);
        serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_COPY}, &app);
        assert(strstr(du_clipboard_get(), "alpha beta\r\ngamma"));
        push(&f, "more"); serial_tick(&app, 20); assert(!app.sel.active);          /* new output clears the selection */
        du_clipboard_set("one\ntwo\r\nthree"); size_t before = f.tx_len;
        serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_PASTE}, &app); serial_tick(&app, 20);
        assert(f.tx_len - before == 13 && !memcmp(f.tx + before, "one\rtwo\rthree", 13));
    }
    {   /* the selection model: scrolled-off lines, a backward drag and the measure-then-write contract */
        static struct screen sc; static char out[4096]; struct screen_selection sel;
        screen_init(&sc, SCREEN_VT100);
        for (int i = 0; i < 30; i++) { char line[32]; snprintf(line, sizeof(line), "row %02d  \r\n", i); screen_feed(&sc, (const uint8_t *)line, strlen(line)); }
        assert(sc.history_count >= 7 && screen_line_count(&sc) == sc.history_count + SCREEN_ROWS);
        assert(screen_line(&sc, 0) == screen_history_row(&sc, sc.history_count - 1) && !screen_line(&sc, screen_line_count(&sc)));
        assert(screen_view_line(&sc, 0, 0) == sc.history_count && screen_view_line(&sc, 3, 0) == sc.history_count - 3);
        screen_select_begin(&sel, 1, 4); assert(!sel.active); screen_select_extend(&sel, 1, 4); assert(!sel.active);   /* no drag, no selection */
        screen_select_extend(&sel, 0, 1);                                                                             /* backward, across two lines */
        assert(sel.active && screen_selected(&sel, 0, 1) && screen_selected(&sel, 1, 4) && !screen_selected(&sel, 0, 0) && !screen_selected(&sel, 1, 5));
        size_t need = screen_selection_text(&sc, &sel, NULL, 0);
        assert(need == strlen("ow 00\r\nrow 0") && need < sizeof(out));   /* line 0 from column 1, trailing blanks dropped */
        assert(screen_selection_text(&sc, &sel, out, sizeof(out)) == need && !strcmp(out, "ow 00\r\nrow 0"));
        memset(out, 'x', sizeof(out)); assert(screen_selection_text(&sc, &sel, out, need) == need && out[need] == 'x');   /* too small: no terminator written */
        screen_select_all(&sel, &sc);
        need = screen_selection_text(&sc, &sel, NULL, 0); assert(need > 0 && need < 40000);
        { char *all = malloc(need + 1); assert(all && screen_selection_text(&sc, &sel, all, need + 1) == need && !strncmp(all, "row 00\r\nrow 01", 14)); free(all); }
        screen_select_clear(&sel); assert(!screen_selection_text(&sc, &sel, out, sizeof(out)) && !out[0]);
    }
    /* Properties: port, speed and format; invalid input keeps the old values and says so. */
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_PROPERTIES}, &app);
    assert(ui.dialog.kind && !strcmp(ui.dialog.items[3].text, "1") && !strcmp(ui.dialog.items[5].text, "9600") && !strcmp(ui.dialog.items[7].text, "8N1"));
    du_render(&ui); at_save(folder, "serial-properties", &ui);
    ui.dialog.kind = 0;
    du_set_text(&ui.dialog.items[3], "4"); du_set_text(&ui.dialog.items[5], "115200"); du_set_text(&ui.dialog.items[7], "7E2");
    serial_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = SV_D_PROPS, .index = 0}, &app);
    assert(t->port == 4 && f.opened_number == 4 && t->line.baud == 115200 && t->line.data_bits == 7 && t->line.parity == SERIAL_EVEN && t->line.stop_bits == 2 && f.line.baud == 115200 && t->connected);
    du_set_text(&ui.dialog.items[5], "1234"); ui.dialog.kind = 0;
    serial_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = SV_D_PROPS, .index = 0}, &app); assert(t->line.baud == 115200 && ui.dialog.kind); ui.dialog.kind = 0;
    du_set_text(&ui.dialog.items[5], "9600"); du_set_text(&ui.dialog.items[3], "12"); serial_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = SV_D_PROPS, .index = 0}, &app); assert(t->port == 4); ui.dialog.kind = 0;
    du_set_text(&ui.dialog.items[3], "4"); du_set_text(&ui.dialog.items[7], "9X9"); serial_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = SV_D_PROPS, .index = 0}, &app); assert(t->line.data_bits == 7); ui.dialog.kind = 0;
    serial_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = SV_D_PROPS, .index = 1}, &app);   /* Cancel */
    /* Transfers through the file dialogs' results. */
    char path[1100]; snprintf(path, sizeof(path), "%s/ui-send.txt", scratch); write_file(path, "from the window\n", 16);
    f.tx_len = 0; serial_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = SV_D_TEXT, .index = 0, .text = path}, &app); serial_tick(&app, 20);
    assert(f.tx_len == 16);
    snprintf(path, sizeof(path), "%s/ui-capture.txt", scratch); remove(path);
    serial_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = SV_D_CAPTURE, .index = 0, .text = path}, &app); assert(t->capture && (app.transfer_items[3].flags & DU_ITEM_CHECKED));
    push(&f, "captured\r\n"); serial_tick(&app, 20);
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_CAPTURE}, &app); assert(!t->capture && !(app.transfer_items[3].flags & DU_ITEM_CHECKED));
    { uint8_t got[64]; size_t n = read_file(path, got, sizeof(got)); got[n] = 0; assert(!strcmp((char *)got, "captured\r\n")); }
    snprintf(path, sizeof(path), "%s/ui-x.bin", scratch); write_file(path, "0123456789", 10);
    app.xm_kind = 2; serial_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = SV_D_SEND, .index = 0, .text = path}, &app);
    assert(t->xm_active && t->xm_sending && t->xm.one_k && !(app.transfer_items[7].flags & DU_ITEM_DISABLED) && (app.transfer_items[1].flags & DU_ITEM_DISABLED));
    ui.sound=test_sound;
    unsigned before_bel=sound_calls; push(&f,"\a"); serial_tick(&app,20); assert(sound_calls==before_bel);
    ui.sound=NULL; /* transfer bytes never become terminal BEL notifications */
    du_render(&ui); at_save(folder, "serial-transfer", &ui);
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_XM_CANCEL}, &app); serial_tick(&app, 20); assert(!t->xm_active && (app.transfer_items[7].flags & DU_ITEM_DISABLED));
    serial_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = SV_D_RECEIVE, .index = 0, .text = path}, &app); assert(t->xm_active && !t->xm_sending);
    serial_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = SV_D_TEXT, .index = 0, .text = path}, &app); assert(strstr(t->message, "in use") || t->message[0]);   /* busy */
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_XM_CANCEL}, &app); serial_tick(&app, 20);
    serial_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = SV_D_TEXT, .index = 1, .text = path}, &app);   /* a cancelled dialog does nothing */
    remove(path);
    /* Disconnect and the port error path. */
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_DISCONNECT}, &app); assert(!t->connected && !f.opened && (app.view_items[5].flags & DU_ITEM_DISABLED));
    f.open_error = -EBUSY; serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_CONNECT}, &app); assert(!t->connected && ui.dialog.kind && strstr(du_get(&ui, SV_STATUS)->text, "in use")); ui.dialog.kind = 0;
    f.open_error = 0;
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_ABOUT}, &app); assert(ui.dialog.kind); ui.dialog.kind = 0;
    /* File commands and cancellation preserve active connection settings. */
    char connection[512]; snprintf(connection,sizeof(connection),"%s/window.cserial",scratch);
    serial_event(&ui,&(struct du_event){.type=DU_EV_DIALOG,.id=SV_D_SAVE,.text=connection},&app);
    assert(!strcmp(app.profile_path,connection));
    unsigned saved_port=t->port;
    serial_event(&ui,&(struct du_event){.type=DU_EV_DIALOG,.id=SV_D_OPEN,.text=connection,.index=1},&app);
    assert(t->port==saved_port);
    serial_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=SV_NEW},&app);
    assert(t->port==1 && !t->connected && !app.profile_path[0]);
    serial_event(&ui,&(struct du_event){.type=DU_EV_DIALOG,.id=SV_D_OPEN,.text=connection},&app);
    assert(t->connected && t->port==saved_port && !strcmp(app.profile_path,connection));
    app.profile_path[0]=0; f.open_error=-EBUSY;
    serial_event(&ui,&(struct du_event){.type=DU_EV_DIALOG,.id=SV_D_OPEN,.text=connection},&app);
    assert(!t->connected && !strcmp(app.profile_path,connection) && strstr(t->message,"in use"));
    f.open_error=0; ui.dialog.kind=0;
    serial_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=SV_CONNECT},&app);
    assert(t->connected);
    serial_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=SV_FLOW},&app);
    assert((t->outputs & SERIAL_RTS_CTS) && (app.view_items[6].flags & DU_ITEM_DISABLED));
    serial_event(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=SV_SAVE},&app);
    serial_disconnect(t); serial_close_files(t); remove(connection);
}
/* ---- fx-gap61 axr2 (AX-8): ZMODEM with Crash Recovery over files, File > Print / Page Setup and Capture to Printer ---- */
static struct fake ca, cb; static struct serial_term cs, cr;
static void make_source(const char *path, size_t n, time_t when)
{
    uint8_t *data = malloc(n); assert(data);
    unsigned x = 12345; for (size_t i = 0; i < n; i++) { x = x * 1103515245u + 12345u; data[i] = (uint8_t)(x >> 16); }
    write_file(path, data, n); free(data);
    struct utimbuf times = {when, when}; assert(!utime(path, &times));
}
static void sha_of(const char *path, uint8_t out[32])
{
    static uint8_t buffer[1 << 17]; size_t n = read_file(path, buffer, sizeof(buffer)); assert(n != (size_t)-1); sha256(buffer, n, out);
}
static void pair_up(const char *folder, const char *source, int receive_protocol, int send_protocol)
{
    memset(&ca, 0, sizeof(ca)); memset(&cb, 0, sizeof(cb)); ca.peer = &cb; cb.peer = &ca; ca.accept_limit = 61; cb.accept_limit = 37;
    struct serial_ops ao = ops_for(&ca), bo = ops_for(&cb); serial_init(&cs, &ao); serial_init(&cr, &bo);
    assert(!serial_connect(&cs) && !serial_connect(&cr));
    assert(!serial_receive_files(&cr, folder, receive_protocol));
    const char *paths[] = {source}; assert(!serial_send_files(&cs, paths, 1, send_protocol));
}
static int pair_run(unsigned stop_at)   /* 1: the line was dropped at stop_at received bytes */
{
    for (unsigned loop = 0; loop < 400000 && (cs.xm_active || cr.xm_active); loop++) {
        serial_pump(&cs, 20); serial_pump(&cr, 20);
        if (stop_at && cr.transfer && cr.transfer->position >= stop_at) return 1;
    }
    assert(!cs.xm_active && !cr.xm_active); return 0;
}
static void pair_drop(void) { serial_disconnect(&cs); serial_disconnect(&cr); serial_close_files(&cs); serial_close_files(&cr); }
static void crash_native(const char *root)
{
    char folder[512], source[512], dest[512], part[560], rec[560], text[600]; uint8_t want[32], got[32]; static uint8_t held[1 << 15], original[1 << 15];
    const size_t size = 20000; const time_t when = 1700000000;
    snprintf(source, sizeof(source), "%s/crash.bin", root); make_source(source, size, when); sha_of(source, want);
    assert(read_file(source, original, sizeof(original)) == size);
    /* 0. The wire cost of the whole file, the yardstick for the resumed transfers (the line carries every escaped byte). */
    snprintf(folder, sizeof(folder), "%s/crash-0", root); assert(!mkdir(folder, 0700));
    pair_up(folder, source, TRANSFER_ZMODEM_CR, TRANSFER_ZMODEM_CR); assert(!pair_run(0)); uint64_t full = cr.received; assert(full > size); pair_drop();
    /* 1. Interrupted at about 6000 bytes, then resumed: the partial file and its record stay, the second transfer sends only the rest. */
    snprintf(folder, sizeof(folder), "%s/crash-a", root); assert(!mkdir(folder, 0700));
    snprintf(dest, sizeof(dest), "%s/crash.bin", folder); snprintf(part, sizeof(part), "%s.zpart", dest); snprintf(rec, sizeof(rec), "%s.zrec", dest);
    pair_up(folder, source, TRANSFER_ZMODEM_CR, TRANSFER_ZMODEM_CR); assert(pair_run(6000)); pair_drop();
    size_t have = read_file(part, held, sizeof(held)); assert(have >= 6000 && have < size && !memcmp(held, original, have));
    { struct stat st; assert(!stat(rec, &st) && stat(dest, &st) == -1); }
    pair_up(folder, source, TRANSFER_ZMODEM_CR, TRANSFER_ZMODEM_CR); assert(!pair_run(0));
    sha_of(dest, got); assert(!memcmp(got, want, 32));
    { struct stat st; assert(stat(part, &st) == -1 && stat(rec, &st) == -1); }
    assert(cr.received < full * (size - have) / size * 125 / 100 + 800 && cr.received > full * (size - have) / size * 80 / 100);   /* only what was missing came over the line */   /* only what was missing came over the line */
    snprintf(text, sizeof(text), "%s", cr.message); assert(strstr(text, "complete"));
    pair_drop();
    /* 2. The same name and length with another modification date is another file: the transfer starts again from zero. */
    snprintf(folder, sizeof(folder), "%s/crash-b", root); assert(!mkdir(folder, 0700));
    snprintf(dest, sizeof(dest), "%s/crash.bin", folder); snprintf(part, sizeof(part), "%s.zpart", dest); snprintf(rec, sizeof(rec), "%s.zrec", dest);
    pair_up(folder, source, TRANSFER_ZMODEM_CR, TRANSFER_ZMODEM_CR); assert(pair_run(6000)); pair_drop();
    { struct utimbuf times = {when + 99, when + 99}; assert(!utime(source, &times)); }
    pair_up(folder, source, TRANSFER_ZMODEM_CR, TRANSFER_ZMODEM_CR); assert(!pair_run(0));
    sha_of(dest, got); assert(!memcmp(got, want, 32) && cr.received >= size);
    pair_drop();
    /* 3. A destination that exists and is no longer than the source is appended to (a growing file): the old data is not sent again. */
    snprintf(folder, sizeof(folder), "%s/crash-c", root); assert(!mkdir(folder, 0700));
    snprintf(dest, sizeof(dest), "%s/crash.bin", folder); write_file(dest, original, 7000);
    pair_up(folder, source, TRANSFER_ZMODEM_CR, TRANSFER_ZMODEM_CR); assert(!pair_run(0));
    sha_of(dest, got); assert(!memcmp(got, want, 32) && cr.received < full * (size - 7000) / size * 125 / 100 + 800);
    pair_drop();
    /* 4. A longer destination is never overwritten, and nothing is left behind. */
    snprintf(folder, sizeof(folder), "%s/crash-d", root); assert(!mkdir(folder, 0700));
    snprintf(dest, sizeof(dest), "%s/crash.bin", folder); snprintf(part, sizeof(part), "%s.zpart", dest);
    { static uint8_t junk[25000]; memset(junk, 0x5a, sizeof(junk)); write_file(dest, junk, sizeof(junk)); sha_of(dest, got); }
    pair_up(folder, source, TRANSFER_ZMODEM_CR, TRANSFER_ZMODEM_CR); pair_run(0);
    { uint8_t after[32]; sha_of(dest, after); assert(!memcmp(after, got, 32)); struct stat st; assert(stat(part, &st) == -1 && !stat(dest, &st) && st.st_size == 25000); }
    assert(strstr(cr.message, "failed")); pair_drop();
    /* 5. Plain ZMODEM keeps its rules: no partial file, the transfer completes from either side. */
    snprintf(folder, sizeof(folder), "%s/crash-e", root); assert(!mkdir(folder, 0700));
    snprintf(dest, sizeof(dest), "%s/crash.bin", folder); snprintf(part, sizeof(part), "%s.zpart", dest);
    pair_up(folder, source, TRANSFER_ZMODEM_CR, TRANSFER_ZMODEM); assert(!pair_run(0)); sha_of(dest, got); assert(!memcmp(got, want, 32));
 pair_drop();
    snprintf(folder, sizeof(folder), "%s/crash-f", root); assert(!mkdir(folder, 0700)); snprintf(dest, sizeof(dest), "%s/crash.bin", folder);
    pair_up(folder, source, TRANSFER_ZMODEM, TRANSFER_ZMODEM_CR); assert(!pair_run(0)); sha_of(dest, got); assert(!memcmp(got, want, 32));
    { struct stat st; snprintf(part, sizeof(part), "%s.zpart", dest); assert(stat(part, &st) == -1); } pair_drop();
    puts("serial crash recovery: PASS interrupted ZMODEM resumed from the partial file (SHA-256 identical), changed date restarts, growing file appended, longer file kept, plain ZMODEM unchanged");
}
static void open_menu(int menu, const char *folder, const char *name)
{
    du_menu_open(&ui, menu, 1); du_render(&ui); at_save(folder, name, &ui); at_tap(&ui, DU_KEY_ESC); assert(ui.menu < 0);
}
static int job_with(const char *spool, const char *needle, char *out, size_t cap)   /* the newest queued job whose data holds needle (-1: none); out has its text */
{
    static unsigned ids[CP_JOBS]; static char text[8192]; int n = cp_job_ids(spool, ids), best = -1;
    for (int i = 0; i < n; i++) {
        char path[640]; snprintf(path, sizeof(path), "%s/j%03u/data", spool, ids[i]); size_t k = read_file(path, (uint8_t *)text, sizeof(text) - 1);
        if (k != (size_t)-1) { text[k] = 0; if (strstr(text, needle) && (int)ids[i] > best) { best = (int)ids[i]; snprintf(out, cap, "%s", text); } }
    }
    return best;
}
static void click_dialog_button(int index)
{ struct du_widget *b = &ui.dialog.items[index]; at_click(&ui, b->box.x + b->box.w / 2, b->box.y + b->box.h / 2); }
static void wait_print(struct serial_app *a)
{
    for (unsigned i = 0; i < 5000 && !du_job_ready(&a->printing.job); i++) { struct timespec pause = {0, 1000000}; nanosleep(&pause, NULL); }
    assert(du_job_ready(&a->printing.job)); serial_tick(a, 20);
}
static void print_tests(const char *root, const char *folder)
{
    char spool[512]; snprintf(spool, sizeof(spool), "%s/spool", root); assert(!cp_init(spool));
    static struct fake f; memset(&f, 0, sizeof(f));
    du_init(&ui, pixels, SERIAL_W, SERIAL_H);
    memset(&app, 0, sizeof(app)); struct serial_ops o = ops_for(&f); serial_init(&app.term, &o); app.folder = root; app.term.print_root = spool;
    serial_attach(&app, &ui); du_render(&ui); struct serial_term *t = &app.term; static char big[4096];
    open_menu(0, folder, "serial-file-menu");
    assert(app.file_items[5].id == SV_PAGE_SETUP && app.file_items[6].id == SV_PRINT && !(app.file_items[6].flags & DU_ITEM_DISABLED));
    /* Nothing on the screen: nothing to print, and no dialog opens. */
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_PRINT}, &app); assert(!ui.dialog.kind && strstr(t->message, "nothing to print"));
    /* Page Setup is libprint's dialog; Cancel changes nothing. */
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_PAGE_SETUP}, &app); du_render(&ui);
    assert(ui.dialog.kind && du_dialog_id(&ui) == 31001); at_save(folder, "serial-page-setup", &ui);
    click_dialog_button(1); assert(!ui.dialog.kind);
    assert(!serial_connect(t)); push(&f, "alpha beta\r\ngamma\r\ndelta\r\n"); serial_tick(&app, 20); du_render(&ui);
    /* Print: with no selection the whole session, without the empty lines below it. */
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_PRINT}, &app); du_render(&ui);
    assert(ui.dialog.kind && du_dialog_id(&ui) == 31000); at_save(folder, "serial-print", &ui);
    click_dialog_button(0); wait_print(&app); du_render(&ui);
    assert(ui.dialog.kind && du_dialog_id(&ui) == 31002); at_save(folder, "serial-print-queued", &ui); click_dialog_button(0);
    assert(!ui.dialog.kind && job_with(spool, "gamma", big, sizeof(big)) > 0 && strstr(big, "alpha beta") && strstr(big, "delta"));
    { struct cp_job job; int id = job_with(spool, "gamma", big, sizeof(big)); assert(!cp_job_read(spool, (unsigned)id, &job) && strstr(job.title, "COM1")); }
    /* With a mouse selection: only the selected text. */
    {
        struct ciuki_input_event down = {.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 1}, up = {.type = CIUKI_INPUT_BUTTON, .code = 1, .value = 0};
        at_move(&ui, 4 + 6 * 7 + 2, 24 + 2); du_input(&ui, &down); at_move(&ui, 4 + 2 * 7 + 2, 24 + 16 + 2); du_input(&ui, &up);
        assert(app.sel.active);
        serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_PRINT}, &app); assert(du_dialog_id(&ui) == 31000);
        du_render(&ui); at_save(folder, "serial-print-selection", &ui);
        assert(app.printing.has_selection);   /* the Selection radio is offered; the job below proves it is chosen */
        click_dialog_button(0); wait_print(&app); click_dialog_button(0);
        int id = job_with(spool, "beta", big, sizeof(big)); assert(id > 0 && !strstr(big, "delta") && strstr(big, "gam"));
    }
    /* Capture to Printer: a page at each form feed, the rest when it stops. */
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_CAPTURE_PRINTER}, &app);
    assert(t->print_capture && (app.transfer_items[5].flags & DU_ITEM_CHECKED) && !ui.dialog.kind);
    push(&f, "first page\r\n\x0c" "second page\r\n"); serial_tick(&app, 20); du_render(&ui);
    assert(strstr(du_get(&ui, SV_STATUS)->text, "PRINT") && job_with(spool, "first page", big, sizeof(big)) > 0 && !strstr(big, "second"));
    assert(job_with(spool, "second page", big, sizeof(big)) < 0);
    at_save(folder, "serial-capture-printer", &ui);
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_CAPTURE_PRINTER}, &app);
    assert(!t->print_capture && !(app.transfer_items[5].flags & DU_ITEM_CHECKED) && job_with(spool, "second page", big, sizeof(big)) > 0);
    open_menu(3, folder, "serial-transfer-menu");
    /* Damaged printer settings: Capture to Printer says so and does not start. */
    { static char broken[560]; snprintf(broken, sizeof(broken), "%s/spool-broken", root); assert(!cp_init(broken));
      char file[600]; snprintf(file, sizeof(file), "%s/printers", broken); write_file(file, "damaged", 7); t->print_root = broken; }
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_CAPTURE_PRINTER}, &app);
    assert(!t->print_capture && ui.dialog.kind && strstr(t->message, "Open Printers")); du_render(&ui); at_save(folder, "serial-capture-no-printer", &ui);
    click_dialog_button(0); assert(!ui.dialog.kind);
    open_menu(5, folder, "serial-help-menu");   /* the Help menu: Help Topics and About */
    assert(app.help_items[0].id == SV_HELP && app.help_items[1].id == SV_ABOUT);
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_HELP}, &app);   /* Help Topics: CiukiOS Help, or a message saying it cannot open */
    assert(ui.dialog.kind && !strcmp(ui.dialog.title, "Serial Terminal")); click_dialog_button(0); assert(!ui.dialog.kind);
    /* ZMODEM with Crash Recovery asks for the destination folder and says what recovery does. */
    serial_event(&ui, &(struct du_event){.type = DU_EV_ACTIVATE, .id = SV_ZC_RECEIVE}, &app); du_render(&ui);
    assert(ui.dialog.kind && app.xm_kind == 10 + TRANSFER_ZMODEM_CR); at_save(folder, "serial-zc-receive", &ui);
    at_tap(&ui, DU_KEY_ESC); assert(!ui.dialog.kind);
    serial_disconnect(t); serial_close_files(t); serial_destroy(&app);
    puts("serial print: PASS File > Page Setup and Print through libprint (whole session, selection, nothing to print), Capture to Printer (form feed, stop, damaged settings)");
}
static void keyboard_bell_tests(const char *scratch)
{
    static struct fake f; memset(&f, 0, sizeof(f));
    du_init(&ui, pixels, SERIAL_W, SERIAL_H);
    memset(&app, 0, sizeof(app)); struct serial_ops o = ops_for(&f);
    serial_init(&app.term, &o); app.folder = scratch;
    serial_attach(&app, &ui); assert(!serial_connect(&app.term));
    sound_calls = 0; ui.sound = test_sound; ui.sound_ctx = &sound_calls;
    unsigned before = app.term.screen.bells;
    push(&f, "\a"); at_tap(&ui, 0x1e);
    assert(app.term.screen.bells == before + 1 && f.rx_at == f.rx_len && f.tx_len == 1);
    serial_tick(&app, 20);
    assert(sound_calls == 1 && sound_event == du_message_sound(DU_DLG_ICON_INFO));
    serial_tick(&app, 20); assert(sound_calls == 1);
    /* Every typing pump uses the same coalescing and silent-policy behavior. */
    push(&f, "\a\a"); at_tap(&ui, 0x1e); serial_tick(&app, 20);
    assert(sound_calls == 2);
    ui.sound = NULL; push(&f, "\a"); at_tap(&ui, 0x1e); serial_tick(&app, 20);
    assert(sound_calls == 2);
    ui.sound = test_sound; serial_tick(&app, 20); assert(sound_calls == 2);
    serial_disconnect(&app.term); serial_close_files(&app.term);
}
/* fx-bc-net7 (AX-8): calls go through TAPI's line devices against the
 * simulated V.250 modem of the telephony tests (thread-safe; the TAPI worker
 * owns the port until the call state settles). */
static struct fake_modem *fmodem; static unsigned fm_outputs, fm_closes;
static int fmo_open(void *c,unsigned n) { (void)c; assert(n==2); return 0; }
static void fmo_close(void *c) { (void)c; fm_closes++; }
static int fmo_configure(void *c,const struct serial_line *l) { (void)c; (void)l; return 0; }
static int fmo_read(void *c,uint8_t *b,size_t n) { (void)c; return (int)fm_read(fmodem,b,n,0); }
static int fmo_write(void *c,const uint8_t *b,size_t n) { (void)c; fm_write(fmodem,b,n); return (int)n; }
static int fmo_modem(void *c,unsigned o) { (void)c; fm_outputs=o; fm_dtr(fmodem,!!(o & SERIAL_DTR)); return 0; }
static int fmo_status(void *c,struct serial_status *s) { (void)c; memset(s,0,sizeof(*s)); s->modem=0x30|(fm_online(fmodem) ? 0x80u : 0u); return 0; }
/* The w32srv registry RPC over the same in-memory hives (serial_registry.c). */
static struct memreg *rpc_reg; static char rpc_paths[64][160]; static int rpc_roots[64]; static unsigned rpc_calls;
static uint32_t rpc_exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    const struct w32r_request *q=in; const char *path=(const char *)(q+1), *name=path+q->path_bytes;
    const uint8_t *data=(const uint8_t *)name+q->name_bytes; rpc_calls++;
    assert(n==sizeof(*q)+q->path_bytes+q->name_bytes+q->data_bytes && q->version==W32R_VERSION);
    struct w32r_reply *r=out; uint8_t *bytes=(uint8_t *)(r+1); memset(r,0,sizeof(*r)); r->version=W32R_VERSION;
    unsigned names=0; uint32_t size=0;
    if (q->op==W32R_OPEN || q->op==W32R_CREATE) {
        int root=q->key==W32R_HKCU ? TC_HKCU : TC_HKLM; assert(q->key==W32R_HKCU || q->key==W32R_HKLM);
        if (q->op==W32R_OPEN && !memreg_key_exists(rpc_reg,root,path)) r->error=2;
        else { unsigned h=1; while (rpc_paths[h][0]) h++; assert(h<64); snprintf(rpc_paths[h],160,"%s",path); rpc_roots[h]=root; r->key=h;
               if (q->op==W32R_CREATE) memreg_create_key(rpc_reg,root,path); }
    } else if (q->op==W32R_CLOSE) { assert(q->key<64 && rpc_paths[q->key][0]); rpc_paths[q->key][0]=0; }
    else {
        assert(q->key<64 && rpc_paths[q->key][0]); const char *key=rpc_paths[q->key]; int root=rpc_roots[q->key];
        uint8_t value[2048]; uint32_t type=0; size=sizeof(value); char text[256];
        if (q->op==W32R_QUERY) { if (memreg_get(rpc_reg,root,key,name,&type,value,&size)) r->error=2; }
        else if (q->op==W32R_ENUM_KEY) { if (memreg_enum_keys(rpc_reg,root,key,q->index,text,sizeof(text))) r->error=259;
                                         else { names=(unsigned)strlen(text)+1; memcpy(bytes,text,names); r->name_bytes=names-1; } size=0; }
        else if (q->op==W32R_ENUM_VALUE) { if (memreg_enum_values(rpc_reg,root,key,q->index,text,sizeof(text),&type,value,&size)) r->error=259;
                                           else { names=(unsigned)strlen(text)+1; memcpy(bytes,text,names); r->name_bytes=names-1; } }
        else if (q->op==W32R_SET) {   /* REG_SZ arrives as UTF-16LE: the hive keeps the core's bytes */
            char narrow[1024]; uint32_t k=0; const uint8_t *w=data;
            if (q->type==TC_REG_SZ) { for (uint32_t i=0;i+1<q->data_bytes && (w[i]|w[i+1]);i+=2) narrow[k++]=(char)w[i]; narrow[k++]=0; }
            assert(!memreg_set(rpc_reg,root,key,name,q->type,q->type==TC_REG_SZ ? (const void *)narrow : (const void *)data,q->type==TC_REG_SZ ? k : q->data_bytes)); size=0;
        } else abort();
        if (!r->error && size && (q->op==W32R_QUERY || q->op==W32R_ENUM_VALUE)) {
            r->type=type;
            if (type==TC_REG_SZ) { uint32_t k=0; for (uint32_t i=0;i<size && value[i];i++) { bytes[names+k++]=value[i]; bytes[names+k++]=0; }
                                   bytes[names+k++]=0; bytes[names+k++]=0; size=k; }
            else memcpy(bytes+names,value,size);
            r->data_bytes=size;
        } else if (r->error) { size=0; names=0; r->name_bytes=0; }
    }
    *used=(uint32_t)(sizeof(*r)+names+r->data_bytes); assert(*used<=cap);
    return 0;
}
static void wait_call(struct serial_term *t)
{ for (unsigned i=0;i<4000 && t->call==SERIAL_CALL_TAPI;i++) { serial_pump(t,5); struct timespec p={0,2000000}; nanosleep(&p,NULL); } assert(t->call!=SERIAL_CALL_TAPI); }
static void modem_tests(const char *root,const char *frames)
{
    static struct serial_app app; static struct du_ui u; static struct serial_tapi tapi, remote;
    memset(&app,0,sizeof(app)); fmodem=fm_new();
    struct serial_ops ops={fmo_open,fmo_close,fmo_configure,fmo_read,fmo_write,fmo_modem,fmo_status,NULL}; serial_init(&app.term,&ops);
    struct serial_term *t=&app.term;
    assert(!serial_phone_valid("12\rATH0") && !serial_phone_valid("12;ATZ") && !serial_phone_valid("W"));
    /* No modem installed: HyperTerminal needs a TAPI line device. */
    assert(serial_dial(t,"5551234")==-ENODEV && !t->call && strstr(t->message,"No modem is installed"));
    rpc_reg=memreg_new(); struct tc_registry reg; memreg_bind(rpc_reg,&reg);
    assert(serial_tapi_initialize(&tapi,&reg)==-ENODEV);
    struct tc_modem *m=calloc(1,sizeof(*m)); assert(m); strcpy(m->port,"COM2"); assert(!tc_modem_new_key(&reg,m->key));
    tc_modem_standard(m,56000); assert(!tc_modem_save(&reg,m)); free(m);
    assert(!serial_tapi_initialize(&tapi,&reg) && tapi.count==1 && !strcmp(serial_tapi_device_name(&tapi,0),"Standard 56000 bps Modem"));
    /* The same line device and translation through the w32srv registry RPC. */
    static struct serial_registry rpc; struct tc_registry wire; serial_registry_bind(&rpc,rpc_exchange,&wire);
    assert(!serial_tapi_initialize(&remote,&wire) && remote.count==1 && !strcmp(remote.modem[0].name,tapi.modem[0].name) &&
           remote.modem[0].responses==tapi.modem[0].responses && !strcmp(remote.modem[0].init[1],tapi.modem[0].init[1]) && rpc_calls>8);
    char dial_a[TC_ADDRESS],shown_a[TC_ADDRESS],dial_b[TC_ADDRESS],shown_b[TC_ADDRESS];
    assert(!serial_tapi_translate(&tapi,"+1 (425) 8828080",dial_a,sizeof(dial_a),shown_a,sizeof(shown_a)));
    assert(!serial_tapi_translate(&remote,"+1 (425) 8828080",dial_b,sizeof(dial_b),shown_b,sizeof(shown_b)) && !strcmp(dial_a,dial_b));
    assert(strstr(dial_a,"14258828080") || strstr(dial_a,"4258828080"));
    for (unsigned h=0;h<64;h++) assert(!rpc_paths[h][0]);   /* every opened key was closed */
    t->tapi=&tapi;
    assert(serial_dial(t,"12\rATH0")==-EINVAL && !t->connected);
    /* A modem that never answers: Initializing, then Disconnect cancels (lineDrop). */
    fm_mute(fmodem,1);
    { int e=serial_dial(t,"5551234"); if (e) fprintf(stderr,"dial %d: %s\n",e,t->message); assert(!e); }
    assert(t->call==SERIAL_CALL_TAPI && !t->connected && t->port==2);
    assert(serial_dial(t,"123")==-EBUSY && !serial_send(t,(const uint8_t *)"injected",8));
    assert(serial_xmodem_receive(t,"unused.bin",1)<0 && serial_transfer_start(t,"unused.bin",1,0)<0 && serial_send_text_file(t,"unused.bin")<0);
    for (unsigned i=0;i<2000 && serial_tapi_stage(&tapi)<TC_STAGE_INIT;i++) { struct timespec p={0,1000000}; nanosleep(&p,NULL); }
    uint32_t *px=calloc(SERIAL_W*SERIAL_H,4); assert(px);
    du_init(&u,px,SERIAL_W,SERIAL_H); serial_attach(&app,&u);
    serial_tick(&app,20); du_render(&u); at_save(frames,"serial-modem-dialling",&u);
    assert(strstr(du_get(&u,SV_STATUS)->text,"Initializing") && strstr(du_get(&u,SV_STATUS)->text,"Dialling"));
    assert(!(app.call_items[1].flags & DU_ITEM_DISABLED) && (app.call_items[0].flags & DU_ITEM_DISABLED));
    unsigned closes=fm_closes; serial_disconnect(t);
    assert(!t->call && !t->connected && fm_closes==closes+1 && !(fm_outputs & SERIAL_DTR) && strstr(t->message,"cancelled"));
    fm_mute(fmodem,0);
    /* Connected: the modem's INF Init and Settings, the dial string, then the port is the terminal's. */
    fm_outcome(fmodem,FM_OUTCOME_CONNECT,"CONNECT 28800/ARQ/V34/LAPM/V42BIS");
    assert(!serial_dial(t,"5551234")); wait_call(t);
    assert(t->connected && t->call==SERIAL_CALL_ONLINE && strstr(t->message,"CONNECT 28800") && fm_online(fmodem));
    assert(fm_saw(fmodem,"AT &F E0 V1 &D2 &C1 S0=0") && strstr(fm_last_dial(fmodem),"5551234") && t->line.baud==57600);
    assert(serial_send(t,(const uint8_t *)"data",4)==4); serial_pump(t,20); assert(t->carrier_seen);
    fm_remote_hangup(fmodem); serial_pump(t,20);
    assert(!t->connected && !t->call && !(fm_outputs & SERIAL_DTR) && strstr(t->message,"NO CARRIER"));
    /* Failures leave the port closed and report the call state. */
    fm_outcome(fmodem,FM_OUTCOME_BUSY,NULL); assert(!serial_dial(t,"5551234")); wait_call(t);
    assert(!t->connected && strstr(t->message,"busy") && !(fm_outputs & SERIAL_DTR));
    fm_outcome(fmodem,FM_OUTCOME_NODIALTONE,NULL); assert(!serial_dial(t,"5551234")); wait_call(t);
    assert(!t->connected && strstr(t->message,"dial tone"));
    /* Answer: lineAnswer after the modem reports RING. */
    fm_outcome(fmodem,FM_OUTCOME_CONNECT,"CONNECT 33600");
    assert(!serial_answer(t) && t->call==SERIAL_CALL_TAPI && t->answering);
    for (unsigned i=0;i<2000 && !fm_saw(fmodem,"ATS0=0");i++) { struct timespec p={0,1000000}; nanosleep(&p,NULL); }
    fm_ring(fmodem); wait_call(t);
    assert(t->connected && t->call==SERIAL_CALL_ONLINE && fm_saw(fmodem,"ATA") && strstr(t->message,"CONNECT 33600"));
    unsigned drops=fm_dtr_drops(fmodem); serial_disconnect(t); assert(!(fm_outputs & SERIAL_DTR) && fm_dtr_drops(fmodem)==drops+1);
    char path[512]; snprintf(path,sizeof(path),"%s/modem.cserial",root);
    fm_mute(fmodem,1);
    assert(!serial_dial(t,"+39 (02) 123,4")); serial_disconnect(t); assert(!serial_profile_save(t,path));
    uint8_t profile[256]; size_t profile_n=read_file(path,profile,sizeof(profile)-1); assert(profile_n<sizeof(profile)-1); profile[profile_n]=0;
    assert(!memcmp(profile,"CiukiOS Serial 2\n",17));
    char *number=strstr((char *)profile,"phone="); assert(number); number[6]=';';
    write_file(path,profile,profile_n); assert(serial_profile_load(t,path)==-EINVAL && !strcmp(t->phone,"+39 (02) 123,4"));
    /* fx-gap61 axr3: a HyperTerminal .ht is refused whatever it holds, with the reason for the status bar, and changes nothing. */
    { char ht[600]; snprintf(ht,sizeof(ht),"%s.HT",path); write_file(ht,"HyperTerminal 1.0 -- HyperTerminal data file\r\n",47);
      t->message[0]=0; assert(serial_profile_load(t,ht)==-ENOEXEC && strstr(t->message,".ht session cannot be read") && !strcmp(t->phone,"+39 (02) 123,4")); remove(ht); }
    number[6]='+'; write_file(path,profile,profile_n);
    t->phone[0]=0; assert(!serial_profile_load(t,path) && !strcmp(t->phone,"+39 (02) 123,4"));
    assert(!serial_profile_open(t,path) && t->call==SERIAL_CALL_TAPI); serial_disconnect(t); fm_mute(fmodem,0);
    serial_event(&u,&(struct du_event){.type=DU_EV_ACTIVATE,.id=SV_DIAL},&app); assert(u.dialog.id==SV_D_PHONE);
    du_render(&u); at_save(frames,"serial-modem-phone",&u); du_dialog_close(&u);
    serial_close_files(t); free(px); fm_free(fmodem); memreg_free(rpc_reg);
    puts("serial modem: PASS TAPI line devices (lineOpen/lineMakeCall/lineAnswer/lineDrop), registry RPC, injection rejection, DTR/carrier, busy/no dial tone, answer, profile and toolkit");
}

static void native_batch(const char *root)
{
    static struct fake a,b;static struct serial_term sender,receiver;
    char first[512],second[512],folder[512],dest[512];uint8_t bytes[512];
    snprintf(first,sizeof(first),"%s/batch-first.bin",root);snprintf(second,sizeof(second),"%s/batch-second.bin",root);
    write_file(first,"",0);for (unsigned i=0;i<sizeof(bytes);i++)bytes[i]=(uint8_t)i;write_file(second,bytes,sizeof(bytes));
    const char *paths[]={first,second};
    for (int protocol=1;protocol<=3;protocol++) {
        snprintf(folder,sizeof(folder),"%s/batch-received-%d",root,protocol);assert(!mkdir(folder,0700));
        memset(&a,0,sizeof(a));memset(&b,0,sizeof(b));a.peer=&b;b.peer=&a;a.accept_limit=7;b.accept_limit=3;
        struct serial_ops ao=ops_for(&a),bo=ops_for(&b);serial_init(&sender,&ao);serial_init(&receiver,&bo);
        assert(!serial_connect(&sender) && !serial_connect(&receiver));
        if (protocol!=TRANSFER_ZMODEM)assert(!serial_receive_files(&receiver,folder,protocol));
        else { strcpy(receiver.receive_folder,folder);receiver.auto_zmodem=1; }
        assert(!serial_send_files(&sender,paths,2,protocol));
        for (unsigned loop=0;loop<200000 && (sender.xm_active || receiver.xm_active || !b.rx_len);loop++) { serial_pump(&sender,20);serial_pump(&receiver,20); }
        assert(!sender.xm_active && !receiver.xm_active);
        snprintf(dest,sizeof(dest),"%s/batch-received-%d/batch-first.bin",root,protocol);assert(read_file(dest,bytes,sizeof(bytes))==0);
        snprintf(dest,sizeof(dest),"%s/batch-received-%d/batch-second.bin",root,protocol);assert(read_file(dest,bytes,sizeof(bytes))==sizeof(bytes));
        for (unsigned i=0;i<sizeof(bytes);i++)assert(bytes[i]==(uint8_t)i);
        /* Duplicate remote names never overwrite previously received data. */
        assert(!serial_receive_files(&receiver,folder,protocol));assert(!serial_send_files(&sender,paths,1,protocol));
        for (unsigned loop=0;loop<200000 && (sender.xm_active || receiver.xm_active);loop++) { serial_pump(&sender,20);serial_pump(&receiver,20); }
        assert(!sender.xm_active && !receiver.xm_active);
        snprintf(dest,sizeof(dest),"%s/batch-received-%d/batch-second.bin",root,protocol);assert(read_file(dest,bytes,sizeof(bytes))==sizeof(bytes));
        serial_disconnect(&sender);serial_disconnect(&receiver);serial_close_files(&sender);serial_close_files(&receiver);
    }
    char profile[512];snprintf(profile,sizeof(profile),"%s/batch.cserial",root);
    receiver.auto_zmodem=1;strcpy(receiver.receive_folder,folder);assert(!serial_profile_save(&receiver,profile));
    serial_profile_new(&receiver);assert(!serial_profile_load(&receiver,profile));
    assert(receiver.auto_zmodem && !strcmp(receiver.receive_folder,folder));serial_close_files(&receiver);
    puts("serial batch: PASS native files, empty files, duplicate-name refusal, automatic ZMODEM, v3 persistence");
}
int main(int argc, char **argv)
{
    assert(argc >= 2);
    screen_tests(); format_tests(); xmodem_tests(); model_tests(argv[1]); profile_tests(argv[1]); cable_tests(argv[1]); status_cancel_tests(argv[1]); window_tests(argv[1], argc > 2 ? argv[2] : NULL);
    keyboard_bell_tests(argv[1]);
    modem_tests(argv[1],argc > 2 ? argv[2] : NULL);
    native_batch(argv[1]);
    crash_native(argv[1]);
    print_tests(argv[1],argc > 2 ? argv[2] : NULL);
    puts("serial: PASS");
    return 0;
}
