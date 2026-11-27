/* SPDX-License-Identifier: MIT
 * fx-mesanv: private copied control record between the complete Mesa 7.11.2
 * nouveau_vieux driver (libdrm 2.4.33 libdrm_nouveau, nouveau DRM 0.0.16)
 * and the kernel's nouveau DRM. The Linux nouveau ioctl records are copied
 * verbatim; the pointer-bearing GEM_PUSHBUF record travels flattened (its
 * buffers, push and relocs arrays follow it in that order, so every record
 * is naturally aligned; the three user pointers are zero on the wire). BO contents never cross through a client mapping:
 * BO_WRITE/BO_READ copy bounded ranges of one GEM object. */
#ifndef CM_NOUVEAU_WIRE_H
#define CM_NOUVEAU_WIRE_H
#include <stdint.h>
#include "nouveau_drm.h"
#define CM_NOUVEAU_DRIVER_ID 10u
#define CM_NOUVEAU_WIRE_VERSION 1u
/* DRM_NOUVEAU_* command indices (0x00-0x06, 0x40-0x44) travel unchanged.
 * Core DRM GEM ioctls and the CiukiOS data path use private indices. */
#define CM_NOUVEAU_GEM_CLOSE 0x80u /* struct drm_gem_close */
#define CM_NOUVEAU_GEM_FLINK 0x81u /* struct drm_gem_flink */
#define CM_NOUVEAU_GEM_OPEN 0x82u  /* struct drm_gem_open */
#define CM_NOUVEAU_BO_WRITE 0x90u  /* struct cm_nouveau_bo_range + bytes */
#define CM_NOUVEAU_BO_READ 0x91u   /* struct cm_nouveau_bo_range, data returned after it */
/* DRI2 swap: the X server's DRI2SwapBuffers. The kernel copies the client's
 * back buffer to its leased scanout with the nouveau DDX copy sequence. */
#define CM_NOUVEAU_SWAP 0xa0u
/* DRI2 buffers the kernel creates at OPEN (one per attachment) and exposes
 * by flink name, as the X server's DRI2GetBuffers reply does. */
#define CM_NOUVEAU_NAME_FRONT 1u
#define CM_NOUVEAU_NAME_BACK 2u
#define CM_NOUVEAU_NAME_DEPTH 3u
#define CM_NOUVEAU_RANGE_BYTES 65536u
#define CM_NOUVEAU_WIRE_LIMIT 327680u
struct cm_nouveau_wire {
    uint32_t version;
    uint32_t command;
    uint32_t bytes; /* payload bytes after this header */
    uint32_t reserved;
};
struct cm_nouveau_bo_range {
    uint32_t handle;
    uint32_t offset;
    uint32_t bytes;
    uint32_t reserved;
};
/* fx-q3cpu round 5: what the adapter (nouveau.c) hands its wire encoder
 * (wire.c) for every command: the record (the header, then the Linux ioctl
 * record, GEM_PUSHBUF with its own three user pointers, or a BO range) and
 * the bytes BO_WRITE sends or BO_READ receives. In a 32-bit address space
 * the encoder sends a CIUKI_DRM_CONTROL_REF naming both (the kernel copies
 * the record once and writes its reply back; the pointers and the data are
 * copied by the kernel's nouveau port itself); a 64-bit host model sends
 * the flattened CONTROL record described above. */
struct cm_nouveau_request {
    struct cm_nouveau_wire *record;
    void *data;
    uint32_t data_bytes;
};
_Static_assert(sizeof(struct drm_nouveau_gem_pushbuf)==64, "GEM_PUSHBUF record (nouveau DRM 0.0.16)");
_Static_assert(sizeof(struct drm_nouveau_gem_pushbuf_bo)==40, "GEM_PUSHBUF buffer record");
_Static_assert(sizeof(struct drm_nouveau_gem_pushbuf_reloc)==28, "GEM_PUSHBUF reloc record");
_Static_assert(sizeof(struct drm_nouveau_gem_pushbuf_push)==24, "GEM_PUSHBUF push record");
_Static_assert(sizeof(struct drm_nouveau_channel_alloc)==88, "CHANNEL_ALLOC record");
_Static_assert(sizeof(struct drm_nouveau_gem_new)==48, "GEM_NEW record");
#endif
