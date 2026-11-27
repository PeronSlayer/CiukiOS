/* -*- Mode: c; indent-tabs-mode: nil -*-

    libparted - a library for manipulating disk partitions
    Copyright (C) 2007, 2009-2014, 2019-2023 Free Software Foundation, Inc.

    This program is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>. */

/* CiukiOS port note C7: fat.c includes this header only for
 * generate_random_uint32 (fat_create's new serial number). Upstream draws it
 * from libuuid; the port never creates a file system (CiukiOS formats with
 * its own formatter), so the helper is a non-zero xorshift value without the
 * libuuid dependency. is_linux_swap is not used by the vendored subset. */
#include <stdint.h>

static inline uint32_t
generate_random_uint32 (void)
{
       static uint32_t x = 0x9e3779b9u;
       x ^= x << 13; x ^= x >> 17; x ^= x << 5;
       return x > 0 ? x : 0xffffffff;
}
