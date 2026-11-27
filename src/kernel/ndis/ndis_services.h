/* Process-local NDIS veneers and bounded adapter services. GPL-2.0-only */
#ifndef CIUKI_NDIS_SERVICES_H
#define CIUKI_NDIS_SERVICES_H
#include "miniport.h"
#include "user_memory.h"
#include "configuration.h"
enum ndis_service_operation {
#define ND(name,args,bytes,implemented) NDIS_OP_##name,
#include "ndis_exports.def"
#undef ND
    NDIS_SERVICE_COUNT
};
struct ndis_service_ops {
    void *context;
    unsigned (*pci)(void *,bool write,unsigned offset,void *,unsigned bytes);
    uint32_t (*port)(void *,unsigned base,unsigned bytes,bool release);
    uint32_t (*mmio)(void *,uint32_t physical,unsigned bytes,bool release);
    unsigned (*resources)(void *,void *out,unsigned capacity);
    void (*log)(void *,uint32_t code,const uint32_t *,unsigned count);
    void (*refuse)(void *,const char *driver); /* optional: records a refused control device */
    /* Optional NdisOpenFile source: the package's own files, then the
     * Windows drivers directory. Reads [offset, offset+bytes) of a relative
     * backslash path and reports the file size; -ENOENT when absent. */
    int (*file)(void *,const char *name,uint32_t offset,void *out,uint32_t bytes,uint32_t *size);
};
#define NDIS_FILES 4u
#define NDIS_FILE_LIMIT 32768u /* contents live in the bounded NT pool */
#define NDIS_FILE_NOT_FOUND 0xc001001bu
#define NDIS_ERROR_READING_FILE 0xc001001cu
#define NDIS_ALREADY_MAPPED 0xc001001du
struct ndis_services {
    struct ndis_miniport *miniport;
    struct ndis_service_ops ops;
    uint32_t veneer_base;
    struct { uint32_t handle,maximum,protocol,used;bool live,packet; } pool[16];
    struct { uint32_t address,pool;bool live,packet; } object[64];
    struct { struct mm_pin pin;uint32_t address,bytes,physical;bool live,cached; } shared[16];
    /* Retained immutable package, owned for at least the host's lifetime.
     * Handles reference a bounded prefix of an adapter/ key in this snapshot.
     * A zero length is the implicit adapter root, including an empty package. */
    const struct ndp_manifest *parameters;
    struct { uint32_t handle;uint16_t index,length; } configuration[16];
    struct { uint32_t address,handle; } config_value[32];
    uint32_t resource_list,instance_string;
    struct { uint32_t handle,buffer,bytes;bool mapped; } file[NDIS_FILES];
    bool wrapper_open;
};
int ndis_veneers(void *,uint32_t bytes,uint32_t base,struct ndis_user_export *,unsigned capacity,unsigned *count);
int ndis_services_init(struct ndis_services *,struct ndis_miniport *,const struct ndis_service_ops *,uint32_t veneer_base);
uint32_t ndis_service(struct ndis_services *,uint32_t operation,uint32_t arguments);
#endif
