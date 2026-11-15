/* Bridge-first coordinator over L2's durable receipts, not fat_rename.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include "fat.h"
#include "native_migration.h"

static int checkpoint(struct nl_journal *j,unsigned state,unsigned direction,const uint8_t *digest)
{
    uint8_t p[512]; memcpy(p,j->checkpoint,512);
    uint64_t sequence=nl_get64(p+16); if(sequence==UINT64_MAX) return -EOVERFLOW;
    nl_put64(p+16,sequence+1); fs_wr32(p+72,state); fs_wr32(p+76,direction);
    if(digest) memcpy(p+168,digest,32);
    int e=nl_seal(NL_CHECKPOINT,p,512);
    return e?e:nl_checkpoint_publish(j,p);
}
static int select_checkpoint(struct nl_journal *j,unsigned layout)
{
    unsigned admitted;
    if(!nl_admission(j,&admitted)) return admitted==layout?0:-FS_EUCLEAN;
    uint8_t p[512]; memcpy(p,j->selector,512);
    uint64_t sequence=nl_get64(p+16),generation=nl_get64(j->checkpoint+40);
    if(sequence==UINT64_MAX) return -EOVERFLOW;
    nl_put64(p+16,sequence+1);
    if(generation!=nl_get64(p+40)) nl_put64(p+88,nl_get64(p+40));
    if(fs_rd32(j->checkpoint+72)==NL_FINALIZED) nl_put64(p+88,0);
    memcpy(p+24,j->checkpoint+24,24);
    fs_wr32(p+64,layout); memcpy(p+72,j->checkpoint+72,8);
    nl_put64(p+80,nl_get64(j->checkpoint+16));
    memcpy(p+96,j->checkpoint+168,32); memcpy(p+128,j->checkpoint+104,32);
    int e=nl_seal(NL_SELECTOR,p,512);
    return e?e:nl_publish(j,p);
}
static int start(struct nl_journal *j,const struct nl_migration_request *request)
{
    uint8_t p[512]; memcpy(p,j->checkpoint,512);
    uint64_t sequence=nl_get64(p+16),generation=nl_get64(p+40);
    if(sequence==UINT64_MAX || generation==UINT64_MAX) return -EOVERFLOW;
    nl_put64(p+16,sequence+1); nl_put64(p+40,generation+1);
    /* Nonzero transaction derived from the authenticated plan, not a clock.
     * Full plan digest is retained and compared independently below. */
    uint64_t transaction=nl_get64(request->plan); if(!transaction) transaction=1;
    nl_put64(p+32,transaction); memcpy(p+104,request->plan,32);
    fs_wr32(p+72,NL_PREPARED); fs_wr32(p+76,1);
    int e=nl_seal(NL_CHECKPOINT,p,512);
    return e?e:nl_checkpoint_publish(j,p);
}
static int operation(struct nl_journal *j,const struct nl_migration_ops *ops,unsigned ordinal,bool inverse)
{
    uint8_t *p=fs_contig_alloc(NL_INTENT_BYTES),*forward=0;
    if(!p) return -FS_ENOMEM;
    int e=0; memset(p,0,NL_INTENT_BYTES);
    if(inverse) {
        forward=fs_contig_alloc(NL_INTENT_BYTES);
        if(!forward) e=-FS_ENOMEM;
        if(!e) e=j->io.read(j->io.ctx,NL_LOG0,(uint64_t)ordinal*NL_INTENT_BYTES,forward,NL_INTENT_BYTES);
        if(!e) e=nl_validate(NL_INTENT,forward,NL_INTENT_BYTES,j->io.volume);
        if(!e && nl_get64(forward+120)) e=-FS_EUCLEAN;
    }
    uint64_t sequence=nl_get64(j->checkpoint+88);
    if(!e && sequence==UINT64_MAX) e=-EOVERFLOW;
    if(!e) {
        nl_put64(p+16,sequence+1); memcpy(p+24,j->checkpoint+24,24);
        nl_put64(p+120,inverse?nl_get64(forward+16):0);
        e=ops->prepare(ops->ctx,ordinal,forward,p);
    }
    if(!e) {
        /* Preparation may copy a retained body. Reassert the fresh envelope
         * and original forward reference before sealing either direction. */
        nl_put64(p+16,sequence+1); memcpy(p+24,j->checkpoint+24,24);
        nl_put64(p+120,inverse?nl_get64(forward+16):0);
        e=nl_seal(NL_INTENT,p,NL_INTENT_BYTES);
    }
    if(!e) e=nl_arm(j,p);
    if(!e) e=nl_replay(j);
    if(forward) fs_contig_free(forward,NL_INTENT_BYTES);
    fs_contig_free(p,NL_INTENT_BYTES); return e;
}
int nl_migration_step(struct nl_journal *j,const struct nl_migration_ops *ops,enum nl_migration_action action)
{
    if(!j || !j->opened || j->poisoned) return -FS_EROFS;
    if(!ops || !ops->authorize || !ops->enter || !ops->prepare || !ops->bundle ||
       !ops->finalize || (unsigned)action>NL_FINALIZE) return -FS_EINVAL;
    struct nl_migration_request request={0}; unsigned total=0;
    int e=ops->authorize(ops->ctx,action,&request,&total); if(e) return e;
    if(!total || total>NL_LOG_MAX/2 || j->io.log_capacity<2*total) return -FS_ENOSPC;
    if(request.volume!=j->io.volume || memcmp(request.bridge,j->io.bridge_sha256,32) ||
       memcmp(request.recovery,j->io.recovery_sha256,32)) return -ESTALE;
    unsigned state=fs_rd32(j->checkpoint+72);
    bool retained=fs_rd32(j->checkpoint+100) || nl_get64(j->selector+88) ||
        nl_get64(j->checkpoint+40)>nl_get64(j->selector+40);
    if((state>=NL_PREPARED || retained) && memcmp(request.plan,j->checkpoint+104,32)) return -ESTALE;
    e=ops->enter(ops->ctx,(enum nl_state)state); if(e) return e;
    struct nl_migration_request drained={0}; unsigned drained_total=0;
    e=ops->authorize(ops->ctx,action,&drained,&drained_total); if(e) return e;
    if(drained_total!=total || (e=nl_migration_match(&request,&drained))) return e?e:-ESTALE;
    /* Even a rollback first settles the one durable immutable intent. */
    if((e=nl_replay(j))) return e;
    unsigned count=fs_rd32(j->checkpoint+100),inverse=fs_rd32(j->checkpoint+96);
    if(inverse>count || count-inverse>total || inverse>count-inverse) return -FS_EUCLEAN;
    unsigned forward=count-inverse;
    if(state==NL_FINALIZED) {
        if(action!=NL_FINALIZE) return -EPERM;
        if((e=select_checkpoint(j,fs_rd32(j->selector+64)))) return e;
        return ops->finalize(ops->ctx);
    }
    if(action==NL_ROLLBACK && state>=NL_PREPARED && state<=NL_CONFIRMED_NEW)
        return (e=checkpoint(j,NL_ROLLBACK_REQUESTED,2,0))?e:1;
    if(action==NL_FINALIZE) {
        if(state!=NL_CONFIRMED_NEW && !(state==NL_OLD && retained)) return -EPERM;
        if((e=select_checkpoint(j,state==NL_OLD?0:1))) return e;
        return (e=checkpoint(j,NL_FINALIZED,0,0))?e:1;
    }
    if(state==NL_OLD) {
        if(action==NL_ROLLBACK) return select_checkpoint(j,0);
        if(retained) return -EPERM;
        if(action!=NL_MIGRATE) return -EPERM;
        return (e=checkpoint(j,NL_BRIDGE_STAGED,0,0))?e:1;
    }
    if(state==NL_BRIDGE_STAGED) {
        if(action!=NL_MIGRATE) return -EPERM;
        /* A confirmed, selected legacy bridge must precede any reservation. */
        if((e=select_checkpoint(j,0))) return e;
        return (e=start(j,&request))?e:1;
    }
    if(state==NL_PREPARED || state==NL_MOVING) {
        if(action!=NL_MIGRATE || inverse) return -EPERM;
        if(forward<total) return (e=operation(j,ops,forward,false))?e:1;
        uint8_t digest[32]; if((e=ops->bundle(ops->ctx,1,j->checkpoint,digest))) return e;
        return (e=checkpoint(j,NL_METADATA_READY,1,digest))?e:1;
    }
    if(state==NL_METADATA_READY) {
        if(action!=NL_MIGRATE) return -EPERM;
        return (e=checkpoint(j,NL_TRIAL_NEW,0,0))?e:1;
    }
    if(state==NL_TRIAL_NEW || state==NL_CONFIRMED_NEW) {
        if((e=select_checkpoint(j,1))) return e;
        if(action==NL_CONFIRM && state==NL_TRIAL_NEW)
            return (e=checkpoint(j,NL_CONFIRMED_NEW,0,0))?e:1;
        return action==NL_MIGRATE || action==NL_CONFIRM?0:-EPERM;
    }
    if(state==NL_ROLLBACK_REQUESTED) {
        if(action!=NL_ROLLBACK) return -EPERM;
        return (e=checkpoint(j,NL_ROLLING_BACK,2,0))?e:1;
    }
    if(state==NL_ROLLING_BACK) {
        if(action!=NL_ROLLBACK) return -EPERM;
        if(inverse<forward) return (e=operation(j,ops,forward-inverse-1,true))?e:1;
        uint8_t digest[32]; if((e=ops->bundle(ops->ctx,0,j->checkpoint,digest))) return e;
        return (e=checkpoint(j,NL_OLD,0,digest))?e:1;
    }
    return -FS_EUCLEAN;
}
