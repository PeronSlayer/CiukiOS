/* fx-areafix2: the installed-RAM figure every CiukiOS page shows (About, System Properties, the Device
 * Manager report), computed as Windows 95/98 System Properties computes it: the memory the system manages
 * as system memory (here call 70's usable pages, 4 KB each) rounded UP to the next multiple of 4 MB, so a
 * 512 MB machine whose firmware keeps a few hundred KB reads 512 MB, not 510 or 511 MB (Raymond Chen, "Why
 * does the System Properties page round the amount of memory?", The Old New Thing, 2003-10-06,
 * https://devblogs.microsoft.com/oldnewthing/20031006-00/?p=42283). Free/available memory is a live count,
 * never rounded up: it uses the pages' own nearest-MB value. Task Manager's KB counters stay exact.
 * Header-only; host tests include it directly. SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESK_MEMORY_FIGURE_H
#define CIUKI_DESK_MEMORY_FIGURE_H
#include <stdint.h>

#define DESK_RAM_FIGURE_STEP_KB 4096u   /* 4 MB */

static inline uint64_t desk_ram_figure_kb(uint64_t usable_kb)
{
    if (!usable_kb) return 0;
    if (usable_kb > UINT64_MAX - (DESK_RAM_FIGURE_STEP_KB - 1)) return usable_kb;
    return (usable_kb + DESK_RAM_FIGURE_STEP_KB - 1) / DESK_RAM_FIGURE_STEP_KB * DESK_RAM_FIGURE_STEP_KB;
}
#endif
