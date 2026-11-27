/* Offline construction only. No boot caller, binding or layout selection.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include "security_policy.h"
#include "owner.h"
int policy_native_prepare(struct policy_volume *staging,uint64_t id,uint64_t mount,struct owner_store *owners)
{
    if(!staging || staging->ready || !owners || owners->volume!=id) return -EINVAL;
    /* Caller supplies an unbound staging volume under namespace exclusion. */
    int e=policy_init(staging,id,mount,false,false,false,owners); if(e) return e;
    staging->ready=false; staging->system=true; staging->native_layout=true; staging->count=1;
    memset(staging->rules,0,sizeof(staging->rules)); staging->rules[0].kind=POLICY_ROOT;
    static const struct { const char *path; enum policy_kind kind; } rules[]={
#include "native_policy.inc"
    };
    for(unsigned i=0;i<sizeof(rules)/sizeof(*rules);i++) {
        e=policy_rule_add(staging,rules[i].path,rules[i].kind);
        if(e) { staging->count=0; return e; }
    }
    return 0; /* ready deliberately remains false; semantic rules are L3. */
}
