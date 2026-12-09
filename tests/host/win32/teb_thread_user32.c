/* fx-safedisc round 8 (L4): USER's production u32_self (user32/internal.h,
 * target mode) for teb_thread_test.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../sdk/win32/user32/internal.h"
uint32_t teb_user32_self(void);
uint32_t teb_user32_self(void) { return u32_self(); }
