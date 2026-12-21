/* SPDX-License-Identifier: MIT
 * fx-testerlogs privacy filter (bundle.h).
 *
 * Round 4 (build/codex/review-testerlogs-3.md, lead directive "the filter
 * becomes an allow-list"): every record is filtered by its declared schema,
 * log_schema.inc, which scripts/gen_log_schema.py derives from the record
 * format strings of the sources (a new tag, key or message text makes the
 * committed table stale and tests/host/test_testerlogs.py fail). A record
 * keeps only:
 *   - its tag, when the schema has it (else "[tag] <N fields>");
 *   - prose that is one of the tag's fixed message texts (the text between
 *     the keys of its format strings, positional values filtered by class);
 *     any other prose is <text>;
 *   - "key=value" for a key the tag declares, the value filtered by the
 *     key's pattern and class; an unknown key is "<key>=<value>".
 * Value classes (enum ls_class): numbers by shape; enums of the literals an
 * argument can take; hardware strings (printable, no known name); paths
 * under the program/system roots after resolving "." and ".." (else
 * <path>); program/module/shortcut and symbol names without provenance; versions, sizes
 * and durations, bus ids by grammar; the CiukiOS code literals ("word");
 * user, host, URL, network, MAC, IP, input and free text are replaced.
 * No prefix is trusted: [console] and [user N] output, sectest and
 * ciuki-update lines match their schemas like every record; anything else
 * a program printed is <program output, N bytes>. A continuation of a line
 * split for length inherits the classification of its first part
 * (hr_scrub_piece). Every account name of length >= 1 is an identity. */
#include "bundle.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

/* MANIFEST.TXT counter keys. */
const char *const hr_scrub_names[HR_SCRUB_KINDS]={"names","user_paths","ip_addresses","mac_addresses","email_addresses",
    "urls","host_names","irc_telegram_ids","free_text","input_events","program_names","control_bytes"};

static int lower(int c) { return c>='A' && c<='Z' ? c+32 : c; }
static int digit(int c) { return c>='0' && c<='9'; }
static int upper_c(int c) { return c>='A' && c<='Z'; }
static int lower_c(int c) { return c>='a' && c<='z'; }
static int alpha(int c) { return upper_c(c) || lower_c(c); }
static int alnum(int c) { return digit(c) || alpha(c); }
static int hexd(int c) { return digit(c) || (c>='a' && c<='f') || (c>='A' && c<='F'); }
/* Word bytes: letters, digits, '_' and every UTF-8 byte (names in any script). */
static int wordc(int c) { return alnum(c) || c=='_' || (unsigned char)c>=0x80; }
static int sep(int c) { return c=='/' || c=='\\'; }
static int ieq(const char *a,const char *b,size_t n)
{
    for (size_t i=0;i<n;i++) {
        int x=lower((unsigned char)a[i]),y=lower((unsigned char)b[i]);
        if (sep(x) && sep(y)) continue;
        if (x!=y) return 0;
    }
    return 1;
}
static int in_list(const char *s,size_t n,const char *const *list)
{
    for (unsigned i=0;list[i];i++) if (strlen(list[i])==n && ieq(s,list[i],n)) return 1;
    return 0;
}

/* ---- identity ---- */
static const char *const generic_names[]={"default","default user","all users","public","shared","guest","administrator", /* l10n-ignore: folder names matched in English log text */
    "admin","system","root","user","users","ciuki","ciukios","localhost","workgroup","mshome","none","unknown","everyone",0};
static size_t trimmed(const char **text)
{
    while (**text==' ') (*text)++;
    size_t n=strlen(*text); while (n && ((*text)[n-1]==' ' || (*text)[n-1]=='\r' || (*text)[n-1]=='\n')) n--;
    return n;
}
int hr_identity_add(struct hr_identity *id,unsigned kind,const char *text)
{
    if (!id || kind>=HR_ID_KINDS || !text) return -EINVAL;
    size_t n=trimmed(&text);
    /* Round 4 (review 3, P1-6): every name of length >= 1 is an identity, a
     * single digit included (apps/accounts/account_rules.h accepts it). */
    if (!n || n>=HR_ID_LEN || in_list(text,n,generic_names)) return 0;
    for (size_t i=0;i<n;i++) {
        unsigned char c=(unsigned char)text[i];
        if (c<32 || c==127) return -EINVAL;
    }
    for (unsigned i=0;i<id->count;i++) if (id->words[i].length==n && ieq(id->words[i].text,text,n)) return 0;
    if (id->count==HR_ID_WORDS) return -ENOSPC;
    id->words[id->count].kind=(uint8_t)kind; id->words[id->count].length=(uint8_t)n;
    memcpy(id->words[id->count].text,text,n); id->words[id->count].text[n]=0; id->count++;
    return 0;
}
int hr_identity_protect(struct hr_identity *id,const char *text)
{
    if (!id || !text) return -EINVAL;
    size_t n=trimmed(&text);
    if (!n || n>=HR_ID_LEN) return 0;
    for (size_t i=0;i<n;i++) if ((unsigned char)text[i]<32 || text[i]==127) return -EINVAL;
    for (unsigned i=0;i<id->hardware_count;i++) if (id->hardware[i].length==n && !memcmp(id->hardware[i].text,text,n)) return 0;
    if (id->hardware_count==HR_ID_HARDWARE) return -ENOSPC;
    id->hardware[id->hardware_count].length=(uint8_t)n;
    memcpy(id->hardware[id->hardware_count].text,text,n); id->hardware[id->hardware_count].text[n]=0; id->hardware_count++;
    return 0;
}
/* The report's hardware labels (report.c hr_format, English and the Italian
 * catalog apps/hwreport/po/it.po). */
static const char *const report_cpu_labels[]={"Vendor","Brand","Produttore","Marchio",0}; /* l10n-ignore: report.c labels matched in archive text */
static const char *const report_smbios_labels[]={"Vendor","Product","BIOS vendor","BIOS version","BIOS date","Produttore","Prodotto", /* l10n-ignore: report.c labels matched in archive text */
    "Produttore del BIOS","Versione del BIOS","Data del BIOS",0}; /* l10n-ignore: report.c labels matched in archive text */
int hr_identity_protect_report(struct hr_identity *id,const char *text,size_t n)
{
    if (!id || (n && !text)) return -EINVAL;
    const char *const *labels=NULL; int e=0;
    for (size_t at=0;at<n;) {
        size_t end=at; while (end<n && text[end]!='\n') end++;
        size_t stop=end; if (stop>at && text[stop-1]=='\r') stop--;
        const char *line=text+at; size_t k=stop-at;
        /* "[CPU]", "[SMBIOS]", "[PCI devices]": the report's section headings (never translated). */
        if (k>=2 && line[0]=='[' && line[k-1]==']')
            labels=k==5 && !memcmp(line,"[CPU]",5) ? report_cpu_labels : k==8 && !memcmp(line,"[SMBIOS]",8) ? report_smbios_labels : NULL;
        else if (labels) {
            size_t colon=0; while (colon+1<k && !(line[colon]==':' && line[colon+1]==' ')) colon++;
            if (colon+1<k && in_list(line,colon,labels)) {
                char value[HR_ID_LEN]; size_t v=k-colon-2; if (v>=sizeof(value)) v=sizeof(value)-1;
                memcpy(value,line+colon+2,v); value[v]=0;
                int r=hr_identity_protect(id,value); if (r && !e) e=r;
            }
        }
        at=end<n ? end+1 : end;
    }
    return e==-EINVAL ? 0 : e;
}
/* Executable and module extensions (bundle.h hr_program_file). */
static const char *const program_extensions[]={"exe","com","bat","pif","scr","cmd",0};
static const char *const module_extensions[]={"dll","drv","sys","vxd","ocx","cpl","acm","ax","tlb","386","nls",0};
static size_t extension_of(const char *s,size_t n)   /* index after the last '.', or n */
{
    size_t dot=n; while (dot && s[dot-1]!='.' && !sep(s[dot-1])) dot--;
    return dot && s[dot-1]=='.' ? dot : n;
}
static int program_extension(const char *s,size_t n)
{
    size_t e=extension_of(s,n);
    return e<n && (in_list(s+e,n-e,program_extensions) || in_list(s+e,n-e,module_extensions));
}
int hr_program_file(const char *name)
{
    if (!name) return 0;
    size_t n=strlen(name), e=extension_of(name,n);
    return n && (e==n || program_extension(name,n));
}
int hr_identity_program(struct hr_identity *id,const char *path)
{
    if (!id || !path) return -EINVAL;
    const char *base=path; for (const char *p=path;*p;p++) if (sep(*p)) base=p+1;
    size_t n=strlen(base);
    if (!n || n>=HR_PROGRAM_LEN || !hr_program_file(base)) return 0;
    for (size_t i=0;i<n;i++) if ((unsigned char)base[i]<33 || base[i]==127) return 0;
    for (unsigned i=0;i<id->program_count;i++) if (strlen(id->programs[i])==n && ieq(id->programs[i],base,n)) return 0;
    if (id->program_count==HR_ID_PROGRAMS) { id->program_overflow++; return -ENOSPC; }
    memcpy(id->programs[id->program_count],base,n); id->programs[id->program_count][n]=0; id->program_count++;
    return 0;
}
/* apps/control/programs_owned.inc: struct own_header {char magic[8],
 * name[64], key[260], location[260]; uint32_t kind, count;} (600 bytes),
 * then count struct own_file {char path[260]; uint32_t shared, size, hash;}
 * (272 bytes each), at most CP_PROGRAM_FILES_MAX (1024). */
#define OWN_HEADER 600u
#define OWN_FILE 272u
#define OWN_PATH 260u
#define OWN_FILES_MAX 1024u
int hr_identity_programs_own(struct hr_identity *id,const void *record,size_t n)
{
    const unsigned char *r=record;
    if (!id || !r || n<OWN_HEADER || memcmp(r,"CIUKOWN1",8)) return -EINVAL;
    uint32_t count=(uint32_t)r[596]|(uint32_t)r[597]<<8|(uint32_t)r[598]<<16|(uint32_t)r[599]<<24;
    if (count>OWN_FILES_MAX || n<OWN_HEADER+(size_t)count*OWN_FILE) return -EINVAL;
    for (uint32_t i=0;i<count;i++) {
        char path[OWN_PATH];
        memcpy(path,r+OWN_HEADER+(size_t)i*OWN_FILE,OWN_PATH); path[OWN_PATH-1]=0;
        (void)hr_identity_program(id,path);
    }
    return 0;
}
/* Round 4: an Uninstall entry's DisplayIcon or UninstallString names the
 * program's executable (Windows 98 Resource Kit ch. 31, wrkc31_10.htm: the
 * Install/Uninstall list is HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall).
 * Takes the value as written ("C:\Games\Quake\quake.exe,0", a quoted path
 * followed by arguments) and adds the executable's base name. */
int hr_identity_program_command(struct hr_identity *id,const char *value)
{
    if (!id || !value) return -EINVAL;
    while (*value==' ') value++;
    char path[260]; size_t n=0;
    enum { QUOTE=0x22 };   /* a double quote */
    if (*value==QUOTE) { value++; while (value[n] && value[n]!=QUOTE && n<sizeof(path)-1) { path[n]=value[n]; n++; } }
    else {
        /* Unquoted: up to the first ',' (icon index) or to the end of the
         * first token that ends with a program extension. */
        size_t end=0, cut=0;
        while (value[end] && value[end]!=',' && end<sizeof(path)-1) {
            end++;
            if ((value[end]==' ' || !value[end] || value[end]==',') && program_extension(value,end)) { cut=end; break; }
        }
        n=cut ? cut : end;
        memcpy(path,value,n);
    }
    path[n]=0;
    while (n && path[n-1]==' ') path[--n]=0;
    if (!n) return 0;
    const char *base=path; for (const char *p=path;*p;p++) if (sep(*p)) base=p+1;
    if (!program_extension(base,strlen(base))) return 0;
    return hr_identity_program(id,path);
}

/* ---- output ---- */
struct out { char *p; size_t n,cap; int full; uint32_t *control; };
static void put(struct out *o,const char *s,size_t n)
{
    if (o->full) return;
    if (n>o->cap-o->n) { o->full=1; return; }
    /* No control byte reaches the archive (bundle.h): a tab is a space. */
    for (size_t i=0;i<n;i++) {
        unsigned char c=(unsigned char)s[i];
        if (c<32 || c==127) { o->p[o->n+i]=c=='\t' ? ' ' : '?'; if (c!='\t' && o->control) (*o->control)++; }
        else o->p[o->n+i]=(char)c;
    }
    o->n+=n;
}
static void puts_(struct out *o,const char *s) { put(o,s,strlen(s)); }
static void putc_(struct out *o,char c) { put(o,&c,1); }

/* ---- the generated schema (scripts/gen_log_schema.py) ---- */
/* Value classes: the order of CLASSES in the generator (checked by
 * tests/host/test_testerlogs.py); an enum k is LS_ENUM+k. */
enum ls_class { LS_LITERAL, LS_DEC, LS_HEX, LS_FLOAT, LS_CHAR, LS_TEXT, LS_USER, LS_HOST, LS_URL, LS_NETWORK, LS_MAC, LS_IP,
                LS_INPUT, LS_HARDWARE, LS_PATH, LS_MODULE, LS_SYMBOL, LS_VERSION, LS_UNIT, LS_BUSID, LS_FIELD, LS_DATE,
                LS_WORD, LS_ENUM=32 };
/* Tag flags: input events, self-test, numbered ("[ata%u]"), the kernel's
 * [console] records (a line with any replacement is program output), a
 * leading word instead of a tag ("sectest", "CIUKI_TEST"), the untagged lines. */
enum { LS_F_INPUT=1, LS_F_SELFTEST=2, LS_F_NUMBERED=4, LS_F_CONSOLE=8, LS_F_PREFIX=16, LS_F_UNTAGGED=32 };
struct ls_pattern { uint32_t first, count; };
struct ls_tag { uint32_t hash, flags, prose_first, prose_count, key_first, key_count; };
struct ls_key { uint32_t hash, pattern; };
struct ls_enum { uint32_t first, count; };
struct ls_json_key { uint32_t context, key; uint16_t cls; uint8_t kind, width; };
#include "log_schema.inc"

/* FNV-1a (the generator's fnv and fnv32). */
static uint64_t ls_hash64(const char *s,size_t n)
{
    uint64_t h=0xcbf29ce484222325ull;
    for (size_t i=0;i<n;i++) { h^=(unsigned char)s[i]; h*=0x100000001b3ull; }
    return h;
}
static uint32_t ls_hash32(const char *s,size_t n)
{
    uint32_t h=0x811c9dc5u;
    for (size_t i=0;i<n;i++) { h^=(unsigned char)s[i]; h*=0x01000193u; }
    return h;
}
static const struct ls_tag *ls_tag_find(const char *name,size_t n)
{
    uint32_t h=ls_hash32(name,n); size_t lo=0, hi=LS_TAGS;
    while (lo<hi) {
        size_t mid=(lo+hi)/2;
        if (ls_tags[mid].hash<h) lo=mid+1; else hi=mid;
    }
    return lo<LS_TAGS && ls_tags[lo].hash==h ? &ls_tags[lo] : NULL;
}
static int ls_in64(const uint64_t *values,size_t count,uint64_t h)
{
    size_t lo=0, hi=count;
    while (lo<hi) { size_t mid=(lo+hi)/2; if (values[mid]<h) lo=mid+1; else hi=mid; }
    return lo<count && values[lo]==h;
}
static int ls_lexicon_has(const char *s,size_t n)
{
    uint32_t h=ls_hash32(s,n); size_t lo=0, hi=LS_LEXICON;
    while (lo<hi) { size_t mid=(lo+hi)/2; if (ls_lexicon[mid]<h) lo=mid+1; else hi=mid; }
    return lo<LS_LEXICON && ls_lexicon[lo]==h;
}
/* The key rows of tag t for a key name: [*first, *first+*count). */
static int ls_key_rows(const struct ls_tag *t,const char *k,size_t n,uint32_t *first,uint32_t *count)
{
    uint32_t h=ls_hash32(k,n), lo=t->key_first, hi=t->key_first+t->key_count;
    while (lo<hi) { uint32_t mid=lo+(hi-lo)/2; if (ls_keys[mid].hash<h) lo=mid+1; else hi=mid; }
    uint32_t e=lo; while (e<t->key_first+t->key_count && ls_keys[e].hash==h) e++;
    *first=lo; *count=e-lo;
    return e>lo;
}

/* ---- state ---- */
struct st {
    const struct hr_identity *id;
    struct out o;
    struct hr_scrub_counts *c;
    unsigned replaced;      /* replacements made in this line */
};
static void replaced(struct st *x,const char *placeholder,unsigned counter)
{
    puts_(&x->o,placeholder); x->c->kind[counter]++; x->replaced++;
}

/* ---- matching a pattern ---- */
#define LS_SLOTS 64u
#define LS_STEPS 20000u
struct match {
    const char *s; size_t n; unsigned steps;
    uint32_t at[LS_SLOTS], len[LS_SLOTS];
};
/* The longest prefix of s[a,n) a numeric conversion can print. */
static size_t shape_end(unsigned cls,const char *s,size_t a,size_t n)
{
    size_t i=a;
    switch (cls) {
    case LS_DEC:
        if (i<n && (s[i]=='-' || s[i]=='+')) i++;
        while (i<n && digit(s[i])) i++;
        return i;
    case LS_HEX:
        if (i+1<n && s[i]=='0' && (s[i+1]=='x' || s[i+1]=='X')) i+=2;
        while (i<n && hexd(s[i])) i++;
        if (i==a && n-a>=5 && !memcmp(s+a,"(nil)",5)) i=a+5;
        return i;
    case LS_FLOAT:
        if (i<n && (s[i]=='-' || s[i]=='+')) i++;
        if (n-i>=3 && (ieq(s+i,"inf",3) || ieq(s+i,"nan",3))) return i+3;
        while (i<n && (digit(s[i]) || s[i]=='.')) i++;
        if (i<n && (s[i]=='e' || s[i]=='E')) { size_t k=i+1; if (k<n && (s[k]=='-' || s[k]=='+')) k++; if (k<n && digit(s[k])) { i=k; while (i<n && digit(s[i])) i++; } }
        return i;
    default:   /* LS_DATE: an ISO 8601 date and time */
        while (i<n && (digit(s[i]) || strchr("TZ:.+-",s[i]))) i++;
        return i;
    }
}
static int shape_ok(unsigned cls,const char *v,size_t n)
{
    size_t i=0;
    if (!n) return 0;
    switch (cls) {
    case LS_DEC:
        if (v[0]=='-' || v[0]=='+') i++;
        if (i==n) return 0;
        for (;i<n;i++) if (!digit(v[i])) return 0;
        return 1;
    case LS_HEX:
        if (n==5 && !memcmp(v,"(nil)",5)) return 1;
        if (n>2 && v[0]=='0' && (v[1]=='x' || v[1]=='X')) i=2;
        if (i==n) return 0;
        for (;i<n;i++) if (!hexd(v[i])) return 0;
        return 1;
    case LS_FLOAT: {
        if (v[0]=='-' || v[0]=='+') i++;
        if (n-i==3 && (ieq(v+i,"inf",3) || ieq(v+i,"nan",3))) return 1;
        size_t digits=0, dots=0;
        for (;i<n && (digit(v[i]) || v[i]=='.');i++) { digits+=digit(v[i]); dots+=v[i]=='.'; }
        if (dots>1) return 0;   /* "192.168.7.77" is no number */
        if (i<n && (v[i]=='e' || v[i]=='E')) { i++; if (i<n && (v[i]=='-' || v[i]=='+')) i++; if (i==n) return 0; while (i<n && digit(v[i])) i++; }
        return digits && i==n;
    }
    default:
        return digit(v[0]) && shape_end(cls,v,0,n)==n;
    }
}
/* Matches parts [part,end) of a pattern against m->s[i,m->n): literals by
 * hash, numbers by shape (longest first), every other class lazily. */
static int pm(struct match *m,uint32_t part,uint32_t end,size_t i,unsigned slot)
{
    if (++m->steps>LS_STEPS) return 0;
    if (part==end) return i==m->n;
    uint32_t meta=ls_part_meta[part]; unsigned cls=meta>>12;
    const char *s=m->s; size_t n=m->n;
    if (cls==LS_LITERAL) {
        size_t len=meta&0xfffu;
        if (n-i<len || len>LS_STEPS-m->steps) return 0;
        m->steps+=(unsigned)len;
        if (ls_hash64(s+i,len)!=ls_part_hash[part]) return 0;
        return pm(m,part+1,end,i+len,slot);
    }
    if (slot>=LS_SLOTS) return 0;
    int pad=(int)(meta&1u);
    m->at[slot]=(uint32_t)i;
    size_t a=i;
    if (pad) while (a<n && s[a]==' ') {
        if (++m->steps>LS_STEPS) return 0;
        a++;
    }
    if (cls==LS_DEC || cls==LS_HEX || cls==LS_FLOAT || cls==LS_DATE) {
        /* Bound the initial scan too: a preceding lazy string slot can
         * otherwise restart it at every byte of the same long number. */
        size_t remaining=LS_STEPS-m->steps;
        size_t limit=n-a>remaining ? a+remaining : n;
        size_t end_number=shape_end(cls,s,a,limit);
        m->steps+=(unsigned)(end_number-a);
        if (end_number==limit && limit<n) return 0;
        for (size_t k=end_number;k>a;k--) {
            /* Numeric backtracking used to keep rescanning shorter prefixes
             * after recursive pm() exhausted LS_STEPS. Charge the validation
             * work too: a long malformed number must fail closed promptly,
             * including in generated reports after input progress is 100%. */
            if (m->steps>=LS_STEPS || k-a>LS_STEPS-m->steps) return 0;
            m->steps+=(unsigned)(k-a);
            if (!shape_ok(cls,s+a,k-a)) continue;
            size_t t=k;
            for (;;) {
                m->len[slot]=(uint32_t)(t-i);
                if (pm(m,part+1,end,t,slot+1)) return 1;
                if (!pad || t>=n || s[t]!=' ' || m->steps>LS_STEPS) break;
                t++;
            }
        }
        return 0;
    }
    if (cls==LS_CHAR) {
        if (a>=n) return 0;
        m->len[slot]=(uint32_t)(a+1-i);
        return pm(m,part+1,end,a+1,slot+1);
    }
    for (size_t j=i;j<=n;j++) {
        m->len[slot]=(uint32_t)(j-i);
        if (pm(m,part+1,end,j,slot+1)) return 1;
        if (m->steps>LS_STEPS) return 0;
    }
    return 0;
}
static int pattern_match(struct match *m,uint32_t pattern,const char *s,size_t n)
{
    m->s=s; m->n=n; m->steps=0;
    const struct ls_pattern *p=&ls_patterns[pattern];
    return pm(m,p->first,p->first+p->count,0,0);
}

/* ---- value recognisers ---- */
static size_t ipv4_at(const char *s,size_t n,unsigned octet[4])
{
    size_t i=0;
    for (unsigned g=0;g<4;g++) {
        size_t start=i; unsigned v=0;
        while (i<n && digit(s[i]) && i-start<3) v=v*10+(unsigned)(s[i++]-'0');
        if (i==start || v>255 || (i<n && digit(s[i]))) return 0;
        octet[g]=v;
        if (g<3) { if (i>=n || s[i]!='.') return 0; i++; }
    }
    if (i<n && (wordc(s[i]) || (s[i]=='.' && i+1<n && digit(s[i+1])))) return 0;
    return i;
}
static int netmask(const unsigned o[4])
{
    uint32_t v=(o[0]<<24)|(o[1]<<16)|(o[2]<<8)|o[3];
    return v && (((~v)+1u)&(~v))==0; /* ones then zeros */
}
/* IEEE 802 MAC: 00:0c:29:ab:cd:ef, 00-0C-29-AB-CD-EF and 000c.29ab.cdef. */
static size_t mac_at(const char *s,size_t n)
{
    if (n>=14 && s[4]=='.' && s[9]=='.') {
        for (unsigned k=0;k<14;k++) if (k!=4 && k!=9 && !hexd(s[k])) return 0;
        if (n>14 && (wordc(s[14]) || s[14]=='.')) return 0;
        return 14;
    }
    if (n<17) return 0;
    char separator=s[2];
    if (separator!=':' && separator!='-') return 0;
    for (unsigned g=0;g<6;g++) {
        if (!hexd(s[g*3]) || !hexd(s[g*3+1])) return 0;
        if (g<5 && s[g*3+2]!=separator) return 0;
    }
    if (n>17 && (hexd(s[17]) || s[17]==separator || wordc(s[17]))) return 0;
    return 17;
}
/* RFC 4291 section 2.2: eight groups, one "::", or six groups and a dotted
 * IPv4 tail ("::ffff:192.0.2.1"). */
static size_t ipv6_at(const char *s,size_t n,int *keep)
{
    size_t i=0; unsigned groups=0; int pair=0;
    if (n>=2 && s[0]==':' && s[1]==':') { pair=1; i=2; }
    else if (n && s[0]==':') return 0;
    while (i<n) {
        size_t start=i;
        while (i<n && hexd(s[i]) && i-start<5) i++;
        size_t len=i-start;
        if (!len) break;
        if (i<n && s[i]=='.') {
            unsigned octets[4]; size_t m=(pair || groups) ? ipv4_at(s+start,n-start,octets) : 0;
            if (!m) { i=start; break; }
            groups+=2; i=start+m; break;
        }
        if (len>4) return 0;
        groups++;
        if (i<n && s[i]==':') {
            if (i+1<n && s[i+1]==':') { if (pair) return 0; pair=1; i+=2; continue; }
            if (i+1<n && hexd(s[i+1])) { i++; continue; }
        }
        break;
    }
    if (groups>8 || (!pair && groups!=8) || (pair && groups>7)) return 0;
    if (i<n && (wordc(s[i]) || s[i]=='.')) return 0;
    *keep=i==2 || (i==3 && s[0]==':' && s[1]==':' && s[2]=='1');
    return i;
}
static int printable(const char *s,size_t n)
{
    for (size_t i=0;i<n;i++) if ((unsigned char)s[i]<32 || s[i]==127) return 0;
    return 1;
}
/* A known name inside a token: anywhere for names of four bytes or more,
 * as a whole word for shorter ones (an account "Ed" must not hide every
 * symbol containing "ed"; an account "7" hides the token "7"). */
static int has_identity(const struct hr_identity *id,const char *s,size_t n)
{
    for (unsigned i=0;id && i<id->count;i++) {
        size_t k=id->words[i].length;
        for (size_t at=0;at+k<=n;at++) {
            if (!ieq(s+at,id->words[i].text,k)) continue;
            if (k>=4 || ((!at || !alnum(s[at-1])) && (at+k==n || !alnum(s[at+k])))) return 1;
        }
    }
    return 0;
}
static int protected_hardware(const struct hr_identity *id,const char *s,size_t n)
{
    for (unsigned i=0;id && i<id->hardware_count;i++) if (id->hardware[i].length==n && !memcmp(id->hardware[i].text,s,n)) return 1;
    return 0;
}
/* "-", "none", "(null)": a value that names nothing. Kept in the classes
 * that name no person (module, symbol, path, version, hardware, word, unit,
 * bus id); never in personal classes (round 3, P1-3). */
static int absent(const char *v,size_t n)
{
    static const char *const words[]={"-","none","(null)","?","unknown","n/a",0};
    return !n || in_list(v,n,words);
}
/* CiukiOS's own fixed file names (round 4, lead item): kept wherever a file
 * name is a value. '#' is a decimal digit, '?' a hexadecimal one. */
static const char *const own_names[]={"BOOT.LOG","BOOT#.LOG","BOOT.L##","BOOT#.L##","SELFTEST.LOG","SCANDISK.LOG","SFC.LOG",
    "SETUP.LOG","SSH.LOG","SSH#.LOG","CIUKILOG.ZIP","CIUKIL##.ZIP","CIUKIREP.TXT","CIUKILOG.TMP","CIUKIREP.TMP","CIUK????.TMP",
    "CRASH#.TXT","CRASH##.TXT","WCRASH#.TXT","WCRASH##.TXT","AREAREPORT.TXT","BUILD.TXT","BASE.TXT","MANIFEST.TXT",
    "README.TXT","RECORDS.TXT","DRIVERS.TXT","RAWRECORDS.TXT","BOOTSTAT.BIN",0};
int hr_own_file_name(const char *s,size_t n)
{
    if (!s) return 0;
    for (unsigned i=0;own_names[i];i++) {
        size_t k=strlen(own_names[i]);
        if (k!=n) continue;
        size_t j=0;
        for (;j<n;j++) {
            char p=own_names[i][j], c=s[j];
            if (p=='#' ? !digit(c) : p=='?' ? !hexd(c) : lower((unsigned char)p)!=lower((unsigned char)c)) break;
        }
        if (j==n) return 1;
    }
    return 0;
}

/* ---- paths (round 4: under the roots after "." and "..", else <path>) ---- */
/* Installed programs and system files (native-layout-contract.md machine
 * folders: PROGRAM_FILES /Programs and /Program Files, SYSTEM, the
 * C:\WINDOWS compatibility layer, /Games) and the device namespace. */
static const char *const program_roots[]={"/program files/","/programs/","/windows/","/system/","/ciukios/system/",
    "/ciukios/programs/","/games/","/dev/",0};
/* Per-user folders inside a program root (Windows 98 Resource Kit ch. 7,
 * User Profiles, wrkc07_3.htm: Desktop, Recent, Start Menu, ... live in
 * C:\WINDOWS when profiles are not personalized; ch. 5: TEMP) and the
 * profile roots: never a program's. */
static const char *const user_folders[]={"/windows/profiles/","/windows/application data/","/windows/cookies/", /* l10n-ignore: folder names matched in log text */
    "/windows/desktop/","/windows/favorites/","/windows/history/","/windows/my documents/","/windows/nethood/", /* l10n-ignore: folder names matched in log text */
    "/windows/recent/","/windows/start menu/","/windows/temporary internet files/","/windows/temp/","/windows/sendto/", /* l10n-ignore: folder names matched in log text */
    "/windows/local settings/",0}; /* l10n-ignore: folder names matched in log text */
/* Folders the program walks (collect.c, rescue.c) never enter: the profile
 * roots and the per-user folders above, so a file a user put inside a
 * program or system root (C:\WINDOWS\Desktop) gains no provenance. */
int hr_program_folder_skip(const char *name)
{
    static const char *const skip[]={"profiles","users","documents and settings","application data","cookies","desktop", /* l10n-ignore: folder names on disk */
        "favorites","history","my documents","nethood","recent","start menu","temporary internet files","temp","sendto", /* l10n-ignore: folder names on disk */
        "local settings",0}; /* l10n-ignore: folder names on disk */
    return name && in_list(name,strlen(name),skip);
}
static int starts_ci(const char *s,size_t n,const char *prefix)
{
    size_t k=strlen(prefix);
    return n>=k && ieq(s,prefix,k);
}
static void put_extension(struct out *o,const char *s,size_t n)
{
    size_t dot=n; while (dot && s[dot-1]!='.' && !sep(s[dot-1])) dot--;
    if (dot<2 || s[dot-1]!='.' || n-dot<1 || n-dot>4) return;
    for (size_t k=dot;k<n;k++) if (!alnum(s[k])) return;
    put(o,s+dot-1,n-dot+1);
}
/* Resolves "." and ".." of a path (any separators, an optional drive):
 * writes the canonical form "/a/b/c" ('/' separators) to norm
 * and returns 1 when the input had "." or ".." components. 0-length norm
 * means "not a path" (relative, UNC, too long). */
static int canonical(const char *v,size_t n,char *norm,size_t cap,size_t *out_n)
{
    size_t i=0, k=0; int dots=0;
    *out_n=0;
    if (n>=2 && alpha(v[0]) && v[1]==':') i=2;
    if (i>=n || !sep(v[i])) return 0;
    if (i+1<n && sep(v[i+1])) return 0;               /* UNC or a device namespace: not under a root */
    size_t marks[64]; unsigned depth=0;
    while (i<n) {
        while (i<n && sep(v[i])) i++;
        size_t start=i; while (i<n && !sep(v[i])) i++;
        size_t len=i-start;
        if (!len) break;
        if (len==1 && v[start]=='.') { dots=1; continue; }
        if (len==2 && v[start]=='.' && v[start+1]=='.') { dots=1; if (depth) k=marks[--depth]; continue; }
        if (depth==64 || k+len+2>=cap) { *out_n=0; return 0; }
        marks[depth++]=k;
        norm[k++]='/';
        for (size_t j=0;j<len;j++) norm[k++]=v[start+j];   /* the value's own spelling; roots compare case-insensitively */
    }
    norm[k++]='/';
    norm[k]=0; *out_n=k;
    return dots;
}
static int under_roots(const char *norm,size_t n)
{
    for (unsigned i=0;user_folders[i];i++) if (starts_ci(norm,n,user_folders[i])) return 0;
    for (unsigned i=0;program_roots[i];i++) { size_t k=strlen(program_roots[i]); if (n>k && starts_ci(norm,n,program_roots[i])) return 1; }
    return 0;
}
/* The kernel's own task names (task_create_kernel, task_create_user and
 * lwIP sys_thread_new literals; lwIP's default TCPIP_THREAD_NAME): a task=
 * value naming one of them is the kernel's, not a program the user ran.
 * "usb-" names a USB host worker per controller ("usb-00:1d.0"), "ata" a
 * channel ("ata0"); tests/host/test_testerlogs.py checks the literals. */
static const char *const kernel_tasks[]={"3d-probe","acpi-power","apm","ata-survivor","audio-refill","bios-input","blackbox","com-pnp",
    "console","cpustat","d48-log","devices-heartbeat","device-work","dialup","display-marker","display-recovery","display-scanout",
    "display-watchdog","display-window","dos-image","dosvm","entropy","f3-heartbeat","f3-starve-heartbeat",
    "firmware-queue","floppy","gameport","hungtask","i915-probe","idle","ndis-control","ndis-ctldev","input-survivor","internet-time","jitter",
    "joystick-settings","kmod","layout-request","lpt-pnp","net-control","net-input","net-sockets","nouveau-ddx","optical-media","pager",
    "pagerman","pid1-reaper","pointer","power-flush","power-policy","power-quiesce","probes","quiet-watchdog",
    "reclaim","selftest-watchdog","share-notify","startup-log","storage-io","storage-writer",
    "tcpip_thread","thinkpad-volume","update-seed","usb-hid","vm-cdaudio","vm-cdread","vm-clock",
    /* Display driver tasks (exact-line exemption in tests/host/test_display_driver_names.py). */
    "savage-3d-probe","unichrome-3d-probe","i810-handback",
    0};
/* Kernel task spellings, including truncated names and the controller
 * address in a USB worker name. This table provides grammar exceptions,
 * never installation provenance for program names (round 5). */
static int prefix_of(const char *s,size_t n,const char *name)
{
    size_t k=strlen(name);
    if (n==k) return ieq(s,name,n);
    if (n<k && n>=6) return ieq(s,name,n);
    size_t e=extension_of(name,k);   /* "hl" for "hl.exe" */
    return e<k && n==e-1 && ieq(s,name,n);
}
static int kernel_task_name(const char *s,size_t n)
{
    if (!n || n>=96) return 0;
    for (unsigned i=0;kernel_tasks[i];i++) if (prefix_of(s,n,kernel_tasks[i])) return 1;
    if (n==11 && ieq(s,"usb-",4) && hexd(s[4]) && hexd(s[5]) && s[6]==':' &&
        hexd(s[7]) && hexd(s[8]) && s[9]=='.' && s[10]>='0' && s[10]<='7') return 1;
    if (n>=4 && n<=5 && ieq(s,"ata",3) && digit(s[3]) && (n==4 || digit(s[4]))) return 1;
    return 0;
}

/* ---- value classes ---- */
static void fields(struct st *x,const struct ls_tag *t,const char *s,size_t n,int depth);
static int path_shaped(const char *v,size_t n)
{
    return n && (sep(v[0]) || (n>2 && alpha(v[0]) && v[1]==':' && sep(v[2])));
}
/* A path value: kept when, after "." and "..", it lies under a program or
 * system root with no known name in it; else <path>. A bare name: one of
 * CiukiOS's own file names, else <name> and its extension. Returns 1 when
 * kept (provenance for a module path). */
static int path_kept(const struct hr_identity *id,const char *v,size_t n,char *norm,size_t cap,size_t *k,int *dots)
{
    *dots=canonical(v,n,norm,cap,k);
    return *k && printable(v,n) && under_roots(norm,*k) && !has_identity(id,v,n);
}
static int program_name_ok(struct st *x,const char *v,size_t n);
static size_t module_basename(const char *v,size_t n);
static int path_value(struct st *x,const char *v,size_t n)
{
    if (absent(v,n) || hr_own_file_name(v,n)) { put(&x->o,v,n); return 1; }
    /* A shortcut's basename is diagnostic even in a personal folder.
     * Its directory follows the ordinary path policy. */
    size_t base=module_basename(v,n);
    size_t ext=extension_of(v+base,n-base);
    if (ext<n-base && n-base-ext==3 && ieq(v+base+ext,"lnk",3) && program_name_ok(x,v+base,n-base)) {
        char norm[512]; size_t k=0; int dots=0;
        if (!path_shaped(v,n) || !path_kept(x->id,v,n,norm,sizeof(norm),&k,&dots)) {
            if (base) replaced(x,"<path>/",HR_SCRUB_PATH);
            put(&x->o,v+base,n-base); return 1;
        }
    }
    if (!path_shaped(v,n)) {
        size_t s=0; for (size_t i=0;i<n;i++) if (sep(v[i])) s=1;
        if (s) { replaced(x,"<path>",HR_SCRUB_PATH); return 0; }
        replaced(x,"<name>",HR_SCRUB_PATH); put_extension(&x->o,v,n); return 0;
    }
    char norm[512]; size_t k=0; int dots=0;
    if (!path_kept(x->id,v,n,norm,sizeof(norm),&k,&dots)) { replaced(x,"<path>",HR_SCRUB_PATH); return 0; }
    if (!dots) { put(&x->o,v,n); return 1; }
    /* The canonical form, in the value's own spelling: drive and separator. */
    char style=v[0]=='/' || (n>2 && v[2]=='/') ? '/' : '\\';
    if (n>=2 && v[1]==':') put(&x->o,v,2);
    for (size_t i=0;i+1<k;i++) putc_(&x->o,norm[i]=='/' ? style : norm[i]);
    return 1;
}
/* Names are diagnostic, regardless of installation provenance (round 5).
 * This is a schema value class, never a shortcut for console/free text.
 * An account identity or address still makes a name personal. Dotted names
 * need an executable/module/shortcut extension (or a truncated extension
 * emitted by task records), so a host is not mistaken for a program. */
static int program_name_ok(struct st *x,const char *v,size_t n)
{
    if (!n || n>255 || !printable(v,n) || has_identity(x->id,v,n)) return 0;
    if (kernel_task_name(v,n)) return 1; /* task spellings such as usb-00:1d.0 */
    for (size_t i=0;i<n;i++) if (!(wordc(v[i]) || strchr(" ._-$~!()+[]&'%,;=",v[i]))) return 0;
    unsigned o[4]; int keep=0;
    for (size_t i=0;i<n;i++) {
        if (ipv4_at(v+i,n-i,o) || mac_at(v+i,n-i) || ipv6_at(v+i,n-i,&keep)) return 0;
    }
    size_t e=extension_of(v,n);
    if (e<n && !program_extension(v,n) && !(n-e==3 && ieq(v+e,"lnk",3))) {
        /* e.g. quake3.e, truncated by a bounded task-name field. */
        if (n-e!=1) return 0;
        int truncated=0;
        for (unsigned i=0;program_extensions[i];i++)
            if (n-e<strlen(program_extensions[i]) && ieq(v+e,program_extensions[i],n-e)) truncated=1;
        for (unsigned i=0;module_extensions[i];i++)
            if (n-e<strlen(module_extensions[i]) && ieq(v+e,module_extensions[i],n-e)) truncated=1;
        if (!truncated) return 0;
    }
    return 1;
}
/* Separate a numeric offset/instance suffix from a diagnostic name. */
static size_t program_name_end(const char *v,size_t n)
{
    for (size_t i=n;i>0;i--) if (strchr("+#:",v[i-1])) {
        size_t k=i;
        if (k+1<n && v[k]=='0' && (v[k+1]=='x' || v[k+1]=='X')) k+=2;
        size_t start=k; while (k<n && hexd(v[k])) k++;
        if (k==n && k>start) return i-1;
    }
    return n;
}
/* Last path component, excluding a UNC computer or share. An incomplete
 * UNC path names no program. The long UNC prefix follows the same rule. */
static size_t module_basename(const char *v,size_t n)
{
    size_t base=0;
    for (size_t i=0;i<n;i++) if (sep(v[i])) base=i+1;
    if (n>=2 && sep(v[0]) && sep(v[1])) {
        size_t start=2;
        if (n>=8 && (v[2]=='?' || v[2]=='.') && sep(v[3]) && ieq(v+4,"UNC",3) && sep(v[7])) start=8;
        else if (n>2 && (v[2]=='?' || v[2]=='.')) return base; /* device or drive namespace */
        for (unsigned component=0;component<2;component++) {
            size_t at=start; while (start<n && !sep(v[start])) start++;
            if (start==at || start==n) return n;
            start++;
        }
    }
    /* A profile's account component is not a native executable basename. */
    if (base) {
        static const char *const roots[]={"/users/","/ciukios/users/","/documents and settings/","/windows/profiles/",0}; /* l10n-ignore: folder names matched in log text */
        char norm[512]; size_t k=0;
        (void)canonical(v,n,norm,sizeof(norm),&k);
        for (unsigned i=0;k && roots[i];i++) {
            size_t r=strlen(roots[i]);
            if (k>r && starts_ci(norm,k,roots[i]) && !memchr(norm+r,'/',k-r-1)) return n;
        }
    }
    return base;
}
static void module_value(struct st *x,const char *v,size_t n)
{
    if (absent(v,n) || hr_own_file_name(v,n)) { put(&x->o,v,n); return; }
    size_t base=module_basename(v,n);
    if (base==n) { replaced(x,"<path>",HR_SCRUB_PATH); return; }
    if (base) {
        char norm[512]; size_t k=0; int dots=0;
        if (path_shaped(v,n) && path_kept(x->id,v,n,norm,sizeof(norm),&k,&dots)) { (void)path_value(x,v,n); return; }
        /* Preserve only the program basename, never its personal directory,
         * UNC computer/share or account component. */
        replaced(x,"<path>/",HR_SCRUB_PATH);
        v+=base; n-=base;
    }
    size_t m=program_name_end(v,n);
    if (program_name_ok(x,v,m)) { put(&x->o,v,n); return; }
    replaced(x,"<program>",HR_SCRUB_PROGRAM);
    put_extension(&x->o,v,m); put(&x->o,v+m,n-m);
}
/* C/decorated C++ names and ordinals are useful even when no module of the
 * record has an installed-program entry. Addresses and account names are
 * still rejected; provenance never decides whether a symbol stays. */
static void symbol_value(struct st *x,const char *v,size_t n)
{
    if (absent(v,n)) { put(&x->o,v,n); return; }
    int ok=n<=255 && !has_identity(x->id,v,n);
    if (ok && v[0]=='#') { for (size_t i=1;i<n;i++) if (!digit(v[i])) ok=0; ok=ok && n>1; }
    else if (ok) {
        if (!(alpha(v[0]) || strchr("_?@$",v[0]))) ok=0;
        for (size_t i=0;ok && i<n;i++) if (!(alnum(v[i]) || strchr("_@?$",v[i]))) ok=0;
    }
    if (ok && memchr(v,'@',n)) {
        if (v[0]=='?') {
            int end=0;
            for (size_t i=1;i<n;i++) if (v[i-1]=='@' && v[i]=='@') end=1;
            if (!end) ok=0;
        } else {
            size_t start=v[0]=='@' ? 1 : 0, at=start;
            while (at<n && v[at]!='@') at++;
            size_t i=at+1; while (i<n && digit(v[i])) i++;
            if (at==start || i==at+1 || i!=n) ok=0;
        }
    }
    if (ok) put(&x->o,v,n);
    else replaced(x,"<symbol>",HR_SCRUB_PROGRAM);
}
/* An ISO 8601 date or time as CiukiOS prints them: YYYY-MM-DD, with
 * "THH:MM[:SS[.fff]][Z]" or " HH:MM[:SS]", or HH:MM[:SS] alone. */
static int digits_at(const char *v,size_t n,size_t i,size_t k)
{
    if (i+k>n) return 0;
    for (size_t j=0;j<k;j++) if (!digit(v[i+j])) return 0;
    return 1;
}
static int date_ok(const char *v,size_t n)
{
    size_t i=0;
    if (digits_at(v,n,0,4) && n>=10 && v[4]=='-' && digits_at(v,n,5,2) && v[7]=='-' && digits_at(v,n,8,2)) {
        i=10;
        if (i==n) return 1;
        if (v[i]!='T' && v[i]!=' ') return 0;
        i++;
    }
    if (!digits_at(v,n,i,2) || i+5>n || v[i+2]!=':' || !digits_at(v,n,i+3,2)) return 0;
    i+=5;
    if (i<n && v[i]==':') { if (!digits_at(v,n,i+1,2)) return 0; i+=3; if (i<n && v[i]=='.') { i++; while (i<n && digit(v[i])) i++; } }
    if (i<n && v[i]=='Z') i++;
    return i==n;
}
/* A version: digit groups separated by '.', an optional "v" before and a
 * pre-release suffix after ("6.13.10.1290", "2.0b", "1.0-beta.53", "4.0rc2"). */
static int version_ok(const char *v,size_t n)
{
    static const char *const suffixes[]={"alpha","beta","rc","pre","dev","a","b",0};
    size_t i=0;
    if (n && (v[0]=='v' || v[0]=='V')) i=1;
    unsigned groups=0;
    for (;;) {
        size_t s=i; while (i<n && digit(v[i]) && i-s<6) i++;
        if (i==s || (i<n && digit(v[i]))) return 0;
        groups++;
        if (i<n && v[i]=='.' && i+1<n && digit(v[i+1]) && groups<6) { i++; continue; }
        break;
    }
    if (i==n) return 1;
    if (v[i]=='-' || v[i]=='_' || v[i]=='.') i++;
    size_t w=i; while (i<n && lower_c((unsigned char)v[i])) i++;
    if (i==w || !in_list(v+w,i-w,suffixes)) return 0;
    while (i<n && (digit(v[i]) || (v[i]=='.' && i+1<n && digit(v[i+1])))) i++;
    return i==n;
}
/* A size, a duration or a ratio: numbers with a unit of a fixed list,
 * joined by '/', 'x', ':', ',' or '-' ("12ms", "48khz", "640x480", "3/12"). */
static int unit_ok(const char *v,size_t n)
{
    static const char *const units[]={"ms","us","ns","s","sec","min","h","b","kb","kib","mb","mib","gb","gib","k","m","g","hz",
        "khz","mhz","ghz","fps","bps","kbps","mbps","px","dpi","bit","bits","bytes","sectors","pages","c","%","x",0};
    unsigned octets[4];
    if (!n || n>48 || ipv4_at(v,n,octets)==n || mac_at(v,n)==n) return 0;
    size_t i=0;
    for (;;) {
        if (i<n && (v[i]=='-' || v[i]=='+')) i++;
        size_t s=i;
        if (i+2<n && v[i]=='0' && (v[i+1]=='x' || v[i+1]=='X')) { i+=2; while (i<n && hexd(v[i])) i++; }
        else { while (i<n && digit(v[i])) i++; if (i<n && v[i]=='.' && i+1<n && digit(v[i+1])) { i++; while (i<n && digit(v[i])) i++; } }
        if (i==s) return 0;
        size_t u=i; while (i<n && (alpha(v[i]) || v[i]=='%')) i++;
        if (i>u && !in_list(v+u,i-u,units)) {
            /* "640x480": the 'x' joins two numbers */
            if (!(i-u==1 && lower((unsigned char)v[u])=='x')) return 0;
            i=u;
        }
        if (i==n) return 1;
        if (!strchr("/x:,-",v[i])) return 0;
        i++;
    }
}
/* A bus or device id, a register set, a hash: hex groups joined by ':', '.',
 * '-' or '/' ("00:1f.2", "8086:7190", "3f8-3ff", a SHA-256). */
static int busid_ok(const char *v,size_t n)
{
    size_t i=0, run=0, digits=0;
    if (n>2 && v[0]=='0' && (v[1]=='x' || v[1]=='X')) i=2;
    if (i==n) return 0;
    for (;i<n;i++) {
        if (hexd(v[i])) { if (++run>64) return 0; digits++; }
        else if (strchr(":.-/",v[i]) && run && i+1<n) run=0;
        else return 0;
    }
    return digits>0;
}
static void ip_value(struct st *x,const char *v,size_t n)
{
    unsigned o[4]; int keep=0; size_t m;
    if ((m=ipv4_at(v,n,o)) && (m==n || (v[m]==':' && m+1<n))) {
        int port=m<n; for (size_t k=m+1;port && k<n;k++) if (!digit(v[k])) port=0;
        if (m==n || port) {
            int quiet=(!o[0] && !o[1] && !o[2] && !o[3]) || o[0]==127 || netmask(o);
            if (quiet) put(&x->o,v,m);
            else {
                int lan=o[0]==10 || (o[0]==172 && o[1]>=16 && o[1]<32) || (o[0]==192 && o[1]==168) ||
                        (o[0]==169 && o[1]==254) || (o[0]==100 && o[1]>=64 && o[1]<128);
                replaced(x,lan ? "<lan-ip>" : "<ip>",HR_SCRUB_ADDRESS);
            }
            put(&x->o,v+m,n-m);
            return;
        }
    }
    if ((m=ipv6_at(v,n,&keep))==n && m) {
        if (keep) put(&x->o,v,n); else replaced(x,"<ipv6>",HR_SCRUB_ADDRESS);
        return;
    }
    if (n) replaced(x,"<ip>",HR_SCRUB_ADDRESS);
}
/* A hardware string (vendor, product, model, BIOS): printable, at most 64
 * bytes, with no address, URL or path shape. The identity rule of rounds 2
 * and 3 (review-testerlogs-1 finding 5, review-testerlogs-2 P2-6): a known
 * name never replaces a hardware vendor/product/model field of a device
 * record (an account named "IBM" leaves vendor="IBM" as it is); these
 * values come from the devices and the firmware, not from the person. */
static void hardware_value(struct st *x,const char *v,size_t n)
{
    if (absent(v,n) || protected_hardware(x->id,v,n)) { put(&x->o,v,n); return; }
    int ok=n<=64 && printable(v,n) && !memchr(v,'@',n) && !memchr(v,'\\',n) && !path_shaped(v,n);
    for (size_t i=0;ok && i+3<=n;i++) if (v[i]==':' && v[i+1]=='/' && v[i+2]=='/') ok=0;
    for (size_t i=0;ok && i<n;i++) {
        unsigned o[4];
        if (i && wordc(v[i-1])) continue;
        if (ipv4_at(v+i,n-i,o) || mac_at(v+i,n-i)) ok=0;
    }
    if (ok) put(&x->o,v,n); else replaced(x,"<text>",HR_SCRUB_TEXT);
}
/* A word CiukiOS composes (a state, a reason, a result) whose argument the
 * generator could not follow: kept when it is one of the code literals of
 * the CiukiOS sources (ls_lexicon), a number, or one of CiukiOS's own file
 * names, with no known name in it. */
static void word_value(struct st *x,const char *v,size_t n)
{
    int ok=absent(v,n) || hr_own_file_name(v,n);
    if (!ok) {
        int digits=n<=20; for (size_t i=0;digits && i<n;i++) if (!digit(v[i])) digits=0;
        ok=digits || (n<=32 && printable(v,n) && ls_lexicon_has(v,n));
    }
    if (ok && n && has_identity(x->id,v,n) && !absent(v,n)) ok=0;
    if (ok) put(&x->o,v,n); else replaced(x,"<text>",HR_SCRUB_TEXT);
}
static void enum_value(struct st *x,unsigned k,const char *v,size_t n)
{
    if (k<LS_ENUMS && ls_in64(ls_enum_values+ls_enums[k].first,ls_enums[k].count,ls_hash64(v,n))) put(&x->o,v,n);
    else replaced(x,"<text>",HR_SCRUB_TEXT);
}
/* One value of class cls (leading and trailing padding kept as is). */
static void value_out(struct st *x,const struct ls_tag *t,unsigned cls,const char *v,size_t n,int depth)
{
    size_t a=0, b=n;
    while (a<b && v[a]==' ') a++;
    while (b>a && v[b-1]==' ') b--;
    put(&x->o,v,a);
    const char *s=v+a; size_t k=b-a;
    if (k) switch (cls) {
    case LS_DEC: case LS_HEX: case LS_FLOAT: put(&x->o,s,k); break;
    case LS_DATE: if (date_ok(s,k)) put(&x->o,s,k); else replaced(x,"<value>",HR_SCRUB_TEXT); break;
    case LS_CHAR: if (k==1 && alnum(s[0])) put(&x->o,s,k); else replaced(x,"<char>",HR_SCRUB_TEXT); break;
    case LS_TEXT: replaced(x,"<text>",HR_SCRUB_TEXT); break;
    case LS_USER: replaced(x,"<user>",HR_SCRUB_IDENTITY); break;
    case LS_HOST: replaced(x,"<host>",HR_SCRUB_HOST); break;
    case LS_URL: replaced(x,"<url>",HR_SCRUB_URL); break;
    case LS_NETWORK: replaced(x,"<network>",HR_SCRUB_IDENTITY); break;
    case LS_MAC: replaced(x,"<mac>",HR_SCRUB_MAC); break;
    case LS_IP: ip_value(x,s,k); break;
    case LS_INPUT: replaced(x,"<input>",HR_SCRUB_INPUT); break;
    case LS_HARDWARE: hardware_value(x,s,k); break;
    case LS_PATH: (void)path_value(x,s,k); break;
    case LS_MODULE: module_value(x,s,k); break;
    case LS_SYMBOL: symbol_value(x,s,k); break;
    case LS_VERSION: {
        unsigned o[4];
        if (ipv4_at(s,k,o)) ip_value(x,s,k);                 /* a dotted quad is an address first */
        else if (absent(s,k) || version_ok(s,k)) put(&x->o,s,k);
        else replaced(x,"<text>",HR_SCRUB_TEXT);
        break;
    }
    case LS_UNIT: if (absent(s,k) || unit_ok(s,k)) put(&x->o,s,k); else replaced(x,"<value>",HR_SCRUB_TEXT); break;
    case LS_BUSID: {
        unsigned o[4];
        if (mac_at(s,k)==k) replaced(x,"<mac>",HR_SCRUB_MAC);
        else if (ipv4_at(s,k,o)) ip_value(x,s,k);           /* "10.1.2.3:8080" too */
        else if (absent(s,k) || busid_ok(s,k)) put(&x->o,s,k);
        else replaced(x,"<value>",HR_SCRUB_TEXT);
        break;
    }
    case LS_FIELD:
        /* A sub-buffer: one token is a word ("cpu.fpu", a code literal of the
         * sources), more is filtered as fields of the same record. */
        if (!memchr(s,' ',k) && !memchr(s,'=',k)) word_value(x,s,k);
        else if (depth<3) fields(x,t,s,k,depth+1);
        else replaced(x,"<text>",HR_SCRUB_TEXT);
        break;
    case LS_WORD: word_value(x,s,k); break;
    default:
        if (cls>=LS_ENUM) enum_value(x,cls-LS_ENUM,s,k);
        else replaced(x,"<text>",HR_SCRUB_TEXT);
        break;
    }
    put(&x->o,v+b,n-b);
}
/* Writes a matched pattern: its fixed text as it is, each value by class. */
static void emit(struct st *x,const struct ls_tag *t,const struct match *m,uint32_t pattern,int depth)
{
    const struct ls_pattern *p=&ls_patterns[pattern];
    size_t i=0; unsigned slot=0;
    for (uint32_t k=p->first;k<p->first+p->count;k++) {
        uint32_t meta=ls_part_meta[k]; unsigned cls=meta>>12;
        if (cls==LS_LITERAL) { size_t len=meta&0xfffu; put(&x->o,m->s+i,len); i+=len; continue; }
        size_t at=m->at[slot], len=m->len[slot];
        value_out(x,t,cls,m->s+at,len,depth);
        i=at+len; slot++;
    }
}
static const char *placeholder(unsigned cls)
{
    switch (cls) {
    case LS_USER: return "<user>";
    case LS_HOST: return "<host>";
    case LS_URL: return "<url>";
    case LS_NETWORK: return "<network>";
    case LS_MAC: return "<mac>";
    case LS_IP: return "<ip>";
    case LS_INPUT: return "<input>";
    case LS_PATH: return "<path>";
    case LS_MODULE: return "<program>";
    case LS_SYMBOL: return "<symbol>";
    case LS_TEXT: case LS_FIELD: case LS_WORD: case LS_HARDWARE: case LS_VERSION: return "<text>";
    default: return cls>=LS_ENUM ? "<text>" : "<value>";
    }
}

/* ---- records ---- */
/* "key=" at s: a code-literal key name (letters, digits, '_', '.', '-'). */
static size_t key_len(const char *s,size_t n)
{
    if (!n || !(alpha(s[0]) || s[0]=='_')) return 0;
    size_t i=1;
    while (i<n && i<48 && (alnum(s[i]) || s[i]=='_' || s[i]=='-' || s[i]=='.')) i++;
    return i<n && s[i]=='=' && s[i-1]!='.' && s[i-1]!='-' ? i : 0;
}
/* A value token: to the next space, a quoted value to its closing quote. */
static size_t token_extent(const char *v,size_t n)
{
    size_t i=0;
    if (n && (v[0]=='"' || v[0]=='\'')) { i=1; while (i<n && v[i]!=v[0]) i++; if (i<n) i++; }
    while (i<n && v[i]!=' ') i++;
    return i;
}
/* A value that may hold spaces: up to the next " key=" or the end. */
static size_t wide_extent(const char *v,size_t n)
{
    size_t t=token_extent(v,n);
    for (size_t i=t;i<n;i++) {
        if (v[i]!=' ') continue;
        size_t j=i; while (j<n && v[j]==' ') j++;
        if (j==n || key_len(v+j,n-j)) return i;
        /* Ordinary prose follows: this entire run has been examined. The
         * next iteration starts at its following non-space byte. */
        i=j-1;
    }
    return n;
}
static int wide_class(unsigned cls)
{
    return cls==LS_PATH || cls==LS_MODULE || cls==LS_HARDWARE || cls==LS_TEXT || cls==LS_USER || cls==LS_FIELD;
}
/* The last class of a pattern (its value's end), 0 when it ends in text. */
static unsigned last_class(uint32_t pattern)
{
    const struct ls_pattern *p=&ls_patterns[pattern];
    return p->count ? ls_part_meta[p->first+p->count-1]>>12 : 0;
}
/* "key=value": a declared key keeps its value as its pattern allows. */
static size_t key_field(struct st *x,const struct ls_tag *t,const char *s,size_t n,size_t kl,int depth)
{
    const char *v=s+kl+1; size_t vn=n-kl-1;
    size_t tok=token_extent(v,vn), wide=wide_extent(v,vn);
    uint32_t first=0, count=0;
    int known=ls_key_rows(t,s,kl,&first,&count);
    if (!known) {
        /* "bar0=": a key whose digits a conversion printed ("bar%u=" is "bar#"). */
        char k[48]; size_t m=0;
        for (size_t i=0;i<kl && m<sizeof(k);) {
            if (digit(s[i])) { k[m++]='#'; while (i<kl && digit(s[i])) i++; }
            else k[m++]=s[i++];
        }
        if (m<sizeof(k)) known=ls_key_rows(t,k,m,&first,&count);
    }
    if (!known) {
        replaced(x,"<key>=<value>",HR_SCRUB_TEXT);
        return kl+1+tok;
    }
    /* The first pattern that keeps every value wins; else the first that
     * matches, with its values replaced. */
    struct match m; size_t mark=x->o.n; unsigned rep=x->replaced; struct hr_scrub_counts saved=*x->c;
    uint32_t fallback=UINT32_MAX; size_t fallback_ext=0;
    for (uint32_t r=first;r<first+count;r++) {
        size_t ext=wide_class(last_class(ls_keys[r].pattern)) ? wide : tok;
        if (!pattern_match(&m,ls_keys[r].pattern,v,ext)) continue;
        put(&x->o,s,kl+1);
        emit(x,t,&m,ls_keys[r].pattern,depth);
        if (x->replaced==rep || x->o.full) return kl+1+ext;
        if (fallback==UINT32_MAX) { fallback=r; fallback_ext=ext; }
        x->o.n=mark; x->replaced=rep; *x->c=saved;
    }
    if (fallback!=UINT32_MAX && pattern_match(&m,ls_keys[fallback].pattern,v,fallback_ext)) {
        put(&x->o,s,kl+1);
        emit(x,t,&m,ls_keys[fallback].pattern,depth);
        return kl+1+fallback_ext;
    }
    put(&x->o,s,kl+1);
    const struct ls_pattern *p=&ls_patterns[ls_keys[first].pattern];
    unsigned cls=LS_TEXT;
    for (uint32_t k=p->first;k<p->first+p->count;k++) if (ls_part_meta[k]>>12) { cls=ls_part_meta[k]>>12; break; }
    if (tok) replaced(x,placeholder(cls),cls==LS_INPUT ? HR_SCRUB_INPUT : HR_SCRUB_TEXT);
    return kl+1+tok;
}
/* A run of prose: kept only when it is one of the tag's fixed message texts. */
static int prose(struct st *x,const struct ls_tag *t,const char *s,size_t n,int depth)
{
    struct match m; size_t mark=x->o.n; unsigned rep=x->replaced; struct hr_scrub_counts saved=*x->c;
    uint32_t fallback=UINT32_MAX;
    for (uint32_t k=0;k<t->prose_count;k++) {
        uint32_t pattern=ls_lists[t->prose_first+k];
        if (!pattern_match(&m,pattern,s,n)) continue;
        emit(x,t,&m,pattern,depth);
        if (x->replaced==rep || x->o.full) return 1;
        if (fallback==UINT32_MAX) fallback=pattern;
        x->o.n=mark; x->replaced=rep; *x->c=saved;
    }
    if (fallback!=UINT32_MAX && pattern_match(&m,fallback,s,n)) { emit(x,t,&m,fallback,depth); return 1; }
    return 0;
}
static void fields(struct st *x,const struct ls_tag *t,const char *s,size_t n,int depth)
{
    size_t i=0;
    while (i<n && !x->o.full) {
        if (s[i]==' ') { putc_(&x->o,' '); i++; continue; }
        size_t kl=key_len(s+i,n-i);
        if (kl) { i+=key_field(x,t,s+i,n-i,kl,depth); continue; }
        size_t e=i;
        for (;;) {
            while (e<n && s[e]!=' ') e++;
            size_t f=e; while (f<n && s[f]==' ') f++;
            if (f>=n || key_len(s+f,n-f)) break;
            e=f;
        }
        if (!prose(x,t,s+i,e-i,depth)) {
            /* A file name of CiukiOS's own (BOOT.LOG) stays, also in prose. */
            if (hr_own_file_name(s+i,e-i)) put(&x->o,s+i,e-i);
            else replaced(x,"<text>",HR_SCRUB_TEXT);
        }
        i=e;
    }
}
/* One record's text after its tag, filtered by its schema. */
static void record(struct st *x,const struct ls_tag *t,const char *s,size_t n)
{
    fields(x,t,s,n,0);
}
/* "[ata0]": the schema of tag "ata0", else of the numbered tag "ata". */
static const struct ls_tag *tag_lookup(const char *s,size_t m)
{
    const char *name=s+1; size_t k=m-2;
    const struct ls_tag *t=ls_tag_find(name,k);
    if (t && !(t->flags&(LS_F_PREFIX|LS_F_UNTAGGED))) return t;
    size_t d=k; while (d && digit(name[d-1]) && k-d<2) d--;
    if (d<k && d) { t=ls_tag_find(name,d); if (t && (t->flags&LS_F_NUMBERED)) return t; }
    return NULL;
}
/* "sectest ...", "CIUKI_TEST ...": a tool's leading word with a schema. */
static const struct ls_tag *prefix_lookup(const char *s,size_t n,size_t *m)
{
    size_t k=0; while (k<n && k<32 && (alnum(s[k]) || s[k]=='_' || s[k]=='-')) k++;
    if (!k || k>=n || s[k]!=' ') return NULL;
    const struct ls_tag *t=ls_tag_find(s,k);
    if (!t || !(t->flags&LS_F_PREFIX)) return NULL;
    *m=k; return t;
}
static size_t tag_at(const char *s,size_t n)
{
    if (n<3 || s[0]!='[') return 0;
    size_t i=1;
    while (i<n && i<34 && ((s[i]>='a' && s[i]<='z') || digit(s[i]) || s[i]=='-' || s[i]=='_')) i++;
    return i>1 && i<n && s[i]==']' ? i+1 : 0;
}
/* "[user 97] " and "[user 97 report] " (probes.c): a process's debug write. */
static size_t user_wrapper(const char *s,size_t n)
{
    if (n<9 || memcmp(s,"[user ",6) || !digit(s[6])) return 0;
    size_t i=6; while (i<n && i<16 && digit(s[i])) i++;
    if (i+8<=n && !memcmp(s+i," report",7)) i+=7;
    return i+1<n && s[i]==']' && s[i+1]==' ' ? i+2 : 0;
}
/* "Vendor: IBM" in the hardware report: a hardware label (report.c, in
 * English or the Italian catalog apps/hwreport/po/it.po) whose whole value
 * is a hardware identity string of this computer stays, even when a known
 * name equals it. */
static int hardware_line(struct st *x,const char *in,size_t n)
{
    static const char *const labels[]={"Vendor","Brand","Product","BIOS vendor","BIOS version","BIOS date","Adapter","Name", /* l10n-ignore: report.c labels matched in archive text */
        "Driver","Produttore","Marchio","Prodotto","Produttore del BIOS","Versione del BIOS","Data del BIOS","Scheda","Nome",0}; /* l10n-ignore: report.c labels matched in archive text */
    if (!x->id || !x->id->hardware_count) return 0;
    size_t colon=0; while (colon+1<n && colon<48 && !(in[colon]==':' && in[colon+1]==' ')) colon++;
    if (colon+1>=n || colon>=48 || !colon) return 0;
    size_t indent=0; while (indent<colon && in[indent]==' ') indent++;
    if (!in_list(in+indent,colon-indent,labels)) return 0;
    const char *v=in+colon+2; size_t vl=n-colon-2;
    while (vl && v[0]==' ') { v++; vl--; }
    while (vl && v[vl-1]==' ') vl--;
    if (!protected_hardware(x->id,v,vl) || !printable(in,n)) return 0;
    put(&x->o,in,n); return 1;
}
/* Classifications a continuation inherits (hr_scrub_piece). */
enum { CL_NONE, CL_RECORD, CL_PROGRAM, CL_UNKNOWN, CL_CONSOLE };
static void program_output(struct st *x,size_t n)
{
    char note[48]; snprintf(note,sizeof(note),"<program output, %zu bytes>",n);
    replaced(x,note,HR_SCRUB_TEXT);
}
static void unknown_record(struct st *x,const char *s,size_t n)
{
    unsigned fields_n=0;
    for (size_t i=0;i<n;) {
        while (i<n && s[i]==' ') i++;
        if (i<n) fields_n++;
        while (i<n && s[i]!=' ') i++;
    }
    char note[40]; snprintf(note,sizeof(note)," <%u field%s>",fields_n,fields_n==1 ? "" : "s");
    if (fields_n) replaced(x,note,HR_SCRUB_TEXT);
}
/* [console] text: the kernel's own [console] record when every part of it
 * is in the schema, else what a program printed. */
static void console_text(struct st *x,const char *s,size_t n,struct hr_scrub_state *state)
{
    const struct ls_tag *t=ls_tag_find("console",7);
    size_t mark=x->o.n; unsigned r=x->replaced; struct hr_scrub_counts saved=*x->c;
    if (t) {
        record(x,t,s,n);
        if (x->replaced==r && !x->o.full) { if (state) { state->kind=CL_CONSOLE; state->tag=(unsigned)(t-ls_tags); } return; }
        x->o.n=mark; x->replaced=r; *x->c=saved;
    }
    program_output(x,n);
    if (state) state->kind=CL_PROGRAM;
}
/* HWMANIFEST.JSON uses the same value classes as the log schemas. Its
 * context/key table is generated and checked against hwmanifest.c. Accept
 * only the formatter's unescaped printable JSON; never restore prose or
 * free-text exceptions from the pre-allow-list filter. RFC 8259 sections
 * 4-7; the formatter emits complete scalar values on each physical line. */
enum { JSON_QUOTE=0x22 };
static const struct ls_json_key *json_key(const char *context,const char *key,size_t n)
{
    uint32_t c=ls_hash32(context,strlen(context)), k=ls_hash32(key,n);
    for (size_t i=0;i<sizeof(ls_json_keys)/sizeof(ls_json_keys[0]);i++)
        if (ls_json_keys[i].context==c && ls_json_keys[i].key==k) return &ls_json_keys[i];
    return NULL;
}
static void json_scalar(struct st *x,const struct ls_json_key *key,const char *v,size_t n,int quoted)
{
    unsigned cls=key ? key->cls : LS_TEXT;
    int ok=key!=NULL;
    if (ok && !quoted && n==4 && !memcmp(v,"null",4)) { put(&x->o,v,n); return; }
    if (ok && key->kind==4) ok=!quoted && shape_ok(LS_DEC,v,n) && digit(v[0]);
    else if (ok && key->kind==3) ok=!quoted && ((n==4 && !memcmp(v,"true",4)) || (n==5 && !memcmp(v,"false",5)));
    else if (ok) {
        ok=key->kind==0 && quoted;
        if (ok && cls==LS_HEX) {
            ok=n>0 && n<=64 && (!key->width || n==key->width);
            for (size_t i=0;ok && i<n;i++) if (!hexd(v[i])) ok=0;
        }
        if (ok && key->width==7 && cls==LS_BUSID)
            ok=n==7 && hexd(v[0]) && hexd(v[1]) && v[2]==':' && hexd(v[3]) && hexd(v[4]) && v[5]=='.' && v[6]>='0' && v[6]<='7';
    }
    if (!ok) { puts_(&x->o,"\"<value>\""); x->c->kind[HR_SCRUB_TEXT]++; x->replaced++; return; }
    if (!quoted) { put(&x->o,v,n); return; }
    putc_(&x->o,JSON_QUOTE);
    value_out(x,NULL,cls,v,n,0);
    putc_(&x->o,JSON_QUOTE);
}
static int json_starts(const char *s,size_t n,const char *prefix)
{ size_t k=strlen(prefix); return n>=k && !memcmp(s,prefix,k); }
static int manifest_line(struct st *x,const char *in,size_t n)
{
    char context[96]="", parents[8][96]; unsigned depth=0;
    size_t first=0; while (first<n && in[first]==' ') first++;
    if (first==n || (in[first]!='{' && in[first]!=JSON_QUOTE && in[first]!=']' && in[first]!='}')) return 0;
    /* Device and failure entries share id, but only device records have a
     * bus key. A driver entry starts with name. All other lines start at
     * a top-level key, or close an array. */
    if (json_starts(in+first,n-first,"{\"id\":")) {
        int bus=0;
        for (size_t i=first;i+6<=n;i++) if (!memcmp(in+i,"\"bus\":",6)) bus=1;
        strcpy(context,bus ? "devices" : "failures");
    } else if (json_starts(in+first,n-first,"{\"name\":")) strcpy(context,"drivers");
    else if (in[first]=='{' && !json_starts(in+first,n-first,"{\"schema\":")) return 0;
    else if (in[first]==JSON_QUOTE) {
        size_t end=first+1; while (end<n && in[end]!=JSON_QUOTE) end++;
        if (end==n || !json_key("",in+first+1,end-first-1)) return 0;
    }
    size_t mark=x->o.n; unsigned rep=x->replaced; struct hr_scrub_counts saved=*x->c;
    const struct ls_json_key *key=NULL;
    char next[96]="";
    for (size_t i=0;i<n;) {
        unsigned char c=(unsigned char)in[i];
        if (c==' ') { putc_(&x->o,in[i++]); continue; }
        if (c=='{' || c=='[') {
            if (depth==8) goto invalid;
            strcpy(parents[depth++],context);
            if (i!=first) {
                if (key && ((c=='{' && key->kind==1) || (c=='[' && key->kind==2))) strcpy(context,next);
                else strcpy(context,"*");
            }
            putc_(&x->o,in[i++]); key=NULL; continue;
        }
        if (c=='}' || c==']') {
            if (depth) strcpy(context,parents[--depth]);
            else context[0]=0;  /* an array opened on the preceding line */
            putc_(&x->o,in[i++]); key=NULL; continue;
        }
        if (c==',') { putc_(&x->o,in[i++]); key=NULL; continue; }
        if (c==JSON_QUOTE) {
            size_t a=++i;
            while (i<n && in[i]!=JSON_QUOTE) {
                if ((unsigned char)in[i]<32 || (unsigned char)in[i]>=127 || in[i]=='\\') goto invalid;
                i++;
            }
            if (i==n) goto invalid;
            size_t len=i-a; i++;
            if (i<n && in[i]==':') {
                key=json_key(context,in+a,len);
                if (key) {
                    putc_(&x->o,JSON_QUOTE); put(&x->o,in+a,len); puts_(&x->o,"\":");
                    int k=snprintf(next,sizeof(next),"%s%s%.*s",context,*context ? "." : "",(int)len,in+a);
                    if (k<0 || (size_t)k>=sizeof(next)) goto invalid;
                } else { puts_(&x->o,"\"<key>\":"); x->c->kind[HR_SCRUB_TEXT]++; x->replaced++; strcpy(next,"*"); }
                i++;
            } else { json_scalar(x,key,in+a,len,1); key=NULL; }
            continue;
        }
        size_t a=i;
        while (i<n && in[i]!=',' && in[i]!=']' && in[i]!='}' && in[i]!=' ') i++;
        if (i==a) goto invalid;
        json_scalar(x,key ? key : json_key(context,"",0),in+a,i-a,0);
        key=NULL;
    }
    return 1;
invalid:
    x->o.n=mark; x->replaced=rep; *x->c=saved;
    return 0;
}

static void scrub(struct st *x,const char *in,size_t n,struct hr_scrub_state *state,int continuation)
{
    if (continuation && state && state->kind!=CL_NONE) {
        const struct ls_tag *t=state->tag<LS_TAGS ? &ls_tags[state->tag] : NULL;
        switch (state->kind) {
        case CL_RECORD: if (t) { record(x,t,in,n); return; } break;
        case CL_CONSOLE: {
            size_t mark=x->o.n; unsigned r=x->replaced; struct hr_scrub_counts saved=*x->c;
            if (t) { record(x,t,in,n); if (x->replaced==r) return; x->o.n=mark; x->replaced=r; *x->c=saved; }
            break;
        }
        case CL_UNKNOWN: unknown_record(x,in,n); return;
        default: break;
        }
        program_output(x,n); return;
    }
    if (state) { state->kind=CL_NONE; state->tag=0; }
    size_t i=0, m;
    while (n-i>11 && !memcmp(in+i,"[blackbox] ",11) && in[i+11]=='[') { put(&x->o,in+i,11); i+=11; }
    size_t wrapper=n-i>=10 && !memcmp(in+i,"[console] ",10) ? 10 : user_wrapper(in+i,n-i);
    const char *s=in+i; size_t left=n-i;
    const struct ls_tag *t;
    if (wrapper) {
        put(&x->o,s,wrapper);
        const char *rest=s+wrapper; size_t rn=left-wrapper;
        if ((m=tag_at(rest,rn)) && (t=tag_lookup(rest,m)) && !(t->flags&LS_F_CONSOLE)) {
            put(&x->o,rest,m); record(x,t,rest+m,rn-m);
            if (state) { state->kind=CL_RECORD; state->tag=(unsigned)(t-ls_tags); }
        }
        else if ((t=prefix_lookup(rest,rn,&m))) {
            put(&x->o,rest,m); record(x,t,rest+m,rn-m);
            if (state) { state->kind=CL_RECORD; state->tag=(unsigned)(t-ls_tags); }
        }
        else if (wrapper==10) console_text(x,rest,rn,state);
        else { program_output(x,rn); if (state) state->kind=CL_PROGRAM; }
        return;
    }
    if ((m=tag_at(s,left))) {
        put(&x->o,s,m);
        if ((t=tag_lookup(s,m))) {
            record(x,t,s+m,left-m);
            if (state) { state->kind=CL_RECORD; state->tag=(unsigned)(t-ls_tags); }
        } else {
            unknown_record(x,s+m,left-m);
            if (state) state->kind=CL_UNKNOWN;
        }
        return;
    }
    if ((t=prefix_lookup(s,left,&m))) {
        put(&x->o,s,m); record(x,t,s+m,left-m);
        if (state) { state->kind=CL_RECORD; state->tag=(unsigned)(t-ls_tags); }
        return;
    }
    if (manifest_line(x,s,left) || hardware_line(x,s,left)) return;
    t=ls_tag_find("",0);
    if (t) {
        record(x,t,s,left);
        if (state) { state->kind=CL_RECORD; state->tag=(unsigned)(t-ls_tags); }
    } else if (left) replaced(x,"<text>",HR_SCRUB_TEXT);
}
int hr_scrub_piece(const struct hr_identity *id,struct hr_scrub_state *state,int continuation,const char *in,size_t n,
                   char *outp,size_t cap,size_t *written,struct hr_scrub_counts *c)
{
    struct hr_scrub_counts ignored; if (!c) { memset(&ignored,0,sizeof(ignored)); c=&ignored; }
    if (!written || (!outp && cap) || (n && !in)) return -EINVAL;
    struct st x; memset(&x,0,sizeof(x));
    x.id=id; x.o.p=outp; x.o.cap=cap; x.o.control=&c->kind[HR_SCRUB_CONTROL]; x.c=c;
    scrub(&x,in,n,state,continuation);
    if (x.o.full) { *written=0; return -ENOSPC; }
    c->lines++; *written=x.o.n; return 0;
}
int hr_scrub_line(const struct hr_identity *id,const char *in,size_t n,char *outp,size_t cap,size_t *written,struct hr_scrub_counts *c)
{
    return hr_scrub_piece(id,NULL,0,in,n,outp,cap,written,c);
}

int hr_scrub_text(const struct hr_identity *id,const char *in,size_t n,char *out,size_t cap,size_t *written,struct hr_scrub_counts *c)
{
    if (!written || !out || cap<128 || (n && !in)) return -EINVAL;
    static const char marker[]="[... collection limit reached: the rest of this file is not included ...]\n"; /* l10n-ignore: archive text */
    size_t used=0, reserve=sizeof(marker);
    for (size_t at=0;at<n;) {
        size_t end=at; while (end<n && in[end]!='\n') end++;
        size_t stop=end; if (stop>at && in[stop-1]=='\r') stop--;
        size_t got=0;
        int e=cap-reserve>used+1 ? hr_scrub_line(id,in+at,stop-at,out+used,cap-reserve-used-1,&got,c) : -ENOSPC;
        if (e==-ENOSPC) {
            memcpy(out+used,marker,sizeof(marker)-1); used+=sizeof(marker)-1;
            *written=used; return -EFBIG;
        }
        if (e) { *written=used; return e; }
        used+=got; out[used++]='\n';
        at=end<n ? end+1 : end;
    }
    *written=used; return 0;
}
