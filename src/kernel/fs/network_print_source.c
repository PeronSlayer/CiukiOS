/* Native read-only Point and Print source descriptors. SPDX-License-Identifier: MIT */
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/security.h>
#include <ciuki/signal.h>
#include "network_runtime.h"
#include "network_native.h"
#include "../../../apps/libprint/pointprint.h"
#include "network_print_request.h"

static bool zero(const void *v,size_t n)
{ const uint8_t *p=v;for(size_t i=0;i<n;i++)if(p[i])return false;return true; }
static void clear_output(struct ciuki_print_source *q)
{
    q->file_bytes=0;q->last_write=0;q->attributes=0;q->bytes=0;
    memset(q->data,0,sizeof(q->data));
}
int network_print_source_control(struct process *p,struct vfs *v,struct ciuki_print_source *q)
{
    if(!p || !v || !q)return -EINVAL;
    unsigned op=q->operation,wanted=q->bytes;
    bool valid=q->version==CIUKI_PRINT_SOURCE_VERSION && q->size==sizeof(*q) &&
        q->timeout_ms && q->timeout_ms<=PP_OPERATION_MS && !q->file_bytes && !q->last_write &&
        !q->attributes && !q->reserved && zero(q->data,sizeof(q->data));
    if(op==CIUKI_PRINT_SOURCE_OPEN)valid=valid && !q->fd && !wanted && !q->offset &&
        !pp_source_file(q->path);
    else if(op==CIUKI_PRINT_SOURCE_SNAPSHOT)valid=valid && q->fd>=0 && !wanted && !q->offset && zero(q->path,sizeof(q->path));
    else if(op==CIUKI_PRINT_SOURCE_READ)valid=valid && q->fd>=0 && wanted && wanted<=sizeof(q->data) &&
        q->offset<=PP_FILE_BYTES &&
        (q->offset==PP_FILE_BYTES ? wanted==1 : wanted<=PP_FILE_BYTES-q->offset) && zero(q->path,sizeof(q->path));
    else valid=false;
    clear_output(q);if(!valid)return -EINVAL;
    struct np_identity id;int e=network_identity(p->subject,&id);
    struct px_node *cwd=p->cwd;
    if(!e && (!cwd || cwd->space->vfs!=v))e=-EXDEV;
    if(e)return e;
    struct network_print_request context={p->subject,id,fs_request_current(),fs_now_ms()};
    struct vfs_request request={.arg=&context,.deadline=(uint64_t)q->timeout_ms*1000u,
        .now=print_elapsed,.pause=print_pause,.cancelled=print_cancelled,.operation="printer source",.site="native"};
    struct fs_request_scope scope;fs_request_enter(&scope,&request);
    int opened=-1;
    e=print_request_error(fs_request_check());
    if(!e)e=network_session_restore(v,p->subject);
    if(!e && op==CIUKI_PRINT_SOURCE_OPEN) {
        if(!e) {opened=file_network_source_open(p,q->path);if(opened<0)e=opened;}
        if(!e)q->fd=opened;
    }
    struct file_description *d=!e ? file_fd(p,q->fd) : NULL;
    if(!e && !d)e=-EBADF;
    if(d)d->object.retain(&d->object);
    if(!e) {
        if(!d->node || !d->node->network || d->node->space->vfs!=v ||
            !(d->network_open_flags&NP_OPEN_SOURCE) || (d->flags&O_ACCMODE)!=O_RDONLY)e=-EINVAL;
        if(!e && (d->node->network->id.uid!=id.uid || d->node->network->id.session!=id.session))e=-ESTALE;
        if(!e)e=print_identity_check(d->subject,id);
        if(!e) {
            vfs_lock(v,0);
            e=file_description_authorize_locked(d,POLICY_READ);
            if(!e && op==CIUKI_PRINT_SOURCE_READ) {
                size_t done=0;
                e=file_io_locked(d,q->data,wanted,false,true,q->offset,&done);
                if(!e && done>wanted)e=-EPROTO;
                if(!e)q->bytes=(uint32_t)done;
            } else if(!e) {
                struct np_snapshot snapshot={0};
                e=VFS_PROVIDER_IO(v,np_handle_snapshot(v->network,id,d->network_token,&snapshot));
                if(!e && (snapshot.attributes&(0x10u|0x40u|0x400u|0x1000u)))e=-EOPNOTSUPP;
                if(!e && snapshot.bytes>PP_FILE_BYTES)e=-EFBIG;
                if(!e) {q->file_bytes=snapshot.bytes;q->last_write=snapshot.last_write;q->attributes=snapshot.attributes;}
            }
            vfs_unlock(v);
        }
    }
    e=print_request_finish(&context,e);
    /* No response is published after revoke/cancel/deadline. The failed OPEN
     * drops only its new descriptor; existing descriptors keep their owner. */
    if(e && opened>=0) {(void)file_close(p,opened);q->fd=0;}
    if(d)d->object.release(&d->object);
    fs_request_leave(&scope);
    if(e)clear_output(q);
    return print_request_error(e);
}
int network_print_source_user(struct process *p,struct vfs *v,uint32_t address,uint32_t bytes)
{
    if(bytes!=sizeof(struct ciuki_print_source))return -EINVAL;
    struct ciuki_print_source *q=fs_contig_alloc(sizeof(*q));if(!q)return -ENOMEM;
    int e=copy_from_user(q,address,sizeof(*q));
    if(!e)e=network_print_source_control(p,v,q);
    if(!e) {
        e=copy_to_user(address,q,sizeof(*q));
        if(e && q->operation==CIUKI_PRINT_SOURCE_OPEN)(void)file_close(p,q->fd);
    }
    fs_contig_free(q,sizeof(*q));return e;
}
