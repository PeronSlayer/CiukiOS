/* SPDX-License-Identifier: MIT
 * Bounded document ownership and navigation shared by HLP and CHM readers. */
#include "helpfile.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
uint16_t hf_u16(const void *v) { const uint8_t *p=v; return (uint16_t)(p[0]|p[1]<<8); }
uint32_t hf_u32(const void *v) { const uint8_t *p=v; return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
int hf_range(size_t n,size_t at,size_t len) { return at<=n && len<=n-at; }
void hf_close(struct hf_document *d)
{
    if (!d) return;
    hf_chm_close(d);
    for (unsigned i=0;i<d->count;i++) hf_page_clear(&d->pages[i]);
    free(d->pages); free(d->keywords); free(d->contexts); free(d->hashes); free(d->toc); free(d->input); free(d);
}
int hf_open(struct hf_document **out,const void *data,size_t n)
{
    *out=NULL;
    if (n>HF_INPUT_LIMIT) return -EFBIG;
    if (n<16 || !data) return -EINVAL;
    struct hf_document *d=calloc(1,sizeof(*d));
    if (!d) return -ENOMEM;
    d->input=malloc(n); d->pages=calloc(HF_TOPICS,sizeof(*d->pages));
    d->keywords=calloc(HF_KEYWORDS,sizeof(*d->keywords));
    if (!d->input || !d->pages || !d->keywords) { hf_close(d); return -ENOMEM; }
    memcpy(d->input,data,n); d->input_size=n;
    int e=hf_u32(data)==0x00035f3fu ? hf_hlp_open(d) : !memcmp(data,"ITSF",4) ? hf_chm_open(d) : -EINVAL;
    if (!e && !d->count) e=-EINVAL;
    if (e) { hf_close(d); return e; }
    *out=d; return 0;
}
int hf_open_file(struct hf_document **out,const char *path)
{
    *out=NULL; FILE *f=fopen(path,"rb"); if (!f) return -errno;
    int e=0; long n;
    if (fseek(f,0,SEEK_END) || (n=ftell(f))<0 || fseek(f,0,SEEK_SET)) { fclose(f); return -EIO; }
    if ((unsigned long)n>HF_INPUT_LIMIT) { fclose(f); return -EFBIG; }
    char *data=malloc((size_t)n+1);
    if (!data) e=-ENOMEM;
    else if (fread(data,1,(size_t)n,f)!=(size_t)n) e=-EIO;
    else {
        e=hf_open(out,data,(size_t)n);
        if (!e) snprintf((*out)->source,sizeof((*out)->source),"%s",path);
    }
    free(data); fclose(f); return e;
}
int hf_add_page(struct hf_document *d,const char *name,const char *title)
{
    if (d->count==HF_TOPICS || strlen(name)>=sizeof(d->pages[0].name)) return -EFBIG;
    unsigned i=d->count++;
    d->pages[i].browse_next=d->pages[i].browse_prev=UINT32_MAX;
    snprintf(d->pages[i].name,sizeof(d->pages[i].name),"%s",name);
    snprintf(d->pages[i].title,sizeof(d->pages[i].title),"%s",title);
    return (int)i;
}
int hf_add_table_keyword(struct hf_document *d,char table,const char *name,unsigned page)
{
    if (page>=d->count) return -EINVAL;
    if (d->keyword_count==HF_KEYWORDS) return -EFBIG;
    struct hf_keyword *k=&d->keywords[d->keyword_count++];
    snprintf(k->name,sizeof(k->name),"%s",name); k->page=page; k->table=table; return 0;
}
int hf_add_keyword(struct hf_document *d,const char *name,unsigned page) { return hf_add_table_keyword(d,'K',name,page); }
int hf_page_text(struct hf_document *d,unsigned page,const void *text,size_t n)
{
    if (page>=d->count) return -EINVAL;
    struct hf_page *p=&d->pages[page];
    if (n>HF_PAGE_LIMIT || n>HF_STORAGE_LIMIT-(d->storage-p->length)) return -EFBIG;
    char *copy=malloc(n+1); if (!copy) return -ENOMEM;
    memcpy(copy,text,n); copy[n]=0;
    d->storage=d->storage-p->length+n; free(p->text); p->text=copy; p->length=n; return 0;
}
int hf_page_load(struct hf_document *d,unsigned page)
{
    if (page>=d->count) return -ENOENT;
    return d->pages[page].text ? 0 : d->format==2 ? hf_chm_load(d,page) : -ENOENT;
}
int hf_page_images(struct hf_document *d,unsigned page)
{
    int e=hf_page_load(d,page); if (e) return e;
    return d->format==2 ? hf_chm_images(d,page) : 0;
}
int hf_page_matches(struct hf_document *d,unsigned page,const char *query)
{
    if (page>=d->count) return -ENOENT;
    struct hf_page temporary={0}; const struct hf_page *p=&d->pages[page];
    if (!p->text) {
        if (d->format!=2) return -ENOENT;
        /* Search borrows one bounded parsed page. It must never displace
         * rasters or cached text belonging to the displayed topic. */
        int e=hf_chm_read(d,page,&temporary);
        if (e) { hf_page_clear(&temporary); return e; }
        p=&temporary;
    }
    int match=0; size_t n=strlen(query);
    for (const char *text=p->text;*text;text++) if (!strncasecmp(text,query,n)) { match=1; break; }
    hf_page_clear(&temporary); return match;
}
int hf_find(struct hf_document *d,const char *name)
{
    if (!name) return -ENOENT;
    while (*name=='/') name++;
    size_t n=strcspn(name,"#>");
    for (unsigned i=0;i<d->count;i++) { const char *p=d->pages[i].name; while (*p=='/') p++;
        if (strlen(p)==n && !strncasecmp(name,p,n)) return (int)i; }
    return -ENOENT;
}
static int by_address(struct hf_document *d,uint32_t address)
{
    if (address==UINT32_MAX) return -ENOENT;
    int found=-ENOENT;
    for (unsigned i=0;i<d->count;i++) if (d->pages[i].address<=address &&
        (found<0 || d->pages[i].address>d->pages[found].address)) found=(int)i;
    return found;
}
int hf_context(struct hf_document *d,uint32_t id)
{
    for (unsigned i=0;i<d->context_count;i++) if (d->contexts[i].id==id)
        return d->format==2 ? (int)d->contexts[i].address : by_address(d,d->contexts[i].address);
    return -ENOENT;
}
int hf_hash(struct hf_document *d,uint32_t hash)
{
    for (unsigned i=0;i<d->hash_count;i++) if (d->hashes[i].id==hash) return by_address(d,d->hashes[i].address);
    return -ENOENT;
}
uint32_t hf_context_hash(const char *s)
{
    uint32_t hash=0;
    for (;*s;s++) { unsigned c=(unsigned char)*s, v;
        if (c>='a' && c<='z') c-=32;
        v=c>='A' && c<='Z' ? c-'A'+17 : c>='1' && c<='9' ? c-'0' : c=='0' ? 10 : c=='.' ? 12 : c=='_' ? 13 : 0;
        if (v) hash=hash*43+v; }
    return hash;
}
/* One keyword of a list: exact matches first, then (prefix) keywords that begin with it. */
static void keyword_pages(struct hf_document *d,char table,const char *name,size_t n,int prefix,int *first,unsigned *topics)
{
    for (int pass=0;pass<1+!!prefix;pass++) {
        int found=0;
        for (unsigned i=0;i<d->keyword_count;i++) {
            const struct hf_keyword *k=&d->keywords[i];
            if (k->table!=table || strncasecmp(k->name,name,n) || (!pass && k->name[n])) continue;
            found=1;
            if (*first<0) { *first=(int)k->page; *topics=1; }
            else if (k->page!=(unsigned)*first) *topics=2;
        }
        if (found) return;
    }
}
int hf_table_keyword(struct hf_document *d,char table,const char *names,int prefix,unsigned *topics)
{
    int first=-1; unsigned count=0;
    if (topics) *topics=0;
    if (!names) return -ENOENT;
    for (const char *s=names;*s;) {
        while (*s==' ' || *s==';') s++;
        size_t n=strcspn(s,";"); while (n && s[n-1]==' ') n--;
        if (n && n<128) keyword_pages(d,table,s,n,prefix,&first,&count);
        s+=strcspn(s,";");
    }
    if (topics) *topics=count;
    return first>=0 ? first : -ENOENT;
}
int hf_keyword(struct hf_document *d,const char *name,int prefix) { return hf_table_keyword(d,'K',name,prefix,NULL); }
/* Navigation macros used by compiled help. Parsing never executes code. Each
 * complete call is validated; a refused call leaves the caller's page alone. */
int hf_macro(struct hf_document *d,const char *macro,unsigned current)
{
    const char *s=macro; int result=(int)current;
    if (!s || strlen(s)>1024) return -EINVAL;
    while (*s) {
        while (*s==' ' || *s==';' || *s==':') s++;
        if (!*s) break;
        char name[32], args[3][256]; unsigned n=0,argc=0;
        while ((*s>='A' && *s<='Z') || (*s>='a' && *s<='z')) { if (n+1>=sizeof(name)) return -EINVAL; name[n++]=*s++; }
        name[n]=0; while (*s==' ') s++;
        if (!n || *s++!='(') return -EINVAL;
        memset(args,0,sizeof(args)); while (*s==' ') s++;
        while (*s && *s!=')') {
            if (argc==3) return -EINVAL;
            n=0; char quote=(*s=='"' || *s=='`' || *s=='\'') ? *s++ : 0;
            char close=quote=='`' ? '\'' : quote;
            while (*s && (quote ? *s!=close : *s!=',' && *s!=')')) {
                if (n+1>=sizeof(args[0])) return -EFBIG;
                if (*s=='\\' && s[1] && (s[1]=='"' || s[1]=='\\')) s++;
                args[argc][n++]=*s++;
            }
            if (quote && *s++!=close) return -EINVAL;
            while (n && args[argc][n-1]==' ') args[argc][--n]=0;
            argc++; while (*s==' ') s++; if (*s!=',') break;
            s++; while (*s==' ') s++;
        }
        if (*s++!=')') return -EINVAL;
        if (!strcasecmp(name,"JumpId") || !strcasecmp(name,"JI") || !strcasecmp(name,"PopupId") || !strcasecmp(name,"PI")) {
            if (argc!=2) return -EINVAL;
            if (args[0][0]) {
                const char *base=strrchr(d->source,'/'); base=base ? base+1 : d->source;
                if (strcasecmp(args[0],base) && strcasecmp(args[0],d->source)) return -ENOSYS;
            }
            result=hf_hash(d,hf_context_hash(args[1]));
        } else if (!strcasecmp(name,"JumpContext") || !strcasecmp(name,"JC") || !strcasecmp(name,"PopupContext") || !strcasecmp(name,"PC")) {
            if (argc!=2) return -EINVAL;
            if (args[0][0]) {
                const char *base=strrchr(d->source,'/'); base=base ? base+1 : d->source;
                if (strcasecmp(args[0],base) && strcasecmp(args[0],d->source)) return -ENOSYS;
            }
            char *end; unsigned long id=strtoul(args[1],&end,0); if (*end || id>UINT32_MAX) return -EINVAL;
            result=hf_context(d,(uint32_t)id);
        } else if (!strcasecmp(name,"Contents") || !strcasecmp(name,"Finder") || !strcasecmp(name,"Index")) {
            if (argc) return -EINVAL;
            result=(int)d->home;
        } else if (!strcasecmp(name,"Next") || !strcasecmp(name,"Prev") || !strcasecmp(name,"BrowseNext") || !strcasecmp(name,"BrowsePrev")) {
            if (argc) return -EINVAL;
            if (result<0 || (unsigned)result>=d->count) return -ENOENT;
            uint32_t address=(!strcasecmp(name,"Next") || !strcasecmp(name,"BrowseNext")) ? d->pages[result].browse_next : d->pages[result].browse_prev;
            if (address==UINT32_MAX) return -ENOENT;
            result=by_address(d,address);
        } else if (!strcasecmp(name,"JumpHash") || !strcasecmp(name,"JH") || !strcasecmp(name,"PopupHash") || !strcasecmp(name,"PH")) {
            if (argc!=2 || args[0][0]) return -ENOSYS;
            char *end; unsigned long hash=strtoul(args[1],&end,0); if (*end || hash>UINT32_MAX) return -EINVAL;
            result=hf_hash(d,(uint32_t)hash);
        } else if (!strcasecmp(name,"KLink") || !strcasecmp(name,"KL") || !strcasecmp(name,"ALink") || !strcasecmp(name,"AL")) {
            if (!argc) return -EINVAL;   /* fx-bc-acc1: ALink searches the A-keyword table, KLink the K table */
            result=hf_table_keyword(d,(name[0]|32)=='a' ? 'A' : 'K',args[0],0,NULL);
        } else return -ENOSYS;
        if (result<0) return result;
        while (*s==' ') s++;
        if (*s && *s!=';' && *s!=':') return -EINVAL;
    }
    return result;
}
/* Page metadata belongs to the document, including lazily decoded images. */
size_t hf_page_metadata(const struct hf_page *p)
{
    return p->run_count*sizeof(*p->runs)+p->image_count*sizeof(*p->images)+
        p->link_count*sizeof(*p->links)+p->anchor_count*sizeof(*p->anchors);
}
void hf_page_clear(struct hf_page *p)
{
    for (unsigned i=0;i<p->image_count;i++) free(p->images[i].rgba);
    free(p->text); free(p->links); free(p->anchors); free(p->runs); free(p->images);
    memset(p,0,sizeof(*p));
}
int hf_run_add(struct hf_page *p,size_t position,struct hf_style style)
{
    if (p->run_count && p->runs[p->run_count-1].position==position) {
        p->runs[p->run_count-1].style=style; return 0;
    }
    if (p->run_count==HF_RUNS) return -EFBIG;
    struct hf_run *runs=realloc(p->runs,(p->run_count+1)*sizeof(*runs));
    if (!runs) return -ENOMEM;
    p->runs=runs; p->runs[p->run_count++]=(struct hf_run){position,style}; return 0;
}
int hf_image_add(struct hf_page *p,size_t position,const char *source,const char *alt)
{
    if (p->image_count==HF_IMAGES || strlen(source)>=256 || strlen(alt)>=128) return -EFBIG;
    struct hf_image *images=realloc(p->images,(p->image_count+1)*sizeof(*images));
    if (!images) return -ENOMEM;
    p->images=images;
    struct hf_image *i=&p->images[p->image_count++]; memset(i,0,sizeof(*i));
    i->position=position; snprintf(i->source,sizeof(i->source),"%s",source); snprintf(i->alt,sizeof(i->alt),"%s",alt);
    return 0;
}
#include "../../third_party/stb/stb_image.h"
int hf_image_decode(struct hf_document *d,struct hf_image *i,const void *data,size_t n)
{
    int w,h,channels;
    if (n>HF_INPUT_LIMIT || !stbi_info_from_memory(data,(int)n,&w,&h,&channels)) return -EINVAL;
    if (w<=0 || h<=0 || w>1024 || h>1024 || (unsigned)w*(unsigned)h>HF_IMAGE_PIXELS) return -EFBIG;
    i->width=(unsigned)w; i->height=(unsigned)h;
    if ((size_t)w*h*4>HF_STORAGE_LIMIT-d->storage) return -EFBIG;
    uint8_t *rgba=stbi_load_from_memory(data,(int)n,&w,&h,&channels,4); if (!rgba) return -EINVAL;
    i->rgba=rgba; i->width=(unsigned)w; i->height=(unsigned)h;
    if (!i->display_width) i->display_width=i->width;
    if (!i->display_height) i->display_height=i->height;
    d->storage+=(size_t)w*h*4; return 0;
}
/* Canonical archive members: URI schemes, roots above the archive and long
 * names fail before the decoder sees them. Fragment is not part of a member. */
int hf_member_path(char out[256],const char *base,const char *target)
{
    if (strchr(target,':')) return -ENOSYS;
    char joined[512]; const char *slash=strrchr(base,'/');
    size_t n=target[0]=='/' || target[0]=='\\' || !slash ? 0 : (size_t)(slash-base)+1;
    size_t len=strcspn(target,"#"); if (n+len>=sizeof(joined)) return -EFBIG;
    memcpy(joined,base,n); memcpy(joined+n,target,len); joined[n+len]=0;
    const char *s=joined; size_t used=0;
    while (*s) {
        while (*s=='/' || *s=='\\') s++;
        len=strcspn(s,"/\\"); if (!len) break;
        if (len==2 && s[0]=='.' && s[1]=='.') {
            if (!used) return -EINVAL;
            while (used && out[used-1]!='/') used--;
            if (used) used--;
        } else if (!(len==1 && s[0]=='.')) {
            if (used+len+1>=256) return -EFBIG;
            if (used) out[used++]='/';
            memcpy(out+used,s,len); used+=len;
        }
        s+=len;
    }
    out[used]=0; return used ? 0 : -EINVAL;
}
