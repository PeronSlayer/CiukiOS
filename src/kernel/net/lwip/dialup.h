/* Private native Dial-Up provider. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DIALUP_H
#define CIUKI_DIALUP_H
#include <ciuki/abi.h>
struct security_subject;
int net_dialup_init(void);
int net_dialup_control(unsigned,struct ciuki_dialup *,struct security_subject *);
int net_dialup_busy(void);
#endif
