/* Stable IDs and trusted resource keys from config/native-layout-folders.json.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "native_folders.h"
#include "security_policy.h"
#include <ciuki/security.h>
static const struct nl_folder_definition definitions[]={
#include "native_folders.inc"
};
const struct nl_folder_definition *nl_folder(uint32_t id)
{
    for(unsigned i=0;i<sizeof(definitions)/sizeof(*definitions);i++) if(definitions[i].id==id) return &definitions[i];
    return 0;
}
int nl_folder_resolve(const struct nl_generation *g,const struct security_subject *subject,
                      uint32_t id,uint32_t uid,uint64_t generation,struct nl_folder_result *out)
{
    if(!g || !out || !g->verified || g->layout>1 || !generation || generation!=g->bundle.header.identity.generation) return -ESTALE;
    if(!subject || !security_subject_live(subject)) return -EACCES;
    const struct ciuki_credential *c=security_subject_credential(subject);
    if(!c || c->version!=1 || c->size!=64 || c->group_count>8) return -EACCES;
    const struct nl_folder_definition *f=nl_folder(id); if(!f) return -ENOENT;
    struct nl_folder_result r={.definition=f,.generation=generation};
    const char *suffix=f->path,*prefix="";
    if(suffix[0]=='P' && (!suffix[1] || suffix[1]=='/')) {
        if(!uid || (c->uid && c->uid!=uid)) return -EACCES;
        struct nl_allocation a; int e=nl_allocation_find(&g->bundle,uid,&a); if(e) return e;
        if(a.state!=1 || memcmp(a.sid,g->sid,12) || a.account_generation!=g->account_generation) return -EACCES;
        r.owner_key=a.owner_key;
        const char *root=g->layout==1?a.root:a.old_root;
        if(!*root) return -ENOENT;
        size_t n=strlen(root); if(n>=sizeof(r.path)) return -ENAMETOOLONG;
        memcpy(r.path,root,n+1); suffix++;
        /* Layout zero keeps the installed personal Desktop suffix. Other
         * relocated folders use retained per-folder aliases in L3/L5. */
        if(!g->layout) {
            switch(id) {
            case 5: suffix="/Documents/Desktop"; break;
            case 8: suffix="/Documents/Pictures"; break;
            case 9: suffix="/Documents/Music"; break;
            case 10: suffix="/Documents/Videos"; break;
            case 16: suffix="/Application Data"; break;
            case 17: suffix="/Local Settings/Application Data"; break;
            case 18: suffix="/Local Settings/Temp"; break;
            case 19: suffix="/Local Settings/Application Data/CiukiOS/Logs"; break;
            case 20: suffix="/Temporary Internet Files"; break;
            case 21: suffix="/Cookies"; break;
            case 22: suffix="/History"; break;
            default: if(id!=4 && id!=6 && id!=7 && id!=12 && id!=13 && id!=14 &&
                        (id<23 || id>32)) return -EOPNOTSUPP;
            }
        }
    } else {
        if(uid) return -EINVAL;
        if(!g->layout && !strncmp(suffix,"/CiukiOS",8) && (!suffix[8] || suffix[8]=='/')) return -EOPNOTSUPP;
        if(suffix[0]=='S' && (!suffix[1] || suffix[1]=='/')) { prefix="/CiukiOS/Shared"; suffix++; }
        else if(suffix[0]=='Y' && (!suffix[1] || suffix[1]=='/')) { prefix="/CiukiOS/System"; suffix++; }
        if(!g->layout && *prefix) return -EOPNOTSUPP; /* never invent an old default */
        if(nl_text_has(suffix,"<")) return -EOPNOTSUPP; /* unmanaged identity needs a real object */
        memcpy(r.path,prefix,strlen(prefix)+1);
    }
    size_t n=strlen(r.path),m=strlen(suffix);
    if(m>=sizeof(r.path)-n) return -ENAMETOOLONG;
    memcpy(r.path+n,suffix,m+1);
    if(!nl_path(r.path,sizeof(r.path),false)) return -EIO;
    const struct nl_table *projections=&g->bundle.tables[NL_PROJECTIONS-NL_ALIASES];
    for(uint32_t i=0;i<projections->count;i++) {
        struct nl_record projection;
        int e=nl_table_record(projections,i,&projection); if(e) return e;
        const uint8_t *p=projection.data;
        if(nl_u32(p+64)==uid && nl_u32(p+68)==id) memcpy(r.path,p+80,sizeof(r.path));
    }
    *out=r; return 0;
}
