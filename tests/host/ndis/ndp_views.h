/* fx-ndis round 14 (NDP v8): test access to a manifest's values and
 * effects of any version through the package views. Each call returns a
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
/* v8 tail records in place, for tamper tests (NULL for v1-v7). */
static inline struct ndp_value *ndp_test_value_record(struct ndp_manifest *m,unsigned i)
{
    if(m->version<8 || i>=m->parameter_count) return 0;
    return (struct ndp_value *)(NDP_TAIL_MUT(m)+sizeof(struct ndp_tail))+i;
}
static inline struct ndp_effect *ndp_test_effect_record(struct ndp_manifest *m,unsigned i)
{
    if(m->version<8 || i>=m->effect_count) return 0;
    const struct ndp_tail *t=(const struct ndp_tail *)NDP_TAIL(m);
    uint8_t *effects=NDP_TAIL_MUT(m)+sizeof(*t)+(size_t)m->parameter_count*sizeof(struct ndp_value)+t->value_pool;
    return (struct ndp_effect *)effects+i;
}
/* The data bytes of a v8 tail record (its pool slot). */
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
/* A v1-v7 in-place record (into a v7-sized struct) of a manifest of any
 * version: the header, values and effects copied into the in-place arrays
 * (at most their legacy bounds, data within NDP_DATA). Unsealed. */
static inline void ndp_test_legacy(struct ndp_manifest *out,const struct ndp_manifest *m,uint32_t version)
{
    struct ndp_manifest header=*m;   /* v7 struct: m's fixed fields */
    unsigned values=m->parameter_count,effects=m->effect_count;
    for(unsigned i=0;i<sizeof(header.parameters);i++) ((uint8_t *)header.parameters)[i]=0;
    for(unsigned i=0;i<sizeof(header.extra_parameters);i++) ((uint8_t *)header.extra_parameters)[i]=0;
    for(unsigned i=0;i<sizeof(header.effects);i++) ((uint8_t *)header.effects)[i]=0;
    header.version=version;header.size=version==1?NDP_V1_BYTES:version==2?NDP_V2_BYTES:version==3?NDP_V3_BYTES:
                   version==4?NDP_V4_BYTES:version==5?NDP_V5_BYTES:version==6?NDP_V6_BYTES:NDP_V7_BYTES;
    if(values>ndp_parameter_limit(version)) values=ndp_parameter_limit(version);
    if(effects>NDP_EFFECTS) effects=NDP_EFFECTS;
    header.parameter_count=values;header.effect_count=effects;
    for(unsigned i=0;i<values;i++) {
        struct ndp_value_view v;struct ndp_parameter *p=ndp_parameter_mut(&header,i);
        if(!ndp_value_at(m,i,&v)) break;
        for(unsigned k=0;k<sizeof(p->key) && v.key[k];k++) p->key[k]=v.key[k];
        for(unsigned k=0;k<sizeof(p->name) && v.name[k];k++) p->name[k]=v.name[k];
        p->type=v.type;p->bytes=v.bytes<=NDP_DATA?v.bytes:NDP_DATA;
        for(unsigned k=0;k<p->bytes;k++) p->data[k]=v.data[k];
    }
    for(unsigned i=0;i<effects;i++) { const struct ndp_effect_view *e=ndp_effect_ref(m,i);if(e) header.effects[i]=ndp_test_reg_effect(e); }
    *out=header;
}
#if __STDC_HOSTED__
#include <stdlib.h>
/* The same v8 manifest without its last declared effect, in place (m has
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
