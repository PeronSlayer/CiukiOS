/* Authored fake-clock regression: animation cannot postpone timed input.
 * SPDX-License-Identifier: MIT */
#include "h1_default_schedule.h"
#include <assert.h>
int main(void) {
    uint32_t start = UINT32_MAX - 1000, activity = start, sent = 0;
    for (uint32_t elapsed = 0; elapsed <= 45000; elapsed += 10) {
        uint32_t now = start + elapsed;
        activity = now; /* a healthy DESK_V3_PRESENT on every iteration */
        assert(!h1_default_due(now, start, activity, 8000, 0, 0, 1));
        int due = h1_default_due(now, start, activity, 8000, 8000, sent, 1);
        assert(due == (elapsed == 8000));
        sent += due;
    }
    assert(sent == 1);
    assert(!h1_default_due(8999, 0, 1000, 8000, 0, 0, 1));
    assert(h1_default_due(9000, 0, 1000, 8000, 0, 0, 1));
    assert(!h1_default_due(9000, 0, 1000, 8000, 0, 1, 1));
    return 0;
}
