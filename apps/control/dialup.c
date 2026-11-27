/* Serialized profile phonebook and real native PPP commands. SPDX-License-Identifier: MIT */
#include "dialup.h"
#include "profile_lock.h"
#include <stdint.h>
static void wipe(void *v,size_t n) {volatile uint8_t *p=v;while(n--)*p++=0;}
struct disk_book {uint32_t magic,version,owner,generation;struct cp_dun_entry entries[CP_DUN_ENTRIES];};
static int entry_valid(const struct cp_dun_entry *e)
{
    const struct ciuki_dialup *r=&e->connection;
    if(!memchr(e->name,0,sizeof(e->name)) || !memchr(r->phone,0,sizeof(r->phone)) || !memchr(r->user,0,sizeof(r->user)))return 0;
    for(const unsigned char *p=(const void *)e->name;*p;p++)if(*p<32 || *p==127)return 0;
    for(const unsigned char *p=(const void *)r->user;*p;p++)if(*p<32 || *p==127)return 0;
    if(r->flags&CIUKI_DUN_VPN) {
        /* Windows 98 VPN entry: host name or IP address of the PPTP server. */
        if(!r->phone[0] || r->phone[0]=='.' || r->phone[0]=='-' || (r->flags&CIUKI_DUN_DIRECT))return 0;
        for(const char *p=r->phone;*p;p++)if(!strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-",*p))return 0;
        return !(r->flags&~(15u|CIUKI_DUN_VPN|CIUKI_DUN_COMPRESS)) && r->idle_seconds<=86400;
    }
    for(const char *p=r->phone;*p;p++)if(!strchr("0123456789*#,+WwTtPp()- ",*p))return 0;
    return r->port<CIUKI_COM_MAX && r->baud && r->baud<=115200 && !(r->flags&~(15u|CIUKI_DUN_COMPRESS)) && r->idle_seconds<=86400;
}
static void clean(struct cp_dun_entry *e)
{
    struct ciuki_dialup *r=&e->connection;
    r->version=1;r->size=sizeof(*r);r->generation=r->state=r->address=r->peer=0;
    r->dns[0]=r->dns[1]=0;r->error=0;r->received=r->transmitted=0;wipe(r->password,sizeof(r->password));
}
static __attribute__((noinline)) int load(const char *path,struct disk_book *b)
{
    *b=(struct disk_book){.magic=0x44554e31,.version=1,.owner=(uint32_t)getuid(),.generation=1};
    FILE *f=fopen(path,"rb");if(!f)return errno==ENOENT ? 0 : -errno;
    int e=fread(b,1,sizeof(*b),f)!=sizeof(*b) || fgetc(f)!=EOF ? -EINVAL : 0;
    if(ferror(f))e=-EIO;if(fclose(f) && !e)e=-errno;
    if(!e && (b->magic!=0x44554e31 || b->version!=1 || !b->generation))e=-EINVAL;
    if(!e && b->owner!=(uint32_t)getuid())e=-EACCES;
    for(unsigned i=0;!e && i<CP_DUN_ENTRIES;i++)if(b->entries[i].name[0]) {
        if(!entry_valid(&b->entries[i]))e=-EINVAL;clean(&b->entries[i]);
    }
    return e;
}
static __attribute__((noinline)) int save(const char *path,const struct disk_book *b)
{
    char tmp[600];if(snprintf(tmp,sizeof(tmp),"%s.XXXXXX",path)>=(int)sizeof(tmp))return -ENAMETOOLONG;
    int fd=mkstemp(tmp);if(fd<0)return -errno;int e=0;size_t at=0;
    while(at<sizeof(*b)) {ssize_t n=write(fd,(const uint8_t *)b+at,sizeof(*b)-at);if(n<0 && errno==EINTR)continue;if(n<=0) {e=-(errno ? errno : EIO);break;}at+=(size_t)n;}
    if(!e && fsync(fd))e=-errno;if(close(fd) && !e)e=-errno;
    if(!e && rename(tmp,path))e=-errno;if(e)unlink(tmp);
    if(!e) {char parent[600];strcpy(parent,path);char *slash=strrchr(parent,'/');if(!slash)e=-EINVAL;else {*slash=0;int dir=open(parent,O_RDONLY|O_DIRECTORY);if(dir<0)e=-errno;else {if(fsync(dir))e=-errno;if(close(dir) && !e)e=-errno;}}}
    return e;
}
static __attribute__((noinline)) int acquire(const char *p,struct internet_profile_lock *l) {return internet_profile_lock(p,l);}
int cp_dun_run(const char *profile,struct cp_dun_request *q,struct cp_dun_view *v,cp_dun_call call)
{
    /* The serial and tunnel connections are separate kernel slots. */
    uint32_t slot=q->entry.connection.flags&CIUKI_DUN_VPN;
    if(q->operation==CP_DUN_STATUS) {
        v->live=(struct ciuki_dialup){.version=1,.size=sizeof(v->live),.flags=slot};
        int status=call ? call(CIUKI_DUN_GET,&v->live) : -ENOSYS;v->error=status;return status;
    }
    memset(v,0,sizeof(*v));v->live=(struct ciuki_dialup){.version=1,.size=sizeof(v->live),.flags=slot};
    int e=0;char path[600];struct internet_profile_lock lock={0};struct disk_book *b=calloc(1,sizeof(*b));
    if(!b)e=-ENOMEM;
    if(!e && (!profile || snprintf(path,sizeof(path),"%s/DIALUP.DAT",profile)>=(int)sizeof(path)))e=-EACCES;
    if(!e && acquire(profile,&lock))e=-errno;
    if(!e)e=load(path,b);
    if(!e && q->operation!=CP_DUN_READ && q->generation!=b->generation)e=-EAGAIN;
    if(!e && q->index>=CP_DUN_ENTRIES)e=-EINVAL;
    if(!e && (q->operation==CP_DUN_SAVE || q->operation==CP_DUN_REMOVE)) {
        if(q->operation==CP_DUN_SAVE && (!q->entry.name[0] || !entry_valid(&q->entry)))e=-EINVAL;
        else {
            if(q->operation==CP_DUN_REMOVE)memset(&b->entries[q->index],0,sizeof(q->entry));
            else {b->entries[q->index]=q->entry;clean(&b->entries[q->index]);}
            if(!++b->generation)b->generation=1;e=save(path,b);
        }
    }
    if(!e && q->operation>CP_DUN_DISCONNECT)e=-EINVAL;
    if(b && !e) {v->generation=b->generation;v->owner=b->owner;memcpy(v->entries,b->entries,sizeof(v->entries));}
    internet_profile_unlock(&lock);
    if(!e && call && (q->operation==CP_DUN_CONNECT || q->operation==CP_DUN_DISCONNECT)) {
        struct ciuki_dialup r=q->entry.connection;r.version=1;r.size=sizeof(r);r.generation=q->live.generation;
        if((q->live.flags&CIUKI_DUN_VPN)!=slot) {
            /* The shown status belongs to the other slot (the device type was
             * just switched): this slot's generation comes from a fresh GET. */
            struct ciuki_dialup fresh={.version=1,.size=sizeof(fresh),.flags=slot};
            int g=call(CIUKI_DUN_GET,&fresh);if(g)e=g;else r.generation=fresh.generation;
        }
        if(e) {}
        else if(q->operation==CP_DUN_CONNECT && !entry_valid(&q->entry))e=-EINVAL;
        else e=call(q->operation==CP_DUN_CONNECT ? CIUKI_DUN_CONNECT : CIUKI_DUN_DISCONNECT,&r);
        wipe(&r,sizeof(r));
    }
    if(!e && q->operation==CP_DUN_CONNECT) {v->entries[q->index]=q->entry;clean(&v->entries[q->index]);}
    if(call) {v->live=(struct ciuki_dialup){.version=1,.size=sizeof(v->live),.flags=slot};int status=call(CIUKI_DUN_GET,&v->live);if(!e && status)e=status;}
    else if(!e)e=-ENOSYS;
    wipe(q->entry.connection.password,sizeof(q->entry.connection.password));
    if(b) {wipe(b,sizeof(*b));free(b);}v->error=e;return e;
}
