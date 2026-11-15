/* Layout-1 views for the local CiukiDOS FAT walker. Locations only; the
 * normal file API checks access. See docs/validation/fx-layout-dos.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOSBOX_REALMODE_VIEWS_H
#define CIUKI_DOSBOX_REALMODE_VIEWS_H
#include "../../sdk/sysroot-overlay/include/ciuki/fileinfo.h"
#define DR_VIEW_MAX 320u
#define DR_VIEW_PATH 128u
struct dr_view { char source[DR_VIEW_PATH],target[DR_VIEW_PATH]; };
struct dr_views { unsigned count,bytes; struct dr_view rows[DR_VIEW_MAX]; };

/* No guessed ~1 aliases. A long logical name is addressed by its explicit
 * retained short-name view, when one exists in the sealed marker. */
static inline int dr_short_component(const char *s,size_t n)
{
    size_t base=0,ext=0;int dot=0;
    for(size_t i=0;i<n;i++) {
        unsigned char c=(unsigned char)s[i];
        if(c=='.') { if(dot || !base) return 0; dot=1; continue; }
        if(c<=32 || c>=127 || strchr("\"*+,/:;<=>?[\\]|",c)) return 0;
        if(dot) { if(++ext>3) return 0; } else if(++base>8) return 0;
    }
    return base && (!dot || ext);
}
static inline int dr_short_source(const char *path,char out[DR_VIEW_PATH])
{
    size_t used=2;out[0]='C';out[1]=':';
    for(const char *p=path;*p;) {
        if(*p++!='/') { errno=EINVAL;return -1; }
        const char *end=strchr(p,'/');size_t n=end?(size_t)(end-p):strlen(p);
        if(!dr_short_component(p,n)) return 0;
        if(used+1+n>=DR_VIEW_PATH) { errno=ENAMETOOLONG;return -1; }
        out[used++]='\\';
        for(size_t i=0;i<n;i++)out[used++]=p[i]>='a'&&p[i]<='z'?(char)(p[i]-32):p[i];
        p+=n;
    }
    out[used]=0;return used>2;
}
static inline int dr_short_target(const char *path,char out[DR_VIEW_PATH])
{
    char prefix[160];size_t used=2;out[0]='C';out[1]=':';
    for(const char *p=path;*p;) {
        if(*p++!='/') { errno=EINVAL;return -1; }
        const char *end=strchr(p,'/');size_t n=end?(size_t)(end-p):strlen(p),span=(size_t)(p-path)+n;
        if(!n || span>=sizeof(prefix)) { errno=ENAMETOOLONG;return -1; }
        memcpy(prefix,path,span);prefix[span]=0;
        struct ciuki_file_info info;
        if(ciuki_file_info_get(prefix,&info))return errno==ENOENT?0:-1;
        size_t short_len=strnlen(info.short_name,sizeof(info.short_name));
        if(!(info.mask&CIUKI_FILE_INFO_SHORT_NAME) || !dr_short_component(info.short_name,short_len)) { errno=EINVAL;return -1; }
        if(used+1+short_len>=DR_VIEW_PATH) { errno=ENAMETOOLONG;return -1; }
        out[used++]='\\';memcpy(out+used,info.short_name,short_len);used+=short_len;
        p+=n;
    }
    out[used]=0;return used>2;
}
static inline int dr_view_add(struct dr_views *v,const char *source,const char *target)
{
    struct dr_view row;int e=dr_short_source(source,row.source);if(e<=0)return e;
    e=dr_short_target(target,row.target);if(e<=0)return e;
    /* K2043's CONFIG line is 256 bytes, including the verb and terminator. */
    if(strlen(row.source)+strlen(row.target)+13>=256) { errno=ENAMETOOLONG;return -1; }
    for(unsigned i=0;i<v->count;i++)if(!strcmp(v->rows[i].source,row.source)) {
        if(strcasecmp(v->rows[i].target,row.target)) { errno=EINVAL;return -1; }
        return 0;
    }
    /* The fork's packed far-pointer header is 7 bytes, followed by two
     * terminated strings (one byte is already in the header). Include the
     * paragraph-rounded allocation and its DOS sub-MCB. */
    unsigned bytes=((8u+(unsigned)strlen(row.source)+(unsigned)strlen(row.target)+15u)&~15u)+16u;
    if(v->count==DR_VIEW_MAX || bytes>16384u-v->bytes) { errno=E2BIG;return -1; }
    v->bytes+=bytes;
    v->rows[v->count++]=row;return 0;
}
static inline int dr_view_path_valid(const char *s)
{
    if(*s!='/' || strlen(s)>=160)return 0;
    for(const char *p=s+1;;) {
        const char *end=strchr(p,'/');size_t n=end?(size_t)(end-p):strlen(p);
        if(!n || (n==1 && *p=='.') || (n==2 && p[0]=='.' && p[1]=='.'))return 0;
        if(p[n-1]==' ' || p[n-1]=='.')return 0;
        for(size_t i=0;i<n;i++)if((unsigned char)p[i]<32 || (unsigned char)p[i]>=127 || strchr("\\:*?\"<>|",p[i]))return 0;
        if(!end)return 1;
        p=end+1;
    }
}
/* 0: legacy (no marker), 1: complete native projection, -1: refuse startup.
 * Build the complete projection before writing a byte to CONFIG. */
static inline int dosbox_real_views(struct dosbox_real_text *cfg)
{
    FILE *f=fopen(DOSBOX_REAL_ROOT "/System/Update/NATIVE.LAY","rb");
    if(!f)return errno==ENOENT?0:-1;
    struct dr_views *v=calloc(1,sizeof(*v));
    int error=v?0:ENOMEM,state=0;size_t total=0;char line[336];
    const char *profile=profile_root_path();
    if(!profile_native(profile))error=EACCES;
    static const struct { const char *source,*target;unsigned scope,visible; } defaults[]={
#include "../../src/kernel/fs/native_namespace.inc"
    };
    for(unsigned i=0;!error && i<sizeof(defaults)/sizeof(*defaults);i++) {
        char target[160];const char *s=defaults[i].target;
        if(defaults[i].scope==3) {
            int n=snprintf(target,sizeof(target),"%s%s",profile,s+9);
            if(n<0 || (size_t)n>=sizeof(target)) { error=ENAMETOOLONG;break; }
            s=target;
        }
        if(dr_view_add(v,defaults[i].source,s))error=errno;
    }
    while(!error && fgets(line,sizeof(line),f)) {
        size_t n=strlen(line);total+=n;
        if(!n || line[n-1]!='\n' || total>65536 || state==2) { error=EINVAL;break; }
        line[--n]=0;
        if(!state) { if(strcmp(line,"CIUKI-NATIVE-LAYOUT 1"))error=EINVAL;else state=1;continue; }
        if(!strcmp(line,"end")) { state=2;continue; }
        if(n<8 || strncmp(line,"view\t",5)) { error=EINVAL;break; }
        char *target=strchr(line+5,'\t');
        if(!target || strchr(target+1,'\t')) { error=EINVAL;break; }
        *target++=0;
        if(!dr_view_path_valid(line+5) || !dr_view_path_valid(target)) { error=EINVAL;break; }
        if(dr_view_add(v,line+5,target))error=errno;
    }
    if(!error && (ferror(f) || state!=2))error=EINVAL;
    if(fclose(f) && !error)error=errno;
    /* Root compatibility names have retained explicit SFNs in NATIVE.LAY. */
    unsigned windows=0,programs=0,temp=0;
    for(unsigned i=0;!error && i<v->count;i++) {
        windows+=!strcmp(v->rows[i].source,"C:\\WINDOWS");
        programs+=!strcmp(v->rows[i].source,"C:\\PROGRA~1");
        temp+=!strcmp(v->rows[i].source,"C:\\WINDOWS\\TEMP");
        if(dr_printf(cfg,"CIUKIVIEW=%s|%s\r\n",v->rows[i].source,v->rows[i].target)<0)error=errno;
    }
    if(!error && (!windows || !programs || !temp))error=ENOENT;
    free(v);if(error) { errno=error;return -1; }return 1;
}
#endif
