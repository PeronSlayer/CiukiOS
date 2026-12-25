/* fx-area-selftest: AREATEST / AREATEST_RESULT wire checks of
 * apps/desktop/protocol.c (desk_parse). SPDX-License-Identifier: MIT */
#include "protocol.h"
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static void request(struct ciuki_message *m, uint32_t serial, uint32_t op, unsigned length)
{
    desk_message(m, DESK_AREATEST, length); m->data[0] = DESK_SHELL_VERSION;
    desk_put32(m->data + 4, serial); desk_put32(m->data + 8, op);
    desk_put32(m->data + 12, 7); desk_put32(m->data + 16, 8); desk_put32(m->data + 20, 9);
}
static void result(struct ciuki_message *m, uint32_t serial, uint32_t op, int32_t value, const char *payload)
{
    size_t n = payload ? strlen(payload) : 0;
    desk_message(m, DESK_AREATEST_RESULT, (unsigned)(20 + n)); m->data[0] = DESK_SHELL_VERSION;
    desk_put32(m->data + 4, serial); desk_put32(m->data + 8, op); desk_put32(m->data + 12, (uint32_t)value);
    desk_put32(m->data + 16, (uint32_t)n); if (n) memcpy(m->data + 20, payload, n);
}
int main(void)
{
    struct ciuki_message m; struct desk_packet p;
    CHECK(DESK_AREATEST == 120 && DESK_AREATEST_RESULT == 121 && DESK_AREATEST > DESK_SCROLL && (int)DESK_AREATEST > (int)DESK_V3_ABOUT_CLOSED);
    request(&m, 5, DESK_AT_MENU, 24);
    CHECK(desk_parse(&m, 1, NULL, &p) && p.opcode == DESK_AREATEST && p.serial == 5 && p.request == DESK_AT_MENU &&
          p.values[0] == 7 && p.values[1] == 8 && p.values[2] == 9);
    CHECK(!desk_parse(&m, 0, NULL, &p));                      /* never from the desktop */
    request(&m, 0, DESK_AT_MENU, 24); CHECK(!desk_parse(&m, 1, NULL, &p));          /* serial 0 */
    /* fx-areashots: MENU_SHOW is the next operation; its three words (depth|kind<<8, two index pairs) arrive as values */
    CHECK(DESK_AT_MENU_SHOW == 8 && DESK_AT_INPUT == 7);
    CHECK(DESK_AT_END_TASK_DIALOG == 9);   /* fx-q3stab round 2 */
    /* fx-t23verify: DESKTOP follows; its answer carries NUL-separated strings, so the count is explicit */
    CHECK(DESK_AT_DESKTOP == 10 && DESK_AT_SCOPE == 15 && DESK_AT_TERMINATE == 16 && DESK_AT_LAST == DESK_AT_TERMINATE);
    request(&m, 10, DESK_AT_TERMINATE, 24);
    CHECK(desk_parse(&m, 1, NULL, &p) && p.request == DESK_AT_TERMINATE && p.values[0] == 7);
    request(&m, 10, DESK_AT_DESKTOP, 24);
    CHECK(desk_parse(&m, 1, NULL, &p) && p.request == DESK_AT_DESKTOP);
    {   /* flags, then the folder, the edited name and the editor's text, NUL-terminated (areatest_desk.c, desk.inc) */
        static const char body[] = "\1\0\0\0/CiukiOS/Users/u/Desktop\0New Text Document.txt\0qnewfilecheck.txt";
        size_t n = sizeof(body);
        desk_message(&m, DESK_AREATEST_RESULT, (unsigned)(20 + n)); m.data[0] = DESK_SHELL_VERSION;
        desk_put32(m.data + 4, 10); desk_put32(m.data + 8, DESK_AT_DESKTOP); desk_put32(m.data + 12, 0);
        desk_put32(m.data + 16, (uint32_t)n); memcpy(m.data + 20, body, n);
        CHECK(desk_parse(&m, 0, NULL, &p) && p.count == n && !memcmp(p.argument, body, n));
    }
    request(&m, 9, DESK_AT_END_TASK_DIALOG, 24);
    CHECK(desk_parse(&m, 1, NULL, &p) && p.request == DESK_AT_END_TASK_DIALOG);
    result(&m, 9, DESK_AT_END_TASK_DIALOG, 0, "12345678901234567890123456789012345678901234");   /* the 44-byte dialog record */
    CHECK(desk_parse(&m, 0, NULL, &p) && p.result == 0 && p.count == DESK_AT_END_TASK_BYTES);
    result(&m, 9, DESK_AT_END_TASK_DIALOG, -ENOENT, NULL); CHECK(desk_parse(&m, 0, NULL, &p) && p.result == -ENOENT && !p.count);
    request(&m, 8, DESK_AT_MENU_SHOW, 24);
    CHECK(desk_parse(&m, 1, NULL, &p) && p.request == DESK_AT_MENU_SHOW && p.values[0] == 7 && p.values[1] == 8 && p.values[2] == 9);
    result(&m, 8, DESK_AT_MENU_SHOW, 3, NULL); CHECK(desk_parse(&m, 0, NULL, &p) && p.result == 3 && !p.count);
    result(&m, 8, DESK_AT_WINDOW, 0, "123456789012345678901234567890123456789012345678");   /* the 48-byte window record */
    CHECK(desk_parse(&m, 0, NULL, &p) && p.count == 48);
    request(&m, 5, DESK_AT_LAST + 1, 24); CHECK(!desk_parse(&m, 1, NULL, &p));      /* unknown op */
    request(&m, 5, DESK_AT_STATS, 20); CHECK(!desk_parse(&m, 1, NULL, &p));         /* short */
    request(&m, 5, DESK_AT_STATS, 24); m.data[0] = DESK_VERSION; CHECK(!desk_parse(&m, 1, NULL, &p));   /* v2 only */
    result(&m, 5, DESK_AT_MENU, 12, "Files\tsystem-file-manager\t2\t3\t0\t0badc0de\t12345678");
    CHECK(desk_parse(&m, 0, NULL, &p) && p.opcode == DESK_AREATEST_RESULT && p.result == 12 && p.count == strlen("Files\tsystem-file-manager\t2\t3\t0\t0badc0de\t12345678") &&
          !strcmp(p.argument, "Files\tsystem-file-manager\t2\t3\t0\t0badc0de\t12345678"));
    CHECK(!desk_parse(&m, 1, NULL, &p));                      /* never from a client */
    result(&m, 5, DESK_AT_STATS, -EPERM, NULL); CHECK(desk_parse(&m, 0, NULL, &p) && p.result == -EPERM && !p.count);
    result(&m, 5, DESK_AT_STATS, 0, "abc"); desk_put32(m.data + 16, 4); CHECK(!desk_parse(&m, 0, NULL, &p));   /* count mismatch */
    /* the wire as it really runs: libdeskui stamps DESK_RESIZE_MINOR in header
     * byte 2 of every request (client.c), and the desktop queue stamps the
     * client's minor on every reply; a parser that wanted 0 there made the
     * desktop drop the driver at its first query (upd12h on hardware) */
    request(&m, 6, DESK_AT_STATS, 24); m.data[2] = DESK_RESIZE_MINOR;
    CHECK(desk_parse(&m, 1, NULL, &p) && p.opcode == DESK_AREATEST && p.serial == 6 && p.request == DESK_AT_STATS);
    result(&m, 6, DESK_AT_STATS, 3, "ok"); m.data[2] = DESK_RESIZE_MINOR;
    CHECK(desk_parse(&m, 0, NULL, &p) && p.opcode == DESK_AREATEST_RESULT && p.result == 3 && !strcmp(p.argument, "ok"));
    request(&m, 6, DESK_AT_STATS, 24); m.data[2] = 9; CHECK(!desk_parse(&m, 1, NULL, &p));   /* unknown minor */
    char big[DESK_AT_PAYLOAD_MAX + 2]; memset(big, 'x', sizeof(big) - 1); big[sizeof(big) - 1] = 0;
    result(&m, 5, DESK_AT_FRAMES, 0, big); CHECK(!desk_parse(&m, 0, NULL, &p));     /* payload over the bound */
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    printf("PASS areatest protocol\n");
    return 0;
}
