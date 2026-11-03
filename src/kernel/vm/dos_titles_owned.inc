/* Explicit DOS installer records in the private C: journal. A publisher
 * writes ID.TMP, then renames to ID.OWN after installing its exact file list.
 * No source/base file and no directory is ever deleted through this path. */
static int title_order(const char *a,const char *b)
{ while(*a && *a==*b){a++;b++;}return (unsigned char)*a-(unsigned char)*b; }
static void title_copy_path(char *out,const char *in)
{ memcpy(out,in,strlen(in)+1); }
static const char *title_dot(const char *s)
{ while(*s && *s!='.')s++;return *s ? s : 0; }
struct title_record {
    char root[260],files[DOS_TITLE_FILES_MAX][260];
    bool shared[DOS_TITLE_FILES_MAX];
    unsigned count;
};
static bool title_path(const char *p)
{
    if(!p || p[0]!='C' || p[1]!=':' || p[2]!='\\' || strlen(p)>=260)return false;
    p+=3;if(!*p)return true;
    while(*p){char name[13];unsigned n=0;
        while(*p && *p!='\\'){if(n>=12)return false;name[n++]=*p++;}
        name[n]=0;if(!dos_title_name_valid(name) || path_equal(name,".") || path_equal(name,".."))return false;
        if(*p && !*++p)return false;
    }
    return true;
}
static int title_lookup(struct dos_titles_disk *t,const char *path,struct fat_entry *out)
{
    if(!title_path(path) || !path[3])return -FS_EINVAL;
    const char *p=path+3;uint32_t directory=t->fat.root;
    while(*p){char name[13];unsigned n=0;
        while(*p && *p!='\\')name[n++]=*p++;name[n]=0;
        int e=fat_lookup(&t->fat,directory,name,out);if(e)return e;
        if(*p){if(!(out->attr&FAT_ATTR_DIR))return -FS_ENOTDIR;directory=out->first;p++;}
    }
    return 0;
}
static bool title_id(const char *id)
{ return dos_title_name_valid(id) && strlen(id)<=8 && !title_dot(id); }
bool dos_title_identity_valid(const char *id)
{ return id && (!strncmp(id,"OWN:",4) ? title_id(id+4) : dos_title_name_valid(id)); }
static int title_record_entry(struct dos_titles_disk *t,const char *id,struct fat_entry *entry)
{
    if(!title_id(id))return -FS_EINVAL;
    struct fat_entry folder;int e=fat_lookup(&t->fat,t->fat.root,DOS_TITLES_RECORDS,&folder);
    if(!e && !(folder.attr&FAT_ATTR_DIR))e=-FS_ENOTDIR;
    char name[13];unsigned n=0;while(id[n]){name[n]=id[n];n++;}memcpy(name+n,".OWN",5);
    return e ? e : fat_lookup(&t->fat,folder.first,name,entry);
}
struct title_reader { uint32_t at; size_t size; unsigned used; uint8_t bytes[512]; };
static int title_line(struct dos_titles_disk *t,const struct fat_entry *entry,struct title_reader *reader,char *out,unsigned cap)
{
    unsigned n=0;
    while(reader->at<entry->size){
        if(reader->used==reader->size){
            reader->used=0;reader->size=0;
            int e=fat_read(&t->fat,entry,reader->at,reader->bytes,sizeof(reader->bytes),&reader->size);
            if(e || !reader->size)return e ? e : -FS_EIO;
        }
        char c=(char)reader->bytes[reader->used++];reader->at++;
        if(c=='\n'){if(n && out[n-1]=='\r')n--;out[n]=0;return 1;}
        if(!c || n+1>=cap)return -FS_EINVAL;out[n++]=c;
    }
    return n ? -FS_EINVAL : 0;
}
static int title_read(struct dos_titles_disk *t,const char *id,struct title_record *r,struct fat_entry *entry)
{
    int e=title_record_entry(t,id,entry);if(e)return e;
    if(entry->attr&FAT_ATTR_DIR || entry->size>(DOS_TITLE_FILES_MAX+2u)*264u)return -FS_EINVAL;
    char line[264];struct title_reader reader={0};r->count=0;
    e=title_line(t,entry,&reader,line,sizeof(line));if(e!=1 || title_order(line,"CIUKDOS1"))return -FS_EINVAL;
    e=title_line(t,entry,&reader,r->root,sizeof(r->root));if(e!=1 || !title_path(r->root))return -FS_EINVAL;
    while((e=title_line(t,entry,&reader,line,sizeof(line)))>0){
        if(r->count==DOS_TITLE_FILES_MAX || (line[0]!='O' && line[0]!='S') || (line[1]!='\t' && line[1]!=' ') || !title_path(line+2) || !line[5])return -FS_EINVAL;
        for(unsigned i=0;i<r->count;i++)if(path_equal(r->files[i],line+2))return -FS_EINVAL;
        r->shared[r->count]=line[0]=='S';title_copy_path(r->files[r->count++],line+2);
    }
    return e ? e : r->count ? 0 : -FS_EINVAL;
}
static bool title_system(const char *p)
{
    static const char *const roots[]={"C:\\CIUKOWN","C:\\SYSTEM","C:\\WINDOWS","C:\\DOS","C:\\COMMAND.COM","C:\\CONFIG.SYS","C:\\AUTOEXEC.BAT"};
    for(unsigned i=0;i<sizeof(roots)/sizeof(*roots);i++){
        size_t n=strlen(roots[i]);if(!strncmp(p,roots[i],n) && (!p[n] || p[n]=='\\'))return true;
    }
    return false;
}
static struct dos_titles_disk *title_base(struct dos_titles_disk *t,int *error)
{
    struct dos_titles_disk *b=fs_contig_alloc(sizeof(*b));if(!b){*error=-FS_ENOMEM;return 0;}
    memset(b,0,sizeof(*b));b->base_read=t->base_read;b->base_ctx=t->base_ctx;b->base_sectors=t->base_sectors;b->cache=t->cache;
    *error=mount(b,false);return b;
}
static int title_prove(struct dos_titles_disk *t,struct dos_titles_disk *base,const struct title_record *r,uint32_t *bytes,unsigned *programs,bool removing)
{
    *bytes=0;*programs=0;
    for(unsigned i=0;i<r->count;i++){
        if(r->shared[i])continue;
        const char *p=r->files[i];if(title_system(p))return -FS_EACCES;
        struct fat_entry entry;int e=title_lookup(base,p,&entry);
        if(!e)return -FS_EACCES; /* every base file, even a replaced one, stays */
        if(e!=-FS_ENOENT && e!=-FS_ENOTDIR)return e;
        e=title_lookup(t,p,&entry);if(e==-FS_ENOENT)continue;if(e)return e;
        if((entry.attr&FAT_ATTR_DIR) || (removing && (entry.attr&FAT_ATTR_RO)))return -FS_EACCES;
        uint32_t size=0;unsigned progs=0;e=program_tree_walk(&t->fat,&entry,false,&size,&progs);if(e)return e;
        if(UINT32_MAX-*bytes<size)return -FS_EFBIG;*bytes+=size;*programs+=progs;
    }
    return 0;
}
static void title_offer(struct dos_title *out,unsigned cap,unsigned *count,bool *more,
    const char *after,const char *id,const char *root,uint32_t bytes,unsigned programs)
{
    if(after && title_order(id,after)<=0)return;
    unsigned at=0;while(at<*count && title_order(out[at].name,id)<0)at++;
    if(*count==cap)*more=true;if(at==cap)return;
    unsigned end=*count<cap ? (*count)++ : cap-1;
    while(end>at){out[end]=out[end-1];end--;}
    memset(&out[at],0,sizeof(out[at]));dos_title_copy(out[at].name,id);
    out[at].kib=(bytes/1024u+(bytes%1024u!=0));out[at].programs=programs;title_copy_path(out[at].location,root);
}
static bool title_contains(const char *root,const char *path)
{ size_t n=strlen(root);return !strncmp(root,path,n) && (!path[n] || path[n]=='\\'); }
/* Never broaden an explicit claim into inferred ownership of its parent.
 * Check all records, independently of which inventory page is being built. */
static int title_claimed(struct dos_titles_disk *t,const char *root,struct title_record *r)
{
    struct fat_entry folder,entry;int e=fat_lookup(&t->fat,t->fat.root,DOS_TITLES_RECORDS,&folder);
    if(e==-FS_ENOENT)return 0;if(e)return e;
    if(!(folder.attr&FAT_ATTR_DIR))return -FS_ENOTDIR;
    uint32_t cursor=0;unsigned budget=16384;
    while(!(e=fat_next(&t->fat,folder.first,&cursor,&entry))){
        if(!budget--)return -FS_ELOOP;
        const char *name=entry.alias[0] ? entry.alias : entry.name,*dot=title_dot(name);
        if(!dot || !path_equal(dot,".OWN") || (entry.attr&FAT_ATTR_DIR))continue;
        unsigned n=(unsigned)(dot-name);if(!n || n>8)continue;
        char id[13];memcpy(id,name,n);id[n]=0;
        struct fat_entry record;e=title_read(t,id,r,&record);if(e)return e;
        if(title_contains(root,r->root))return 1;
        for(unsigned i=0;i<r->count;i++)if(title_contains(root,r->files[i]))return 1;
        fs_service();
    }
    return e==-FS_ENOENT ? 0 : e;
}
static int title_inferred(struct dos_titles_disk *t,struct dos_titles_disk *base,const char *name,
    struct title_record *r,struct fat_entry *entry,uint32_t *bytes,unsigned *programs)
{
    if(!dos_title_name_valid(name))return -FS_EINVAL;
    char root[260]="C:\\GAME\\";memcpy(root+8,name,strlen(name)+1);
    int e=title_lookup(base,root,entry);
    if(!e)return -FS_EACCES; /* including replaced files or base directories */
    if(e!=-FS_ENOENT && e!=-FS_ENOTDIR)return e;
    e=title_claimed(t,root,r);if(e)return e<0 ? e : -FS_EACCES;
    e=title_lookup(t,root,entry);if(e)return e;
    if(!(entry->attr&FAT_ATTR_DIR))return -FS_ENOTDIR;
    return program_tree_walk(&t->fat,entry,false,bytes,programs);
}
/* Sorted bounded selection by stable identity. Candidate directory order is never
 * a cursor, so a deleted record does not skip its successor on the next page. */
int dos_titles_page(struct dos_titles_disk *t,struct dos_title *out,unsigned cap,unsigned *count,const char *after,bool *more)
{
    if(!t || !out || !cap || !count || !more || (after && *after && !dos_title_identity_valid(after)))return -FS_EINVAL;
    *count=0;*more=false;int e=mount(t,false),base_error=0;
    struct dos_titles_disk *base=0;struct title_record *r=0;
    struct fat_entry folder,entry;uint32_t cursor=0;
    if(!e){r=fs_contig_alloc(sizeof(*r));if(!r)e=-FS_ENOMEM;}
    if(!e){base=title_base(t,&base_error);e=base_error;}
    if(!e)e=fat_lookup(&t->fat,t->fat.root,DOS_TITLES_RECORDS,&folder);
    if(e==-FS_ENOENT){e=0;goto inferred;}
    if(!e && !(folder.attr&FAT_ATTR_DIR))e=-FS_ENOTDIR;
    unsigned budget=16384;
    while(!e && !(e=fat_next(&t->fat,folder.first,&cursor,&entry))){
        if(!budget--){e=-FS_ELOOP;break;}
        const char *name=entry.alias[0] ? entry.alias : entry.name;const char *dot=title_dot(name);
        if(!dot || !path_equal(dot,".OWN") || (entry.attr&FAT_ATTR_DIR))continue;
        char id[13];unsigned n=(unsigned)(dot-name);if(!n || n>8)continue;memcpy(id,name,n);id[n]=0;
        if(!title_id(id))continue;
        struct fat_entry manifest;e=title_read(t,id,r,&manifest);if(e)break;
        uint32_t bytes=0;unsigned programs=0;e=title_prove(t,base,r,&bytes,&programs,false);if(e)break;
        char identity[13]="OWN:";memcpy(identity+4,id,n+1);
        title_offer(out,cap,count,more,after,identity,r->root,bytes,programs);
        fs_service();
    }
    if(e==-FS_ENOENT)e=0;
inferred:
    if(!e)e=fat_lookup(&t->fat,t->fat.root,DOS_TITLES_FOLDER,&folder);
    if(e==-FS_ENOENT || e==-FS_ENOTDIR){e=0;goto done;}
    if(!e && !(folder.attr&FAT_ATTR_DIR))goto done;
    cursor=0;budget=16384;
    while(!e && !(e=fat_next(&t->fat,folder.first,&cursor,&entry))){
        if(!budget--){e=-FS_ELOOP;break;}
        const char *name=entry.alias[0] ? entry.alias : entry.name;
        if(!(entry.attr&FAT_ATTR_DIR) || !dos_title_name_valid(name) || (after && title_order(name,after)<=0))continue;
        char id[13];dos_title_copy(id,name);uint32_t bytes=0;unsigned programs=0;struct fat_entry title;
        e=title_inferred(t,base,id,r,&title,&bytes,&programs);
        if(e==-FS_EACCES){e=0;continue;}if(e)break;if(!programs)continue;
        char root[260]="C:\\GAME\\";memcpy(root+8,id,strlen(id)+1);
        title_offer(out,cap,count,more,after,id,root,bytes,programs);fs_service();
    }
    if(e==-FS_ENOENT)e=0;
done:
    if(base){e=finish(base,e,false);fs_contig_free(base,sizeof(*base));}
    if(r)fs_contig_free(r,sizeof(*r));return finish(t,e,false);
}
int dos_titles_list(struct dos_titles_disk *t,struct dos_title *out,unsigned cap,unsigned *count)
{ bool more=false;int e=dos_titles_page(t,out,cap,count,0,&more);return !e && more ? -FS_ENOSPC : e; }
static int title_shared(struct dos_titles_disk *t,const char *id,struct title_record *r)
{
    struct fat_entry folder,entry;int e=fat_lookup(&t->fat,t->fat.root,DOS_TITLES_RECORDS,&folder);if(e)return e;
    struct title_record *other=fs_contig_alloc(sizeof(*other));if(!other)return -FS_ENOMEM;
    uint32_t cursor=0;unsigned budget=16384;
    while(!(e=fat_next(&t->fat,folder.first,&cursor,&entry))){
        if(!budget--){e=-FS_ELOOP;break;}
        const char *name=entry.alias[0] ? entry.alias : entry.name,*dot=title_dot(name);
        if(!dot || !path_equal(dot,".OWN") || (entry.attr&FAT_ATTR_DIR))continue;
        unsigned n=(unsigned)(dot-name);if(!n || n>8)continue;
        char other_id[13];memcpy(other_id,name,n);other_id[n]=0;
        if(path_equal(id,other_id))continue;
        struct fat_entry record;e=title_read(t,other_id,other,&record);if(e)break;
        for(unsigned i=0;i<r->count;i++)for(unsigned j=0;j<other->count;j++)
            if(path_equal(r->files[i],other->files[j]))r->shared[i]=true;
        fs_service();
    }
    if(e==-FS_ENOENT)e=0;fs_contig_free(other,sizeof(*other));return e;
}
static int title_remove_owned(struct dos_titles_disk *t,const char *id,uint32_t *kib)
{
    if(!t || !kib || !title_id(id))return -FS_EINVAL;
    *kib=0;if(!t->save || t->save->readonly)return -FS_EROFS;
    struct title_record *r=fs_contig_alloc(sizeof(*r));if(!r)return -FS_ENOMEM;
    struct fat_entry record;uint32_t bytes=0;unsigned programs=0;int e=mount(t,false),base_error=0;
    if(!e)e=title_read(t,id,r,&record);
    if(!e && (record.attr&FAT_ATTR_RO))e=-FS_EACCES;
    struct dos_titles_disk *base=0;
    if(!e){base=title_base(t,&base_error);e=base_error;}
    if(!e)e=title_shared(t,id,r);
    if(!e)e=title_prove(t,base,r,&bytes,&programs,true);
    if(base){e=finish(base,e,false);fs_contig_free(base,sizeof(*base));}
    e=finish(t,e,false);
    if(!e)e=mount(t,true);
    /* All writes are to one private journal transaction; a failed mutation
     * is discarded on replay, including the FAT clean flags and record. */
    for(unsigned i=0;!e && i<r->count;i++){
        if(r->shared[i])continue;
        struct fat_entry file;e=title_lookup(t,r->files[i],&file);
        if(e==-FS_ENOENT){e=0;continue;}
        if(!e)e=fat_remove(&t->fat,&file,false);
    }
    if(!e)e=title_record_entry(t,id,&record);
    if(!e)e=fat_remove(&t->fat,&record,false);
    e=finish(t,e,true);fs_contig_free(r,sizeof(*r));
    if(!e)*kib=(bytes/1024u+(bytes%1024u!=0));return e;
}
int dos_titles_remove(struct dos_titles_disk *t,const char *identity,uint32_t *kib)
{
    if(!t || !kib || !dos_title_identity_valid(identity))return -FS_EINVAL;
    *kib=0;if(!t->save || t->save->readonly)return -FS_EROFS;
    if(!strncmp(identity,"OWN:",4))return title_remove_owned(t,identity+4,kib);
    struct title_record *r=fs_contig_alloc(sizeof(*r));if(!r)return -FS_ENOMEM;
    int e=mount(t,false),base_error=0;struct dos_titles_disk *base=0;
    if(!e){base=title_base(t,&base_error);e=base_error;}
    struct fat_entry entry;uint32_t bytes=0;unsigned programs=0;
    if(!e)e=title_inferred(t,base,identity,r,&entry,&bytes,&programs);
    if(!e && !programs)e=-FS_ENOENT;
    if(base){e=finish(base,e,false);fs_contig_free(base,sizeof(*base));}
    e=finish(t,e,false);fs_contig_free(r,sizeof(*r));
    if(e)return e;
    e=mount(t,true);
    char root[260]="C:\\GAME\\";memcpy(root+8,identity,strlen(identity)+1);
    if(!e)e=title_lookup(t,root,&entry);
    if(!e)e=program_tree_walk(&t->fat,&entry,true,&bytes,0);
    e=finish(t,e,true);
    if(!e)*kib=bytes/1024u+(bytes%1024u!=0);return e;
}
