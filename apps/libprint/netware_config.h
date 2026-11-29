/* SPDX-License-Identifier: MIT
 * fx-pointprint round c26: the settings of Windows 98's Microsoft Client for NetWare Networks and Microsoft Service for NetWare Directory Services, and where they live.
 *
 * Primary sources (read here, not copied). Windows 98 Resource Kit CD, NETADMIN\POLEDIT\WINDOWS.ADM (the system policy template Policy Editor ships; its KEYNAME / VALUENAME lines are
 * the registry locations Windows 98 reads the settings from), categories "Microsoft Client for NetWare Networks" and "NetWare Directory Services":
 *   policy "Preferred server" (PrefServerName, EDITTEXT, MAXLEN 48): HKLM\System\CurrentControlSet\Services\NWNP32\NetworkProvider, value AuthenticatingAgent;
 *   policy "Preferred Tree" (PrefTreeName, EDITTEXT, MAXLEN 32):      HKLM\System\CurrentControlSet\Services\VxD\NWREDIR, value PreferredNDSTree;
 *   policy "Default Name Context" (DefContextName, MAXLEN 250):       HKLM\System\CurrentControlSet\Services\VxD\NWREDIR, value DefaultNameContext;
 *   also in NWNP32\NetworkProvider: LogonType (0 bindery, 1 tree), DisableDefaultLogon, EnableLogonPopup (not used by this lane).
 * Windows 98 Resource Kit, Appendix D (Msbatch.inf), sections [NWRedir] (FirstNetDrive, default "F:"; PreferredServer; ProcessLoginScript, 0/1, default 1) and [NWRedir4] (PreferredTree,
 * NameContext), and chapter 17 ("For NetWare 4.x, set a Preferred Server, Preferred Tree, Name Context, and First Network Drive"; "Make sure the correct preferred server is set and that
 * Enable logon script processing is checked in the properties for Client for NetWare Networks").
 * The Msbatch.inf names are SETUP parameters, not registry names (the preferred server's setup name is PreferredServer, its registry value AuthenticatingAgent).
 * Round c31 (the owner's Windows 98 SE media, English, 1999-05-05; read in an ignored build directory, nothing copied): the registry values behind "First network drive" and "Enable
 * logon script processing" are the ones the drivers read.
 *   FirstNetworkDrive, HKLM\System\CurrentControlSet\Services\VxD\NWREDIR: NWREDIR.VXD (BASE4.CAB) lists it in its parameter block beside MaxConnections, MaxRetry, SearchMode, ...
 *     and reads it with VMM _RegQueryValueEx and cbData = 1 into a byte; the redirector uses it as a 1-based drive number (A = 1; it decrements it to a drive index, 0 = "not set"). A value
 *     of any other length fails that query (ERROR_MORE_DATA) and the redirector keeps its own choice. NETDI.DLL (BASE4.CAB) turns NET.CFG's "First Network Drive" into the same value
 *     name. So it is a one-byte REG_BINARY here: 'F' is 6.
 *   ProcessLoginScript, HKLM\Network\Logon: NWNP32.DLL (BASE4.CAB) opens HKEY_LOCAL_MACHINE "Network\Logon" and reads ProcessLoginScript as a 4-byte number (RegQueryValueExA with
 *     cbData = 4; the type is not checked: REG_DWORD or a 4-byte REG_BINARY; absent reads as 0 there). NDSCLI.INF's parameter block names the same location ("ProcessLoginScript",
 *     location "Network\Logon", int 0..1). WINDOWS.ADM keeps its other logon check boxes in the same key. Written as REG_DWORD.
 *   PreferredNDSTree / DefaultNameContext, VxD\NWREDIR: confirmed by NDSCLI.INF ([NWREDIR4.ndi.reg.obsolete], location "System\CurrentControlSet\Services\Vxd\NWRedir") and by
 *     NWREDIR.VXD's own strings; AuthenticatingAgent in NWNP32\NetworkProvider by NETDI.DLL, NWNP32.DLL and NWREDIR.VXD.
 * Rounds c26-c30 kept the two values under assumed names (FirstNetDrive REG_SZ, ProcessLoginScript in VxD\NWREDIR); no published image carried them, so they are not read back.
 *
 * Semantics. An empty or absent value is "not set" (Windows removes the value). The preferred server is a NetWare server name (47 characters at most, the bindery's name field);
 * the tree is a tree name (32 characters, MAX_TREE_NAME_CHARS); the context is a complete NDS name (250 characters, a leading period only says it is complete). */
#ifndef CIUKI_LIBPRINT_NETWARE_CONFIG_H
#define CIUKI_LIBPRINT_NETWARE_CONFIG_H
#include "netprint_order.h"
#include "pointprint_nds.h"      /* the name rules and limits only: this header is also the Control Panel's, which links no directory cryptography */

#define CP_NW_REDIR_KEY "System\\CurrentControlSet\\Services\\VxD\\NWREDIR"
#define CP_NW_PROVIDER_KEY "System\\CurrentControlSet\\Services\\NWNP32\\NetworkProvider"
#define CP_NW_SERVER_VALUE "AuthenticatingAgent"
#define CP_NDS_KEY CP_NW_REDIR_KEY
#define CP_NDS_TREE_VALUE "PreferredNDSTree"
#define CP_NDS_CONTEXT_VALUE "DefaultNameContext"
#define CP_NW_DRIVE_VALUE "FirstNetworkDrive"   /* REG_BINARY, 1 byte, A = 1 (CP_NW_REDIR_KEY) */
#define CP_NW_SCRIPT_KEY "Network\\Logon"
#define CP_NW_SCRIPT_VALUE "ProcessLoginScript"  /* REG_DWORD 0/1 (CP_NW_SCRIPT_KEY) */
#define CP_NW_SERVER_MAX 47u
#define CP_NW_CONTEXT_MAX 250u

/* The Control Panel's page (apps/control/netware_settings.inc) calls these four; every program that compiles the page links this unit and pointprint_nds_name.c (the name rules it uses). */
struct cp_nw_config {
    char preferred_server[CP_NW_SERVER_MAX + 1];
    char first_drive;                               /* 'A'..'Z' */
    unsigned login_script;                          /* 0 or 1 */
    char tree[PP_NDS_TREE_MAX + 1];
    char context[CP_NW_CONTEXT_MAX + 1];
};
/* Windows 98's defaults: no server, tree or context, first network drive F:, logon script processing on. */
void cp_nw_config_defaults(struct cp_nw_config *);
/* Which field a refused value belongs to. */
enum cp_nw_field { CP_NW_FIELD_NONE = 0, CP_NW_FIELD_SERVER, CP_NW_FIELD_DRIVE, CP_NW_FIELD_SCRIPT, CP_NW_FIELD_TREE, CP_NW_FIELD_CONTEXT };
/* 0, or -EINVAL with *field naming the first refused one (a server name with characters Windows' names cannot have, a tree that is not a printable name of 32 characters, a context that is not a
 * complete NDS name or longer than 250, a drive outside A..Z, a flag other than 0/1). Surrounding blanks are not accepted: the caller trims. */
int cp_nw_config_validate(const struct cp_nw_config *, enum cp_nw_field *field);
/* Reads the five values through the registry reader (the registry broker for the print worker, the Control Panel's exchange for the page). A value that is absent, unreadable or invalid is the
 * default; *out always holds a valid configuration. -EINVAL for no reader or output. */
int cp_nw_config_read(const struct cp_order_reader *, struct cp_nw_config *out);
/* The write side: one REG_SZ (kind 1), REG_DWORD (kind 2) or REG_BINARY (kind 3) value of HKLM, or its removal. 0 or -errno. */
struct cp_order_writer {
    void *ctx;
    int (*write)(void *ctx, const char *key, const char *value, int kind, const void *data, size_t n);   /* REG_SZ: the text with its NUL (n includes it); REG_DWORD: 4 bytes; REG_BINARY: n bytes */
    int (*remove)(void *ctx, const char *key, const char *value);                                         /* an absent value is 0 */
};
/* Writes what differs from `old` (NULL: everything), after cp_nw_config_validate (-EINVAL, nothing written); an empty server, tree or context removes its value. Stops at the first failing write
 * and returns its errno (values written before it stay: each is independently valid). */
int cp_nw_config_write(const struct cp_order_writer *, const struct cp_nw_config *now, const struct cp_nw_config *old);
#endif
