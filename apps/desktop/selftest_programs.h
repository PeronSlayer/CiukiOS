/* fx-area-accessories: the accessory and system programs the area self-test (fx-area-selftest) opens, one row each.
 * The runtime driver launches `program` through the normal Start-menu path for its `kind`, waits at most
 * `open_ms` for the window, then `load_ms` for its data to appear, and closes it; the report line carries the
 * inventory `row` (docs/design/os-feature-inventory.md). The table is data only: tests/host/desktop/test_area_accessories.py
 * pins its coverage against the directive list, the shell catalogue and the build.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef DESK_SELFTEST_PROGRAMS_H
#define DESK_SELFTEST_PROGRAMS_H
enum desk_selftest_kind {
    DESK_ST_NATIVE,      /* /Programs/<program> started by startup_launch */
    DESK_ST_WIN32,       /* the Win32 program of the shell table's `target` */
    DESK_ST_DISK_TOOL    /* Files --disk-tool=<program>: opens the tool's own window */
};
struct desk_selftest_program { const char *row, *program; int kind; unsigned open_ms, load_ms; };
#define DESK_ST(row, program, kind, open_ms, load_ms) {row, program, kind, open_ms, load_ms}
static const struct desk_selftest_program desk_selftest_programs[] __attribute__((unused)) = {
    DESK_ST("AX-1", "ciuknote", DESK_ST_NATIVE, 3000, 500),
    DESK_ST("AX-2", "wordpad", DESK_ST_NATIVE, 3000, 1000),
    DESK_ST("AX-3", "paint", DESK_ST_NATIVE, 3000, 1000),
    DESK_ST("AX-4", "calc", DESK_ST_NATIVE, 3000, 300),
    DESK_ST("AX-5", "charmap", DESK_ST_NATIVE, 3000, 1000),
    DESK_ST("AX-6", "viewer", DESK_ST_NATIVE, 3000, 1000),
    DESK_ST("AX-7", "dialer", DESK_ST_WIN32, 5000, 1000),
    DESK_ST("AX-8", "serial", DESK_ST_NATIVE, 3000, 500),
    DESK_ST("AX-9", "mplayer", DESK_ST_NATIVE, 3000, 500),
    DESK_ST("AX-9", "mixer", DESK_ST_NATIVE, 3000, 1000),
    DESK_ST("AX-9", "recorder", DESK_ST_NATIVE, 3000, 500),
    DESK_ST("AX-9", "cdplayer", DESK_ST_WIN32, 5000, 2000),
    DESK_ST("AX-9", "music", DESK_ST_NATIVE, 3000, 1000),
    DESK_ST("AX-10", "clipbrd", DESK_ST_NATIVE, 3000, 500),
    DESK_ST("AX-12", "briefcase", DESK_ST_NATIVE, 3000, 1000),
    DESK_ST("BT-14", "welcome", DESK_ST_NATIVE, 3000, 500),
    DESK_ST("ER-5", "logview", DESK_ST_NATIVE, 3000, 1500),
    DESK_ST("HP-1", "help", DESK_ST_NATIVE, 3000, 2000),
    DESK_ST("NW-9", "mail", DESK_ST_NATIVE, 3000, 1000),
    DESK_ST("NW-10", "telnet", DESK_ST_NATIVE, 3000, 500),
    DESK_ST("NW-11", "dcc", DESK_ST_NATIVE, 3000, 500),
    DESK_ST("PR-1", "printers", DESK_ST_NATIVE, 3000, 1500),
    DESK_ST("ST-9", "scandisk", DESK_ST_NATIVE, 3000, 1000),
    DESK_ST("ST-10", "defrag", DESK_ST_DISK_TOOL, 4000, 1500),
    DESK_ST("ST-11", "cleanup", DESK_ST_DISK_TOOL, 4000, 1500),
    DESK_ST("ST-12", "convert", DESK_ST_DISK_TOOL, 4000, 1500),
    DESK_ST("ST-14", "backup", DESK_ST_DISK_TOOL, 4000, 1500),
    DESK_ST("ST-8", "diskmgmt", DESK_ST_NATIVE, 3000, 1500),
    DESK_ST("SY-1", "sysinfo", DESK_ST_NATIVE, 3000, 2000),
    DESK_ST("SY-2", "sysmon", DESK_ST_NATIVE, 3000, 1000),
    DESK_ST("SY-3", "resmeter", DESK_ST_NATIVE, 3000, 500),
    DESK_ST("SY-4", "tasks", DESK_ST_NATIVE, 3000, 1000),
    DESK_ST("SY-6", "regedit", DESK_ST_NATIVE, 3000, 3000),
    DESK_ST("SY-7", "schedtask", DESK_ST_NATIVE, 3000, 1000),
    DESK_ST("SY-11", "msconfig", DESK_ST_NATIVE, 3000, 1000),
    DESK_ST("SY-12", "hwreport", DESK_ST_NATIVE, 3000, 2000),
};
#endif
