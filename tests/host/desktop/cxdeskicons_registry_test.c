/* SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/desktop_icons_registry.h"
#include <assert.h>
#include <stdio.h>
static int values[2][CFG_SYSTEM_ICONS], missing[2][CFG_SYSTEM_ICONS], present[2][CFG_SYSTEM_ICONS];
static unsigned active, handles, queries, sets, fail_set, malformed, infos;
static uint32_t broker(const void *in,uint32_t size,void *out,uint32_t cap,uint32_t *used)
{
    struct w32r_request q; assert(size>=sizeof(q)); memcpy(&q,in,sizeof(q));
    const char *path=(const char *)in+sizeof(q), *name=path+q.path_bytes;
    const unsigned char *data=(const unsigned char *)name+q.name_bytes;
    struct w32r_reply r={.version=W32R_VERSION};
    assert(cap>=sizeof(r)+4 && q.type==(q.op==W32R_SET ? 4u : 0u));
    if(q.op==W32R_OPEN || q.op==W32R_CREATE) {
        assert(q.key==W32R_HKCU && strstr(path,"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\HideDesktopIcons\\")==path);
        active=strstr(path,"NewStartPanel")!=NULL; assert(strstr(path,active ? "NewStartPanel" : "ClassicStartMenu"));
        r.key=active+100; handles++;
    } else if(q.op==W32R_CLOSE) { assert(handles && q.key==active+100); handles--; }
    else if(q.op==W32R_INFO) {   /* fx-uiperf round 2: RegQueryInfoKey, the key's value count */
        assert(handles && q.key==active+100 && !*path && !*name); infos++;
        for(unsigned i=0;i<CFG_SYSTEM_ICONS;i++) r.disposition+=present[active][i] && !missing[active][i];
    }
    else {
        assert(handles && q.key==active+100 && !*path);
        static const char *const ids[]={"{20D04FE0-3AEA-1069-A2D8-08002B30309D}","{59031A47-3F72-44A7-89C5-5595FE6B30EE}",
            "{645FF040-5081-101B-9F08-00AA002F954E}","{3ADD1653-EB32-4CB0-BBD7-DFA0ABB5ACCA}","{208D2C60-3AEA-1069-A2D7-08002B30309D}"};
        unsigned i=0; while(i<CFG_SYSTEM_ICONS && strcmp(ids[i],name)) i++; assert(i<CFG_SYSTEM_ICONS);
        if(q.op==W32R_QUERY) {
            queries++;
            if(missing[active][i]) r.error=2;
            else { r.type=malformed ? 1 : 4; r.data_bytes=4; }
            unsigned char d[4]={(unsigned char)values[active][i],0,0,0}; memcpy((char *)out+sizeof(r),d,4);
        } else { assert(q.op==W32R_SET && q.data_bytes==4); sets++;
            if(fail_set) r.error=5;
            else { values[active][i]=data[0]; missing[active][i]=0; present[active][i]=1; assert(!data[1] && !data[2] && !data[3]); }
        }
    }
    memcpy(out,&r,sizeof(r)); *used=(uint32_t)sizeof(r)+r.data_bytes; return 0;
}
int main(void)
{
    int hidden[CFG_SYSTEM_ICONS]={0,1,0,1,1};
    assert(!cfg_icons_registry(hidden,broker,1)); assert(!handles && sets==10);
    for(unsigned b=0;b<2;b++) for(unsigned i=0;i<CFG_SYSTEM_ICONS;i++) assert(values[b][i]==hidden[i]);
    memset(hidden,0,sizeof(hidden)); assert(!cfg_icons_registry(hidden,broker,0)); assert(!handles && queries==5);
    assert(hidden[1] && hidden[3] && hidden[4] && !hidden[0]);
    missing[0][0]=1; values[1][0]=1; assert(!cfg_icons_registry(hidden,broker,0)); assert(hidden[0] && !handles);
    missing[1][0]=1; hidden[0]=0; assert(!cfg_icons_registry(hidden,broker,0)); assert(!hidden[0]);
    malformed=1; memset(hidden,0,sizeof(hidden)); assert(!cfg_icons_registry(hidden,broker,0)); assert(!hidden[1] && !handles);
    malformed=0; fail_set=1; assert(cfg_icons_registry(hidden,broker,1)==EACCES && !handles);
    /* fx-uiperf round 2: both keys without values (no icon hidden): each branch is open, INFO, close; no query */
    memset(present,0,sizeof(present)); memset(missing,0,sizeof(missing)); queries=infos=0;
    int kept[CFG_SYSTEM_ICONS]={1,0,1,0,1}; memcpy(hidden,kept,sizeof(hidden));
    assert(!cfg_icons_registry(hidden,broker,0)); assert(!handles && !queries && infos==2 && !memcmp(hidden,kept,sizeof(hidden)));
    assert(cfg_system_icon_flag("system_icon_hidden1=1\nsystem_icon_hidden1=0\n","system_icon_hidden1")==0);
    puts("PASS HKCU CLSID DWORDs in both branches, classic precedence, absent/invalid values, failure and handle cleanup");
    return 0;
}
