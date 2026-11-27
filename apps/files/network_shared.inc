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
/* \\server\share of a UNC path in either separator form. */
static int network_unc_root(const char *path,char *root,size_t cap)
{
    if(!((path[0]=='/'||path[0]=='\\')&&(path[1]=='/'||path[1]=='\\')))return -ENOENT;
    size_t n=2;unsigned parts=0;root[0]=root[1]='\\';
    for(const char *p=path+2;*p;p++) {
        char c=*p=='/'?'\\':*p;
        if(c=='\\'&&++parts==2)break;
        if(n+1>=cap)return -ENAMETOOLONG;
        root[n++]=c;
    }
    root[n]=0;
    const char *separator=strchr(root+2,'\\');
    return !separator||separator==root+2||!separator[1]?-ENOENT:0;
}
static int network_find(unsigned letter,struct ciuki_network_mapping *m)
{
    for(unsigned i=0;i<26;i++) {
        memset(m,0,sizeof(*m));m->operation=CIUKI_NETWORK_QUERY;m->index=i;
        int e=provider_call(m);if(e)return e;if(m->letter==letter)return 0;
    }
    return -ENOENT;
}
int fm_network_drive_targets(char targets[26][FM_PATH])
{
    memset(targets,0,26*FM_PATH);
    struct ciuki_network_mapping *m=calloc(1,sizeof(*m)); if (!m) return -ENOMEM;
    int e=0;
    for (unsigned i=0;i<26;i++) {
        memset(m,0,sizeof(*m)); m->operation=CIUKI_NETWORK_QUERY; m->index=i;
        e=provider_call(m); if (e==-ENOENT) { e=0; break; } if (e) break;
        if (m->letter<'A' || m->letter>'Z' || !memchr(m->target,0,sizeof(m->target))) { e=-EIO; break; }
        memcpy(targets[m->letter-'A'],m->target,FM_PATH);
    }
    free(m); return e;
}
int fm_network_drive_target(unsigned drive,char out[FM_PATH])
{
    out[0]=0; if (drive>=26) return -EINVAL;
    struct ciuki_network_mapping *m=calloc(1,sizeof(*m)); if (!m) return -ENOMEM;
    int e=network_find(drive+'A',m);
    if (!e) { memcpy(out,m->target,FM_PATH); out[FM_PATH-1]=0; }
    free(m); return e;
}
int fm_network_action(struct files_network_request *q)
{
    if(!q)return -EINVAL;
    struct ciuki_network_mapping *m=calloc(1,sizeof(*m)); int e=-ENOMEM;
    if(m) {
        if(q->query) {
            /* The failed path is canonical native /mnt/<letter>/... . Query
             * executes on Files' worker; it never waits on the UI thread. */
            char root[FM_PATH];
            if(!network_unc_root(q->unc,root,sizeof(root))) {
                /* Windows 98 asks for the password of an unmapped share the
                 * first time it refuses access ("Enter Network Password").
                 * A refusal on a live connection is a file ACL error. */
                e=0;
                for(unsigned i=0;!e;i++) {
                    memset(m,0,sizeof(*m));m->operation=CIUKI_NETWORK_ENUM;m->index=i;
                    int r=provider_call(m);if(r)break;
                    if(!m->letter&&m->connected&&network_same_target(m->target,root))e=-EACCES;
                }
                if(!e) {
                    strcpy(q->retry,q->unc);strcpy(q->unc,root);q->user[0]=q->domain[0]=0;q->drive[0]=0;
                    q->remember=1;q->device_less=1;q->reconnect=0;q->disconnect=0;
                }
                goto done;
            }
            int letter=0;
            if(!strncmp(q->unc,"/mnt/",5)&&q->unc[5]&&(!q->unc[6]||q->unc[6]=='/'))letter=q->unc[5];
            if(letter>='a'&&letter<='z')letter-=32;
            e=letter<'D'||letter>'Z'?-ENOENT:network_find((unsigned)letter,m);
            if(!e&&m->connected)e=-EACCES; /* File ACL refusal is not an authentication prompt. */
            if(!e) {
                strcpy(q->retry,q->unc);strcpy(q->unc,m->target);strcpy(q->user,m->user);strcpy(q->domain,m->domain);
                q->drive[0]=(char)m->letter;q->drive[1]=':';q->drive[2]=0;
                q->remember=!!(m->flags&CIUKI_NETWORK_REMEMBER);q->reconnect=1;q->disconnect=0;
                q->save_password=1;
            }
            goto done;
        }
        m->operation=q->disconnect ? CIUKI_NETWORK_DISCONNECT : q->reconnect ? CIUKI_NETWORK_RECONNECT : CIUKI_NETWORK_MAP;
        m->flags=q->device_less ? (q->remember ? CIUKI_NETWORK_SAVE_PASSWORD : 0) : q->disconnect || q->remember ? CIUKI_NETWORK_REMEMBER : 0;
        if(!q->disconnect&&!q->device_less&&q->save_password)m->flags|=CIUKI_NETWORK_SAVE_PASSWORD;
        m->letter=q->device_less ? 0 : (unsigned char)q->drive[0];
        if(strlen(q->unc)>=sizeof(m->target)) e=-ENAMETOOLONG;
        else { strcpy(m->target,q->unc); memcpy(m->user,q->user,sizeof(m->user));
            memcpy(m->domain,q->domain,sizeof(m->domain)); memcpy(m->password,q->password,sizeof(m->password));
            e=provider_call(m);
            if(e==-EEXIST&&!q->disconnect&&!q->reconnect) {
                e=network_find(m->letter,m);
                if(e==-ENOENT)e=-EEXIST; /* A physical slot still owns its letter. */
                if(!e&&(!network_same_target(m->target,q->unc)||strcmp(m->user,q->user)||strcmp(m->domain,q->domain)||
                         !!(m->flags&CIUKI_NETWORK_REMEMBER)!=!!q->remember))e=-EEXIST;
                if(!e) { m->operation=CIUKI_NETWORK_RECONNECT;m->connected=0;
                    if(q->save_password)m->flags|=CIUKI_NETWORK_SAVE_PASSWORD;
                    memcpy(m->password,q->password,sizeof(m->password));e=provider_call(m); }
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
/* fx-explorer: a server alone ("//NAME", Windows 98 \\NAME) lists its shares
 * through the redirector's browse request (NetShareEnum over IPC$, the same
 * call MPR's WNetEnumResource makes); everything else is a kernel path. */
static int net_list(const char *p,fm_emit emit,void *arg,int *h)
{
    *h=0;
    if (p[0]!='/' || p[1]!='/' || !p[2] || p[2]=='/' || strchr(p+2,'/')) return 0;
    *h=1;
    struct ciuki_network_mapping *q=calloc(1,sizeof(*q)); if(!q) return -ENOMEM;
    int e=0;
    for (unsigned i=0;i<2048;i++) {
        memset(q,0,sizeof(*q)); q->operation=CIUKI_NETWORK_BROWSE; q->index=i;
        if (snprintf(q->target,sizeof(q->target),"\\\\%s",p+2)>=(int)sizeof(q->target)) { e=-ENAMETOOLONG; break; }
        e=provider_call(q); if (e==-ENOENT) { e=0; break; } if (e) break;
        q->target[sizeof(q->target)-1]=0;
        const char *share=strrchr(q->target,'\\'); if (!share || !share[1] || strchr(share+1,'/')) continue;
        int printer=(q->flags&CIUKI_NETWORK_PRINT)!=0;
        struct fm_meta m={.type=printer?FM_OTHER:FM_DIR,.mode=printer?S_IFREG|0666:S_IFDIR|0777,.attributes=printer?0:16};
        e=emit(share+1,&m,arg); if (e) break;
    }
    free(q); return e;
}
__attribute__((unused)) static int net_metadata(const char *p,const struct fm_meta *m,int *h) { (void)p;(void)m;*h=0;return 0; }
static int net_mutate(const char *p,const char *q,int k,int *h) { (void)p;(void)q;(void)k;*h=0;return 0; }
static int net_open(const char *p,int c,int *h) { (void)p;(void)c;*h=0;return 0; }
static int net_io(int f,void *p,unsigned n,int k,int *h) { (void)f;(void)p;(void)n;(void)k;*h=0;return 0; }
