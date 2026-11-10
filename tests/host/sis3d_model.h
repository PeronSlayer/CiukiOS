/* Independent MMIO model, shared by host qualification and GL replay. GPL-2.0-only. */
#ifndef SIS3D_MODEL_H
#define SIS3D_MODEL_H
#include "../../src/kernel/drivers/video/sis/sis3d.h"
struct sis3d_model {
    struct sis3d_device device;
    struct sis_engine engine;
    uint32_t regs[0x10000/4];
    uint8_t *vram;
    uint64_t clock, writes, memory_writes, fragments, draws, blits;
    unsigned credits, reads, locks;
    uint8_t module;
    unsigned color_bias; /* fx-trust-hw: red levels added to 3D fragments (numeric only) */
    bool dead, full, stuck, busy, hang_after_fire, bad_restore, drop, corrupt_guard, affine;
};
extern struct sis3d_model sis_model;
void sis_model_init(unsigned, unsigned);
void sis_model_destroy(void);
void sis_model_resources(struct render3d_service *,unsigned,unsigned,bool,bool);
void *sis_model_alloc(void *,size_t);
void sis_model_free(void *,void *);
uint64_t sis_model_now(void *);
#endif
