/* Browser-owned asynchronous Dial-Up Networking connection. SPDX-License-Identifier: MIT */
#ifndef CIUKI_AUTODIAL_H
#define CIUKI_AUTODIAL_H
#include "apps/control/dialup.h"
struct ciuki_autodial;
struct ciuki_autodial *ciuki_autodial_start(const char *,const char *,const char *,cp_dun_call);
/* 0 dialing, 1 connected, negative errno on cancellation/failure. */
int ciuki_autodial_poll(struct ciuki_autodial *);
void ciuki_autodial_cancel(struct ciuki_autodial *);
void ciuki_autodial_release(struct ciuki_autodial *);
#endif
