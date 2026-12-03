/* Private installed-package format, shared by the importer and NDIS gate.
 * Never an enable/qualification authority. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_PACKAGE_H
#define CIUKI_NDIS_PACKAGE_H
#include <stdint.h>
#include <stddef.h>
#include "../../../sdk/private/csidl_folders.h"
#define NDP_VERSION 11u
#define NDP_V1_BYTES 48088u
#define NDP_V2_BYTES 108796u
#define NDP_V3_BYTES 152572u
#define NDP_V4_BYTES 152576u
#define NDP_V5_BYTES 159432u
#define NDP_V6_BYTES 161480u
#define NDP_V7_BYTES 162060u
/* v8 (fx-ndis round 14, lead decision 6): private values and declared
 * effects move to a variable-length tail after the v7 layout (whose
 * in-place parameter and effect arrays stay zero), counted dynamically.
 * A value's data is bounded only by the registry server's value limit
 * (W32R_DATA, 64 KiB; an INF REG_SZ is at most 4,096 characters, Microsoft
 * "General Syntax Rules for INF Files"), a manifest by one store record
 * (the 4 MiB package file bound the store already applies). */
#define NDP_VALUE_MAX 65536u
#define NDP_MANIFEST_MAX (4u*1024u*1024u)
#define NDP_EFFECTS 96u
#define NDP_FILES 32u
#define NDP_LEGACY_PARAMS 96u
#define NDP_PARAMS 192u
#define NDP_DATA 256u
/* v5 (fx-ndis round 11): INF DelFiles entries and DelService entries naming
 * services other than the package's own (SetupAPI semantics). */
#define NDP_DELETES 16u
#define NDP_SERVICE_DELETES 16u
/* v7 (fx-ndis round 13): device co-installers of the selected
 * DDInstall.CoInstallers section (HKR,,CoInstallers32 entries). */
#define NDP_HELPERS 8u
#define NDP_ROOT "/System/drivers"
/* v9 media (DIRID 1): MAX_PATH, terminator included. */
#define NDP_MEDIA 260u
/* v10 setup class (fx-ndis round 27, lead decision 5): MAX_CLASS_NAME_LEN
 * (32, terminator included; Microsoft setupapi.h) and a class GUID's
 * registry text "{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}" (38) padded. */
#define NDP_CLASS_NAME 32u
#define NDP_CLASS_GUID 40u
#define NDP_NET_CLASS "Net"
#define NDP_NET_CLASS_GUID "{4D36E972-E325-11CE-BFC1-08002BE10318}"
#define NDP_IRDA_CLASS "Infrared"
#define NDP_IRDA_CLASS_GUID "{6BDD1FC5-810F-11D0-BEC7-08002BE2092F}"
#define NDP_DISABLED "Installed disabled. Enable in Device Manager to start."
#define NDP_QUALIFIED "INF selected; functional bring-up required. Native driver keeps priority."
struct ndp_device {
    uint32_t bus, slot, function, vendor, device, sub_vendor, sub_device, revision;
};
/* fx-ndis round 33 (agent E, lead decision 6): a package installed on a
 * non-PCI device (ISA PnP card, ACPI/PnP BIOS node, legacy card installed
 * as Windows 98's Add New Hardware does) records the device as
 * isa_cm.h ndis_isa_device_key gives it: bus NDP_DEVICE_NONPCI (above every
 * PCI bus number), slot the enumerator (1 ISA PnP, 2 ACPI, 3 PnP BIOS, 4
 * root), function up to 0xffff, revision 0. A PCI function never matches
 * one (its bus number is at most 255). */
#define NDP_DEVICE_NONPCI 0x100u
static inline int ndp_device_nonpci(const struct ndp_device *d) { return d && d->bus==NDP_DEVICE_NONPCI; }
static inline int ndp_device_valid(const struct ndp_device *d)
{
    if(!d || d->vendor>65535 || d->device>65535 || d->sub_vendor>65535 || d->sub_device>65535) return 0;
    if(d->bus==NDP_DEVICE_NONPCI) return d->slot>=1 && d->slot<=4 && d->function<=0xffff && !d->revision;
    return d->bus<=255 && d->slot<=31 && d->function<=7 && d->revision<=255;
}
struct ndp_file {
    char name[64];
    uint32_t bytes;
    uint8_t hash[32];
};
enum ndp_type { NDP_NONE=0, NDP_STRING=1, NDP_EXPAND_STRING=2, NDP_BINARY=3, NDP_DWORD=4,
                NDP_DWORD_BIG_ENDIAN=5, NDP_LINK=6, NDP_MULTI_STRING=7, NDP_QWORD=11 };
/* v2 private namespace marker, not a Windows registry value type. */
#define NDP_PRIVATE_KEY 0x80000000u
/* Global registry bytes use the manifest's ACP, including every string NUL.
 * Private NDIS configuration has a separate supported-type check. */
static inline int ndp_data_valid(uint32_t type,const uint8_t *data,uint32_t bytes)
{
    if(bytes>NDP_DATA) return 0;
    if(type==NDP_NONE || type==NDP_BINARY) return 1;
    if(type==NDP_DWORD || type==NDP_DWORD_BIG_ENDIAN) return bytes==4;
    if(type==NDP_QWORD) return bytes==8;
    if(type==NDP_STRING || type==NDP_EXPAND_STRING) return bytes && !data[bytes-1];
    /* Numeric INF types are a 16-bit high word. fx-ndis round 15: REG_LINK
     * (6) is raw data as Windows stores it on an ordinary key (a link needs
     * a key created with REG_OPTION_CREATE_LINK, which no INF requests). */
    if(type!=NDP_MULTI_STRING) return type==NDP_LINK || (type>=8 && type<=UINT16_MAX);
    if(bytes<2 || data[bytes-1] || data[bytes-2]) return 0;
    if(bytes==2) return !data[0];
    if(!data[0]) return 0;
    for(uint32_t i=0;i+2<bytes;i++) if(!data[i] && !data[i+1]) return 0;
    return 1;
}
/* v8: the same rules with the registry's value limit instead of a record. */
static inline int ndp_value_valid(uint32_t type,const uint8_t *data,uint32_t bytes)
{
    if(bytes>NDP_VALUE_MAX) return 0;
    if(bytes<=NDP_DATA) return ndp_data_valid(type,data,bytes);
    if(type==NDP_NONE || type==NDP_BINARY) return 1;
    if(type==NDP_DWORD || type==NDP_DWORD_BIG_ENDIAN || type==NDP_QWORD) return 0;
    if(type==NDP_STRING || type==NDP_EXPAND_STRING) return !data[bytes-1];
    if(type!=NDP_MULTI_STRING) return type==NDP_LINK || (type>=8 && type<=UINT16_MAX);
    if(data[bytes-1] || data[bytes-2] || !data[0]) return 0;
    for(uint32_t i=0;i+2<bytes;i++) if(!data[i] && !data[i+1]) return 0;
    return 1;
}
static inline int ndp_legacy_type(uint32_t type)
{ return type==NDP_NONE || type==NDP_STRING || type==NDP_EXPAND_STRING || type==NDP_BINARY || type==NDP_DWORD || type==NDP_MULTI_STRING; }
struct ndp_parameter {
    char key[128], name[64];
    uint32_t type, bytes;
    uint8_t data[NDP_DATA];
};
/* Declared operations, never evidence that an effect has been applied. The
 * SYSTEM participant supplies ownership/before-images separately. */
enum ndp_root { NDP_HKLM=1, NDP_HKCU=2, NDP_HKCR=3 };
enum ndp_reg_op { NDP_REG_SET=1, NDP_REG_DELETE=2, NDP_REG_TREE=3, NDP_REG_KEY=4, NDP_REG_REMOVE_STRING=5,
                  NDP_REG_BITS=6 };
/* v4 BitReg declaration: BINARY, bytes=2, data={mask,byte index}. */
#define NDP_REG_SETBITS 1u
#define NDP_REG_NOCLOBBER 2u
#define NDP_REG_APPEND 8u
#define NDP_REG_OVERWRITE 32u
/* v10 (fx-ndis round 27, lead decision 1): an effect of the INF's
 * [ClassInstall32] section (SET, DELETE, TREE or KEY). It is applied only
 * when the class key does not exist yet, as an unowned change: "the system
 * processes a ClassInstall32 section only if a class is not already
 * installed" (Microsoft "INF ClassInstall32 Section"), and a class stays
 * installed when its devices are removed. Never a ledger claim. */
#define NDP_REG_CLASS_INSTALL 0x100u
struct ndp_reg_effect {
    uint32_t root, operation, flags;
    struct ndp_parameter value;
    char inf[64], section[96];
    uint32_t line;
};
/* v5: the INF-named destination of files[i] (CopyFiles with DestinationDirs;
 * Microsoft INF DestinationDirs, CopyFiles; Wine get_destination_dir uses the
 * system directory when neither the section nor DefaultDestDir is listed).
 * dirid 0: the file stays only in the package directory (the INF itself and
 * every v1-v4 file). flags are the entry's COPYFLG_* bits (setup_files.h). */
struct ndp_destination { uint32_t dirid, flags; char subdir[64]; };
/* v5: one DelFiles entry (Microsoft INF DelFiles: name and DELFLG_* flags,
 * the directory from DestinationDirs). */
struct ndp_delete { uint32_t dirid, flags; char subdir[64], name[64]; };
/* v5: one DelService entry for a service the package does not install
 * (Microsoft INF DelService: name, SPSVCINST_* flags, event-log type/name). */
struct ndp_service_delete { uint32_t flags; char name[64], event_type[16], event_name[64]; };
/* INF CopyFiles flags (Microsoft INF CopyFiles directive). */
#define NDP_COPYFLG_WARN_IF_SKIP 0x0001u
#define NDP_COPYFLG_NOSKIP 0x0002u
#define NDP_COPYFLG_NOVERSIONCHECK 0x0004u
#define NDP_COPYFLG_FORCE_FILE_IN_USE 0x0008u
#define NDP_COPYFLG_NO_OVERWRITE 0x0010u
#define NDP_COPYFLG_NO_VERSION_DIALOG 0x0020u
#define NDP_COPYFLG_OVERWRITE_OLDER_ONLY 0x0040u
#define NDP_COPYFLG_REPLACEONLY 0x0400u
#define NDP_COPYFLG_NODECOMP 0x0800u
#define NDP_COPYFLG_REPLACE_BOOT_FILE 0x1000u
#define NDP_COPYFLG_NOPRUNE 0x2000u
#define NDP_COPYFLG_IN_USE_RENAME 0x4000u
#define NDP_COPYFLG_KNOWN 0x7c7fu
/* fx-ndis round 28 (lead decision 2), v10: a destination file or a DelFiles
 * entry of the INF's [ClassInstall32] section. Windows processes that
 * section only while the class is not installed and never undoes it when a
 * device is removed: the SYSTEM transaction applies these entries only when
 * the REGISTRY participant found the class key absent (NDS_CLASS at SEAL),
 * rolls them back with a failed install, and records no ownership, so the
 * package's removal keeps them. The bit is outside the COPYFLG_/DELFLG_ sets. */
#define NDP_DEST_CLASS_INSTALL 0x80000000u
/* INF DelFiles flags (Microsoft INF DelFiles directive). */
#define NDP_DELFLG_IN_USE 0x00001u
#define NDP_DELFLG_IN_USE1 0x10000u
#define NDP_DELFLG_KNOWN 0x10001u
/* DelService flags (Microsoft INF DelService directive). */
#define NDP_SPSVCINST_DELETEEVENTLOGENTRY 0x0004u
#define NDP_SPSVCINST_STOPSERVICE 0x0200u
/* fx-ndis round 17 (lead decision 4): the Win32 folder of every Windows 98
 * DIRID and shell-folder DIRID with a CiukiOS equivalent, one table for the
 * importer's string substitution and the destination files (driver_pack.c,
 * setup_files.c, sysvc_drivers.c): "" for 0 and 65535 (no directory), NULL
 * for a DIRID with no CiukiOS folder and for 1 (the INF's media, recorded
 * per package, not a fixed folder). 10/25/36 the Windows directory (25: NT
 * shared directory, Wine create_system_dirid; 36: Windows 98 LDID_MOUSE,
 * "same as LDID_WIN" without a MOUSE variable, Resource Kit appendix C),
 * 11/50 SYSTEM, 12 SYSTEM32\DRIVERS (round 10 lead decision), 13 COMMAND
 * (Windows 98 LDID_CMD; round 18 lead decision 4), 17 INF, 18 HELP, 20
 * FONTS, 51 SPOOL, 24/26/28/30/31/54 the system volume's root (the boot
 * and Windows drives are one volume), 16384+CSIDL the machine folders
 * SHGetFolderPath answers (csidl_folders.h; Wine dirid.c MIN_CSIDL_DIRID). */
static inline const char *ndp_dirid_win32(uint32_t dirid)
{
    switch(dirid) {
    case 0: case 65535: return "";
    case 10: case 25: case 36: return "C:\\WINDOWS";
    case 11: case 50: return "C:\\WINDOWS\\SYSTEM";
    case 12: return "C:\\WINDOWS\\SYSTEM32\\DRIVERS";
    case 13: return "C:\\WINDOWS\\COMMAND";
    case 17: return "C:\\WINDOWS\\INF";
    case 18: return "C:\\WINDOWS\\HELP";
    case 20: return "C:\\WINDOWS\\FONTS";
    case 51: return "C:\\WINDOWS\\SPOOL";
    case 24: case 26: case 28: case 30: case 31: case 54: return "C:\\";
    default: return dirid>=0x4000u && dirid<=0x403fu?ciuki_csidl_machine_path(dirid-0x4000u):0;
    }
}
/* DestinationDirs DIRID -1: an absolute path (Microsoft "Using Dirids").
 * On the system volume the manifest stores the path below its root as the
 * subdirectory ("Tools" for C:\Tools, round 18). fx-ndis round 19 (lead
 * decision 2): on another volume the subdirectory is the drive and path
 * ("D:" or "D:\Tools"); the SYSTEM transaction keeps that volume's
 * originals by copy (a rename cannot cross volumes). */
#define NDP_DIRID_ABSOLUTE 0xffffffffu
/* fx-ndis round 19: "X:" or "X:\path" with Windows long-name components. */
static inline int ndp_drive_form(const char *s) { char d=(char)(s[0]&~32);return d>='A' && d<='Z' && s[1]==':' && (!s[2] || s[2]=='\\'); }
/* fx-ndis round 18 (lead decision 3): the destination folders. Every DIRID
 * with a CiukiOS folder, including those outside the Windows folder (the
 * drive root, Program Files, the shared folders), as SetupAPI and SetupX
 * copy to any DIRID; the SYSTEM transaction records and rolls back those
 * paths too (sysvc_drivers.c). Returns the folder below the system
 * volume's root as Win32 spells it ("WINDOWS\\SYSTEM", "Program Files",
 * "" for the root itself), or NULL: 0 and 65535 (no directory), 1 (the
 * source media) and DIRIDs with no CiukiOS folder. */
static inline const char *ndp_dirid_folder(uint32_t dirid)
{
    if(dirid==NDP_DIRID_ABSOLUTE) return "";
    if(dirid==0 || dirid==65535) return 0;
    const char *p=ndp_dirid_win32(dirid);
    return p && p[0]=='C' && p[1]==':' && p[2]=='\\'?p+3:0;
}
static inline int ndp_dirid_known(uint32_t dirid) { return ndp_dirid_folder(dirid)!=0; }
/* fx-ndis round 17 (lead decision 1): a v9 media field. Empty, or an
 * absolute Win32 directory path "X:\..." (a drive letter, a colon, a
 * backslash, then no control character), shorter than NDP_MEDIA, with
 * every byte after its terminator zero (one canonical image). */
static inline int ndp_media_valid(const char media[NDP_MEDIA])
{
    unsigned n=0;
    while(n<NDP_MEDIA && media[n]) n++;
    if(n==NDP_MEDIA) return 0;
    for(unsigned i=n;i<NDP_MEDIA;i++) if(media[i]) return 0;
    if(!n) return 1;
    char d=(char)(media[0]&~32);
    if(n<3 || d<'A' || d>'Z' || media[1]!=':' || media[2]!='\\') return 0;
    for(unsigned i=0;i<n;i++) { unsigned char c=(unsigned char)media[i];if(c<32 || c==127) return 0; }
    return 1;
}
/* fx-ndis round 16 (lead decision 2) and round 17 (lead decision 5): the
 * size bound of a package file. None, for an INF or any other file, as
 * SetupAPI and SetupX copy a file of any size (Microsoft "General Syntax
 * Rules for INF Files" bounds a field and a substituted string, not a
 * file; INF CopyFiles names no size limit): the 32-bit size is the FAT32
 * file limit. Every reader streams files, except the INF parser, which
 * holds an INF in memory and fails cleanly when memory runs out. */
#define NDP_INF_LIMIT 0xffffffffu
#define NDP_FILE_LIMIT NDP_INF_LIMIT
static inline uint32_t ndp_file_limit(const char *name) { (void)name;return NDP_FILE_LIMIT; }
/* <package>/deleted.ndp: written by the SYSTEM driver-pack transaction when
 * another package's INF DelService names this package's service (SetupAPI
 * deletes a service another INF installed). The package is no longer
 * admitted; updating or reinstalling it creates a fresh directory, as
 * AddService re-creates a deleted service. seal: SHA-256 of the bytes before it. */
struct ndp_deleted_marker {
    char magic[4];                 /* "NDS1" */
    uint32_t version, size, flags; /* flags: the DelService SPSVCINST_* bits */
    char by[64], service[64], event_type[16], event_name[64];
    uint8_t plan_seal[32], seal[32];
};
/* v7: one CoInstallers32 entry "file[,entry]" (Microsoft INF
 * DDInstall.CoInstallers section; the entry defaults to CoDeviceInstall).
 * file indexes files[]: the DLL is one of the package's own files, copied
 * to DIRID 11 (the CoInstallers section's CopyFiles). */
struct ndp_helper { uint32_t file; char entry[64]; };
#define NDP_HELPER_ENTRY_DEFAULT "CoDeviceInstall"
/* v8 (round 14, lead decision 8): where the helper's CoInstallers32 entry
 * comes from, as SetupDiCallClassInstaller reads the driver key's value at
 * every request (Wine 10.0 devinst.c): the DDInstall.CoInstallers section
 * (registered by DIF_REGISTER_COINSTALLERS) and/or a plain DDInstall AddReg
 * line (written by DIF_INSTALLDEVICE's default handler, so called from the
 * next request on). Kept in helper_phases[i]; zero before v8 means
 * NDP_HELPER_REGISTERED. */
#define NDP_HELPER_REGISTERED 1u
#define NDP_HELPER_INSTALLED 2u
/* The v1-v8 on-disk layout (fx-ndis round 15: legacy, read and converted
 * to v9 by ndp_upgrade; never built for an installation). */
struct ndp_manifest_v7 {
    uint32_t version, size, enabled, file_count, parameter_count, binary;
    struct ndp_device device;
    char package[64], inf[64], models[96], install[96], services[96];
    char service[64], hardware_id[96], name[128], provider[128], driver_version[96];
    char reason[96];
    struct ndp_file files[NDP_FILES];
    /* Relative HKR views: adapter/, service/ and eventlog/; v7 also
     * device/ (the device instance key, written by co-installers). */
    struct ndp_parameter parameters[NDP_LEGACY_PARAMS];
    /* Keep the v1 prefix and seal in place: old on-disk records are read
     * verbatim, with a zero extension. v2 hashes prefix AND extension. */
    uint8_t seal[32];
    uint32_t effect_count;
    struct ndp_reg_effect effects[NDP_EFFECTS];
    uint8_t ownership_hash[32];
    /* v3 extends the immutable v2 prefix. Use the logical accessors below;
     * registry.ndp contains the records without the intervening extension. */
    struct ndp_parameter extra_parameters[NDP_PARAMS-NDP_LEGACY_PARAMS];
    /* v4 freezes NT Strings selection across staging, locale changes and
     * recovery. Old versions retain their historical substitution policy. */
    uint32_t language;
    /* v5 file effects: destinations[i] belongs to files[i]; entries past
     * file_count, delete_count and service_delete_count are zero. */
    struct ndp_destination destinations[NDP_FILES];
    uint32_t delete_count, service_delete_count;
    struct ndp_delete deletes[NDP_DELETES];
    struct ndp_service_delete service_deletes[NDP_SERVICE_DELETES];
    /* v6 (fx-ndis round 12, lead decision 2): the CopyFiles
     * destination-file-name of files[i], in the manifest's ANSI code page,
     * when it is not the store name files[i].name (a Windows long name with
     * spaces or other characters the store's strict names exclude). Empty:
     * the destination name is files[i].name. Only for a destination. */
    char destination_names[NDP_FILES][64];
    /* v7 (fx-ndis round 13, lead decision 1): the device co-installers in
     * CoInstallers32 order, and the SHA-256 seal of the REGISTRY broker's
     * co-installer capture record whose effects this manifest already
     * contains (the helper's registry writes, applied to the INF's private
     * values and appended to its declared effects). Zero: no capture; a
     * package with helpers is installed only with its capture. */
    uint32_t helper_count;
    struct ndp_helper helpers[NDP_HELPERS];
    uint8_t capture_seal[32];
    /* v8 (fx-ndis round 14): the record continued past this struct with
     * the tail: struct ndp_tail, the value records and pool, the effect
     * records and pool (the v9 tail format), the v7 arrays zero. */
};
/* v8 tail. Each value's data starts at its offset in its pool, 4-byte
 * aligned and in record order with no gap (offset = the padded sizes of the
 * records before it); padding bytes are zero. registry.ndp of a v8/v9
 * package is the value records followed by the value pool. */
/* v11 (fx-ndis round 30): setup_count struct ndp_setup records and their
 * setup_pool follow the effect pool (zero in every earlier record, where
 * they were reserved bytes). */
struct ndp_tail { uint32_t value_pool, effect_pool, helper_phases, kind, setup_count, setup_pool; uint8_t reserved[8]; };
/* fx-ndis round 26 (lead decision 3): the package's kind (tail.kind; zero
 * in every record written before, and in every converted v1-v8 record).
 * NDP_KIND_MINIPORT: a Net-class INF whose miniport runs on the PCI
 * function its hardware ID names. NDP_KIND_BUS: a System-class NT INF
 * installing a WDM bus driver (nvnetbus.inf: an AddService kernel driver)
 * on the PCI function; it starts the function's host and enumerates its
 * children. NDP_KIND_CHILD: a Net-class INF installed on a child device a
 * bus package's driver enumerated on that function (device names the
 * function; hardware_id the child's ID the INF matched, as Windows records
 * the MatchingDeviceId of the child's devnode). */
/* A child's device ID as a bus driver reports it (IopValidateID's form):
 * "<enumerator>\\<device>", printable, at most one separator, not PCI's. */
static inline int ndp_child_id(const char *id)
{
    unsigned n=0,separators=0;
    if(!id || !id[0] || ((id[0]|32)=='p' && (id[1]|32)=='c' && (id[2]|32)=='i' && id[3]=='\\')) return 0;
    for(;id[n];n++) { unsigned char c=(unsigned char)id[n];if(c<0x20 || c>0x7e || c==',' || n>=199) return 0;if(c=='\\') separators++; }
    return separators==1 && id[0]!='\\' && id[n-1]!='\\';
}
#define NDP_KIND_MINIPORT 0u
#define NDP_KIND_BUS 1u
#define NDP_KIND_CHILD 2u
/* fx-ndis round 30 (Intel ANS stage (b)): network components installed
 * without a device, as Windows' INetCfgClassSetup::Install installs one by
 * its component ID (Microsoft "Specifying Binding Interfaces"; "Installing
 * an Intermediate Driver"). device is all zero; hardware_id is the INF
 * model's component ID (ndp_component_id). NDP_KIND_PROTOCOL: a NetTrans
 * INF whose service (Ndi\Service) is a protocol or the protocol edge of an
 * intermediate driver (ANSP2KXP.INF iANSProtocol); NetCfg binds it to every
 * adapter whose Ndi\Interfaces UpperRange meets its LowerRange
 * (ndp_binds). NDP_KIND_VIRTUAL: a Net INF with NCF_VIRTUAL whose devnodes
 * are root-enumerated virtual miniports (ANSM2KXP.INF iANSMiniport); its
 * instances are created by configuration (the notify object), never by
 * hardware detection. */
#define NDP_KIND_PROTOCOL 3u
#define NDP_KIND_VIRTUAL 4u
#define NDP_NETTRANS_CLASS "NetTrans"
#define NDP_NETTRANS_CLASS_GUID "{4D36E975-E325-11CE-BFC1-08002BE10318}"
/* fx-ndis round 32: network clients and services install without a device
 * as protocols do (Microsoft "INF DDInstall Section in a Network INF File";
 * devguid.h GUID_DEVCLASS_NETCLIENT / GUID_DEVCLASS_NETSERVICE): the same
 * NDP_KIND_PROTOCOL record with its own setup class recorded. NetCfg binds
 * every class by the same UpperRange/LowerRange rule, so a client (LowerRange
 * "netbios") never binds an adapter and never loads into an adapter's host. */
#define NDP_NETCLIENT_CLASS "NetClient"
#define NDP_NETCLIENT_CLASS_GUID "{4D36E973-E325-11CE-BFC1-08002BE10318}"
#define NDP_NETSERVICE_CLASS "NetService"
#define NDP_NETSERVICE_CLASS_GUID "{4D36E974-E325-11CE-BFC1-08002BE10318}"
/* NCF_* characteristics (ReactOS 0.4.15 sdk/include/psdk/netcfgx.h). */
#define NDP_NCF_VIRTUAL 0x1u
#define NDP_NCF_PHYSICAL 0x4u
#define NDP_NCF_HIDDEN 0x8u
#define NDP_NCF_NO_SERVICE 0x10u
#define NDP_NCF_NOT_USER_REMOVABLE 0x20u
#define NDP_NCF_HAS_UI 0x80u
#define NDP_NCF_FILTER 0x400u
#define NDP_NCF_HIDE_BINDING 0x1000u
#define NDP_NCF_FORCE_NDIS_NOTIFY 0x8000u
static inline int ndp_root_kind(uint32_t kind) { return kind==NDP_KIND_PROTOCOL || kind==NDP_KIND_VIRTUAL; }
/* A network component ID (an INF model's ID that is not a bus device ID):
 * 1-199 printable characters, no comma, space or backslash, not PCI's. */
static inline int ndp_component_id(const char *id)
{
    unsigned n=0;
    if(!id || !id[0] || ((id[0]|32)=='p' && (id[1]|32)=='c' && (id[2]|32)=='i' && id[3]=='\\')) return 0;
    for(;id[n];n++) { unsigned char c=(unsigned char)id[n];if(c<=0x20 || c>0x7e || c==',' || c=='\\' || n>=199) return 0; }
    return 1;
}
/* fx-ndis round 28 (lead decision 1): a removal request names the devnode
 * whose package goes, as Windows uninstalls one devnode's driver: the PCI
 * function and the kind of the installed package. NDP_KIND_CHILD selects
 * the package installed on the bus driver's child device; MINIPORT or BUS
 * the function's own. The installed package must be of that kind. */
struct ndp_removal { struct ndp_device device; uint32_t kind; };
_Static_assert(sizeof(struct ndp_removal)==36,"package removal request layout");
static inline int ndp_removal_kind(uint32_t kind) { return kind<=NDP_KIND_VIRTUAL; }
/* fx-ndis round 32: a bus package installed on a devnode below the
 * function (agent C's devnode tree): NDP_KIND_BUS whose hardware_id is a
 * child-form device ID (the devnode ID its INF matched), not the PCI ID of
 * the function's own bus package. One per devnode, as Windows keeps one
 * function driver per devnode. */
static inline int ndp_child_bus(uint32_t kind,const char *hardware_id) { return kind==NDP_KIND_BUS && ndp_child_id(hardware_id); }
/* fx-ndis round 32 (lead decision): the removal request's successor names
 * the package exactly, as Windows uninstalls the driver of one devnode
 * (SetupDiCallClassInstaller(DIF_REMOVE) on that device information
 * element; Microsoft "DIF_REMOVE") or one network component
 * (INetCfgClassSetup::DeInstall of that component): the v1 devnode (device
 * and kind), then the installed package's folder name (ndp_manifest.package)
 * and the ID it is installed on (ndp_manifest.hardware_id: the devnode's
 * MatchingDeviceId, the component's ComponentId). Both names are required
 * and NUL terminated. The 36-byte v1 record stays accepted and served as
 * round 28 serves it (the devnode's package of that kind). */
#define NDP_REMOVAL_VERSION 2u
struct ndp_removal_v2 {
    struct ndp_removal devnode;
    uint32_t version, size;
    char package[64], hardware_id[96];
};
_Static_assert(sizeof(struct ndp_removal_v2)==204,"package removal request v2 layout");
static inline int ndp_removal_text(const char *text,unsigned cap)
{ for(unsigned i=0;i<cap;i++) if(!text[i]) return i!=0;return 0; }
static inline int ndp_removal_v2_valid(const struct ndp_removal_v2 *r)
{
    return r && r->version==NDP_REMOVAL_VERSION && r->size==sizeof(*r) && ndp_removal_kind(r->devnode.kind) &&
           ndp_removal_text(r->package,sizeof(r->package)) && ndp_removal_text(r->hardware_id,sizeof(r->hardware_id));
}
struct ndp_value { char key[128], name[64]; uint32_t type, bytes, offset, reserved; };
struct ndp_effect { uint32_t root, operation, flags, line; char inf[64], section[96]; struct ndp_value value; };
/* v11 (fx-ndis round 30, round 29 lead decision 2): the INF's RenFiles,
 * UpdateInis and UpdateIniFields entries, as SetupAPI and SetupX process
 * them (Microsoft "INF RenFiles Directive", "INF UpdateInis Directive",
 * "INF UpdateIniFields Directive"; Windows 98 Resource Kit appendix C;
 * docs/design/ndis-driver-pack-install.md "Round 30"), applied by the
 * SYSTEM transaction (sysvc_drivers.c) in INF order within each kind.
 * dirid/subdir/name: the target file, resolved as DelFiles resolves one
 * (the renamed-to name, or the INI file). The pool holds the entry's text
 * fields, each NUL terminated, exactly NDP_SETUP_FIELDS(kind) of them:
 * RENAME: the old file name; INI: ini-section, old-ini-entry,
 * new-ini-entry; INI_FIELDS: ini-section, profile-name, old-field,
 * new-field. An omitted field is empty. Ini2Reg has no record of its own:
 * the importer turns it into registry effects (and, with its delete flag,
 * INI deletions) when it reads the INF. flags: 0 for RENAME, the
 * directive's flags (0-3) otherwise, plus NDP_DEST_CLASS_INSTALL for an
 * entry of [ClassInstall32]. */
enum ndp_setup_kind { NDP_SETUP_RENAME=1, NDP_SETUP_INI=2, NDP_SETUP_INI_FIELDS=3 };
#define NDP_SETUP_FIELDS(kind) ((kind)==NDP_SETUP_RENAME?1u:(kind)==NDP_SETUP_INI?3u:(kind)==NDP_SETUP_INI_FIELDS?4u:0u)
/* An INF field is at most 4,096 characters with its NUL (Microsoft
 * "General Syntax Rules for INF Files"). */
#define NDP_SETUP_FIELD_MAX 4096u
struct ndp_setup { uint32_t kind, flags, dirid, line; char inf[64], section[96], subdir[64], name[64]; uint32_t bytes, offset; };
_Static_assert(sizeof(struct ndp_tail)==32 && sizeof(struct ndp_value)==208 && sizeof(struct ndp_effect)==384,"v8 tail layout");
_Static_assert(sizeof(struct ndp_setup)==312,"v11 setup record layout");
_Static_assert(sizeof(struct ndp_device)==32,"package device layout");
_Static_assert(sizeof(struct ndp_file)==100,"package file layout");
_Static_assert(sizeof(struct ndp_parameter)==456,"package parameter layout");
_Static_assert(offsetof(struct ndp_manifest_v7,seal)==48056,"package seal offset");
_Static_assert(sizeof(struct ndp_reg_effect)==632,"package effect layout");
_Static_assert(offsetof(struct ndp_manifest_v7,effect_count)==NDP_V1_BYTES,"v1 prefix layout");
_Static_assert(offsetof(struct ndp_manifest_v7,extra_parameters)==NDP_V2_BYTES,"v2 prefix layout");
_Static_assert(offsetof(struct ndp_manifest_v7,language)==NDP_V3_BYTES,"v3 prefix layout");
_Static_assert(offsetof(struct ndp_manifest_v7,destinations)==NDP_V4_BYTES,"v4 prefix layout");
_Static_assert(sizeof(struct ndp_destination)==72 && sizeof(struct ndp_delete)==136 &&
               sizeof(struct ndp_service_delete)==148,"v5 file effect layout");
_Static_assert(offsetof(struct ndp_manifest_v7,destination_names)==NDP_V5_BYTES,"v5 prefix layout");
_Static_assert(offsetof(struct ndp_manifest_v7,helper_count)==NDP_V6_BYTES,"v6 prefix layout");
_Static_assert(sizeof(struct ndp_helper)==68,"v7 helper layout");
_Static_assert(sizeof(struct ndp_manifest_v7)==NDP_V7_BYTES,"package manifest layout");
/* v9 (fx-ndis round 15, lead decision 1): the compact record. The fixed
 * fields of v7 (same names, types and meaning) without the in-place value
 * and effect arrays, then the v8 tail format: struct ndp_tail (in the
 * header), parameter_count struct ndp_value records and their pool,
 * effect_count struct ndp_effect records and theirs. size is the whole
 * record (at least sizeof(struct ndp_manifest), 4-byte aligned, at most
 * NDP_MANIFEST_MAX); the seal covers every byte except itself.
 *
 * Every in-memory manifest is v9. A v1-v8 manifest.ndp is converted when it
 * is read (ndp_upgrade, ndp_load): origin then records the file's version,
 * its exact manifest.ndp and registry.ndp lengths, its own seal and the
 * SHA-256 of its registry.ndp, and the version-dependent rules of that
 * version keep applying (ndp_rules). The conversion is deterministic, so
 * every reader of one installed file computes the same v9 record and seal.
 * A v9 manifest.ndp has a zero origin; new installations accept only
 * that (lead decision 3). */
struct ndp_origin {
    uint32_t version, manifest_bytes, registry_bytes, reserved;
    uint8_t seal[32], registry[32];
};
struct ndp_manifest {
    uint32_t version, size, enabled, file_count, parameter_count, binary;
    struct ndp_device device;
    char package[64], inf[64], models[96], install[96], services[96];
    char service[64], hardware_id[96], name[128], provider[128], driver_version[96];
    char reason[96];
    struct ndp_file files[NDP_FILES];
    uint8_t seal[32];
    uint32_t effect_count;
    uint8_t ownership_hash[32];
    uint32_t language;
    struct ndp_destination destinations[NDP_FILES];
    uint32_t delete_count, service_delete_count;
    struct ndp_delete deletes[NDP_DELETES];
    struct ndp_service_delete service_deletes[NDP_SERVICE_DELETES];
    char destination_names[NDP_FILES][64];
    uint32_t helper_count;
    struct ndp_helper helpers[NDP_HELPERS];
    uint8_t capture_seal[32];
    /* The length of ownership.ndp, the ledger ownership_hash covers (zero
     * with a zero hash). */
    uint32_t ownership_bytes;
    /* fx-ndis round 17 (lead decision 1): DIRID 1, the folder the INF was
     * installed from (Microsoft "Using Dirids": "SourceDrive:\pathname
     * (the directory from which the INF file was installed)"; Resource Kit
     * appendix C LDID_SRCPATH), as the Win32 path Setup saw ("D:\NET"),
     * ANSI in the manifest's code page, NUL padded. Empty: not recorded (a
     * record converted from v1-v8, or a parse without media); DIRID 1 then
     * has no folder. v9 was never released (no image, main or staging
     * carried it), so the field grows the v9 header in place. */
    char media[NDP_MEDIA];
    /* v10 (fx-ndis round 27, lead decision 5): the device's setup class as
     * the INF names it ([Version] Class and ClassGUID; Microsoft "INF
     * Version Section"), recorded as Windows records the devnode's Class
     * and ClassGUID values: Net for a miniport or child package, the
     * bus INF's own class for a bus package (nvnetbus.inf: "NVIDIA Network
     * Bus Enumerator"; System when the INF names System). ASCII, NUL
     * padded; class_guid in the canonical upper-case registry form. A
     * converted v1-v9 record of a miniport or child package is Net; a
     * converted v9 bus record has no class recorded (both empty: its INF
     * class was not kept by v9). */
    char class_name[NDP_CLASS_NAME];
    char class_guid[NDP_CLASS_GUID];
    struct ndp_origin origin;
    struct ndp_tail tail;
};
/* v9 file layout: the v10 header without class_name and class_guid. */
#define NDP_V9_HEADER_BYTES 14212u
#define NDP_V10_HEADER_BYTES 14284u
#define NDP_V9_PREFIX_BYTES (offsetof(struct ndp_manifest,class_name))
_Static_assert(sizeof(struct ndp_origin)==80,"v9 origin layout");
_Static_assert(sizeof(struct ndp_manifest)==NDP_V10_HEADER_BYTES,"v10 header layout");
_Static_assert(NDP_V9_PREFIX_BYTES+sizeof(struct ndp_origin)+sizeof(struct ndp_tail)==NDP_V9_HEADER_BYTES,"v9 header layout");
_Static_assert(offsetof(struct ndp_manifest,tail)==NDP_V10_HEADER_BYTES-sizeof(struct ndp_tail),"v10 tail header");
/* fx-ndis round 27: a class name (empty, or 1-31 printable ASCII bytes
 * without a backslash: it names a registry key) and a class GUID text
 * (empty, or the canonical upper-case brace form), each NUL padded. */
static inline int ndp_class_name_valid(const char name[NDP_CLASS_NAME])
{
    unsigned n=0;
    while(n<NDP_CLASS_NAME && name[n]) { unsigned char c=(unsigned char)name[n];if(c<0x20 || c>0x7e || c=='\\') return 0;n++; }
    if(n==NDP_CLASS_NAME) return 0;
    for(unsigned i=n;i<NDP_CLASS_NAME;i++) if(name[i]) return 0;
    return 1;
}
/* The Net class, as every miniport and child package records it. */
static inline void ndp_set_net_class(struct ndp_manifest *m)
{
    for(unsigned i=0;i<NDP_CLASS_NAME;i++) m->class_name[i]=i<sizeof(NDP_NET_CLASS)?NDP_NET_CLASS[i]:0;
    for(unsigned i=0;i<NDP_CLASS_GUID;i++) m->class_guid[i]=i<sizeof(NDP_NET_CLASS_GUID)?NDP_NET_CLASS_GUID[i]:0;
}
static inline int ndp_class_guid_valid(const char guid[NDP_CLASS_GUID])
{
    if(!guid[0]) { for(unsigned i=0;i<NDP_CLASS_GUID;i++) if(guid[i]) return 0;return 1; }
    for(unsigned i=0;i<38u;i++) {
        char c=guid[i];
        if(i==0) { if(c!='{') return 0; }
        else if(i==37) { if(c!='}') return 0; }
        else if(i==9 || i==14 || i==19 || i==24) { if(c!='-') return 0; }
        else if(!((c>='0' && c<='9') || (c>='A' && c<='F'))) return 0;
    }
    for(unsigned i=38;i<NDP_CLASS_GUID;i++) if(guid[i]) return 0;
    return 1;
}
#define NDP_TAIL(m) ((const uint8_t *)(m)+sizeof(struct ndp_manifest))
#define NDP_TAIL_MUT(m) ((uint8_t *)(m)+sizeof(struct ndp_manifest))
/* The version whose rules a record follows: its origin's, else 10. */
static inline uint32_t ndp_rules(const struct ndp_manifest *m) { return m->origin.version?m->origin.version:m->version; }
/* fx-ndis round 19 (lead decisions 1 and 2): a destination's full Win32
 * path "X:\\folder\\subdir\\name" in the manifest's code page: a mapped
 * DIRID on the system volume (C:), DIRID 1 the media folder the manifest
 * records (v9; any volume), DIRID -1 its absolute path (any volume). name
 * may be empty (the directory). 0, or -2 (ENOENT: no such folder), -22
 * (EINVAL), -36 (ENAMETOOLONG). Inline and libc-free: the kernel, the
 * installer and the Files dialog share it. */
static inline int ndp_destination_win32(const struct ndp_manifest *m,uint32_t dirid,const char *subdir,const char *name,
                                        char *out,size_t capacity)
{
    if(!m || !subdir || !name || !out || capacity<4) return -22;
    char base[NDP_MEDIA+4];const char *rest=subdir;size_t n=0;
    if(dirid==1) {
        /* The folder the INF was installed from, as SetupAPI and SetupX
         * resolve DIRID 1 (v9 media field). */
        if(ndp_rules(m)<9 || !m->media[0] || !ndp_media_valid(m->media)) return -2;
        while(m->media[n]) { base[n]=m->media[n];n++; }
        base[n]=0;
        while(n>3 && base[n-1]=='\\') base[--n]=0;
    } else if(dirid==NDP_DIRID_ABSOLUTE && ndp_drive_form(subdir)) {
        base[0]=(char)(subdir[0]&~32);base[1]=':';base[2]='\\';base[3]=0;
        rest=subdir[2]?subdir+3:"";
    } else {
        const char *folder=ndp_dirid_folder(dirid);
        if(!folder) return -2;
        base[0]='C';base[1]=':';base[2]='\\';n=3;
        for(;*folder;folder++) { if(n+1>=sizeof(base)) return -36;base[n++]=*folder; }
        base[n]=0;
    }
    if(*rest=='\\' || *rest=='/') rest++;
    const char *parts[3]={base,rest,name};size_t at=0;
    for(unsigned i=0;i<3;i++) if(*parts[i]) {
        if(at && out[at-1]!='\\') { if(at+1>=capacity) return -36;out[at++]='\\'; }
        for(const char *c=parts[i];*c;c++) { if(at+1>=capacity) return -36;out[at++]=*c=='/'?'\\':*c; }
    }
    out[at]=0;return 0;
}
/* Read-only views of a value or effect. Valid while the manifest is. */
struct ndp_value_view { const char *key, *name; uint32_t type, bytes; const uint8_t *data; };
struct ndp_effect_view { uint32_t root, operation, flags, line; const char *inf, *section; struct ndp_value_view value; };
/* The in-place parameter array of a v1-v7 file. */
static inline unsigned ndp_parameter_limit(uint32_t version)
{ return version==1 || version==2?NDP_LEGACY_PARAMS:version>=3 && version<=7?NDP_PARAMS:0; }
/* Legacy (v1-v7) in-place records of a v7-layout file image. */
static inline const struct ndp_parameter *ndp_parameter_at(const struct ndp_manifest_v7 *m,unsigned i)
{
    if(!m || i>=NDP_PARAMS || m->version>7) return NULL;
    return i<NDP_LEGACY_PARAMS?&m->parameters[i]:&m->extra_parameters[i-NDP_LEGACY_PARAMS];
}
static inline struct ndp_parameter *ndp_parameter_mut(struct ndp_manifest_v7 *m,unsigned i)
{
    if(!m || i>=NDP_PARAMS || m->version>7) return NULL;
    return i<NDP_LEGACY_PARAMS?&m->parameters[i]:&m->extra_parameters[i-NDP_LEGACY_PARAMS];
}
/* The exact manifest.ndp length of a (version, size) pair of any version,
 * 0 when they are no valid pair. */
static inline size_t ndp_file_bytes(uint32_t version,uint32_t size)
{
    if(version==1 && size==NDP_V1_BYTES) return NDP_V1_BYTES;
    if(version==2 && size==NDP_V2_BYTES) return NDP_V2_BYTES;
    if(version==3 && size==NDP_V3_BYTES) return NDP_V3_BYTES;
    if(version==4 && size==NDP_V4_BYTES) return NDP_V4_BYTES;
    if(version==5 && size==NDP_V5_BYTES) return NDP_V5_BYTES;
    if(version==6 && size==NDP_V6_BYTES) return NDP_V6_BYTES;
    if(version==7 && size==NDP_V7_BYTES) return NDP_V7_BYTES;
    if(version==8) return size>=NDP_V7_BYTES+sizeof(struct ndp_tail) && size<=NDP_MANIFEST_MAX && !(size&3)?size:0;
    if(version==9) return size>=NDP_V9_HEADER_BYTES && size<=NDP_MANIFEST_MAX-(NDP_V10_HEADER_BYTES-NDP_V9_HEADER_BYTES) &&
                          !(size&3)?size:0;
    /* v11 (round 30) has the v10 header: a v10 file converts in place. */
    return (version==10 || version==11) && size>=sizeof(struct ndp_manifest) && size<=NDP_MANIFEST_MAX && !(size&3)?size:0;
}
/* An in-memory (v11) record length; size is validated independently before
 * any untrusted record is read. */
static inline size_t ndp_manifest_bytes(uint32_t version,uint32_t size)
{ return version==NDP_VERSION?ndp_file_bytes(version,size):0; }
/* A v11 record length (wire, checkpoint, upload). */
static inline int ndp_manifest_extent(size_t bytes)
{ return bytes>=sizeof(struct ndp_manifest) && bytes<=NDP_MANIFEST_MAX && !(bytes&3); }
/* Copy an exact registry-bytes range (the value records and pool). No
 * partial output on invalid extent. */
int ndp_registry_copy(const struct ndp_manifest *,size_t,void *,size_t);
/* An effect's rules (ndp_effect_valid) on a view under a version's rules
 * (values up to NDP_VALUE_MAX from v8). */
int ndp_effect_view_valid(const struct ndp_effect_view *,uint32_t version);
struct ndp_tail_layout {
    const struct ndp_tail *head;
    const struct ndp_value *values;const uint8_t *value_pool;
    const struct ndp_effect *effects;const uint8_t *effect_pool;
    const struct ndp_setup *setups;const uint8_t *setup_pool;   /* v11 */
};
static inline uint32_t ndp_pad4(uint32_t n) { return (n+3u)&~3u; }
/* Bounds of the four tail regions after `head` in room bytes; every
 * multiplication is checked against the room first, so a hostile count
 * cannot wrap. Shared by v9 records and the v8 file reader. */
static inline int ndp_tail_regions(const struct ndp_tail *t,const uint8_t *base,size_t room,uint32_t values,uint32_t effects,
                                   struct ndp_tail_layout *l)
{
    if(values>room/sizeof(struct ndp_value)) return 0;
    room-=(size_t)values*sizeof(struct ndp_value);
    if(t->value_pool>room || (t->value_pool&3)) return 0;
    room-=t->value_pool;
    if(effects>room/sizeof(struct ndp_effect)) return 0;
    room-=(size_t)effects*sizeof(struct ndp_effect);
    if(t->effect_pool>room || (t->effect_pool&3)) return 0;
    room-=t->effect_pool;
    /* v11: the setup records and their pool fill the rest exactly (both
     * zero before v11). */
    if(t->setup_count>room/sizeof(struct ndp_setup)) return 0;
    room-=(size_t)t->setup_count*sizeof(struct ndp_setup);
    if(t->setup_pool!=room || (t->setup_pool&3)) return 0;
    l->head=t;l->values=(const struct ndp_value *)base;
    l->value_pool=(const uint8_t *)(l->values+values);
    l->effects=(const struct ndp_effect *)(l->value_pool+t->value_pool);
    l->effect_pool=(const uint8_t *)(l->effects+effects);
    l->setups=(const struct ndp_setup *)(l->effect_pool+t->effect_pool);
    l->setup_pool=(const uint8_t *)(l->setups+t->setup_count);
    return 1;
}
static inline int ndp_tail_layout(const struct ndp_manifest *m,struct ndp_tail_layout *l)
{
    if(!m || !ndp_manifest_bytes(m->version,m->size)) return 0;
    return ndp_tail_regions(&m->tail,NDP_TAIL(m),m->size-sizeof(*m),m->parameter_count,m->effect_count,l);
}
static inline int ndp_view_of(const struct ndp_value *v,const uint8_t *pool,uint32_t pool_bytes,struct ndp_value_view *out)
{
    if(v->bytes>NDP_VALUE_MAX || v->offset>pool_bytes || v->bytes>pool_bytes-v->offset) return 0;
    out->key=v->key;out->name=v->name;out->type=v->type;out->bytes=v->bytes;out->data=pool+v->offset;
    return 1;
}
static inline int ndp_value_at(const struct ndp_manifest *m,unsigned i,struct ndp_value_view *v)
{
    struct ndp_tail_layout l;
    return m && v && ndp_tail_layout(m,&l) && i<m->parameter_count && ndp_view_of(&l.values[i],l.value_pool,l.head->value_pool,v);
}
static inline int ndp_effect_at(const struct ndp_manifest *m,unsigned i,struct ndp_effect_view *v)
{
    struct ndp_tail_layout l;
    if(!m || !v || !ndp_tail_layout(m,&l) || i>=m->effect_count) return 0;
    const struct ndp_effect *e=&l.effects[i];
    v->root=e->root;v->operation=e->operation;v->flags=e->flags;v->line=e->line;v->inf=e->inf;v->section=e->section;
    return ndp_view_of(&e->value,l.effect_pool,l.head->effect_pool,&v->value);
}
/* v11: a setup record with its text fields (field[0..fields)), valid
 * while the manifest is. 0 when the record's pool range or its field
 * terminators are not exactly as NDP_SETUP_FIELDS requires. */
struct ndp_setup_view {
    uint32_t kind, flags, dirid, line; const char *inf, *section, *subdir, *name;
    const char *field[4]; unsigned fields;
};
static inline int ndp_setup_fields(uint32_t kind,const uint8_t *data,uint32_t bytes,struct ndp_setup_view *v)
{
    unsigned want=NDP_SETUP_FIELDS(kind),count=0;uint32_t start=0;
    if(!want || !bytes || data[bytes-1]) return 0;
    for(uint32_t i=0;i<bytes;i++) if(!data[i]) {
        if(count==want || i-start>=NDP_SETUP_FIELD_MAX) return 0;
        v->field[count++]=(const char *)data+start;start=i+1;
    }
    if(count!=want) return 0;
    v->fields=count;
    return 1;
}
static inline int ndp_setup_at(const struct ndp_manifest *m,unsigned i,struct ndp_setup_view *v)
{
    struct ndp_tail_layout l;
    if(!m || !v || !ndp_tail_layout(m,&l) || i>=l.head->setup_count) return 0;
    const struct ndp_setup *s=&l.setups[i];
    if(s->offset>l.head->setup_pool || s->bytes>l.head->setup_pool-s->offset) return 0;
    v->kind=s->kind;v->flags=s->flags;v->dirid=s->dirid;v->line=s->line;
    v->inf=s->inf;v->section=s->section;v->subdir=s->subdir;v->name=s->name;
    return ndp_setup_fields(s->kind,l.setup_pool+s->offset,s->bytes,v);
}
static inline uint32_t ndp_setup_count(const struct ndp_manifest *m)
{ return m && m->version==NDP_VERSION?m->tail.setup_count:0; }
/* The CoInstallers32 origin bits of helper i (NDP_HELPER_*); a record
 * converted from v7 has NDP_HELPER_REGISTERED. */
static inline uint32_t ndp_helper_phases(const struct ndp_manifest *m,unsigned i)
{
    if(!m || i>=NDP_HELPERS || m->version!=NDP_VERSION) return 0;
    return (m->tail.helper_phases>>(2*i))&3u;
}
/* registry.ndp of a v9 package: the tail's value records and pool. */
static inline size_t ndp_registry_bytes(const struct ndp_manifest *m)
{
    struct ndp_tail_layout l;
    return m && ndp_tail_layout(m,&l)?(size_t)m->parameter_count*sizeof(struct ndp_value)+l.head->value_pool:0;
}
static inline const uint8_t *ndp_registry_tail(const struct ndp_manifest *m)
{ struct ndp_tail_layout l;return m && ndp_tail_layout(m,&l)?(const uint8_t *)l.values:NULL; }
/* The installed files' lengths: manifest.ndp and registry.ndp are the
 * origin's for a converted record, the v9 record's otherwise. */
static inline uint32_t ndp_disk_manifest_bytes(const struct ndp_manifest *m)
{ return m->origin.version?m->origin.manifest_bytes:m->size; }
static inline size_t ndp_disk_registry_bytes(const struct ndp_manifest *m)
{ return m->origin.version?m->origin.registry_bytes:ndp_registry_bytes(m); }
int ndp_component(const char *);
int ndp_relative(const char *);
/* fx-ndis round 12 (lead decision 2): a Windows long name, or a relative
 * path of them, below a DIRID root: every character Windows accepts in a
 * long file name (spaces and ANSI letters included), refusing only what
 * Windows rejects (control characters, " * / : < > ? \ |, a trailing space
 * or dot, the reserved device names CON PRN AUX NUL COM1-9 LPT1-9 with any
 * extension) and what leaves the root (".", "..", empty components). A
 * relative path may start with one backslash (DestinationDirs spelling).
 * At most 63 bytes per component (the record fields). */
int ndp_long_name(const char *);
int ndp_long_relative(const char *);
int ndp_source_relative(const char *);
/* The destination name of files[i]: destination_names[i] when set (v6),
 * else files[i].name. NULL for an index past file_count. */
/* Inline (fx-ndis round 14): Device Manager's UI unit uses it without
 * linking the package reader (the Control Panel host fixtures). */
static inline const char *ndp_destination_name(const struct ndp_manifest *m,unsigned i)
{
    if(!m || i>=m->file_count || i>=NDP_FILES) return NULL;
    return m->destination_names[i][0]?m->destination_names[i]:m->files[i].name;
}
int ndp_manifest_valid(const struct ndp_manifest *);
int ndp_manifest_local_only(const struct ndp_manifest *);
/* fx-ndis round 30 (stage (b)): a component's Ndi\\Interfaces UpperRange
 * (upper true) or LowerRange as the INF wrote it under HKR (the record's
 * "adapter/Ndi\\Interfaces" value), copied NUL terminated; 0 when absent
 * or not a string. */
int ndp_interface_range(const struct ndp_manifest *,int upper,char *out,size_t capacity);
/* NetCfg's binding rule (Microsoft "Specifying Binding Interfaces": "a
 * protocol with a LowerRange of ndis5 binds to all components that have an
 * UpperRange of ndis5"): 1 when an interface of the lower component's
 * UpperRange is in the upper component's LowerRange (comma-separated
 * lists, case-insensitive, blanks around a name ignored); "noupper" and
 * "nolower" never bind. */
int ndp_ranges_bind(const char *lower_upper_range,const char *upper_lower_range);
/* The two records bind: lower an adapter (miniport, child or virtual
 * package), upper a protocol package. */
int ndp_binds(const struct ndp_manifest *lower,const struct ndp_manifest *upper);
/* fx-ndis round 31 (lead decision 3, Intel ANS stage (c)): a NetTrans
 * package's notify object is the helper whose entry is DllGetClassObject
 * (Ndi\\ComponentDll; its class is the record's "adapter/Ndi" ClsID).
 * Returns its helper index, or -1. */
#define NDP_NOTIFY_ENTRY "DllGetClassObject"
/* fx-ndis round 33 (agent D): inline, so the Control Panel's host fixtures
 * that link driver_pack_ui.c without package.c (tests/host/test_devices.py)
 * resolve it. */
static inline int ndp_notify_helper(const struct ndp_manifest *m)
{
    static const char entry[]=NDP_NOTIFY_ENTRY;
    if(!m || m->version!=NDP_VERSION || m->tail.kind!=NDP_KIND_PROTOCOL) return -1;
    for(unsigned i=0;i<m->helper_count && i<NDP_HELPERS;i++) {
        unsigned k=0;
        while(k<sizeof(entry) && m->helpers[i].entry[k]==entry[k]) k++;
        if(k==sizeof(entry)) return (int)i;
    }
    return -1;
}
/* The CLSID string of the notify object ("{8-4-4-4-12}", 39 bytes with
 * the terminator); 0 when the record has none. */
int ndp_notify_clsid(const struct ndp_manifest *, char out[39]);
/* The NetCfg identities Windows assigns at install (NetCfgInstanceId),
 * stable across boots: RFC 9562 version 8 (SHA-256, name-based) UUIDs in
 * StringFromGUID2's form "{...}". An NDIS adapter's from its PCI function
 * (the "\Device\{GUID}" its host publishes, native_ndis.c); a network
 * component's from its package; virtual adapter slot n of a protocol
 * package (a notify object's INetCfgClassSetup::Install takes the next
 * one) from that package, with its driver key number (Control\Class\
 * {4D36E972-...}\NNNN, 0100 + n: above the keys of PCI adapters). */
#define NDP_VIRTUAL_SLOTS 8u
void ndp_adapter_guid(const struct ndp_device *, char out[39]);
void ndp_component_guid(const char *package, char out[39]);
void ndp_virtual_slot(const char *protocol_package, unsigned n, char guid[39], char driver_key[5]);
/* The private views a protocol package's notify object fills (v11 rules):
 * "binding/<adapter GUID>" = Services\<service>\Parameters\Adapters\
 * <adapter GUID> (the per-binding key, round 30 decision 1) and
 * "instance/<virtual GUID>" = a virtual adapter slot's driver key. */
#define NDP_VIEW_BINDING "binding/"
#define NDP_VIEW_INSTANCE "instance/"
/* v5: the package declares an INF-named destination file, a DelFiles entry or
 * a DelService entry: the SYSTEM transaction applies file/service effects.
 * v11: also a RenFiles, UpdateInis or UpdateIniFields entry. */
int ndp_manifest_file_effects(const struct ndp_manifest *);
/* v7: a CoInstallers32 entry point name, as GetProcAddress takes it: 1-63
 * printable ASCII bytes without spaces, commas or quotes. */
int ndp_helper_entry(const char *);
int ndp_registry_path(const char *);
int ndp_effect_valid(const struct ndp_reg_effect *);
/* Bounded MULTI_SZ append, using NT simple-uppercase data comparison. Inputs
 * and output retain ACP bytes/terminators. No output is written on refusal. */
int ndp_multi_append(const uint8_t *,uint32_t,const uint8_t *,uint32_t,uint8_t [NDP_DATA],uint32_t *);
int ndp_multi_remove(const uint8_t *,uint32_t,const char *,uint8_t [NDP_DATA],uint32_t *);
/* v8: the same into out[cap] (cap at most NDP_VALUE_MAX). */
int ndp_multi_append_into(const uint8_t *,uint32_t,const uint8_t *,uint32_t,uint8_t *,uint32_t cap,uint32_t *);
int ndp_multi_remove_into(const uint8_t *,uint32_t,const char *,uint8_t *,uint32_t cap,uint32_t *);
/* Larger ranks win. Zero is no match. A model's trailing compatible IDs
 * always rank below another model's primary hardware ID. */
unsigned ndp_id_rank(const char *, const struct ndp_device *, unsigned compatible);
void ndp_seal(struct ndp_manifest *);
/* The seal of a v1-v8 file image of bytes bytes (SHA-256 of the v1 prefix
 * before the seal, then the file from NDP_V1_BYTES on), as those versions
 * sealed it: fixtures and the historical-record tests. */
void ndp_legacy_seal(void *raw,size_t bytes);
/* Reader is rooted in the installed package, not in the source media. */
typedef int (*ndp_reader)(void *, const char *, uint32_t, void *, size_t, size_t *);
/* fx-ndis round 15 (v9). raw[0..bytes) is a complete manifest.ndp image of
 * any version in a buffer of raw_capacity bytes; a v1-v8 image needs
 * raw_capacity >= NDP_V7_BYTES with every byte past `bytes` zero (the v7
 * layout read with its zero extension). ndp_upgrade_bytes: the length of
 * its v9 record, 0 for an invalid image. ndp_upgrade: 1 and the valid v9
 * record in out[0..capacity) (out must not overlap raw), else 0 with out
 * unspecified. A v9 image is copied and must have a zero origin. */
size_t ndp_upgrade_bytes(const void *raw,size_t bytes,size_t raw_capacity);
int ndp_upgrade(const void *raw,size_t bytes,size_t raw_capacity,struct ndp_manifest *out,size_t capacity);
/* Allocation of a kernel or user-space reader (alloc returns zeroed
 * memory; release takes the allocated length). */
struct ndp_allocator { void *ctx; void *(*alloc)(void *,size_t); void (*release)(void *,void *,size_t); };
/* Read manifest file `name` (exactly its record, nothing after it) and
 * return its v9 record in one allocation of exactly (*out)->size bytes.
 * 0, -EINVAL (no valid manifest), -ENOMEM, -EIO (the reader failed). */
int ndp_load(const char *name,ndp_reader,void *,const struct ndp_allocator *,struct ndp_manifest **out);
int ndp_verify(const struct ndp_manifest *, const struct ndp_device *, ndp_reader, void *);
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
/* v8 builder (user space: the importer, the capture application, tests).
 * Entries own their data (malloc). The field names match struct
 * ndp_parameter so the importer's record code reads them unchanged. */
struct ndp_entry { char key[128], name[64]; uint32_t type, bytes; uint8_t *data; };
struct ndp_entry_effect { uint32_t root, operation, flags, line; char inf[64], section[96]; struct ndp_entry value; };
/* v11: one setup record and its serialized fields (malloc). */
struct ndp_entry_setup { struct ndp_setup record; uint8_t *data; };
struct ndp_build {
    struct ndp_entry *values; unsigned count, cap;
    struct ndp_entry_effect *effects; unsigned effect_count, effect_cap;
    struct ndp_entry_setup *setups; unsigned setup_count, setup_cap;
    uint32_t helper_phases;                 /* NDP_HELPER_* of helper i at bits 2i..2i+1 */
};
/* Set entry index (index==count appends) to a copy of the given value;
 * data may alias the entry's own. 0, -EINVAL, -E2BIG (more than
 * NDP_VALUE_MAX bytes, or the manifest would exceed NDP_MANIFEST_MAX), -ENOMEM. */
int ndp_build_put(struct ndp_build *, unsigned index, const char *key, const char *name, uint32_t type,
                  const uint8_t *data, uint32_t bytes);
void ndp_build_erase(struct ndp_build *, unsigned index);
int ndp_build_effect(struct ndp_build *, const struct ndp_effect_view *);
/* v11: append a setup record (field[0..NDP_SETUP_FIELDS(kind)), each shorter
 * than NDP_SETUP_FIELD_MAX). 0, -EINVAL, -E2BIG, -ENOMEM. */
int ndp_build_setup(struct ndp_build *, const struct ndp_setup_view *);
/* Replace the builder's contents with the values, effects and helper
 * phases of a valid manifest. */
int ndp_build_load(struct ndp_build *, const struct ndp_manifest *);
void ndp_build_free(struct ndp_build *);
static inline void ndp_entry_view(const struct ndp_entry *e, struct ndp_value_view *v)
{ v->key=e->key; v->name=e->name; v->type=e->type; v->bytes=e->bytes; v->data=e->data; }
/* The v9 manifest of header's fixed fields (its counts, origin and tail
 * header are replaced: a built record is always a native v9 one) with the
 * builder's tail: one malloc'ed record of its size, unsealed. 0, -E2BIG
 * past NDP_MANIFEST_MAX, -ENOMEM. */
int ndp_build_finish(const struct ndp_build *, const struct ndp_manifest *header, struct ndp_manifest **out);
/* The same in place: m holds the header and has room for capacity bytes
 * (a struct dp_plan's manifest). 0, -E2BIG when the record exceeds it. */
int ndp_build_finish_into(const struct ndp_build *, struct ndp_manifest *m, size_t capacity);
/* The record length ndp_build_finish would produce. */
size_t ndp_build_bytes(const struct ndp_build *);
/* A malloc'ed copy of a manifest record (size bytes). */
struct ndp_manifest *ndp_manifest_clone(const struct ndp_manifest *);
/* ndp_load with malloc (NULL and *error on refusal). */
struct ndp_manifest *ndp_load_malloc(const char *name,ndp_reader,void *,int *error);
#endif
struct pci_func;
int ndis_package_admit(const char *path, const uint8_t hash[32], const struct pci_func *, const uint8_t qualified_seal[32]);
/* Installed catalogue, with no native takeover. *out: the manifest in a
 * kernel record of its own length (NDP v9), freed with ndis_package_release. */
/* -1 if a precedes b in installed INF enumeration, +1 if b precedes a;
 * 0 on an unavailable/changing catalogue. */
int ndis_package_compare_order(const struct ndp_manifest *a,const struct ndp_manifest *b);
int ndis_package_find(const struct pci_func *,struct ndp_manifest **out,char path[240]);
/* fx-ndis round 26: the installed package of one kind for the function
 * (ndis_package_find: NDP_KIND_MINIPORT). Two packages of the kind for one
 * function are contradictory: none is returned. */
int ndis_package_find_kind(const struct pci_func *,uint32_t kind,struct ndp_manifest **out,char path[240]);
void ndis_package_release(struct ndp_manifest *);
/* fx-ndis round 30 (Intel ANS stage (b)): the installed NDP_KIND_PROTOCOL
 * package that binds the adapter package (ndp_binds), with path its driver
 * image's store path, and the NDP_KIND_VIRTUAL package of the same driver
 * image (NULL when none). 1 when a protocol was found; both records are
 * freed with ndis_package_release. */
int ndis_package_protocol_for(const struct ndp_manifest *adapter,struct ndp_manifest **protocol,char path[240],
                              struct ndp_manifest **virtual_package);
int ndis_package_read_file(const struct ndp_manifest *,unsigned,void *,uint32_t);
/* NdisOpenFile source: a file of the installed package (single component,
 * case-insensitive), else <Windows>\\SYSTEM32\\DRIVERS\\<relative> as Windows
 * opens \\SystemRoot\\System32\\Drivers. Reads [offset, offset+bytes) and
 * reports the size. 0, -ENOENT or -EIO. */
int ndis_package_driver_file(const struct ndp_manifest *,const char *relative,uint32_t offset,
                             void *out,uint32_t bytes,uint32_t *size);
#endif
