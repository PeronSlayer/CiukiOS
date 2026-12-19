/* SPDX-License-Identifier: MIT
 * Target binding of kernel_sys.h over the static Ciuki SDK (libciuki). */
#include "kernel_sys.h"
#include "account_rules.h"
#include <ciuki/runtime.h>
#include <ciuki/security.h>
#include <ciuki/channel.h>
#include <ciuki/proc.h>
#include <ciuki/recovery.h>
#include <ciuki/net.h>
#include <fcntl.h>
#include <stdio.h>
#include <errno.h>
#include <poll.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../../sdk/private/ndis_store.h"

int acct_sys_driver_store(struct nds_request *r,const void *manifest,const void *sources,const char *root,void *out)
{
    if(!r) return -EINVAL;
    r->manifest=manifest?CU_PTR(manifest):0;r->sources=sources?CU_PTR(sources):0;
    r->root=root?CU_PTR(root):0;r->buffer=out?CU_PTR(out):0;
    uint32_t result=CU_CALL(RECOVERY,CIUKI_RECOVERY_DRIVER_PACK,CU_PTR(r),sizeof(*r),0,0,0);
    r->manifest=r->sources=r->root=r->buffer=0;
    int e=ciuki_error(result);return e?-e:0;
}

int acct_sys_security(struct ciuki_security_args *a, const void *input, uint32_t input_bytes,
                      void *output, uint32_t output_bytes)
{
    if (!a) return -EINVAL;
    uint32_t saved_in=a->spawn_address, saved_out=a->output_address, saved_bytes=a->output_bytes;
    if (input) a->spawn_address=CU_PTR(input);
    (void)input_bytes;
    if (output) { a->output_address=CU_PTR(output); a->output_bytes=output_bytes; }
    uint32_t r=CU_CALL(SECURITY,CU_PTR(a),sizeof(*a),0,0,0,0);
    int e=ciuki_error(r);
    /* Addresses are transport detail; the adapter keeps record fields only. */
    a->spawn_address=saved_in; a->output_address=saved_out; a->output_bytes=saved_bytes;
    return e ? -e : 0;
}
int acct_sys_channel_send(int fd, const struct ciuki_message *m)
{
    uint32_t r=CU_CALL(CHANNEL_SEND,(uint32_t)fd,CU_PTR(m),0,0,0,0);
    int e=ciuki_error(r); return e ? -e : 0;
}
int acct_sys_channel_recv(int fd, struct ciuki_message *m, int wait)
{
    uint32_t r=CU_CALL(CHANNEL_RECV,(uint32_t)fd,CU_PTR(m),wait ? 0u : (uint32_t)DONTWAIT,0,0,0);
    int e=ciuki_error(r); return e ? -e : (int)r;
}
int acct_sys_close(int fd)
{
    uint32_t r=CU_CALL(CLOSE,(uint32_t)fd,0,0,0,0,0);
    int e=ciuki_error(r); return e ? -e : 0;
}
int acct_sys_wait_readable(const int *fds, unsigned count, unsigned timeout_ms)
{
    if (!count) {
        struct timespec t; memset(&t,0,sizeof(t));
        t.tv_sec=(time_t)(timeout_ms/1000u); t.tv_nsec=(long)(timeout_ms%1000u)*1000000L;
        return nanosleep(&t,NULL) ? -errno : 0;
    }
    struct pollfd set[64]; if (count>64) count=64;
    for (unsigned i=0;i<count;i++) set[i]=(struct pollfd){ .fd=fds[i], .events=POLLIN };
    int r=poll(set,count,(int)timeout_ms);
    return r<0 ? -errno : r;
}
uint32_t acct_sys_pid(void) { return (uint32_t)getpid(); }
static struct { struct ciuki_proc_system system; struct ciuki_proc_record records[CIUKI_PROCESS_MAX]; } snapshot;
int acct_sys_pids(uint32_t *pids, unsigned capacity)
{
    int n=ciuki_proc_list(&snapshot,sizeof(snapshot));
    if (n<0) return -errno;
    unsigned count=0;
    for (int i=0;i<n && count<capacity;i++)
        if (snapshot.records[i].state==CIUKI_PROC_LIVE) pids[count++]=snapshot.records[i].pid;
    memset(&snapshot,0,sizeof(snapshot));
    return (int)count;
}
uint64_t acct_sys_monotonic_ms(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) return 0;
    return (uint64_t)t.tv_sec*1000u+(uint64_t)t.tv_nsec/1000000u;
}
int acct_sys_entropy(void *buffer, size_t bytes)
{
    if (bytes>256) return -EINVAL;
    uint32_t r=CU_CALL(GETENTROPY,CU_PTR(buffer),(uint32_t)bytes,0,0,0,0);
    int e=ciuki_error(r); return e ? -e : 0;
}
int acct_sys_bootstrap_material(uint64_t volume, void *buffer, size_t bytes)
{
    if (!buffer || !volume || (bytes!=12 && bytes!=16)) return -EINVAL;
    uint8_t material[CIUKI_ENTROPY_BOOTSTRAP_BYTES]={0};
    uint32_t r=CU_CALL(GETENTROPY,CU_PTR(material),sizeof(material),CIUKI_ENTROPY_BOOTSTRAP,
                       (uint32_t)volume,(uint32_t)(volume>>32),0);
    int e=ciuki_error(r);
    if (!e) memcpy(buffer,material+(bytes==12?0:12),bytes);
    volatile uint8_t *erase=material;
    for (size_t i=0;i<sizeof(material);i++) erase[i]=0;
    return e ? -e : 0;
}
int acct_sys_boot_flags(uint32_t *flags)
{
    struct ciuki_recovery_status s;
    if (ciuki_recovery_status(&s)) return -errno;
    *flags=s.boot_flags; return 0;
}
int acct_sys_file_present(const char *path)
{
    struct stat st;
    if (stat(path,&st)) return errno==ENOENT || errno==ENOTDIR ? 0 : -errno;
    return S_ISREG(st.st_mode) ? 1 : 0;
}
void acct_sys_log(const char *line)
{ CU_CALL(DEBUG_WRITE,CU_PTR(line),(uint32_t)strlen(line),0,0,0,0); }

/* ACCOUNT's serialized worker owns DNS and SMB waits. The coordinator sees
 * only the authenticated outcome and an attempt identifier. */
_Static_assert(sizeof(((struct ciuki_network_logon *)0)->password)>=ACCT_RULE_SECRET_BYTES,"unified logon preserves the full local secret");
int acct_sys_network_logon(uint32_t uid,uint64_t attempt,const char *name,const char *password,int cancel)
{
    int fd=open("/dev/net",O_RDONLY);if(fd<0)return -errno;
    struct ciuki_network_logon q={.version=1,.size=sizeof(q),.uid=uid,
        .attempt_lo=(uint32_t)attempt,.attempt_hi=(uint32_t)(attempt>>32),
        .operation=cancel ? CIUKI_NETWORK_LOGON_CANCEL : CIUKI_NETWORK_LOGON_PREPARE};
    int e=0;
    if(!cancel) {
        if(strlen(name)>=sizeof(q.user) || strlen(password)>=sizeof(q.password))e=-E2BIG;
        else {
            strcpy(q.user,name);strcpy(q.password,password);
            struct ciuki_network_admin2 policy={.head={.version=2,.size=sizeof(policy),.operation=CIUKI_NETWORK_ADMIN_GET}};
            if(ciuki_devctl(fd,NET_PROVIDER_ADMIN,&policy,sizeof(policy)))e=-errno;
            else if((policy.head.installed&CIUKI_NETWORK_CLIENT) && policy.primary_logon==CIUKI_NETWORK_LOGON_CLIENT &&
                    (policy.logon_flags&CIUKI_NETWORK_LOGON_DOMAIN)) {
                uint32_t ip=0;
                if(!ciuki_netbios_resolve(policy.logon_domain,0x1c,&ip) && ip) {
                    const unsigned char *b=(const unsigned char *)&ip;
                    snprintf(q.controller,sizeof(q.controller),"%u.%u.%u.%u",b[0],b[1],b[2],b[3]);
                }
            }
        }
    }
    if(!e && ciuki_devctl(fd,NET_LOGON_CONTROL,&q,sizeof(q)))e=-errno;
    if(!e && !cancel && (q.flags&CIUKI_NETWORK_LOGON_REQUIRE) && q.state!=CIUKI_NETWORK_LOGON_VALIDATED)e=-ENETUNREACH;
    volatile unsigned char *p=(void *)&q;for(size_t i=0;i<sizeof(q);i++)p[i]=0;
    close(fd);return e;
}
/* fx-pointprint c23: the key of the user's password list into the kernel's per-session key store (CIUKI_NETWORK_LOGON_KEY): same record as the PREPARE of
 * this attempt, ACCOUNT only, before the session exists. */
int acct_sys_network_key(uint32_t uid,uint64_t attempt,const uint8_t key[32])
{
    int fd=open("/dev/net",O_RDONLY);if(fd<0)return -errno;
    struct ciuki_network_logon q={.version=1,.size=sizeof(q),.uid=uid,.attempt_lo=(uint32_t)attempt,.attempt_hi=(uint32_t)(attempt>>32),
        .operation=CIUKI_NETWORK_LOGON_KEY,.length=CIUKI_NETWORK_LOGON_KEY_BYTES};
    memcpy(q.data,key,CIUKI_NETWORK_LOGON_KEY_BYTES);
    int e=ciuki_devctl(fd,NET_LOGON_CONTROL,&q,sizeof(q)) ? -errno : 0;
    volatile unsigned char *p=(void *)&q;for(size_t i=0;i<sizeof(q);i++)p[i]=0;
    close(fd);return e;
}
/* fx-pointprint c24/c25: re-seal the user's stored password list around their own password change (CIUKI_NETWORK_LOGON_REKEY): ACCOUNT only, session 0, the
 * key of the old password in data[0..31] and of the new one in data[32..63]; phase is CIUKI_NETWORK_REKEY_PREPARE, _COMMIT or _ABANDON (the journalled re-key). */
int acct_sys_network_rekey(uint32_t uid,unsigned phase,const uint8_t old_key[32],const uint8_t new_key[32])
{
    int fd=open("/dev/net",O_RDONLY);if(fd<0)return -errno;
    struct ciuki_network_logon q={.version=1,.size=sizeof(q),.uid=uid,.operation=CIUKI_NETWORK_LOGON_REKEY,.flags=phase,.length=2*CIUKI_NETWORK_LOGON_KEY_BYTES};
    memcpy(q.data,old_key,CIUKI_NETWORK_LOGON_KEY_BYTES);memcpy(q.data+CIUKI_NETWORK_LOGON_KEY_BYTES,new_key,CIUKI_NETWORK_LOGON_KEY_BYTES);
    int e=ciuki_devctl(fd,NET_LOGON_CONTROL,&q,sizeof(q)) ? -errno : 0;
    volatile unsigned char *p=(void *)&q;for(size_t i=0;i<sizeof(q);i++)p[i]=0;
    close(fd);return e;
}
