/* Included after each complete original normal/Pro client unit by the host
 * recipe only. Inspect private ownership and inject one deferred-DRI refusal
 * without adding a test interface to production. SPDX-License-Identifier: MIT */
#undef NDEBUG /* the original client recipe defines it; host oracles must execute */
#include <assert.h>
static bool (*release_test_original)(void *,struct chrome_dri_release *);
static bool release_test_once(void *ctx,struct chrome_dri_release *r)
{
    assert(CX_current && r==CX_current->dri_release && r->id==CX_current->dri_id);
    CX_current->transport.release_dri=release_test_original;
    return false;
}
void CX_PREFIX(test_refuse_dri_once)(struct chrome_xvmc_connection *d)
{
    assert(d && d->dri_context && d->dri_release);
    release_test_original=d->transport.release_dri;
    d->transport.release_dri=release_test_once;
}
void CX_PREFIX(test_release_pending)(struct chrome_xvmc_connection *d,bool dri)
{
    ViaXvMCContext *p=d->context.privData;
    assert(p && !p->xl && !d->bos && d->fd_refs==1 && d->connection_refs==1);
    if(dri) {
        assert(p->resources==context_drmContext && d->dri_context && d->dri_release);
        assert(d->context_count==1 && d->maps==3 && d->map_mask==7);
    } else {
        assert(p->resources==context_fd && !d->dri_context && !d->dri_release);
        assert(!d->context_count && !d->maps && !d->map_mask);
    }
}
