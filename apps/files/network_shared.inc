/* Native Files uses the system IFS provider and ordinary file descriptors.
 * The old socket adapter is retained solely for its standalone host fixture.
 * SPDX-License-Identifier: MIT */
#include "network.h"
#include <ciuki/net.h>
static void net_wipe(void *p,size_t n) { volatile unsigned char *v=p; while(n--) *v++=0; }
static int provider_call(struct ciuki_network_mapping *q)
{
    int fd=open("/dev/net",O_RDONLY); if(fd<0) return -errno;
    q->version=CIUKI_NETWORK_VERSION; q->size=sizeof(*q);
    int r=ciuki_devctl(fd,NET_PROVIDER_CONTROL,q,sizeof(*q));
    int result=r<0 ? -errno : 0; close(fd); return result;
}
static int network_same_target(const char *a,const char *b)
{
    size_t an=strlen(a),bn=strlen(b);
    while(an&&(a[an-1]=='/'||a[an-1]=='\\'))an--;
    while(bn&&(b[bn-1]=='/'||b[bn-1]=='\\'))bn--;
    if(an!=bn)return 0;
    for(size_t i=0;i<an;i++) {
        unsigned x=(unsigned char)a[i],y=(unsigned char)b[i];
        if(x=='/')x='\\';if(y=='/')y='\\';
        if(x>='a'&&x<='z')x-=32;if(y>='a'&&y<='z')y-=32;
        if(x!=y)return 0;
    }
    return 1;
}
static int network_find(unsigned letter,struct ciuki_network_mapping *m)
{
    for(unsigned i=0;i<26;i++) {
        memset(m,0,sizeof(*m));m->operation=CIUKI_NETWORK_QUERY;m->index=i;
        int e=provider_call(m);if(e)return e;if(m->letter==letter)return 0;
    }
    return -ENOENT;
}
int fm_network_action(struct files_network_request *q)
{
    if(!q)return -EINVAL;
    struct ciuki_network_mapping *m=calloc(1,sizeof(*m)); int e=-ENOMEM;
    if(m) {
        if(q->query) {
            /* The failed path is canonical native /mnt/<letter>/... . Query
             * executes on Files' worker; it never waits on the UI thread. */
            int letter=0;
            if(!strncmp(q->unc,"/mnt/",5)&&q->unc[5]&&(!q->unc[6]||q->unc[6]=='/'))letter=q->unc[5];
            if(letter>='a'&&letter<='z')letter-=32;
            e=letter<'D'||letter>'Z'?-ENOENT:network_find((unsigned)letter,m);
            if(!e&&m->connected)e=-EACCES; /* File ACL refusal is not an authentication prompt. */
            if(!e) {
                strcpy(q->retry,q->unc);strcpy(q->unc,m->target);strcpy(q->user,m->user);strcpy(q->domain,m->domain);
                q->drive[0]=(char)m->letter;q->drive[1]=':';q->drive[2]=0;
                q->remember=!!(m->flags&CIUKI_NETWORK_REMEMBER);q->reconnect=1;q->disconnect=0;
            }
            goto done;
        }
        m->operation=q->disconnect ? CIUKI_NETWORK_DISCONNECT : q->reconnect ? CIUKI_NETWORK_RECONNECT : CIUKI_NETWORK_MAP;
        m->flags=q->disconnect || q->remember ? CIUKI_NETWORK_REMEMBER : 0;
        m->letter=(unsigned char)q->drive[0];
        if(strlen(q->unc)>=sizeof(m->target)) e=-ENAMETOOLONG;
        else { strcpy(m->target,q->unc); memcpy(m->user,q->user,sizeof(m->user));
            memcpy(m->domain,q->domain,sizeof(m->domain)); memcpy(m->password,q->password,sizeof(m->password));
            e=provider_call(m);
            if(e==-EEXIST&&!q->disconnect&&!q->reconnect) {
                e=network_find(m->letter,m);
                if(e==-ENOENT)e=-EEXIST; /* A physical slot still owns its letter. */
                if(!e&&(!network_same_target(m->target,q->unc)||strcmp(m->user,q->user)||strcmp(m->domain,q->domain)||
                         !!(m->flags&CIUKI_NETWORK_REMEMBER)!=!!q->remember))e=-EEXIST;
                if(!e) { m->operation=CIUKI_NETWORK_RECONNECT;m->connected=0;memcpy(m->password,q->password,sizeof(m->password));e=provider_call(m); }
            }
        }
done:
        net_wipe(m,sizeof(*m)); free(m);
    }
    net_wipe(q->password,sizeof(q->password)); return e;
}
void fm_network_shutdown(void) { /* Session owns mappings, independently of Files. */ }
static int net_volumes(fm_emit emit,void *arg)
{
    struct ciuki_network_mapping *q=calloc(1,sizeof(*q)); if(!q) return -ENOMEM;
    int e=0;
    for(unsigned i=0;i<26;i++) {
        memset(q,0,sizeof(*q)); q->operation=CIUKI_NETWORK_QUERY; q->index=i;
        e=provider_call(q); if(e==-ENOENT) { e=0; break; } if(e) break;
        char name[2]={(char)(q->letter-'A'+'a'),0};
        struct fm_meta m={.type=FM_DIR,.mode=S_IFDIR|0777,.attributes=16,.dev=q->letter};
        e=emit(name,&m,arg); if(e) break;
    }
    free(q); return e;
}
/* Shared file APIs perform routing in the kernel. */
static int net_stat(const char *p,struct fm_meta *m,int *h) { (void)p;(void)m;*h=0;return 0; }
static int net_list(const char *p,fm_emit e,void *a,int *h) { (void)p;(void)e;(void)a;*h=0;return 0; }
static int net_mutate(const char *p,const char *q,int k,int *h) { (void)p;(void)q;(void)k;*h=0;return 0; }
static int net_open(const char *p,int c,int *h) { (void)p;(void)c;*h=0;return 0; }
static int net_io(int f,void *p,unsigned n,int k,int *h) { (void)f;(void)p;(void)n;(void)k;*h=0;return 0; }
