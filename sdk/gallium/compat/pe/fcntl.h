/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: <fcntl.h>: msvcrt's open flags (Wine's
 * <fcntl.h>) and the POSIX names of posix.h. */
#include_next <fcntl.h>
#include "posix.h"
#ifndef O_CLOEXEC
#define O_CLOEXEC 0x80000 /* accepted, ignored: no exec in a Win32 process */
#endif
