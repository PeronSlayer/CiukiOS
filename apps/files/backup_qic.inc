/* Windows 95/98 MSBackup record/segment interchange. Format layout adapted
 * from samuel/datarescue (MIT); copyright 2025-2026 Samuel Stauffer.
 * See qic.NOTICE. QIC-113G alone does not describe the Windows variant.
 * SPDX-License-Identifier: MIT */
#include "qic_codec.h"
#define QIC_SEG 29696u
#define QIC_PAY (QIC_SEG-10u)
#define QIC_MAX (QIC_PAY*30u)
static unsigned q16(const uint8_t *p){return p[0]|(unsigned)p[1]<<8;}
static void qput16(uint8_t *p,unsigned n){p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);}
static int qic_probe(struct bk_work *w,const char *path)
{
    int fd=open_read(w,path);if(fd<0)return fd;uint8_t h[4];int e=io(w,fd,h,4,0);
    int close=w->fs->close(w->fs->ctx,fd);return e ? e : close ? close : !memcmp(h,"VTBL",4);
}
static int qskip(struct bk_work *w,int fd,uint64_t size)
{while(size){unsigned n=size>BK_CHUNK ? BK_CHUNK : (unsigned)size;int e=io(w,fd,w->buffer,n,0);if(e)return e;size-=n;}return 0;}
struct qstream {struct bk_work *w;int fd,compressed,catalog;uint64_t length,total,physical;unsigned used,at;uint8_t *raw,*decoded;};
static void qs_close(struct qstream *s)
{if(s->fd>=0)s->w->fs->close(s->w->fs->ctx,s->fd);free(s->raw);free(s->decoded);s->fd=-1;}
static int qs_open(struct qstream *s,struct bk_work *w,const char *path,uint64_t at,uint64_t physical,uint64_t length,int compressed,int catalog)
{
    *s=(struct qstream){.w=w,.fd=-1,.compressed=compressed,.catalog=catalog,.physical=physical,.length=length};
    s->raw=malloc(QIC_SEG);s->decoded=malloc(QIC_MAX);if(!s->raw || !s->decoded){qs_close(s);return -ENOMEM;}
    s->fd=open_read(w,path);if(s->fd<0){int e=s->fd;qs_close(s);return e;}int e=qskip(w,s->fd,at);if(e)qs_close(s);return e;
}
static int qs_read(struct qstream *s,void *out,unsigned bytes)
{
    uint8_t *p=out;if(bytes>s->length-s->total)return -EILSEQ;
    while(bytes) {
        if(s->at==s->used) {
            if(s->physical<QIC_SEG)return -EILSEQ;
            int e=io(s->w,s->fd,s->raw,QIC_SEG,0);if(e)return e;s->physical-=QIC_SEG;s->at=0;
            if(!s->compressed){memcpy(s->decoded,s->raw,QIC_SEG);s->used=QIC_SEG;}
            else {
                unsigned size=q16(s->raw+8),n=size&32767;uint64_t cumulative=rd64(s->raw);
                if(n>QIC_PAY || !n || cumulative!=s->total)return -EILSEQ;
                if((size&32768) || s->catalog){memcpy(s->decoded,s->raw+10,n);s->used=n;}
                else {size_t got=0;e=qic_expand(s->decoded,QIC_MAX,s->raw+10,n,&got);if(e)return e;s->used=(unsigned)got;if(!got)return -EILSEQ;}
                if(!s->catalog && s->used>s->length-s->total)return -EILSEQ;
            }
        }
        unsigned n=s->used-s->at;if(n>bytes)n=bytes;memcpy(p,s->decoded+s->at,n);s->at+=n;s->total+=n;bytes-=n;p+=n;
    }
    return 0;
}
/* Strict UTF-16: refuse path separators in components and malformed pairs.
 * NUL separators in parent paths become native slash separators. */
static int qdecode(char *out,size_t cap,const uint8_t *p,unsigned bytes,int path)
{
    size_t used=0;if(bytes&1)return -EILSEQ;
    for(unsigned i=0;i<bytes;i+=2) {
        unsigned c=q16(p+i);
        if(!c && path){if(used && out[used-1]!='/'){if(used+1>=cap)return -ENAMETOOLONG;out[used++]='/';}continue;}
        if(c>=0xd800 && c<=0xdbff){if(i+3>=bytes)return -EILSEQ;unsigned lo=q16(p+i+2);if(lo<0xdc00 || lo>0xdfff)return -EILSEQ;c=0x10000+((c-0xd800)<<10)+lo-0xdc00;i+=2;}
        else if(c>=0xdc00 && c<=0xdfff)return -EILSEQ;
        if(c<32 || c=='/' || c=='\\' || c==':')return -EINVAL;
        unsigned n=c<128 ? 1 : c<2048 ? 2 : c<65536 ? 3 : 4;if(used+n>=cap)return -ENAMETOOLONG;
        if(n==1)out[used++]=(char)c;
        else {out[used++]=(char)((n==2 ? 0xc0 : n==3 ? 0xe0 : 0xf0)|(c>>(6*(n-1))));for(unsigned b=n-1;b;b--)out[used++]=(char)(0x80|((c>>(6*(b-1)))&63));}
    }
    if(path && used && out[used-1]=='/')used--;out[used]=0;return 0;
}
static int qtrailer(struct qstream *s,unsigned count)
{while(count--){uint8_t b[6];int e=qs_read(s,b,6);if(e)return e;if(rd32(b)!=0x66996699 || q16(b+4)!=7)return -EILSEQ;}return 0;}
static int qrecord(struct qstream *s,uint8_t *record,unsigned *size)
{
    int e=qs_read(s,record,2);if(e)return e;unsigned n=q16(record)+2;
    if(n<94 || n>FM_PATH*4)return -EILSEQ;
    e=qs_read(s,record+2,n-2);if(e)return e;
    unsigned name=q16(record+0x45);
    if(name&1 || q16(record+0x0c)!=10 || q16(record+0x0f)!=7 || name>n-94 ||
       q16(record+71+name+21)!=n-94-name || q16(record+0x0a)&1)return -EILSEQ;
    *size=n;return 0;
}
struct qscan_buffers {
    uint8_t tables[64][128];
    uint8_t catalog[FM_PATH*4],inline_record[FM_PATH*4],parent_bytes[FM_PATH*4];
    char component[FM_PATH],directory[FM_PATH];
};
static int qic_scan_work(struct bk_work *w,const char *path,struct bk_set *set,int output,struct qscan_buffers *scratch)
{
    struct fm_meta meta;int e=w->fs->stat_path(w->fs->ctx,path,&meta);if(e)return e;
    uint8_t (*tables)[128]=scratch->tables,h[128];unsigned volumes=0;int win98=0;
    int fd=open_read(w,path);if(fd<0)return fd;
    while(!e && volumes<64){e=io(w,fd,h,128,0);if(e)break;if(memcmp(h,"VTBL",4)){win98=!memcmp(h,"MDID",4);break;}memcpy(tables[volumes++],h,128);}
    w->fs->close(w->fs->ctx,fd);if(e)return e;if(!volumes || volumes==64)return -EILSEQ;
    uint64_t head=(volumes+(unsigned)win98)*128u;if(meta.size<=head || (meta.size-head)%QIC_SEG)return -EILSEQ;
    unsigned expected=set->count;uint32_t old_id=set->id;
    if(output<0){struct bk_entry *entries=set->entry;memset(set,0,sizeof(*set));set->entry=entries;}else {
        uint8_t header[BK_HEADER]={0};memcpy(header,"CIUKIBK1",8);wr32(header+8,1);wr32(header+12,expected);wr32(header+16,old_id);
        if((e=io(w,output,header,sizeof(header),1)))return e;
    }
    unsigned index=0;
    for(unsigned volume=0;!e && volume<volumes;volume++) {
        const uint8_t *v=tables[volume];int packed=(v[124]&128)!=0;
        if((packed && (v[124]&63)!=1) || (v[56]&2) || rd32(v+100))return -ENOTSUP;
        for(unsigned i=84;i<92;i++)if(v[i])return -EACCES;
        uint64_t dir=rd32(v+92),data=rd32(v+96),payload=packed ? QIC_PAY : QIC_SEG;
        uint64_t cat_segs=(dir+payload-1)/payload,cat_start=meta.size-cat_segs*QIC_SEG,data_start=head,end=meta.size;
        if(volumes>1){if(!win98 || rd32(v+76)<3 || rd32(v+80)<3)return -EILSEQ;
            data_start=head+(rd32(v+76)-3ull)*QIC_SEG;cat_start=head+(rd32(v+80)-3ull)*QIC_SEG;end=cat_start+cat_segs*QIC_SEG;}
        if(!dir || data_start>=cat_start || cat_start>=end || end>meta.size || dir>64u*1024u*1024u)return -EILSEQ;
        struct qstream ds={.fd=-1},cs={.fd=-1};
        e=qs_open(&ds,w,path,data_start,cat_start-data_start,data,packed,0);
        if(!e)e=qs_open(&cs,w,path,cat_start,end-cat_start,dir,packed,1);
        /* Catalogue segment counters continue past the data region. */
        if(!e && packed)cs.total=data,cs.length=data+dir;
        unsigned drive=v[122]>=1 && v[122]<=26 ? v[122]-1 : 2;
        while(!e && cs.total<cs.length) {
            uint8_t *catalog=scratch->catalog,*inline_record=scratch->inline_record,*parent_bytes=scratch->parent_bytes,signature[4];unsigned n,m;
            e=qrecord(&cs,catalog,&n);if(e)break;
            unsigned name=q16(catalog+0x45),parent=q16(catalog+0x0a);int root=(catalog[14]&64)!=0;
            if(parent>FM_PATH*4){e=-EILSEQ;break;}
            if((e=qs_read(&ds,signature,4)) || (e=qrecord(&ds,inline_record,&m)))break;
            if(rd32(signature)!=0x33cc33cc || n!=m || memcmp(catalog+10,inline_record+10,7) ||
               memcmp(catalog+41,inline_record+41,n-41)){e=-EILSEQ;break;}
            if((e=qs_read(&ds,parent_bytes,parent)))break;
            struct bk_entry entry={.type=catalog[14]&1 ? FM_DIR : FM_FILE,.size=rd32(catalog+17),.time=rd32(catalog+61)};
            if(entry.type==FM_DIR)entry.size=0;
            char *component=scratch->component,*directory=scratch->directory;
            if(root){if(!win98 && name>=6){for(unsigned i=71;i+5<71+name;i+=2)if(catalog[i+2]==':' && !catalog[i+3] && catalog[i]>='A' && catalog[i]<='Z')drive=catalog[i]-'A';}}
            else {
                e=qdecode(component,FM_PATH,catalog+71,name,0);if(!e)e=qdecode(directory,FM_PATH,parent_bytes,parent,1);if(e)break;
                int len=drive==2 ? snprintf(entry.path,sizeof(entry.path),"/%s%s%s",directory,*directory ? "/" : "",component) :
                    snprintf(entry.path,sizeof(entry.path),"/mnt/%c/%s%s%s",'a'+drive,directory,*directory ? "/" : "",component);
                if(len<0 || len>=FM_PATH || !safe_path(entry.path)){e=-EINVAL;break;}
                if(index==BK_MAX_FILES){e=-E2BIG;break;}
                for(unsigned j=0;j<index;j++)if(fm_same_path(entry.path,set->entry[j].path)){e=-EINVAL;break;}
                if(e)break;
                if(output>=0 && (index>=expected || strcmp(entry.path,set->entry[index].path) || entry.type!=set->entry[index].type || entry.size!=set->entry[index].size || entry.time!=set->entry[index].time)){e=-EIO;break;}
            }
            if((e=qtrailer(&ds,entry.type==FM_DIR ? win98 ? 1 : 3 : 1)))break;
            if(output>=0 && !root){uint8_t r[BK_RECORD];record(r,&set->entry[index]);e=io(w,output,r,sizeof(r),1);if(!e)e=io(w,output,entry.path,(unsigned)strlen(entry.path),1);}
            uint64_t left=entry.size;uint32_t crc=~0u;
            while(!e && left){unsigned bytes=left>BK_CHUNK ? BK_CHUNK : (unsigned)left;e=qs_read(&ds,w->buffer,bytes);if(!e){crc=crc32(crc,w->buffer,bytes);if(output>=0 && !root)e=io(w,output,w->buffer,bytes,1);}left-=bytes;}
            if(!e && entry.type==FM_FILE)e=qtrailer(&ds,win98 ? 0 : 2);
            entry.crc=entry.type==FM_DIR ? 0 : ~crc;
            if(!e && !root){if(output>=0 && entry.crc!=set->entry[index].crc)e=-EIO;else if(output<0)set->entry[index]=entry;index++;}
            if(!e && (catalog[14]&0x30)==0x30){if(cs.total!=cs.length)e=-EILSEQ;break;}
        }
        if(!e && ds.total!=ds.length)e=-EILSEQ;
        qs_close(&ds);qs_close(&cs);
    }
    if(!e && output>=0 && index!=expected)e=-EIO;
    if(!e && output<0){set->count=index;uint8_t seed[8]={0};uint32_t crc=crc32(~0u,seed,8);
        for(unsigned i=0;i<index;i++){uint8_t r[BK_RECORD];record(r,&set->entry[i]);crc=crc32(crc,r,sizeof(r));crc=crc32(crc,set->entry[i].path,strlen(set->entry[i].path));}set->id=~crc;}
    return e;
}
static int qic_scan(struct bk_work *w,const char *path,struct bk_set *set,int output)
{
    struct qscan_buffers *scratch=malloc(sizeof(*scratch));if(!scratch)return -ENOMEM;
    int e=qic_scan_work(w,path,set,output,scratch);free(scratch);return e;
}
struct qnode {char path[FM_PATH];int file,parent;unsigned flags;};
struct qwriter {struct bk_work *w;int fd,packed,catalog;unsigned count,segments;uint64_t total;uint8_t *raw,*segment;int32_t *previous,*heads;};
static int qw_flush(struct qwriter *q,int force)
{
    unsigned capacity=q->packed ? QIC_PAY : QIC_SEG;
    while(q->count && (force || q->count==65536)) {
        memset(q->segment,0,QIC_SEG);size_t used=q->count,n=0;int raw=1;
        if(q->packed && !q->catalog) {
            n=qic_pack(q->raw,q->count,q->segment+10,QIC_PAY,&used,q->previous,q->heads);
            if(used>=(q->count<capacity ? q->count : capacity))raw=0;
        }
        if(raw){used=q->count<capacity ? q->count : capacity;n=used;memcpy(q->segment+(q->packed ? 10 : 0),q->raw,n);}
        if(q->packed){wr64(q->segment,q->total);qput16(q->segment+8,(unsigned)n|(raw ? 32768u : 0));}
        if(!used)return -EIO;
        if(q->fd>=0){int e=io(q->w,q->fd,q->segment,QIC_SEG,1);if(e)return e;}
        q->total+=used;q->segments++;q->count-=(unsigned)used;memmove(q->raw,q->raw+used,q->count);
    }
    return 0;
}
static int qw_put(struct qwriter *q,const void *bytes,unsigned n)
{
    const uint8_t *p=bytes;
    while(n){unsigned take=65536-q->count;if(take>n)take=n;memcpy(q->raw+q->count,p,take);q->count+=take;p+=take;n-=take;int e=qw_flush(q,0);if(e)return e;}
    return 0;
}
static int qencode(uint8_t *out,unsigned cap,const char *in,unsigned *bytes)
{
    unsigned at=0;
    for(const uint8_t *p=(const uint8_t *)in;*p;) {
        uint32_t c=*p++;unsigned extra=0,min=0;
        if(c>=0x80){if(c>=0xc2 && c<0xe0){extra=1;min=0x80;c&=31;}else if(c>=0xe0 && c<0xf0){extra=2;min=0x800;c&=15;}else if(c>=0xf0 && c<=0xf4){extra=3;min=0x10000;c&=7;}else return -EILSEQ;
            for(unsigned i=0;i<extra;i++){if((*p&0xc0)!=0x80)return -EILSEQ;c=(c<<6)|(*p++&63);}if(c<min || c>0x10ffff || (c>=0xd800 && c<=0xdfff))return -EILSEQ;}
        unsigned need=c>65535 ? 4 : 2;if(need>cap-at)return -ENAMETOOLONG;
        if(need==4){c-=0x10000;qput16(out+at,0xd800+(c>>10));at+=2;c=0xdc00+(c&1023);}qput16(out+at,c);at+=2;
    }
    *bytes=at;return 0;
}
static int qparent(uint8_t *out,const char *path,unsigned *bytes)
{
    char parent[FM_PATH];snprintf(parent,sizeof(parent),"%s",path);char *last=strrchr(parent,'/');if(!last)return -EINVAL;if(last==parent){*bytes=0;return 0;}*last=0;
    unsigned at=0;char *p=parent+1;
    while(*p){char *end=strchr(p,'/');if(end)*end=0;unsigned n;if(at){qput16(out+at,0);at+=2;}qput16(out+at,0);at+=2;
        int e=qencode(out+at,FM_PATH*4-at,p,&n);if(e)return e;at+=n;if(!end)break;p=end+1;}
    *bytes=at;return 0;
}
static int qmake_record(struct bk_work *w,const struct qnode *node,uint8_t *out,unsigned *size,unsigned pathbytes,int inline_data)
{
    const char *name=strrchr(node->path,'/');if(!name)return -EINVAL;name++;
    memset(out,0,FM_PATH*4);unsigned n;int e=qencode(out+71,FM_PATH*4-94,name,&n);if(e)return e;
    *size=94+n;qput16(out,*size-2);if(inline_data)memset(out+2,255,8);
    qput16(out+10,pathbytes);qput16(out+12,10);out[14]=(uint8_t)node->flags;qput16(out+15,7);
    const struct bk_entry *entry=node->file<0 ? NULL : &w->set.entry[node->file];
    if(entry && entry->size>UINT32_MAX)return -EFBIG;
    wr32(out+17,inline_data ? UINT32_MAX : entry && entry->type==FM_FILE ? (uint32_t)entry->size : 0);
    out[41]=node->flags&1 ? 16 : 32;
    uint32_t time=entry && entry->time>0 && entry->time<=UINT32_MAX ? (uint32_t)entry->time : 0;
    for(unsigned i=45;i<=61;i+=8){wr32(out+i,time);wr32(out+i+4,UINT32_MAX);}qput16(out+69,n);return 0;
}
static void qorder(struct qnode *nodes,unsigned count,unsigned dir,unsigned *order,unsigned *used)
{
    unsigned last=0;
    for(unsigned i=1;i<count;i++)if(nodes[i].parent==(int)dir){order[(*used)++]=i;last=i;}
    if(last)nodes[last].flags|=8;else nodes[dir].flags|=2;
    for(unsigned i=1;i<count;i++)if(nodes[i].parent==(int)dir && (nodes[i].flags&1))qorder(nodes,count,i,order,used);
}
static int qplan(struct bk_work *w,struct qnode *nodes,unsigned *count,unsigned *order)
{
    *count=1;strcpy(nodes[0].path,"/");nodes[0].file=-1;nodes[0].parent=-1;nodes[0].flags=65;
    for(unsigned i=0;i<w->set.count;i++) {
        char path[FM_PATH];strcpy(path,w->set.entry[i].path);unsigned parent=0;char *p=path+1;
        while(*p){char *slash=strchr(p,'/');if(slash)*slash=0;unsigned n=1;while(n<*count && strcmp(nodes[n].path,path))n++;
            if(n==*count){if(n==BK_MAX_FILES)return -E2BIG;strcpy(nodes[n].path,path);nodes[n].parent=(int)parent;nodes[n].file=-1;nodes[n].flags=1;(*count)++;}
            if(!slash){nodes[n].file=(int)i;nodes[n].flags=w->set.entry[i].type==FM_DIR ? 1 : 0;break;}
            if(!(nodes[n].flags&1))return -EINVAL;*slash='/';parent=n;p=slash+1;}
    }
    unsigned used=1;order[0]=0;qorder(nodes,*count,0,order,&used);if(used!=*count)return -EINVAL;nodes[order[used-1]].flags|=0x30;return 0;
}
static int qwrite_pass(struct qwriter *q,struct qnode *nodes,unsigned count,const unsigned *order,uint64_t *data,uint64_t *catalog)
{
    static const uint8_t signature[4]={0xcc,0x33,0xcc,0x33},trailer[6]={0x99,0x66,0x99,0x66,7,0};
    uint8_t *scratch=malloc(FM_PATH*8);if(!scratch)return -ENOMEM;
    uint8_t *rec=scratch,*parent=scratch+FM_PATH*4;
    q->count=q->segments=0;q->total=0;q->catalog=0;int e=0;
    for(unsigned i=0;!e && i<count;i++) {
        struct qnode *node=&nodes[order[i]];unsigned n,bytes;
        e=qparent(parent,node->path,&bytes);if(!e)e=qmake_record(q->w,node,rec,&n,bytes,1);
        if(!e)e=qw_put(q,signature,4);if(!e)e=qw_put(q,rec,n);if(!e)e=qw_put(q,parent,bytes);if(!e)e=qw_put(q,trailer,6);
        if(!e && !(node->flags&1)) {
            struct bk_entry *entry=&q->w->set.entry[node->file];int fd=open_read(q->w,entry->path);if(fd<0){e=fd;break;}
            uint64_t left=entry->size;uint32_t crc=~0u;
            while(!e && left){unsigned part=left>BK_CHUNK ? BK_CHUNK : (unsigned)left;e=io(q->w,fd,q->w->buffer,part,0);if(!e){crc=crc32(crc,q->w->buffer,part);e=qw_put(q,q->w->buffer,part);}left-=part;}
            uint8_t extra;if(!e){int more=q->w->fs->read(q->w->fs->ctx,fd,&extra,1);if(more)e=more<0 ? more : -EIO;}
            if(!e){struct fm_meta m;e=q->w->fs->stat_path(q->w->fs->ctx,entry->path,&m);if(!e && (m.type!=FM_FILE || m.size!=entry->size || m.modified!=entry->time))e=-EAGAIN;}
            int close=q->w->fs->close(q->w->fs->ctx,fd);if(!e)e=close;if(!e && ~crc!=entry->crc)e=-EIO;
        }
        if(!e && q->fd>=0 && node->file>=0){const struct bk_entry *entry=&q->w->set.entry[node->file];if(entry->type==FM_DIR)q->w->result->folders++;else {q->w->result->files++;q->w->result->bytes+=entry->size;}progress(q->w,node->path);}
    }
    if(!e)e=qw_flush(q,1);*data=q->total;q->catalog=1;
    for(unsigned i=0;!e && i<count;i++){unsigned n,bytes;e=qparent(parent,nodes[order[i]].path,&bytes);if(!e)e=qmake_record(q->w,&nodes[order[i]],rec,&n,bytes,0);if(!e)e=qw_put(q,rec,n);}
    if(!e)e=qw_flush(q,1);*catalog=q->total-*data;free(scratch);return e;
}
static int qic_write(struct bk_work *w,int fd)
{
    struct qnode *nodes=calloc(BK_MAX_FILES,sizeof(*nodes));unsigned *order=malloc(BK_MAX_FILES*sizeof(*order));
    struct qwriter q={.w=w,.fd=-1,.packed=!(w->cb && (w->cb->options&BK_QIC_RAW)),.raw=malloc(65536),.segment=malloc(QIC_SEG),.previous=malloc(65536*sizeof(int32_t)),.heads=malloc(65536*sizeof(int32_t))};
    int e=0;unsigned count=0;
    if(!nodes || !order || !q.raw || !q.segment || !q.previous || !q.heads)e=-ENOMEM;
    if(!e)e=qplan(w,nodes,&count,order);
    uint64_t data=0,catalog=0;
    if(!e)e=qwrite_pass(&q,nodes,count,order,&data,&catalog);
    if(!e && (q.segments>65533 || data>UINT32_MAX || catalog>UINT32_MAX))e=-EFBIG;
    uint8_t header[256]={0};
    if(!e){memcpy(header,"VTBL",4);qput16(header+4,3);qput16(header+6,2+q.segments);memcpy(header+8,"CiukiOS Backup",14);  /* l10n-ignore */
        header[56]=0x24;header[57]=1;qput16(header+58,0x5341);qput16(header+60,0x49);memcpy(header+62,"CMS",3);
        wr32(header+76,256);wr32(header+92,(uint32_t)catalog);wr32(header+96,(uint32_t)data);memcpy(header+106,"CIUKIOS",7);header[122]=3;header[124]=q.packed ? 0x81 : 0;header[125]=7;
        memcpy(header+128,"MDID",4);unsigned at=132;
        static const char *const fields[]={"MediumID0000000000000000001","VR0100","CS0000","FM2","ULCIUKIOS"};
        for(unsigned i=0;i<5;i++){size_t n=strlen(fields[i]);memcpy(header+at,fields[i],n);at+=(unsigned)n;header[at++]=0xb0;}
        e=io(w,fd,header,sizeof(header),1);}
    if(!e){unsigned segments=q.segments;q.fd=fd;uint64_t d,c;e=qwrite_pass(&q,nodes,count,order,&d,&c);if(!e && (d!=data || c!=catalog || q.segments!=segments))e=-EIO;}
    free(nodes);free(order);free(q.raw);free(q.segment);free(q.previous);free(q.heads);return e;
}
