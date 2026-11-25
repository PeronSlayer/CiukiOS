/* Internal stream parser, shared by native libc and the Winsock facade.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_INTERNAL_HOSTS_H
#define CIUKI_INTERNAL_HOSTS_H
#include <stdint.h>
static int cu_hosts_space(char c) { return c==' ' || c=='\t' || c=='\r'; }
static unsigned char cu_hosts_lower(unsigned char c)
{ return c>='A' && c<='Z' ? (unsigned char)(c+'a'-'A') : c; }
/* fx-resolvqual: canonical (optional, cap bytes) receives the first name
 * after the address: the official name of a HOSTS entry (Microsoft Learn,
 * hostent: "If using a local hosts file, it is the first entry after the
 * IPv4 address"). */
static int cu_hosts_line(char *s,const char *name,uint32_t *address,char *canonical,unsigned cap)
{
    while(cu_hosts_space(*s))s++;
    uint32_t ip=0;
    for(unsigned i=0;i<4;i++) {
        unsigned n=0,digits=0;
        while(*s>='0' && *s<='9') { if(++digits>3)return 0; n=n*10+(unsigned)(*s++-'0'); }
        if(!digits || n>255 || (i<3 && *s++!='.'))return 0;
        ip|=(uint32_t)n<<(8*i);
    }
    if(!cu_hosts_space(*s))return 0;
    const char *first=0;unsigned first_length=0;
    while(*s && *s!='#') {
        while(cu_hosts_space(*s))s++;
        if(!*s || *s=='#')break;
        const char *n=name,*token=s; int equal=1;
        while(*s && !cu_hosts_space(*s) && *s!='#') {
            if(!*n || cu_hosts_lower((unsigned char)*s)!=cu_hosts_lower((unsigned char)*n))equal=0;
            if(*n)n++;
            s++;
        }
        if(!first) { first=token;first_length=(unsigned)(s-token); }
        if(equal && !*n) {
            if(canonical && cap) {
                unsigned k=first_length<cap ? first_length : cap-1;
                for(unsigned i=0;i<k;i++)canonical[i]=first[i];
                canonical[k]=0;
            }
            *address=ip; return 1;
        }
    }
    return 0;
}
static int cu_hosts_lookup_name(int (*next)(void *),void *context,const char *name,uint32_t *address,char *canonical,unsigned cap)
{
    char line[1024]; unsigned n=0; int overlong=0;
    for(unsigned total=0;total<=65536;total++) {
        int c=total==65536 ? -1 : next(context);
        if(c<0 || c=='\n') {
            /* A file over the bound must not turn a partial token into a hit. */
            if(!overlong && total!=65536) { line[n]=0; if(cu_hosts_line(line,name,address,canonical,cap))return 1; }
            if(c<0)return 0;
            n=0;overlong=0;
        } else if(n+1<sizeof(line))line[n++]=(char)c;
        else overlong=1;
    }
    return 0;
}
static inline int cu_hosts_lookup(int (*next)(void *),void *context,const char *name,uint32_t *address)
{ return cu_hosts_lookup_name(next,context,name,address,0,0); }
#endif
