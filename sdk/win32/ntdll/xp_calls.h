/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The PE symbols are the veneers in xp_calls.S. Native host models call
 * the same bodies directly. */
#ifdef _WIN32
#define NT_SERVICE(name) xp_##name
#else
#define NT_SERVICE(name) name
#endif
