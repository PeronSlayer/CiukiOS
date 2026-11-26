/* SPDX-License-Identifier: MIT
 * fx-gpuplat, CiukiOS i686 profile: the SDK sysroot (newlib) has
 * <machine/endian.h> but no <endian.h>. Mesa 21.3.9 src/util/u_endian.h
 * includes <endian.h> under HAVE_ENDIAN_H and reads BYTE_ORDER /
 * LITTLE_ENDIAN, which newlib's header defines (_DEFAULT_SOURCE). */
#ifndef CIUKI_GALLIUM_ENDIAN_H
#define CIUKI_GALLIUM_ENDIAN_H
#include <machine/endian.h>
#endif
