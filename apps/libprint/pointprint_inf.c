/* Bounded, declarative Windows 9x printer INF resolver. No setup code runs.
 * Period sources/unsupported cases: printing-point-and-print.md.
 * SPDX-License-Identifier: MIT */
#include "pointprint_inf.h"
#include <ciuki/sha256.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct line { unsigned section; char *key; char *value; };
struct section { char *name; unsigned first, end; };
struct document {
    char *text;
    unsigned sections, lines;
    struct section section[PP_INF_SECTIONS];
    struct line line[PP_INF_LINES];
};
struct csv { char text[PP_INF_TEXT]; char *v[PP_FILES + 1]; unsigned n; };
struct resolver {
    struct document inf, layout;
    struct pp_inf_plan plan;
    struct pp_inf_disk disk;
    struct csv key, value;
    unsigned work;
    unsigned data_path[PP_INF_DEPTH];
};
static unsigned fold(unsigned c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int same(const char *a, const char *b)
{
    while (*a && fold((unsigned char)*a) == fold((unsigned char)*b)) { a++; b++; }
    return *a == *b;
}
static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n && (s[n-1] == ' ' || s[n-1] == '\t')) s[--n] = 0;
    return s;
}
static int put(char *out, size_t cap, const char *s)
{
    size_t n = strlen(s);
    if (n >= cap) return -E2BIG;
    memcpy(out, s, n+1); return 0;
}
static int charge(struct resolver *r, unsigned n)
{
    if (n > 1048576u - r->work) return -E2BIG;
    r->work += n; return 0;
}
/* Quotes are removed after separators are recognized, so a substituted comma
 * or quoted semicolon cannot become a new directive/field. */
static int csv(const char *s, struct csv *c)
{
    int e = put(c->text, sizeof(c->text), s); if (e) return e;
    c->n = 0; char *p = c->text;
    for (;;) {
        if (c->n == PP_FILES+1) return -E2BIG;
        char *start = p; int quoted = 0;
        for (; *p; p++) {
            if (*p == '"') {
                if (quoted && p[1] == '"') { p++; continue; }
                quoted = !quoted;
            } else if (*p == ',' && !quoted) break;
        }
        if (quoted) return -EINVAL;
        int more = *p != 0; if (more) *p++ = 0;
        char *field = trim(start), *w = field;
        if (*field == '"') {
            char *q = field+1;
            while (*q) {
                if (*q == '"') {
                    if (q[1] == '"') { *w++ = '"'; q += 2; continue; }
                    q++; if (*q) return -EINVAL; break;
                }
                *w++ = *q++;
            }
            *w = 0;
        } else if (strchr(field, '"')) return -EINVAL;
        c->v[c->n++] = field;
        if (!more) return 0;
    }
}
static int parse(const struct pp_inf_input *in, struct document *d)
{
    if (!in || !in->bytes || !in->size) return -EINVAL;
    if (in->size > PP_METADATA_BYTES) return -E2BIG;
    char name[PP_NAME]; int e = pp_filename(in->name, name);
    if (e || strcmp(name, in->name)) return e ? e : -EINVAL;
    const unsigned char *p = in->bytes;
    for (size_t i=0; i<in->size; i++) {
        if (p[i] >= 127) return -EILSEQ;
        if (p[i] < 32 && p[i] != '\r' && p[i] != '\n' && p[i] != '\t') return -EINVAL;
    }
    d->text = malloc(in->size+1); if (!d->text) return -ENOMEM;
    /* Compact physical lines into logical lines in this owned buffer. */
    char *w=d->text; size_t at=0; unsigned current=PP_INF_SECTIONS;
    while (at<in->size) {
        char *start=w; int continued;
        do {
            int quoted=0, comment=0;
            while (at<in->size && p[at]!='\r' && p[at]!='\n') {
                unsigned char ch=p[at++];
                if (comment) continue;
                if (ch=='"') {
                    if (quoted && at<in->size && p[at]=='"') {
                        if ((size_t)(w-start)>PP_INF_TEXT-3) return -E2BIG;
                        *w++='"'; *w++='"'; at++; continue;
                    }
                    quoted=!quoted;
                }
                if (ch==';' && !quoted) { comment=1; continue; }
                if ((size_t)(w-start)>=PP_INF_TEXT-1) return -E2BIG;
                *w++=(char)ch;
            }
            if (quoted) return -EINVAL;
            if (at<in->size && p[at]=='\r') at++;
            if (at<in->size && p[at]=='\n') at++;
            while (w>start && (w[-1]==' ' || w[-1]=='\t')) w--;
            continued=w>start && w[-1]=='\\';
            if (continued) { w--; if (at==in->size) return -EINVAL; }
        } while (continued);
        *w++=0; char *s=trim(start); if (!*s) continue;
        if (*s=='[') {
            size_t n=strlen(s);
            if (n<3 || s[n-1]!=']') return -EINVAL;
            s[n-1]=0; s=trim(s+1);
            if (!*s || strlen(s)>=PP_NAME || strpbrk(s,"[]%=,\"\\/")) return -EINVAL;
            for (unsigned i=0; i<d->sections; i++) if (same(s,d->section[i].name)) return -EEXIST;
            if (d->sections==PP_INF_SECTIONS) return -E2BIG;
            if (current!=PP_INF_SECTIONS) d->section[current].end=d->lines;
            current=d->sections++; d->section[current]=(struct section){s,d->lines,d->lines};
        } else {
            if (current==PP_INF_SECTIONS) return -EINVAL;
            if (d->lines==PP_INF_LINES) return -E2BIG;
            int quoted=0; char *eq=NULL;
            for (char *q=s; *q; q++) {
                if (*q=='"') quoted=!quoted;
                if (*q=='=' && !quoted) { eq=q; break; }
            }
            if (eq) *eq++=0;
            s=trim(s); if (!*s) return -EINVAL;
            d->line[d->lines++]=(struct line){current,s,eq ? trim(eq) : NULL};
        }
    }
    if (current!=PP_INF_SECTIONS) d->section[current].end=d->lines;
    return 0;
}
static int section(struct document *d, const char *name, unsigned *index)
{
    for (unsigned i=0; i<d->sections; i++) if (same(name,d->section[i].name)) { *index=i; return 0; }
    return -ENOENT;
}
static int lookup(struct resolver *r, struct document *d, unsigned sec, const char *key, const char **value)
{
    if (sec>=d->sections) return -ENOENT;
    *value=NULL;
    for (unsigned i=d->section[sec].first; i<d->section[sec].end; i++) {
        int e=charge(r,1); if (e) return e;
        if (!same(d->line[i].key,key)) continue;
        if (*value) return -EEXIST;
        if (!d->line[i].value) return -EINVAL;
        *value=d->line[i].value;
    }
    return *value ? 0 : -ENOENT;
}
static int expand(struct resolver *r, struct document *d, const char *s, char *out, size_t cap, unsigned depth)
{
    if (depth==PP_INF_DEPTH) return -EINVAL;
    if (!cap) return -E2BIG;
    size_t n=0; out[0]=0;
    while (*s) {
        int e=charge(r,1); if (e) return e;
        if (*s!='%' || s[1]=='%') {
            if (n+1>=cap) return -E2BIG;
            out[n++]=*s++; if (s[-1]=='%') s++;
        } else {
            const char *end=strchr(++s,'%'); if (!end || end==s) return -EINVAL;
            char key[PP_NAME]; size_t len=(size_t)(end-s);
            if (len>=sizeof(key)) return -E2BIG;
            memcpy(key,s,len); key[len]=0;
            unsigned strings; e=section(d,"Strings",&strings); if (e) return e;
            const char *value; e=lookup(r,d,strings,key,&value); if (e) return e;
            struct csv c; e=csv(value,&c); if (e) return e;
            if (c.n!=1) return -EINVAL;
            e=expand(r,d,c.v[0],out+n,cap-n,depth+1); if (e) return e;
            n+=strlen(out+n); s=end+1;
        }
    }
    out[n]=0; return 0;
}
static int fields(struct resolver *r, struct document *d, const char *s, struct csv *out)
{
    struct csv raw; int e=csv(s,&raw); if (e) return e;
    char *w=out->text; size_t left=sizeof(out->text); out->n=raw.n;
    for (unsigned i=0; i<raw.n; i++) {
        out->v[i]=w; e=expand(r,d,raw.v[i],w,left,0); if (e) return e;
        size_t n=strlen(w)+1; w+=n; left-=n;
    }
    return 0;
}
static int get(struct resolver *r, struct document *d, const char *sec, const char *key, struct csv *c)
{
    unsigned index; int e=section(d,sec,&index); if (e) return e;
    const char *v; e=lookup(r,d,index,key,&v); if (e) return e;
    e=fields(r,d,v,c);
    /* ENOENT means absent entry to fallback callers, never a present entry
     * whose substitution could not be resolved. */
    return e==-ENOENT ? -EINVAL : e;
}
static int number(const char *s, uint32_t *out)
{
    unsigned base=10; uint32_t n=0; if (s[0]=='0' && (s[1]=='x' || s[1]=='X')) { base=16; s+=2; }
    if (!*s) return -EINVAL;
    for (; *s; s++) {
        unsigned ch=fold((unsigned char)*s), digit=ch>='0' && ch<='9' ? ch-'0' : ch>='a' && ch<='f' ? ch-'a'+10 : 16;
        if (digit>=base || n>(UINT32_MAX-digit)/base) return -EINVAL;
        n=n*base+digit;
    }
    *out=n; return 0;
}
static int basename(const char *s, char out[PP_NAME])
{
    if (!*s || strpbrk(s,"/\\:")) return -EINVAL;
    return pp_filename(s,out);
}
static int relative(const char *s, char out[256])
{
    if (strlen(s)>=256) return -E2BIG;
    if (!*s) { out[0]=0; return 0; }
    char *w=out;
    while (*s) {
        const char *end=strchr(s,'\\'); size_t n=end ? (size_t)(end-s) : strlen(s);
        char raw[PP_NAME], canon[PP_NAME];
        if (!n || n>=sizeof(raw)) return -EINVAL;
        memcpy(raw,s,n); raw[n]=0;
        int e=basename(raw,canon); if (e) return e;
        /* basename normalization must never discard a media component. */
        memcpy(w,canon,n); w+=n;
        if (!end) break;
        *w++='\\'; s=end+1; if (!*s) return -EINVAL;
    }
    *w=0; return 0;
}
static int version(struct resolver *r, const struct pp_inf_input *layout)
{
    struct csv c; int e=get(r,&r->inf,"Version","Signature",&c); if (e) return e;
    if (c.n!=1 || (!same(c.v[0],"$Windows 95$") && !same(c.v[0],"$Chicago$"))) return -EOPNOTSUPP; /* l10n-ignore: INF Signature value */
    e=get(r,&r->inf,"Version","Class",&c); if (e) return e;
    if (c.n!=1 || !same(c.v[0],"Printer")) return -EOPNOTSUPP;
    unsigned sec; e=section(&r->inf,"Version",&sec); if (e) return e;
    for (unsigned i=r->inf.section[sec].first; i<r->inf.section[sec].end; i++) {
        const char *key=r->inf.line[i].key;
        if (!same(key,"Signature") && !same(key,"Class") && !same(key,"Provider") &&
            !same(key,"ClassGUID") && !same(key,"DriverVer") && !same(key,"CatalogFile") && !same(key,"LayoutFile")) return -EOPNOTSUPP;
        const char *v; e=lookup(r,&r->inf,sec,key,&v); if (e) return e;
    }
    e=get(r,&r->inf,"Version","CatalogFile",&c);
    if (!e) { if (c.n!=1) return -EINVAL; e=basename(c.v[0],r->plan.catalog); }
    if (e && e!=-ENOENT) return e;
    e=get(r,&r->inf,"Version","LayoutFile",&c);
    if (e==-ENOENT) return layout ? -EINVAL : 0;
    if (e) return e;
    if (c.n!=1) return -EOPNOTSUPP;
    char name[PP_NAME]; e=basename(c.v[0],name); if (e) return e;
    if (!layout) return -ENOENT;
    return same(name,layout->name) ? 0 : -EINVAL;
}
static int model(struct resolver *r, const char *wanted)
{
    unsigned mfg; int e=section(&r->inf,"Manufacturer",&mfg); if (e) return e;
    int found=0;
    for (unsigned i=r->inf.section[mfg].first; i<r->inf.section[mfg].end; i++) {
        struct line *l=&r->inf.line[i]; struct csv c;
        if (!l->value) return -EINVAL;
        e=fields(r,&r->inf,l->value,&c); if (e) return e;
        if (c.n!=1 || !*c.v[0]) return -EOPNOTSUPP;
        unsigned sec; e=section(&r->inf,c.v[0],&sec); if (e) return e;
        for (unsigned j=r->inf.section[sec].first; j<r->inf.section[sec].end; j++) {
            l=&r->inf.line[j]; if (!l->value) return -EINVAL;
            e=fields(r,&r->inf,l->key,&c); if (e) return e;
            if (c.n!=1) return -EINVAL;
            if (!same(c.v[0],wanted)) continue;
            e=fields(r,&r->inf,l->value,&c); if (e) return e;
            if (!*c.v[0]) return -EINVAL;
            if (found && !same(c.v[0],r->plan.section)) return -EEXIST;
            e=put(r->plan.section,sizeof(r->plan.section),c.v[0]); if (e) return e;
            found=1;
        }
    }
    return found ? put(r->plan.model,sizeof(r->plan.model),wanted) : -ENOENT;
}
static int destination(struct resolver *r, const char *name)
{
    struct csv c; int e=get(r,&r->inf,"DestinationDirs",name,&c);
    if (e==-ENOENT) e=get(r,&r->inf,"DestinationDirs","DefaultDestDir",&c);
    if (e) return e;
    uint32_t id;
    if (c.n>2 || number(c.v[0],&id)) return -EINVAL;
    /* LDID_SYS in the period DDK. No arbitrary destination, help/fonts/ports
     * or modern NT dirid is silently redirected into a printer package. */
    if (id!=11 || (c.n==2 && *c.v[1])) return -EOPNOTSUPP;
    return 0;
}
static int add(struct resolver *r, const char *dest, const char *source, uint32_t flags)
{
    struct pp_inf_file f={0}; int e=basename(dest,f.destination); if (e) return e;
    e=basename(source,f.source); if (e) return e;
    /* Only the non-semantic warn/noskip flags are represented by this source
     * resolver. Replacement, deletion, boot and registration flags are refused. */
    if ((flags & ~3u) || flags==3) return -EOPNOTSUPP;
    f.flags=flags;
    for (unsigned i=0; i<r->plan.count; i++) if (same(f.destination,r->plan.files[i].destination)) {
        struct pp_inf_file *old=&r->plan.files[i];
        return same(f.source,old->source) && flags==old->flags ? 0 : -EEXIST;
    }
    if (r->plan.count==PP_FILES) return -E2BIG;
    r->plan.files[r->plan.count++]=f; return 0;
}
static int copyfiles(struct resolver *r, const char *value)
{
    /* Keep reference storage off the i686 4096-byte frame; nested helpers
     * need their own field list and the compiler may inline them. */
    struct csv *refs=malloc(sizeof(*refs)); if (!refs) return -ENOMEM;
    int e=fields(r,&r->inf,value,refs); if (e) goto done;
    for (unsigned j=0; j<refs->n; j++) {
        const char *name=refs->v[j];
        if (*name=='@') {
            e=destination(r,"DefaultDestDir"); if (!e) e=add(r,name+1,name+1,0);
            if (e) goto done; continue;
        }
        unsigned sec; e=section(&r->inf,name,&sec); if (e) goto done;
        e=destination(r,name); if (e) goto done;
        if (r->inf.section[sec].first==r->inf.section[sec].end) { e=-EINVAL; goto done; }
        for (unsigned i=r->inf.section[sec].first; i<r->inf.section[sec].end; i++) {
            struct line *l=&r->inf.line[i]; if (l->value) { e=-EINVAL; goto done; }
            struct csv c; e=fields(r,&r->inf,l->key,&c); if (e) goto done;
            if (c.n>4 || (c.n>2 && *c.v[2])) { e=-EOPNOTSUPP; goto done; }
            uint32_t flags=0; if (c.n==4 && *c.v[3]) { e=number(c.v[3],&flags); if (e) goto done; }
            e=add(r,c.v[0],c.n>1 && *c.v[1] ? c.v[1] : c.v[0],flags); if (e) goto done;
        }
    }
done:
    free(refs); return e;
}
/* Registry identities are not filesystem basenames. Keep quoted commas and
 * interior spaces, but never accept absolute paths, empty/alias components or
 * spelling which a later broker could normalize to a different key. */
static int reg_name(const char *s, char *out, size_t cap, int path)
{
    size_t n=strlen(s); if (n>=cap) return -E2BIG;
    if (n && (s[0]==' ' || s[n-1]==' ')) return -EINVAL;
    const char *part=s;
    for (size_t i=0;i<=n;i++) {
        unsigned ch=(unsigned char)s[i];
        if (ch && (ch<32 || ch>=127 || ch=='/' || ch==':' || (!path && ch=='\\'))) return -EINVAL;
        if (!ch || ch=='\\') {
            size_t len=(size_t)(s+i-part);
            if (path && n && (!len || *part==' ' || s[i-1]==' ' ||
                (len==1 && *part=='.') || (len==2 && part[0]=='.' && part[1]=='.'))) return -EINVAL;
            part=s+i+1;
        }
        out[i]=(char)fold(ch);
    }
    return 0;
}
static int reg_byte(const char *s, uint8_t *out)
{
    /* Binary AddReg fields are hexadecimal even without a 0x prefix. */
    if (!*s || strlen(s)>2) return -EINVAL;
    unsigned n=0;
    for (;*s;s++) {
        unsigned ch=fold((unsigned char)*s);
        unsigned digit=ch>='0' && ch<='9' ? ch-'0' : ch>='a' && ch<='f' ? ch-'a'+10 : 16;
        if (digit==16) return -EINVAL;
        n=n*16+digit;
    }
    *out=(uint8_t)n; return 0;
}
static int reg_same(const struct pp_inf_reg *a, const struct pp_inf_reg *b)
{
    return a->type==b->type && a->flags==b->flags && a->bytes==b->bytes &&
        !memcmp(a->data,b->data,a->bytes);
}
static int reg_identity(const struct pp_inf_reg *a, const struct pp_inf_reg *b)
{
    return (a->type==PP_INF_KEY)==(b->type==PP_INF_KEY) &&
        !strcmp(a->subkey,b->subkey) && !strcmp(a->name,b->name);
}
static int reg_fields(struct csv *c, struct pp_inf_reg *v)
{
    memset(v,0,sizeof(*v));
    if (c->n<2) return -EINVAL;
    if (!same(c->v[0],"HKR")) return -EOPNOTSUPP;
    int e=reg_name(c->v[1],v->subkey,sizeof(v->subkey),1); if (e) return e;
    if (c->n>2) { e=reg_name(c->v[2],v->name,sizeof(v->name),0); if (e) return e; }
    if (c->n>3 && *c->v[3]) { e=number(c->v[3],&v->flags); if (e) return e; }
    if (c->n==2) v->flags=16;
    if (v->flags==16) {
        if (!*v->subkey || *v->name) return -EINVAL;
        for (unsigned i=4;i<c->n;i++) if (*c->v[i]) return -EOPNOTSUPP;
        v->type=PP_INF_KEY; return 0;
    }
    unsigned flags=v->flags & ~2u;
    if (!flags) {
        if (c->n>5) return -EINVAL;
        const char *data=c->n==5 ? c->v[4] : "";
        v->bytes=(uint32_t)strlen(data)+1;
        if (v->bytes>sizeof(v->data)) return -E2BIG;
        memcpy(v->data,data,v->bytes); v->type=PP_INF_SZ;
    } else if (flags==1 || flags==0x10001) {
        v->type=flags==1 ? PP_INF_BINARY : PP_INF_DWORD;
        if (v->type==PP_INF_DWORD && c->n==5) {
            uint32_t n; e=number(c->v[4],&n); if (e) return e;
            for (unsigned j=0;j<4;j++) v->data[j]=(uint8_t)(n>>(j*8));
            v->bytes=4;
        } else {
            v->bytes=c->n>4 ? c->n-4 : 0;
            if (v->type==PP_INF_DWORD && v->bytes!=4) return -EINVAL;
            if (v->bytes>sizeof(v->data)) return -E2BIG;
            for (unsigned j=0;j<v->bytes;j++) { e=reg_byte(c->v[j+4],&v->data[j]); if (e) return e; }
        }
    } else return -EOPNOTSUPP;
    return 0;
}
static int addreg(struct resolver *r, const char *value)
{
    struct csv *refs=malloc(sizeof(*refs)), *c=malloc(sizeof(*c));
    struct pp_inf_reg *v=malloc(sizeof(*v));
    if (!refs || !c || !v) { free(refs); free(c); free(v); return -ENOMEM; }
    int e=fields(r,&r->inf,value,refs); if (e) goto done;
    for (unsigned j=0;j<refs->n;j++) {
        unsigned sec; e=section(&r->inf,refs->v[j],&sec); if (e) goto done;
        char security[PP_NAME]; size_t n=strlen(refs->v[j]);
        if (n+sizeof(".security")<=sizeof(security)) {
            memcpy(security,refs->v[j],n); memcpy(security+n,".security",sizeof(".security"));
            unsigned unused; if (!section(&r->inf,security,&unused)) { e=-EOPNOTSUPP; goto done; }
        }
        struct section *s=&r->inf.section[sec];
        if (s->first==s->end) { e=-EINVAL; goto done; }
        for (unsigned i=s->first;i<s->end;i++) {
            struct line *l=&r->inf.line[i]; if (l->value) { e=-EINVAL; goto done; }
            e=fields(r,&r->inf,l->key,c); if (e) goto done;
            e=reg_fields(c,v); if (e) goto done;
            unsigned k=0;
            for (;k<r->plan.registry_count;k++) {
                e=charge(r,1); if (e) goto done;
                if (reg_identity(v,&r->plan.registry[k])) {
                    if (!reg_same(v,&r->plan.registry[k])) { e=-EEXIST; goto done; }
                    break;
                }
            }
            if (k<r->plan.registry_count) continue;
            if (k==PP_INF_REGS) { e=-E2BIG; goto done; }
            unsigned total=v->bytes;
            for (k=0;k<r->plan.registry_count;k++) total+=r->plan.registry[k].bytes;
            if (total>PP_INF_REG_TOTAL) { e=-E2BIG; goto done; }
            r->plan.registry[r->plan.registry_count++]=*v;
        }
    }
done:
    free(refs); free(c); free(v); return e;
}
/* DataSection contains data only, never install directives. Limit the path
 * and reject cycles even when they would otherwise produce identical data. */
static int install(struct resolver *r, const char *name, unsigned depth)
{
    if (depth==PP_INF_DEPTH) return -EINVAL;
    unsigned sec; int e=section(&r->inf,name,&sec); if (e) return e;
    for (unsigned i=0; i<depth; i++) if (r->data_path[i]==sec) return -EINVAL;
    r->data_path[depth]=sec;
    struct section *s=&r->inf.section[sec];
    for (unsigned i=s->first; i<s->end; i++) {
        struct line *l=&r->inf.line[i]; const char *v;
        if (!l->value) return -EINVAL;
        e=lookup(r,&r->inf,sec,l->key,&v); if (e) return e;
        if (same(l->key,"CopyFiles") && !depth) { e=copyfiles(r,v); if (e) return e; continue; }
        if (same(l->key,"AddReg") && !depth) { e=addreg(r,v); if (e) return e; continue; }
        struct csv c; e=fields(r,&r->inf,v,&c); if (e) return e;
        if (c.n!=1) return -EOPNOTSUPP;
        char *field=NULL; size_t cap=PP_NAME;
        if (same(l->key,"DriverFile")) field=r->plan.driver;
        else if (same(l->key,"DataFile")) field=r->plan.data;
        else if (same(l->key,"ConfigFile")) field=r->plan.config;
        else if (same(l->key,"HelpFile")) field=r->plan.help;
        else if (same(l->key,"DefaultDataType")) { field=r->plan.datatype; cap=sizeof(r->plan.datatype); }
        else if (same(l->key,"DataSection")) { e=install(r,c.v[0],depth+1); if (e) return e; continue; }
        else return -EOPNOTSUPP;
        char normal[PP_NAME];
        if (cap==PP_NAME) { e=basename(c.v[0],normal); if (e) return e; }
        else { e=put(normal,sizeof(normal),c.v[0]); if (e) return e; }
        /* Ambiguous inherited overrides are refused, never order-dependent. */
        if (*field && !same(field,normal)) return -EEXIST;
        e=put(field,cap,normal); if (e) return e;
    }
    return 0;
}
/* SourceDisksNames: disk-description,tag-or-cab-file,unused,path. Shared by the
 * per-file lookup and the table of continuation-cabinet disks. */
static int disk_fill(const struct csv *c, uint32_t id, struct pp_inf_disk *d)
{
    memset(d,0,sizeof(*d)); d->id=id;
    if (c->n>4 || !*c->v[0] || (c->n>2 && *c->v[2] && strcmp(c->v[2],"0"))) return -EOPNOTSUPP;
    int e=put(d->description,sizeof(d->description),c->v[0]); if (e) return e;
    if (c->n>1 && *c->v[1]) { e=basename(c->v[1],d->tag); if (e) return e; }
    if (c->n>3) { e=relative(c->v[3],d->disk_path); if (e) return e; }
    size_t a=strlen(d->disk_path), t=strlen(d->tag);
    if (t>=4 && !strcmp(d->tag+t-4,".cab")) {
        memcpy(d->cabinet,d->disk_path,a); size_t end=a;
        if (end) d->cabinet[end++]='\\';
        memcpy(d->cabinet+end,d->tag,t+1);
    }
    return 0;
}
static int media(struct resolver *r, struct pp_inf_file *f)
{
    struct csv c; struct document *d=&r->inf;
    int e=get(r,d,"SourceDisksFiles",f->source,&c);
    if (e==-ENOENT && r->layout.text) { d=&r->layout; e=get(r,d,"SourceDisksFiles",f->source,&c); }
    if (e) return e;
    if (c.n>3 || number(c.v[0],&f->disk) || !f->disk) return -EINVAL;
    char subdir[256]={0};
    if (c.n>1) { e=relative(c.v[1],subdir); if (e) return e; }
    if (c.n==3 && *c.v[2]) { e=number(c.v[2],&f->declared_bytes); if (e) return e; }
    if (f->declared_bytes>PP_FILE_BYTES) return -EFBIG;
    char disk[16]; unsigned n=0; uint32_t num=f->disk;
    do { disk[n++]=(char)('0'+num%10); num/=10; } while (num);
    disk[n]=0; for (unsigned i=0; i<n/2; i++) { char t=disk[i]; disk[i]=disk[n-1-i]; disk[n-1-i]=t; }
    e=get(r,d,"SourceDisksNames",disk,&c);
    if (e==-ENOENT && d==&r->inf && r->layout.text) { d=&r->layout; e=get(r,d,"SourceDisksNames",disk,&c); }
    if (e) return e;
    struct pp_inf_disk *dk=&r->disk;
    e=disk_fill(&c,f->disk,dk); if (e) return e;
    memcpy(f->description,dk->description,sizeof(f->description));
    memcpy(f->tag,dk->tag,sizeof(f->tag));
    memcpy(f->disk_path,dk->disk_path,sizeof(f->disk_path));
    memcpy(f->cabinet,dk->cabinet,sizeof(f->cabinet));
    size_t a=strlen(f->disk_path), b=strlen(subdir);
    if (a+b+(a && b ? 1u : 0u)>=sizeof(f->subdir)) return -E2BIG;
    memcpy(f->subdir,f->disk_path,a); if (a && b) f->subdir[a++]='\\';
    memcpy(f->subdir+a,subdir,b+1); return 0;
}
/* Insert one disk by ascending id. An existing id keeps its first record
 * (the INF's own entry before the LayoutFile's); *added reports an insertion. */
static int disk_add(struct resolver *r, const struct pp_inf_disk *d, unsigned *added)
{
    struct pp_inf_plan *p=&r->plan; unsigned at=0;
    *added=0;
    for (;at<p->disk_count && p->disks[at].id<d->id;at++) {}
    if (at<p->disk_count && p->disks[at].id==d->id) return 0;
    if (p->disk_count==PP_INF_DISKS) return -E2BIG;
    memmove(&p->disks[at+1],&p->disks[at],(p->disk_count-at)*sizeof(p->disks[0]));
    p->disks[at]=*d; p->disk_count++; *added=1; return 0;
}
/* Referenced disks first (from the per-file records), then every other
 * SourceDisksNames entry that names a cabinet, INF before layout. A malformed
 * entry nothing references is skipped: it can only matter if a cabinet link
 * names it, and the media layer then reports the missing continuation. */
static int disk_table(struct resolver *r)
{
    struct pp_inf_plan *p=&r->plan; unsigned added;
    for (unsigned i=0;i<p->count;i++) {
        const struct pp_inf_file *f=&p->files[i]; struct pp_inf_disk *d=&r->disk;
        memset(d,0,sizeof(*d)); d->id=f->disk;
        memcpy(d->description,f->description,sizeof(d->description));
        memcpy(d->tag,f->tag,sizeof(d->tag));
        memcpy(d->disk_path,f->disk_path,sizeof(d->disk_path));
        memcpy(d->cabinet,f->cabinet,sizeof(d->cabinet));
        int e=disk_add(r,d,&added); if (e) return e;
    }
    struct document *docs[2]={&r->inf,&r->layout};
    for (unsigned k=0;k<2;k++) {
        struct document *d=docs[k]; unsigned sec;
        if (!d->text || section(d,"SourceDisksNames",&sec)) continue;
        for (unsigned i=d->section[sec].first;i<d->section[sec].end;i++) {
            int e=charge(r,1); if (e) return e;
            struct line *l=&d->line[i]; uint32_t id;
            if (!l->value || fields(r,d,l->key,&r->key) || r->key.n!=1 ||
                number(r->key.v[0],&id) || !id) continue;
            if (fields(r,d,l->value,&r->value) || disk_fill(&r->value,id,&r->disk) || !r->disk.cabinet[0]) continue;
            e=disk_add(r,&r->disk,&added); if (e) return e;
        }
    }
    return 0;
}
int pp_inf_disk_file(const struct pp_inf_plan *p, unsigned index, struct pp_inf_file *out)
{
    if (!out) return -EINVAL;
    memset(out,0,sizeof(*out));
    if (!p || index>=p->disk_count || index>=PP_INF_DISKS) return -EINVAL;
    const struct pp_inf_disk *d=&p->disks[index];
    if (!memchr(d->description,0,sizeof(d->description)) || !memchr(d->tag,0,sizeof(d->tag)) ||
        !memchr(d->disk_path,0,sizeof(d->disk_path)) || !memchr(d->cabinet,0,sizeof(d->cabinet))) return -EINVAL;
    out->disk=d->id;
    memcpy(out->description,d->description,sizeof(out->description));
    memcpy(out->tag,d->tag,sizeof(out->tag));
    memcpy(out->disk_path,d->disk_path,sizeof(out->disk_path));
    memcpy(out->subdir,d->disk_path,sizeof(out->disk_path));
    memcpy(out->cabinet,d->cabinet,sizeof(out->cabinet));
    return 0;
}
static int listed(const struct pp_inf_plan *p, const char *name)
{
    if (!*name) return 0;
    for (unsigned i=0; i<p->count; i++) if (!strcmp(name,p->files[i].destination)) return 0;
    return -ENOENT;
}
int pp_inf_layout_name(const struct pp_inf_input *inf, char out[PP_NAME])
{
    if (!out) return -EINVAL; memset(out,0,PP_NAME);
    if (!inf || !inf->name || inf->size>PP_METADATA_BYTES) return -EINVAL;
    struct resolver *r=calloc(1,sizeof(*r)); if (!r) return -ENOMEM;
    struct csv c; char name[PP_NAME]={0}; int e=parse(inf,&r->inf);
    if (!e) {
        e=get(r,&r->inf,"Version","LayoutFile",&c);
        if (e==-ENOENT) e=0;
        else if (!e) e=c.n==1 ? basename(c.v[0],name) : -EOPNOTSUPP;
    }
    struct pp_inf_input layout={NULL,0,name};
    if (!e) e=version(r,name[0] ? &layout : NULL);
    if (!e) strcpy(out,name);
    free(r->inf.text); free(r); return e;
}
/* Continuation 22: the model list of the Add Printer wizard's Have Disk page: the [Manufacturer] entries of the INF with the models of each manufacturer's section,
 * names expanded through [Strings] exactly as model() reads them, in INF order, each model once per manufacturer. The INF must be a Windows 9x printer INF
 * (version() checks the same Signature and Class); a model whose install section the resolver would refuse is still listed (the copy repeats the full check). */
int pp_inf_models(const struct pp_inf_input *inf, const struct pp_inf_input *layout, struct pp_inf_model *out, unsigned cap, unsigned *count)
{
    if (count) *count = 0;
    if (!inf || !inf->name || (layout && !layout->name) || !out || !cap || !count) return -EINVAL;
    if (inf->size>PP_METADATA_BYTES) return -E2BIG;
    struct resolver *r=calloc(1,sizeof(*r)); struct csv *fields3=calloc(3,sizeof(*fields3));     /* off the 4096-byte i686 frame */
    if (!r || !fields3) { free(r); free(fields3); return -ENOMEM; }
    struct csv *c=&fields3[0], *m=&fields3[1], *key=&fields3[2];
    int e=parse(inf,&r->inf);
    if (!e) {
        /* the same Version checks, without a layout file (its own check needs the layout's name) */
        e=get(r,&r->inf,"Version","Signature",c);
        if (!e && (c->n!=1 || (!same(c->v[0],"$Windows 95$") && !same(c->v[0],"$Chicago$")))) e=-EOPNOTSUPP; /* l10n-ignore: INF Signature value */
        if (!e) e=get(r,&r->inf,"Version","Class",c);
        if (!e && (c->n!=1 || !same(c->v[0],"Printer"))) e=-EOPNOTSUPP;
    }
    unsigned mfg=0;
    if (!e) e=section(&r->inf,"Manufacturer",&mfg);
    unsigned n=0;
    for (unsigned i=e ? 0 : r->inf.section[mfg].first; !e && i<r->inf.section[mfg].end; i++) {
        struct line *l=&r->inf.line[i];
        if (!l->value) { e=-EINVAL; break; }
        char mname[PP_NAME]; mname[0]=0;
        int ke=fields(r,&r->inf,l->key,key);
        if (ke || key->n!=1 || strlen(key->v[0])>=sizeof(mname)) { e=ke ? ke : -EINVAL; break; }
        strcpy(mname,key->v[0]);
        e=fields(r,&r->inf,l->value,c); if (e) break;
        if (c->n!=1 || !*c->v[0]) { e=-EOPNOTSUPP; break; }
        unsigned sec; e=section(&r->inf,c->v[0],&sec); if (e) break;
        for (unsigned j=r->inf.section[sec].first; j<r->inf.section[sec].end; j++) {
            struct line *ml=&r->inf.line[j]; if (!ml->value) { e=-EINVAL; break; }
            e=fields(r,&r->inf,ml->key,m); if (e) break;
            if (m->n!=1 || !*m->v[0] || strlen(m->v[0])>=sizeof(out[0].model)) { e=-EINVAL; break; }
            unsigned dup=0; for (unsigned k=0; k<n; k++) if (same(out[k].model,m->v[0]) && same(out[k].manufacturer,mname)) dup=1;
            if (dup) continue;
            if (n==cap) { e=-E2BIG; break; }
            strcpy(out[n].model,m->v[0]); strcpy(out[n].manufacturer,mname); n++;
        }
    }
    free(r->inf.text); free(r->layout.text); free(r); free(fields3);
    if (e) { memset(out,0,cap*sizeof(*out)); return e; }
    *count=n; return n ? 0 : -ENOENT;
}
int pp_inf_resolve(const struct pp_inf_input *inf, const struct pp_inf_input *layout,
                   const char *wanted, struct pp_inf_plan *out)
{
    if (!out) return -EINVAL;
    memset(out,0,sizeof(*out));
    if (!inf || !inf->name || (layout && !layout->name) || !wanted || !*wanted || strlen(wanted)>=sizeof(out->model)) return -EINVAL;
    if (inf->size>PP_METADATA_BYTES || (layout && layout->size>PP_METADATA_BYTES-inf->size)) return -E2BIG;
    for (const unsigned char *p=(const void *)wanted; *p; p++) if (*p<32 || *p>=127) return -EILSEQ;
    struct resolver *r=calloc(1,sizeof(*r)); if (!r) return -ENOMEM;
    int e=parse(inf,&r->inf);
    if (!e && layout) e=parse(layout,&r->layout);
    if (!e) e=version(r,layout);
    if (!e) e=model(r,wanted);
    if (!e) e=install(r,r->plan.section,0);
    if (!e && !r->plan.driver[0]) e=basename(r->plan.section,r->plan.driver);
    if (!e && !r->plan.data[0]) e=basename(r->plan.section,r->plan.data);
    if (!e && !r->plan.config[0]) e=put(r->plan.config,sizeof(r->plan.config),r->plan.driver);
    if (!e && !r->plan.datatype[0]) e=put(r->plan.datatype,sizeof(r->plan.datatype),"RAW");
    if (!e && !same(r->plan.datatype,"RAW")) e=-EOPNOTSUPP;
    if (!e) e=put(r->plan.datatype,sizeof(r->plan.datatype),"RAW");
    if (!e && r->plan.catalog[0]) e=add(r,r->plan.catalog,r->plan.catalog,0);
    if (!e && (!r->plan.count || listed(&r->plan,r->plan.driver) || listed(&r->plan,r->plan.data) ||
                listed(&r->plan,r->plan.config) || listed(&r->plan,r->plan.help))) e=-ENOENT;
    uint64_t total=0;
    for (unsigned i=0; !e && i<r->plan.count; i++) {
        e=media(r,&r->plan.files[i]); total+=r->plan.files[i].declared_bytes;
        if (!e && total>PP_PACKAGE_BYTES) e=-EFBIG;
    }
    if (!e) e=disk_table(r);
    uint8_t registry[32];
    if (!e) e=pp_inf_registry_digest(&r->plan,registry);
    if (!e) {
        sha256(inf->bytes,inf->size,r->plan.inf_digest);
        if (layout) sha256(layout->bytes,layout->size,r->plan.layout_digest);
        *out=r->plan;
    }
    free(r->inf.text); free(r->layout.text); free(r); return e;
}
int pp_inf_metadata(const struct pp_inf_plan *p, enum pp_peer peer, const char *root, struct pp_metadata *out)
{
    if (!out) return -EINVAL;
    memset(out,0,sizeof(*out));
    if (!p || !root || !p->count || p->count>PP_FILES) return -EINVAL;
    if (p->registry_count) return -EOPNOTSUPP;
    if (!memchr(p->model,0,sizeof(p->model)) || !memchr(p->driver,0,sizeof(p->driver)) ||
        !memchr(p->data,0,sizeof(p->data)) || !memchr(p->config,0,sizeof(p->config)) ||
        !memchr(p->help,0,sizeof(p->help)) || !memchr(p->datatype,0,sizeof(p->datatype))) return -EINVAL;
    struct pp_metadata *m=calloc(1,sizeof(*m)); if (!m) return -ENOMEM;
    m->peer=peer; m->count=p->count;
    int e=put(m->source,sizeof(m->source),root);
    if (!e) e=put(m->model,sizeof(m->model),p->model);
    if (!e) e=put(m->environment,sizeof(m->environment),PP_ENVIRONMENT);
    if (!e) e=put(m->driver,sizeof(m->driver),p->driver);
    if (!e) e=put(m->data,sizeof(m->data),p->data);
    if (!e) e=put(m->config,sizeof(m->config),p->config);
    if (!e) e=put(m->help,sizeof(m->help),p->help);
    if (!e) e=put(m->datatype,sizeof(m->datatype),p->datatype);
    for (unsigned i=0; !e && i<p->count; i++) {
        const struct pp_inf_file *f=&p->files[i];
        if (!memchr(f->source,0,sizeof(f->source)) || !memchr(f->destination,0,sizeof(f->destination))) e=-EINVAL;
        else if (f->subdir[0] || f->cabinet[0] || strcmp(f->source,f->destination)) e=-EOPNOTSUPP;
        else e=put(m->files[i].name,sizeof(m->files[i].name),f->destination);
    }
    if (!e) e=pp_metadata_valid(m);
    if (!e) *out=*m;
    free(m); return e;
}
static void reg_number(struct sha256_ctx *h, uint32_t n)
{
    uint8_t b[4]={(uint8_t)n,(uint8_t)(n>>8),(uint8_t)(n>>16),(uint8_t)(n>>24)};
    sha256_update(h,b,4);
}
static void reg_text(struct sha256_ctx *h, const char *s)
{ reg_number(h,(uint32_t)strlen(s)); sha256_update(h,s,strlen(s)); }
int pp_inf_registry_digest(const struct pp_inf_plan *p, uint8_t out[32])
{
    if (!out) return -EINVAL;
    memset(out,0,32);
    if (!p || p->registry_count>PP_INF_REGS) return -EINVAL;
    struct sha256_ctx h; sha256_init(&h);
    static const char domain[]="CiukiOS Point and Print registry plan 1"; /* l10n-ignore: digest domain tag */
    sha256_update(&h,domain,sizeof(domain)-1); reg_number(&h,p->registry_count);
    unsigned total=0;
    for (unsigned i=0;i<p->registry_count;i++) {
        const struct pp_inf_reg *v=&p->registry[i]; char key[256], name[128];
        if (!memchr(v->subkey,0,sizeof(v->subkey)) || !memchr(v->name,0,sizeof(v->name))) return -EINVAL;
        if (reg_name(v->subkey,key,sizeof(key),1) || reg_name(v->name,name,sizeof(name),0) ||
            strcmp(key,v->subkey) || strcmp(name,v->name)) return -EINVAL;
        if (v->bytes>sizeof(v->data) || v->bytes>PP_INF_REG_TOTAL-total) return -E2BIG;
        total+=v->bytes;
        unsigned flags=v->flags & ~2u;
        if (v->type==PP_INF_KEY) {
            if (v->flags!=16 || !*key || *name || v->bytes) return -EINVAL;
        } else if (v->type==PP_INF_SZ) {
            if (flags || !v->bytes || v->data[v->bytes-1] || memchr(v->data,0,v->bytes-1)) return -EINVAL;
            for (unsigned j=0;j+1<v->bytes;j++)
                if ((v->data[j]<32 && v->data[j]!='\t') || v->data[j]>=127) return -EILSEQ;
        } else if (v->type==PP_INF_BINARY) {
            if (flags!=1) return -EINVAL;
        } else if (v->type==PP_INF_DWORD) {
            if (flags!=0x10001 || v->bytes!=4) return -EINVAL;
        } else return -EOPNOTSUPP;
        for (unsigned j=0;j<i;j++) if (reg_identity(v,&p->registry[j])) return -EEXIST;
        reg_text(&h,key); reg_text(&h,name); reg_number(&h,v->type);
        reg_number(&h,v->flags); reg_number(&h,v->bytes); sha256_update(&h,v->data,v->bytes);
    }
    sha256_final(&h,out); return 0;
}
