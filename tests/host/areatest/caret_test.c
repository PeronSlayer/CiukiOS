/* fx-areafix1: apps/desktop/caret_damage.h, the settle detector's caret rule.
 * Run by tests/host/test_area_selftest.py with ASan/UBSan.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/caret_damage.h"
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
#define MS 1000000ull

int main(void)
{
    struct desk_caret_track t;
    memset(&t, 0, sizeof(t));
    /* libdeskui's 1 x (glyph + 6) bar blinking every 530 ms (the trial's CiukNote, WordPad, CiukIDE). */
    CHECK(!desk_caret_damage(&t, 40, 30, 1, 15, 1000 * MS));          /* the first toggle is a repaint */
    unsigned blinks = 0;
    for (unsigned k = 1; k <= 37; k++) blinks += (unsigned)desk_caret_damage(&t, 40, 30, 1, 15, (1000 + 530ull * k) * MS);
    CHECK(blinks == 37);
    /* The terminal's cell-wide underline (8 x 2) blinks too. */
    CHECK(!desk_caret_damage(&t, 16, 77, 8, 2, 30000 * MS));
    CHECK(desk_caret_damage(&t, 16, 77, 8, 2, 30530 * MS));
    /* Typing moves the caret: a new position is a repaint, then it blinks again. */
    CHECK(!desk_caret_damage(&t, 17, 77, 8, 2, 30600 * MS));
    CHECK(desk_caret_damage(&t, 17, 77, 8, 2, 31130 * MS));
    /* A large damage is a repaint and does not stop the blink being recognised. */
    CHECK(!desk_caret_damage(&t, 0, 0, 640, 480, 31200 * MS));
    CHECK(desk_caret_damage(&t, 17, 77, 8, 2, 31660 * MS));
    /* A small animation faster than any blink (a 16 x 16 spinner at 10 Hz) is a repaint loop. */
    unsigned spinner = 0;
    for (unsigned k = 0; k < 20; k++) spinner += (unsigned)desk_caret_damage(&t, 300, 4, 16, 16, (40000 + 100ull * k) * MS);
    CHECK(spinner == 0);
    /* Over the size bound, or empty: never a caret. */
    CHECK(!desk_caret_damage(&t, 0, 0, 33, 10, 50000 * MS) && !desk_caret_damage(&t, 0, 0, 33, 10, 51000 * MS));
    CHECK(!desk_caret_damage(&t, 0, 0, 10, 65, 52000 * MS) && !desk_caret_damage(&t, 0, 0, 10, 65, 53000 * MS));
    CHECK(!desk_caret_damage(&t, 0, 0, 0, 10, 54000 * MS));
    /* A clock that went backwards is not a blink. */
    CHECK(!desk_caret_damage(&t, 5, 5, 1, 10, 60000 * MS) && !desk_caret_damage(&t, 5, 5, 1, 10, 59000 * MS));
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    printf("PASS areatest caret\n");
    return 0;
}
