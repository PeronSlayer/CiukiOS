/* PICS 1.1 machine-readable rating services and category policy.
 * Included by content_advisor.h after its tokenizer. SPDX-License-Identifier: MIT */
#ifndef CIUKI_RATING_SERVICE_H
#define CIUKI_RATING_SERVICE_H
#include <float.h>
#include <stdlib.h>
#include <stdio.h>
#ifndef PICS_SERVICE_DIRECTORY
#define PICS_SERVICE_DIRECTORY "/system/settings"
#endif
#define PICS_SERVICE_BYTES 32768u
#define PICS_CATEGORIES 32u
#define PICS_VALUES 16u
#define PICS_POLICY_TEXT (PICS_CATEGORIES*24u+1u)
#define PICS_SERVICES 4u
struct pics_value { float value;char name[64],description[192],icon[192]; };
struct pics_category {
    char transmit[128],name[64],description[192],icon[192];
    float minimum,maximum;
    unsigned integer,label_only,multivalue,unordered,count;
    struct pics_value values[PICS_VALUES];
};
struct pics_service {
    char system[256],service[256],name[64],description[192],icon[192];
    char identity[65]; /* SHA-256 of the exact admitted machine description */
    unsigned count;
    struct pics_category categories[PICS_CATEGORIES];
};
struct pics_category_policy { float minimum,maximum;uint32_t allowed; };
struct pics_policy { struct pics_category_policy categories[PICS_CATEGORIES]; };
struct pics_custom { struct pics_service *service;struct pics_policy policy; };
/* User-visible UTF-7 names are decoded, including UTF-16 surrogate pairs.
 * Wire transmission names and URLs deliberately remain case sensitive ASCII. */
static inline int pics_utf8(char *out,size_t cap,size_t *used,unsigned c)
{
    unsigned n=c<128?1:c<2048?2:c<65536?3:4;if(c>0x10ffff || (c>=0xd800 && c<=0xdfff) || !c || *used+n>=cap)return 0;
    for(unsigned i=0;i<n;i++)out[(*used)++]=(char)(n==1?c:i==0?(n==2?0xc0:n==3?0xe0:0xf0)|(c>>(6*(n-1))):0x80|((c>>(6*(n-i-1)))&63));return 1;
}
static inline int pics_copy(struct pics_token t,char *out,size_t cap,int decode)
{
    if(t.kind!=2 || t.n>=PICS_SERVICE_BYTES)return 0;size_t used=0;
    for(size_t i=0;i<t.n;i++) {
        unsigned c=(unsigned char)t.p[i];if(c<32)c=' ';
        if(c!='+' || !decode) { if(used+1>=cap || c>126)return 0;out[used++]=(char)c;continue; }
        if(i+1<t.n && t.p[i+1]=='-') { if(used+1>=cap)return 0;out[used++]='+';i++;continue; }
        unsigned bits=0,nbits=0,high=0;int had=0;
        for(i++;i<t.n && t.p[i]!='-';i++) {
            const char *alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            const char *v=strchr(alphabet,t.p[i]);if(!v)break;
            bits=(bits<<6)|(unsigned)(v-alphabet);nbits+=6;
            if(nbits>=16) { nbits-=16;unsigned u=(bits>>nbits)&65535;had=1;
                if(high) { if(u<0xdc00 || u>0xdfff)return 0;u=0x10000+((high-0xd800)<<10)+u-0xdc00;high=0; }
                else if(u>=0xd800 && u<=0xdbff) { high=u;continue; }
                if(!pics_utf8(out,cap,&used,u))return 0;
            }
        }
        if(!had || high || nbits>=6 || (bits&((1u<<nbits)-1)))return 0;
        if(i<t.n && t.p[i]!='-')i--; /* UTF-7 permits an implicit shift end. */
    }
    out[used]=0;return 1;
}
/* PICS numbers have decimal notation without exponents, at most the range
 * and precision of an IEEE single. -/+INF are only service scale endpoints. */
static inline int pics_decimal(struct pics_token t,float *value)
{
    if(t.kind!=1 || !t.n || t.n>64)return 0;size_t i=0;int sign=1;
    if(t.p[i]=='+' || t.p[i]=='-') { if(t.p[i]=='-')sign=-1;if(++i==t.n)return 0; }
    double v=0,divisor=1;unsigned digits=0;int dot=0;
    for(;i<t.n;i++) { unsigned c=(unsigned char)t.p[i];if(c=='.' && !dot && digits) { dot=1;continue; }
        if(c<'0' || c>'9')return 0;digits++;if(dot) { divisor*=10;v+=(c-'0')/divisor; }else v=v*10+c-'0';if(v>FLT_MAX)return 0;
    }
    if(!digits)return 0;*value=(float)(sign*v);return 1;
}
/* The colon may touch either endpoint or be surrounded by whitespace.
 * Return with the parser on the next category/list delimiter. */
static inline int pics_interval(struct pics_parser *p,int multi,float *lo,float *hi,int *ranged)
{
    struct pics_token t=p->token;const char *colon=t.kind==1?memchr(t.p,':',t.n):NULL;*ranged=0;
    if(colon) {
        struct pics_token first={t.p,(size_t)(colon-t.p),1};if(!multi || !pics_decimal(first,lo))return 0;
        *ranged=1;struct pics_token last={colon+1,t.n-first.n-1,1};pics_next(p);
        if(!last.n) {last=p->token;pics_next(p);}if(!pics_decimal(last,hi))return 0;
    } else {
        if(!pics_decimal(t,lo))return 0;*hi=*lo;pics_next(p);
        if(multi && p->token.kind==1 && p->token.n && p->token.p[0]==':') {
            *ranged=1;struct pics_token last={p->token.p+1,p->token.n-1,1};pics_next(p);
            if(!last.n) {last=p->token;pics_next(p);}if(!pics_decimal(last,hi))return 0;
        }
    }
    return *lo<=*hi;
}
/* Floating values outside this interval are already integral at binary32
 * precision. No unbounded iteration or integer conversion is required. */
static inline int pics_integer_interval(float *lo,float *hi)
{
    if(*lo>=-16777216 && *lo<=16777216) {int32_t n=(int32_t)*lo;if(*lo>(float)n)n++;*lo=(float)n;}
    if(*hi>=-16777216 && *hi<=16777216) {int32_t n=(int32_t)*hi;if(*hi<(float)n)n--;*hi=(float)n;}
    return *lo<=*hi;
}
static inline int pics_boolean(struct pics_parser *p,unsigned *value)
{
    if(p->token.kind==')') { *value=1;return 1; }
    if(pics_word(p,"t") || pics_word(p,"true"))*value=1;else if(pics_word(p,"f") || pics_word(p,"false"))*value=0;else return 0;pics_next(p);return 1;
}
static inline int pics_end(struct pics_parser *p)
{ if(p->bad || p->token.kind!=')')return 0;pics_next(p);return !p->bad; }
static inline int pics_extension(struct pics_parser *p)
{
    if(p->token.kind!='(')return 0;pics_next(p);if(!pics_word(p,"optional"))return 0;pics_next(p);if(p->token.kind!=2)return 0;pics_next(p);
    unsigned depth=1;while(p->token.kind && !p->bad) { if(p->token.kind=='(') { if(++depth>16)return 0; }
        else if(p->token.kind==')') { if(!--depth) { pics_next(p);return pics_end(p); } }
        else if(p->token.kind!=2)return 0;pics_next(p);
    }return 0;
}
static inline int pics_scale(struct pics_parser *p,struct pics_category *c,unsigned *seen)
{
    unsigned bit=0,*flag=NULL;int which=0;
    if(pics_word(p,"integer")) { bit=1;flag=&c->integer; }
    else if(pics_word(p,"label-only")) { bit=2;flag=&c->label_only; }
    else if(pics_word(p,"multivalue")) { bit=4;flag=&c->multivalue; }
    else if(pics_word(p,"unordered")) { bit=8;flag=&c->unordered; }
    else if(pics_word(p,"min")) { bit=16;which=-1; }
    else if(pics_word(p,"max")) { bit=32;which=1; }
    else if(pics_word(p,"extension")) { pics_next(p);return pics_extension(p); }
    else return -1;
    if(*seen&bit)return 0;*seen|=bit;pics_next(p);
    if(flag) { if(!pics_boolean(p,flag))return 0; }
    else { float v;if(which<0 && pics_word(p,"-inf"))v=-FLT_MAX;else if(which>0 && pics_word(p,"+inf"))v=FLT_MAX;else if(!pics_decimal(p->token,&v))return 0;
        if(which<0)c->minimum=v;else c->maximum=v;pics_next(p); }
    return pics_end(p);
}
static inline int pics_value_valid(const struct pics_category *c,float v)
{
    if(v<c->minimum || v>c->maximum)return 0;
    if(c->integer && v>=-16777216 && v<=16777216 && v!=(float)(int32_t)v)return 0;
    if(c->label_only) { for(unsigned j=0;j<c->count;j++)if(c->values[j].value==v)return 1;return 0; }return 1;
}
static inline int pics_category_parse(struct pics_parser *p,struct pics_service *s,const struct pics_category *parent,const char *prefix,unsigned depth)
{
    if(depth>8 || s->count==PICS_CATEGORIES)return 0;
    struct pics_category *c=&s->categories[s->count++];
    c->minimum=parent->minimum;c->maximum=parent->maximum;c->integer=parent->integer;c->label_only=parent->label_only;c->multivalue=parent->multivalue;c->unordered=parent->unordered;
    pics_next(p);if(p->token.kind!='(')return 0;pics_next(p);if(!pics_word(p,"transmit-as"))return 0;pics_next(p);
    char transmit[128];if(!pics_copy(p->token,transmit,sizeof(transmit),0) || !transmit[0])return 0;
    for(unsigned i=0;transmit[i];i++)if(!strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-.$,;:&=?!*~@#_%",transmit[i]))return 0; /* l10n-ignore: character set */
    int n=snprintf(c->transmit,sizeof(c->transmit),"%s%s%s",prefix,*prefix?"/":"",transmit);if(n<0 || (size_t)n>=sizeof(c->transmit))return 0;
    for(unsigned i=0;i+1<s->count;i++)if(!strcmp(s->categories[i].transmit,c->transmit))return 0;
    pics_next(p);if(!pics_end(p))return 0;unsigned seen=0;int children=0;
    while(p->token.kind=='(' && !p->bad) {
        pics_next(p);if(pics_word(p,"category")) { children=1;if(!pics_category_parse(p,s,c,c->transmit,depth+1))return 0;continue; }
        if(children)return 0;
        unsigned bit=pics_word(p,"name")?64:pics_word(p,"description")?128:pics_word(p,"icon")?256:0;
        if(bit) { if(seen&bit)return 0;seen|=bit;pics_next(p);
            if(!pics_copy(p->token,bit==64?c->name:bit==128?c->description:c->icon,bit==64?sizeof(c->name):bit==128?sizeof(c->description):sizeof(c->icon),bit!=256))return 0;
            pics_next(p);if(!pics_end(p))return 0;continue; }
        if(pics_word(p,"label")) {
            if(c->count==PICS_VALUES)return 0;struct pics_value *v=&c->values[c->count++];unsigned fields=0;pics_next(p);
            while(p->token.kind=='(') { pics_next(p);unsigned f=pics_word(p,"name")?1:pics_word(p,"description")?2:pics_word(p,"value")?4:pics_word(p,"icon")?8:0;
                if(!f || (fields&f))return 0;fields|=f;pics_next(p);
                if(f==4) { if(!pics_decimal(p->token,&v->value))return 0; }
                else if(!pics_copy(p->token,f==1?v->name:f==2?v->description:v->icon,f==1?sizeof(v->name):f==2?sizeof(v->description):sizeof(v->icon),f!=8))return 0;
                pics_next(p);if(!pics_end(p))return 0;
            }
            if((fields&5)!=5 || !pics_end(p))return 0;continue;
        }
        if(pics_scale(p,c,&seen)!=1)return 0;
    }
    if(c->minimum>c->maximum)return 0;
    for(unsigned i=0;i<c->count;i++) { if(!pics_value_valid(c,c->values[i].value))return 0;for(unsigned j=0;j<i;j++)if(c->values[i].value==c->values[j].value)return 0; }
    if(c->label_only && !c->count)return 0;
    if(!c->name[0])strcpy(c->name,transmit);return pics_end(p);
}
static inline int pics_service_parse_defaults(const char *data,size_t bytes,struct pics_service *s,struct pics_category *defaults)
{
    if(!bytes || bytes>PICS_SERVICE_BYTES || memchr(data,0,bytes))return 0;memset(s,0,sizeof(*s));
    struct pics_parser p={.p=data,.end=data+bytes};pics_next(&p);if(p.token.kind!='(')return 0;pics_next(&p);
    const char *required[]={"pics-version","rating-system","rating-service"};
    for(unsigned i=0;i<3;i++) { if(p.token.kind!='(')return 0;pics_next(&p);if(!pics_word(&p,required[i]))return 0;pics_next(&p);
        if(i==0) { if(!pics_word(&p,"1.1"))return 0; }
        else { char *url=i==1?s->system:s->service;if(!pics_copy(p.token,url,256,0) || !strchr(url,':'))return 0; }
        pics_next(&p);if(!pics_end(&p))return 0;
    }
    defaults->minimum=-FLT_MAX;defaults->maximum=FLT_MAX;unsigned seen=0;int categories=0;
    while(p.token.kind=='(' && !p.bad) { pics_next(&p);
        if(pics_word(&p,"category")) { categories=1;if(!pics_category_parse(&p,s,defaults,"",0))return 0;continue; }
        if(categories)return 0;
        unsigned bit=pics_word(&p,"name")?1:pics_word(&p,"description")?2:pics_word(&p,"icon")?4:pics_word(&p,"default")?8:0;
        if(pics_word(&p,"extension")) { pics_next(&p);if(!pics_extension(&p))return 0;continue; }
        if(!bit || (seen&bit))return 0;seen|=bit;pics_next(&p);
        if(bit==8) { unsigned flags=0;while(p.token.kind=='(') { pics_next(&p);if(pics_scale(&p,defaults,&flags)!=1)return 0; } }
        else { if(!pics_copy(p.token,bit==1?s->name:bit==2?s->description:s->icon,bit==1?sizeof(s->name):bit==2?sizeof(s->description):sizeof(s->icon),bit!=4))return 0;pics_next(&p); }
        if(!pics_end(&p))return 0;
    }
    return s->count && pics_end(&p) && !p.token.kind;
}
static inline int pics_service_parse(const char *data,size_t bytes,struct pics_service *s)
{
    /* Default option inheritance needs only one category workspace. Keep
     * its enum/name storage off the small native process stack. */
    struct pics_category *defaults=calloc(1,sizeof(*defaults));if(!defaults)return 0;
    int result=pics_service_parse_defaults(data,bytes,s,defaults);free(defaults);return result;
}
static inline void pics_policy_default(const struct pics_service *s,struct pics_policy *policy)
{
    memset(policy,0,sizeof(*policy));for(unsigned i=0;i<s->count;i++) { const struct pics_category *c=&s->categories[i];
        /* Import grants nothing until the administrator chooses a range/set. */
        policy->categories[i]=(struct pics_category_policy){.minimum=c->minimum,.maximum=c->minimum,.allowed=0};
    }
}
static inline int pics_policy_encode(const struct pics_service *s,const struct pics_policy *policy,char out[PICS_POLICY_TEXT])
{
    for(unsigned i=0;i<s->count;i++) { uint32_t lo,hi;memcpy(&lo,&policy->categories[i].minimum,4);memcpy(&hi,&policy->categories[i].maximum,4);
        if(snprintf(out+i*24,25,"%08x%08x%08x",(unsigned)lo,(unsigned)hi,(unsigned)policy->categories[i].allowed)!=24)return 0;
    }out[s->count*24]=0;return 1;
}
static inline int pics_policy_decode(const struct pics_service *s,const char *text,struct pics_policy *policy)
{
    if(strlen(text)!=s->count*24)return 0;memset(policy,0,sizeof(*policy));
    for(unsigned i=0;i<s->count;i++) { uint32_t values[3]={0};for(unsigned j=0;j<24;j++) { unsigned c=(unsigned char)text[i*24+j];unsigned v=c>='0' && c<='9'?c-'0':c>='a' && c<='f'?c-'a'+10:16;if(v==16)return 0;values[j/8]=(values[j/8]<<4)|v; }
        if((values[0]&0x7f800000)==0x7f800000 || (values[1]&0x7f800000)==0x7f800000)return 0;
        struct pics_category_policy *p=&policy->categories[i];memcpy(&p->minimum,&values[0],4);memcpy(&p->maximum,&values[1],4);p->allowed=values[2];
        const struct pics_category *c=&s->categories[i];if(p->minimum<c->minimum || p->maximum>c->maximum || p->minimum>p->maximum || (p->allowed>>c->count))return 0;
    }return 1;
}
static inline int pics_policy_value(const struct pics_category *c,const struct pics_category_policy *p,float v)
{
    if(!pics_value_valid(c,v))return 0;if(!c->unordered || !c->count)return v>=p->minimum && v<=p->maximum;
    for(unsigned i=0;i<c->count;i++)if(c->values[i].value==v)return !!(p->allowed&(1u<<i));return 0;
}
/* PICS ranges select each permissible category value in the inclusive
 * interval. Named scales therefore inspect every selected name, including
 * interior values; checking endpoints alone could bypass a forbidden name. */
static inline int pics_policy_interval(const struct pics_category *c,const struct pics_category_policy *p,
    float lo,float hi,unsigned *cardinality)
{
    *cardinality=lo==hi?1:2;if(lo==hi)return pics_policy_value(c,p,lo);
    if(lo<c->minimum || hi>c->maximum)return 0;
    if(c->label_only) {
        unsigned found=0;int allowed=1;
        for(unsigned i=0;i<c->count;i++)if(c->values[i].value>=lo && c->values[i].value<=hi) {
            found++;if(!pics_policy_value(c,p,c->values[i].value))allowed=0;
        }
        *cardinality=found>1?2:found;return found && allowed;
    }
    if(c->integer && !pics_integer_interval(&lo,&hi)) {*cardinality=0;return 0;}
    *cardinality=lo==hi?1:2;
    if(c->unordered && c->count) {
        if(!c->integer && lo!=hi)return 0;
        unsigned found=0;int allowed=1;
        for(unsigned i=0;i<c->count;i++)if(c->values[i].value>=lo && c->values[i].value<=hi) {
            found++;if(!pics_policy_value(c,p,c->values[i].value))allowed=0;
        }
        return allowed && (double)found==(double)hi-(double)lo+1;
    }
    return lo>=p->minimum && hi<=p->maximum;
}
#endif
