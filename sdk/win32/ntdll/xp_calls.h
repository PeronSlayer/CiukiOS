/* SPDX-License-Identifier: LGPL-2.1-or-later
 * The PE symbols are the veneers in xp_calls.S. Native host models call
 * the same bodies directly. */
#ifdef _WIN32
#define NT_SERVICE(name) xp_##name
#else
#define NT_SERVICE(name) name
#endif

/* Private native parameter access, shared by the Nt and Zw bodies. */
NTSTATUS w32_nt_copy(void *out, const void *data, ULONG bytes);
NTSTATUS w32_nt_probe_write(void *out, ULONG bytes);
/* fx-gtasysinfo: the numeric protect record of an information-class call
 * ("<api>:class-XXXXXXXX:status-XXXXXXXX"); returns the status. */
NTSTATUS w32_nt_note(const char *api, ULONG kind, NTSTATUS status);
