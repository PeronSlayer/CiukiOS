/* Exact-file installer registration, private to programs.c. SPDX-License-Identifier: MIT
 * The .own -> .rem rename is the durable removal intent. The record survives
 * every partial deletion and is retired only after the UI's persistence step.
 * Files added later or changed since registration are never inferred owned. */
#define OWN_MAGIC "CIUKOWN1"
struct own_header {
    char magic[8],name[64],key[260],location[260];
    uint32_t kind,count;
};
struct own_file { char path[260]; uint32_t shared,size,hash; };
struct own_record { struct own_header h; struct own_file files[CP_PROGRAM_FILES_MAX]; };
struct cp_program_cleanup { struct own_record record; };
static int own_id(const char *id)
{
    if(!id || !*id || strlen(id)>=64)return 0;
    for(const char *p=id;*p;p++)if(!((*p>='a' && *p<='z') || (*p>='A' && *p<='Z') || (*p>='0' && *p<='9') || *p=='-' || *p=='_'))return 0;
    return 1;
}
static int own_directory(struct cp_program_store *s,char full[1024])
{
    char profile[260],relative[320];
    if(!s->profile || !normal(s->profile,profile) || !cp_program_contains("/Windows/Profiles",profile) || !strcasecmp(profile,"/Windows/Profiles"))return -EPERM;
    int n=snprintf(relative,sizeof(relative),"%s/AppData/Installations",profile);
    return n<0 || n>=(int)sizeof(relative) ? -ENAMETOOLONG : path(s,relative,full,1024);
}
static int own_path(struct cp_program_store *s,const char *id,const char *ext,char full[1024])
{
    if(!own_id(id))return -EINVAL;
    char folder[1024],canonical[64];int e=own_directory(s,folder);if(e)return e;
    unsigned i=0;for(;id[i];i++)canonical[i]=id[i]>='A' && id[i]<='Z' ? (char)(id[i]+'a'-'A') : id[i];canonical[i]=0;
    int n=snprintf(full,1024,"%s/%s.%s",folder,canonical,ext);
    return n<0 || n>=1024 ? -ENAMETOOLONG : 0;
}
static int own_sync(const char *file)
{
    char parent[1024];if(strlen(file)>=sizeof(parent))return -ENAMETOOLONG;
    strcpy(parent,file);char *slash=strrchr(parent,'/');if(!slash)return -EINVAL;
    if(slash==parent)slash[1]=0;else *slash=0;
    int fd;
    while((fd=open(parent,O_RDONLY))<0){
        if(errno!=ENOENT)return -errno;
        slash=strrchr(parent,'/');if(!slash || !strcmp(parent,"/"))return -ENOENT;
        if(slash==parent)slash[1]=0;else *slash=0;
    }
    int e=fsync(fd) ? -errno : 0;if(close(fd) && !e)e=-errno;return e;
}
/* Check every component on the host too: lstat of the final component alone
 * would permit an intermediate symlink to redirect an exact owned path. */
static int own_components_type(const char *full,int directory)
{
    char p[1024];if(strlen(full)>=sizeof(p))return -ENAMETOOLONG;
    strcpy(p,full);
    for(char *x=p+1;;x++)if(*x=='/' || !*x){
        char c=*x;*x=0;struct stat st;int e=program_stat(p,&st) ? -errno : 0;*x=c;
        if(e)return e;
        if((c || directory) ? !S_ISDIR(st.st_mode) : !S_ISREG(st.st_mode))return -EINVAL;
        if(!c)break;
    }
    return 0;
}
static int own_allowed(struct cp_program_store *s,const char *relative)
{
    char p[260];if(!normal(relative,p) || strcmp(p,relative))return 0;
    if(cp_program_contains("/Windows/Profiles",p) && (!s->profile || !cp_program_contains(s->profile,p)))return 0;
    /* Per-user shortcuts and app data are allowed only in the current profile.
     * Other Windows paths, the base, and shipped tools remain protected. */
    if(s->profile && cp_program_contains(s->profile,p))return !cp_program_contains("/System",p);
    if(cp_program_contains("/Windows/Desktop",p) || cp_program_contains("/Windows/Start Menu/Programs",p)){
        const char *ext=strrchr(p,'.');return ext && (!strcasecmp(ext,".lnk") || !strcasecmp(ext,".ciuki"));
    }
    return !system_path(p) && !cp_program_contains("/Windows/Profiles",p);
}
static int own_root_allowed(struct cp_program_store *s,const char *location)
{
    char p[260],profile[260];if(!normal(location,p))return 0;
    if(cp_program_contains("/Windows/Profiles",p))
        return s->profile && normal(s->profile,profile) &&
            cp_program_contains("/Windows/Profiles",profile) && strcasecmp(profile,"/Windows/Profiles") &&
            cp_program_contains(profile,p) && strcasecmp(profile,p);
    return !system_path(p);
}
static int own_fingerprint(struct cp_program_store *s,struct own_file *r,int probe)
{
    char canonical[260];
    if(!normal(r->path,canonical) || strcmp(canonical,r->path) || (!r->shared && !own_allowed(s,r->path)))return -EPERM;
    char full[1024];int e=path(s,r->path,full,sizeof(full));if(e)return e;
    e=own_components_type(full,0);if(e)return e;
    struct stat st;if(program_stat(full,&st))return -errno;
    if(st.st_size<0 || (uint64_t)st.st_size>UINT32_MAX)return -EFBIG;
    if(probe && !(st.st_mode&0222))return -EACCES;
    if(probe){e=s->check_remove ? s->check_remove(s->ctx,r->path) : program_delete_check(full);if(e)return e;}
    int fd=open(full,probe ? O_RDWR : O_RDONLY);if(fd<0)return errno==ETXTBSY ? -EBUSY : -errno;
    uint32_t hash=2166136261u;unsigned char bytes[512];ssize_t n;
    while((n=read(fd,bytes,sizeof(bytes)))>0)for(ssize_t i=0;i<n;i++)hash=(hash^bytes[i])*16777619u;
    if(n<0)e=-errno;if(close(fd) && !e)e=-errno;
    if(!e){r->hash=hash;r->size=(uint32_t)st.st_size;}return e;
}
static int own_read(struct cp_program_store *s,const char *id,struct own_record *r,int *removing)
{
    char full[1024];int e=own_path(s,id,"rem",full);if(e)return e;
    *removing=1;FILE *f=fopen(full,"rb");
    if(!f && errno==ENOENT){*removing=0;e=own_path(s,id,"own",full);if(e)return e;f=fopen(full,"rb");}
    if(!f)return -errno;
    e=own_components_type(full,0);
    if(!e && fread(&r->h,1,sizeof(r->h),f)!=sizeof(r->h))e=-EINVAL;
    if(!e && (memcmp(r->h.magic,OWN_MAGIC,8) || !r->h.count || r->h.count>CP_PROGRAM_FILES_MAX ||
        !memchr(r->h.name,0,sizeof(r->h.name)) || !r->h.name[0] || !memchr(r->h.key,0,sizeof(r->h.key)) ||
        !memchr(r->h.location,0,sizeof(r->h.location)) || r->h.kind>DESK_PROGRAM_NATIVE || r->h.kind==DESK_PROGRAM_GAME))e=-EINVAL;
    if(!e && fread(r->files,sizeof(r->files[0]),r->h.count,f)!=r->h.count)e=-EINVAL;
    if(!e && (fgetc(f)!=EOF || ferror(f)))e=-EINVAL;
    for(unsigned i=0;!e && i<r->h.count;i++){
        if(!memchr(r->files[i].path,0,sizeof(r->files[i].path)) || r->files[i].shared>1 || (!r->files[i].shared && !own_allowed(s,r->files[i].path)))e=-EINVAL;
        char canonical[260];if(!e && (!normal(r->files[i].path,canonical) || strcmp(canonical,r->files[i].path)))e=-EINVAL;
        for(unsigned j=0;!e && j<i;j++)if(!strcasecmp(r->files[i].path,r->files[j].path))e=-EINVAL;
    }
    if(fclose(f) && !e)e=-errno;return e;
}
static int own_next(DIR *d,char id[64])
{
    struct dirent *ent;
    while((ent=readdir(d))){
        const char *dot=strrchr(ent->d_name,'.');if(!dot || (strcasecmp(dot,".own") && strcasecmp(dot,".rem")))continue;
        size_t n=(size_t)(dot-ent->d_name);if(!n || n>=64)return -EINVAL;
        memcpy(id,ent->d_name,n);id[n]=0;for(size_t i=0;i<n;i++)if(id[i]>='A' && id[i]<='Z')id[i]+='a'-'A';return own_id(id) ? 1 : -EINVAL;
    }
    return errno ? -errno : 0;
}
static int own_attach(struct cp_program_store *s,struct desk_uninstall_entry *entry)
{
    char folder[1024];int e=own_directory(s,folder);if(e==-EPERM)return 0;if(e)return e;
    e=own_components_type(folder,1);if(e==-ENOENT)return 0;if(e)return e;
    DIR *d=opendir(folder);if(!d)return errno==ENOENT ? 0 : -errno;
    struct own_record *r=malloc(sizeof(*r));if(!r){closedir(d);return -ENOMEM;}
    char id[64];int next=0,removing;
    errno=0;
    while((next=own_next(d,id))>0){
        e=own_read(s,id,r,&removing);if(e)break;
        if((r->h.key[0] && entry->key[0] && !strcmp(r->h.key,entry->key)) || (!entry->key[0] && !strcasecmp(r->h.location,entry->location))){snprintf(entry->ownership,sizeof(entry->ownership),"%s",id);
            if(!entry->location[0])snprintf(entry->location,sizeof(entry->location),"%s",r->h.location);break;}
        errno=0;
    }
    if(next<0 && !e)e=next;
    free(r);closedir(d);return e;
}
static int own_registry_key(const char *key,unsigned kind)
{
    if(!*key)return 1;if(kind!=DESK_PROGRAM_WIN32)return 0;
    if(!strncmp(key,"HKCU/",5))key+=5;
    return *key && strlen(key)<255 && !strchr(key,'/') && !strchr(key,'\\');
}
/* Explicit ownership also protects its shared parent from a stale inferred
 * entry. It is never safe to remove that parent as a whole tree. */
static int own_blocks_inferred(struct cp_program_store *s,const char *location)
{
    char folder[1024];int e=own_directory(s,folder);if(e==-EPERM)return 0;if(e)return e;
    e=own_components_type(folder,1);if(e==-ENOENT)return 0;if(e)return e;
    DIR *d=opendir(folder);if(!d)return errno==ENOENT ? 0 : -errno;
    struct own_record *r=malloc(sizeof(*r));if(!r){closedir(d);return -ENOMEM;}
    char id[64];int next=0,removing;errno=0;
    while((next=own_next(d,id))>0){
        e=own_read(s,id,r,&removing);if(e)break;
        if(cp_program_contains(location,r->h.location)){e=1;break;}
        for(unsigned i=0;i<r->h.count;i++)if(cp_program_contains(location,r->files[i].path)){e=1;break;}
        if(e)break;errno=0;
    }
    if(next<0 && !e)e=next;free(r);closedir(d);return e;
}
int cp_program_register(struct cp_program_store *s,const char *id,const struct desk_uninstall_entry *entry,const struct cp_program_file *files,unsigned count)
{
    if(!s || !entry || !files || !own_id(id) || !count || count>CP_PROGRAM_FILES_MAX ||
        entry->kind>DESK_PROGRAM_NATIVE || entry->kind==DESK_PROGRAM_GAME || !entry->name[0] ||
        !memchr(entry->name,0,sizeof(entry->name)) || !memchr(entry->key,0,sizeof(entry->key)) || !memchr(entry->location,0,sizeof(entry->location)))return -EINVAL;
    if(!own_registry_key(entry->key,entry->kind))return -EINVAL;
    if(entry->system_component || entry->no_remove || !own_root_allowed(s,entry->location))return -EPERM;
    struct own_record *r=calloc(1,sizeof(*r));if(!r)return -ENOMEM;
    memcpy(r->h.magic,OWN_MAGIC,8);strcpy(r->h.name,entry->name);strcpy(r->h.key,entry->key);
    int e=normal(entry->location,r->h.location) ? 0 : -EINVAL;
    r->h.kind=entry->kind;r->h.count=count;
    for(unsigned i=0;!e && i<count;i++){
        if(!normal(files[i].path,r->files[i].path)){e=-EINVAL;break;}
        for(unsigned j=0;j<i;j++)if(!strcasecmp(r->files[j].path,r->files[i].path))e=-EINVAL;
        if(e)break;
        r->files[i].shared=!!files[i].shared;e=own_fingerprint(s,&r->files[i],0);
    }
    char full[1024],temporary[1024],folder[1024];
    if(!e)e=own_path(s,id,"own",full);
    if(!e)e=own_path(s,id,"rem",temporary);
    struct stat existing;
    if(!e){if(!program_stat(full,&existing))e=-EEXIST;else if(errno!=ENOENT)e=-errno;}
    if(!e){if(!program_stat(temporary,&existing))e=-EEXIST;else if(errno!=ENOENT)e=-errno;}
    if(!e)e=own_directory(s,folder);
    if(!e){char *slash=strrchr(folder,'/');*slash=0;if(mkdir(folder,0700) && errno!=EEXIST)e=-errno;*slash='/';}
    if(!e && mkdir(folder,0700) && errno!=EEXIST)e=-errno;
    if(!e)e=own_components_type(folder,1);
    if(!e)e=own_path(s,id,"tmp",temporary);
    if(!e && unlink(temporary) && errno!=ENOENT)e=-errno; /* uncommitted registration from a power cut */
    int fd=-1;
    if(!e){fd=open(temporary,O_WRONLY|O_CREAT|O_EXCL,0600);if(fd<0)e=-errno;}
    if(fd>=0){
        size_t bytes=sizeof(r->h)+count*sizeof(r->files[0]),at=0;
        while(!e && at<bytes){ssize_t n=write(fd,(const char *)r+at,bytes-at);if(n<=0)e=n<0 ? -errno : -EIO;else at+=(size_t)n;}
        if(!e && fsync(fd))e=-errno;if(close(fd) && !e)e=-errno;
        if(!e && rename(temporary,full))e=-errno;
        if(!e)e=own_sync(full);
        if(e)unlink(temporary);
    }
    free(r);return e;
}
/* Count references in all of this user's records before deleting any file.
 * A second record, even one outside the current inventory page, retains it. */
static int own_shared(struct cp_program_store *s,const char *id,const char *file)
{
    char folder[1024];int e=own_directory(s,folder);if(e)return e;
    e=own_components_type(folder,1);if(e==-ENOENT)return 0;if(e)return e;
    DIR *d=opendir(folder);if(!d)return -errno;
    struct own_record *r=malloc(sizeof(*r));if(!r){closedir(d);return -ENOMEM;}
    char other[64];int next=0,removing;errno=0;
    while((next=own_next(d,other))>0){
        if(!strcasecmp(id,other)){errno=0;continue;}
        e=own_read(s,other,r,&removing);if(e)break;
        for(unsigned i=0;i<r->h.count;i++)if(!strcasecmp(file,r->files[i].path)){e=1;break;}
        if(e)break;errno=0;
    }
    if(next<0 && !e)e=next;free(r);closedir(d);return e;
}
static int own_remove(struct cp_program_store *s,const struct desk_uninstall_entry *entry)
{
    struct own_record *r=malloc(sizeof(*r));if(!r)return -ENOMEM;
    int removing=0,e=own_read(s,entry->ownership,r,&removing);
    if(!e && ((r->h.key[0] && strcmp(r->h.key,entry->key)) || strcmp(r->h.location,entry->location)))e=-EAGAIN;
    if(!e && r->h.key[0])e=s->registry_manageable ? s->registry_manageable(s->ctx,r->h.key) : -ENOSYS;
    for(unsigned i=0;!e && i<r->h.count;i++){
        struct own_file *f=&r->files[i];if(f->shared)continue;
        int shared=own_shared(s,entry->ownership,f->path);if(shared<0){e=shared;break;}
        if(shared){f->shared=1;continue;}
        struct own_file now=*f;e=own_fingerprint(s,&now,1);
        if(e==-ENOENT && (removing || (r->h.key[0] && s->registry_check && s->registry_check(s->ctx,r->h.key)==0)))e=0;
        else if(!e && (now.size!=f->size || now.hash!=f->hash))e=-EAGAIN;
    }
    char source[1024],pending[1024];
    if(!e)e=own_path(s,entry->ownership,"own",source);
    if(!e)e=own_path(s,entry->ownership,"rem",pending);
    if(!e && !removing){if(rename(source,pending))e=-errno;else e=own_sync(pending);}
    for(unsigned i=0;!e && i<r->h.count;i++){
        if(r->files[i].shared)continue;
        char full[1024];e=path(s,r->files[i].path,full,sizeof(full));
        if(!e && unlink(full) && errno!=ENOENT)e=-errno;
        if(!e)e=own_sync(full);
    }
    free(r);return e;
}
static int own_prune_group(struct cp_program_store *s,const char *shortcut)
{
    char relative[260];snprintf(relative,sizeof(relative),"%s",shortcut);
    char *slash=strrchr(relative,'/');if(!slash)return -EINVAL;*slash=0;
    while((slash=strrchr(relative,'/')) && start_menu_group(relative,slash+1)){
        char full[1024];int e=path(s,relative,full,sizeof(full));if(e)return e;
        if(rmdir(full)){if(errno==ENOTEMPTY || errno==EEXIST)return 0;if(errno!=ENOENT)return -errno;}
        else {e=own_sync(full);if(e)return e;}
        *slash=0;
    }
    return 0;
}
int cp_program_remove_load(struct cp_program_store *s,const struct desk_uninstall_entry *entry,struct cp_program_cleanup **out)
{
    /* Exact shortcut identities survive in the intent record until the UI
     * has persisted their icon cleanup and the registry deletion is durable. */
    *out=NULL;struct cp_program_cleanup *cleanup=malloc(sizeof(*cleanup));if(!cleanup)return -ENOMEM;
    struct own_record *r=&cleanup->record;
    int removing=0,e=own_read(s,entry->ownership,r,&removing);
    if(!e && !removing)e=-EINVAL;
    for(unsigned i=0;!e && i<r->h.count;i++){
        if(r->files[i].shared)continue;
        int shared=own_shared(s,entry->ownership,r->files[i].path);
        if(shared<0)e=shared;else if(shared)r->files[i].shared=1;
    }
    if(e)free(cleanup);else *out=cleanup;
    return e;
}
void cp_program_remove_icons(struct cp_program_store *s,const struct cp_program_cleanup *cleanup)
{
    const struct own_record *r=&cleanup->record;
    for(unsigned i=0;s->forget_icon && i<r->h.count;i++){
        if(r->files[i].shared)continue;
        const char *ext=strrchr(r->files[i].path,'.');
        if(ext && (!strcasecmp(ext,".lnk") || !strcasecmp(ext,".ciuki")))s->forget_icon(s->ctx,r->files[i].path);
    }
}
int cp_program_remove_commit(struct cp_program_store *s,const struct desk_uninstall_entry *entry,struct cp_program_cleanup *cleanup,int e)
{
    const struct own_record *r=&cleanup->record;
    for(unsigned i=0;!e && i<r->h.count;i++){
        if(r->files[i].shared)continue;
        const char *ext=strrchr(r->files[i].path,'.');
        if(ext && (!strcasecmp(ext,".lnk") || !strcasecmp(ext,".ciuki")))e=own_prune_group(s,r->files[i].path);
    }
    if(!e && r->h.key[0])e=s->registry_forget ? s->registry_forget(s->ctx,r->h.key) : -ENOSYS;
    free(cleanup);
    char full[1024];if(!e)e=own_path(s,entry->ownership,"rem",full);
    if(!e && unlink(full) && errno!=ENOENT)e=-errno;
    return e ? e : own_sync(full);
}
static int own_finish(struct cp_program_store *s,const struct desk_uninstall_entry *entry)
{
    struct cp_program_cleanup *cleanup=NULL;int e=cp_program_remove_load(s,entry,&cleanup);
    if(e)return e;
    cp_program_remove_icons(s,cleanup);
    if(s->persist)e=s->persist(s->ctx);
    return cp_program_remove_commit(s,entry,cleanup,e);
}
static int own_scan(struct cp_program_store *s,struct desk_uninstall_entry *out,unsigned cap,int *n)
{
    char folder[1024];int e=own_directory(s,folder);if(e==-EPERM)return 0;if(e)return e;
    e=own_components_type(folder,1);if(e==-ENOENT)return 0;if(e)return e;
    DIR *d=opendir(folder);if(!d)return errno==ENOENT ? 0 : -errno;
    struct own_record *r=malloc(sizeof(*r));struct desk_uninstall_entry *entry=malloc(sizeof(*entry));
    if(!r || !entry){free(r);free(entry);closedir(d);return -ENOMEM;}
    char id[64];int next=0,removing;errno=0;
    while((next=own_next(d,id))>0){
        e=own_read(s,id,r,&removing);if(e)break;
        int registered=r->h.key[0] && s->registry_check ? s->registry_check(s->ctx,r->h.key) : 0;
        if(registered<0){e=registered;break;}
        if(registered){errno=0;continue;}
        *entry=(struct desk_uninstall_entry){.kind=r->h.kind};
        snprintf(entry->name,sizeof(entry->name),"%s",r->h.name);
        snprintf(entry->location,sizeof(entry->location),"%s",r->h.location);
        if(r->h.key[0])snprintf(entry->key,sizeof(entry->key),"%s",r->h.key);
        else snprintf(entry->key,sizeof(entry->key),"OWN/%s",id);
        snprintf(entry->ownership,sizeof(entry->ownership),"%s",id);
        for(unsigned i=0;i<r->h.count;i++)if(!r->files[i].shared)entry->disk_bytes+=r->files[i].size;
        offer(s,out,cap,n,entry);errno=0;
    }
    if(next<0 && !e)e=next;free(r);free(entry);closedir(d);return e;
}
static int own_line(FILE *f,char *out,size_t cap)
{
    if(!fgets(out,(int)cap,f))return ferror(f) ? -EIO : 0;
    size_t n=strlen(out);if(!n || out[n-1]!='\n')return -EINVAL;
    out[--n]=0;if(n && out[n-1]=='\r')out[--n]=0;return 1;
}
/* The explicit post-install registration workflow accepts a .ciuki-owned
 * manifest selected by the user. It never treats InstallLocation as a file
 * list. Publishers list pre-existing runtimes as shared. */
int cp_program_import(struct cp_program_store *s,const char *manifest)
{
    if(!s || !manifest)return -EINVAL;
    char full[1024];int e=path(s,manifest,full,sizeof(full));if(e)return e;
    FILE *f=fopen(full,"rb");if(!f)return -errno;
    struct own_record *r=calloc(1,sizeof(*r));struct cp_program_file *files=calloc(CP_PROGRAM_FILES_MAX,sizeof(*files));
    struct desk_uninstall_entry *entry=calloc(1,sizeof(*entry));
    if(!r || !files || !entry){free(r);free(files);free(entry);fclose(f);return -ENOMEM;}
    char line[320],id[64];e=own_line(f,line,sizeof(line));
    if(e!=1 || strcmp(line,"CIUKI-INSTALL-1"))e=-EINVAL;else e=0;
    if(!e && own_line(f,id,sizeof(id))!=1)e=-EINVAL;
    if(!e && own_line(f,entry->name,sizeof(entry->name))!=1)e=-EINVAL;
    if(!e){if(own_line(f,line,sizeof(line))!=1)e=-EINVAL;
        else if(!strcmp(line,"win32"))entry->kind=DESK_PROGRAM_WIN32;
        else if(!strcmp(line,"native"))entry->kind=DESK_PROGRAM_NATIVE;
        else if(!strcmp(line,"dos"))entry->kind=DESK_PROGRAM_DOS;else e=-EINVAL;}
    if(!e && own_line(f,entry->key,sizeof(entry->key))!=1)e=-EINVAL;
    if(!e && own_line(f,entry->location,sizeof(entry->location))!=1)e=-EINVAL;
    unsigned count=0;
    while(!e){int next=own_line(f,line,sizeof(line));if(next<=0){e=next;break;}
        if(count==CP_PROGRAM_FILES_MAX){e=-E2BIG;break;}
        const char *p=NULL;
        if(!strncmp(line,"owned\t",6))p=line+6;
        else if(!strncmp(line,"shared\t",7)){p=line+7;files[count].shared=1;}
        if(!p || !normal(p,r->files[count].path)){e=-EINVAL;break;}
        files[count].path=r->files[count].path;count++;
    }
    if(fclose(f) && !e)e=-errno;
    if(!e)e=cp_program_register(s,id,entry,files,count);
    free(r);free(files);free(entry);return e;
}
