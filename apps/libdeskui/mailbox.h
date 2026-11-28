/* SPDX-License-Identifier: MIT
 * Private UI mailbox policy. A short critical section can still be preempted;
 * the UI never waits for its owner. Retry debt survives completion consumption. */
#ifndef CIUKI_UI_MAILBOX_H
#define CIUKI_UI_MAILBOX_H
#include <pthread.h>
#include <errno.h>
static inline int du_mailbox_trylock(pthread_mutex_t *lock,unsigned *retry)
{
    int error=pthread_mutex_trylock(lock);
    if (error) __atomic_store_n(retry,1,__ATOMIC_RELEASE);
    return error;
}
static inline unsigned du_mailbox_take_retry(unsigned *retry)
{ return __atomic_exchange_n(retry,0,__ATOMIC_ACQ_REL); }
/* Internal icon-cache retry debt; these are not SDK interfaces. */
unsigned du_icons_take_retry(void);
unsigned du_file_icons_take_retry(void);
/* fx-b2acc: 1 when the cache's lock can be had now. A probe: it records no
 * debt and waits for nobody. A lookup refused while its owner sits preempted
 * inside the lock is refused again until that owner has run, so the UI
 * repaints for an owed icon only once this answers 1. */
int du_icons_lock_free(void);
int du_file_icons_lock_free(void);
#endif
