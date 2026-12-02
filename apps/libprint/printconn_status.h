/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 20: the exit status of `printers --relay --network=\\server\printer` (the Point and Print program
 * the desktop starts for AddPrinterConnection, W32R_PRINT_CONNECT in sdk/win32/include/w32/server.h) and its translation back to
 * the Win32 result the desktop reports with DONE.
 *
 * A process exit status has eight bits, a Win32 result sixteen: the program exits with PCS_BASE + the index of its result in
 * pcs_table (a closed list of the results Point and Print produces, the codes of pp_win32_error in pointprint_client.c plus
 * ERROR_CANCELLED, ERROR_NOT_SUPPORTED and ERROR_INVALID_PRINTER_NAME). Statuses below PCS_BASE are the program's own ordinary
 * ones (1 failure, 2 bad arguments: 87) and never collide with it. A result outside the list encodes as ERROR_GEN_FAILURE (31).
 * A program that did not exit (a signal: End Task, a crash) was cancelled by the user or lost: ERROR_CANCELLED. Header-only; no libc. */
#ifndef CIUKI_PRINTCONN_STATUS_H
#define CIUKI_PRINTCONN_STATUS_H
#include <stdint.h>

#define PCS_BASE 100u
#define PCS_CANCELLED 1223u
#define PCS_NOT_SUPPORTED 50u
#define PCS_GEN_FAILURE 31u
static const uint16_t pcs_table[] = {
    0, 1223, 5, 2, 14, 31, 53, 87, 112, 120, 13, 234, 1117, 1237, 1460, 1722, 1801, 1802, 3001, 50, 1797, 1805, 170,
};
#define PCS_COUNT ((unsigned)(sizeof(pcs_table) / sizeof(pcs_table[0])))

/* The exit status of a result. */
static inline int pcs_encode(uint32_t win32)
{
    for (unsigned i = 0; i < PCS_COUNT; i++) if (pcs_table[i] == win32) return (int)(PCS_BASE + i);
    for (unsigned i = 0; i < PCS_COUNT; i++) if (pcs_table[i] == PCS_GEN_FAILURE) return (int)(PCS_BASE + i);
    return 1;
}
/* The Win32 result of a wait status (the <sys/wait.h> encoding: low 7 bits the signal, bits 8..15 the exit code; 0x7f/0xff stop
 * encodings do not occur for a reaped child). */
static inline uint32_t pcs_decode(int status)
{
    if (status & 0x7f) return PCS_CANCELLED;                    /* ended by a signal */
    unsigned code = (unsigned)(status >> 8) & 0xffu;
    if (code >= PCS_BASE && code < PCS_BASE + PCS_COUNT) return pcs_table[code - PCS_BASE];
    if (code == 2) return 87;                                  /* the program refused its arguments */
    return code ? PCS_GEN_FAILURE : 0u;
}
#endif
