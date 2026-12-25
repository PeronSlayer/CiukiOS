/* Windows 9x printer registry projection (inert records, no registry writes).
 * Layout sources are in printing-point-and-print.md, "Continuation 16: registry layout".
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_REGISTRY_H
#define CIUKI_POINTPRINT_REGISTRY_H
#include "pointprint.h"

#define PP_REG_NAME 64u
#define PP_REG_VALUE_BYTES 1024u
#define PP_REG_VALUES 24u
#define PP_REG_DEVMODE_BYTES 1024u
/* Registry value types (winnt.h REG_*). Win9x stores ANSI strings. */
enum pp_reg_type { PP_REG_SZ = 1, PP_REG_BINARY = 3, PP_REG_DWORD = 4, PP_REG_MULTI_SZ = 7 };
struct pp_reg_value {
    char name[PP_REG_NAME];
    uint32_t type;
    uint32_t bytes;
    uint8_t data[PP_REG_VALUE_BYTES];
};
/* One key with its values, in the order a driver/printer install writes them.
 * path is relative to HKEY_LOCAL_MACHINE, backslash separated. */
struct pp_reg_key {
    char path[PP_PATH];
    uint32_t count;
    struct pp_reg_value values[PP_REG_VALUES];
};
#define PP_REG_DRIVERS "System\\CurrentControlSet\\Control\\Print\\Environments\\Windows 4.0\\Drivers"
/* The other two Control\\Print keys of the layout (continuation 17). The broker only reads their existence: it never
 * creates a monitor or a provider (user-security-kernel.md, Point and Print broker exception). */
#define PP_REG_MONITORS "System\\CurrentControlSet\\Control\\Print\\Monitors"
#define PP_REG_PROVIDERS "System\\CurrentControlSet\\Control\\Print\\Providers"
#define PP_REG_PRINTERS "System\\CurrentControlSet\\Control\\Print\\Printers"
/* The Windows 4.0 driver record of an exact discovered/selected package: the
 * values Wine's localspl writes for the "Windows 4.0" environment
 * (Version 0, Driver, Data File, Configuration File, Help File, Dependent Files,
 * Monitor, Datatype, Previous Names, Print Processor "winprint"), file names as
 * basenames. Dependent Files are the listed files that are none of driver, data,
 * configuration or help file, in manifest order. driver_name is the registry key
 * (the model): 1..127 printable ASCII without backslash. Inert plan data only. */
int pp_reg_driver(const struct pp_metadata *, const char *driver_name, struct pp_reg_key *out);
/* The printer record of the user's choices (printer name, share, port, comment, ...). */
struct pp_reg_printer {
    char name[128];
    char share[128];
    char port[PP_PATH];
    char driver[128];     /* the driver key name above */
    char comment[256];
    char location[256];
    char datatype[32];    /* empty: RAW */
    char print_processor[32]; /* empty: winprint */
    char parameters[128];
    char separator[PP_NAME];
    uint32_t attributes;  /* PRINTER_ATTRIBUTE_*; QUEUED (1) when empty */
    uint32_t priority;    /* 1..99, 0 means 1 */
    uint32_t default_priority;
    uint32_t start_time;
    uint32_t until_time;
    uint32_t status;
    uint32_t devmode_bytes; /* the driver's DocumentProperties result, 0 when not yet available */
    uint8_t devmode[PP_REG_DEVMODE_BYTES];
};
int pp_reg_printer(const struct pp_reg_printer *, struct pp_reg_key *out);
/* Windows 9x WIN.INI view of an installed printer (never a source of truth):
 * [Devices] and [PrinterPorts] value text for the printer name. */
int pp_reg_winini_device(const struct pp_reg_printer *, const char *driver_file, char devices[PP_PATH],
                         char ports[PP_PATH]);
/* Canonical digest of one key (path, names, types, exact bytes, in order). */
int pp_reg_digest(const struct pp_reg_key *, uint8_t out[32]);
/* Look a value up by case-insensitive name; NULL when absent. */
const struct pp_reg_value *pp_reg_find(const struct pp_reg_key *, const char *name);
#endif
