/* SPDX-License-Identifier: MIT */
#include "certificates.h"
#include "profile_lock.h"
#include "../../sdk/netsurf/port/trust_store.h"
#include "../../sdk/netsurf/port/client_identity.h"
_Static_assert(CP_CERT_MAX==CIUKI_TRUST_MAX,"shared personal root limit");
int cp_cert_root(char out[256],int create) { return ciuki_trust_path(out,create); }
static int tlv(const unsigned char **p,const unsigned char *end,unsigned *tag,const unsigned char **data,size_t *n)
{
    if(end-*p<2)return 0;*tag=*(*p)++;*n=*(*p)++;
    if(*n&128) { unsigned bytes=(unsigned)(*n&127);*n=0;if(!bytes || bytes>3 || (size_t)(end-*p)<bytes)return 0;while(bytes--)*n=(*n<<8)|*(*p)++; }
    if(*n>(size_t)(end-*p))return 0;*data=*p;*p+=*n;return 1;
}
static void describe(const struct ciuki_trust_cert *c,struct cp_cert_info *out)
{
    memset(out,0,sizeof(*out));strcpy(out->id,c->id);snprintf(out->name,sizeof(out->name),"CA %.24s",c->id); /* l10n-ignore: certificate id and store directory names */
    const unsigned char *p=c->dn,*end=p+c->dn_bytes,*sequence;unsigned tag;size_t n;
    if(!tlv(&p,end,&tag,&sequence,&n) || tag!=0x30)return;
    p=sequence;end=p+n;
    while(p<end) {
        const unsigned char *set,*attribute,*oid,*value;size_t set_n,attr_n,oid_n,value_n;
        if(!tlv(&p,end,&tag,&set,&set_n) || tag!=0x31)return;
        const unsigned char *r=set,*set_end=set+set_n;
        while(r<set_end) {
            if(!tlv(&r,set_end,&tag,&attribute,&attr_n) || tag!=0x30)return;
            const unsigned char *a=attribute,*attr_end=attribute+attr_n;
            if(!tlv(&a,attr_end,&tag,&oid,&oid_n) || tag!=6 || !tlv(&a,attr_end,&tag,&value,&value_n))return;
            if(oid_n==3 && !memcmp(oid,"\x55\x04\x03",3) && (tag==12 || tag==19 || tag==20 || tag==22)) {
                size_t count=value_n<sizeof(out->name)-1 ? value_n : sizeof(out->name)-1;
                for(size_t i=0;i<count;i++)out->name[i]=value[i]>=32 && value[i]<127 ? (char)value[i] : '?';out->name[count]=0;return;
            }
        }
    }
}
static int personal(const char *root,const struct cp_cert_request *q,struct cp_cert_view *v)
{
    char directory[512],path[768];int e=ciuki_identity_directory(root,directory,q->operation==CP_CERT_IMPORT);
    if(e)return e;
    if(q->operation==CP_CERT_PREVIEW || q->operation==CP_CERT_IMPORT) {
        if(!memchr(q->path,0,sizeof(q->path)) || !memchr(q->password,0,sizeof(q->password)) || !memchr(q->host,0,sizeof(q->host)) || !ciuki_identity_host(q->host))return -EINVAL;
        struct ciuki_identity *id=calloc(1,sizeof(*id));if(!id)return -ENOMEM;
        e=ciuki_identity_read_password(q->path,id,q->password);
        struct ciuki_trust_cert *leaf=malloc(sizeof(*leaf));if(!leaf && !e)e=-ENOMEM;
        if(!e)e=ciuki_trust_parse_kind(leaf,id->chain[0].data,id->chain[0].data_len,0);
        if(!e)describe(leaf,&v->candidate);
        if(!e && q->operation==CP_CERT_IMPORT) {
            if(!memchr(q->id,0,sizeof(q->id)) || strcmp(q->id,id->id))e=-EAGAIN;
            else e=ciuki_identity_install(root,q->host,id);
        }
        free(leaf);ciuki_identity_free(id);if(e)return e;
    } else if(q->operation==CP_CERT_REMOVE || q->operation==CP_CERT_EXPORT) {
        if(!memchr(q->id,0,sizeof(q->id)) || !ciuki_trust_id(q->id))return -EINVAL;
        snprintf(path,sizeof(path),"%s/%s.pem",directory,q->id);
        if(q->operation==CP_CERT_REMOVE) {
            int fd=open(path,O_RDONLY);if(fd<0)return -errno;
            if(unlink(path))e=-errno;
            DIR *bindings=e ? NULL : opendir(directory);if(!bindings && !e)e=-errno;
            struct dirent *entry;unsigned scanned=0;
            while(!e && (entry=readdir(bindings))) {
                if(++scanned>512) {e=-E2BIG;break;}
                size_t n=strlen(entry->d_name);if(n<4 || strcmp(entry->d_name+n-3,".id"))continue;
                char binding[768],key[65];snprintf(binding,sizeof(binding),"%s/%s",directory,entry->d_name);
                FILE *f=fopen(binding,"rb");if(!f) {e=-errno;break;}
                size_t bytes=fread(key,1,64,f);int extra=fgetc(f),bad=ferror(f);int closed=fclose(f);key[64]=0;
                if(bad || closed) {e=-EIO;break;}
                if(bytes==64 && extra==EOF && !strcmp(key,q->id) && unlink(binding))e=-errno;
            }
            if(bindings && closedir(bindings) && !e)e=-errno;
            if(!e && fsync(fd))e=-errno;if(close(fd) && !e)e=-errno;
            if(e)return e;
        } else {
            if(!memchr(q->path,0,sizeof(q->path)))return -EINVAL;
            struct ciuki_identity *id=calloc(1,sizeof(*id));if(!id)return -ENOMEM;
            e=ciuki_identity_read(path,id);
            int fd=e ? -1 : open(q->path,O_WRONLY|O_CREAT|O_EXCL,0600);
            if(fd<0 && !e)e=-errno;
            if(fd>=0) {
                size_t at=0,n=id->chain[0].data_len;
                while(at<n) {ssize_t wrote=write(fd,id->chain[0].data+at,n-at);if(wrote<0 && errno==EINTR)continue;
                    if(wrote<=0) {e=wrote<0 ? -errno : -EIO;break;}at+=(size_t)wrote;}
                if(!e && fsync(fd))e=-errno;if(close(fd) && !e)e=-errno;if(e)unlink(q->path);
            }
            ciuki_identity_free(id);if(e)return e;
        }
    } else if(q->operation!=CP_CERT_READ)return -EINVAL;
    DIR *dir=opendir(directory);if(!dir)return errno==ENOENT ? 0 : -errno;
    struct dirent *entry;unsigned scanned=0;
    while(!e && (entry=readdir(dir))) {
        if(++scanned>512) {e=-E2BIG;break;}
        if(strlen(entry->d_name)!=68 || strcmp(entry->d_name+64,".pem"))continue;
        char key[65];memcpy(key,entry->d_name,64);key[64]=0;if(!ciuki_trust_id(key))continue;
        if(v->count==CP_CERT_MAX) {e=-ENOSPC;break;}
        snprintf(path,sizeof(path),"%s/%s",directory,entry->d_name);
        struct ciuki_identity *id=calloc(1,sizeof(*id));struct ciuki_trust_cert *leaf=malloc(sizeof(*leaf));
        if(!id || !leaf)e=-ENOMEM;
        if(!e)e=ciuki_identity_read(path,id);
        if(!e && strcmp(key,id->id))e=-EINVAL;
        if(!e)e=ciuki_trust_parse_kind(leaf,id->chain[0].data,id->chain[0].data_len,0);
        if(!e)describe(leaf,&v->rows[v->count++]);
        free(leaf);ciuki_identity_free(id);
    }
    if(closedir(dir) && !e)e=-errno;return e;
}
static int run(const char *root,const struct cp_cert_request *q,struct cp_cert_view *v)
{
    if(q->operation==CP_CERT_PREVIEW || q->operation==CP_CERT_IMPORT) {
        if(!memchr(q->path,0,sizeof(q->path)))return -EINVAL;
        struct ciuki_trust_cert *c=malloc(sizeof(*c));if(!c)return -ENOMEM;
        int e=ciuki_trust_read_kind(q->path,c,q->store==CP_CERT_ROOTS || q->store==CP_CERT_INTERMEDIATE);
        if(!e)describe(c,&v->candidate);
        if(!e && q->operation==CP_CERT_IMPORT) {
            if(!memchr(q->id,0,sizeof(q->id)) || strcmp(q->id,c->id))e=-EAGAIN;
            else e=ciuki_trust_install_kind(root,c,q->store==CP_CERT_ROOTS || q->store==CP_CERT_INTERMEDIATE);
        }
        free(c);if(e)return e;
    } else if(q->operation==CP_CERT_REMOVE || q->operation==CP_CERT_EXPORT) {
        if(!memchr(q->id,0,sizeof(q->id)) || !ciuki_trust_id(q->id))return -EINVAL;
        if(q->operation==CP_CERT_REMOVE) { int e=ciuki_trust_remove(root,q->id);if(e)return e; }
        else {
            char source[512];if(snprintf(source,sizeof(source),"%s/%s.cer",root,q->id)>=(int)sizeof(source) || !memchr(q->path,0,sizeof(q->path)))return -EINVAL;
            struct ciuki_trust_cert *c=malloc(sizeof(*c));if(!c)return -ENOMEM;
            int e=ciuki_trust_read_kind(source,c,q->store==CP_CERT_ROOTS || q->store==CP_CERT_INTERMEDIATE);
            if(!e && strcmp(c->id,q->id))e=-EAGAIN;
            /* Export refuses an existing destination. No silent overwrite. */
            int fd=e ? -1 : open(q->path,O_WRONLY|O_CREAT|O_EXCL,0600);
            if(fd<0 && !e)e=-errno;
            if(fd>=0) {
                size_t at=0;
                while(at<c->bytes) { ssize_t n=write(fd,c->der+at,c->bytes-at);if(n<0 && errno==EINTR)continue;if(n<=0) { e=n<0 ? -errno : -EIO;break; }at+=(size_t)n; }
                if(!e && fsync(fd))e=-errno;if(close(fd) && !e)e=-errno;
                if(e)unlink(q->path);
            }
            free(c);if(e)return e;
        }
    } else if(q->operation!=CP_CERT_READ)return -EINVAL;
    struct ciuki_trust_cert *certs[CIUKI_TRUST_MAX];unsigned count=0;
    int e=ciuki_trust_load_kind(root,certs,&count,q->store==CP_CERT_ROOTS || q->store==CP_CERT_INTERMEDIATE);if(e)return e;
    v->count=count;
    for(unsigned i=0;i<count;i++) { describe(certs[i],&v->rows[i]);free(certs[i]); }
    /* Stable order and identity when an unrelated certificate is removed. */
    for(unsigned i=0;i<count;i++)for(unsigned j=i+1;j<count;j++)if(strcmp(v->rows[i].id,v->rows[j].id)>0) {
        struct cp_cert_info tmp=v->rows[i];v->rows[i]=v->rows[j];v->rows[j]=tmp;
    }
    return 0;
}
int cp_cert_run(const char *root,const struct cp_cert_request *q,struct cp_cert_view *v)
{
    memset(v,0,sizeof(*v));v->operation=q->operation;
    struct internet_profile_lock *lock=NULL;
    if(q->operation==CP_CERT_IMPORT || q->operation==CP_CERT_REMOVE) {
        lock=calloc(1,sizeof(*lock));if(!lock) { v->error=-ENOMEM;return v->error; }
        if(internet_profile_lock(root,lock)) { v->error=-errno;free(lock);return v->error; }
    }
    if(q->store>=CP_CERT_STORES)v->error=-EINVAL;
    else if(q->store==CP_CERT_PERSONAL)v->error=personal(root,q,v);
    else {
        char directory[512];static const char *const names[]={"","Personal","Other People","Intermediate","Publishers"}; /* l10n-ignore: certificate id and store directory names */
        if(q->store) {
            if(snprintf(directory,sizeof(directory),"%s/%s",root,names[q->store])>=(int)sizeof(directory))v->error=-ENAMETOOLONG;
            else if(q->operation==CP_CERT_IMPORT && mkdir(directory,0700) && errno!=EEXIST)v->error=-errno;
        } else snprintf(directory,sizeof(directory),"%s",root);
        if(!v->error)v->error=run(directory,q,v);
    }
    if(lock) { internet_profile_unlock(lock);free(lock); }
    return v->error;
}
