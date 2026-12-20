/* fx-ndis round 31: ndhelper.exe's notify-object component list
 * (netcfg_list.h). Freestanding. SPDX-License-Identifier: GPL-2.0-only */
#include "netcfg_list.h"
static const char *const class_names[NCX_CLASSES]={"net","nettrans","netclient","netservice"};
static size_t length(const char *s) { size_t n=0;while(s[n]) n++;return n; }
static unsigned char lower(unsigned char c) { return c>='A' && c<='Z'?(unsigned char)(c+32):c; }
static int same_n(const char *a,size_t n,const char *b)
{ size_t i=0;for(;i<n && b[i];i++) if(lower((unsigned char)a[i])!=lower((unsigned char)b[i])) return 0;return i==n && !b[i]; }
static void wipe(void *p,size_t n) { for(size_t i=0;i<n;i++) ((volatile unsigned char *)p)[i]=0; }
/* One field [s, s+n) into out (cap bytes), "-" meaning empty. */
static int field(const char *s,size_t n,char *out,size_t cap)
{
    if(n==1 && s[0]=='-') { out[0]=0;return 1; }
    if(!n || n>=cap) return 0;
    for(size_t i=0;i<n;i++) { unsigned char c=(unsigned char)s[i];if(c<0x20 || c==0x7f) return 0;out[i]=s[i]; }
    out[n]=0;return 1;
}
static int hex_value(const char *s,size_t n,uint32_t *out)
{
    uint32_t v=0;
    if(!n || n>8) return 0;
    for(size_t i=0;i<n;i++) {
        char c=s[i];int d=c>='0' && c<='9'?c-'0':c>='a' && c<='f'?c-'a'+10:c>='A' && c<='F'?c-'A'+10:-1;
        if(d<0) return 0;
        v=v*16+(uint32_t)d;
    }
    *out=v;return 1;
}
static int line(const char *s,size_t n,struct ncx_component_desc *d)
{
    const char *f[10];size_t len[10];unsigned k=0;size_t start=0;
    for(size_t i=0;i<=n;i++) if(i==n || s[i]=='\t') {
        if(k>=10) return 0;
        f[k]=s+start;len[k]=i-start;k++;start=i+1;
    }
    if(k!=10) return 0;
    wipe(d,sizeof(*d));
    unsigned c=0;while(c<NCX_CLASSES && !same_n(f[0],len[0],class_names[c])) c++;
    if(c==NCX_CLASSES) return 0;
    d->cls=c;
    char guid[40];
    if(!field(f[1],len[1],guid,sizeof(guid)) || !ncx_guid_parse(guid,&d->instance)) return 0;
    return field(f[2],len[2],d->id,sizeof(d->id)) && d->id[0] && field(f[3],len[3],d->bind_name,sizeof(d->bind_name)) &&
           field(f[4],len[4],d->devnode,sizeof(d->devnode)) && field(f[5],len[5],d->param_key,sizeof(d->param_key)) &&
           field(f[6],len[6],d->upper,sizeof(d->upper)) && field(f[7],len[7],d->lower,sizeof(d->lower)) &&
           hex_value(f[8],len[8],&d->characteristics) && field(f[9],len[9],d->display,sizeof(d->display));
}
/* fx-ndis round 32 (agent I): an N line's fields (index, CLSID, DLL path). */
static int notify_line(const char *s,size_t n,struct ncx_list *out)
{
    const char *f[3];size_t len[3];unsigned k=0;size_t start=0;
    for(size_t i=0;i<=n;i++) if(i==n || s[i]=='\t') {
        if(k>=3) return 0;
        f[k]=s+start;len[k]=i-start;k++;start=i+1;
    }
    if(k!=3 || !len[0] || len[0]>2) return 0;
    unsigned index=0;
    for(size_t i=0;i<len[0];i++) { if(f[0][i]<'0' || f[0][i]>'9') return 0;index=index*10+(unsigned)(f[0][i]-'0'); }
    if(len[0]>1 && f[0][0]=='0') return 0;
    if(index>=out->count || out->notify[index].present) return 0;     /* an earlier C line, once */
    char clsid[40];
    struct ncx_list_notify *d=&out->notify[index];
    if(!field(f[1],len[1],clsid,sizeof(clsid)) || !ncx_guid_parse(clsid,&d->clsid)) return 0;
    if(len[2]==1 && f[2][0]=='-') return 0;                            /* a DLL is required */
    if(!field(f[2],len[2],d->dll,sizeof(d->dll))) return 0;
    d->present=1;return 1;
}
int ncx_list_parse(const char *text,size_t bytes,struct ncx_list *out)
{
    if(!text || !out || bytes>NCX_LIST_MAX) return -1;
    wipe(out,sizeof(*out));
    size_t at=0;int first=1;
    while(at<bytes) {
        size_t end=at;while(end<bytes && text[end]!='\n') end++;
        if(end==bytes) return -1;                    /* every line ends with LF */
        size_t n=end-at;if(n && text[at+n-1]=='\r') n--;
        const char *s=text+at;at=end+1;
        if(first) {
            if(n==length(NCX_LIST_MAGIC) && same_n(s,n,NCX_LIST_MAGIC)) out->version=2;
            else if(n==length(NCX_LIST_MAGIC_V1) && same_n(s,n,NCX_LIST_MAGIC_V1)) out->version=1;
            else return -1;
            first=0;continue;
        }
        if(n<3 || s[1]!='\t' || (s[0]!='C' && s[0]!='I' && s[0]!='N')) return -1;
        if(s[0]=='C') { if(out->count>=NCX_COMPONENTS || !line(s+2,n-2,&out->component[out->count])) return -1;out->count++; }
        else if(s[0]=='N') { if(out->version<2 || !notify_line(s+2,n-2,out)) return -1; }
        else { if(out->slots>=NCX_COMPONENTS || !line(s+2,n-2,&out->slot[out->slots])) return -1;out->slots++; }
    }
    return !first && out->count?0:-1;
}
/* Append text (dash: "-" when empty) at *at; 0 when it does not fit or
 * holds a control byte. */
static int put(char *out,size_t *at,size_t cap,const char *text,int dash)
{
    size_t n=length(text);
    if(!n && dash) { text="-";n=1; }
    for(size_t i=0;i<n;i++) if(dash && ((unsigned char)text[i]<0x20 || text[i]==0x7f)) return 0;
    if(*at+n+1>cap) return 0;
    for(size_t i=0;i<n;i++) out[*at+i]=text[i];
    *at+=n;out[*at]=0;return 1;
}
size_t ncx_list_line(char *out,size_t used,size_t cap,char kind,const struct ncx_component_desc *d)
{
    if(!out || !d || d->cls>=NCX_CLASSES || (kind!='C' && kind!='I') || !d->id[0] || used>=cap) return 0;
    size_t at=used;
    if(!used && (!put(out,&at,cap,NCX_LIST_MAGIC,0) || !put(out,&at,cap,"\n",0))) return 0;
    char head[3]={kind,'\t',0},guid[39],chars[9];
    ncx_guid_format(&d->instance,guid);
    static const char hex[]="0123456789abcdef";
    for(unsigned i=0;i<8;i++) chars[i]=hex[(d->characteristics>>(28-4*i))&15];
    chars[8]=0;
    const char *const fields[10]={class_names[d->cls],guid,d->id,d->bind_name,d->devnode,d->param_key,d->upper,d->lower,chars,d->display};
    if(!put(out,&at,cap,head,0)) return 0;
    for(unsigned i=0;i<10;i++) if(!put(out,&at,cap,fields[i],1) || !put(out,&at,cap,i<9?"\t":"\n",0)) return 0;
    return at;
}
size_t ncx_list_notify_line(char *out,size_t used,size_t cap,unsigned index,const struct ncx_guid *clsid,const char *dll)
{
    if(!out || !clsid || !dll || !dll[0] || used>=cap || !used || index>=NCX_COMPONENTS || length(dll)>=NCX_PATH) return 0;
    for(const char *c=dll;*c;c++) if((unsigned char)*c<0x20 || *c==0x7f) return 0;
    if(dll[0]=='-' && !dll[1]) return 0;
    char number[4],guid[39];size_t at=used;unsigned k=0;
    if(index>=10) number[k++]=(char)('0'+index/10);
    number[k++]=(char)('0'+index%10);number[k]=0;
    ncx_guid_format(clsid,guid);
    if(!put(out,&at,cap,"N\t",0) || !put(out,&at,cap,number,0) || !put(out,&at,cap,"\t",0) || !put(out,&at,cap,guid,0) ||
       !put(out,&at,cap,"\t",0) || !put(out,&at,cap,dll,0) || !put(out,&at,cap,"\n",0)) return 0;
    return at;
}
int ncx_list_take(struct ncx_list *l,unsigned cls,const char *id)
{
    if(!l || !id) return -1;
    for(unsigned i=0;i<l->slots;i++)
        if(!l->used[i] && l->slot[i].cls==cls && same_n(id,length(id),l->slot[i].id)) { l->used[i]=1;return (int)i; }
    return -1;
}
/* ---- fx-ndis round 33 (agent D, lead decision 5): Have Disk ---- */
size_t ncx_havedisk_request(char *out,size_t cap,unsigned cls)
{
    size_t at=0;
    if(!out || !cap || cls>=NCX_CLASSES) return 0;
    out[0]=0;
    if(!put(out,&at,cap,NCX_HAVEDISK_MAGIC,0) || !put(out,&at,cap,"\n",0) || !put(out,&at,cap,class_names[cls],0) ||
       !put(out,&at,cap,"\n",0)) return 0;
    return at;
}
/* The next LF-terminated line of [*at, bytes) (a CR before LF dropped);
 * 0 when there is none. */
static int next_line(const char *text,size_t bytes,size_t *at,const char **s,size_t *n)
{
    size_t end=*at;
    while(end<bytes && text[end]!='\n') end++;
    if(end==bytes) return 0;
    *s=text+*at;*n=end-*at;if(*n && (*s)[*n-1]=='\r') (*n)--;
    *at=end+1;return 1;
}
int ncx_havedisk_request_parse(const char *text,size_t bytes,unsigned *cls)
{
    const char *s;size_t n,at=0;
    if(!text || !cls || !next_line(text,bytes,&at,&s,&n) || n!=length(NCX_HAVEDISK_MAGIC) || !same_n(s,n,NCX_HAVEDISK_MAGIC) ||
       !next_line(text,bytes,&at,&s,&n) || at!=bytes) return -1;
    for(unsigned c=0;c<NCX_CLASSES;c++) if(n==length(class_names[c]) && same_n(s,n,class_names[c])) { *cls=c;return 0; }
    return -1;
}
size_t ncx_havedisk_answer_begin(char *out,size_t cap)
{
    size_t at=0;
    if(!out || !cap) return 0;
    out[0]=0;
    return put(out,&at,cap,NCX_HAVEDISK_MAGIC,0) && put(out,&at,cap,"\n",0)?at:0;
}
size_t ncx_havedisk_answer_end(char *out,size_t used,size_t cap,int cancel)
{
    size_t at=used;
    if(!out || !used || used>=cap) return 0;
    if(cancel && !put(out,&at,cap,"CANCEL\n",0)) return 0;
    return put(out,&at,cap,"END\n",0)?at:0;
}
int ncx_havedisk_answer_parse(const char *text,size_t bytes,unsigned cls,struct ncx_list *l,unsigned *first)
{
    const char *s;size_t n,at=0;
    if(!text || !l || !first || cls>=NCX_CLASSES) return -1;
    /* Complete only with its END line: the writer may still be writing. */
    if(bytes<4 || text[bytes-1]!='\n') return -2;
    if(!next_line(text,bytes,&at,&s,&n) || n!=length(NCX_HAVEDISK_MAGIC) || !same_n(s,n,NCX_HAVEDISK_MAGIC)) return -1;
    unsigned added=0,start=l->slots;int cancelled=0,ended=0;
    while(next_line(text,bytes,&at,&s,&n)) {
        if(ended) { l->slots=start;return -1; }
        if(n==3 && same_n(s,n,"END")) { ended=1;continue; }
        if(n==6 && same_n(s,n,"CANCEL")) { if(added || cancelled) { l->slots=start;return -1; }cancelled=1;continue; }
        if(cancelled || n<3 || s[0]!='I' || s[1]!='\t' || l->slots>=NCX_COMPONENTS || !line(s+2,n-2,&l->slot[l->slots]) ||
           l->slot[l->slots].cls!=cls) { l->slots=start;return -1; }
        l->used[l->slots]=0;l->slots++;added++;
    }
    if(!ended || at!=bytes) { l->slots=start;return ended?-1:-2; }
    if(cancelled) return 0;
    if(!added) return -1;
    *first=start;return (int)added;
}
