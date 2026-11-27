/* Private installed-package format, shared by the importer and NDIS gate.
 * Never an enable/qualification authority. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_PACKAGE_H
#define CIUKI_NDIS_PACKAGE_H
#include <stdint.h>
#include <stddef.h>
#define NDP_VERSION 4u
#define NDP_V1_BYTES 48088u
#define NDP_V2_BYTES 108796u
#define NDP_V3_BYTES 152572u
#define NDP_EFFECTS 96u
#define NDP_FILES 32u
#define NDP_LEGACY_PARAMS 96u
#define NDP_PARAMS 192u
#define NDP_DATA 256u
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
struct ndp_manifest {
    uint32_t version, size, enabled, file_count, parameter_count, binary;
    struct ndp_device device;
    char package[64], inf[64], models[96], install[96], services[96];
    char service[64], hardware_id[96], name[128], provider[128], driver_version[96];
    char reason[96];
    struct ndp_file files[NDP_FILES];
    /* Relative HKR views: adapter/, service/ and eventlog/. */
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
};
_Static_assert(sizeof(struct ndp_device)==32,"package device layout");
_Static_assert(sizeof(struct ndp_file)==100,"package file layout");
_Static_assert(sizeof(struct ndp_parameter)==456,"package parameter layout");
_Static_assert(offsetof(struct ndp_manifest,seal)==48056,"package seal offset");
_Static_assert(sizeof(struct ndp_reg_effect)==632,"package effect layout");
_Static_assert(offsetof(struct ndp_manifest,effect_count)==NDP_V1_BYTES,"v1 prefix layout");
_Static_assert(offsetof(struct ndp_manifest,extra_parameters)==NDP_V2_BYTES,"v2 prefix layout");
_Static_assert(offsetof(struct ndp_manifest,language)==NDP_V3_BYTES,"v3 prefix layout");
_Static_assert(sizeof(struct ndp_manifest)==152576,"package manifest layout");
static inline unsigned ndp_parameter_limit(uint32_t version)
{ return version==1 || version==2?NDP_LEGACY_PARAMS:version==3 || version==NDP_VERSION?NDP_PARAMS:0; }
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
{ return bytes==NDP_V1_BYTES || bytes==NDP_V2_BYTES || bytes==NDP_V3_BYTES || bytes==sizeof(struct ndp_manifest); }
static inline size_t ndp_registry_head_bytes(const struct ndp_manifest *m)
{ return (m->parameter_count<NDP_LEGACY_PARAMS?m->parameter_count:NDP_LEGACY_PARAMS)*sizeof(struct ndp_parameter); }
/* Copy an exact logical registry-file range. No allocation or partial output
 * on invalid count/extent. A slice may cross the v3 physical record split. */
int ndp_registry_copy(const struct ndp_manifest *,size_t,void *,size_t);
int ndp_component(const char *);
int ndp_relative(const char *);
int ndp_manifest_valid(const struct ndp_manifest *);
int ndp_manifest_local_only(const struct ndp_manifest *);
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
