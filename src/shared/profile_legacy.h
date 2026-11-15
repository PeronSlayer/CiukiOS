/* Syntax of explicitly OWNER-bound historical profiles. No allocation or
 * ownership authority. SPDX-License-Identifier: MIT */
#ifndef CIUKI_PROFILE_LEGACY_H
#define CIUKI_PROFILE_LEGACY_H
#include "../../apps/accounts/account_rules.h"
static inline int nl_legacy_profile_id(const char root[64],uint32_t *id)
{
    static const char prefix[]="/Windows/Profiles/";
    if(!root) return 0;
    size_t n=0; while(n<64 && root[n]) n++;
    if(n<27 || n==64) return 0;
    for(size_t i=n;i<64;i++) if(root[i]) return 0;
    for(size_t i=0;i<sizeof(prefix)-1;i++) if(root[i]!=prefix[i]) return 0;
    size_t hex=n-8;
    if(n==27 && root[18]=='u') { /* u + eight lowercase hex digits */ }
    else {
        if(hex<=19 || root[hex-1]!='-' || hex-19>31) return 0;
        char login[32]={0};
        for(size_t i=18;i<hex-1;i++) login[i-18]=root[i];
        if(!acct_rule_name_stored(login)) return 0;
    }
    uint32_t value=0;
    for(size_t i=hex;i<n;i++) {
        unsigned c=(unsigned char)root[i];
        if(c>='0' && c<='9') value=value*16+c-'0';
        else if(c>='a' && c<='f') value=value*16+c-'a'+10;
        else return 0;
    }
    if(id) *id=value;
    return 1;
}
#endif
