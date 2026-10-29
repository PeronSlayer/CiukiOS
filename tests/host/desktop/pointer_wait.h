/* SPDX-License-Identifier: MIT
 * Wait for production cursor decoding, without advancing the model clock. */
#ifndef TEST_POINTER_WAIT_H
#define TEST_POINTER_WAIT_H
#include <time.h>
static void pointer_wait(struct desktop *desktop)
{
    for (unsigned turn=0;turn<10000;turn++) {
        desk_pointer_tick(desktop);
        if (!desk_pointer_pending(desktop)) return;
        struct timespec pause={0,1000000};
        nanosleep(&pause,NULL);
    }
    assert(!"pointer worker timeout");
}
#endif
