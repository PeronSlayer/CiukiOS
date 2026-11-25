/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: <endian.h> for src/util/u_endian.h
 * (HAVE_ENDIAN_H): i686 is little endian. */
#ifndef CIUKI_GALLIUM_PE_ENDIAN_H
#define CIUKI_GALLIUM_PE_ENDIAN_H
#define __LITTLE_ENDIAN 1234
#define __BIG_ENDIAN 4321
#define __BYTE_ORDER __LITTLE_ENDIAN
#define LITTLE_ENDIAN __LITTLE_ENDIAN
#define BIG_ENDIAN __BIG_ENDIAN
#define BYTE_ORDER __BYTE_ORDER
#endif
