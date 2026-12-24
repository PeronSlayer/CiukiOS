/* Bounded INF selection and private HKR materialization. No setup commands.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "driver_pack.h"
#include "../../src/kernel/include/ciuki/sha256.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "../../sdk/private/system_ansi.h"
#include "../../sdk/private/ndis_names.h"
#include "../../sdk/private/registry_names.h"
#include "../../sdk/private/ndis_capture.h"
#include "../../sdk/private/csidl_folders.h"
#include "l10n.h"
#include "../../src/kernel/ndis/isa_cm.h"   /* fx-ndis round 33 (agent E): LogConfig sections */
#include "../../src/kernel/ndis/vxd.h"      /* fx-ndis round 33 (agent F): LE VxD adapter drivers */
#include "../../src/kernel/ndis/ntimage.h"  /* fx-ndis round 33 (agent F): the host's export table */
/* The Configuration Manager's parser (src/kernel/ndis/isa_cm.c), linked into
 * the Control Panel (apps/desktop/build_desktop.py); a program built without
 * it records LogConfig sections unchecked (the kernel checks them again). */
void ndis_cm_requirements_init(struct ndis_cm_requirements *) __attribute__((weak));
int ndis_cm_config_begin(struct ndis_cm_requirements *) __attribute__((weak));
int ndis_cm_config_line(struct ndis_cm_requirements *,const char *,const char *,const char **) __attribute__((weak));
int ndis_isa_root_identity(struct ndis_isa_identity *,const char *,unsigned) __attribute__((weak));
int ndis_isa_device_key(const struct ndis_isa_identity *,uint32_t[8]) __attribute__((weak));
#define DP_DOCS 8
#define DP_LINE 4096
/* Bound on distinct DelService names one installation may declare. */
#define DP_DELETED_SERVICES 16u
struct row { char *section,*text; };
struct document {
    /* fx-ndis round 15: as many entries as the INF has (heap). */
    char name[64]; char *text; struct row *rows; unsigned count,row_cap;
    int wide; int *oom,*encoding,*oversized;
    uint32_t language; const char *strings; unsigned strings_rank;
    /* fx-ndis round 17 (lead decision 1): the folder DIRID 1 names, the
     * manifest's media field (empty: none recorded). */
    const char *media;
    /* fx-ndis round 17 (lead decision 4): set to the first DIRID that has
     * no CiukiOS folder (the parser's dirid_refused; -1 when none). */
    long *refused;
    /* fx-ndis round 15: the line buffers' size for this document, its
     * longest logical line plus one and at least DP_LINE (SetupAPI has no
     * line limit; Microsoft bounds a field and a substituted string). */
    size_t line;
};
struct parser {
    struct document docs[DP_DOCS]; unsigned count;
    struct dp_plan *plan; dp_fetch fetch; void *ctx; char *reason;
    char stack[16][128]; unsigned depth; int oom,encoding,oversized;
    /* Declared DelService names; checked against the package's own service. */
    char deleted[DP_DELETED_SERVICES][64]; unsigned deleted_count;
    /* fx-ndis round 13: inside the selected DDInstall.CoInstallers section,
     * HKR,,CoInstallers32 lists the device co-installers ("file[,entry]");
     * resolved to package files once every CopyFiles has been read. */
    int coinstallers;
    /* fx-ndis round 27 (lead decision 1): inside the [ClassInstall32]
     * section, the class key HKR names (System\CurrentControlSet\Control\
     * Class\{ClassGUID}); its effects carry NDP_REG_CLASS_INSTALL. */
    char class_key[96];
    char helper_file[NDP_HELPERS][64],helper_entry[NDP_HELPERS][64]; unsigned helper_count;
    /* fx-ndis round 14 (lead decision 8): NDP_HELPER_REGISTERED while the
     * entry is in CoInstallers32 after the .CoInstallers section,
     * NDP_HELPER_INSTALLED while it is there after DDInstall's own AddReg
     * (which starts from the registered list); installed_set once a
     * DDInstall AddReg line wrote CoInstallers32. */
    uint32_t helper_phase[NDP_HELPERS]; int installed_set;
    /* fx-ndis round 14 (lead decision 6, NDP v8): private values and
     * declared effects, counted dynamically; value is the scratch record of
     * one value being parsed and combined a second one (NDP_VALUE_MAX each). */
    struct ndp_build build;
    uint8_t *value,*combined;
    /* fx-ndis round 16: win4, a Windows 4 signature ($Chicago$ or $Windows
     * 95$); win9x, the selected install is Windows 98's. Round 17 (lead
     * decision 3): force_nt, the NT selection only (the Windows 98 install
     * of a Windows 4 INF failed or its files are not on the media);
     * nt_alternative, the INF also has an NT install for the device. */
    int win4,win9x,force_nt,nt_alternative;
    /* Round 17: the first DIRID without a CiukiOS folder, -1 when none. */
    long dirid_refused;
    /* fx-ndis round 26 (lead decision 3): a child device's ID lists
     * (multi-sz, as the bus driver's IRP_MN_QUERY_ID returned them): the
     * models are ranked by Microsoft's identifier score against them and
     * the package is NDP_KIND_CHILD. bus: a bus driver's INF. */
    const char *child_hardware,*child_compatible;
    /* fx-ndis round 33 (agent E): Add New Hardware's chosen manufacturer
     * (its undecorated models section): only that table's rows match. */
    const char *models_only;
    int bus;
    /* fx-ndis round 30 (Intel ANS stage (b)): a network component
     * installed by its component ID without a device, as
     * INetCfgClassSetup::Install selects the INF model of that ID: a NetTrans
     * INF becomes NDP_KIND_PROTOCOL, a Net INF with NCF_VIRTUAL
     * NDP_KIND_VIRTUAL (package.h). characteristics: the install section's
     * Characteristics (NCF_*). */
    const char *component;
    uint32_t characteristics;
    /* Round 32: 1 NetTrans, 2 NetClient, 3 NetService (a component that is
     * not an adapter: NDP_KIND_PROTOCOL with its own class recorded); 0 Net. */
    int nettrans;
    int notify_companion;   /* round 31: the notify DLL came from the INF's folder */
};
/* Automatic cleanup also covers early parser refusals and allocation failure.
 * The supported Clang target implements cleanup for ordinary C scope exits. */
/* fx-ndis round 14: as many fields as one line can hold ("x,"), for
 * binary AddReg data longer than the 256 bytes of the old record. Round
 * 15: sized from the document's longest line. */
#define DP_FIELDS(line) ((line)/2u+1u)
#define DP_EXPANDED NDP_VALUE_MAX
/* Two line buffers of d->line bytes and room for a line's fields (heap). */
struct inf_scratch { char *a,*b; char **v; unsigned fields; };
/* One AddReg line: its text, fields and their expansion (heap); the
 * expansion holds a line twice over and at least one 64 KiB value. */
struct addreg_scratch { char *line; char **v; unsigned fields; char *expanded; size_t expanded_cap; };
static void addreg_scratch_free(struct addreg_scratch **s) { free(*s); }
static void scratch_free(struct inf_scratch **s) { free(*s); }
static struct inf_scratch *scratch_new(const struct document *d)
{
    size_t fields=DP_FIELDS(d->line);
    struct inf_scratch *s=malloc(sizeof(*s)+fields*sizeof(char *)+2*d->line);
    if(!s) { *d->oom=1;return NULL; }
    s->v=(char **)(s+1);s->fields=(unsigned)fields;s->a=(char *)(s->v+fields);s->b=s->a+d->line;
    return s;
}
static struct addreg_scratch *addreg_scratch_new(const struct document *d)
{
    size_t fields=DP_FIELDS(d->line),expanded=2*d->line>DP_EXPANDED?2*d->line:DP_EXPANDED;
    struct addreg_scratch *s=malloc(sizeof(*s)+fields*sizeof(char *)+d->line+expanded);
    if(!s) { *d->oom=1;return NULL; }
    s->v=(char **)(s+1);s->fields=(unsigned)fields;s->line=(char *)(s->v+fields);
    s->expanded=s->line+d->line;s->expanded_cap=expanded;
    return s;
}
#define INF_SCRATCH() \
    struct inf_scratch *scratch __attribute__((cleanup(scratch_free))) = scratch_new(d)
static int lower(int c) { return c>='A' && c<='Z' ? c+32 : c; }
static int equal(const char *a,const char *b)
{ while(*a && lower(*a)==lower(*b)) { a++; b++; } return *a==*b; }
static int prefix(const char *a,const char *b)
{ while(*b) if(lower(*a++)!=lower(*b++)) return 0; return 1; }
static int fail(struct parser *p,const char *why)
{ snprintf(p->reason,160,"%s",why); return -EINVAL; }
static char *trim(char *s)
{ while(*s==' '||*s=='\t'||*s=='\r') s++; size_t n=strlen(s); while(n && (s[n-1]==' '||s[n-1]=='\t'||s[n-1]=='\r')) s[--n]=0; return s; }
static int copy(char *out,size_t cap,const char *in)
{ size_t n=strlen(in); if(n>=cap) return -1; memcpy(out,in,n+1); return 0; }
static void unquote(char *s)
{
    size_t n=strlen(s);
    if(n>=2 && s[0]=='"' && s[n-1]=='"') { memmove(s,s+1,n-2); s[n-2]=0; }
    char *a=s,*b=s;
    while(*a) { *b++=*a++; if(a[-1]=='"' && *a=='"') a++; } *b=0;
}
/* Semicolon comments and commas respect quotes, as in build_hwids.py. */
static int csv(char *s,char **v,unsigned cap)
{
    unsigned n=0; int quoted=0; char *start=s;
    for(char *at=s;;at++) {
        if(*at=='"') quoted=!quoted;
        if(!*at || (*at==',' && !quoted)) {
            int end=!*at; *at=0;
            if(n==cap) return -1;
            v[n]=trim(start); unquote(v[n]); n++;
            if(end) break;
            start=at+1;
        }
    }
    return quoted ? -1 : (int)n;
}
static int number(const char *s,uint32_t *v)
{
    if(!*s) { *v=0; return 0; }
    if(*s=='-' || *s=='+') return -1;
    char *end; errno=0; unsigned long value=strtoul(s,&end,prefix(s,"0x") ? 16 : 10);
    if(errno || *end || value>UINT32_MAX) return -1;
    *v=(uint32_t)value; return 0;
}
static int hexbyte(const char *s,uint8_t *v)
{
    if(!*s || strlen(s)>2) return -1;
    unsigned x=0;
    for(;*s;s++) { int c=lower(*s); if(!((c>='0'&&c<='9')||(c>='a'&&c<='f'))) return -1; x=x*16+(unsigned)(c<='9'?c-'0':c-'a'+10); }
    *v=(uint8_t)x; return 0;
}
/* INF numeric fields use decimal or explicit 0x, never implicit octal.
 * Avoid host-long width, signed overflow and target runtime division helpers. */
static int qword_number(const char *s,uint64_t *out)
{
    int negative=*s=='-';if(negative || *s=='+') s++;
    unsigned base=prefix(s,"0x")?16u:10u;if(base==16) s+=2;
    if(!*s) return -1;
    uint64_t value=0;
    for(;*s;s++) {
        unsigned c=(unsigned)lower((unsigned char)*s),digit;
        if(c>='0' && c<='9') digit=c-'0';
        else if(c>='a' && c<='f') digit=c-'a'+10;
        else return -1;
        if(digit>=base || (base==16 ? value>(UINT64_MAX>>4) :
           value>UINT64_MAX/10 || (value==UINT64_MAX/10 && digit>UINT64_MAX%10))) return -1;
        value=value*base+digit;
    }
    if(negative && value>(UINT64_C(1)<<63)) return -1;
    *out=negative?UINT64_C(0)-value:value;return 0;
}
/* Ndi numeric metadata is textual; preserve its signed ordering until the
 * final conversion to the private manifest's existing DWORD representation. */
static int ndi_number_base(const char *s,int signed_value,int hex,int64_t *value)
{
    int negative=*s=='-';if(negative || *s=='+') s++;
    if(*s<'0' || *s>'9' || (negative && !signed_value)) {
        if(!hex || !((*s>='a' && *s<='f') || (*s>='A' && *s<='F')) || (negative && !signed_value)) return -1;
    }
    uint32_t magnitude;
    if(hex) {
        /* Ndi\params Base "16": the parameter's numbers are hexadecimal
         * text, with or without 0x (Cisco netX500.inf SSID1: Max
         * "ffffffff"), as NDIS reads NdisParameterHexInteger strings. */
        if(prefix(s,"0x")) s+=2;
        char *end;errno=0;unsigned long v=strtoul(s,&end,16);
        if(!*s || errno || *end || v>UINT32_MAX) return -1;
        magnitude=(uint32_t)v;
    } else if(number(s,&magnitude)) return -1;
    if(negative) {
        if(magnitude>0x80000000u) return -1;
        *value=-(int64_t)magnitude;
    } else if(signed_value) {
        if(magnitude>INT32_MAX && !prefix(s,"0x")) return -1;
        *value=magnitude>INT32_MAX?(int64_t)magnitude-0x100000000ll:magnitude;
    } else *value=magnitude;
    return 0;
}
static int ndi_number(const char *s,int signed_value,int64_t *value)
{ return ndi_number_base(s,signed_value,0,value); }
static int has_section(const struct document *d,const char *section)
{ for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,section)) return 1; return 0; }
/* An AddReg, DelReg, BitReg, CopyFiles or DelFiles section that is missing
 * or has no lines has no effect, as in SetupAPI (Wine 10.0
 * dlls/setupapi/install.c: registry_callback finds no first line and
 * succeeds; copy_files_callback and delete_files_callback ignore the queue
 * result). Original packages rely on it: Cisco net21.inf and net5211.inf
 * name an empty [DEFAULTDESTDIRS] in CopyFiles. A section defined only in
 * another loaded INF is refused: this parser does not merge appended INFs.
 * Returns 1 when the reference is skipped, 0 when the section is present. */
static int empty_section(struct parser *p,const struct document *d,const char *section)
{
    if(has_section(d,section)) return 0;
    for(unsigned i=0;i<p->count;i++)
        if(&p->docs[i]!=d && has_section(&p->docs[i],section)) return fail(p,_("The INF section is defined only in another INF file."));
    return 1;
}
/* UTF-16 documents retain valid UTF-8 internally. Only consumed text crosses
 * the manifest's ACP boundary. Poison even an optional lookup on conversion
 * failure: a missing value and an unrepresentable value are different facts. */
static int ansi_text(const struct document *d,const char *text,char *out,size_t cap)
{
    if(!d->wide) return copy(out,cap,text);
    if(ciuki_reg_name_convert(text,1,out,cap)) return 0;
    *d->encoding=1;return -1;
}
/* An INF line has no length limit in SetupAPI (Wine 10.0 parser.c bounds
 * only a field, MAX_FIELD_LEN); Intel e100b325.inf has a 6,937-character
 * [ControlFlags] ExcludeFromSelect line. fx-ndis round 15: a document's line
 * buffers hold its longest line (d->line), so every line is read; a text
 * longer than them (never a row of d) is reported at the end. */
static int oversized(const struct document *d,const char *s)
{
    if(strlen(s)<d->line) return 0;
    *d->oversized=1;return 1;
}
/* The size of the document's line buffers: its longest row (internal
 * bytes, never fewer than the ACP bytes it converts to) plus one. */
static size_t line_size(const struct document *d)
{
    size_t line=DP_LINE;
    for(unsigned i=0;i<d->count;i++) { size_t n=strlen(d->rows[i].text)+1u;if(n>line) line=n; }
    return line;
}
static int row_text(const struct document *d,unsigned row,char *out)
{ return oversized(d,d->rows[row].text) ? -1 : ansi_text(d,d->rows[row].text,out,d->line); }
static int lookup(const struct document *d,const char *section,const char *key,char *out,size_t cap,int unique)
{
    INF_SCRATCH();if(!scratch) return -1;
    const char *name=key;
    if(d->wide) {
        if(!ciuki_reg_name_convert(key,0,scratch->b,d->line)) return -1;
        name=scratch->b;
    }
    int found=0;
    for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,section)) {
        const char *line=d->rows[i].text,*eq=strchr(line,'=');if(!eq) continue;
        const char *end=eq;
        while(*line==' ' || *line=='\t' || *line=='\r') line++;
        while(end>line && (end[-1]==' ' || end[-1]=='\t' || end[-1]=='\r')) end--;
        size_t n=(size_t)(end-line);if(n!=strlen(name)) continue;
        size_t j=0;while(j<n && lower((unsigned char)line[j])==lower((unsigned char)name[j])) j++;
        if(j!=n) continue;
        if(found || oversized(d,eq+1) || ansi_text(d,eq+1,scratch->a,d->line)) return -1;
        if(copy(out,cap,trim(scratch->a))) return -2;   /* round 15: present but longer than out */
        found=1;if(!unique) break;
    }
    return found ? 0 : -1;
}
static int value(const struct document *d,const char *section,const char *key,char *out,size_t cap)
{ return lookup(d,section,key,out,cap,1); }
/* fx-ndis round 33 (agent E): a key=value row of the section exists. */
static int key_present(const struct document *d,const char *section,const char *key)
{
    size_t want=strlen(key);
    for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,section)) {
        const char *line=d->rows[i].text,*eq=strchr(line,'=');if(!eq) continue;
        while(*line==' ' || *line=='\t') line++;
        const char *end=eq;while(end>line && (end[-1]==' ' || end[-1]=='\t')) end--;
        if((size_t)(end-line)!=want) continue;
        size_t j=0;while(j<want && lower((unsigned char)line[j])==lower((unsigned char)key[j])) j++;
        if(j==want) return 1;
    }
    return 0;
}
static int string_value(const struct document *d,const char *section,const char *key,char *out,size_t cap)
{ return lookup(d,section,key,out,cap,0); }
static void select_strings(struct document *d,const char *section)
{
    if(!d->language) return; /* historical v1/v2/v3 policy */
    unsigned rank=equal(section,"Strings")?1u:0u; /* l10n-ignore: INF keywords */
    if(prefix(section,"Strings.") && strlen(section)==12) { /* l10n-ignore: INF keywords */
        uint32_t id=0;
        for(unsigned i=8;i<12;i++) {
            int c=lower((unsigned char)section[i]);
            if(!((c>='0' && c<='9') || (c>='a' && c<='f'))) return;
            id=id*16u+(unsigned)(c<='9'?c-'0':c-'a'+10);
        }
        if(id==d->language) rank=4;
        else if((id&0x3ffu)==(d->language&0x3ffu)) rank=id<0x400u?3u:2u;
    }
    /* The NT reference leaves same-family sublanguage ties unspecified.
     * Preserve the first section, independently of tokens and row contents. */
    if(rank>d->strings_rank) { d->strings_rank=rank;d->strings=section; }
}
/* fx-ndis round 16 (lead decision): DIRID substitution in string fields.
 * Microsoft "Using Dirids": "the string substitution, or %dirid% form, can
 * be used anywhere a string is expected, with the exception of the INF
 * Strings section"; Windows 98 Resource Kit appendix C ([Update INI],
 * [DestinationDirs]): "Setup replaces an LDID with an actual name during
 * installation. An LDID has the form %ldid%", and ANSI long names "are used
 * for strings written to the registry". Order as SetupAPI (Wine 10.0
 * dlls/setupapi/parser.c get_string_subst): a [Strings] key first, then a
 * decimal number (wcstol: leading blanks, sign, all characters consumed)
 * as a directory ID, whose trailing backslash is dropped before a '\'.
 *
 * Round 17 (lead decisions 1 and 4): every Windows 98 LDID (Resource Kit
 * appendix C, "LDID Information") and NT/shell-folder DIRID maps to its
 * CiukiOS equivalent, spelled as the Win32 personality spells it (kernel32
 * GetWindowsDirectory/GetSystemDirectory, SHGetFolderPath's machine
 * folders; docs/design/native-layout-contract.md compatibility spellings):
 *   1 (LDID_SRCPATH, "the directory from which the INF file was
 *     installed"): the media folder the manifest records;
 *   0 (DIRID_NULL), -1 and 65535 (absolute path): empty;
 *   10 LDID_WIN, 25 (NT shared), 36 LDID_MOUSE ("same as LDID_WIN"):
 *     C:\WINDOWS; 11 LDID_SYS, 50 (NT DIRID 50, the Windows 4 system
 *     folder): C:\WINDOWS\SYSTEM; 12: C:\WINDOWS\SYSTEM32\DRIVERS (lead
 *     decision, round 10); 13 LDID_CMD: C:\WINDOWS\COMMAND; 17 INF, 18
 *     HELP, 20 FONTS; 51 (spool): C:\WINDOWS\SPOOL;
 *   24 LDID_APPS, 26 LDID_WINBOOT, 28 LDID_HOST_WINBOOT, 30 LDID_BOOT, 31
 *     LDID_BOOT_HOST (CiukiOS has no compressed volume, so the host is the
 *     boot drive), 54 (NT loader directory): the boot drive root C:\;
 *   16384+CSIDL (Wine MIN_CSIDL_DIRID..MAX_CSIDL_DIRID): the machine
 *     folder SHGetFolderPath gives a process without a profile (the SYSTEM
 *     installer; Windows 98's single-user layout): csidl_folders.h.
 * No CiukiOS equivalent (refused with the DIRID named): 2-5 (Setup's
 * temporary, uninstall and backup folders, which exist only while Windows
 * 98 Setup runs), 14 LDID_CPL, 15 LDID_PRINT, 16 LDID_MAIL, 21
 * LDID_VIEWERS, 22 LDID_VMM32, 23 LDID_COLOR, 27 LDID_MACHINE, 32-35 (the
 * previous Windows/DOS/network installation, defined only during an
 * upgrade), 52 (spool drivers), 53 (user profile: the installer has none),
 * 55 (print processors), 66000-66004 (printer DIRIDs), a CSIDL without a
 * machine folder (virtual folders, CSIDL_PROFILE), and any other number
 * (Windows has no further predefined DIRID; SetupSetDirectoryId's user
 * DIRIDs are never set by an INF). docs/design/ndis-driver-pack-install.md
 * "Round 17". */
static int dirid_number(const char *key,long *out)
{
    while(*key==' ' || *key=='\t') key++;
    int negative=*key=='-';if(*key=='-' || *key=='+') key++;
    if(*key<'0' || *key>'9') return 0;
    long value=0;
    for(;*key>='0' && *key<='9';key++) { if(value>100000000L) return 0;value=value*10+(*key-'0'); }
    if(*key) return 0;
    *out=negative?-value:value;return 1;
}
/* The Win32 path of a DIRID other than 1, or NULL (no CiukiOS folder):
 * package.h ndp_dirid_win32, the table the destination files share
 * (round 18), and -1 (an absolute path) empty. */
static const char *dirid_win32(long dirid)
{
    if(dirid<0) return dirid==-1?"":NULL;
    return dirid>(long)UINT32_MAX-1?NULL:ndp_dirid_win32((uint32_t)dirid);
}
/* 0 and the path, 1 when the DIRID has no CiukiOS folder (recorded for the
 * refusal), -1 when it does not fit. */
static int dirid_path(const struct document *d,long dirid,char *out,size_t cap)
{
    const char *path=dirid==1?(d->media && d->media[0]?d->media:NULL):dirid_win32(dirid);
    if(!path) { if(*d->refused<0) *d->refused=dirid;return 1; }
    return copy(out,cap,path);
}
/* dirids: substitute directory IDs (literal only where a policy checks the
 * literal %12%\ form, ServiceBinary). */
static int expand_with(const struct document *d,const char *in,char *out,size_t cap,int dirids)
{
    INF_SCRATCH();if(!scratch) return -1;

    size_t at=0;
    while(*in) {
        if(*in=='%') {
            if(in[1]=='%') { if(at+1>=cap) return -1; out[at++]='%'; in+=2; continue; }
            const char *end=strchr(in+1,'%'); char *key=scratch->b,*raw=scratch->a;
            /* Incomplete and unknown tokens are literal data, not an
             * instruction to expand the host environment. */
            if(!end) {
                size_t n=strlen(in);if(n>=cap-at) return -1;
                memcpy(out+at,in,n);at+=n;break;
            }
            if((size_t)(end-in-1)>=d->line) return -1;
            memcpy(key,in+1,(size_t)(end-in-1)); key[end-in-1]=0;
            long dirid=0;
            /* A string is at most 4,096 characters with its NUL (Microsoft
             * "General Syntax Rules for INF Files"), whatever the line. */
            int result=d->language ? (!d->strings ? 1 : string_value(d,d->strings,key,raw,DP_LINE)) :
                                      string_value(d,"Strings",key,raw,DP_LINE); /* l10n-ignore: INF keywords */
            if(result && !d->language) {
                const char *best=NULL;
                for(unsigned i=0;i<d->count;i++) if(prefix(d->rows[i].section,"strings.") &&
                    (!best || strcmp(d->rows[i].section,best)<0) &&
                    !string_value(d,d->rows[i].section,key,raw,DP_LINE)) best=d->rows[i].section;
                result=!best ? 1 : string_value(d,best,key,raw,DP_LINE);
            }
            /* Round 15: a string longer than that refuses, as an oversized
             * line did before lines were unlimited. */
            if(result==-2) { *d->oversized=1;return -1; }
            if(result==0) unquote(raw);
            else if(dirids && dirid_number(key,&dirid)) {
                result=dirid_path(d,dirid,raw,d->line);
                if(result) return -1;   /* no folder (refused), or too long */
                size_t n=strlen(raw);
                if(!result && n && raw[n-1]=='\\' && end[1]=='\\') raw[n-1]=0;
            }
            if(result) {
                size_t n=(size_t)(end-in+1);if(n>=cap-at) return -1;
                memcpy(out+at,in,n);at+=n;in=end+1;continue;
            }
            /* Setup substitutes once. Replacement text, including percent
             * signs and quoted delimiters, is never parsed a second time. */
            size_t n=strlen(raw);if(n>=cap-at) return -1;
            memcpy(out+at,raw,n);at+=n;
            in=end+1;
        } else { if(at+1>=cap) return -1; out[at++]=*in++; }
    }
    out[at]=0; return 0;
}
static int expand(const struct document *d,const char *in,char *out,size_t cap)
{ return expand_with(d,in,out,cap,1); }
static int expanded_value_with(const struct document *d,const char *section,const char *key,char *out,size_t cap,int dirids)
{
    INF_SCRATCH();if(!scratch) return -1;
    char *raw=scratch->a; if(value(d,section,key,raw,d->line)) return -1;
    unquote(raw); return expand_with(d,raw,out,cap,dirids);
}
static int expanded_value(const struct document *d,const char *section,const char *key,char *out,size_t cap)
{ return expanded_value_with(d,section,key,out,cap,1); }
/* out holds the expanded fields: out_cap bytes (d->line for directives;
 * AddReg lines use their larger expansion buffer, as each field may be a
 * 4,096-character string after substitution, Microsoft "General Syntax
 * Rules for INF Files"). */
static int fields_into(const struct document *d,const char *raw,char *out,size_t out_cap,char **v,unsigned capacity)
{
    INF_SCRATCH();if(!scratch) return -1;

    char *tokens=scratch->a; if(copy(tokens,d->line,raw)) return -1;
    int count=csv(tokens,v,capacity); size_t at=0;
    if(count<0) return -1;
    /* fx-ndis round 15: a line has no limit, a field has: "The maximum
     * length, in characters, of an INF file field, before string
     * substitution and including a terminating NULL character, is 4096"
     * (Microsoft "General Syntax Rules for INF Files"; CP1252: a byte is a
     * character). */
    for(int i=0;i<count;i++) if(strlen(v[i])>=DP_LINE) { *d->oversized=1;return -1; }
    /* Token contents belong to their original field. A localized comma or
     * semicolon must not create another directive argument. */
    for(int i=0;i<count;i++) {
        if(at>=out_cap || expand(d,v[i],out+at,out_cap-at)) return -1;
        v[i]=out+at; at+=strlen(v[i])+1;
    }
    return count;
}
static int fields(const struct document *d,const char *raw,char *out,char **v,unsigned capacity)
{ return fields_into(d,raw,out,d->line,v,capacity); }
/* any_type: a CopyFiles file (round 11: copied to its INF-named destination
 * and never executed by the installer, so any type is data); otherwise an
 * INF the parser itself loads, whose types stay restricted. */
static int add_file(struct parser *p,const char *source,const char *dest,int any_type)
{
    struct dp_plan *plan=p->plan; struct ndp_manifest *m=&plan->manifest;
    if(!ndp_source_relative(source) || strlen(source)>=sizeof(plan->source[0]) || !ndp_component(dest)) return fail(p,_("Unsafe dependency path."));
    const char *ext=strrchr(dest,'.');
    if(!any_type && (!ext || !(equal(ext,".inf") || equal(ext,".sys") || equal(ext,".bin") || equal(ext,".dat") || equal(ext,".fw"))))
        return fail(p,_("Unsupported dependency type; helper installation is not implemented."));
    const char *source_ext=strrchr(source,'.');
    if(!any_type && (!source_ext || !(equal(source_ext,".inf") || equal(source_ext,".sys") || equal(source_ext,".bin") || equal(source_ext,".dat") || equal(source_ext,".fw") ||
        equal(source_ext,".in_") || equal(source_ext,".sy_") || equal(source_ext,".bi_") || equal(source_ext,".da_") || equal(source_ext,".f_") || equal(source_ext,".cab"))))
        return fail(p,_("Unsupported source dependency type."));
    if(equal(dest,"manifest.ndp") || equal(dest,"registry.ndp") || equal(dest,"transaction.ndp")) return fail(p,_("Reserved package filename."));
    for(unsigned i=0;i<m->file_count;i++) if(equal(m->files[i].name,dest)) {
        if(equal(plan->source[i],source)) return (int)i;
        return fail(p,_("Dependency basename collision."));
    }
    if(m->file_count==NDP_FILES) return fail(p,_("Too many package files."));
    unsigned i=m->file_count++;
    copy(m->files[i].name,sizeof(m->files[i].name),dest); copy(plan->source[i],sizeof(plan->source[i]),source);
    for(char *c=plan->source[i];*c;c++) if(*c=='\\') *c='/';
    return (int)i;
}
static struct document *load(struct parser *p,const char *name)
{
    if(!ndp_component(name)) { fail(p,_("Unsafe Include filename.")); return NULL; }
    for(unsigned i=0;i<p->count;i++) if(equal(p->docs[i].name,name)) return &p->docs[i];
    if(p->count==DP_DOCS) { fail(p,_("Too many included INFs.")); return NULL; }
    uint8_t *bytes=NULL; size_t size=0;
    /* fx-ndis round 16 (lead decision 2): no INF size limit, as SetupAPI and
     * SetupX (bounded only by memory; the 32-bit size is the FAT32 file
     * limit). Running out of memory is a clean refusal, never a fallback. */
    int fetched=p->fetch(p->ctx,name,&bytes,&size);
    if(fetched==-ENOMEM) { free(bytes);p->oom=1;fail(p,_("Not enough memory for INF.")); return NULL; }
    if(fetched || !bytes || !size || (uint64_t)size>NDP_INF_LIMIT) { free(bytes); fail(p,_("Missing or oversized INF dependency.")); return NULL; }
    uint8_t source_hash[32]; sha256(bytes,size,source_hash);
    struct document *d=&p->docs[p->count++];d->oom=&p->oom;d->encoding=&p->encoding;d->oversized=&p->oversized;
    d->language=p->plan->manifest.language;copy(d->name,sizeof(d->name),name);d->media=p->plan->manifest.media;d->refused=&p->dirid_refused;
    size_t n=0,start=0; int wide=0,be=0;
    if(size>=2 && ((bytes[0]==255 && bytes[1]==254)||(bytes[0]==254 && bytes[1]==255))) { wide=1; be=bytes[0]==254; start=2; }
    else {
        size_t even=0,odd=0;
        for(size_t i=0;i<size;i++) if(!bytes[i]) { if(i&1) odd++; else even++; }
        if(even>size/20 || odd>size/20) { wide=1; be=even>odd; }
        if(size>=3 && !memcmp(bytes,"\xef\xbb\xbf",3)) {
            free(bytes); fail(p,_("UTF-8 INF files are unsupported; use system ANSI or UTF-16.")); return NULL;
        }
    }
    if(wide && (size-start)%2) { free(bytes); fail(p,_("Truncated UTF-16 INF.")); return NULL; }
    d->wide=wide;
    /* A UTF-16 code unit needs at most three UTF-8 bytes; twice the source
     * byte extent also accommodates every valid surrogate pair. */
    d->text=wide && size>(SIZE_MAX-2u)/2u?NULL:calloc((wide?size*2:size)+2,1);
    if(!d->text) { free(bytes);p->oom=1;fail(p,_("Not enough memory for INF.")); return NULL; }
    for(size_t i=start;i<size;i+=(wide?2:1)) {
        unsigned c=wide ? (be ? ((unsigned)bytes[i]<<8)|bytes[i+1] : ((unsigned)bytes[i+1]<<8)|bytes[i]) : bytes[i];
        if(!c) { free(bytes); fail(p,_("NUL in INF.")); return NULL; }
        if(!wide || c<128) { d->text[n++]=(char)c;continue; }
        if(c>=0xd800 && c<=0xdbff) {
            if(size-i<4) { free(bytes);fail(p,_("Malformed UTF-16 INF."));return NULL; }
            i+=2;unsigned low=be?((unsigned)bytes[i]<<8)|bytes[i+1]:((unsigned)bytes[i+1]<<8)|bytes[i];
            if(low<0xdc00 || low>0xdfff) { free(bytes);fail(p,_("Malformed UTF-16 INF."));return NULL; }
            c=0x10000+((c-0xd800)<<10)+(low-0xdc00);
        } else if(c>=0xdc00 && c<=0xdfff) { free(bytes);fail(p,_("Malformed UTF-16 INF."));return NULL; }
        if(c>=0x10000) d->text[n++]=(char)(0xf0|(c>>18));
        else if(c>=0x800) d->text[n++]=(char)(0xe0|(c>>12));
        else d->text[n++]=(char)(0xc0|(c>>6));
        if(c>=0x10000) d->text[n++]=(char)(0x80|((c>>12)&63));
        if(c>=0x800) d->text[n++]=(char)(0x80|((c>>6)&63));
        d->text[n++]=(char)(0x80|(c&63));
    }
    free(bytes); d->text[n]=0;
    /* Collapse line continuations before comments and sections. */
    char *a=d->text,*b=d->text;
    while(*a) { if(a[0]=='\\' && a[1]=='\n') a+=2; else if(a[0]=='\\' && a[1]=='\r' && a[2]=='\n') a+=3; else *b++=*a++; } *b=0;
    char *section=NULL,*line=d->text;
    d->line=DP_LINE;   /* section headers keep the field bound; rows set it below */
    while(*line) {
        char *next=strchr(line,'\n'); if(next) *next++=0;
        int quoted=0; for(char *s=line;*s;s++) { if(*s=='"') quoted=!quoted; else if(*s==';' && !quoted) { *s=0; break; } }
        char *s=trim(line);
        if(quoted) { fail(p,_("Oversized or malformed INF line.")); return NULL; }
        if(*s=='[') {
            if(oversized(d,s)) { fail(p,_("Oversized or malformed INF line.")); return NULL; }
            char *end=strchr(s,']'); if(!end || *trim(end+1)) { fail(p,_("Malformed INF section.")); return NULL; }
            *end=0; section=trim(s+1);
            if(wide && ansi_text(d,section,section,strlen(section)+1)) { fail(p,_("INF section is not lossless in the system ANSI code page."));return NULL; }
            for(char *c=section;*c;c++) *c=(char)lower(*c);
            select_strings(d,section);
        } else if(*s && section) {
            if(d->count==d->row_cap) {
                unsigned cap=d->row_cap?d->row_cap*2u:256u;
                struct row *grown=cap>d->row_cap && (size_t)cap<=SIZE_MAX/sizeof(*grown)?realloc(d->rows,(size_t)cap*sizeof(*grown)):NULL;
                if(!grown) { p->oom=1;fail(p,_("Not enough memory for INF.")); return NULL; }
                d->rows=grown;d->row_cap=cap;
            }
            d->rows[d->count++]=(struct row){section,s};
        }
        if(!next) break;
        line=next;
    }
    d->line=line_size(d);
    int f=add_file(p,name,name,0); if(f<0) return NULL;
    p->plan->manifest.files[f].bytes=(uint32_t)size;
    memcpy(p->plan->manifest.files[f].hash,source_hash,32);
    return d;
}
/* Only NT/x86 minimum decorations through the requested NT 5.x target. */
static int os_rank(const char *s,unsigned minor)
{
    int arch=0; if(prefix(s,"ntx86")) { s+=5; arch=1; } else if(prefix(s,"nt")) s+=2; else return -1;
    if(!*s) return arch;
    if(*s++!='.' || *s++!='5' || *s++!='.' || *s<'0' || *s>'2') return -1;
    unsigned m=(unsigned)(*s++-'0'); if(*s || m>minor) return -1;
    return 4+(int)m*2+arch;
}
/* fx-ndis round 26: Microsoft's identifier score ("Identifier Score
 * (Windows Vista and later)"; Windows 2000/XP Setup ranks in the same
 * order) of one INF model ID (entry position k: 1 its hardware ID, 2.. its
 * compatible IDs) against a child's lists: device hardware ID = INF
 * hardware ID 0x0000+j, = INF compatible ID 0x1000+j; device compatible ID
 * = INF hardware ID 0x2000+j, = INF compatible ID 0x3000+j+(k-2)*0x100.
 * Returned as a rank (higher is better, 0 none) like ndp_id_rank's. */
static unsigned id_position(const char *list,const char *id)
{
    unsigned j=0;
    for(const char *at=list;at && *at && j<0x100;j++) { if(equal(at,id)) return j+1;at+=strlen(at)+1; }
    return 0;
}
static unsigned child_rank(const struct parser *p,const char *id,unsigned k)
{
    unsigned j=id_position(p->child_hardware,id),score;
    if(j) score=(k==1?0u:0x1000u)+j-1;
    else if((j=id_position(p->child_compatible,id))) score=k==1?0x2000u+j-1:0x3000u+j-1+(k-2u)*0x100u;
    else return 0;
    return 0x10000u-score;
}
static int select_model(struct parser *p,struct document *d,unsigned minor)
{
    INF_SCRATCH();if(!scratch) return fail(p,_("Not enough memory for INF parser."));

    struct ndp_manifest *m=&p->plan->manifest; int best_id=0,best_os=-1,ambiguous=0;unsigned best_row=0;
    /* fx-ndis round 17 (lead decision 3): a Windows 4 INF ($Chicago$ or
     * $Windows 95$) installs as Windows 98 installs it, whatever NT
     * sections it also has: Windows 98's Setup reads the first field of a
     * [Manufacturer] entry, the undecorated model section, and the
     * undecorated install section its model row names (Resource Kit
     * appendix C: [Manufacturer], [Manufacturer Name] and [Install]
     * sections, no platform extensions; Microsoft "Creating INF Files for
     * Multiple Platforms and Operating Systems": Windows 9x/Me ignore the
     * .nt extensions). The NT selection is used when it fails or its files
     * are not on the media (parse_language, dp_preview, dp_verify_staged). */
    int win98=p->win4 && !p->force_nt;
    for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,"Manufacturer")) { /* l10n-ignore: INF keywords */
        char *line=scratch->a,*expanded=scratch->b;
        const char *entry=strchr(d->rows[i].text,'=');if(!entry) return fail(p,_("Malformed Manufacturer row."));
        if(oversized(d,entry+1) || ansi_text(d,entry+1,line,d->line)) return -EINVAL;
        char *parts[16]; int count=fields(d,line,expanded,parts,16); if(count<1) return fail(p,_("Malformed Manufacturer decoration."));
        /* x86 permits an undecorated model table, but requires an explicit NT
         * DDInstall section and associated kernel service below. */
        int rank=-1; char section[96]; section[0]=0;
        if(count==1 || win98) { rank=0; if(copy(section,sizeof(section),parts[0])) return fail(p,_("Model section name too long.")); }
        for(int j=1;j<count && !win98;j++) { int r=os_rank(parts[j],minor); if(r>rank) { rank=r; if(snprintf(section,sizeof(section),"%s.%s",parts[0],parts[j])>=(int)sizeof(section)) return fail(p,_("Model section name too long.")); } }
        if(rank<0) continue;
        if(p->models_only && !equal(parts[0],p->models_only) && !equal(section,p->models_only)) continue;  /* round 33: the chosen manufacturer */
        for(unsigned j=0;j<d->count;j++) if(equal(d->rows[j].section,section)) {
            char *eq=strchr(d->rows[j].text,'=');if(!eq) return fail(p,_("Malformed model row."));
            if(oversized(d,eq+1) || ansi_text(d,eq+1,line,d->line)) return -EINVAL;
            int n=fields(d,line,expanded,parts,16); if(n<2) return fail(p,_("Malformed model hardware IDs."));
            for(int k=1;k<n;k++) {
                /* Round 30: a component's model row names its component ID
                 * (case-insensitive, as SetupAPI compares IDs); only the
                 * first ID field is the component's. */
                int r=(int)(p->component?(k==1 && equal(parts[k],p->component)):
                            p->child_hardware?child_rank(p,parts[k],(unsigned)k):ndp_id_rank(parts[k],&m->device,k>1)); if(!r) continue;
                if(r>best_id || (r==best_id && rank>best_os)) {
                    if(copy(m->models,sizeof(m->models),section) || copy(m->install,sizeof(m->install),parts[0]) ||
                       copy(m->hardware_id,sizeof(m->hardware_id),parts[k])) return fail(p,_("Model metadata too long."));
                    best_id=r; best_os=rank;best_row=j;ambiguous=0;
                } else if(r==best_id && rank==best_os && (!equal(m->install,parts[0]) || !equal(m->models,section))) ambiguous=1;
            }
        }
    }
    if(!best_id) return fail(p,p->component?_("No model of the INF has that component ID."):
                               p->child_hardware?_("No model matches the child device's IDs."):_("No exact PCI hardware ID and NT 5.x x86 model match."));
    if(ambiguous) return fail(p,_("Ambiguous model selection; select an unambiguous INF."));
    /* Other devices and lower-ranked matches do not supply the selected
     * description. Decode that one label after ranking is complete. */
    char *eq=strchr(d->rows[best_row].text,'=');*eq=0;
    int bad=ansi_text(d,d->rows[best_row].text,scratch->a,d->line);*eq='=';
    if(bad) return -EINVAL;
    char *label=trim(scratch->a);unquote(label);
    if(expand(d,label,m->name,sizeof(m->name))) return fail(p,_("Unresolved or oversized model string."));
    if(win98) {
        /* The install section exactly as the model row names it. */
        if(!has_section(d,m->install)) return fail(p,_("No explicit NT install section."));
        p->win9x=1;m->services[0]=0;return 0;
    }
    char base[96],candidate[96]; copy(base,sizeof(base),m->install);
    const char *suffixes[]={"ntx86.5.2","ntx86.5.1","ntx86.5.0","ntx86","nt"};
    for(unsigned i=0;i<5;i++) if(os_rank(suffixes[i],minor)>=0) {
        if(snprintf(candidate,sizeof(candidate),"%s.%s",base,suffixes[i])>=(int)sizeof(candidate)) return fail(p,_("Install section name too long."));
        if(has_section(d,candidate)) { copy(m->install,sizeof(m->install),candidate); break; }
    }
    /* Already decorated rows are accepted. The NT selection needs an NT
     * install for the device (round 16 installed a Windows 4 INF without
     * one as Windows 98 does; round 17 tries that selection first). */
    /* A $Windows NT$ INF can use an undecorated DDInstall section on
     * x86 (Microsoft INF DDInstall Section). IRDASMC.INF does exactly
     * this, with the associated .Services section. Decorations distinguish
     * a $Chicago$ INF's NT alternative, not every valid NT-only INF. */
    int nt_install=best_os>0 || !p->win4;
    for(const char *at=m->install;*at;at++) if(*at=='.' && os_rank(at+1,minor)>=0) nt_install=1;
    if(!has_section(d,m->install) || !nt_install) return fail(p,_("No explicit NT install section."));
    p->nt_alternative=1;
    if(snprintf(m->services,sizeof(m->services),"%s.Services",m->install)>=(int)sizeof(m->services)) return fail(p,_("Services section name too long."));
    return 0;
}
static unsigned global_root(const char *root)
{ return equal(root,"HKLM")?NDP_HKLM:equal(root,"HKCU")?NDP_HKCU:equal(root,"HKCR")?NDP_HKCR:0; }
/* Too many values or effects for one store record (NDP_MANIFEST_MAX): the
 * only bound on their number (round 14, lead decision 6). */
static int build_failed(struct parser *p,int e)
{
    if(e==-ENOMEM) { p->oom=1;return -ENOMEM; }
    return fail(p,e==-E2BIG?_("The package's registry values exceed the driver store's record size."):_("Invalid registry parameter type or length."));
}
static int declared_effect(struct parser *p,struct document *d,const char *section,unsigned row,
                           unsigned root,unsigned operation,unsigned flags,const struct ndp_entry *value)
{
    if(!d) return fail(p,_("Invalid declared global registry effect."));
    char inf[64],name[96];
    if(copy(inf,sizeof(inf),d->name) || copy(name,sizeof(name),section)) return fail(p,_("Invalid declared global registry effect."));
    if(p->class_key[0]) {
        /* Round 27: a class installation's change (applied once, when the
         * class is installed, and never undone by a device's removal). */
        if(operation!=NDP_REG_SET && operation!=NDP_REG_DELETE && operation!=NDP_REG_TREE && operation!=NDP_REG_KEY &&
           operation!=NDP_REG_BITS)
            return fail(p,_("Unsupported registry operation in the INF's class installation."));
        flags|=NDP_REG_CLASS_INSTALL;
    }
    struct ndp_effect_view e={root,operation,flags,row+1,inf,name,{value->key,value->name,value->type,value->bytes,value->data}};
    if(!ndp_effect_view_valid(&e,NDP_VERSION)) return fail(p,_("Invalid declared global registry effect."));
    int r=ndp_build_effect(&p->build,&e);
    return r?build_failed(p,r):0;
}
static int registry_value_type(uint32_t flags,uint32_t *type)
{
    switch(flags) {
    case 0: *type=NDP_STRING;return 1;
    case 1: *type=NDP_BINARY;return 1;
    case 0x10000: *type=NDP_MULTI_STRING;return 1;
    case 0x10001: *type=NDP_DWORD;return 1;
    case 0x20000: *type=NDP_EXPAND_STRING;return 1;
    case 0x20001: *type=NDP_NONE;return 1;
    default:
        if(!(flags&1) || (flags&0xfffeu)) return 0;
        *type=flags>>16;
        /* Character types use their dedicated encodings. fx-ndis round 15:
         * 0x00060001 is a raw REG_LINK value, as SetupAPI writes it with
         * RegSetValueEx on an ordinary key (no INF flag creates a link key;
         * Wine's link support is its own extension). */
        return *type>=NDP_BINARY && *type!=NDP_MULTI_STRING;
    }
}
static int parameter_value(struct parser *p,struct ndp_entry *item,char **v,int n,uint32_t flags)
{
    if(!registry_value_type(flags,&item->type)) return fail(p,_("Unsupported AddReg type or operation."));
    if(item->type==NDP_DWORD) {
        item->bytes=4;
        if(n==8) {
            for(unsigned i=0;i<4;i++) if(hexbyte(v[i+4],&item->data[i])) return fail(p,_("Invalid DWORD bytes."));
        } else {
            int64_t parsed;
            if(n!=5 || ndi_number(v[4],*v[4]=='-',&parsed)) return fail(p,_("Invalid DWORD parameter."));
            uint32_t value=(uint32_t)parsed;
            for(unsigned i=0;i<4;i++) item->data[i]=(uint8_t)(value>>(8*i));
        }
    } else if(item->type==NDP_QWORD && n==5) {
        uint64_t value;
        if(qword_number(v[4],&value)) return fail(p,_("Invalid QWORD parameter."));
        item->bytes=8;for(unsigned i=0;i<8;i++) item->data[i]=(uint8_t)(value>>(8*i));
    } else if(flags&1) {
        if(n<4 || (unsigned)(n-4)>NDP_VALUE_MAX) return fail(p,_("Invalid binary parameter length."));
        item->bytes=(unsigned)(n-4); for(unsigned i=0;i<item->bytes;i++) if(hexbyte(v[i+4],&item->data[i])) return fail(p,_("Invalid binary parameter."));
    } else if(item->type==NDP_MULTI_STRING) {
        size_t at=0;
        for(int i=4;i<n;i++) {
            size_t len=strlen(v[i]);
            if(!len) { if(n==5) break;return fail(p,_("Empty interior multi-string parameter.")); }
            if(len+2>NDP_VALUE_MAX-at) return fail(p,_("Multi-string parameter too long."));
            memcpy(item->data+at,v[i],len+1);at+=len+1;
        }
        item->data[at++]=0;if(at==1) item->data[at++]=0;item->bytes=(uint32_t)at;
    } else {
        const char *s=n==4?"":v[4]; if(n>5 || copy((char *)item->data,NDP_VALUE_MAX,s)) return fail(p,_("Invalid string parameter.")); item->bytes=(uint32_t)strlen(s)+1;
    }
    if(!ndp_value_valid(item->type,item->data,item->bytes)) return fail(p,_("Invalid registry parameter type or length."));
    return 0;
}
static int global_addreg(struct parser *p,struct document *d,const char *section,unsigned row,char **v,int n)
{
    uint32_t flags=0,root=global_root(v[0]);struct ndp_entry item={0};item.data=p->value;
    if(!root || n<4 || number(v[3],&flags) || copy(item.key,sizeof(item.key),v[1]))
        return fail(p,_("Invalid global registry root, flags or path."));
    flags&=~0x4000u; /* this importer has one native 32-bit registry view */
    unsigned op=NDP_REG_SET,options=flags&(NDP_REG_NOCLOBBER|NDP_REG_APPEND|NDP_REG_OVERWRITE);
    flags&=~(NDP_REG_NOCLOBBER|NDP_REG_APPEND|NDP_REG_OVERWRITE);
    unsigned operation=flags&~0xffff0001u;
    int keyonly=operation && !(operation&~0x2010u);
    if(!keyonly && copy(item.name,sizeof(item.name),v[2])) return fail(p,_("Registry value name too long."));
    if(operation==4 || keyonly) {
        if(options) return fail(p,_("Unsupported global AddReg key or deletion operation."));
        if(operation==4) op=*item.name?NDP_REG_DELETE:NDP_REG_TREE;
        else op=NDP_REG_KEY;
        if(op!=NDP_REG_DELETE) memset(item.name,0,sizeof(item.name));
    } else {
        if(operation)
            return fail(p,_("Unsupported global AddReg type or operation."));
        if(parameter_value(p,&item,v,n,flags)) return -EINVAL;
    }
    return declared_effect(p,d,section,row,root,op,options,&item);
}
static int private_key(struct parser *p,const char *key)
{
    struct ndp_build *b=&p->build;
    size_t n=strlen(key);
    if(n && key[n-1]=='/') return 0; /* private view roots always exist */
    for(unsigned i=0;i<b->count;i++)
        if(ciuki_ndis_ansi_compare(b->values[i].key,key,1)) return 0;
    int e=ndp_build_put(b,b->count,key,"",NDP_PRIVATE_KEY,NULL,0);
    return e?build_failed(p,e):0;
}
static int private_delete(struct parser *p,const char *key,const char *name,int subtree)
{
    struct ndp_build *b=&p->build;
    unsigned old=b->count;size_t len=strlen(key);
    for(unsigned i=0;i<b->count;) {
        const struct ndp_entry *item=&b->values[i];
        int match=ciuki_ndis_ansi_compare(item->key,key,subtree);
        /* The private view root ends in '/', before its registry path. */
        if(subtree && len && key[len-1]=='/' && !strncmp(item->key,key,len)) match=1;
        if(!match || (!subtree && (item->type==NDP_PRIVATE_KEY || !ciuki_ndis_ansi_compare(item->name,name,0)))) i++;
        else ndp_build_erase(b,i);
    }
    unsigned kept=b->count;
    if(kept==old) return 0;
    char retained[128];memcpy(retained,key,len+1);
    if(subtree) {
        char *parent=strrchr(retained,'\\');
        if(!parent) return 0; /* the view root is implicit */
        *parent=0;
    }
    return private_key(p,retained);
}
static int parameter(struct parser *p,const char *view,char **v,int n)
{
    struct ndp_build *b=&p->build;
    if(n<4 || !equal(v[0],"HKR")) return fail(p,_("Only private HKR registry values are permitted."));
    uint32_t flags=0; if(*v[3] && number(v[3],&flags)) return fail(p,_("Unsupported AddReg type or operation."));
    flags&=~0x4000u;
    unsigned options=flags&(NDP_REG_NOCLOBBER|NDP_REG_APPEND|NDP_REG_OVERWRITE);
    flags&=~(NDP_REG_NOCLOBBER|NDP_REG_APPEND|NDP_REG_OVERWRITE);
    unsigned operation=flags&~0xffff0001u;
    int keyonly=operation && !(operation&~0x2010u);
    if((options&(NDP_REG_NOCLOBBER|NDP_REG_OVERWRITE))==(NDP_REG_NOCLOBBER|NDP_REG_OVERWRITE) ||
       (operation && operation!=4 && !keyonly) ||
       ((options&NDP_REG_APPEND) && flags!=0x10000) || ((operation==4 || keyonly) && options))
        return fail(p,_("Unsupported AddReg type or operation."));
    if(strstr(v[1],"..") || (*v[1] && !ndp_registry_path(v[1])) ||
       (!keyonly && (equal(v[2],"UpperFilters") || equal(v[2],"LowerFilters") || equal(v[2],"CoInstallers32")))) return fail(p,_("Unsafe registry key or helper registration."));
    struct ndp_entry item; memset(&item,0,sizeof(item));item.data=p->value;
    if(snprintf(item.key,sizeof(item.key),"%s%s",view,v[1])>=(int)sizeof(item.key) ||
       (!keyonly && copy(item.name,sizeof(item.name),v[2]))) return fail(p,_("Registry key too long."));
    if(keyonly) return private_key(p,item.key);
    if(operation==4) return private_delete(p,item.key,item.name,!*item.name);
    if(parameter_value(p,&item,v,n,flags)) return -EINVAL;
    unsigned index=0;
    while(index<b->count && !(b->values[index].type!=NDP_PRIVATE_KEY && ciuki_ndis_ansi_compare(b->values[index].key,item.key,0) &&
          ciuki_ndis_ansi_compare(b->values[index].name,item.name,0))) index++;
    if((options&NDP_REG_NOCLOBBER) && index<b->count) return 0;
    if((options&NDP_REG_OVERWRITE) && index==b->count) return 0;
    if(options&NDP_REG_APPEND) {
        static const uint8_t empty[2]={0,0};const struct ndp_entry *before=index<b->count?&b->values[index]:NULL;
        if(!item.data[0]) return 0;
        if(before && before->type!=NDP_MULTI_STRING) return fail(p,_("Append target is not a multi-string."));
        uint32_t bytes;
        if(!ndp_multi_append_into(before?before->data:empty,before?before->bytes:2,item.data,item.bytes,p->combined,NDP_VALUE_MAX,&bytes))
            return fail(p,_("Multi-string parameter too long."));
        item.data=p->combined;item.bytes=bytes;
    }
    int e=ndp_build_put(b,index,item.key,item.name,item.type,item.data,item.bytes);
    return e?build_failed(p,e):0;
}
/* HKR,,CoInstallers32,0x00010000|0x00010008,"file[,entry]"[,...] in the
 * selected DDInstall.CoInstallers section (Microsoft INF
 * DDInstall.CoInstallers section: a REG_MULTI_SZ value, the entry point
 * defaulting to CoDeviceInstall; FLG_ADDREG_APPEND adds missing entries).
 * Wine's call_coinstallers splits each string at its first comma.
 *
 * fx-ndis round 14 (lead decision 8): a plain DDInstall AddReg line writing
 * HKR,,CoInstallers32 (Intel w39n51.inf) registers co-installers too:
 * SetupDiCallClassInstaller reads the driver key's CoInstallers32 at every
 * request (Wine 10.0 devinst.c), and DDInstall's AddReg is applied by
 * DIF_INSTALLDEVICE's default handler, so those entries take part from the
 * next request on. phase is NDP_HELPER_REGISTERED for the .CoInstallers
 * section, NDP_HELPER_INSTALLED for DDInstall; the latter starts from the
 * value the former left, and a plain (non-append) line replaces it. */
static void helper_phase_clear(struct parser *p,uint32_t phase)
{
    unsigned kept=0;
    for(unsigned k=0;k<p->helper_count;k++) {
        p->helper_phase[k]&=~phase;
        if(!p->helper_phase[k]) continue;
        if(kept!=k) { memcpy(p->helper_file[kept],p->helper_file[k],64);memcpy(p->helper_entry[kept],p->helper_entry[k],64);
                      p->helper_phase[kept]=p->helper_phase[k]; }
        kept++;
    }
    p->helper_count=kept;
}
static int coinstaller_value(struct parser *p,char **v,int n,uint32_t phase)
{
    uint32_t flags=0;
    if(number(v[3],&flags) || (flags!=0x00010000u && flags!=0x00010008u))
        return fail(p,_("CoInstallers32 must be a multi-string value."));
    if(phase==NDP_HELPER_INSTALLED && !p->installed_set) {
        for(unsigned k=0;k<p->helper_count;k++) if(p->helper_phase[k]&NDP_HELPER_REGISTERED) p->helper_phase[k]|=NDP_HELPER_INSTALLED;
        p->installed_set=1;
    }
    if(!(flags&8u)) helper_phase_clear(p,phase);
    for(int i=4;i<n;i++) {
        char text[192];if(copy(text,sizeof(text),v[i])) return fail(p,_("Malformed co-installer entry."));
        char *file=trim(text),*entry=strchr(file,',');
        if(entry) { *entry++=0;entry=trim(entry);file=trim(file); }
        if(!*file && !entry) continue; /* an empty MULTI_SZ string */
        if(!entry) entry=NDP_HELPER_ENTRY_DEFAULT;
        if(!ndp_long_name(file) || strlen(file)>=64 || !ndp_helper_entry(entry)) return fail(p,_("Malformed co-installer entry."));
        int seen=0;
        for(unsigned k=0;k<p->helper_count;k++) if(equal(p->helper_file[k],file) && !strcmp(p->helper_entry[k],entry)) { seen=1;p->helper_phase[k]|=phase; }
        if(seen) continue;
        if(p->helper_count==NDP_HELPERS) return fail(p,_("Too many device co-installers."));
        copy(p->helper_file[p->helper_count],64,file);copy(p->helper_entry[p->helper_count],64,entry);
        p->helper_phase[p->helper_count++]=phase;
    }
    return 0;
}
/* One AddReg line's fields (at least four): round 30, also an Ini2Reg
 * value, which SetupX writes as an AddReg line would. */
static int addreg_row(struct parser *p,struct document *d,const char *section,unsigned i,const char *view,char **v,int n)
{
    /* Round 27: HKR of [ClassInstall32] is the class key (Microsoft
     * "INF ClassInstall32 Section"; Wine 10.0 SetupDiInstallClassW
     * passes the class key as the relative root). */
    char class_path[160];
    if(p->class_key[0] && equal(v[0],"HKR")) {
        if((*v[1] && !ndp_registry_path(v[1])) ||
           snprintf(class_path,sizeof(class_path),"%s%s%s",p->class_key,*v[1]?"\\":"",v[1])>=128)
            return fail(p,_("Invalid global registry root, flags or path."));
        v[0]="HKLM";v[1]=class_path; /* l10n-ignore: registry root */
    }
    /* The driver key (HKR of the install and its CoInstallers section). */
    if((p->coinstallers || !strcmp(view,"adapter/")) && equal(v[0],"HKR") && !*v[1] && equal(v[2],"CoInstallers32")) {
        if(coinstaller_value(p,v,n,p->coinstallers?NDP_HELPER_REGISTERED:NDP_HELPER_INSTALLED)) return -EINVAL;
    } else if(n>0 && !equal(v[0],"HKR")) {
        if(global_addreg(p,d,section,i,v,n)) return -EINVAL;
    } else if(parameter(p,view,v,n)) return -EINVAL;
    return 0;
}
static int addreg(struct parser *p,struct document *d,const char *section,const char *view)
{
    struct addreg_scratch *scratch __attribute__((cleanup(addreg_scratch_free)))=addreg_scratch_new(d);
    if(!scratch) return fail(p,_("Not enough memory for INF parser."));

    int absent=empty_section(p,d,section); if(absent) return absent<0?absent:0;
    for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,section)) {
        char *expanded=scratch->expanded; char **v=scratch->v;
        if(row_text(d,i,scratch->line)) return -EINVAL;
        int n=fields_into(d,scratch->line,expanded,scratch->expanded_cap,v,scratch->fields);
        if(n<0) return fail(p,_("Unresolved or malformed AddReg string."));
        /* Missing optional subkey/name/flags fields have their empty defaults.
         * Data parsing still distinguishes omitted data from malformed data. */
        while(n<4) v[n++]="";
        if(addreg_row(p,d,section,i,view,v,n)) return -EINVAL;
    }
    return 0;
}
static int delreg(struct parser *p,struct document *d,const char *section,const char *view)
{
    INF_SCRATCH();if(!scratch) return fail(p,_("Not enough memory for INF parser."));
    int absent=empty_section(p,d,section); if(absent) return absent<0?absent:0;
    struct ndp_build *b=&p->build;
    for(unsigned row=0;row<d->count;row++) if(equal(d->rows[row].section,section)) {
        char *v[260];if(row_text(d,row,scratch->a)) return -EINVAL;
        int n=fields(d,scratch->a,scratch->a,v,260);
        uint32_t flags=0;
        if(n<2) return fail(p,_("Malformed registry deletion."));
        if(n>=4 && number(v[3],&flags)) return fail(p,_("Unsupported DelReg flags or operation."));
        int remove_string=(flags&~0x4000u)==0x18002u;
        if(!remove_string && (flags&~0x6000u)) {
            /* Microsoft INF DelReg: flags "defines the data type for a value
             * entry, or controls the delete-registry operation". SetupAPI
             * (Wine 10.0 install.c registry_callback, do_reg_operation)
             * ignores a line whose flags lack FLG_ADDREG_DELREG_BIT
             * (0x8000), the form of an AddReg line reused in a DelReg
             * section (Cisco netX500.inf), and with that bit deletes the
             * value or, for FLG_DELREG_KEYONLY_COMMON, the key; data type
             * bits and fields after the flags play no part. */
            if(!(flags&0x8000u)) continue;
            flags&=0x6000u;
        }
        if(remove_string && n<5) return fail(p,_("Unsupported DelReg flags or operation."));
        char class_path[160];
        if(p->class_key[0] && equal(v[0],"HKR")) {                    /* round 27: the class key */
            if((*v[1] && !ndp_registry_path(v[1])) ||
               snprintf(class_path,sizeof(class_path),"%s%s%s",p->class_key,*v[1]?"\\":"",v[1])>=128)
                return fail(p,_("Invalid global registry deletion root or path."));
            v[0]="HKLM";v[1]=class_path; /* l10n-ignore: registry root */
        }
        if(!equal(v[0],"HKR")) {
            struct ndp_entry item={0};item.data=p->value;
            unsigned root=global_root(v[0]);
            if(!root || copy(item.key,sizeof(item.key),v[1]) || (n>2 && copy(item.name,sizeof(item.name),v[2])))
                return fail(p,_("Invalid global registry deletion root or path."));
            unsigned op=remove_string?NDP_REG_REMOVE_STRING:n==2 || (flags&0x2000u)?NDP_REG_TREE:NDP_REG_DELETE;
            if(remove_string) {
                item.type=NDP_STRING;
                if(copy((char *)item.data,NDP_VALUE_MAX,v[4])) return fail(p,_("Registry deletion string too long."));
                item.bytes=(uint32_t)strlen(v[4])+1;
            }
            if(op==NDP_REG_TREE) item.name[0]=0;
            if(declared_effect(p,d,section,row,root,op,0,&item)) return -EINVAL;
            continue;
        }
        size_t len=strlen(v[1]);
        if(strstr(v[1],"..") || strchr(v[1],':') || strchr(v[1],'/') ||
           *v[1]=='\\' || strstr(v[1],"\\\\") || (len && v[1][len-1]=='\\')) return fail(p,_("Unsafe registry deletion path."));
        char key[128];
        if(snprintf(key,sizeof(key),"%s%s",view,v[1])>=(int)sizeof(key) ||
           (n>2 && strlen(v[2])>=sizeof(b->values[0].name))) return fail(p,_("Registry key too long."));
        int subtree=n==2 || (flags&0x2000u);
        if(remove_string) {
            if(strlen(v[4])>=NDP_VALUE_MAX) return fail(p,_("Registry deletion string too long."));
            for(unsigned i=0;i<b->count;i++) {
                struct ndp_entry *item=&b->values[i];
                if(item->type==NDP_MULTI_STRING && ciuki_ndis_ansi_compare(item->key,key,0) &&
                   ciuki_ndis_ansi_compare(item->name,v[2],0)) {
                    uint32_t bytes;
                    /* The result is never longer than the value: in place. */
                    if(!ndp_multi_remove_into(item->data,item->bytes,v[4],p->combined,NDP_VALUE_MAX,&bytes)) return fail(p,_("Invalid multi-string deletion target."));
                    memcpy(item->data,p->combined,bytes);item->bytes=bytes;
                }
            }
        } else if(private_delete(p,key,n>2?v[2]:"",subtree)) return -EINVAL;
    }
    return 0;
}
/* [DestinationDirs] (Microsoft INF DestinationDirs; Resource Kit Appendix C
 * wrkappc_6.htm): section=dirid[,subdir], else DefaultDestDir, else the
 * system directory, DIRID 11 (Wine get_destination_dir: GetSystemDirectory). */
static int destination(struct parser *p,struct document *d,const char *section,uint32_t *dirid,char subdir[64])
{
    INF_SCRATCH();if(!scratch) return fail(p,_("Not enough memory for INF parser."));
    char *raw=scratch->b;*dirid=11;subdir[0]=0;
    if((section && !value(d,"DestinationDirs",section,raw,d->line)) || !value(d,"DestinationDirs","DefaultDestDir",raw,d->line)) { /* l10n-ignore: INF keywords */
        char *v[4];int n=fields(d,raw,scratch->a,v,4);
        if(n<1 || n>2 || !*v[0]) return fail(p,_("Malformed DestinationDirs entry."));
        /* Round 18: DIRID -1, an absolute path (Microsoft "Using Dirids"),
         * on the system volume (C:): stored as the path below its root.
         * Round 19 (lead decision 2): on any other volume too, stored with
         * its drive ("D:\\Tools"); the SYSTEM transaction keeps that
         * volume's originals by copy. */
        if(!strcmp(trim(v[0]),"-1")) {
            const char *path=n>1?v[1]:"";
            char drive=(char)(path[0]&~32);
            if(drive<'A' || drive>'Z' || path[1]!=':' || (path[2] && path[2]!='\\')) return fail(p,_("Malformed DestinationDirs entry."));
            const char *dir=path[2]?path+3:"";
            *dirid=NDP_DIRID_ABSOLUTE;
            if(*dir && !ndp_long_relative(dir)) return fail(p,_("Unsafe destination subdirectory."));
            if(drive=='C') { if(*dir && copy(subdir,64,dir)) return fail(p,_("Unsafe destination subdirectory."));return 0; }
            char form[64];
            if(snprintf(form,sizeof(form),"%c:%s%s",drive,*dir?"\\":"",dir)>=(int)sizeof(form)) return fail(p,_("Unsafe destination subdirectory."));
            copy(subdir,64,form);return 0;
        }
        if(number(v[0],dirid)) return fail(p,_("Malformed DestinationDirs entry."));
        /* Round 18 (lead decision 3): every DIRID with a CiukiOS folder is a
         * destination, inside the Windows folder or not (the drive root,
         * Program Files, the shared folders), as SetupAPI and SetupX copy
         * to any DIRID. Round 19 (lead decision 1): DIRID 1, the folder the
         * INF is installed from, is a destination as SetupAPI/SetupX allow
         * (on a read-only CD the copy fails and the install rolls back). A
         * DIRID with no folder refuses with the DIRID named. */
        if(*dirid==1 && !p->plan->manifest.media[0]) {
            snprintf(p->reason,160,"%s",_("The INF copies files to directory ID 1, but its folder has no Windows name."));
            return -EINVAL;
        }
        if(*dirid!=1 && (*dirid==NDP_DIRID_ABSOLUTE || !ndp_dirid_known(*dirid))) {
            snprintf(p->reason,160,_("The INF uses directory ID %ld, which has no CiukiOS folder."),(long)*dirid);
            return -EINVAL;
        }
        if(n>1 && *v[1]) {
            const char *dir=v[1];if(*dir=='\\') dir++;
            /* Round 12 decision 2: any Windows long name below the DIRID root. */
            if(*dir && (!ndp_long_relative(dir) || copy(subdir,64,dir))) return fail(p,_("Unsafe destination subdirectory."));
        }
    }
    return 0;
}
static int copyfile(struct parser *p,struct document *d,const char *dest,const char *source,
                    uint32_t dirid,const char *subdir,uint32_t copyflags)
{
    INF_SCRATCH();if(!scratch) return fail(p,_("Not enough memory for INF parser."));

    if(!ndp_component(source)) return fail(p,_("Unsafe source file name."));
    char *raw=scratch->a,path[192],cabinet[192]="",desc[96]="";uint32_t source_size=0,flags=0;
    copy(path,sizeof(path),source);
    if(!value(d,"SourceDisksFiles.x86",source,raw,d->line) || !value(d,"SourceDisksFiles",source,raw,d->line)) {
        char *v[8]; int n=fields(d,raw,raw,v,8);
        uint32_t diskid;
        if(n<1 || n>3 || !*v[0] || number(v[0],&diskid) ||
           (n>2 && number(v[2],&source_size))) return fail(p,_("Malformed SourceDisksFiles."));
        char *disk=scratch->b,subdir[128]="",cab[64]="";
        if(!value(d,"SourceDisksNames.x86",v[0],disk,d->line) || !value(d,"SourceDisksNames",v[0],disk,d->line)) {
            char *parts[8];int count=fields(d,disk,disk,parts,8);
            if(count<1 || count>6 || (count>4 && number(parts[4],&flags)) || (flags&~16u))
                return fail(p,_("Unsupported SourceDisksNames flags or fields."));
            /* Round 18 (lead decision 1): the disk description the Windows
             * 98 "Insert Disk" prompt names (Resource Kit appendix C,
             * [SourceDisksNames] disk-description). Display text only. */
            if(*parts[0] && expand(d,parts[0],desc,sizeof(desc))) desc[0]=0;
            if(count>3 && *parts[3]) {
                const char *dir=parts[3];if(*dir=='\\') dir++;
                if(*dir && (!ndp_source_relative(dir) || copy(subdir,sizeof(subdir),dir))) return fail(p,_("Unsafe source directory."));
            }
            if(count>1 && *parts[1]) {
                if(!ndp_component(parts[1])) return fail(p,_("Unsafe source tag or cabinet name."));
                const char *ext=strrchr(parts[1],'.');
                if(ext && equal(ext,".cab")) copy(cab,sizeof(cab),parts[1]);
            }
            if((flags&16u) && !*cab) return fail(p,_("Cabinet-only source needs a cabinet name."));
            if(count>5 && *parts[5] && (!(flags&16u) || !ndp_component(parts[5])))
                return fail(p,_("Unsupported source tag file."));
        }
        const char *relative=n>1?v[1]:"";if(*relative=='\\') relative++;
        if(*relative && !ndp_source_relative(relative)) return fail(p,_("Unsafe source subdirectory."));
        if(snprintf(path,sizeof(path),"%s%s%s%s%s",subdir,*subdir?"/":"",relative,*relative?"/":"",source)>=(int)sizeof(path) ||
           (*cab && snprintf(cabinet,sizeof(cabinet),"%s%s%s/%s",subdir,*subdir?"/":"",cab,source)>=(int)sizeof(cabinet)))
            return fail(p,_("Source path too long."));
    }
    /* Round 12 decision 2: a destination name with characters the store's
     * strict names exclude (a Windows long name: spaces, ANSI letters) is
     * kept as the v6 destination name; the store holds the bytes under a
     * generated strict name, lfnNN.dat. The same long name from the same
     * source is one file, as the same store name is. */
    struct dp_plan *plan=p->plan;struct ndp_manifest *dm=&plan->manifest;
    const char *store=dest;char generated[16];int index=-1;
    /* Windows rejects a reserved device name (CON.dat) as a file name even
     * where the store's strict character set would allow it. */
    if(!ndp_long_name(dest)) return fail(p,_("Unsafe destination file name."));
    if(!ndp_component(dest)) {
        for(unsigned i=0;i<dm->file_count && index<0;i++) if(equal(dm->destination_names[i],dest)) {
            if(!equal(plan->source[i],path)) return fail(p,_("Dependency basename collision."));
            index=(int)i;
        }
        snprintf(generated,sizeof(generated),"lfn%02u.dat",dm->file_count);store=generated;
    }
    if(index<0) index=add_file(p,path,store,1);
    if(index<0) return -EINVAL;
    if(store!=dest) {
        if(dm->destination_names[index][0] && !equal(dm->destination_names[index],dest)) return fail(p,_("Dependency basename collision."));
        copy(dm->destination_names[index],sizeof(dm->destination_names[index]),dest);
    }
    /* Round 28 (lead decision 2): a [ClassInstall32] CopyFiles entry. */
    if(p->class_key[0]) copyflags|=NDP_DEST_CLASS_INSTALL;
    /* One destination per package file (setup_files.h): the first
     * declaration fixes it; another target or other flags refuse. */
    struct ndp_destination *to=&plan->manifest.destinations[index];
    if(to->dirid && (to->dirid!=dirid || !equal(to->subdir,subdir) || to->flags!=copyflags))
        return fail(p,_("A file is copied to two destinations or with conflicting flags."));
    to->dirid=dirid;to->flags=copyflags;copy(to->subdir,sizeof(to->subdir),subdir);
    if((plan->cabinet[index][0] && !equal(plan->cabinet[index],cabinet)) ||
       (plan->source_size[index] && plan->source_size[index]!=source_size)) return fail(p,_("Conflicting source media declarations."));
    copy(plan->cabinet[index],sizeof(plan->cabinet[index]),cabinet);
    if(!plan->disk[index][0]) copy(plan->disk[index],sizeof(plan->disk[index]),desc);
    for(char *c=plan->cabinet[index];*c;c++) if(*c=='\\') *c='/';
    plan->cabinet_only[index]=flags&16u;plan->source_size[index]=source_size;return 0;
}
static int copyfiles(struct parser *p,struct document *d,const char *section)
{
    INF_SCRATCH();if(!scratch) return fail(p,_("Not enough memory for INF parser."));

    uint32_t dirid;char subdir[64];
    /* @file: the DefaultDestDir (Microsoft CopyFiles, Resource Kit). */
    if(*section=='@') return destination(p,d,NULL,&dirid,subdir) || copyfile(p,d,section+1,section+1,dirid,subdir,0)?-EINVAL:0;
    int absent=empty_section(p,d,section); if(absent) return absent<0?absent:0;
    if(destination(p,d,section,&dirid,subdir)) return -EINVAL;
    for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,section)) {
        char *text=scratch->a; char *v[8];
        if(row_text(d,i,text)) return -EINVAL;
        int n=fields(d,text,text,v,8);uint32_t flags=0;
        /* destination[,source[,temporary[,flags]]]: the temporary name is
         * "no longer supported" (Microsoft CopyFiles) and ignored, as Wine
         * does. NODECOMP would need the compressed bytes copied verbatim;
         * staging always decodes, so it refuses rather than mis-copies. */
        if(n<1 || n>4 || (n>3 && *v[3] && number(v[3],&flags)) || (flags&~NDP_COPYFLG_KNOWN) ||
           ((flags&NDP_COPYFLG_NO_OVERWRITE) && flags!=NDP_COPYFLG_NO_OVERWRITE)) return fail(p,_("Unsupported CopyFiles operation."));
        if(flags&NDP_COPYFLG_NODECOMP) return fail(p,_("CopyFiles NODECOMP (copy compressed bytes) is not supported."));
        /* WARN_IF_SKIP/NOSKIP: staging requires every file and never offers
         * a partial package after an error. */
        if(copyfile(p,d,v[0],n>1&&*v[1]?v[1]:v[0],dirid,subdir,flags)) return -EINVAL;
    }
    return 0;
}
/* DelFiles=section: name[,,,flags] (Microsoft INF DelFiles: DELFLG_IN_USE,
 * DELFLG_IN_USE1), the directory from DestinationDirs. The SYSTEM transaction
 * deletes the file (or at the next restart when in use) and keeps its bytes
 * so rollback and removal restore it. */
static int delfiles(struct parser *p,struct document *d,const char *section)
{
    INF_SCRATCH();if(!scratch) return fail(p,_("Not enough memory for INF parser."));
    if(*section=='@') return fail(p,_("Malformed DelFiles entry."));
    int absent=empty_section(p,d,section); if(absent) return absent<0?absent:0;
    uint32_t dirid;char subdir[64];
    if(destination(p,d,section,&dirid,subdir)) return -EINVAL;
    struct ndp_manifest *m=&p->plan->manifest;
    for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,section)) {
        char *v[8];if(row_text(d,i,scratch->a)) return -EINVAL;
        int n=fields(d,scratch->a,scratch->a,v,8);uint32_t flags=0;
        if(n<1 || n>4 || !ndp_long_name(v[0]) || (n>3 && *v[3] && number(v[3],&flags)) || (flags&~NDP_DELFLG_KNOWN))
            return fail(p,_("Malformed DelFiles entry."));
        int seen=0;
        for(unsigned k=0;k<m->delete_count;k++)
            if(m->deletes[k].dirid==dirid && equal(m->deletes[k].subdir,subdir) && equal(m->deletes[k].name,v[0])) seen=1;
        if(seen) continue;
        if(m->delete_count==NDP_DELETES) return fail(p,_("Too many DelFiles entries."));
        struct ndp_delete *e=&m->deletes[m->delete_count++];
        e->dirid=dirid;e->flags=flags|(p->class_key[0]?NDP_DEST_CLASS_INSTALL:0u);   /* round 28: [ClassInstall32] DelFiles */copy(e->subdir,sizeof(e->subdir),subdir);copy(e->name,sizeof(e->name),v[0]);
    }
    return 0;
}
/* ---- fx-ndis round 30 (round 29 lead decision 2): RenFiles, UpdateInis,
 * UpdateIniFields and Ini2Reg, as SetupAPI and SetupX process an install
 * section (Microsoft "INF RenFiles Directive", "INF UpdateInis Directive",
 * "INF UpdateIniFields Directive", "INF Ini2Reg Directive"; Windows 98
 * Resource Kit appendix C; Wine 10.0 dlls/setupapi/install.c and queue.c).
 * Each entry becomes a v11 setup record (package.h) that the SYSTEM
 * transaction applies, records and rolls back; Ini2Reg becomes registry
 * effects through the REGISTRY participant, as an AddReg line would. ---- */
static dp_fetch ini_reader;static void *ini_reader_ctx;
void dp_set_ini_reader(dp_fetch read,void *ctx) { ini_reader=read;ini_reader_ctx=ctx; }
static int setup_record(struct parser *p,struct document *d,const char *section,unsigned row,uint32_t kind,uint32_t flags,
                        uint32_t dirid,const char *subdir,const char *name,const char *const *field)
{
    char inf[64],sec[96];
    if(copy(inf,sizeof(inf),d->name) || copy(sec,sizeof(sec),section)) return fail(p,_("Install section name too long."));
    struct ndp_setup_view v={.kind=kind,.flags=flags|(p->class_key[0]?NDP_DEST_CLASS_INSTALL:0u),.dirid=dirid,.line=row+1,
                             .inf=inf,.section=sec,.subdir=subdir,.name=name,.fields=NDP_SETUP_FIELDS(kind)};
    size_t bytes=0;
    for(unsigned f=0;f<v.fields;f++) { v.field[f]=field[f];bytes+=strlen(field[f])+1; }
    /* The same entry reached twice (a section several directives or Needs
     * name) is one change, as the file queue holds one operation. */
    for(unsigned i=0;i<p->build.setup_count;i++) {
        const struct ndp_entry_setup *e=&p->build.setups[i];size_t at=0;int same=e->record.kind==kind && e->record.flags==v.flags &&
            e->record.dirid==dirid && equal(e->record.subdir,subdir) && equal(e->record.name,name) && e->record.bytes==bytes;
        for(unsigned f=0;same && f<v.fields;f++) { same=!strcmp((const char *)e->data+at,field[f]);at+=strlen(field[f])+1; }
        if(same) return 0;
    }
    int r=ndp_build_setup(&p->build,&v);
    return r?build_failed(p,r):0;
}
/* An INI file as Windows opens it: a full path (a DIRID substituted into
 * the field, "%11%\system.ini"; Microsoft: "the directory name should be
 * given as a logical directory identifier"), or a bare name or relative
 * path, which the profile API looks up in the Windows directory (DIRID 10).
 * Recorded as a DelFiles target is: dirid, subdir, name. */
static int ini_target(struct parser *p,const char *text,uint32_t *dirid,char subdir[64],char name[64])
{
    char path[DP_PATH];
    if(copy(path,sizeof(path),text)) return fail(p,_("Malformed INI file name."));
    for(char *c=path;*c;c++) if(*c=='/') *c='\\';
    char *rest=path,drive=0;
    if(((path[0]|32)>='a' && (path[0]|32)<='z') && path[1]==':') {
        drive=(char)(path[0]&~32);rest=path+2;
        if(*rest!='\\') return fail(p,_("Malformed INI file name."));
        rest++;
    } else if(path[0]=='\\') return fail(p,_("Malformed INI file name."));
    char *leaf=strrchr(rest,'\\'),*dir="";
    if(leaf) { *leaf++=0;dir=rest; } else leaf=rest;
    if(!ndp_long_name(leaf) || copy(name,64,leaf) || (*dir && !ndp_long_relative(dir))) return fail(p,_("Malformed INI file name."));
    if(!drive) { *dirid=10;return copy(subdir,64,dir)?fail(p,_("Malformed INI file name.")):0; }
    *dirid=NDP_DIRID_ABSOLUTE;
    if(drive=='C') return copy(subdir,64,dir)?fail(p,_("Malformed INI file name.")):0;
    if(snprintf(subdir,64,"%c:%s%s",drive,*dir?"\\":"",dir)>=64) return fail(p,_("Malformed INI file name."));
    return 0;
}
static int renfiles(struct parser *p,struct document *d,const char *section)
{
    INF_SCRATCH();if(!scratch) return fail(p,_("Not enough memory for INF parser."));
    if(*section=='@') return fail(p,_("Malformed RenFiles entry."));
    int absent=empty_section(p,d,section); if(absent) return absent<0?absent:0;
    uint32_t dirid;char subdir[64];
    if(destination(p,d,section,&dirid,subdir)) return -EINVAL;
    for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,section)) {
        char *v[8];if(row_text(d,i,scratch->a)) return -EINVAL;
        /* new-file-name,old-file-name (Microsoft INF RenFiles). */
        int n=fields(d,scratch->a,scratch->a,v,8);
        if(n!=2 || !ndp_long_name(v[0]) || !ndp_long_name(v[1]) || equal(v[0],v[1])) return fail(p,_("Malformed RenFiles entry."));
        const char *field[1]={v[1]};
        if(setup_record(p,d,section,i,NDP_SETUP_RENAME,0,dirid,subdir,v[0],field)) return -EINVAL;
    }
    return 0;
}
static int updateinis(struct parser *p,struct document *d,const char *section)
{
    INF_SCRATCH();if(!scratch) return fail(p,_("Not enough memory for INF parser."));
    int absent=empty_section(p,d,section); if(absent) return absent<0?absent:0;
    for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,section)) {
        char *v[8];if(row_text(d,i,scratch->a)) return -EINVAL;
        /* ini-file, ini-section, [old-ini-entry], [new-ini-entry], [flags] */
        int n=fields(d,scratch->a,scratch->a,v,8);uint32_t flags=0,dirid;char subdir[64],name[64];
        if(n<2 || n>5 || (n>4 && *v[4] && number(v[4],&flags)) || flags>3) return fail(p,_("Malformed UpdateInis entry."));
        const char *field[3]={v[1],n>2?v[2]:"",n>3?v[3]:""};
        if(!*v[1] || strlen(v[1])>=96 || (!*field[1] && !*field[2]) || (flags>=2 && (!*field[1] || !*field[2])))
            return fail(p,_("Malformed UpdateInis entry."));
        if(ini_target(p,v[0],&dirid,subdir,name) || setup_record(p,d,section,i,NDP_SETUP_INI,flags,dirid,subdir,name,field)) return -EINVAL;
    }
    return 0;
}
static int updateinifields(struct parser *p,struct document *d,const char *section)
{
    INF_SCRATCH();if(!scratch) return fail(p,_("Not enough memory for INF parser."));
    int absent=empty_section(p,d,section); if(absent) return absent<0?absent:0;
    for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,section)) {
        char *v[8];if(row_text(d,i,scratch->a)) return -EINVAL;
        /* ini-file, ini-section, profile-name, [old-field], [new-field], [flags] */
        int n=fields(d,scratch->a,scratch->a,v,8);uint32_t flags=0,dirid;char subdir[64],name[64];
        if(n<3 || n>6 || (n>5 && *v[5] && number(v[5],&flags)) || flags>3) return fail(p,_("Malformed UpdateIniFields entry."));
        const char *field[4]={v[1],v[2],n>3?v[3]:"",n>4?v[4]:""};
        if(!*v[1] || strlen(v[1])>=96 || !*v[2] || (!*field[2] && !*field[3])) return fail(p,_("Malformed UpdateIniFields entry."));
        if(ini_target(p,v[0],&dirid,subdir,name) || setup_record(p,d,section,i,NDP_SETUP_INI_FIELDS,flags,dirid,subdir,name,field))
            return -EINVAL;
    }
    return 0;
}
/* The entries of one INI section, as GetPrivateProfileSection lists them:
 * key=value lines (no '=': the key alone, an empty value), comments and
 * blank lines skipped, the first section of that name. */
static char *ini_next_line(char *at,char *end,char **line)
{
    *line=at;while(at<end && *at!='\n' && *at!='\r') at++;
    char *stop=at;
    while(at<end && (*at=='\r' || *at=='\n')) at++;
    *stop=0;return at;
}
static int ini2reg(struct parser *p,struct document *d,const char *section,const char *view)
{
    INF_SCRATCH();if(!scratch) return fail(p,_("Not enough memory for INF parser."));
    int absent=empty_section(p,d,section); if(absent) return absent<0?absent:0;
    for(unsigned row=0;row<d->count;row++) if(equal(d->rows[row].section,section)) {
        char *v[8];if(row_text(d,row,scratch->a)) return -EINVAL;
        /* ini-file, ini-section, [ini-key], reg-root, subkey[, flags] */
        int n=fields(d,scratch->a,scratch->a,v,8);uint32_t flags=0,dirid;char subdir[64],name[64],path[NDP_MEDIA+8];
        if(n<5 || n>6 || (n>5 && *v[5] && number(v[5],&flags)) || flags>3 || !*v[1] || strlen(v[1])>=96 ||
           (!equal(v[3],"HKR") && !global_root(v[3]))) return fail(p,_("Malformed Ini2Reg entry.")); /* l10n-ignore: registry root */
        if(ini_target(p,v[0],&dirid,subdir,name)) return -EINVAL;
        if(ndp_destination_win32(&p->plan->manifest,dirid,subdir,name,path,sizeof(path))) return fail(p,_("Malformed INI file name."));
        /* The INI as it is on this machine when the INF is read (Windows 98
         * SetupX moves win.ini lines, winver.inf [SUIni2RegSec]); none, or
         * no such section: nothing to move. */
        uint8_t *text=NULL;size_t bytes=0;
        int e=ini_reader?ini_reader(ini_reader_ctx,path,&text,&bytes):-ENOENT;
        if(e==-ENOENT) continue;
        if(e) { free(text);return fail(p,_("The INI file of an Ini2Reg entry could not be read.")); }
        char *buffer=malloc(bytes+1);
        if(!buffer) { free(text);p->oom=1;return -ENOMEM; }
        memcpy(buffer,text,bytes);buffer[bytes]=0;free(text);
        char *at=buffer,*end=buffer+bytes,*line;int in=0,r=0,moved=0;
        while(!r && at<end) {
            at=ini_next_line(at,end,&line);
            char *t=trim(line);
            if(!*t || *t==';') continue;
            if(*t=='[') {
                char *close=strchr(t,']');
                if(in) break;                                    /* the first section of that name only */
                if(close) { *close=0;in=equal(trim(t+1),v[1]); }
                continue;
            }
            if(!in) continue;
            char *eq=strchr(t,'='),*value="";
            if(eq) { *eq=0;value=trim(eq+1); }
            char *key=trim(t);
            if(!*key || (*v[2] && !equal(key,v[2]))) continue;
            /* Bit 1 clear: "If the specified subkey already exists ... do not
             * transfer"; recorded as FLG_ADDREG_NOCLOBBER, so an existing
             * value is kept. Bit 1 set: replaced. REG_SZ, as SetupX writes
             * profile strings. */
            char *values[5]={v[3],v[4],key,(flags&2)?"0":"2",value};
            r=addreg_row(p,d,section,row,view,values,5);
            /* Bit 0: the line leaves the INI once it is in the registry. */
            if(!r && (flags&1)) {
                char old[160];
                if(snprintf(old,sizeof(old),"%s=",key)>=(int)sizeof(old)) r=fail(p,_("Malformed Ini2Reg entry."));
                else { const char *field[3]={v[1],old,""};r=setup_record(p,d,section,row,NDP_SETUP_INI,0,dirid,subdir,name,field); }
            }
            moved++;
            if(*v[2]) break;
        }
        free(buffer);
        if(r) return -EINVAL;
        (void)moved;
    }
    return 0;
}
static int bitreg(struct parser *p,struct document *d,const char *section,const char *view)
{
    INF_SCRATCH();if(!scratch) return fail(p,_("Not enough memory for INF parser."));
    int absent=empty_section(p,d,section); if(absent) return absent<0?absent:0;
    for(unsigned row=0;row<d->count;row++) if(equal(d->rows[row].section,section)) {
        char *v[7];if(row_text(d,row,scratch->a)) return -EINVAL;
        int n=fields(d,scratch->a,scratch->a,v,7);uint32_t flags,mask,index;
        if(n!=6 || number(v[3],&flags) || (flags&~0x4001u) || !*v[4] || !*v[5] ||
           number(v[4],&mask) || mask>255 || number(v[5],&index) || index>255)
            return fail(p,_("Invalid BitReg flags, mask or byte index."));
        uint8_t bits[2];struct ndp_entry item={.type=NDP_BINARY,.bytes=2,.data=bits};
        if(copy(item.key,sizeof(item.key),v[1]) || (*v[1] && !ndp_registry_path(v[1])) ||
           copy(item.name,sizeof(item.name),v[2])) return fail(p,_("Invalid BitReg registry path or name."));
        item.data[0]=(uint8_t)mask;item.data[1]=(uint8_t)index;
        /* Round 28 (lead decision 2): HKR of [ClassInstall32] is the class
         * key, as for its AddReg. */
        if(p->class_key[0] && equal(v[0],"HKR")) {
            if(snprintf(item.key,sizeof(item.key),"%s%s%s",p->class_key,*v[1]?"\\":"",v[1])>=(int)sizeof(item.key))
                return fail(p,_("Invalid BitReg registry path or name."));
            if(declared_effect(p,d,section,row,NDP_HKLM,NDP_REG_BITS,flags&NDP_REG_SETBITS,&item)) return -EINVAL;
            continue;
        }
        if(!equal(v[0],"HKR")) {
            if(declared_effect(p,d,section,row,global_root(v[0]),NDP_REG_BITS,flags&NDP_REG_SETBITS,&item)) return -EINVAL;
            continue;
        }
        if(snprintf(item.key,sizeof(item.key),"%s%s",view,v[1])>=(int)sizeof(item.key) ||
           equal(v[2],"UpperFilters") || equal(v[2],"LowerFilters") || equal(v[2],"CoInstallers32"))
            return fail(p,_("Unsafe BitReg private path or helper registration."));
        struct ndp_build *b=&p->build;
        for(unsigned i=0;i<b->count;i++) {
            struct ndp_entry *value=&b->values[i];
            if(value->type==NDP_PRIVATE_KEY || !ciuki_ndis_ansi_compare(value->key,item.key,0) ||
               !ciuki_ndis_ansi_compare(value->name,item.name,0)) continue;
            if(value->type!=NDP_BINARY || index>=value->bytes) return fail(p,_("BitReg target type or byte index is invalid."));
            value->data[index]=flags&NDP_REG_SETBITS?(uint8_t)(value->data[index]|mask):(uint8_t)(value->data[index]&~mask);
            break;
        }
    }
    return 0;
}
/* DelService=ServiceName[,[flags][,[EventLogType][,EventName]]] (Microsoft
 * INF DelService directive). Wine's SetupInstallServicesFromInfSectionExW runs
 * every AddService line of a Services section before its DelService lines,
 * reads flags with base-0 SetupGetIntField, treats an absent service as
 * success and acts only on SPSVCINST_STOPSERVICE; Microsoft documents only
 * 0x4 (DELETEEVENTLOGENTRY) and 0x200 (STOPSERVICE). Round 9 contract (4): a
 * package deletes or stops only a service it owns. The only owned service is
 * the package's associated miniport service. Its previous version for this
 * adapter is retired by the (disabled-first) replacement itself, together with
 * its private service/eventlog views. A name owned by another package or by the
 * system is never deleted or stopped, so these declarations add no mutation.
 * Deleting this package's own new service would leave nothing to start, so
 * parse_language refuses that combination. */
static int delservice(struct parser *p,char **v,int n)
{
    uint32_t flags=0;
    if(n<1 || n>4 || !ndp_component(v[0]) || (n>1 && number(v[1],&flags)) ||
       (n>2 && *v[2] && !equal(v[2],"System") && !equal(v[2],"Security") && !equal(v[2],"Application")) || /* l10n-ignore: INF keywords */
       (n>3 && *v[3] && !ndp_component(v[3]))) return fail(p,_("Malformed DelService directive."));
    for(unsigned i=0;i<p->deleted_count;i++) if(equal(p->deleted[i],v[0])) return 0;
    if(p->deleted_count==DP_DELETED_SERVICES) return fail(p,_("Too many DelService directives."));
    copy(p->deleted[p->deleted_count++],sizeof(p->deleted[0]),v[0]);
    /* Round 10 decision 1 (v5): recorded for the SYSTEM transaction, which
     * applies it to another installed package's service as SetupAPI does. */
    struct ndp_manifest *m=&p->plan->manifest;
    struct ndp_service_delete *e=&m->service_deletes[m->service_delete_count++];
    e->flags=flags;copy(e->name,sizeof(e->name),v[0]);
    if(n>2) copy(e->event_type,sizeof(e->event_type),v[2]);
    if(n>3) copy(e->event_name,sizeof(e->event_name),v[3]);
    return 0;
}
static int walk(struct parser *,struct document *,const char *,const char *,int);
static int logconfig(struct parser *,struct document *,char *);   /* fx-ndis round 33 (agent E) */
static int service(struct parser *p,struct document *d,char **v,int n)
{
    struct ndp_manifest *m=&p->plan->manifest; uint32_t flags;
    /* Round 30: a protocol's service is not a device's function driver:
     * its AddService need not carry SPSVCINST_ASSOCSERVICE (ANSP2KXP.INF:
     * "AddService = iANSProtocol, 0, ..."); Ndi\\Service names it. Round
     * 32: the same for a client's or a service's own service. */
    int protocol=p->nettrans;
    if((n!=3 && n!=4) || number(v[1],&flags) || (protocol?(flags&~3u)!=0:flags!=2) || !ndp_component(v[0]) || m->service[0]) return fail(p,_("Exactly one associated miniport service is required."));
    copy(m->service,sizeof(m->service),v[0]);
    char binary[192],type[32]; uint32_t t;
    if(expanded_value(d,v[2],"ServiceType",type,sizeof(type)) || number(type,&t) || t!=1 ||
       expanded_value_with(d,v[2],"ServiceBinary",binary,sizeof(binary),0) || !prefix(binary,"%12%\\") || !ndp_component(binary+5)) return fail(p,_("Service must be an NT kernel .sys in DIRID 12."));
    const char *ext=strrchr(binary,'.'); if(!ext || !equal(ext,".sys")) return fail(p,_("Service binary is not a .sys file."));
    int index=-1;
    for(unsigned i=0;i<m->file_count;i++) if(equal(m->files[i].name,binary+5)) index=(int)i;
    if(index<0) { if(copyfile(p,d,binary+5,binary+5,12,"",0)) return -EINVAL; index=(int)m->file_count-1; }
    m->binary=(uint32_t)index;
    if(walk(p,d,v[2],"service/",2)) return -EINVAL;
    /* Optional event-log HKR metadata stays private; Ciuki's native event
     * recorder handles NdisWriteErrorLogEntry, without an NT global hive. */
    return n==4 && *v[3]?walk(p,d,v[3],"eventlog/",3):0;
}
static int walk(struct parser *p,struct document *d,const char *section,const char *view,int mode)
{
    INF_SCRATCH();if(!scratch) return fail(p,_("Not enough memory for INF parser."));

    char identity[128]; if(snprintf(identity,sizeof(identity),"%s:%s",d->name,section)>=(int)sizeof(identity)) return fail(p,_("Dependency name too long."));
    if(p->depth==16) return fail(p,_("INF dependency depth exceeded."));
    for(unsigned i=0;i<p->depth;i++) if(equal(p->stack[i],identity)) return fail(p,_("Include/Needs dependency cycle."));
    if(!has_section(d,section)) return fail(p,_("Unresolved Needs or install section."));
    copy(p->stack[p->depth++],128,identity);
    struct document *included[DP_DOCS]; unsigned includes=0; int needs=0;
    /* Load Includes before Needs regardless of textual order. */
    for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,section)) {
        char *line=scratch->a; if(row_text(d,i,line)) return -EINVAL;
        char *eq=strchr(line,'='); if(!eq) return fail(p,_("Malformed install directive.")); *eq++=0;
        if(equal(trim(line),"Include")) { /* l10n-ignore: INF keywords */
            char *text=scratch->b; char **v=scratch->v;   /* round 15: as many as the line holds */
            int n=fields(d,eq,text,v,scratch->fields); if(n<1) return fail(p,_("Malformed Include list."));
            for(int j=0;j<n;j++) { if(includes==DP_DOCS) return fail(p,_("Too many Include dependencies.")); included[includes]=load(p,v[j]); if(!included[includes++]) return -EINVAL; }
        }
    }
    /* SetupAPI applies dependencies, deletions, additions, then BitReg. A DelReg
     * appearing after AddReg in the INF must not erase the new defaults. A
     * Services section's DelService lines follow all of its AddService lines. */
    /* Round 30: Ini2Reg before the registry sections, as SetupAPI's
     * SPINST_INI2REG precedes SPINST_REGISTRY (Wine 10.0 install.c). */
    for(unsigned phase=0;phase<6;phase++)
    for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,section)) {
        char *line=scratch->a,*text=scratch->b; if(row_text(d,i,line)) return -EINVAL;
        char *eq=strchr(line,'='); if(!eq) return fail(p,_("Malformed install directive.")); *eq++=0;
        char *key=trim(line);
        if(equal(key,"Include")) continue; /* l10n-ignore: INF keywords */
        unsigned operation=equal(key,"Needs")?0u:equal(key,"Ini2Reg")?1u:equal(key,"DelReg")?2u:equal(key,"BitReg")?4u: /* l10n-ignore: INF keywords */
                           equal(key,"DelService")?5u:3u; /* l10n-ignore: INF keywords */
        if(operation!=phase) continue;
        char **v=scratch->v; int n=fields(d,trim(eq),text,v,scratch->fields); if(n<1) return fail(p,_("Malformed directive list."));
        if(equal(key,"Needs")) { /* l10n-ignore: INF keywords */
            needs=1;
            for(int j=0;j<n;j++) {
                struct document *owner=NULL;
                if(has_section(d,v[j])) owner=d;
                for(unsigned k=0;k<includes;k++) if(has_section(included[k],v[j])) { if(owner && owner!=included[k]) return fail(p,_("Ambiguous Include/Needs section.")); owner=included[k]; }
                if(!owner) return fail(p,_("Unresolved or cyclic Include/Needs dependency."));
                /* Round 17: the needed section's own reason (walk names a
                 * cycle, depth or missing section itself). */
                if(walk(p,owner,v[j],view,mode)) return -EINVAL;
            }
        } else if(equal(key,"DelReg") && mode!=1) { /* l10n-ignore: INF keywords */
            for(int j=0;j<n;j++) if(delreg(p,d,v[j],view)) return -EINVAL;
        } else if(equal(key,"CopyFiles") && mode==0) {
            for(int j=0;j<n;j++) if(copyfiles(p,d,v[j])) return -EINVAL;
        } else if(equal(key,"DelFiles") && mode==0) { /* l10n-ignore: INF keywords */
            for(int j=0;j<n;j++) if(delfiles(p,d,v[j])) return -EINVAL;
        } else if(equal(key,"LogConfig") && mode==0) { /* l10n-ignore: INF keywords */
            for(int j=0;j<n;j++) if(logconfig(p,d,v[j])) return -EINVAL;
        } else if(equal(key,"RenFiles") && mode==0) { /* l10n-ignore: INF keywords */
            for(int j=0;j<n;j++) if(renfiles(p,d,v[j])) return -EINVAL;
        } else if(equal(key,"UpdateInis") && mode==0) { /* l10n-ignore: INF keywords */
            for(int j=0;j<n;j++) if(updateinis(p,d,v[j])) return -EINVAL;
        } else if(equal(key,"UpdateIniFields") && mode==0) { /* l10n-ignore: INF keywords */
            for(int j=0;j<n;j++) if(updateinifields(p,d,v[j])) return -EINVAL;
        } else if(equal(key,"Ini2Reg") && mode==0) { /* l10n-ignore: INF keywords */
            for(int j=0;j<n;j++) if(ini2reg(p,d,v[j],view)) return -EINVAL;
        } else if(equal(key,"AddReg") && mode!=1) {
            for(int j=0;j<n;j++) if(addreg(p,d,v[j],view)) return -EINVAL;
        } else if(equal(key,"BitReg") && mode!=1) {
            for(int j=0;j<n;j++) if(bitreg(p,d,v[j],view)) return -EINVAL;
        } else if(equal(key,"AddService") && mode==1) {
            if(service(p,d,v,n)) return -EINVAL;
        } else if(equal(key,"DelService") && mode==1) { /* l10n-ignore: INF keywords */
            if(delservice(p,v,n)) return -EINVAL;
        } else if(mode==2 && (equal(key,"ServiceBinary") || equal(key,"ServiceType") || equal(key,"StartType") || equal(key,"ErrorControl") || equal(key,"DisplayName") || equal(key,"LoadOrderGroup") ||
                              equal(key,"Description"))) { /* l10n-ignore: INF keywords */
            /* Metadata only; it never controls the host's lifecycle. Round
             * 30: Description, the service's description string (Microsoft
             * "INF AddService Directive"; ANSP2KXP.INF). */
        } else if(mode==0 && (equal(key,"SyssetupPnPFlags") || equal(key,"DeviceID") || equal(key,"MaxInstance"))) { /* l10n-ignore: INF keywords */
            /* Vendor/system setup metadata, not a file/registry directive.
             * IRDASMC.INF carries these in its undecorated DDInstall.
             * SetupInstallFromInfSection executes the named SPINST effects;
             * it does not dispatch arbitrary DDInstall keys as helpers
             * (Wine 10.0 setupapi/install.c). The device ID and instance
             * already come from the selected Configuration Manager node. */
        } else if(mode==0 && (equal(key,"Characteristics") || equal(key,"BusType"))) { /* l10n-ignore: INF keywords */
            /* Round 26 (lead decision 3): below a bus driver the adapter is its
             * child: NVIDIA's nvenetfd.inf declares NCF_VIRTUAL|NCF_HAS_UI and
             * BusType 1, which Windows' network class installer accepts
             * (NCF_* from netcfgx.h; BusType an INTERFACE_TYPE, 0-15). */
            uint32_t number_value; if(n!=1 || number(v[0],&number_value)) return fail(p,_("Only physical PCI Ethernet adapters are eligible."));
            /* Round 30: a component's own characteristics (a NetTrans or a
             * virtual Net component; checked once its class is known). */
            if(p->component) { if(equal(key,"Characteristics")) p->characteristics=number_value; } /* l10n-ignore: INF keywords */
            else if(
                (p->child_hardware?(equal(key,"Characteristics")?((number_value&~0x80u)!=1 && (number_value&~0x80u)!=4):number_value>15): /* l10n-ignore: INF keywords */
                 (equal(key,"Characteristics") ? (number_value!=4 && number_value!=0x84) : number_value!=5))) return fail(p,_("Only physical PCI Ethernet adapters are eligible.")); /* l10n-ignore: INF keywords */
        } else if(mode==0 && equal(key,"DriverVer")) { /* l10n-ignore: INF keywords */
            /* Microsoft INF DriverVer: "DriverVer directives in the DDInstall
             * sections are more specific and take precedence over the global
             * DriverVer directive in the Version section". Only the selected
             * DDInstall section itself sets the package's version. */
            struct ndp_manifest *m=&p->plan->manifest;char version[sizeof(m->driver_version)];
            if(n<1 || n>2 || !*v[0] || snprintf(version,sizeof(version),"%s%s%s",v[0],n>1?",":"",n>1?v[1]:"")>=(int)sizeof(version))
                return fail(p,_("Missing or oversized driver metadata."));
            if(p->depth==1 && equal(section,m->install)) copy(m->driver_version,sizeof(m->driver_version),version);
        } else if(mode==0 && (equal(key,"Port1DeviceNumber") || equal(key,"Port1FunctionNumber"))) { /* l10n-ignore: INF keywords */
            /* Microsoft "DDInstall Section in a Network INF File": the first
             * port's PCI device (0-31) or function (0-7) number of a
             * multiport adapter, shown in Connection Properties; it has no
             * registry or driver effect. */
            uint32_t number_value;
            if(n!=1 || number(v[0],&number_value) || number_value>(equal(key,"Port1DeviceNumber")?31u:7u)) /* l10n-ignore: INF keywords */
                return fail(p,_("Invalid multiport adapter port number."));
        } else return fail(p,_("Unsupported install directive; helpers and arbitrary services are prohibited."));
    }
    if(includes && !needs) return fail(p,_("Include without Needs is not an install permission."));
    p->depth--; return 0;
}
/* fx-ndis round 33 (agent E, lead decision 6): an install section's
 * LogConfig directive (Microsoft "INF LogConfig directive"; Windows 98
 * Resource Kit appendix C "[Logical Configuration] Sections": "For each
 * entry, Setup builds binary logical configuration records and adds these
 * to the driver section of the registry"). Each named section is checked
 * with the Configuration Manager's own rules (src/kernel/ndis/isa_cm.c) and
 * recorded in the driver key as HKR\LogConfig\<NNNN>, a multi-string of its
 * "Key=Value" lines in INF order (the text of the records, not Windows'
 * binary layout); the kernel's CM reads them for a non-PnP device. A PnP
 * device's bus requirements win, as on Windows ("the LogConfig directive
 * under a DDInstall section is ignored for PnP devices"). */
static int logconfig(struct parser *p,struct document *d,char *name)
{
    name=trim(name);
    if(!*name || !has_section(d,name)) return fail(p,_("Unresolved LogConfig section."));
    struct ndp_build *b=&p->build;unsigned index=0;
    for(unsigned i=0;i<b->count;i++)
        if(b->values[i].type!=NDP_PRIVATE_KEY && ciuki_ndis_ansi_compare(b->values[i].key,"adapter/LogConfig",0)) index++; /* l10n-ignore: registry key names */
    if(index>=NDIS_CM_CONFIGS) return fail(p,_("Too many LogConfig sections."));
    static struct ndis_cm_requirements check;
    bool checked=ndis_cm_requirements_init && ndis_cm_config_begin && ndis_cm_config_line;
    if(checked) { ndis_cm_requirements_init(&check);ndis_cm_config_begin(&check); }
    uint8_t *data=p->combined;uint32_t at=0;
    for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,name)) {
        const char *row=d->rows[i].text,*eq=strchr(row,'=');
        if(!eq) continue;                                     /* a stray line, ignored as Windows ignores it */
        char key[32],value[512];size_t kn=(size_t)(eq-row);
        if(kn>=sizeof(key) || strlen(eq+1)>=sizeof(value)) return fail(p,_("Malformed LogConfig entry."));
        memcpy(key,row,kn);key[kn]=0;strcpy(value,eq+1);
        char *k=trim(key),*v=trim(value);const char *why=0;
        if(checked && !ndis_cm_config_line(&check,k,v,&why)) return fail(p,_("Malformed LogConfig entry."));
        if(why && !strcmp(why,"logconfig-key-ignored")) continue;
        size_t line=strlen(k)+1+strlen(v)+1;
        if(at+line+1>NDP_VALUE_MAX) return fail(p,_("Malformed LogConfig entry."));
        at+=(uint32_t)snprintf((char *)data+at,NDP_VALUE_MAX-at,"%s=%s",k,v)+1u;
    }
    if(!at) return fail(p,_("Malformed LogConfig entry."));
    data[at++]=0;
    char number[8];snprintf(number,sizeof(number),"%04u",index);
    int e=ndp_build_put(b,b->count,"adapter/LogConfig",number,NDP_MULTI_STRING,data,at); /* l10n-ignore: registry key names */
    return e?build_failed(p,e):0;
}
static struct ndp_entry *find_param(struct ndp_build *b,const char *key,const char *name)
{
    for(unsigned i=0;i<b->count;i++) {
        struct ndp_entry *item=&b->values[i];
        if(item->type!=NDP_PRIVATE_KEY && ciuki_ndis_ansi_compare(item->key,key,0) && ciuki_ndis_ansi_compare(item->name,name,0)) return item;
    }
    return NULL;
}
/* fx-ndis round 16: Windows 98 NDIS loading. The Win9x install's AddReg
 * writes the adapter's driver key HKR,,DevLoader,,*ndis and HKR,,DeviceVxDs,,
 * <miniport> (Realtek Netrtlx.inf [rtl8139.id.reg]; Windows 98 DDK "Network
 * Driver INF" layout); the device loader NDIS.VXD loads that file as the
 * adapter's miniport. A PE miniport (.sys, the NDIS 3.1-5 binary format
 * Windows 98 shares with NT) runs in the isolated host like an NT one, so
 * the package's service is named after it (NT's AddService name: the
 * miniport's service key). Round 33: an LE VxD (.vxd/.386) is read from the
 * media and checked as the host would load it (win9x_vxd). */
/* fx-ndis round 33: a Windows 98 adapter driver that is an LE VxD. The
 * Windows 98 Resource Kit ("Overview of Network Adapters"): miniports are
 * .sys files, binary-compatible with Windows NT; "other drivers have .vxd
 * extensions" and, before NDIS 3.1, implement the whole MAC themselves (all
 * 41 adapter VxDs of the Windows 98 SE media call NdisRegisterMac). The VxD
 * installs when every service it reaches is one the isolated host serves
 * (src/kernel/ndis/vxd.h vxd_check, the same decision the kernel's loader
 * makes); otherwise the refusal names its kind and first missing service.
 * Weak: a host-test binary built without le.c/vxd.c/exports.c keeps the
 * plain refusal. */
#pragma weak vxd_check
#pragma weak ndis_exports
#pragma weak ndis_export_find
static void *vxd_take(void *ctx,uint32_t bytes) { (void)ctx;return malloc(bytes?bytes:1); }
static void vxd_give(void *ctx,void *block,uint32_t bytes) { (void)ctx;(void)bytes;free(block); }
static int vxd_served_here(void *ctx,const char *module,const char *symbol)
{
    (void)ctx;size_t count;const struct ndis_export *table=ndis_exports(&count);
    const struct ndis_export *e=ndis_export_find(table,count,module,symbol,NDIS_NO_ORDINAL);
    return e && e->implemented && e->kind==NDIS_FUNCTION;
}
static int win9x_vxd(struct parser *p,const char *name,int index)
{
    struct dp_plan *plan=p->plan;
    if(!vxd_check || !ndis_exports || !ndis_export_find || index<0)
        return fail(p,_("Windows 98 VxD (LE) miniports are not supported yet."));
    uint8_t *data=NULL;size_t size=0;
    int e=p->fetch(p->ctx,plan->source[index],&data,&size);
    if(e && plan->cabinet[index][0]) { free(data);data=NULL;e=p->fetch(p->ctx,plan->cabinet[index],&data,&size); }
    if(e || !data || !size || size>LE_IMAGE_MAX) {
        free(data);
        if(e==-ENOMEM) { p->oom=1;return -ENOMEM; }
        snprintf(p->reason,160,_("The Windows 98 VxD (LE) network driver %.60s could not be read from the media."),name);
        return -EINVAL;
    }
    const struct vxd_allocator heap={0,vxd_take,vxd_give};
    struct vxd_census census;const char *why=NULL;
    int ok=vxd_check(data,(uint32_t)size,vxd_served_here,NULL,&heap,&census,&why);
    free(data);
    if(!ok) {
        if(why && !strcmp(why,"vxd-memory")) { p->oom=1;return -ENOMEM; }
        snprintf(p->reason,160,_("%.60s is not a Windows 98 VxD (LE) driver CiukiOS can read (%.40s)."),name,why?why:"?");
        return -EINVAL;
    }
    if(!census.missing) return 0;
    const struct vxd_missing *first=&census.first[0];
    char service[48];
    if(first->name) snprintf(service,sizeof(service),"%.40s",first->name);
    else snprintf(service,sizeof(service),"%04X:%04X",first->device,first->service);
    if(census.ndis_mac)
        snprintf(p->reason,160,_("%.40s is an NDIS 3 full MAC driver (VxD) and requires %u unimplemented VxD services, first %.40s."),
                 name,census.missing,service);
    else snprintf(p->reason,160,_("%.40s (VxD) needs %u VxD services CiukiOS does not provide, first %.40s."),name,census.missing,service);
    return -EINVAL;
}
static int win9x_miniport(struct parser *p)
{
    struct ndp_manifest *m=&p->plan->manifest;
    const struct ndp_entry *loader=find_param(&p->build,"adapter/","DevLoader"); /* l10n-ignore: registry value names */
    const struct ndp_entry *vxds=find_param(&p->build,"adapter/","DeviceVxDs"); /* l10n-ignore: registry value names */
    if(!loader || !vxds || loader->type!=NDP_STRING || vxds->type!=NDP_STRING || !loader->bytes || !vxds->bytes ||
       loader->data[loader->bytes-1] || vxds->data[vxds->bytes-1] || !equal((const char *)loader->data,"*ndis")) /* l10n-ignore: INF keywords */
        return fail(p,_("No explicit NT install section, and no Windows 98 NDIS miniport (DevLoader *ndis, DeviceVxDs)."));
    char file[64];
    if(copy(file,sizeof(file),(const char *)vxds->data)) return fail(p,_("Windows 98 NDIS miniport name too long."));
    char *name=trim(file);
    if(strchr(name,',') || !ndp_component(name)) return fail(p,_("Windows 98 NDIS install must name exactly one miniport file."));
    const char *ext=strrchr(name,'.');
    int index=-1;
    for(unsigned i=0;i<m->file_count;i++) if(equal(ndp_destination_name(m,i),name)) index=(int)i;
    if(ext && (equal(ext,".vxd") || equal(ext,".386"))) { int e=win9x_vxd(p,name,index);if(e) return e; }
    else if(!ext || !equal(ext,".sys")) return fail(p,_("Service binary is not a .sys file."));
    if(index<0) return fail(p,_("The Windows 98 NDIS miniport is not copied by the package."));
    size_t stem=(size_t)(ext-name);
    if(stem>=sizeof(m->service)) return fail(p,_("Windows 98 NDIS miniport name too long."));
    memcpy(m->service,name,stem);m->service[stem]=0;
    if(!ndp_component(m->service)) return fail(p,_("Windows 98 NDIS miniport name too long."));
    m->binary=(uint32_t)index;
    return 0;
}
/* fx-ndis round 17: the Windows 9x network class installer (NETDI) runs
 * the install section the adapter key's Ndi\Install default value names
 * (Windows 95 DDK "Network INF Files": HKR,Ndi\Install,,,"section"; "the
 * Install section is executed when the Network Control Panel (or Setup)
 * saves all changes"). 30 of the pack's Windows 4 network INFs set
 * DevLoader/DeviceVxDs there (Linksys WMP54GSa.inf [BCM43XX.ndi.install]),
 * so it runs, into the same adapter key, before the miniport is read. */
static int ndi_install(struct parser *p,struct document *d)
{
    const struct ndp_entry *v=find_param(&p->build,"adapter/Ndi\\Install",""); /* l10n-ignore: registry key names */
    /* fx-ndis round 33 (agent E): Windows 98's own network INFs name one
     * install section per driver type (netnovel.inf [ne2000.ndi.reg]:
     * HKR,Ndi\Install,ndis3,,"ne2000.ndis3", and ndis2, odi); the adapter's
     * Driver Type tab offers "Enhanced mode (32 bit and 16 bit) NDIS
     * driver", "Real mode (16 bit) NDIS driver" and "Real mode (16 bit) ODI
     * driver" (Resource Kit ch. 15, "Specifying the Driver Type"), the
     * enhanced-mode NDIS 3 one being the protected-mode miniport. Without a
     * default install value, that ndis3 section runs. A named section the
     * INF does not define is skipped: Realtek's Windows 98/ME Netrtlx.inf
     * names "rtl139.ndis5" without defining it, copies Rtnic.sys from its
     * install section and installs on Windows 98. */
    bool named=false;
    if(!v && (v=find_param(&p->build,"adapter/Ndi\\Install","ndis3"))) named=true; /* l10n-ignore: registry key names */
    if(!v) return 0;
    if(named && v->type==NDP_STRING && v->bytes && !v->data[v->bytes-1]) {
        char probe[96];
        if(!copy(probe,sizeof(probe),(const char *)v->data) && !has_section(d,trim(probe))) return 0;
    }
    char section[96];
    if(v->type!=NDP_STRING || !v->bytes || v->data[v->bytes-1] || copy(section,sizeof(section),(const char *)v->data) || !*trim(section))
        return fail(p,_("Invalid Windows 98 network install section (Ndi\\Install)."));
    if(!has_section(d,trim(section))) return fail(p,_("Unresolved Needs or install section."));
    return walk(p,d,trim(section),"adapter/",0);
}
static int valid_label(const char *s)
{
    /* Selection already bounded the full model/provider fields. Preserve
     * their punctuation, accents and length; never silently rewrite them. */
    if(!*s) return 0;
    for(const unsigned char *p=(const unsigned char *)s;*p;p++) if(*p<32 || *p==127) return 0;
    return 1;
}
static void free_text(char **s) { free(*s); }
static int defaults(struct parser *p)
{
    struct ndp_build *m=&p->build; unsigned count=m->count;
    char *text __attribute__((cleanup(free_text)))=malloc(NDP_VALUE_MAX);
    if(!text) { p->oom=1;return -ENOMEM; }
    for(unsigned i=0;i<count;i++) {
        /* parameter() below may move the array: copy the record first. */
        struct ndp_entry item=m->values[i];
        if(item.bytes) memcpy(text,item.data,item.bytes);
        item.data=(uint8_t *)text;
        const char *stem="adapter/Ndi\\Params\\";
        if(!prefix(item.key,stem) || !equal(item.name,"default")) continue;
        const char *name=item.key+strlen(stem); if(!ndp_component(name) || item.type!=NDP_STRING) return fail(p,_("Invalid Ndi parameter default."));
        /* A default is written only when the adapter key has no value of
         * that name; the INF's own value stands otherwise and its default
         * is never read (3Com W9X90XBC.INF: AddReg HKR,,SWCblDet,,"0" with
         * an enum default "Off" that names no enumeration entry). */
        if(find_param(m,"adapter/",name)) continue;
        struct ndp_entry *type=find_param(m,item.key,"type"); if(!type || type->type!=NDP_STRING) return fail(p,_("Ndi default has no string type."));
        char numeric_text[16];char *v[]={"HKR","",(char *)name,"0",(char *)item.data};
        const char *kind=(const char *)type->data;
        if(equal(kind,"int") || equal(kind,"long") || equal(kind,"word") || equal(kind,"dword")) {
            int signed_value=equal(kind,"int") || equal(kind,"long");
            struct ndp_entry *base=find_param(m,item.key,"base");
            int hex=base && base->type==NDP_STRING && equal((char *)base->data,"16");
            if(base && (base->type!=NDP_STRING || (!hex && !equal((char *)base->data,"10")))) return fail(p,_("Invalid Ndi parameter base."));
            int64_t number_value,domain_low=signed_value?INT32_MIN:0;
            int64_t domain_high=signed_value?INT32_MAX:equal(kind,"word")?UINT16_MAX:UINT32_MAX;
            if(ndi_number_base(v[4],signed_value,hex,&number_value)) return fail(p,_("Invalid integer default."));
            int64_t low=domain_low,high=domain_high,step=1;
            struct ndp_entry *min=find_param(m,item.key,"min"),*max=find_param(m,item.key,"max"),*interval=find_param(m,item.key,"step");
            if((min && (min->type!=NDP_STRING || ndi_number_base((char *)min->data,signed_value,hex,&low))) ||
               (max && (max->type!=NDP_STRING || ndi_number_base((char *)max->data,signed_value,hex,&high))) ||
               low<domain_low || high>domain_high) return fail(p,_("Invalid integer bounds."));
            if(low>high || number_value<low || number_value>high) return fail(p,_("Integer default outside declared range."));
            if(interval && (interval->type!=NDP_STRING || ndi_number_base((char *)interval->data,0,hex,&step) || !step || !min)) return fail(p,_("Invalid integer step."));
            if((number_value-low)%step) return fail(p,_("Integer default does not match declared step."));
            snprintf(numeric_text,sizeof(numeric_text),"%u",(uint32_t)number_value);
            v[3]="65537";v[4]=numeric_text;
        } else if(equal((char *)type->data,"enum")) {
            char key[128]; if(snprintf(key,sizeof(key),"%s\\enum",item.key)>=(int)sizeof(key) || !find_param(m,key,v[4])) return fail(p,_("Default is absent from Ndi enumeration."));
        } else if(equal(kind,"edit")) {
            struct ndp_entry *optional=find_param(m,item.key,"optional");
            if(!item.data[0] && optional && optional->type==NDP_STRING && equal((char *)optional->data,"1")) continue;
        } else return fail(p,_("Unsupported Ndi default type."));
        if(parameter(p,"adapter/",v,5)) return -EINVAL;
    }
    return 0;
}
/* fx-ndis round 13 (lead decision 1): the selected DDInstall section's
 * .CoInstallers section, processed before DDInstall itself as SetupAPI
 * registers device co-installers (DIF_REGISTER_COINSTALLERS) before
 * DIF_INSTALLDEVICE. Its AddReg/DelReg/BitReg write the driver key (HKR,
 * the private adapter view) and global roots, CopyFiles/DelFiles are
 * ordinary file effects, Include/Needs as for any install section. */
static int coinstallers(struct parser *p,struct document *d)
{
    struct ndp_manifest *m=&p->plan->manifest;char section[128];
    if(snprintf(section,sizeof(section),"%s.CoInstallers",m->install)>=(int)sizeof(section)) return fail(p,_("Install section name too long."));
    if(!has_section(d,section)) return 0;
    p->coinstallers=1;int e=walk(p,d,section,"adapter/",0);p->coinstallers=0;
    return e;
}
/* fx-ndis round 31 (lead decision 3, Intel ANS stage (c)): a NetTrans
 * component's notify object. "If a component has a notify object, the INF
 * file for that component must add ... ClsID ... ComponentDll" to its Ndi
 * key, and ComponentDll "must specify the complete path to the DLL if the
 * DLL is not in the Windows\System32 directory" (Microsoft "Adding Registry
 * Values for a Notify Object"); Net components have none (they use
 * co-installers). The DLL becomes the package's helper with the entry
 * DllGetClassObject (the in-process server's class object, Microsoft
 * "Loading the Notify Object DLL and Class Object"), run by ndhelper.exe's
 * notify verb inside the install capture, as co-installers are. The same
 * page requires the INF to copy the DLL; an INF that leaves it to the
 * vendor's own setup program (Intel's ANSP2KXP.INF: PRONtObj.dll, copied by
 * the PROSet installer) gets it from the INF's folder, copied to the system
 * directory as that program copies it.
 *
 * fx-ndis round 32 (lead decision 1, driver rule 2: copy the vendor's
 * working sequence): this copy is the step of Intel's PROSet II setup it
 * replaces. ANSP2KXP.INF (Revision 7, (c) 1999-2004) names ComponentDll
 * "PRONtObj.dll" (lines 63 and 118 of the pack's Driver/D copy) but its
 * CopyFiles sections copy only ianswxp.sys/iansw2k.sys and iansmsg.dll to
 * DIRID 12 (its [iANSProtocol.ndi.CopyFiles.*] and [DestinationDirs]),
 * and its [SourceDisksFiles] does not list the DLL; PRONtObj.dll's own
 * version resource reads ProductName "Intel(R) PROSet II", Comments
 * "Configures and tests Intel(R) Virtual Network adapters." and names
 * PROSETP.CPL/PROSETP.DLL, the PROSet package that installs it beside them
 * in the system directory (the bare ComponentDll name is resolved there,
 * Microsoft "Adding Registry Values for a Notify Object"). The pack holds
 * the DLL next to the INF (Driver/D/PRONtObj.dll) with PROSet's
 * uninstaller (PROUnstl.exe) but not the PROSet setup itself. */
static int notify_object(struct parser *p)
{
    struct dp_plan *plan=p->plan;struct ndp_manifest *m=&plan->manifest;
    /* Round 32: protocols, clients and services alike ("Notify Objects
     * for Network Components": "network protocols, clients and services"). */
    if(!p->component || !p->nettrans) return 0;
    const struct ndp_entry *clsid=NULL,*dll=NULL;
    for(unsigned i=0;i<p->build.count;i++) {
        const struct ndp_entry *e=&p->build.values[i];
        if(e->type!=NDP_STRING || !equal(e->key,"adapter/Ndi")) continue; /* l10n-ignore: INF keywords */
        if(equal(e->name,"ClsID")) clsid=e; /* l10n-ignore: INF keywords */
        else if(equal(e->name,"ComponentDll")) dll=e; /* l10n-ignore: INF keywords */
    }
    if(!clsid && !dll) return 0;
    if(!clsid || !dll || !dll->bytes || dll->data[dll->bytes-1] || clsid->bytes!=39 || clsid->data[38])
        return fail(p,_("The protocol's notify object needs both Ndi ClsID and ComponentDll."));
    const char *text=(const char *)clsid->data;
    for(unsigned i=0;i<38;i++) {
        char c=text[i];int dash=i==9 || i==14 || i==19 || i==24;
        if(i==0?c!='{':i==37?c!='}':dash?c!='-':!((c>='0' && c<='9') || (c>='a' && c<='f') || (c>='A' && c<='F')))
            return fail(p,_("The protocol's notify object ClsID is not a GUID."));
    }
    /* The system directory's own name or a bare file name (%11%\name
     * expands to the former). */
    const char *name=(const char *)dll->data,*slash=strrchr(name,'\\');
    if(slash) {
        char system[DP_PATH];
        if(ndp_destination_win32(m,11,"",slash+1,system,sizeof(system)) || !equal(system,name))
            return fail(p,_("The protocol's notify object is outside the system directory."));
        name=slash+1;
    }
    if(!ndp_long_name(name) || !ndp_component(name)) return fail(p,_("Unsafe destination file name."));
    int found=-1;
    for(unsigned i=0;i<m->file_count;i++)
        if(m->destinations[i].dirid==11 && !m->destinations[i].subdir[0] && equal(ndp_destination_name(m,i),name)) found=(int)i;
    if(found<0) {
        found=add_file(p,name,name,1);
        if(found<0) return -EINVAL;
        if(m->destinations[found].dirid) return fail(p,_("A file is copied to two destinations or with conflicting flags."));
        m->destinations[found].dirid=11;m->destinations[found].flags=0;m->destinations[found].subdir[0]=0;
        p->notify_companion=1;
    }
    for(unsigned k=0;k<p->helper_count;k++) if(equal(p->helper_file[k],name)) return fail(p,_("Dependency basename collision."));
    if(p->helper_count==NDP_HELPERS) return fail(p,_("Too many device co-installers."));
    copy(p->helper_file[p->helper_count],64,name);copy(p->helper_entry[p->helper_count],64,NDP_NOTIFY_ENTRY);
    p->helper_phase[p->helper_count++]=NDP_HELPER_REGISTERED;
    return 0;
}
/* Each CoInstallers32 entry names a file the package copies to the system
 * directory (DIRID 11): "All co-installer files must be copied into the
 * %SystemRoot%\system32 directory" (Microsoft INF DDInstall.CoInstallers
 * section); SetupAPI loads it from there (Wine call_coinstallers:
 * LOAD_LIBRARY_SEARCH_SYSTEM32), so an entry naming anything else is the
 * ERROR_INVALID_COINSTALLER Windows reports. */
static int helpers(struct parser *p)
{
    struct ndp_manifest *m=&p->plan->manifest;
    for(unsigned k=0;k<p->helper_count;k++) {
        int found=-1;
        for(unsigned i=0;i<m->file_count;i++)
            if(m->destinations[i].dirid==11 && !m->destinations[i].subdir[0] && equal(ndp_destination_name(m,i),p->helper_file[k])) found=(int)i;
        if(found<0 || (uint32_t)found==m->binary) return fail(p,_("A co-installer DLL is not copied to the system directory by the package."));
        /* Round 14: without a DDInstall CoInstallers32 line the registered
         * value stays in the driver key for every later request. */
        uint32_t phase=p->helper_phase[k];
        if(!p->installed_set && (phase&NDP_HELPER_REGISTERED)) phase|=NDP_HELPER_INSTALLED;
        p->build.helper_phases|=phase<<(2*m->helper_count);
        m->helpers[m->helper_count].file=(uint32_t)found;copy(m->helpers[m->helper_count].entry,64,p->helper_entry[k]);m->helper_count++;
    }
    return 0;
}
/* fx-ndis round 27 (lead decision 5): the setup class of the INF
 * (Microsoft "INF Version Section": Class names the device setup class,
 * ClassGuid its GUID, which SetupAPI uses when both are present; a
 * Windows 95-style INF may give only Class, whose GUID Setup looks up by
 * name, as SetupDiClassGuidsFromName does). A Net package is the Net class
 * {4D36E972-E325-11CE-BFC1-08002BE10318}; another ClassGuid with Class=Net
 * puts the device in another class, so it is no Net package. A bus package
 * records its INF's class: its ClassGuid, or System's GUID for a
 * System-class INF that names none. */
static int guid_text(const char *in,char out[NDP_CLASS_GUID])
{
    memset(out,0,NDP_CLASS_GUID);
    if(strlen(in)!=38) return -1;
    for(unsigned i=0;i<38;i++) {
        char c=in[i];
        if(c>='a' && c<='f') c=(char)(c-32);
        out[i]=c;
    }
    return ndp_class_guid_valid(out)?0:-1;
}
static int inf_class(struct parser *p,struct document *d,const char *class_name,int net,struct ndp_manifest *m)
{
    char guid[96];int has_guid=!expanded_value(d,"Version","ClassGUID",guid,sizeof(guid)); /* l10n-ignore: INF keywords */
    memset(m->class_name,0,sizeof(m->class_name));memset(m->class_guid,0,sizeof(m->class_guid));
    /* Round 30 (stage (b)): the network protocol class (ANSP2KXP.INF).
     * Round 32: the client and service classes too (devguid.h). */
    if(p->nettrans) {
        static const char *const names[]={NDP_NETTRANS_CLASS,NDP_NETCLIENT_CLASS,NDP_NETSERVICE_CLASS};
        static const char *const guids[]={NDP_NETTRANS_CLASS_GUID,NDP_NETCLIENT_CLASS_GUID,NDP_NETSERVICE_CLASS_GUID};
        const unsigned k=(unsigned)p->nettrans-1u;
        if(has_guid && (guid_text(guid,m->class_guid) || strcmp(m->class_guid,guids[k])))
            return fail(p,_("Invalid setup class name or GUID."));
        memset(m->class_guid,0,sizeof(m->class_guid));
        memcpy(m->class_name,names[k],strlen(names[k])+1);
        memcpy(m->class_guid,guids[k],strlen(guids[k])+1);
        return 0;
    }
    if(net) {
        if(equal(class_name,NDP_IRDA_CLASS)) {
            if(has_guid && (guid_text(guid,m->class_guid) || strcmp(m->class_guid,NDP_IRDA_CLASS_GUID)))
                return fail(p,_("Invalid setup class name or GUID."));
            memcpy(m->class_name,NDP_IRDA_CLASS,sizeof(NDP_IRDA_CLASS));
            memcpy(m->class_guid,NDP_IRDA_CLASS_GUID,sizeof(NDP_IRDA_CLASS_GUID));return 0;
        }
        if(has_guid && (guid_text(guid,m->class_guid) || strcmp(m->class_guid,NDP_NET_CLASS_GUID)))
            return fail(p,_("Only Net-class packages with an explicit NT installation are eligible."));
        ndp_set_net_class(m);return 0;
    }
    if(strlen(class_name)>=sizeof(m->class_name)) return fail(p,_("Invalid setup class name or GUID."));
    memcpy(m->class_name,class_name,strlen(class_name));
    if(!has_guid) {
        if(!equal(class_name,"System")) return fail(p,_("Invalid setup class name or GUID.")); /* l10n-ignore: INF keywords */
        snprintf(guid,sizeof(guid),"%s","{4D36E97D-E325-11CE-BFC1-08002BE10318}");
    }
    if(guid_text(guid,m->class_guid) || !ndp_class_name_valid(m->class_name)) return fail(p,_("Invalid setup class name or GUID."));
    /* fx-ndis round 32: the class GUID names the class (SetupDiGetINFClass
     * returns it; devguid.h fixes the system classes' GUIDs): System is
     * {4D36E97D-...}, and a network class's GUID is never a bus driver's
     * class (now that a bus INF may install on a child row). */
    static const char *const network[]={NDP_NET_CLASS_GUID,NDP_NETTRANS_CLASS_GUID,NDP_NETCLIENT_CLASS_GUID,NDP_NETSERVICE_CLASS_GUID,NDP_IRDA_CLASS_GUID};
    if(equal(class_name,"System") && strcmp(m->class_guid,"{4D36E97D-E325-11CE-BFC1-08002BE10318}")) /* l10n-ignore: INF keywords */
        return fail(p,_("Invalid setup class name or GUID."));
    for(unsigned i=0;i<sizeof(network)/sizeof(network[0]);i++)
        if(!strcmp(m->class_guid,network[i])) return fail(p,_("Invalid setup class name or GUID."));
    return 0;
}
/* fx-ndis round 27 (lead decision 1): the INF's [ClassInstall32] section,
 * as SetupDiInstallClass processes it (Wine 10.0 dlls/setupapi/devinst.c
 * CreateClassKey and SetupDiInstallClassW): the class key
 * HKLM\System\CurrentControlSet\Control\Class\{ClassGUID} with its
 * "Class" value set to the INF's class name, then the section's AddReg and
 * DelReg with HKR naming that key (deletions first, as SetupAPI applies an
 * install section). The decorated section is preferred (".NTx86", ".NT",
 * then the undecorated one: Microsoft "INF ClassInstall32 Section").
 * "The system processes a ClassInstall32 section only if a class is not
 * already installed": the effects are declared with NDP_REG_CLASS_INSTALL
 * and the REGISTRY participant applies them only when the class key does
 * not exist, as unowned changes (Windows keeps a class after its devices
 * are removed). Round 28 (lead decision 2): BitReg (after AddReg, as an
 * install section), CopyFiles and DelFiles (NDP_DEST_CLASS_INSTALL: applied
 * by the SYSTEM transaction under the same condition, never owned).
 * Round 30 (round 29 lead decision 2): RenFiles, UpdateInis and
 * UpdateIniFields likewise (the Resource Kit's [ClassInstall] section lists
 * them; Microsoft's ClassInstall32 section also Ini2Reg, whose HKR is the
 * class key), Ini2Reg before the registry sections (SPINST_INI2REG before
 * SPINST_REGISTRY). */
static const char *class_install_section(const struct document *d)
{
    static const char *const names[]={"ClassInstall32.NTx86","ClassInstall32.NT","ClassInstall32"}; /* l10n-ignore: INF keywords */
    for(unsigned i=0;i<3;i++) if(has_section(d,names[i])) return names[i];
    return NULL;
}
static int class_install(struct parser *p,struct document *d,const char *class_name)
{
    struct ndp_manifest *m=&p->plan->manifest;
    const char *section=class_install_section(d);
    if(!section || !m->class_guid[0]) return 0;
    INF_SCRATCH();if(!scratch) return fail(p,_("Not enough memory for INF parser."));
    snprintf(p->class_key,sizeof(p->class_key),"System\\CurrentControlSet\\Control\\Class\\%s",m->class_guid); /* l10n-ignore: registry path */
    struct ndp_entry item={0};item.data=p->value;
    copy(item.key,sizeof(item.key),p->class_key);copy(item.name,sizeof(item.name),"Class"); /* l10n-ignore: registry value */
    item.type=NDP_STRING;item.bytes=(uint32_t)strlen(class_name)+1;memcpy(item.data,class_name,item.bytes);
    int r=declared_effect(p,d,section,0,NDP_HKLM,NDP_REG_SET,0,&item);
    /* Round 28 (lead decision 2): SetupAPI's order within the section:
     * DelReg, AddReg, then BitReg (as walk applies an install section);
     * round 30: files, INI changes and Ini2Reg first (phase 0). */
    for(unsigned phase=0;!r && phase<4;phase++)
    for(unsigned i=0;!r && i<d->count;i++) if(equal(d->rows[i].section,section)) {
        char *line=scratch->a,*text=scratch->b; if(row_text(d,i,line)) { r=-EINVAL;break; }
        char *eq=strchr(line,'='); if(!eq) { r=fail(p,_("Malformed install directive."));break; } *eq++=0;
        char *key=trim(line),**v=scratch->v;
        const unsigned kind=equal(key,"DelReg")?1u:equal(key,"AddReg")?2u:equal(key,"BitReg")?3u: /* l10n-ignore: INF keywords */
                            equal(key,"CopyFiles")?4u:equal(key,"DelFiles")?5u:equal(key,"RenFiles")?6u: /* l10n-ignore: INF keywords */
                            equal(key,"UpdateInis")?7u:equal(key,"UpdateIniFields")?8u:equal(key,"Ini2Reg")?9u:0u; /* l10n-ignore: INF keywords */
        if(kind>=4) {
            /* Round 28 (lead decision 2): the section's files (SetupAPI's
             * SPINST_FILES, as Wine's SetupDiInstallClassW installs them),
             * flagged NDP_DEST_CLASS_INSTALL; a CopyFiles=@file names one
             * file for DefaultDestDir. */
            if(phase) continue;
            int n=fields(d,trim(eq),text,v,scratch->fields); if(n<1) { r=fail(p,_("Malformed directive list."));break; }
            for(int j=0;!r && j<n;j++)
                r=kind==4?copyfiles(p,d,v[j]):kind==5?delfiles(p,d,v[j]):kind==6?renfiles(p,d,v[j]):
                  kind==7?updateinis(p,d,v[j]):kind==8?updateinifields(p,d,v[j]):ini2reg(p,d,v[j],"");
            continue;
        }
        if(!kind) {
            if(phase) continue;
            char why[160];snprintf(why,sizeof(why),_("The INF's class installation uses %s, which CiukiOS does not apply."),key);
            r=fail(p,why);break;
        }
        if(kind!=phase) continue;
        int n=fields(d,trim(eq),text,v,scratch->fields); if(n<1) { r=fail(p,_("Malformed directive list."));break; }
        for(int j=0;!r && j<n;j++) r=kind==1?delreg(p,d,v[j],""):kind==2?addreg(p,d,v[j],""):bitreg(p,d,v[j],"");
    }
    p->class_key[0]=0;
    return r?-EINVAL:0;
}
/* Round 30 (stage (b)): a component's install as Windows' network class
 * installers accept it. A virtual Net component declares NCF_VIRTUAL and no
 * NCF_PHYSICAL (Microsoft "Installing an Intermediate Driver": the virtual
 * miniport's INF "must specify NCF_VIRTUAL"); a protocol names its service
 * in Ndi\\Service (Microsoft "Adding Service-Related Values to the Ndi
 * Key") and that service is the one its Services section adds; both name
 * their binding interfaces (Ndi\\Interfaces UpperRange and LowerRange,
 * "Specifying Binding Interfaces"). */
/* fx-ndis round 32: a Windows 4 network component INF without an NT install
 * (Windows 98 SE netcli.inf, netservr.inf, nettrans.inf, ndscli.inf): its
 * Windows 98 install loads virtual device drivers, named by the DeviceVxDs
 * value of its driver key or the StaticVxD value of a Services\VxD key
 * (Windows 98 Resource Kit, "Windows 98 INF Files": the AddReg entries of
 * the Ndi\Install section the model's Ndi key names; Windows 98 SE
 * netcli.inf [VREDIR.AddReg] "HKR,,DeviceVxDs,,vredir.vxd"). CiukiOS does not
 * load VxDs (the LE VxD loader is a carried item), so the refusal names the
 * driver. The sections are read as Windows 98's SetupX reads them: the
 * model's install section, its AddReg sections, the install section an
 * "HKR,Ndi\Install" value names, and theirs (at most 24 sections). */
static void win9x_component(struct parser *p,struct document *d)
{
    INF_SCRATCH();if(!scratch) return;
    enum { MAX_SECTIONS=24 };
    char queue[MAX_SECTIONS][96],vxd[96]="",copied[96]="";unsigned count=0;
    const struct ndp_manifest *m=&p->plan->manifest;
    char *line=malloc(d->line);
    if(!line) { *d->oom=1;return; }
    if(copy(queue[count],sizeof(queue[0]),m->install)) { free(line);return; }
    count++;
    for(unsigned at=0;at<count && !vxd[0];at++) {
        for(unsigned i=0;i<d->count && !vxd[0];i++) {
            if(!equal(d->rows[i].section,queue[at]) || row_text(d,i,scratch->a)) continue;
            char *parts[16],*eq=strchr(scratch->a,'=');
            if(eq) {
                /* A directive: AddReg lists the sections to read. */
                *eq=0;char *key=trim(scratch->a);
                /* A VxD the install copies names the driver when no value
                 * does (nettrans.inf MSTCP: its DeviceVxDs is written by
                 * its NdiInstaller DLL, mstcp.dll, not by an AddReg entry). */
                if(equal(key,"CopyFiles") && !copied[0]) { /* l10n-ignore: INF keywords */
                    int n=fields(d,eq+1,scratch->b,parts,16);
                    for(int k=0;k<n && !copied[0];k++) {
                        if(*parts[k]=='@') { const char *x=strrchr(parts[k],'.');if(x && (equal(x,".vxd") || equal(x,".386"))) (void)copy(copied,sizeof(copied),parts[k]+1);continue; }
                        for(unsigned r=0;r<d->count && !copied[0];r++) {
                            if(!equal(d->rows[r].section,parts[k]) || oversized(d,d->rows[r].text) || ansi_text(d,d->rows[r].text,line,d->line)) continue;
                            char *comma=strchr(line,',');if(comma) *comma=0;
                            char *name=trim(line);const char *x=strrchr(name,'.');
                            if(x && (equal(x,".vxd") || equal(x,".386"))) (void)copy(copied,sizeof(copied),name);
                        }
                    }
                    continue;
                }
                if(!equal(key,"AddReg")) continue; /* l10n-ignore: INF keywords */
                int n=fields(d,eq+1,scratch->b,parts,16);
                for(int k=0;k<n && count<MAX_SECTIONS;k++) {
                    int seen=0;for(unsigned q=0;q<count;q++) if(equal(queue[q],parts[k])) seen=1;
                    if(!seen && *parts[k] && !copy(queue[count],sizeof(queue[0]),parts[k])) count++;
                }
                continue;
            }
            /* An AddReg entry: root, subkey, value name, flags, value. */
            int n=fields(d,scratch->a,scratch->b,parts,16);
            if(n<5) continue;
            if(equal(parts[1],"Ndi\\Install") && !*parts[2] && *parts[4] && count<MAX_SECTIONS) { /* l10n-ignore: INF keywords */
                int seen=0;for(unsigned q=0;q<count;q++) if(equal(queue[q],parts[4])) seen=1;
                if(!seen && !copy(queue[count],sizeof(queue[0]),parts[4])) count++;
            } else if((equal(parts[2],"DeviceVxDs") || equal(parts[2],"StaticVxD")) && *parts[4]) /* l10n-ignore: INF keywords */
                (void)copy(vxd,sizeof(vxd),parts[4]);
        }
    }
    free(line);
    if(!vxd[0] && copied[0]) memcpy(vxd,copied,sizeof(vxd));
    if(!vxd[0]) return;
    /* DeviceVxDs may list several, comma-separated: the first names it. */
    char *comma=strchr(vxd,',');if(comma) *comma=0;
    snprintf(p->reason,160,_("%.60s is a Windows 98 network component: its driver %.40s is a virtual device driver (VxD), which CiukiOS does not load."),
             m->name[0]?m->name:m->hardware_id,trim(vxd));
}
static int component_check(struct parser *p,const struct ndp_manifest *m)
{
    char upper[256],lower[256],service[64]="";
    if(m->tail.kind==NDP_KIND_VIRTUAL && (!(p->characteristics&NDP_NCF_VIRTUAL) || (p->characteristics&NDP_NCF_PHYSICAL)))
        return fail(p,_("A Net component without a device must be virtual (NCF_VIRTUAL)."));
    if(!ndp_interface_range(m,1,upper,sizeof(upper)) || !ndp_interface_range(m,0,lower,sizeof(lower)))
        return fail(p,_("The component does not name its binding interfaces."));
    if(m->tail.kind==NDP_KIND_PROTOCOL) {
        for(unsigned i=0;i<m->parameter_count;i++) {
            struct ndp_value_view v;
            if(ndp_value_at(m,i,&v) && v.type==NDP_STRING && equal(v.key,"adapter/Ndi") && equal(v.name,"Service") && /* l10n-ignore: INF keywords */
               v.bytes && v.bytes<=sizeof(service) && !v.data[v.bytes-1]) memcpy(service,v.data,v.bytes);
        }
        if(!equal(service,m->service)) return fail(p,_("The component's Ndi Service is not the service its INF adds."));
    }
    return 0;
}
/* fx-ndis round 33 (agent E): dp_parse_root_media's manufacturer, for the
 * one parse it runs (the Control Panel installs one package at a time). */
static const char *root_models;
static int parse_once(struct dp_plan *plan,const char *inf,const struct ndp_device *device,unsigned minor,
                      uint32_t language,const char *media,int force_nt,const char *child_hardware,const char *child_compatible,
                      const char *component,dp_fetch fetch,void *ctx,char reason[160])
{
    if(!plan || !device || !fetch || !reason || minor>2) return -EINVAL;
    memset(plan,0,offsetof(struct dp_plan,tail_room)); reason[0]=0; /* the tail room is written by ndp_build_finish_into */
    struct parser *p=calloc(1,sizeof(*p)); if(!p) { snprintf(reason,160,"%s",_("Not enough memory for INF parser.")); return -ENOMEM; }
    p->plan=plan; p->fetch=fetch; p->ctx=ctx; p->reason=reason;p->force_nt=force_nt;p->dirid_refused=-1;
    p->child_hardware=child_hardware;p->child_compatible=child_compatible;p->component=component;
    p->models_only=root_models;                                       /* round 33 (agent E): dp_parse_root_media */
    struct ndp_manifest *m=&plan->manifest; m->version=NDP_VERSION; m->size=sizeof(*m); m->device=*device;m->language=language;
    int result=-EINVAL; struct document *d=NULL;
    /* Round 17 (lead decision 1): the media folder, recorded for DIRID 1. */
    if(media && (strlen(media)>=sizeof(m->media) || (copy(m->media,sizeof(m->media),media),!ndp_media_valid(m->media)))) {
        memset(m->media,0,sizeof(m->media));fail(p,_("Unsafe or oversized source folder path."));goto done;
    }
    p->value=malloc(NDP_VALUE_MAX);p->combined=malloc(NDP_VALUE_MAX);
    if(!p->value || !p->combined) { p->oom=1;goto done; }
    d=load(p,inf); if(!d) goto done;
    {
        /* The INF basename is descriptive; BDF makes each adapter's package
         * unique. Round 16: named before any string is expanded (DIRID 1). */
        char stem[33]; size_t len=strcspn(inf,"."); if(len>24) len=24; memcpy(stem,inf,len); stem[len]=0;
        /* Round 30: a component has no device; its component ID (lower
         * case, at most 32 characters) names the package instead. */
        if(component) {
            char id[33];size_t n=strlen(component);if(n>32) n=32;
            for(size_t i=0;i<n;i++) id[i]=(char)(component[i]>=0x41 && component[i]<=0x5a?component[i]+32:component[i]);
            id[n]=0;
            static const struct ndp_device none;
            if(!ndp_component_id(component) || memcmp(device,&none,sizeof(none)) ||
               snprintf(m->package,sizeof(m->package),"%s-%s",stem,id)>=(int)sizeof(m->package) || !ndp_component(m->package)) { fail(p,_("Unsafe package directory.")); goto done; }
        } else if(ndp_device_nonpci(device)) {
            /* Round 33 (agent E): a non-PCI device's package is named by its
             * enumerator, node or logical device and card serial number
             * (package.h ndp_device_valid), so two identical ISA cards keep
             * two packages, as each Windows devnode has its own driver key. */
            if(snprintf(m->package,sizeof(m->package),"%s-isa%x-%x-%04x%04x",stem,device->slot,device->function,device->sub_vendor,
                        device->sub_device)>=(int)sizeof(m->package) || !ndp_component(m->package)) { fail(p,_("Unsafe package directory.")); goto done; }
        } else
        if(snprintf(m->package,sizeof(m->package),"%s-%02x-%02x-%x",stem,device->bus,device->slot,device->function)>=(int)sizeof(m->package) || !ndp_component(m->package)) { fail(p,_("Unsafe package directory.")); goto done; }
    }
    /* Round 16: the three signatures SetupAPI opens as a Windows 4 INF
     * (Wine 10.0 dlls/setupapi/parser.c SetupOpenInfFileW: $Chicago$,
     * $Windows NT$, $Windows 95$; Linksys WMP54GSa.inf and Broadcom
     * bcmwl5a.inf: "$Windows 95$ ; Combined Win9x/Win2k inf"). The model
     * and install selection below still requires the NT install section. */
    char class_name[64],signature[64];
    /* fx-ndis round 26 (lead decision 3): besides Net-class packages, the
     * WDM bus driver below a network device: a System-class INF, or one
     * that installs its own setup class ([ClassInstall32]; NVIDIA's
     * nvnetbus.inf, class "NVIDIA Network Bus Enumerator"), NT install
     * only. A child device's package is always Net-class. */
    int net=0;
    if(expanded_value(d,"Version","Class",class_name,sizeof(class_name)) || /* l10n-ignore: INF keywords */
       expanded_value(d,"Version","Signature",signature,sizeof(signature)) || (!equal(signature,"$Windows NT$") && !equal(signature,"$Chicago$") && !equal(signature,"$Windows 95$"))) { fail(p,_("Only Net-class packages with an explicit NT installation are eligible.")); goto done; } /* l10n-ignore: INF keywords */
    net=equal(class_name,"Net") || equal(class_name,NDP_IRDA_CLASS); /* l10n-ignore: INF keywords */
    /* Round 30 (stage (b)): a component without a device is a NetTrans
     * protocol or a virtual Net adapter, NT install only (a Windows 98
     * protocol is a VxD). Round 32: also a NetClient or NetService
     * component, as the network class installer installs all four. */
    if(component) {
        p->nettrans=equal(class_name,"NetTrans")?1:equal(class_name,"NetClient")?2:equal(class_name,"NetService")?3:0; /* l10n-ignore: INF keywords */
        if((!net && !p->nettrans) || equal(class_name,NDP_IRDA_CLASS)) { fail(p,_("Only network protocols, clients, services and virtual Net adapters install without a device."));goto done; }
        p->force_nt=1;
    } else
    /* fx-ndis round 32: a child device's bus driver INF (System class, or
     * its own setup class) installs on that devnode as on a function: the
     * devnode's function driver (agent C's devnode tree; Microsoft "Device
     * Tree": a bus driver's child PDO gets its own FDO, which may itself be
     * a bus driver). */
    if(!net && !equal(class_name,"System") && !class_install_section(d)) { /* l10n-ignore: INF keywords */
        fail(p,_("Only Net-class packages with an explicit NT installation are eligible."));goto done;
    }
    if(!net && !component) { p->bus=1;p->force_nt=1; }
    p->win4=!equal(signature,"$Windows NT$"); /* l10n-ignore: INF keywords */
    /* fx-ndis round 33 (agent E): DriverVer first appeared with Windows 98;
     * Windows 4 INFs, Windows 98's own network INFs included (Windows 98 SE
     * netnovel.inf), may have none and Windows 98 installs them (an empty
     * version is recorded). An NT INF still needs it. */
    char driver_ver_probe[8];int no_driver_ver=p->win4 && lookup(d,"Version","DriverVer",driver_ver_probe,sizeof(driver_ver_probe),0)<0 && /* l10n-ignore: INF keywords */
        !key_present(d,"Version","DriverVer"); /* l10n-ignore: INF keywords */
    if(copy(m->inf,sizeof(m->inf),inf) || expanded_value(d,"Version","Provider",m->provider,sizeof(m->provider)) || /* l10n-ignore: INF keywords */
       (!no_driver_ver && expanded_value(d,"Version","DriverVer",m->driver_version,sizeof(m->driver_version)))) { /* l10n-ignore: INF keywords */
        fail(p,_("Missing or oversized driver metadata."));
        /* Round 32: Windows 98's own component INFs carry no DriverVer
         * (Windows 98 SE netcli.inf, nettrans.inf); the reason that matters
         * is the one their install gives. */
        if(component && p->win4 && select_model(p,d,minor) && !p->nt_alternative && m->install[0]) win9x_component(p,d);
        goto done;
    }
    if(select_model(p,d,minor)) {
        /* Round 32: a Windows 98-only network component names its VxD. */
        if(component && p->win4 && !p->nt_alternative && m->install[0]) win9x_component(p,d);
        goto done;
    }
    if(coinstallers(p,d) || walk(p,d,m->install,"adapter/",0) ||
       (p->win9x?(ndi_install(p,d) || win9x_miniport(p)):walk(p,d,m->services,"service/",1)) || !m->service[0] || defaults(p) || notify_object(p) || helpers(p)) goto done;
    for(unsigned i=0;i<p->deleted_count;i++) if(equal(p->deleted[i],m->service)) {
        fail(p,_("DelService would delete the package's own miniport service."));goto done;
    }
    if(!valid_label(m->name) || !valid_label(m->provider)) { fail(p,_("Invalid display name or provider.")); goto done; }
    /* Another .sys is an ordinary destination file (round 11): only the
     * associated miniport service is ever started. */
    copy(m->reason,sizeof(m->reason),NDP_DISABLED);
    /* Round 27 (lead decisions 1 and 5): the INF's setup class, recorded
     * as the devnode's Class/ClassGUID, and its class installation. */
    if(inf_class(p,d,class_name,net,m) || (p->bus && class_install(p,d,class_name))) goto done;
    /* fx-ndis round 32: a component's driver key holds its Characteristics
     * (REG_DWORD), as the network class installer writes it (ReactOS 0.4.15
     * dll/win32/netcfgx/installer.c InstallNetDevice: "Characteristics"
     * from the DDInstall section): NetCfg and Device Manager read
     * NCF_NOT_USER_REMOVABLE and NCF_HIDDEN there. An INF value of its own
     * stands (none of the pack's does). */
    if(component && !find_param(&p->build,"adapter/","Characteristics")) { /* l10n-ignore: INF keywords */
        char number[16];snprintf(number,sizeof(number),"%u",p->characteristics);
        char *v[]={"HKR","","Characteristics","65537",number}; /* l10n-ignore: INF keywords */
        if(parameter(p,"adapter/",v,5)) goto done;
    }
    /* NDP v8/v9: the values and effects become the record's tail. */
    {
        int e=ndp_build_finish_into(&p->build,m,DP_MANIFEST_CAPACITY);
        if(e) { build_failed(p,e);result=e==-ENOMEM?-ENOMEM:-EINVAL;goto done; }
    }
    /* Round 26: the package's kind (the tail header ndp_build_finish_into wrote). */
    /* Round 32: a bus INF matched on a child row is the bus package of
     * that devnode (NDP_KIND_BUS with the devnode's ID, package.h
     * ndp_child_bus); its folder adds the devnode ID's FNV-1a hash, as
     * each Windows devnode has its own driver key, so the bus packages of
     * two devnodes below one function never share a folder. */
    /* Round 33 (agent E): on a non-PCI device the ID lists are the
     * device's own (dp_parse_nonpci_media) and the package is its miniport;
     * a bus driver INF there is not supported. */
    if(ndp_device_nonpci(device) && (p->bus || component)) { fail(p,_("No model matches the child device's IDs."));goto done; }
    m->tail.kind=component?(p->nettrans?NDP_KIND_PROTOCOL:NDP_KIND_VIRTUAL):p->bus?NDP_KIND_BUS:
                 child_hardware && !ndp_device_nonpci(device)?NDP_KIND_CHILD:NDP_KIND_MINIPORT;
    if((m->tail.kind==NDP_KIND_CHILD || (child_hardware && p->bus)) && !ndp_child_id(m->hardware_id)) { fail(p,_("No model matches the child device's IDs."));goto done; }
    if(child_hardware && p->bus) {
        uint32_t hash=2166136261u;
        for(const char *c=m->hardware_id;*c;c++) { unsigned char x=(unsigned char)*c;if(x>='a' && x<='z') x=(unsigned char)(x-32);hash=(hash^x)*16777619u; }
        size_t n=strlen(m->package);
        if(n+10>=sizeof(m->package) || snprintf(m->package+n,sizeof(m->package)-n,"-%08x",hash)!=9 || !ndp_component(m->package)) {
            fail(p,_("Unsafe package directory."));goto done;
        }
    }
    if(component && component_check(p,m)) goto done;
    result=0;
 done:
    /* Optional INF lookups use the same missing-value return as an allocation
     * failure. An OOM must never become a successful fallback installation. */
    if(p->oversized) { fail(p,_("Oversized or malformed INF line."));result=-EINVAL; }
    if(p->encoding) { fail(p,_("Selected INF text is not lossless in the system ANSI code page."));result=-EINVAL; }
    /* Round 17 (lead decision 4): a string field names a DIRID with no
     * CiukiOS folder; refused with that DIRID, whatever the caller saw. */
    if(p->dirid_refused!=-1) {
        snprintf(reason,160,_("The INF uses directory ID %ld, which has no CiukiOS folder."),p->dirid_refused);result=-EINVAL;
    }
    if(p->oom) { fail(p,_("Not enough memory for INF parser."));result=-ENOMEM; }
    plan->win98=(uint32_t)p->win9x;plan->nt_alternative=(uint32_t)p->nt_alternative;plan->win4=(uint32_t)p->win4;
    for(unsigned i=0;i<p->count;i++) { free(p->docs[i].text);free(p->docs[i].rows); }
    ndp_build_free(&p->build);free(p->value);free(p->combined);
    free(p); return result;
}
/* fx-ndis round 31 (lead decision 3): the models of a component INF of
 * class class_name, as the Network control panel's "Select Network
 * Protocol" / "Select Network adapters" list shows them after Have Disk:
 * each NT model row of the best decoration (the selection
 * dp_parse_component_media makes), its description and first ID (the
 * component ID). Returns the count (at most cap), or -errno with reason. */
int dp_component_models(const char *inf,const char *class_name,unsigned minor,dp_fetch fetch,void *ctx,
                        struct dp_model *out,unsigned cap,char reason[160])
{
    if(!inf || !class_name || !fetch || !reason || (cap && !out) || minor>2) return -EINVAL;
    reason[0]=0;
    /* Only the manifest header is read (load: language, media); the tail
     * room stays untouched zero pages. */
    struct dp_plan *plan=calloc(1,sizeof(*plan));
    struct parser *p=calloc(1,sizeof(*p));
    int result=-EINVAL;unsigned count=0;
    if(!plan || !p) { snprintf(reason,160,"%s",_("Not enough memory for INF parser."));free(plan);free(p);return -ENOMEM; }
    p->plan=plan;p->fetch=fetch;p->ctx=ctx;p->reason=reason;p->force_nt=1;p->dirid_refused=-1;
    plan->manifest.language=0x0409u;
    struct document *d=load(p,inf);
    char cls[64],signature[64];
    if(!d) goto done;
    if(expanded_value(d,"Version","Class",cls,sizeof(cls)) || !equal(cls,class_name) || /* l10n-ignore: INF keywords */
       expanded_value(d,"Version","Signature",signature,sizeof(signature)) || /* l10n-ignore: INF keywords */
       (!equal(signature,"$Windows NT$") && !equal(signature,"$Chicago$") && !equal(signature,"$Windows 95$"))) { result=0;goto done; } /* l10n-ignore: INF signatures */
    {
        INF_SCRATCH();if(!scratch) { fail(p,_("Not enough memory for INF parser."));goto done; }
        for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,"Manufacturer")) { /* l10n-ignore: INF keywords */
            char *line=scratch->a,*expanded=scratch->b,*parts[16];
            const char *entry=strchr(d->rows[i].text,'=');
            if(!entry || oversized(d,entry+1) || ansi_text(d,entry+1,line,d->line)) continue;
            int n=fields(d,line,expanded,parts,16);if(n<1) continue;
            int rank=-1;char section[96]="";
            if(n==1) { rank=0;copy(section,sizeof(section),parts[0]); }
            for(int j=1;j<n;j++) { int r=os_rank(parts[j],minor);if(r>rank) { rank=r;snprintf(section,sizeof(section),"%s.%s",parts[0],parts[j]); } }
            if(rank<0) continue;
            for(unsigned j=0;j<d->count && count<cap;j++) if(equal(d->rows[j].section,section)) {
                char *eq=strchr(d->rows[j].text,'=');
                if(!eq || oversized(d,eq+1) || ansi_text(d,eq+1,line,d->line)) continue;
                int k=fields(d,line,expanded,parts,16);if(k<2 || !ndp_component_id(parts[1])) continue;
                int seen=0;for(unsigned q=0;q<count;q++) if(equal(out[q].id,parts[1])) seen=1;
                if(seen || strlen(parts[1])>=sizeof(out[count].id)) continue;
                copy(out[count].id,sizeof(out[count].id),parts[1]);
                *eq=0;int bad=ansi_text(d,d->rows[j].text,scratch->a,d->line);*eq='=';
                char *label=bad?NULL:trim(scratch->a);
                if(label) unquote(label);
                if(!label || expand(d,label,out[count].name,sizeof(out[count].name))) copy(out[count].name,sizeof(out[count].name),parts[1]);
                count++;
            }
        }
    }
    result=(int)count;
 done:
    if(p->oom) { fail(p,_("Not enough memory for INF parser."));result=-ENOMEM; }
    for(unsigned i=0;i<p->count;i++) { free(p->docs[i].text);free(p->docs[i].rows); }
    free(p);free(plan);
    return result;
}
/* Windows 98 Resource Kit ch. 14: a manual legacy adapter install selects
 * a manufacturer and model, rather than inventing a detected hardware ID. */
int dp_root_models(const char *inf,unsigned minor,dp_fetch fetch,void *ctx,struct dp_root_model **out,char reason[160])
{
    if(!inf || !fetch || !out || !reason || minor>2) return -EINVAL;
    *out=NULL;reason[0]=0;
    struct dp_plan *plan=calloc(1,sizeof(*plan));struct parser *p=calloc(1,sizeof(*p));
    struct dp_root_model *list=NULL;unsigned count=0;int result=-EINVAL;
    if(!plan || !p) { free(plan);free(p);return -ENOMEM; }
    p->plan=plan;p->fetch=fetch;p->ctx=ctx;p->reason=reason;p->dirid_refused=-1;plan->manifest.language=0x0409u;
    struct document *d=load(p,inf);char cls[64],sig[64];
    if(!d) goto done;
    if(expanded_value(d,"Version","Class",cls,sizeof(cls)) || !equal(cls,"Net") || /* l10n-ignore: INF keywords */
       expanded_value(d,"Version","Signature",sig,sizeof(sig))) { result=0;goto done; } /* l10n-ignore: INF keywords */
    int win98=equal(sig,"$Chicago$") || equal(sig,"$Windows 95$"); /* l10n-ignore: INF signatures */
    if(!win98 && !equal(sig,"$Windows NT$")) { result=0;goto done; } /* l10n-ignore: INF signatures */
    {
        INF_SCRATCH();if(!scratch) { result=-ENOMEM;goto done; }
        for(unsigned i=0;i<d->count;i++) if(equal(d->rows[i].section,"Manufacturer")) { /* l10n-ignore: INF keywords */
            char *line=scratch->a,*expanded=scratch->b,*parts[16];
            char *eq=strchr(d->rows[i].text,'=');if(!eq) goto done;
            if(oversized(d,eq+1) || ansi_text(d,eq+1,line,d->line)) goto done;
            int n=fields(d,line,expanded,parts,16);if(n<1) goto done;
            char manufacturer[96],section[96],label[128];
            if(copy(manufacturer,sizeof(manufacturer),parts[0])) goto done;
            int rank=-1;section[0]=0;
            if(n==1 || win98) { rank=0;copy(section,sizeof(section),manufacturer); }
            for(int j=1;j<n && !win98;j++) { int r=os_rank(parts[j],minor);if(r>rank) { rank=r;snprintf(section,sizeof(section),"%s.%s",manufacturer,parts[j]); } }
            if(rank<0) continue;
            *eq=0;int bad=ansi_text(d,d->rows[i].text,line,d->line);*eq='=';
            if(bad) goto done;
            char *raw=trim(line);unquote(raw);if(expand(d,raw,label,sizeof(label))) goto done;
            for(unsigned j=0;j<d->count;j++) if(equal(d->rows[j].section,section)) {
                eq=strchr(d->rows[j].text,'=');if(!eq) goto done;
                if(oversized(d,eq+1) || ansi_text(d,eq+1,line,d->line)) goto done;
                n=fields(d,line,expanded,parts,16);if(n<2) goto done;
                struct dp_root_model row={0};
                if(copy(row.id,sizeof(row.id),parts[1])) goto done;
                copy(row.manufacturer,sizeof(row.manufacturer),manufacturer);copy(row.manufacturer_name,sizeof(row.manufacturer_name),label);
                *eq=0;bad=ansi_text(d,d->rows[j].text,line,d->line);*eq='=';
                if(bad) goto done;
                raw=trim(line);unquote(raw);if(expand(d,raw,row.name,sizeof(row.name))) goto done;
                if(count>=INT32_MAX || (size_t)count+1>SIZE_MAX/sizeof(*list)) { result=-ENOMEM;goto done; }
                void *memory=realloc(list,((size_t)count+1)*sizeof(*list));if(!memory) { result=-ENOMEM;goto done; }
                list=memory;list[count++]=row;
            }
        }
    }
    result=(int)count;*out=list;list=NULL;
 done:
    if(p->oom) result=-ENOMEM;
    if(result<0 && !reason[0]) snprintf(reason,160,"%s",result==-ENOMEM?_("Not enough memory for INF parser."):_("Malformed model row."));
    for(unsigned i=0;i<p->count;i++) { free(p->docs[i].text);free(p->docs[i].rows); }
    free(list);free(p);free(plan);return result;
}
/* Round 17 (lead decision 3): the Windows 98 selection of a Windows 4 INF
 * first; when it fails (an LE VxD miniport, no DevLoader *ndis, no
 * undecorated model or install for the device, ...) the NT selection, as
 * CiukiOS loads both. The reason of a failed NT retry that has no NT
 * install at all is the Windows 98 selection's, which says more. */
static int parse_any(struct dp_plan *plan,const char *inf,const struct ndp_device *device,unsigned minor,
                     uint32_t language,const char *media,unsigned flags,const char *hardware,const char *compatible,
                     const char *component,dp_fetch fetch,void *ctx,char reason[160])
{
    int e=parse_once(plan,inf,device,minor,language,media,(flags&DP_PARSE_NT_ONLY)!=0,hardware,compatible,component,fetch,ctx,reason);
    if(e!=-EINVAL || !plan->win4 || (flags&DP_PARSE_NT_ONLY)) return e;
    char first[160];snprintf(first,sizeof(first),"%s",reason);
    e=parse_once(plan,inf,device,minor,language,media,1,hardware,compatible,component,fetch,ctx,reason);
    if(e==-EINVAL && !plan->nt_alternative) snprintf(reason,160,"%s",first);
    return e;
}
static int parse_child(struct dp_plan *plan,const char *inf,const struct ndp_device *device,unsigned minor,
                       uint32_t language,const char *media,unsigned flags,const char *hardware,const char *compatible,
                       dp_fetch fetch,void *ctx,char reason[160])
{ return parse_any(plan,inf,device,minor,language,media,flags,hardware,compatible,NULL,fetch,ctx,reason); }
/* fx-ndis round 30 (Intel ANS stage (b)): driver_pack.h. */
int dp_parse_component_media(struct dp_plan *plan,const char *inf,const char *component,unsigned minor,uint32_t language,
                             const char *media,unsigned flags,dp_fetch fetch,void *ctx,char reason[160])
{
    static const struct ndp_device none;
    if(!ciuki_ansi_locale_page(language)) {
        if(reason) snprintf(reason,160,"%s",_("Unsupported system locale for INF installation."));
        return -EINVAL;
    }
    if(!ndp_component_id(component)) {
        if(reason) snprintf(reason,160,"%s",_("No model of the INF has that component ID."));
        return -EINVAL;
    }
    return parse_any(plan,inf,&none,minor,language,media,flags|DP_PARSE_NT_ONLY,NULL,NULL,component,fetch,ctx,reason);
}
static int parse_language(struct dp_plan *plan,const char *inf,const struct ndp_device *device,unsigned minor,
                          uint32_t language,const char *media,unsigned flags,dp_fetch fetch,void *ctx,char reason[160])
{ return parse_child(plan,inf,device,minor,language,media,flags,NULL,NULL,fetch,ctx,reason); }
/* A child's ID list is a non-empty multi-sz of valid device IDs, at most
 * NDIS_BUS_ID_BYTES-like bounds (4 KiB). */
static int child_list_valid(const char *list,int required)
{
    if(!list) return !required;
    size_t total=0;unsigned count=0;
    for(const char *at=list;*at;at+=strlen(at)+1,count++) { size_t n=strlen(at);total+=n+1;if(total>4096 || !ndp_child_id(at)) return 0; }
    return count || !required;
}
int dp_parse_child_media(struct dp_plan *plan,const char *inf,const struct ndp_device *device,const char *hardware,const char *compatible,
                         unsigned minor,uint32_t language,const char *media,unsigned flags,dp_fetch fetch,void *ctx,char reason[160])
{
    if(!ciuki_ansi_locale_page(language)) {
        if(reason) snprintf(reason,160,"%s",_("Unsupported system locale for INF installation."));
        return -EINVAL;
    }
    if(!child_list_valid(hardware,1) || !child_list_valid(compatible,0)) {
        if(reason) snprintf(reason,160,"%s",_("No model matches the child device's IDs."));
        return -EINVAL;
    }
    return parse_child(plan,inf,device,minor,language,media,flags,hardware,compatible,fetch,ctx,reason);
}
/* fx-ndis round 33 (agent E, lead decision 6): driver_pack.h. A non-PCI
 * device's IDs: printable, no comma, at most two separators (ISAPNP\X,
 * ACPI\X, *PNPxxxx, ROOT\NET\0000 forms), 4 KiB in all. */
static int nonpci_list_valid(const char *list,int required)
{
    if(!list) return !required;
    size_t total=0;unsigned count=0;
    for(const char *at=list;*at;at+=strlen(at)+1,count++) {
        size_t n=strlen(at);unsigned separators=0;total+=n+1;
        if(total>4096 || n>=200 || at[0]=='\\' || at[n-1]=='\\') return 0;
        for(size_t i=0;i<n;i++) { unsigned char c=(unsigned char)at[i];if(c<0x20 || c>0x7e || c==',') return 0;if(c=='\\') separators++; }
        if(separators>2) return 0;
    }
    return count || !required;
}
int dp_parse_nonpci_media(struct dp_plan *plan,const char *inf,const struct ndp_device *device,const char *hardware,const char *compatible,
                          unsigned minor,uint32_t language,const char *media,unsigned flags,dp_fetch fetch,void *ctx,char reason[160])
{
    if(!ciuki_ansi_locale_page(language)) {
        if(reason) snprintf(reason,160,"%s",_("Unsupported system locale for INF installation."));
        return -EINVAL;
    }
    if(!ndp_device_nonpci(device) || !ndp_device_valid(device) || !nonpci_list_valid(hardware,1) || !nonpci_list_valid(compatible,0)) {
        if(reason) snprintf(reason,160,"%s",_("No model matches the child device's IDs."));
        return -EINVAL;
    }
    return parse_child(plan,inf,device,minor,language,media,flags,hardware,compatible,fetch,ctx,reason);
}
int dp_parse_root_media(struct dp_plan *plan,const char *inf,unsigned instance,const char *model_id,const char *manufacturer,
                        unsigned minor,uint32_t language,const char *media,unsigned flags,dp_fetch fetch,void *ctx,char reason[160])
{
    struct ndis_isa_identity id;uint32_t key[8];struct ndp_device device;
    if(!ndis_isa_root_identity || !ndis_isa_device_key ||                  /* the CM (isa_cm.c) not linked in */
       !manufacturer || !*manufacturer || !ndis_isa_root_identity(&id,model_id,instance) || !ndis_isa_device_key(&id,key)) {
        if(reason) snprintf(reason,160,"%s",_("No model matches the child device's IDs."));
        return -EINVAL;
    }
    memcpy(&device,key,sizeof(device));
    root_models=manufacturer;
    int e=dp_parse_nonpci_media(plan,inf,&device,id.hardware_ids,NULL,minor,language,media,flags,fetch,ctx,reason);
    root_models=NULL;
    return e;
}
int dp_parse_media(struct dp_plan *plan,const char *inf,const struct ndp_device *device,unsigned minor,
                   uint32_t language,const char *media,unsigned flags,dp_fetch fetch,void *ctx,char reason[160])
{
    if(!ciuki_ansi_locale_page(language)) {
        if(reason) snprintf(reason,160,"%s",_("Unsupported system locale for INF installation."));
        return -EINVAL;
    }
    return parse_language(plan,inf,device,minor,language,media,flags,fetch,ctx,reason);
}
int dp_parse_language(struct dp_plan *plan,const char *inf,const struct ndp_device *device,unsigned minor,
                      uint32_t language,dp_fetch fetch,void *ctx,char reason[160])
{ return dp_parse_media(plan,inf,device,minor,language,NULL,0,fetch,ctx,reason); }
int dp_parse(struct dp_plan *plan,const char *inf,const struct ndp_device *device,unsigned minor,dp_fetch fetch,void *ctx,char reason[160])
{ return dp_parse_language(plan,inf,device,minor,0x0409u,fetch,ctx,reason); }

struct staged_inf {
    const struct ndp_manifest *manifest;
    ndp_reader read;
    void *ctx;
};
static int fetch_staged_inf(void *context,const char *name,uint8_t **out,size_t *bytes)
{
    struct staged_inf *s=context;
    *out=NULL;*bytes=0;
    for(unsigned i=0;i<s->manifest->file_count;i++) {
        const struct ndp_file *f=&s->manifest->files[i];
        if(!equal(name,f->name)) continue;
        if(!f->bytes || f->bytes>ndp_file_limit(f->name)) return -EFBIG;
        uint8_t *data=malloc(f->bytes);if(!data) return -ENOMEM;
        size_t at=0;
        while(at<f->bytes) {
            size_t got=0,want=f->bytes-at;
            if(s->read(s->ctx,f->name,(uint32_t)at,data+at,want,&got) || !got || got>want) {
                free(data);return -EIO;
            }
            at+=got;
        }
        uint8_t extra;size_t got=0;
        if(s->read(s->ctx,f->name,f->bytes,&extra,1,&got) || got) { free(data);return -EIO; }
        *out=data;*bytes=at;return 0;
    }
    return -ENOENT;
}
/* fx-ndis round 13: the device instance ID SetupAPI gives the PCI function
 * (Microsoft "Identifiers for PCI Devices", "Instance IDs": the hardware ID
 * with SUBSYS and REV, then a parent-unique part "3&<parent hash>&0&<device
 * and function>"; Windows derives the hash from the parent bridge, CiukiOS
 * from the bus number, so it is stable across boots). The broker's capture
 * view and Device Manager's helper command line use the same text. */
void dp_instance_id(const struct ndp_device *d,char out[96])
{
    uint8_t bus[32];char text[24];
    /* Round 33 (agent E): a non-PCI device's instance path, as its
     * enumerator names it (isa_cm.h): ISAPNP\<card>[_DEV<LDN>]\<serial>,
     * ACPI\<HID>\<node>, BIOS\*<ID>\<node>, ROOT\NET\<instance>. */
    if(ndp_device_nonpci(d)) {
        char id[8]="";unsigned v=d->vendor;
        if(d->vendor<=0x7fff && d->device<=0xffff) {
            id[0]=(char)('A'-1+((v>>10)&31));id[1]=(char)('A'-1+((v>>5)&31));id[2]=(char)('A'-1+(v&31));snprintf(id+3,5,"%04X",d->device);
        }
        if(d->slot==5) { snprintf(out,96,"PCMCIA\\%04X%04X\\%04X",d->sub_vendor,d->sub_device,d->function);return; }
        if(d->slot==1) snprintf(out,96,d->function?"ISAPNP\\%s_DEV%04X\\%04X%04X":"ISAPNP\\%s%.0u\\%04X%04X",id,d->function,d->sub_vendor,d->sub_device);
        else if(d->slot==2) snprintf(out,96,"ACPI\\%s\\%u",id,d->function);
        else if(d->slot==3) snprintf(out,96,"BIOS\\*%s\\%u",id,d->function);
        else snprintf(out,96,"ROOT\\NET\\%04u",d->function);
        return;
    }
    snprintf(text,sizeof(text),"PCI bus %u",d->bus);sha256(text,strlen(text),bus); /* l10n-ignore: hashed instance-ID input */
    snprintf(out,96,"PCI\\VEN_%04X&DEV_%04X&SUBSYS_%04X%04X&REV_%02X\\3&%02X%02X%02X%02X&0&%02X", /* l10n-ignore: PnP device instance ID */
             d->vendor,d->device,d->sub_device,d->sub_vendor,d->revision,bus[0],bus[1],bus[2],bus[3],(d->slot<<3)|d->function);
}
/* fx-ndis round 13/15: the capture record's own integrity (ndis_capture.h,
 * v2): its layout, canonical offsets, zero padding and seal. */
static uint8_t *capture_seal_at(struct ndp_capture *c) { return (uint8_t *)c+c->size-32; }
void dp_capture_seal(struct ndp_capture *c)
{ sha256(c,c->size-32,capture_seal_at(c)); }
static int canonical(const struct ndp_value *v,const uint8_t *pool,uint32_t pool_bytes,uint32_t *at)
{
    if(v->offset!=*at || v->reserved || v->bytes>NDP_VALUE_MAX || ndp_pad4(v->bytes)>pool_bytes-*at) return 0;
    for(uint32_t i=v->bytes;i<ndp_pad4(v->bytes);i++) if(pool[*at+i]) return 0;
    *at+=ndp_pad4(v->bytes);return 1;
}
static int capture_intact(const struct ndp_capture *c)
{
    struct ndc_layout l;uint8_t seal[32];
    if(!c || memcmp(c->magic,"NDC2",4) || c->version!=NDC_VERSION || !ndc_layout(c,&l) ||
       (c->reserved && c->reserved!=NDC_REMOVAL) || c->dif_count>NDC_DIF_MAX || c->pad[0] || c->pad[1]) return 0;
    uint32_t at=0;
    for(unsigned i=0;i<c->effect_count;i++) if(!canonical(&l.effects[i].value,l.effect_pool,c->effect_pool,&at)) return 0;
    if(at!=c->effect_pool) return 0;
    at=0;
    for(unsigned i=0;i<c->private_count;i++) if(l.privates[i].reserved || !canonical(&l.privates[i].value,l.private_pool,c->private_pool,&at)) return 0;
    if(at!=c->private_pool) return 0;
    sha256(c,c->size-32,seal);
    return !memcmp(seal,(const uint8_t *)c+c->size-32,32);
}
const uint8_t *dp_capture_seal_of(const struct ndp_capture *c) { return (const uint8_t *)c+c->size-32; }
/* ---- fx-ndis round 15: the capture record's builder ---- */
int dp_capture_add_private(struct dp_capture_builder *x,uint32_t op,const char *key,const char *name,uint32_t type,
                           const uint8_t *data,uint32_t bytes)
{
    if(!x) return -EINVAL;
    if(x->build.count==x->ops_cap) {
        unsigned cap=x->ops_cap?x->ops_cap*2:64;uint32_t *grown=realloc(x->ops,cap*sizeof(*grown));if(!grown) return -ENOMEM;
        x->ops=grown;x->ops_cap=cap;
    }
    int e=ndp_build_put(&x->build,x->build.count,key,name,type,data,bytes);
    if(!e) x->ops[x->build.count-1]=op;
    return e;
}
int dp_capture_add_effect(struct dp_capture_builder *x,const struct ndp_effect_view *v)
{ return x?ndp_build_effect(&x->build,v):-EINVAL; }
/* fx-ndis round 32: driver_pack.h. */
int dp_capture_carry_effects(struct dp_capture_builder *x,const struct ndp_manifest *installed,const char *inf)
{
    if(!x || !installed || !inf) return -EINVAL;
    for(unsigned i=0;i<installed->effect_count;i++) {
        struct ndp_effect_view v;
        if(!ndp_effect_at(installed,i,&v)) return -EILSEQ;
        if(strcmp(v.section,NDC_SECTION)) continue;
        v.inf=inf;v.line=x->build.effect_count+1;
        if(!ndp_effect_view_valid(&v,NDP_VERSION)) return -EILSEQ;
        int e=ndp_build_effect(&x->build,&v);if(e) return e;
    }
    return 0;
}
void dp_capture_builder_free(struct dp_capture_builder *x)
{ if(x) { ndp_build_free(&x->build);free(x->ops);memset(x,0,sizeof(*x)); } }
static void capture_value(struct ndp_value *out,const struct ndp_entry *e,uint8_t *pool,uint32_t *at)
{
    memcpy(out->key,e->key,sizeof(out->key));memcpy(out->name,e->name,sizeof(out->name));
    out->type=e->type;out->bytes=e->bytes;out->offset=*at;
    if(e->bytes) memcpy(pool+*at,e->data,e->bytes);
    *at+=ndp_pad4(e->bytes);
}
int dp_capture_finish(const struct dp_capture_builder *x,const uint8_t base_seal[32],uint32_t reserved,
                      const struct ndc_dif *dif,unsigned dif_count,struct ndp_capture **out)
{
    if(!x || !base_seal || !out || dif_count>NDC_DIF_MAX || (dif_count && !dif)) return -EINVAL;
    *out=NULL;
    size_t effect_pool=0,private_pool=0;
    for(unsigned i=0;i<x->build.effect_count;i++) effect_pool+=ndp_pad4(x->build.effects[i].value.bytes);
    for(unsigned i=0;i<x->build.count;i++) private_pool+=ndp_pad4(x->build.values[i].bytes);
    size_t total=sizeof(struct ndp_capture)+(size_t)x->build.effect_count*sizeof(struct ndp_effect)+effect_pool+
                 (size_t)x->build.count*sizeof(struct ndc_private)+private_pool+32u;
    if(total>NDP_CAPTURE_MAX) return -E2BIG;
    struct ndp_capture *c=calloc(1,total);if(!c) return -ENOMEM;
    memcpy(c->magic,"NDC2",4);c->version=NDC_VERSION;c->size=(uint32_t)total;memcpy(c->base_seal,base_seal,32);
    c->effect_count=x->build.effect_count;c->private_count=x->build.count;c->dif_count=dif_count;c->reserved=reserved;
    if(dif_count) memcpy(c->dif,dif,dif_count*sizeof(*dif));
    c->effect_pool=(uint32_t)effect_pool;c->private_pool=(uint32_t)private_pool;
    struct ndp_effect *effects=(struct ndp_effect *)(c+1);uint8_t *pool=(uint8_t *)(effects+c->effect_count);uint32_t at=0;
    for(unsigned i=0;i<c->effect_count;i++) {
        const struct ndp_entry_effect *e=&x->build.effects[i];struct ndp_effect *r=&effects[i];
        r->root=e->root;r->operation=e->operation;r->flags=e->flags;r->line=e->line;
        memcpy(r->inf,e->inf,sizeof(r->inf));memcpy(r->section,e->section,sizeof(r->section));
        capture_value(&r->value,&e->value,pool,&at);
    }
    struct ndc_private *privates=(struct ndc_private *)(pool+effect_pool);uint8_t *ppool=(uint8_t *)(privates+c->private_count);at=0;
    for(unsigned i=0;i<c->private_count;i++) { privates[i].op=x->ops[i];capture_value(&privates[i].value,&x->build.values[i],ppool,&at); }
    dp_capture_seal(c);*out=c;return 0;
}
static int private_same(const struct ndp_entry *a,const struct ndp_value_view *b)
{ return ciuki_ndis_ansi_compare(a->key,b->key,0) && ciuki_ndis_ansi_compare(a->name,b->name,0); }
/* Remove the matching entries, keeping order. */
static void private_remove(struct ndp_build *b,const struct ndp_value_view *v,int tree)
{
    size_t len=strlen(v->key);
    for(unsigned i=0;i<b->count;) {
        const struct ndp_entry *item=&b->values[i];
        int match=tree?(ciuki_ndis_ansi_compare(item->key,v->key,1) || (len && v->key[len-1]=='/' && !strncmp(item->key,v->key,len))):
                       item->type!=NDP_PRIVATE_KEY && private_same(item,v);
        if(match) ndp_build_erase(b,i);
        else i++;
    }
}
/* Apply a sealed capture to the INF-only manifest it was prepared for (its
 * seal is the capture's base_seal), in record order: private SET replaces or
 * appends the value, DELETE removes it, KEY records the key, TREE removes
 * the key and everything below; global changes append to the declared
 * effects. The result (NDP v9) carries capture_seal and a new seal. Nothing
 * is written on refusal. */
static int capture_apply(struct ndp_manifest **result,const struct ndp_manifest *base,const struct ndp_capture *c,char reason[160])
{
    static const uint8_t zero[32];
    *result=NULL;
    snprintf(reason,160,"%s",_("The co-installer capture does not belong to this package."));
    if(!capture_intact(c) || c->reserved || !ndp_manifest_valid(base) || base->origin.version || !base->helper_count ||
       memcmp(base->capture_seal,zero,32) || memcmp(base->seal,c->base_seal,32)) return -EILSEQ;
    struct ndp_build b={0};
    int e=ndp_build_load(&b,base);
    for(unsigned i=0;!e && i<c->private_count;i++) {
        uint32_t op;struct ndp_value_view v;
        if(!ndc_private_at(c,i,&op,&v) || !memchr(v.key,0,128) || !memchr(v.name,0,64)) { e=-EILSEQ;break; }
        if(op==NDC_SET) {
            if(v.type==NDP_PRIVATE_KEY || !ndp_value_valid(v.type,v.data,v.bytes)) { e=-EILSEQ;break; }
            unsigned at=0;
            while(at<b.count && !(b.values[at].type!=NDP_PRIVATE_KEY && private_same(&b.values[at],&v))) at++;
            e=ndp_build_put(&b,at,v.key,v.name,v.type,v.data,v.bytes);
        } else if(op==NDC_DELETE) private_remove(&b,&v,0);
        else if(op==NDC_TREE) private_remove(&b,&v,1);
        else if(op==NDC_KEY) {
            if(v.type!=NDP_PRIVATE_KEY || v.name[0] || v.bytes) { e=-EILSEQ;break; }
            int found=0;
            for(unsigned k=0;k<b.count;k++) if(ciuki_ndis_ansi_compare(b.values[k].key,v.key,1)) found=1;
            if(!found) e=ndp_build_put(&b,b.count,v.key,"",NDP_PRIVATE_KEY,NULL,0);
        } else e=-EILSEQ;
    }
    for(unsigned i=0;!e && i<c->effect_count;i++) {
        struct ndp_effect_view v;
        if(!ndc_effect_at(c,i,&v) || !ndp_effect_view_valid(&v,NDP_VERSION) || strcmp(v.section,NDC_SECTION) ||
           strcmp(v.inf,base->inf) || v.line!=i+1) { e=-EILSEQ;break; }
        e=ndp_build_effect(&b,&v);
    }
    struct ndp_manifest *m=NULL;
    if(!e) e=ndp_build_finish(&b,base,&m);
    /* fx-ndis round 31: ndp_build_finish writes a fresh tail header; the
     * package keeps its kind (a protocol's notify-object capture, a bus
     * package's co-installers). */
    if(!e) m->tail.kind=base->tail.kind;
    if(!e) { memcpy(m->capture_seal,dp_capture_seal_of(c),32);ndp_seal(m);if(!ndp_manifest_valid(m)) e=-EILSEQ; }
    if(e==-E2BIG) snprintf(reason,160,"%s",_("The co-installers changed more registry values than a driver package can record."));
    ndp_build_free(&b);
    if(e) { free(m);return e; }
    reason[0]=0;*result=m;return 0;
}
int dp_capture_apply_new(struct ndp_manifest **out,const struct ndp_manifest *base,const struct ndp_capture *c,char reason[160])
{
    if(!out || !base || !reason) return -EINVAL;
    return capture_apply(out,base,c,reason);
}
int dp_capture_apply(struct ndp_manifest *out,size_t capacity,const struct ndp_manifest *base,const struct ndp_capture *c,char reason[160])
{
    if(!out || !base || !reason) return -EINVAL;
    struct ndp_manifest *m;int e=capture_apply(&m,base,c,reason);
    if(e) return e;
    if(m->size>capacity) { free(m);snprintf(reason,160,"%s",_("The co-installers changed more registry values than a driver package can record."));return -E2BIG; }
    memcpy(out,m,m->size);free(m);return 0;
}
/* A native path as the Win32 personality names it (round 13; round 17:
 * drive mounts): /mnt/<letter>[/...] is that drive, as the native namespace
 * mounts every drive other than C: (src/kernel/proc/posixpath.c), any other
 * path is below the VFS root, drive C:; '/' becomes '\', UTF-8 becomes the
 * system ANSI code page (co-installers read their command line with
 * GetCommandLineA; Setup writes ANSI registry strings). MAX_PATH bound. */
int dp_win32_path(const char *native,char *out,size_t cap)
{
    char ansi[NDP_MEDIA];char drive='C';
    if(!native || native[0]!='/' || !out || cap<4) return -EINVAL;
    if(!strncmp(native,"/mnt/",5) && native[5] && (native[6]=='/' || !native[6])) {
        char d=(char)(native[5]&~32);
        if(d<'A' || d>'Z') return -EINVAL;
        drive=d;native+=6;if(!*native) native="/";
    }
    if(!ciuki_reg_name_convert(native,1,ansi,sizeof(ansi))) return -EINVAL;
    size_t n=strlen(ansi);if(n+2>=cap || n+2>=NDP_MEDIA) return -ENAMETOOLONG;
    out[0]=drive;out[1]=':';
    for(size_t i=0;i<=n;i++) out[2+i]=ansi[i]=='/'?'\\':ansi[i];
    return 0;
}
/* Every file of a parsed selection is one of the staged package's files. */
static int all_staged(const struct ndp_manifest *parsed,const struct ndp_manifest *staged)
{
    for(unsigned i=0;i<parsed->file_count;i++) {
        int found=0;
        for(unsigned j=0;j<staged->file_count && !found;j++) found=equal(parsed->files[i].name,staged->files[j].name);
        if(!found) return 0;
    }
    return 1;
}
int dp_verify_staged(const struct ndp_manifest *m,ndp_reader read,void *ctx,char reason[160])
{ return dp_verify_staged_capture(m,read,ctx,NULL,reason); }
int dp_verify_staged_capture(const struct ndp_manifest *m,ndp_reader read,void *ctx,const struct ndp_capture *capture,char reason[160])
{
    if(!reason) return -EINVAL;
    snprintf(reason,160,"%s",_("Staged package does not match its selected INF."));
    if(!m || !read || !ndp_verify(m,&m->device,read,ctx)) return -EILSEQ;
    /* fx-ndis round 14/15 (lead decision 3): a package is staged only in the
     * current format, a native record (installed v1-v8 packages are read and
     * converted, never staged again). */
    if(m->version!=NDP_VERSION || m->origin.version) return -EILSEQ;
    if(strcmp(m->reason,m->enabled?NDP_QUALIFIED:NDP_DISABLED)) return -EINVAL;
    struct dp_plan *parsed=malloc(sizeof(*parsed));if(!parsed) return -ENOMEM;
    struct staged_inf source={m,read,ctx};
    /* Round 17: the recorded media folder (DIRID 1), and the selection the
     * preview made: the Windows 98 install of a Windows 4 INF unless its
     * files are not all staged (the preview found them missing on the
     * media and used the NT install; the staged set is the preview's). */
    /* Round 26: a child package is reparsed against the child ID it matched
     * (its hardware_id, the MatchingDeviceId). */
    char child[sizeof(m->hardware_id)+1]={0};const char *hardware=NULL;
    if(ndp_device_nonpci(&m->device) || m->tail.kind==NDP_KIND_CHILD || ndp_child_bus(m->tail.kind,m->hardware_id)) { memcpy(child,m->hardware_id,sizeof(m->hardware_id));hardware=child; }
    /* Round 30: a component package is reparsed by its component ID. */
    char component[sizeof(m->hardware_id)+1]={0};const char *id=NULL;
    if(ndp_root_kind(m->tail.kind)) { memcpy(component,m->hardware_id,sizeof(m->hardware_id));id=component; }
    /* A non-PCI package is checked against its selected MatchingDeviceId
     * and manufacturer/model table. Its PCI-shaped numeric key is not a
     * PCI ID, and a legacy INF may repeat that ID under several vendors. */
    const char *saved_models=root_models;
    if(ndp_device_nonpci(&m->device)) root_models=m->models;
    int e=parse_any(parsed,m->inf,&m->device,2,m->language,m->media,id?DP_PARSE_NT_ONLY:0,hardware,NULL,id,fetch_staged_inf,&source,reason);
    if(!e && parsed->win98 && !all_staged(&parsed->manifest,m))
        e=parse_child(parsed,m->inf,&m->device,2,m->language,m->media,DP_PARSE_NT_ONLY,hardware,NULL,fetch_staged_inf,&source,reason);
    root_models=saved_models;
    if(e) goto done;
    struct ndp_manifest *expected=&parsed->manifest;
    if(expected->file_count!=m->file_count) { e=-EILSEQ;goto mismatch; }
    for(unsigned i=0;i<m->file_count;i++) {
        struct ndp_file *f=&expected->files[i];const struct ndp_file *actual=&m->files[i];
        if(strcmp(f->name,actual->name) || (parsed->source_size[i] && parsed->source_size[i]!=actual->bytes) || (f->bytes &&
           (f->bytes!=actual->bytes || memcmp(f->hash,actual->hash,32)))) { e=-EILSEQ;goto mismatch; }
        /* Non-INF bytes were streamed and verified above. Their source-media
         * paths are no longer filesystem authority inside the staged store. */
        f->bytes=actual->bytes;memcpy(f->hash,actual->hash,32);
    }
    expected->enabled=m->enabled;
    strcpy(expected->reason,m->reason);
    memcpy(expected->ownership_hash,m->ownership_hash,32);expected->ownership_bytes=m->ownership_bytes;ndp_seal(expected);
    /* fx-ndis round 13: a package with co-installers is the INF's manifest
     * plus exactly the broker's retained capture (its seal in capture_seal);
     * without a capture, only the INF-only form the run is prepared for. */
    {
        static const uint8_t none[32];
        int captured=memcmp(m->capture_seal,none,32)!=0;
        if(captured!=(capture!=NULL) || (capture && memcmp(dp_capture_seal_of(capture),m->capture_seal,32))) { e=-EILSEQ;goto mismatch; }
        if(capture) {
            char why[160];e=dp_capture_apply(expected,DP_MANIFEST_CAPACITY,expected,capture,why);
            if(e) { snprintf(reason,160,"%s",why);goto done; }
        }
    }
    /* One canonical byte image per v9 manifest, tail included. */
    if(expected->size!=m->size || memcmp(expected,m,m->size)) { e=-EILSEQ;goto mismatch; }
    reason[0]=0;goto done;
 mismatch:
    snprintf(reason,160,"%s",_("Staged package does not match its selected INF."));
 done:
    free(parsed);return e;
}
