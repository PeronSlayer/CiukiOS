/* Trusted ACCOUNT -> new LOGON session binding. Included once by
 * network_runtime.c. SPDX-License-Identifier: MIT */
bool network_logon_ready(uint32_t session)
{ return !system_vfs || np_logon_ready(system_vfs->network,session); }
static uint64_t logon_now(void *unused) { (void)unused;return g_ticks; }
/* A storage wait under this scope (SMB transfer, remembered maps) yields as
 * every other request scope does (storage_power.c flush_pause): the waiter
 * calls pause unconditionally (blkreq.c blk_request_wait). */
static void logon_pause(void *unused) { (void)unused;task_sleep_ms(1); }
int network_logon_user(struct process *p,struct vfs *v,uint32_t address,uint32_t bytes)
{
    if(bytes!=sizeof(struct ciuki_network_logon))return -EINVAL;
    struct ciuki_network_logon *q=fs_contig_alloc(sizeof(*q));if(!q)return -ENOMEM;
    memset(q,0,sizeof(*q));
    int e=copy_from_user(q,address,sizeof(*q));
    if(!e && (q->version!=1 || q->size!=sizeof(*q)))e=-EINVAL;
    if(!e && (!v || v!=system_vfs || !security_process_live(p)))e=-EACCES;
    if(!e && (q->operation==CIUKI_NETWORK_LOGON_PREPARE || q->operation==CIUKI_NETWORK_LOGON_CANCEL)) {
        if(!security_system(p) || security_role(p)!=CIUKI_SECURITY_ROLE_ACCOUNT || q->session)e=-EPERM;
        else if(q->operation==CIUKI_NETWORK_LOGON_PREPARE) {
            /* One absolute transfer budget, including every SMB read. */
            struct fs_request_scope scope;
            struct vfs_request request={.now=logon_now,.pause=logon_pause,.deadline=g_ticks+20000,.operation="network-logon",.site="native"};
            fs_request_enter(&scope,&request);e=np_logon_prepare(v->network,q);fs_request_leave(&scope);
        } else e=np_logon_control(v->network,(struct np_identity){q->uid,0},q);
    } else if(!e && q->operation==CIUKI_NETWORK_LOGON_KEY) {
        /* fx-pointprint c23: the key ACCOUNT derived from the logon password, for the user's password list. ACCOUNT only, before the session exists. */
        if(!security_system(p) || security_role(p)!=CIUKI_SECURITY_ROLE_ACCOUNT || q->session)e=-EPERM;
        else e=np_logon_key(v->network,q);
        erase(q->data,sizeof(q->data));
    } else if(!e && q->operation==CIUKI_NETWORK_LOGON_REKEY) {
        /* fx-pointprint c24/c25: the user's own password change, journalled (flags = phase): ACCOUNT only; both keys are in data[]. */
        if(!security_system(p) || security_role(p)!=CIUKI_SECURITY_ROLE_ACCOUNT || q->session)e=-EPERM;
        else if(!q->uid || q->length!=2*CIUKI_NETWORK_LOGON_KEY_BYTES || q->flags<CIUKI_NETWORK_REKEY_PREPARE || q->flags>CIUKI_NETWORK_REKEY_ABANDON)e=-EINVAL;
        else if(q->flags==CIUKI_NETWORK_REKEY_PREPARE)e=network_pwl_rekey_prepare(v,q->uid,q->data,q->data+CIUKI_NETWORK_LOGON_KEY_BYTES);
        else if(q->flags==CIUKI_NETWORK_REKEY_COMMIT)e=network_pwl_rekey(v,q->uid,q->data,q->data+CIUKI_NETWORK_LOGON_KEY_BYTES);
        else e=network_pwl_rekey_abandon(v,q->uid);
        erase(q->data,sizeof(q->data));
    } else if(!e && q->operation==CIUKI_NETWORK_LOGON_BIND) {
        struct ciuki_credential c;uint32_t state=0;
        if(!security_system(p) || security_role(p)!=CIUKI_SECURITY_ROLE_LOGON)e=-EPERM;
        else if((e=security_session_credential(q->session,&c)) ||
                (e=security_session_query(p,q->session,&state))) { /* propagate */ }
        else if(state!=CIUKI_SECURITY_SESSION_ACTIVE || c.uid!=q->uid)e=-EACCES;
        else {
            struct np_identity id={c.uid,q->session};e=np_logon_bind(v->network,id,q);
            if(!e) {
                struct fs_request_scope scope;
                struct vfs_request request={.now=logon_now,.pause=logon_pause,.deadline=g_ticks+20000,.operation="network-restore",.site="native"};
                fs_request_enter(&scope,&request);int restore=restore_identity(v,id);fs_request_leave(&scope);
                /* Unavailable/corrupt remembered maps are a network notice,
                 * not a second authentication requirement for local access. */
                if(restore) {q->operation=CIUKI_NETWORK_LOGON_FINISH;q->error=restore;e=np_logon_control(v->network,id,q);}
            }
            if(security_session_query(p,q->session,&state) || state!=CIUKI_SECURITY_SESSION_ACTIVE) {
                np_logoff(v->network,id);e=-ECANCELED;
            }
        }
    } else if(!e) {
        struct np_identity id;e=network_identity(p->subject,&id);
        if(!e && ((q->session && q->session!=id.session) || (q->uid && q->uid!=id.uid)))e=-EACCES;
        if(!e) {q->session=id.session;q->uid=id.uid;e=np_logon_control(v->network,id,q);}
    }
    erase(q->password,sizeof(q->password));
    if(!e)e=copy_to_user(address,q,sizeof(*q));
    erase(q,sizeof(*q));fs_contig_free(q,sizeof(*q));return e;
}
