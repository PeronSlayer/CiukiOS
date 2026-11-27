/* SPDX-License-Identifier: MIT. Shared native/PE port syntax, no OS calls. */
#ifndef CIUKI_PRINT_PORT_H
#define CIUKI_PRINT_PORT_H
#include "print.h"
static inline int cp_port_is_network(const char *s)
{return s && ((s[0]=='/' && s[1]=='/') || (s[0]=='\\' && s[1]=='\\'));}
static inline int cp_port_syntax(const char *s,size_t length)
{
    if(!s || !length || length>=CP_PATH)return 0;
    if(!cp_port_is_network(s))return s[0]=='/';
    unsigned parts=0,n=0;const char *start=s+2;
    for(const char *p=start;;p++){
        if((unsigned char)*p<32 && *p)return 0;
        if(!*p || *p=='/' || *p=='\\'){
            if(!n || (n==1 && start[0]=='.') || (n==2 && start[0]=='.' && start[1]=='.'))return 0;
            parts++;if(!*p)return parts==2;
            start=p+1;n=0;
        }else n++;
    }
}
#endif
