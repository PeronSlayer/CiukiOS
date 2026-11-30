/* fx-ndis round 13: ndhelper.exe's command line (command.h). Freestanding.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "command.h"
static size_t length(const char *s) { size_t n=0;while(s[n]) n++;return n; }
static int hex(char c) { return c>='0' && c<='9'?c-'0':c>='a' && c<='f'?c-'a'+10:-1; }
/* A path: "X:\" then bytes Windows allows in a long name or separator
 * (no control byte, no quote), at most NDH_PATH-1 bytes. */
static int path_ok(const char *s)
{
    size_t n=length(s);
    if(n<4 || n>=NDH_PATH || !((s[0]>='A' && s[0]<='Z') || (s[0]>='a' && s[0]<='z')) || s[1]!=':' || s[2]!='\\') return 0;
    for(size_t i=0;i<n;i++) { unsigned char c=(unsigned char)s[i];if(c<0x20 || c==0x7f || c=='"') return 0; }
    return s[n-1]!='\\';
}
/* An entry point as GetProcAddress takes it (package.c ndp_helper_entry). */
static int entry_ok(const char *s)
{
    size_t n=length(s);
    if(!n || n>=NDH_ENTRY) return 0;
    for(size_t i=0;i<n;i++) { unsigned char c=(unsigned char)s[i];if(c<=0x20 || c>=0x7f || c==',' || c=='"' || c==';') return 0; }
    return 1;
}
static int instance_ok(const char *s)
{
    size_t n=length(s);
    if(!n || n>=NDH_INSTANCE) return 0;
    for(size_t i=0;i<n;i++) { unsigned char c=(unsigned char)s[i];if(c<=0x20 || c>=0x7f || c=='"') return 0; }
    return 1;
}
/* The next argument into out (cap bytes): 1 found, 0 end, -1 malformed. */
static int next(const char **at,char *out,size_t cap)
{
    const char *p=*at;
    while(*p==' ' || *p=='\t') p++;
    if(!*p) { *at=p;return 0; }
    size_t n=0;int quoted=0;
    for(;*p;p++) {
        if(*p=='"') { quoted=!quoted;continue; }
        if(!quoted && (*p==' ' || *p=='\t')) break;
        if(n+1>=cap) return -1;
        out[n++]=*p;
    }
    if(quoted || !n) return -1;
    out[n]=0;*at=p;return 1;
}
static void copy(char *to,const char *from) { size_t i=0;for(;from[i];i++) to[i]=from[i];to[i]=0; }
static int same(const char *a,const char *b) { size_t i=0;while(a[i] && a[i]==b[i]) i++;return !a[i] && !b[i]; }
static int token_parse(const char **at,uint8_t token[NDH_TOKEN])
{
    char word[2*NDH_TOKEN+2];
    if(next(at,word,sizeof(word))!=1 || length(word)!=2*NDH_TOKEN) return 0;
    for(unsigned i=0;i<NDH_TOKEN;i++) {
        int h=hex(word[2*i]),l=hex(word[2*i+1]);if(h<0 || l<0) return 0;
        token[i]=(uint8_t)(h<<4|l);
    }
    return 1;
}
/* "{8-4-4-4-12}" hex digits, either case (StringFromGUID2 writes upper case). */
static int clsid_ok(const char *s)
{
    if(length(s)!=38 || s[0]!='{' || s[37]!='}') return 0;
    for(unsigned i=1;i<37;i++) {
        if(i==9 || i==14 || i==19 || i==24) { if(s[i]!='-') return 0;continue; }
        char c=s[i];if(hex(c)<0 && !(c>='A' && c<='F')) return 0;
    }
    return 1;
}
static int parse_notify(const char *at,unsigned verb,struct ndh_command *out)
{
    char word[NDH_PATH];
    out->notify=verb;out->removal=verb==2;
    if(!token_parse(&at,out->token)) return NDH_BAD_TOKEN;
    if(next(&at,out->dll[0],sizeof(out->dll[0]))!=1 || !path_ok(out->dll[0])) return NDH_BAD_ARGUMENT;
    if(next(&at,out->clsid,sizeof(out->clsid))!=1 || !clsid_ok(out->clsid)) return NDH_BAD_ARGUMENT;
    if(next(&at,out->list,sizeof(out->list))!=1 || !path_ok(out->list)) return NDH_BAD_ARGUMENT;
    /* Round 32: properties' optional adapter, deinstall's component. */
    if(verb>=3) {
        int r=next(&at,out->target,sizeof(out->target));
        if(r<0 || (r && !clsid_ok(out->target))) return NDH_BAD_ARGUMENT;
        if(!r && verb==4) return NDH_BAD_COUNT;
    }
    if(next(&at,word,sizeof(word))) return NDH_BAD_COUNT;
    out->count=1;return NDH_OK;
}
int ndh_parse(const char *line,struct ndh_command *out)
{
    if(!line || !out) return NDH_BAD_SYNTAX;
    for(size_t i=0;i<sizeof(*out);i++) ((volatile unsigned char *)out)[i]=0;
    if(length(line)>=NDH_COMMAND) return NDH_BAD_SYNTAX;
    const char *at=line;char word[NDH_PATH];
    if(next(&at,word,sizeof(word))!=1) return NDH_BAD_SYNTAX;              /* the program */
    if(next(&at,word,sizeof(word))!=1) return NDH_BAD_SYNTAX;
    /* Round 31: the notify-object verbs. */
    if(same(word,"notify") || same(word,"unnotify")) return parse_notify(at,word[0]=='u'?2u:1u,out);
    if(same(word,"properties")) return parse_notify(at,3u,out);
    if(same(word,"deinstall")) return parse_notify(at,4u,out);
    const char *install="install",*remove="remove";size_t i=0,k=0;
    while(install[i] && word[i]==install[i]) i++;
    while(remove[k] && word[k]==remove[k]) k++;
    if(!install[i] && !word[i]) out->removal=0;
    else if(!remove[k] && !word[k]) out->removal=1;
    else return NDH_BAD_VERB;
    if(next(&at,word,sizeof(word))!=1 || length(word)!=2*NDH_TOKEN) return NDH_BAD_TOKEN;
    for(i=0;i<NDH_TOKEN;i++) {
        int h=hex(word[2*i]),l=hex(word[2*i+1]);if(h<0 || l<0) return NDH_BAD_TOKEN;
        out->token[i]=(uint8_t)(h<<4|l);
    }
    if(next(&at,out->instance,sizeof(out->instance))!=1 || !instance_ok(out->instance)) return NDH_BAD_ARGUMENT;
    if(!out->removal && (next(&at,out->inf,sizeof(out->inf))!=1 || !path_ok(out->inf))) return NDH_BAD_ARGUMENT;
    for(;;) {
        int r=next(&at,word,sizeof(word));
        if(!r) break;
        if(r<0 || out->count==NDH_HELPERS || !path_ok(word)) return r<0?NDH_BAD_ARGUMENT:out->count==NDH_HELPERS?NDH_BAD_COUNT:NDH_BAD_ARGUMENT;
        copy(out->dll[out->count],word);
        if(next(&at,out->entry[out->count],sizeof(out->entry[0]))!=1 || !entry_ok(out->entry[out->count])) return NDH_BAD_ARGUMENT;
        char phase[4];
        if(next(&at,phase,sizeof(phase))!=1 || phase[0]<'1' || phase[0]>'3' || phase[1]) return NDH_BAD_ARGUMENT;
        out->phase[out->count]=(uint32_t)(phase[0]-'0');
        out->count++;
    }
    return out->count?NDH_OK:NDH_BAD_COUNT;
}
static int put(char *out,size_t cap,size_t *at,const char *s)
{
    int quote=0;for(size_t i=0;s[i];i++) if(s[i]==' ' || s[i]=='\t') quote=1;
    size_t n=length(s)+(quote?2u:0u)+(*at?1u:0u);
    if(!length(s) || *at+n+1>cap) return 0;
    if(*at) out[(*at)++]=' ';
    if(quote) out[(*at)++]='"';
    for(size_t i=0;s[i];i++) out[(*at)++]=s[i];
    if(quote) out[(*at)++]='"';
    out[*at]=0;return 1;
}
size_t ndh_format(const char *program,const struct ndh_command *c,char *out,size_t cap)
{
    if(!program || !c || !out || !cap || cap>NDH_COMMAND) return 0;
    out[0]=0;
    if(c->notify) {
        char token[2*NDH_TOKEN+1];static const char hexd[]="0123456789abcdef";
        for(unsigned i=0;i<NDH_TOKEN;i++) { token[2*i]=hexd[c->token[i]>>4];token[2*i+1]=hexd[c->token[i]&15]; }
        token[2*NDH_TOKEN]=0;
        size_t at=0;
        static const char *const verbs[]={"","notify","unnotify","properties","deinstall"};
        if(c->notify>4 || !path_ok(program) || !path_ok(c->dll[0]) || !clsid_ok(c->clsid) || !path_ok(c->list) ||
           (c->notify<3 && c->target[0]) || (c->target[0] && !clsid_ok(c->target)) || (c->notify==4 && !c->target[0]) ||
           !put(out,cap,&at,program) || !put(out,cap,&at,verbs[c->notify]) || !put(out,cap,&at,token) ||
           !put(out,cap,&at,c->dll[0]) || !put(out,cap,&at,c->clsid) || !put(out,cap,&at,c->list) ||
           (c->target[0] && !put(out,cap,&at,c->target))) { out[0]=0;return 0; }
        return at;
    }
    if(!path_ok(program) || !instance_ok(c->instance) || c->removal>1 || (!c->removal && !path_ok(c->inf)) ||
       !c->count || c->count>NDH_HELPERS) return 0;
    char token[2*NDH_TOKEN+1];static const char digits[]="0123456789abcdef";
    for(unsigned i=0;i<NDH_TOKEN;i++) { token[2*i]=digits[c->token[i]>>4];token[2*i+1]=digits[c->token[i]&15]; }
    token[2*NDH_TOKEN]=0;
    size_t at=0;
    if(!put(out,cap,&at,program) || !put(out,cap,&at,c->removal?"remove":"install") || !put(out,cap,&at,token) ||
       !put(out,cap,&at,c->instance) || (!c->removal && !put(out,cap,&at,c->inf))) { out[0]=0;return 0; }
    for(unsigned i=0;i<c->count;i++) {
        char phase[2]={(char)('0'+c->phase[i]),0};
        if(!path_ok(c->dll[i]) || !entry_ok(c->entry[i]) || c->phase[i]<1 || c->phase[i]>3 ||
           !put(out,cap,&at,c->dll[i]) || !put(out,cap,&at,c->entry[i]) || !put(out,cap,&at,phase)) { out[0]=0;return 0; }
    }
    return at;
}
