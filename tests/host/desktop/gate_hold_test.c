/* fx-taskend: the gate scenarios' input hold clock (apps/desktop/gate.h).
 * The desktop holds the scripted input while a program it launched has not
 * sent its first frame and replays it with the recorded spacing shifted by the
 * whole wait. tasks-qemu-t23 under the late-start replay model: Task Manager's
 * Enter launched the demo, the next two pointer moves were already replayed
 * when the launch began its hold, and the click on Task Manager's taskbar
 * button followed 1.2 s later in the script. The old clock restarted at the
 * first held event, so the click and Alt+E came at the demo's first frame,
 * before Task Manager's 0.5 s window-list refresh had listed (and selected)
 * the demo, and End Task was disabled.
 * SPDX-License-Identifier: MIT */
#include "gate.h"
#include <stdio.h>
#include <stdlib.h>

#define MS 1000000ull
static int failures;
#define CHECK(cond, what) do { if (!(cond)) { printf("FAIL %s (line %d)\n", what, __LINE__); failures++; } } while (0)

/* The first time at or after `from` (1 ms steps) when the event is due. */
static uint64_t due_at(const struct gate_hold_clock *c, uint64_t event_ns, uint64_t from)
{
    for (uint64_t t = from; t < from + 600000 * MS; t += MS)
        if (gate_input_due(c, event_ns, t)) return t;
    return UINT64_MAX;
}

int main(void)
{
    struct gate_hold_clock c = {0};
    /* No hold yet: input is delivered as it arrives, also an event stamped
     * after the loop's own clock reading (read later in the same turn). */
    CHECK(gate_input_due(&c, 1000 * MS, 1000 * MS), "unshifted event due at once");
    CHECK(gate_input_due(&c, 1001 * MS, 1000 * MS), "unshifted later stamp keeps arrival order");

    /* tasks-qemu-t23, late-start: Enter at 3152 ms, moves at 3272/3392 ms
     * (replayed), the launch holds from 3500 ms to 11600 ms (first frame),
     * the click was recorded at 4592 ms and Alt+E at 4652 ms. */
    gate_hold_update(&c, 1, 3500 * MS);
    CHECK(!gate_input_due(&c, 4592 * MS, 5000 * MS), "held input is not due");
    gate_hold_update(&c, 1, 9000 * MS);                     /* still waiting */
    CHECK(c.begin == 3500 * MS, "a continuing hold keeps its start");
    gate_hold_update(&c, 0, 11600 * MS);
    CHECK(c.shift == 8100 * MS, "the shift is the held time");
    /* The 1.092 s still owed to the click when the hold began elapses after it. */
    CHECK(due_at(&c, 4592 * MS, 11600 * MS) == 12692 * MS, "click keeps the rest of its recorded pause");
    CHECK(due_at(&c, 4652 * MS, 11600 * MS) - due_at(&c, 4592 * MS, 11600 * MS) == 60 * MS,
          "recorded spacing between click and Alt+E");

    /* A second hold adds its wait; input read during it keeps its spacing
     * from the hold's start. */
    gate_hold_update(&c, 1, 13000 * MS);
    gate_hold_update(&c, 0, 15000 * MS);
    CHECK(c.shift == 10100 * MS, "holds accumulate");
    CHECK(!gate_input_due(&c, 5000 * MS, 15099 * MS) && gate_input_due(&c, 5000 * MS, 15100 * MS),
          "event due exactly at its shifted time");

    /* A hold without input pending changes nothing for input that comes later
     * than its shifted time. */
    CHECK(gate_input_due(&c, 20000 * MS, 30100 * MS), "late input after a hold");
    if (failures) return 1;
    printf("PASS fx-taskend gate hold clock: shift=%llu ms\n", (unsigned long long)(c.shift / MS));
    return 0;
}
