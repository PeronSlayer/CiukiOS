/* Private installed-package format, shared by the importer and NDIS gate.
 * Never an enable/qualification authority. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_PACKAGE_H
#define CIUKI_NDIS_PACKAGE_H
#include <stdint.h>
#include <stddef.h>
#define NDP_VERSION 7u
#define NDP_V1_BYTES 48088u
#define NDP_V2_BYTES 108796u
#define NDP_V3_BYTES 152572u
#define NDP_V4_BYTES 152576u
#define NDP_V5_BYTES 159432u
#define NDP_V6_BYTES 161480u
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
#define NDP_DISABLED "Installed disabled. Enable in Device Manager to start."
#define NDP_QUALIFIED "INF selected; functional bring-up required. Native driver keeps priority."
struct ndp_device {
    uint32_t bus, slot, function, vendor, device, sub_vendor, sub_device, revision;
};
struct ndp_file {
    char name[64];
    uint32_t bytes;
    uint8_t hash[32];
};
enum ndp_type { NDP_NONE=0, NDP_STRING=1, NDP_EXPAND_STRING=2, NDP_BINARY=3, NDP_DWORD=4,
                NDP_DWORD_BIG_ENDIAN=5, NDP_MULTI_STRING=7, NDP_QWORD=11 };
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
    /* Numeric INF types are a 16-bit high word. REG_LINK (6) needs real
     * link creation/resolution, not an opaque value masquerading as a link. */
    if(type!=NDP_MULTI_STRING) return type>=8 && type<=UINT16_MAX;
    if(bytes<2 || data[bytes-1] || data[bytes-2]) return 0;
    if(bytes==2) return !data[0];
    if(!data[0]) return 0;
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
/* INF DelFiles flags (Microsoft INF DelFiles directive). */
#define NDP_DELFLG_IN_USE 0x00001u
#define NDP_DELFLG_IN_USE1 0x10000u
#define NDP_DELFLG_KNOWN 0x10001u
/* DelService flags (Microsoft INF DelService directive). */
#define NDP_SPSVCINST_DELETEEVENTLOGENTRY 0x0004u
#define NDP_SPSVCINST_STOPSERVICE 0x0200u
/* The destination DIRIDs CiukiOS maps, below the Windows folder: 10 the
 * Windows directory, 11 SYSTEM (Windows 98's system directory), 12
 * SYSTEM32\\DRIVERS (where Windows 98 keeps WDM drivers; lead decision,
 * round 10), 17 INF, 18 HELP, 20 FONTS. NULL for any other DIRID. */
static inline const char *ndp_dirid_folder(uint32_t dirid)
{
    return dirid==10?"":dirid==11?"SYSTEM":dirid==12?"SYSTEM32\\DRIVERS":dirid==17?"INF":dirid==18?"HELP":dirid==20?"FONTS":0;
}
static inline int ndp_dirid_known(uint32_t dirid) { return ndp_dirid_folder(dirid)!=0; }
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
struct ndp_manifest {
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
};
_Static_assert(sizeof(struct ndp_device)==32,"package device layout");
_Static_assert(sizeof(struct ndp_file)==100,"package file layout");
_Static_assert(sizeof(struct ndp_parameter)==456,"package parameter layout");
_Static_assert(offsetof(struct ndp_manifest,seal)==48056,"package seal offset");
_Static_assert(sizeof(struct ndp_reg_effect)==632,"package effect layout");
_Static_assert(offsetof(struct ndp_manifest,effect_count)==NDP_V1_BYTES,"v1 prefix layout");
_Static_assert(offsetof(struct ndp_manifest,extra_parameters)==NDP_V2_BYTES,"v2 prefix layout");
_Static_assert(offsetof(struct ndp_manifest,language)==NDP_V3_BYTES,"v3 prefix layout");
_Static_assert(offsetof(struct ndp_manifest,destinations)==NDP_V4_BYTES,"v4 prefix layout");
_Static_assert(sizeof(struct ndp_destination)==72 && sizeof(struct ndp_delete)==136 &&
               sizeof(struct ndp_service_delete)==148,"v5 file effect layout");
_Static_assert(offsetof(struct ndp_manifest,destination_names)==NDP_V5_BYTES,"v5 prefix layout");
_Static_assert(offsetof(struct ndp_manifest,helper_count)==NDP_V6_BYTES,"v6 prefix layout");
_Static_assert(sizeof(struct ndp_helper)==68,"v7 helper layout");
_Static_assert(sizeof(struct ndp_manifest)==162060,"package manifest layout");
static inline unsigned ndp_parameter_limit(uint32_t version)
{ return version==1 || version==2?NDP_LEGACY_PARAMS:version>=3 && version<=NDP_VERSION?NDP_PARAMS:0; }
static inline const struct ndp_parameter *ndp_parameter_at(const struct ndp_manifest *m,unsigned i)
{
    if(!m || i>=NDP_PARAMS) return NULL;
    return i<NDP_LEGACY_PARAMS?&m->parameters[i]:&m->extra_parameters[i-NDP_LEGACY_PARAMS];
}
static inline struct ndp_parameter *ndp_parameter_mut(struct ndp_manifest *m,unsigned i)
{
    if(!m || i>=NDP_PARAMS) return NULL;
    return i<NDP_LEGACY_PARAMS?&m->parameters[i]:&m->extra_parameters[i-NDP_LEGACY_PARAMS];
}
static inline int ndp_manifest_extent(size_t bytes)
{ return bytes==NDP_V1_BYTES || bytes==NDP_V2_BYTES || bytes==NDP_V3_BYTES || bytes==NDP_V4_BYTES || bytes==NDP_V5_BYTES ||
         bytes==NDP_V6_BYTES || bytes==sizeof(struct ndp_manifest); }
static inline size_t ndp_registry_head_bytes(const struct ndp_manifest *m)
{ return (m->parameter_count<NDP_LEGACY_PARAMS?m->parameter_count:NDP_LEGACY_PARAMS)*sizeof(struct ndp_parameter); }
/* Copy an exact logical registry-file range. No allocation or partial output
 * on invalid count/extent. A slice may cross the v3 physical record split. */
int ndp_registry_copy(const struct ndp_manifest *,size_t,void *,size_t);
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
/* The destination name of files[i]: destination_names[i] when set (v6),
 * else files[i].name. NULL for an index past file_count. */
const char *ndp_destination_name(const struct ndp_manifest *,unsigned);
int ndp_manifest_valid(const struct ndp_manifest *);
int ndp_manifest_local_only(const struct ndp_manifest *);
/* v5: the package declares an INF-named destination file, a DelFiles entry or
 * a DelService entry: the SYSTEM transaction applies file/service effects. */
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
/* Size is validated independently before any untrusted record is read. */
size_t ndp_manifest_bytes(uint32_t version, uint32_t size);
/* Larger ranks win. Zero is no match. A model's trailing compatible IDs
 * always rank below another model's primary hardware ID. */
unsigned ndp_id_rank(const char *, const struct ndp_device *, unsigned compatible);
void ndp_seal(struct ndp_manifest *);
/* Reader is rooted in the installed package, not in the source media. */
typedef int (*ndp_reader)(void *, const char *, uint32_t, void *, size_t, size_t *);
int ndp_read_manifest(struct ndp_manifest *, const char *, ndp_reader, void *);
int ndp_verify(const struct ndp_manifest *, const struct ndp_device *, ndp_reader, void *);
struct pci_func;
int ndis_package_admit(const char *path, const uint8_t hash[32], const struct pci_func *, const uint8_t qualified_seal[32]);
/* Installed catalogue, with no native takeover. Caller owns manifest storage. */
int ndis_package_find(const struct pci_func *,struct ndp_manifest *,char path[240]);
int ndis_package_read_file(const struct ndp_manifest *,unsigned,void *,uint32_t);
/* NdisOpenFile source: a file of the installed package (single component,
 * case-insensitive), else <Windows>\\SYSTEM32\\DRIVERS\\<relative> as Windows
 * opens \\SystemRoot\\System32\\Drivers. Reads [offset, offset+bytes) and
 * reports the size. 0, -ENOENT or -EIO. */
int ndis_package_driver_file(const struct ndp_manifest *,const char *relative,uint32_t offset,
                             void *out,uint32_t bytes,uint32_t *size);
#endif
