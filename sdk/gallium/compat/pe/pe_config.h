/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: forced (-include) into every unit of the PE profile
 * (sdk/gallium/profiles.py). As the classic PE recipe does
 * (sdk/mesa/compat-pe/pe_config.h), the units use Wine's CRT declarations
 * (third_party/wine/mesa-headers) of the existing msvcrt.dll without
 * selecting Mesa's Windows paths (_WIN32 is undefined: Mesa's Windows code
 * uses Vista+ condition variables and the full Windows headers); Mesa sees
 * a POSIX system (DETECT_OS_UNIX, profiles.PROFILE_DEFINES) whose POSIX
 * calls the module supplies itself over kernel32 (compat/pe/posix.h,
 * sdk/gallium/platform/pe_*.c). */
#ifndef CIUKI_GALLIUM_PE_CONFIG_H
#define CIUKI_GALLIUM_PE_CONFIG_H
#define _MSVCR_VER 120
#include <corecrt.h>
#undef _WIN32
#undef WIN32
#undef __WIN32__
#include "posix.h"
#endif
