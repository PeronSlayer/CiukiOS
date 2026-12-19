/* fx-ndis round 14/15 (NDP v8/v9): test access to a manifest's values and
 * effects through the package views. Each call returns a
 * pointer to one of 16 rotating view slots (valid for the next 15 calls);
 * NULL past the end. Tests only (not thread-safe).
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_TEST_NDP_VIEWS_H
#define CIUKI_TEST_NDP_VIEWS_H
#include "../../../src/kernel/ndis/package.h"
static inline const struct ndp_value_view *ndp_value_ref(const struct ndp_manifest *m,unsigned i)
{
    static struct ndp_value_view slot[16];static unsigned next;
    struct ndp_value_view *v=&slot[next++%16];
    return ndp_value_at(m,i,v)?v:0;
}
static inline const struct ndp_effect_view *ndp_effect_ref(const struct ndp_manifest *m,unsigned i)
{
    static struct ndp_effect_view slot[16];static unsigned next;
    struct ndp_effect_view *v=&slot[next++%16];
    return ndp_effect_at(m,i,v)?v:0;
}
/* Tail records in place, for tamper tests. */
static inline struct ndp_value *ndp_test_value_record(struct ndp_manifest *m,unsigned i)
{
    if(i>=m->parameter_count) return 0;
    return (struct ndp_value *)NDP_TAIL_MUT(m)+i;
}
static inline struct ndp_effect *ndp_test_effect_record(struct ndp_manifest *m,unsigned i)
{
    if(i>=m->effect_count) return 0;
    uint8_t *effects=NDP_TAIL_MUT(m)+(size_t)m->parameter_count*sizeof(struct ndp_value)+m->tail.value_pool;
    return (struct ndp_effect *)effects+i;
}
/* The data bytes of a tail record (its pool slot). */
static inline uint8_t *ndp_test_effect_data(struct ndp_manifest *m,unsigned i)
{
    struct ndp_effect *e=ndp_test_effect_record(m,i);
    return e?(uint8_t *)(e-i+m->effect_count)+e->value.offset:0;
}
static inline uint8_t *ndp_test_value_data(struct ndp_manifest *m,unsigned i)
{
    struct ndp_value *v=ndp_test_value_record(m,i);
    return v?(uint8_t *)(v-i+m->parameter_count)+v->offset:0;
}
/* An effect view as the registry plan's record (data within NDP_DATA). */
static inline struct ndp_reg_effect ndp_test_reg_effect(const struct ndp_effect_view *v)
{
    struct ndp_reg_effect e;
    for(unsigned i=0;i<sizeof(e);i++) ((uint8_t *)&e)[i]=0;
    e.root=v->root;e.operation=v->operation;e.flags=v->flags;e.line=v->line;
    for(unsigned i=0;i<sizeof(e.inf) && v->inf[i];i++) e.inf[i]=v->inf[i];
    for(unsigned i=0;i<sizeof(e.section) && v->section[i];i++) e.section[i]=v->section[i];
    for(unsigned i=0;i<sizeof(e.value.key) && v->value.key[i];i++) e.value.key[i]=v->value.key[i];
    for(unsigned i=0;i<sizeof(e.value.name) && v->value.name[i];i++) e.value.name[i]=v->value.name[i];
    e.value.type=v->value.type;e.value.bytes=v->value.bytes<=NDP_DATA?v->value.bytes:NDP_DATA;
    for(unsigned i=0;i<e.value.bytes;i++) e.value.data[i]=v->value.data[i];
    return e;
}
/* Write a plan record's fields back into v8 effect i (same data length). */
static inline void ndp_test_effect_store(struct ndp_manifest *m,unsigned i,const struct ndp_reg_effect *x)
{
    struct ndp_effect *e=ndp_test_effect_record(m,i);uint8_t *data=ndp_test_effect_data(m,i);
    e->root=x->root;e->operation=x->operation;e->flags=x->flags;e->line=x->line;
    for(unsigned k=0;k<sizeof(e->inf);k++) e->inf[k]=x->inf[k];
    for(unsigned k=0;k<sizeof(e->section);k++) e->section[k]=x->section[k];
    for(unsigned k=0;k<sizeof(e->value.key);k++) e->value.key[k]=x->value.key[k];
    for(unsigned k=0;k<sizeof(e->value.name);k++) e->value.name[k]=x->value.name[k];
    e->value.type=x->value.type;
    for(unsigned k=0;k<e->value.bytes && k<x->value.bytes;k++) data[k]=x->value.data[k];
}
/* fx-ndis round 15: a v1-v7 manifest.ndp image (the v7 layout, zero past
 * the version's length) of a v9 record: its fixed fields, values and
 * effects (at most the legacy bounds, data within NDP_DATA), sealed as that
 * version sealed it. Fields the version did not have are dropped. */
static inline void ndp_test_legacy_image(struct ndp_manifest_v7 *out,const struct ndp_manifest *m,uint32_t version)
{
    for(unsigned i=0;i<sizeof(*out);i++) ((uint8_t *)out)[i]=0;
    out->version=version;out->size=version==1?NDP_V1_BYTES:version==2?NDP_V2_BYTES:version==3?NDP_V3_BYTES:
                   version==4?NDP_V4_BYTES:version==5?NDP_V5_BYTES:version==6?NDP_V6_BYTES:NDP_V7_BYTES;
    out->enabled=m->enabled;out->file_count=m->file_count;out->binary=m->binary;out->device=m->device;
#define NDP_TEST_COPY(f) for(unsigned k=0;k<sizeof(out->f);k++) ((uint8_t *)&out->f)[k]=((const uint8_t *)&m->f)[k]
    NDP_TEST_COPY(package);NDP_TEST_COPY(inf);NDP_TEST_COPY(models);NDP_TEST_COPY(install);NDP_TEST_COPY(services);
    NDP_TEST_COPY(service);NDP_TEST_COPY(hardware_id);NDP_TEST_COPY(name);NDP_TEST_COPY(provider);
    NDP_TEST_COPY(driver_version);NDP_TEST_COPY(reason);NDP_TEST_COPY(files);NDP_TEST_COPY(ownership_hash);
    NDP_TEST_COPY(destinations);NDP_TEST_COPY(deletes);NDP_TEST_COPY(service_deletes);NDP_TEST_COPY(destination_names);
    NDP_TEST_COPY(helpers);NDP_TEST_COPY(capture_seal);
#undef NDP_TEST_COPY
    out->language=m->language;out->delete_count=m->delete_count;out->service_delete_count=m->service_delete_count;
    out->helper_count=m->helper_count;
    unsigned values=m->parameter_count,effects=m->effect_count;
    if(values>ndp_parameter_limit(version)) values=ndp_parameter_limit(version);
    if(effects>NDP_EFFECTS) effects=NDP_EFFECTS;
    out->parameter_count=values;out->effect_count=effects;
    for(unsigned i=0;i<values;i++) {
        struct ndp_value_view v;struct ndp_parameter *p=ndp_parameter_mut(out,i);
        if(!ndp_value_at(m,i,&v)) break;
        for(unsigned k=0;k<sizeof(p->key) && v.key[k];k++) p->key[k]=v.key[k];
        for(unsigned k=0;k<sizeof(p->name) && v.name[k];k++) p->name[k]=v.name[k];
        p->type=v.type;p->bytes=v.bytes<=NDP_DATA?v.bytes:NDP_DATA;
        for(unsigned k=0;k<p->bytes;k++) p->data[k]=v.data[k];
    }
    for(unsigned i=0;i<effects;i++) { const struct ndp_effect_view *e=ndp_effect_ref(m,i);if(e) out->effects[i]=ndp_test_reg_effect(e); }
    for(size_t k=out->size;k<sizeof(*out);k++) ((uint8_t *)out)[k]=0;
    ndp_legacy_seal(out,out->size);
}
#if __STDC_HOSTED__
#include <stdlib.h>
/* The v9 record a reader makes of that image (ndp_upgrade): malloc'ed,
 * NULL when the image is refused. */
static inline struct ndp_manifest *ndp_test_legacy(const struct ndp_manifest *m,uint32_t version)
{
    struct ndp_manifest_v7 *image=malloc(sizeof(*image));struct ndp_manifest *out=NULL;
    if(!image) return NULL;
    ndp_test_legacy_image(image,m,version);
    size_t bytes=ndp_upgrade_bytes(image,image->size,sizeof(*image));
    if(bytes && (out=malloc(bytes)) && !ndp_upgrade(image,image->size,sizeof(*image),out,bytes)) { free(out);out=NULL; }
    free(image);return out;
}
/* Whether a reader accepts the v1-v7 file image (it converts). */
static inline int ndp_test_image_valid(const struct ndp_manifest_v7 *image)
{
    size_t n=ndp_upgrade_bytes(image,image->size,sizeof(*image));struct ndp_manifest *m=n?malloc(n):NULL;
    int ok=m && ndp_upgrade(image,image->size,sizeof(*image),m,n);free(m);return ok;
}
/* The same v9 manifest without its last declared effect, in place (m has
 * room for capacity bytes). */
static inline int ndp_test_drop_effect(struct ndp_manifest *m,size_t capacity)
{
    struct ndp_build b={0};int e=ndp_build_load(&b,m);
    if(!e && b.effect_count) { b.effect_count--;free(b.effects[b.effect_count].value.data); }
    if(!e) e=ndp_build_finish_into(&b,m,capacity);
    ndp_build_free(&b);return e;
}
#endif
/* Tamper tests change a stored byte in place (the record is the caller's). */
static inline uint8_t *ndp_test_bytes(const uint8_t *p) { return (uint8_t *)(uintptr_t)p; }
#endif
