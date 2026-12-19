/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define _POSIX_C_SOURCE 200809L
#include "registry.h"
#include "driver_pack.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <errno.h>
#include "../../src/shared/native_locations.h"
#define HEADER 40u
#define COMMITTED 0x43524731u
static const char hex[] = "0123456789abcdef";
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24; }
static void put32(uint8_t *p, uint32_t n) { for (unsigned i=0;i<4;i++) p[i]=(uint8_t)(n>>(i*8)); }
static int digit(unsigned c) { return c>='0'&&c<='9' ? (int)c-'0' : c>='a'&&c<='f' ? (int)c-'a'+10 : -1; }
static char *encode(char *p, const char *s)
{
    for (;*s;s++) {
        unsigned c=(unsigned char)*s;
        if (c<32 || c==127 || c=='\\' || c=='[' || c==']' || c=='=' || c==':') { *p++='\\';*p++='x';*p++=hex[c>>4];*p++=hex[c&15]; }
        else *p++=*s;
    }
    return p;
}
static int decode(char *out, size_t cap, const char *s, size_t n)
{
    size_t at=0;
    for (size_t i=0;i<n;i++) {
        unsigned c=(unsigned char)s[i];
        if (c=='\\') {
            if (n-i<4 || s[i+1]!='x' || digit(s[i+2])<0 || digit(s[i+3])<0) return 0;
            c=(unsigned)(digit(s[i+2])*16+digit(s[i+3]));i+=3;
        } else if (c<32 || c==127 || c=='[' || c==']' || c=='=' || c==':') return 0;
        if (!c || at+1>=cap) return 0;
        out[at++]=(char)c;
    }
    out[at]=0;return 1;
}
static char *path_text(char *p, struct wr_key *k)
{
    /* Bound path depth independently of attacker-controlled persistent text. */
    struct wr_key *stack[256]; unsigned n=0;
    for (;k;k=k->parent) { if(n==256) return NULL;stack[n++]=k; }
    while(n) { p=encode(p,stack[--n]->name);if(n) { memcpy(p,"\\x5c",4);p+=4; } }
    return p;
}
static uint8_t *serialise(struct wr_server *s, unsigned h, size_t *bytes)
{
    struct wr_hive *state=wr_hive_at(s,h);if(!state)return NULL;
    size_t expected=state->text;
    if(expected>W32R_TEXT) return NULL;
    uint8_t *buffer=calloc(1,HEADER+expected);if(!buffer)return NULL;
    char *p=(char *)buffer+HEADER;
    /* fx-sshchk decision 3: a mounted user hive is its linked keys plus the
     * keys of its file kept aside (stash), written as a user hive (kind 1). */
    struct wr_key *lists[2]={s->keys,h>=WR_HIVE_MOUNT ? s->mounts[h-WR_HIVE_MOUNT].stash : NULL};
    for(unsigned l=0;l<2;l++)
    for(struct wr_key *k=lists[l];k;k=k->next) if((l || k->hive==h) && !k->deleted) {
        *p++='[';p=path_text(p,k);if(!p){free(buffer);return NULL;}*p++=']';*p++='\n';
        for(struct wr_value *v=k->values;v;v=v->next) {
            p=encode(p,v->name);*p++='=';
            for(int i=7;i>=0;i--)*p++=hex[(v->type>>(i*4))&15];*p++=':';
            for(uint32_t i=0;i<v->bytes;i++){*p++=hex[v->data[i]>>4];*p++=hex[v->data[i]&15];}*p++='\n';
        }
    }
    if((size_t)(p-(char *)buffer)!=HEADER+expected){free(buffer);return NULL;}
    memcpy(buffer,"CRG1",4);put32(buffer+4,1);put32(buffer+8,h>=WR_HIVE_MOUNT ? 1u : h);
    uint64_t sequence=state->sequence+1;put32(buffer+12,(uint32_t)sequence);put32(buffer+16,(uint32_t)(sequence>>32));
    put32(buffer+20,(uint32_t)expected);put32(buffer+24,wr_crc(buffer+HEADER,expected));put32(buffer+28,wr_crc(buffer,28));
    *bytes=HEADER+expected;return buffer;
}
/* fx-w32fix round 2 (lead decision 2): a slot rewritten in place keeps the
 * size of its longest record, so a valid slot is at least HEADER plus its
 * declared length; the CRC-checked declared length is the record and any
 * later bytes are stale. Every CRG reader applies this rule
 * (apps/sysrecovery/regcheck.c slot_valid, scripts/test/win32_inventory.py
 * parse_hive). The record's length, 0 when the slot is not valid. */
static size_t valid(const uint8_t *b,size_t n,unsigned h,uint64_t *seq)
{
    if(n<HEADER || memcmp(b,"CRG1",4) || get32(b+4)!=1 || get32(b+8)!=h ||
       get32(b+20)>W32R_TEXT || n-HEADER<(size_t)get32(b+20) || get32(b+36) ||
       get32(b+28)!=wr_crc(b,28) || get32(b+24)!=wr_crc(b+HEADER,get32(b+20)) || get32(b+32)!=COMMITTED) return 0;
    *seq=(uint64_t)get32(b+12)|((uint64_t)get32(b+16)<<32);
    return *seq && *seq!=UINT64_MAX ? HEADER+(size_t)get32(b+20) : 0;
}
static int parse_body(struct wr_server *s,unsigned h,const uint8_t *text,size_t n,char *path)
{
    struct wr_key *key=NULL;const char *p=(const char *)text,*end=p+n;
    while(p<end) {
        const char *e=memchr(p,'\n',(size_t)(end-p));if(!e || memchr(p,0,(size_t)(e-p)))return 0;
        if(*p=='[') {
            if(e-p<2 || e[-1]!=']' || !decode(path,W32R_PATH,p+1,(size_t)(e-p-2)))return 0;
            char *component=path,*slash=strchr(component,'\\');
            if(slash)*slash=0;
            if(strcmp(component,h ? "HKU" : "HKLM"))return 0;
            if(!s->roots[h]) s->roots[h]=wr_add_key(s,NULL,component,h);
            key=s->roots[h];if(!key)return -ENOMEM;
            unsigned depth=0;
            while(slash) {
                component=slash+1;slash=strchr(component,'\\');if(slash)*slash=0;
                if(!*component || !wr_name(component) || ++depth>254)return 0;
                struct wr_key *child=wr_child(s,key,component);
                if(!child)child=wr_add_key(s,key,component,h);
                if(!child)return -ENOMEM;key=child;
            }
            if(key->seen)return 0;key->seen=1;
        } else {
            if(!key)return 0;
            const char *eq=memchr(p,'=',(size_t)(e-p));char name[W32R_NAME];
            if(!eq || e-eq<10 || eq[9]!=':' || !decode(name,sizeof(name),p,(size_t)(eq-p)) || !wr_name(name))return 0;
            for(struct wr_value *v=key->values;v;v=v->next)if(wr_equal(v->name,name))return 0;
            uint32_t type=0;for(unsigned i=1;i<=8;i++){int d=digit(eq[i]);if(d<0)return 0;type=(type<<4)|(unsigned)d;}
            size_t digits=(size_t)(e-eq-10);if(digits%2 || digits/2>W32R_DATA)return 0;
            uint8_t *data=malloc(digits/2+1);if(!data)return -ENOMEM;
            int ok=1;for(size_t i=0;i<digits;i+=2){int a=digit(eq[10+i]),b=digit(eq[11+i]);if(a<0||b<0){ok=0;break;}data[i/2]=(uint8_t)(a*16+b);}
            uint32_t err=ok?wr_put(s,key,name,type,data,(uint32_t)(digits/2)):87;free(data);if(err)return err==8?-ENOMEM:0;
        }
        p=e+1;
    }
    return s->roots[h]!=NULL;
}
static int parse(struct wr_server *s,unsigned h,const uint8_t *text,size_t n)
{
    char *path=malloc(W32R_PATH);if(!path)return 0;
    int ok=parse_body(s,h,text,n,path);free(path);return ok>0;
}
static void filename(struct wr_server *s,char *out,size_t cap,unsigned h,unsigned slot)
{
    if(h>=WR_HIVE_MOUNT&&wr_hive_loaded(s,h)){   /* fx-sshchk decision 3: the mounted profile's own file */
        snprintf(out,cap,"%s/Settings/Registry/USER.CRG.%u",s->mounts[h-WR_HIVE_MOUNT].path,slot);
        return;
    }
    if(s->secured){
        if(h&&s->user_path[0])snprintf(out,cap,"%s/Settings/Registry/USER.CRG.%u",s->user_path,slot);
        else snprintf(out,cap,"/System/Security/Registry/Machine/%s.CRG.%u",h?"USER":"SYSTEM",slot);
        return;
    }
    snprintf(out,cap,"%s%s%s.CRG.%u",h && s->user_path[0] ? s->user_path : "",
        h && s->user_path[0] ? "/" : "",h?"USER":"SYSTEM",slot);
}
uint32_t wr_commit(struct wr_server *s,unsigned h)
{
    struct wr_hive *v=wr_hive_at(s,h);if(!v||!v->dirty)return 0;
    if(v->sequence>=UINT64_MAX-1)return 1016;
    if(h>=WR_HIVE_MOUNT&&!s->mounts[h-WR_HIVE_MOUNT].prepared){
        /* fx-sshchk round 3 decision 4: a never-logged-on user's profile
         * folders are created by the first write, never by a read. */
        if(s->mount_prepare&&s->mount_prepare(s->mount_context,s->mounts[h-WR_HIVE_MOUNT].path))return 1016;
        s->mounts[h-WR_HIVE_MOUNT].prepared=1;
    }
    size_t n;uint8_t *b=serialise(s,h,&n);if(!b)return 8;
    char name[160];unsigned slot=v->sequence ? 1-v->slot : 0;filename(s,name,sizeof(name),h,slot);
    uint8_t mark[4];put32(mark,COMMITTED);
    /* fx-w32fix round 2 (lead decision 2): the same write, fsync, marker,
     * fsync order, but a slot file that exists is overwritten in place from
     * offset 0 instead of being truncated: on FAT an O_TRUNC of a non-empty
     * file publishes its entry, chain release and FSInfo behind device
     * barriers (fat.c replace; 5-6 flushes per hive commit on the host replay
     * tests/host/fs/test_registry_commit.c), on top of the two fsyncs. The
     * first write clears the old record's marker and CRC-covered header as
     * the truncation did; valid() reads only the declared length. A failed
     * in-place write forgets the size: the retry creates the file. */
    int written;
    if(v->file_bytes[slot]){
        written=s->io.patch(s->io.opaque,name,0,b,n);
        if(written)v->file_bytes[slot]=0;else if(n>v->file_bytes[slot])v->file_bytes[slot]=n;
    }else{
        written=s->io.write(s->io.opaque,name,b,n);
        if(!written)v->file_bytes[slot]=n;
    }
    int ok=!written && !s->io.sync(s->io.opaque,name) &&
           !s->io.patch(s->io.opaque,name,32,mark,4) && !s->io.sync(s->io.opaque,name);
    free(b);
    if(!ok){s->io.log(s->io.opaque,"[win32] registry commit-failed");return 1016;}
    v->sequence++;v->slot=slot;v->dirty=0;return 0;
}
/* fx-w32fix round 3 (lead decision 2): the hive as a committed slot record,
 * from memory, for a Registry Checker backup taken without the disk (Windows
 * saves a loaded hive from the registry's memory, RegSaveKey; Windows 98's
 * Registry Checker copies the hive files into its CAB). A clean hive's image
 * is its committed record (same sequence and slot); a dirty one's is the
 * record its next commit would write (sequence+1, the other slot), so a
 * restore of it loads exactly what clients saw when it was taken. */
static int hive_image(struct wr_server *s,unsigned h,uint8_t **image,size_t *bytes,unsigned *slot,int complete)
{
    *image=NULL;*bytes=0;*slot=0;
    struct wr_hive *v=WR_PERSISTENT(h)?wr_hive_at(s,h):NULL;
    if(!v||v->sequence>=UINT64_MAX-1)return -1;
    if(!v->dirty&&!v->sequence&&!complete)return 0;   /* no slot file exists */
    size_t n;uint8_t *b=serialise(s,h,&n);if(!b)return -1;
    if(!v->dirty&&v->sequence){   /* a clean committed hive is its current record */
        put32(b+12,(uint32_t)v->sequence);put32(b+16,(uint32_t)(v->sequence>>32));put32(b+28,wr_crc(b,28));
        *slot=v->slot;
    }else *slot=v->sequence ? 1-v->slot : 0;
    put32(b+32,COMMITTED);
    *image=b;*bytes=n;return 1;
}
int wr_hive_image(struct wr_server *s,unsigned h,uint8_t **image,size_t *bytes,unsigned *slot)
{ return hive_image(s,h,image,bytes,slot,0); }
/* A transaction cannot encode a never-written profile as an absent baseline:
 * its first torn slot would otherwise have nothing valid to recover. Capture
 * the complete in-memory tree as a committed sequence-1 record even when that
 * tree is clean. This is serialization only; no live state or disk is changed. */
int wr_ndp_baseline_image(struct wr_server *s,unsigned h,uint8_t **image,size_t *bytes,unsigned *slot)
{ return hive_image(s,h,image,bytes,slot,1); }
int wr_ndp_profile_valid(const char *profile)
{
    if(!profile) return 0;
    size_t length=0;while(length<64 && profile[length]) length++;
    if(length==64) return 0;
    if(nl_location_native_path(profile)) return 1;
    const char base[]="/Windows/Profiles/";
    if(strncmp(profile,base,sizeof(base)-1)) return 0;
    const char *name=profile+sizeof(base)-1;size_t n=strlen(name);
    if(!n || name[0]==' ' || name[n-1]==' ' || name[n-1]=='.' || strstr(name,"..")) return 0;
    for(size_t i=0;i<n;i++) if((unsigned char)name[i]<32 || (unsigned char)name[i]>126 ||
        strchr("\"/\\[]:|<>+=;?,*",name[i])) return 0;
    return 1;
}
/* Unlike the ordinary load fallback, repair must distinguish an allocation
 * failure from corrupt input: failing to parse the sole VALID slot in low
 * memory must never authorize overwriting it with a baseline. */
static int ndp_record_valid(const uint8_t *image,size_t bytes,unsigned kind,int exact)
{
    uint64_t sequence=0;size_t record=valid(image,bytes,kind,&sequence);
    if(!record || (exact && record!=bytes)) return -EILSEQ;
    struct wr_server *candidate=calloc(1,sizeof(*candidate));char *path=malloc(W32R_PATH);
    if(!candidate || !path) { free(candidate);free(path);return -ENOMEM; }
    int parsed=parse_body(candidate,kind,image+HEADER,record-HEADER,path);
    wr_destroy(candidate);free(candidate);free(path);
    return parsed>0?0:parsed<0?parsed:-EILSEQ;
}
int wr_ndp_baseline_valid(const uint8_t *image,size_t bytes,unsigned kind)
{
    if(!image || bytes>W32R_TEXT+HEADER || kind>1) return -EINVAL;
    return ndp_record_valid(image,bytes,kind,1);
}
int wr_ndp_seed_baseline(const struct wr_io *io,const char *profile,unsigned kind,
                         const uint8_t *image,size_t bytes,unsigned slot)
{
    if(!io || !io->read || !io->write || !io->patch || !io->sync || slot>1 || kind>1 ||
       (kind?!wr_ndp_profile_valid(profile):profile && *profile)) return -EINVAL;
    int e=wr_ndp_baseline_valid(image,bytes,kind);if(e) return e;
    int usable=0;char target[160]={0};
    for(unsigned i=0;i<2;i++) {
        char name[160];
        if(kind) snprintf(name,sizeof(name),"%s/Settings/Registry/USER.CRG.%u",profile,i);
        else snprintf(name,sizeof(name),"/System/Security/Registry/Machine/SYSTEM.CRG.%u",i);
        if(i==slot) strcpy(target,name);
        uint8_t *current=NULL;size_t n=0;int status=io->read(io->opaque,name,&current,&n);
        if(status<0) { free(current);return -EIO; }
        if(status>0) {
            e=current && n<=W32R_TEXT+HEADER?ndp_record_valid(current,n,kind,0):-EILSEQ;
            free(current);
            if(e && e!=-EILSEQ) return e;
            if(!e) usable=1;
        } else free(current);
    }
    /* A current valid record (before OR after apply) is per-object replay's
     * authority. Never restore a complete baseline over unrelated writes. */
    if(usable) return 0;
    uint8_t *uncommitted=malloc(bytes);if(!uncommitted) return -ENOMEM;
    memcpy(uncommitted,image,bytes);memset(uncommitted+32,0,4);
    int failed=io->write(io->opaque,target,uncommitted,bytes) || io->sync(io->opaque,target) ||
        io->patch(io->opaque,target,32,image+32,4) || io->sync(io->opaque,target);
    memset(uncommitted,0,bytes);free(uncommitted);
    return failed?-EIO:1;
}
int wr_load_hive(struct wr_server *s,unsigned h)
{
    {
        uint8_t *b[2]={NULL,NULL};size_t n[2]={0,0};uint64_t seq[2]={0,0};int status[2],ok[2]={0,0};
        /* upd13c: two whole servers (with fx-pointprint's connection table)
         * exceed the SDK's 4096-byte frame limit on the stack: heap them. */
        struct wr_server *candidate=calloc(2,sizeof(*candidate));
        if(!candidate)return 0;
        for(unsigned i=0;i<2;i++) {
            char name[160];filename(s,name,sizeof(name),h,i);status[i]=s->io.read(s->io.opaque,name,&b[i],&n[i]);
            if(status[i]<0){free(b[0]);free(b[1]);wr_destroy(&candidate[0]);wr_destroy(&candidate[1]);free(candidate);return 0;}
            size_t record=status[i]>0 ? valid(b[i],n[i],h,&seq[i]) : 0;
            if(record)ok[i]=parse(&candidate[i],h,b[i]+HEADER,record-HEADER);
        }
        int chosen=ok[1]&&(!ok[0]||seq[1]>seq[0])?1:ok[0]?0:-1;
        if((status[0]>0&&!ok[0])||(status[1]>0&&!ok[1]))s->io.log(s->io.opaque,"[win32] registry invalid-slot fallback");
        if(chosen<0) {
            if(status[0]||status[1]){free(b[0]);free(b[1]);wr_destroy(&candidate[0]);wr_destroy(&candidate[1]);free(candidate);return 0;}
            s->roots[h]=wr_add_key(s,NULL,h?"HKU":"HKLM",h);if(!s->roots[h]){free(candidate);return 0;}
        } else {
            struct wr_server *c=&candidate[chosen];s->roots[h]=c->roots[h];
            struct wr_key **tail=&s->keys;while(*tail)tail=&(*tail)->next;*tail=c->keys;c->keys=NULL;
            s->hive[h]=c->hive[h];s->hive[h].sequence=seq[chosen];s->hive[h].slot=(unsigned)chosen;s->hive[h].dirty=0;
        }
        /* fx-w32fix round 2: the slot files that exist are rewritten in place */
        for(unsigned i=0;i<2;i++)s->hive[h].file_bytes[i]=status[i]>0 ? (n[i] ? n[i] : 1) : 0;
        free(b[0]);free(b[1]);wr_destroy(&candidate[0]);wr_destroy(&candidate[1]);free(candidate);
    }
    return 1;
}
int wr_load(struct wr_server *s)
{
    for (unsigned h=0;h<2;h++) if (!wr_load_hive(s,h)) return 0;
    wr_hive_pending(s);   /* fx-xf5: a RegReplaceKey of HKEY_LOCAL_MACHINE takes effect at this start */
    wr_loaded_restore(s); /* fx-xf5 round 2: the changed loaded hives come back */
    s->roots[2]=wr_add_key(s,NULL,"HKCC",2);s->roots[3]=wr_add_key(s,NULL,"HKDD",3);
    if(!s->roots[2] || !s->roots[3] || !wr_defaults(s,640,480,16))return 0;
    /* fx-safedisc round 2 (D3): the CD-ROM drives' Configuration Manager
     * keys, volatile, made at each start as Windows 98 makes them. A drive
     * that cannot be published is logged; the registry starts regardless. */
    struct wr_cd_drive drives[WR_CD_DRIVES];
    if(!wr_hardware(s,drives,wr_cd_probe(drives,WR_CD_DRIVES)))s->io.log(s->io.opaque,"[win32] registry cd-enum incomplete");
    return 1;
}

/* Load and validate the new hive before replacing any active identity.
 * A profile change is a G3 boundary: all announced Win32 programs end first. */
static int profile_name(const char *s)
{
    size_t n=strlen(s); if (n>=32) return 0;
    for (size_t i=0;i<n;i++) if (!((s[i]>='a' && s[i]<='z') ||
        (s[i]>='A' && s[i]<='Z') || (s[i]>='0' && s[i]<='9') || s[i]=='_' || s[i]=='-')) return 0;
    return 1;
}
static struct wr_key *profile_key(struct wr_server *s,const char *path)
{
    struct wr_key *k=s->roots[1]; char part[256];
    while (*path) {
        const char *end=strchr(path,'\\'); size_t n=end ? (size_t)(end-path) : strlen(path);
        if (!n || n>=sizeof(part)) return NULL;
        memcpy(part,path,n); part[n]=0;
        struct wr_key *next=wr_child(s,k,part);
        k=next ? next : wr_add_key(s,k,part,1); if (!k) return NULL;
        if (!end) break; path=end+1;
    }
    return k;
}
static uint32_t profile_folders(struct wr_server *s,const char *root)
{
    char padded[64]={0}; if(strlen(root)<sizeof(padded)) memcpy(padded,root,strlen(root));
    bool native=nl_location_native_root(padded);
    /* sec-user-05: "Local AppData" (CSIDL_LOCAL_APPDATA) for profile hives
     * only; integ9: WinINet repositories follow the Windows 98 profile root. */
    static const char *const names[]={"Personal","Desktop","Programs","Start Menu","Favorites", "AppData","Recent","SendTo","Templates","Startup","Local AppData","Cache","Cookies","History","My Pictures","My Music","My Video","NetHood","PrintHood"};
    static const char *const suffix[]={"Documents","Documents/Desktop","Start Menu/Programs","Start Menu","Favorites", "Application Data","Recent","SendTo","Templates","Start Menu/Programs/StartUp","Local Settings/Application Data","Temporary Internet Files","Cookies","History"};
    static const unsigned ids[]={6,5,13,12,23,16,24,25,26,14,17,20,21,22,8,9,10,27,28};
    for (unsigned u=0;u<2;u++) {
        struct wr_key *k=profile_key(s,u ? ".DEFAULT\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders" :
            ".DEFAULT\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders");
        if (!k) return 8;
        for (unsigned i=0;i<sizeof(names)/sizeof(*names);i++) {
            char path[260]; uint8_t wide[520];
            if(!native && i>=sizeof(suffix)/sizeof(*suffix)) continue;
            if (!*root && i==10) continue; /* sec-user-05: profile hives only */
            if(native && u) snprintf(path,sizeof(path),"%%USERPROFILE%%%s",nl_name_profile_suffix(ids[i],true));
            else if(native) snprintf(path,sizeof(path),"C:%s%s",root,nl_name_profile_suffix(ids[i],true));
            else if (*root) snprintf(path,sizeof(path),"C:%s/%s",root,suffix[i]);
            else if (i==0) snprintf(path,sizeof(path),"C:/Documents");
            else if (i==1) snprintf(path,sizeof(path),"C:/WINDOWS/Desktop");
            else snprintf(path,sizeof(path),"C:/WINDOWS/%s",suffix[i]);
            size_t n=strlen(path)+1;
            for (size_t b=0;b<n;b++) { wide[b*2]=(uint8_t)(path[b]=='/' ? '\\' : path[b]); wide[b*2+1]=0; }
            uint32_t e=wr_put(s,k,names[i],native && u?2:1,wide,(uint32_t)n*2); if (e) return e;
        }
    }
    return 0;
}
/* --- fx-layout L5: layout projection of the two Explorer key families.
 * An installed system's hives were written for the layout the machine had
 * when they were created. When a session of the other layout selects its
 * profile, a value that still is the managed default of the old layout is
 * replaced by the same folder's default of the session's layout, in both
 * "Shell Folders" (REG_SZ, expanded) and "User Shell Folders" (native:
 * REG_EXPAND_SZ on %USERPROFILE% / %ALLUSERSPROFILE%, as Windows publishes
 * them; Raymond Chen, "The long and sad story of the Shell Folders key").
 * Anything else is an application's or the user's redirection and stays:
 * an absent value, a deleted key, a path outside the managed shape. No hive
 * is rewritten; a hive whose values already match is not dirtied, so a
 * layout-0 machine's hives are unchanged. ProgramFilesDir, CommonFilesDir,
 * SystemRoot and MediaPath keep their compatibility spellings on both
 * layouts (defaults.c) and are not touched. Values are locations only. */
static const char explorer_shell[]="Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders";
static const char explorer_user[]="Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\User Shell Folders";
static const struct { const char *name; unsigned id; } personal_values[]={
    {"Personal",6},{"Desktop",5},{"Programs",13},{"Start Menu",12},{"Favorites",23},{"AppData",16},{"Recent",24},
    {"SendTo",25},{"Templates",26},{"Startup",14},{"Local AppData",17},{"Cache",20},{"Cookies",21},{"History",22},
    {"My Pictures",8},{"My Music",9},{"My Video",10},{"NetHood",27},{"PrintHood",28}};
/* The all-users values of HKLM; LEGACY is the layout-0 default defaults.c
 * seeds (NULL: the value exists on a native machine only). */
static const struct { const char *name; unsigned id; const char *legacy; } common_values[]={
    {"Common Desktop",34,"C:\\WINDOWS\\Desktop"},{"Common Programs",36,"C:\\WINDOWS\\Start Menu\\Programs"},
    {"Common Start Menu",35,"C:\\WINDOWS\\Start Menu"},{"Common Startup",37,"C:\\WINDOWS\\Start Menu\\Programs\\StartUp"},
    {"Common AppData",44,"C:\\WINDOWS\\Application Data"},{"Common Documents",38,"C:\\Documents"},
    {"Common Favorites",42,NULL},{"Common Templates",43,NULL},{"CommonMusic",40,NULL},{"CommonPictures",39,NULL},
    {"CommonVideo",41,NULL}};
static struct wr_value *value_of(struct wr_key *k,const char *name)
{
    for(struct wr_value *v=k?k->values:NULL;v;v=v->next)if(wr_equal(v->name,name))return v;
    return NULL;
}
/* TEXT (ASCII, '/' or '\\' separators) against the head of a string value,
 * case-insensitively; returns the number of UTF-16 units matched or 0. */
static size_t value_head(const struct wr_value *v,size_t at,const char *text)
{
    size_t units=v->bytes/2,n=strlen(text);
    if(at>units || n>units-at)return 0;
    for(size_t i=0;i<n;i++) {
        unsigned a=v->data[(at+i)*2],b=(unsigned char)(text[i]=='/'?'\\':text[i]);
        if(v->data[(at+i)*2+1])return 0;
        if(a>='A'&&a<='Z')a+=32;if(b>='A'&&b<='Z')b+=32;
        if(a!=b)return 0;
    }
    return n;
}
static int value_string(const struct wr_value *v)
{ return (v->type==1||v->type==2) && v->bytes>=2 && !(v->bytes&1) && !v->data[v->bytes-2] && !v->data[v->bytes-1]; }
/* The whole value is PREFIX, optionally one path component, then SUFFIX. */
static int value_shape(const struct wr_value *v,const char *prefix,int component,const char *suffix)
{
    if(!value_string(v))return 0;
    size_t units=v->bytes/2-1,at=value_head(v,0,prefix);
    if(!at)return 0;
    if(component) {
        size_t start=at;
        while(at<units && !v->data[at*2+1] && v->data[at*2]!='\\' && v->data[at*2]!='/')at++;
        if(at==start)return 0;
    }
    size_t n=strlen(suffix);
    return units-at==n && (!n || value_head(v,at,suffix)==n);
}
static uint32_t value_text(struct wr_server *s,struct wr_key *k,const char *name,uint32_t type,const char *a,const char *b)
{
    char path[260];uint8_t wide[520];
    int n=snprintf(path,sizeof(path),"%s%s",a,b);
    if(n<0||(size_t)n>=sizeof(path))return 206;
    for(int i=0;i<=n;i++){wide[i*2]=(uint8_t)(path[i]=='/'?'\\':path[i]);wide[i*2+1]=0;}
    return wr_put(s,k,name,type,wide,(uint32_t)(n+1)*2);
}
/* HKCU of the profile at ROOT, in the candidate server that holds its hive.
 * The user's keys are the one branch below HKU that the hive file carries:
 * ".DEFAULT" as w32srv stores it, the account's SID once the SYSTEM broker
 * has bound it (apps/registry/broker.c rb_bind_hive). */
static uint32_t project_personal(struct wr_server *s,const char *root,bool native)
{
    char drive_root[140];snprintf(drive_root,sizeof(drive_root),"C:%s",root);
    for(struct wr_key *branch=s->keys;branch;branch=branch->next)
    for(unsigned u=0;u<2 && branch->hive==1 && branch->parent==s->roots[1] && !branch->deleted;u++) {
        struct wr_key *k=branch;
        static const char *const parts[]={"Software","Microsoft","Windows","CurrentVersion","Explorer"};
        for(unsigned i=0;k && i<sizeof(parts)/sizeof(*parts);i++)k=wr_child(s,k,parts[i]);
        if(k)k=wr_child(s,k,u?"User Shell Folders":"Shell Folders");
        if(!k)continue;
        for(unsigned i=0;i<sizeof(personal_values)/sizeof(*personal_values);i++) {
            struct wr_value *v=value_of(k,personal_values[i].name);
            const char *from=nl_name_profile_suffix(personal_values[i].id,!native);
            const char *to=nl_name_profile_suffix(personal_values[i].id,native);
            if(!v||!from||!to)continue;
            int managed=native ? value_shape(v,"C:\\Windows\\Profiles\\",1,from)
                               : value_shape(v,"C:\\CiukiOS\\Users\\",1,from)||value_shape(v,"%USERPROFILE%",0,from);
            /* fx-scinst: before Wine patch 0049 the reused shell32 expanded a
             * native "User Shell Folders" value on %USERPROFILE% as its own
             * default profile tree (ProfileList ProfilesDirectory C:\users +
             * the user name, possibly empty) and wrote that into "Shell
             * Folders". Such a value is the managed default gone wrong, never a
             * redirection: the session's own folder replaces it. */
            if(native && !u && !managed)
                managed=value_shape(v,"C:\\users\\",1,to)||value_shape(v,"C:\\users",0,to);
            if(!managed)continue;
            uint32_t e=native&&u ? value_text(s,k,personal_values[i].name,2,"%USERPROFILE%",to)
                                 : value_text(s,k,personal_values[i].name,1,drive_root,to);
            if(e)return e;
        }
    }
    return 0;
}
/* HKLM all-users values, in the live server. */
static uint32_t project_common(struct wr_server *s,bool native)
{
    const char *shared=nl_name_machine_path(33,true);size_t shared_n=strlen(shared);
    for(unsigned u=0;u<2;u++) {
        struct wr_key *k=wr_walk(s,0,u?explorer_user:explorer_shell);
        if(!k)continue;
        /* The values a legacy hive never had are added in the pass that
         * moves the machine's own Common Desktop default, once. */
        struct wr_value *desktop=value_of(k,common_values[0].name);
        int first=native && desktop && value_shape(desktop,common_values[0].legacy,0,"");
        for(unsigned i=0;i<sizeof(common_values)/sizeof(*common_values);i++) {
            struct wr_value *v=value_of(k,common_values[i].name);
            const char *location=nl_name_machine_path(common_values[i].id,true);
            char expanded[140];snprintf(expanded,sizeof(expanded),"C:%s",location);
            uint32_t e=0;
            if(native) {
                int legacy=v ? common_values[i].legacy && value_shape(v,common_values[i].legacy,0,"") : first && !common_values[i].legacy;
                /* fx-scinst: the reused shell's former %ALLUSERSPROFILE% default
                 * (ProfileList "Public", C:\users\Public) in "Shell Folders". */
                if(v && !u && !legacy)legacy=value_shape(v,"C:\\users\\Public",0,location+shared_n);
                if(!legacy)continue;
                e=u ? value_text(s,k,common_values[i].name,2,"%ALLUSERSPROFILE%",location+shared_n)
                    : value_text(s,k,common_values[i].name,1,expanded,"");
            } else {
                if(!v || !(value_shape(v,expanded,0,"")||value_shape(v,"%ALLUSERSPROFILE%",0,location+shared_n)))continue;
                e=common_values[i].legacy ? value_text(s,k,common_values[i].name,1,common_values[i].legacy,"")
                                          : wr_remove_value(s,k,common_values[i].name);
            }
            if(e)return e;
        }
    }
    return 0;
}
/* --- end fx-layout L5 --- */
static uint32_t clear_template_startup(struct wr_server *s)
{
    static const char *const queues[]={"Run","RunOnce","RunServices","RunServicesOnce"};
    for(unsigned i=0;i<sizeof(queues)/sizeof(*queues);i++){
        char path[128];snprintf(path,sizeof(path),".DEFAULT\\Software\\Microsoft\\Windows\\CurrentVersion\\%s",queues[i]);
        struct wr_key *k=wr_walk(s,1,path);
        while(k&&k->values){uint32_t e=wr_remove_value(s,k,k->values->name);if(e)return e;}
    }
    return 0;
}
/* ---- fx-sshchk lead decision 3 and round 3: other users' hives ----
 * A mounted hive is the profile's USER.CRG pair (the same slots, header and
 * commit protocol as the primary's). Only its HKU\<SID> branch is linked
 * under HKU; the file's other keys stay in the mount's stash and are written
 * back with it. The number of mounts is not fixed (round 3 decision 1): the
 * records grow on demand and the broker decides when an unused one goes. */
static void free_key(struct wr_key *k)
{
    while (k->values) { struct wr_value *v=k->values; k->values=v->next; free(v->name); free(v->data); free(v); }
    free(k->name); free(k);
}
static int under(const struct wr_key *k,const struct wr_key *top)
{
    for (;k;k=k->parent) if (k==top) return 1;
    return 0;
}
int wr_mount_find(const struct wr_server *s,const char *branch)
{
    if (!s->mounts || !branch) return -1;
    for (unsigned m=0;m<s->mount_count;m++) if (s->mounts[m].used && wr_equal(s->mounts[m].branch,branch)) return (int)m;
    return -1;
}
int wr_mount_held(const struct wr_server *s,unsigned m)
{
    if (!s->mounts || m>=s->mount_count || !s->mounts[m].used) return 0;
    for (const struct wr_handle *h=s->handles;h;h=h->next) if (h->key->hive==WR_HIVE_MOUNT+m) return 1;
    return 0;
}
size_t wr_mount_size(const struct wr_server *s,unsigned m)
{
    return s->mounts && m<s->mount_count && s->mounts[m].used ? s->mounts[m].state.text : 0;
}
/* A free record, growing the table (doubling) when every record is used. */
static uint32_t mount_slot(struct wr_server *s,unsigned *out)
{
    for (unsigned m=0; s->mounts && m<s->mount_count; m++) if (!s->mounts[m].used) { *out=m; return 0; }
    unsigned n=s->mount_count ? s->mount_count*2 : 4;
    size_t bytes=(size_t)n*sizeof(struct wr_mount);
    if (n<s->mount_count || n>WR_HIVE_FILE-WR_HIVE_MOUNT || bytes/sizeof(struct wr_mount)!=n) return 8;   /* fx-xf5: below the loaded hives */
    struct wr_mount *grown=realloc(s->mounts,bytes); if (!grown) return 8;
    memset(grown+s->mount_count,0,(n-s->mount_count)*sizeof(*grown));
    *out=s->mount_count; s->mounts=grown; s->mount_count=n; return 0;
}
/* A loaded branch name among HKU's children other than the primary file's. */
static int branch_taken(const struct wr_server *s,const char *name,int except)
{
    int m=wr_mount_find(s,name);
    return m>=0 && m!=except;
}
/* Round 3 decision 2: the primary hive's user branch `own` becomes mount m
 * in place. Its keys are retagged and stay in the tree, so every open handle
 * into them keeps working; the file's other keys (its HKU root, .DEFAULT)
 * move to the mount's stash. Leaves no hive-1 key; the caller installs the
 * next primary hive and relinks the branches that hung from the old root. */
static void demote(struct wr_server *s,unsigned m,uint32_t uid,struct wr_key *own)
{
    unsigned h=WR_HIVE_MOUNT+m; struct wr_mount *x=&s->mounts[m];
    *x=(struct wr_mount){.uid=uid,.used=1,.created=!s->hive[1].sequence,.prepared=s->hive[1].sequence!=0,
                         .used_at=s->now,.state=s->hive[1]};
    strcpy(x->path,s->user_path); strcpy(x->branch,own->name);
    struct wr_key **at=&s->keys,**tail=&x->stash;
    while (*at) {
        struct wr_key *k=*at;
        if (k->hive!=1) { at=&k->next; continue; }
        k->hive=h;
        if (under(k,own)) { at=&k->next; continue; }
        *at=k->next; k->next=NULL; *tail=k; tail=&k->next;
    }
    memset(&s->hive[1],0,sizeof(s->hive[1]));
}
/* The inverse: mount m becomes the primary hive in place; its stash's root
 * becomes HKU. The caller removed or demoted the previous primary first. */
static void promote(struct wr_server *s,unsigned m)
{
    unsigned h=WR_HIVE_MOUNT+m; struct wr_mount *x=&s->mounts[m];
    struct wr_key *root=NULL;
    for (struct wr_key *k=x->stash;k;k=k->next) { k->hive=1; if (!k->parent) root=k; }
    for (struct wr_key *k=s->keys;k;k=k->next) if (k->hive==h) k->hive=1;
    struct wr_key **tail=&s->keys; while (*tail) tail=&(*tail)->next; *tail=x->stash;
    s->roots[1]=root; s->hive[1]=x->state;
    memset(x,0,sizeof(*x));
}
/* Branches that hung from the previous HKU root hang from the new one. */
static void relink(struct wr_server *s,struct wr_key *old_root)
{
    if (!old_root || old_root==s->roots[1]) return;
    for (struct wr_key *k=s->keys;k;k=k->next) if (k->parent==old_root) k->parent=s->roots[1];
}
/* mode 0: wr_select_profile (desktop w32srv, tests): no client may hold the
 * hive. mode 1: the broker's switch (round 3 decision 2): the previous
 * primary branch `own` (account old_uid) is demoted in place, and `target`
 * (a mount, or -1) is promoted in place; no user's handles close (without
 * `own` only the handles into the replaced template keys do). */
static uint32_t select_profile(struct wr_server *s,const char *name,const char *root,int mode,int target,
                               struct wr_key *own,uint32_t old_uid)
{
    if (!profile_name(name) || strlen(root)>=sizeof(s->user_path)) return 87;
    if (*root) {
        if(!*name) return 87;
        char padded[64]={0}; if(strlen(root)<sizeof(padded)) memcpy(padded,root,strlen(root));
        if(!nl_location_native_root(padded)) {
        const char *base="/Windows/Profiles/";size_t n=strlen(base);
        if(!*name||strncmp(root,base,n)||!root[n])return 87;
        if(root[n]=='u'){
            if(strlen(root)!=n+9)return 87;
            for(const char *p=root+n+1;*p;p++)if(!((*p>='0'&&*p<='9')||(*p>='a'&&*p<='f')||(*p>='A'&&*p<='F')))return 87;
        }else for(const char *p=root+n;*p;p++)if(*p<'0'||*p>'9')return 87;
        }
    }
    if (!strcmp(s->user_name,name) && !strcmp(s->user_path,root)) return 0;
    if (target>=0 && (!s->mounts || (unsigned)target>=s->mount_count || !s->mounts[target].used ||
                      strcmp(s->mounts[target].path,root))) return 87;
    /* fx-sshchk decision 3: handles into other users' mounted hives stay;
     * round 3: in the broker's switch the primary's own handles stay too
     * (demoted with it), unless there is no user branch to demote. */
    int primary_handles=0;
    for (struct wr_handle *h=s->handles;h;h=h->next)
        if (!mode && h->key->hive<WR_HIVE_MOUNT) primary_handles=1;
    if (!mode && (s->live_count || primary_handles || s->profile_owner)) return 170;
    /* fx-layout L5: the session's committed root names the machine's layout;
     * a profile-less selection (logoff, bootstrap) projects nothing. */
    bool native_session=false;
    if (*root) {
        char padded[64]={0}; memcpy(padded,root,strlen(root)<sizeof(padded)?strlen(root):0);
        native_session=nl_location_native_root(padded);
        uint32_t projected=project_common(s,native_session); if (projected) return projected;
    }
    uint32_t e=wr_flush(s); if (e) return e;
    unsigned slot=0;
    if (own) { e=mount_slot(s,&slot); if (e) return e; }
    struct wr_server *c=NULL;
    if (target>=0) {
        /* The promoted file's other branches must not collide with a loaded one. */
        struct wr_mount *x=&s->mounts[target];
        for (struct wr_key *k=x->stash;k;k=k->next)
            if (k->parent && !k->parent->parent && (branch_taken(s,k->name,target) || (own && wr_equal(k->name,own->name)))) return 183;
        if (!x->state.sequence) {   /* a default profile never written: the logon writes it */
            x->state.dirty=1; x->state.dirty_since=s->now;
            e=wr_commit(s,WR_HIVE_MOUNT+(unsigned)target); if (e) return e;
        }
    } else {
        c=calloc(1,sizeof(*c)); if (!c) return 8;
        c->io=s->io; c->now=s->now; c->secured=s->secured; strcpy(c->user_path,root);
        if (!wr_load_hive(c,1)) { wr_destroy(c); free(c); return 1016; }
        int created=!c->hive[1].sequence;
        for (unsigned m=0; s->mounts && m<s->mount_count; m++)   /* a branch another mount owns */
            if (s->mounts[m].used && wr_child(c,c->roots[1],s->mounts[m].branch)) { wr_destroy(c); free(c); return 183; }
        if (own && wr_child(c,c->roots[1],own->name)) { wr_destroy(c); free(c); return 183; }
        if (*root && created) {
            /* No profile slots: discard its empty root and copy the default hive.
             * Corrupt existing slots fail above and are never replaced by defaults. */
            wr_destroy(c); c->io=s->io; c->now=s->now; c->secured=s->secured;
            if (!wr_load_hive(c,1)) { wr_destroy(c); free(c); return 1016; }
            strcpy(c->user_path,root); c->hive[1].sequence=0; c->hive[1].slot=0; c->hive[1].dirty=1;
            c->hive[1].file_bytes[0]=c->hive[1].file_bytes[1]=0;   /* the template's files are not the profile's */
        }
        /* Templates provide preferences, never ownership of deferred commands. */
        e=created&&s->secured ? clear_template_startup(c) : 0;
        if(!e)e=created ? profile_folders(c,root) : *root ? project_personal(c,root,native_session) : 0;
        if (!e) e=wr_commit(c,1);
        if (e) { wr_destroy(c); free(c); return e; }
    }
    /* Nothing fails from here on. */
    struct wr_key *old_root=s->roots[1];
    if (own) demote(s,slot,old_uid,own);
    else {
        /* No user hive to keep (the machine template before the first
         * logon, or the same user's profile moving): handles into the keys
         * that go are closed, as at their owner's exit; the others stay. */
        struct wr_handle **hat=&s->handles;
        while (*hat) { struct wr_handle *h=*hat; if (h->key->hive==1) { *hat=h->next; free(h); } else hat=&h->next; }
        struct wr_key **at=&s->keys;
        while (*at) {
            struct wr_key *k=*at;
            if (k->hive!=1) { at=&k->next; continue; }
            *at=k->next; free_key(k);
        }
    }
    if (target>=0) promote(s,(unsigned)target);
    else {
        struct wr_key **at=&s->keys; while (*at) at=&(*at)->next;
        *at=c->keys; c->keys=NULL;
        s->roots[1]=c->roots[1]; s->hive[1]=c->hive[1];
        free(c);
    }
    relink(s,old_root);   /* the mounted (and just demoted) branches hang from the new HKU */
    strcpy(s->user_path,root); strcpy(s->user_name,name);
    if (s->shell_profile) s->shell_profile(s->shell,root);
    return 0;
}
uint32_t wr_select_profile(struct wr_server *s,const char *name,const char *root)
{
    return select_profile(s,name,root,0,-1,NULL,0);
}
uint32_t wr_switch_profile(struct wr_server *s,const char *name,const char *root,
                           const char *new_branch,uint32_t old_uid,const char *old_branch)
{
    if (!s || !name || !root || !new_branch || !old_branch) return 87;
    int target=s->secured ? wr_mount_find(s,new_branch) : -1;
    struct wr_key *own=NULL;
    if (s->secured && old_uid && *old_branch && !wr_equal(old_branch,".DEFAULT") && s->user_path[0] &&
        strlen(old_branch)<sizeof(s->mounts[0].branch) && strlen(s->user_path)<sizeof(s->mounts[0].path) &&
        !wr_equal(old_branch,new_branch))
        own=wr_child(s,s->roots[1],old_branch);
    return select_profile(s,name,root,1,target,own,old_uid);
}
uint32_t wr_mount_profile(struct wr_server *s,uint32_t uid,const char *branch,const char *root,unsigned *slot)
{
    if (!s || !slot || !s->secured || !uid || !branch || !root || !*root || strlen(branch)>=sizeof(s->mounts[0].branch) ||
        strlen(root)>=sizeof(s->mounts[0].path) || !wr_name(branch) || strchr(branch,'\\') || wr_equal(branch,".DEFAULT") || !s->roots[1]) return 87;
    int found=wr_mount_find(s,branch);
    if (found>=0) { *slot=(unsigned)found; s->mounts[found].used_at=s->now; return 183; }
    if (wr_child(s,s->roots[1],branch)) { *slot=UINT_MAX; return 183; }
    unsigned m=0; uint32_t e=mount_slot(s,&m); if (e) return e;
    struct wr_server *c=calloc(1,sizeof(*c)); if (!c) return 8;
    c->io=s->io; c->now=s->now; c->secured=1; strcpy(c->user_path,root);
    if (!wr_load_hive(c,1)) { wr_destroy(c); free(c); return 1016; }
    int created=!c->hive[1].sequence;
    char padded[64]={0}; memcpy(padded,root,strlen(root)<sizeof(padded)?strlen(root):0);
    bool native=nl_location_native_root(padded);
    if (created) {
        /* A user who never logged on: the default user profile answers
         * (the machine USER.CRG template), written to the profile only when
         * something in it changes; nothing is created by a read. */
        wr_destroy(c); c->io=s->io; c->now=s->now; c->secured=1;
        if (!wr_load_hive(c,1)) { wr_destroy(c); free(c); return 1016; }
        strcpy(c->user_path,root);
        e=clear_template_startup(c);
        if (!e) e=profile_folders(c,root);
    } else e=project_personal(c,root,native);
    struct wr_key *own=e ? NULL : wr_child(c,c->roots[1],branch);
    int renamed=0;
    if (!e && !own) {
        own=wr_child(c,c->roots[1],".DEFAULT");
        if (!own) e=2;
        else {   /* the template's branch becomes the account's, as rb_bind_hive does */
            char *name=strdup(branch); if (!name) e=8;
            else {
                size_t count=0,old=strlen(own->name),now=strlen(branch);
                for (struct wr_key *k=c->keys;k;k=k->next) if (under(k,own)) count++;
                free(own->name); own->name=name;
                c->hive[1].text=c->hive[1].text+count*now-count*old;
                renamed=1;
            }
        }
    }
    if (!e && c->hive[1].text>W32R_TEXT) e=8;
    if (e) { wr_destroy(c); free(c); return e; }
    unsigned h=WR_HIVE_MOUNT+m;
    struct wr_key *linked=NULL,**linked_tail=&linked,*stash=NULL,**stash_tail=&stash;
    while (c->keys) {
        struct wr_key *k=c->keys; c->keys=k->next; k->next=NULL; k->hive=h;
        if (under(k,own)) { *linked_tail=k; linked_tail=&k->next; }
        else { *stash_tail=k; stash_tail=&k->next; }
    }
    own->parent=s->roots[1];
    struct wr_key **tail=&s->keys; while (*tail) tail=&(*tail)->next; *tail=linked;
    struct wr_mount *x=&s->mounts[m];
    *x=(struct wr_mount){.uid=uid,.used=1,.created=created,.prepared=!created,.used_at=s->now,.state=c->hive[1],.stash=stash};
    if (created) { x->state.sequence=0; x->state.slot=0; x->state.dirty=0; x->state.file_bytes[0]=x->state.file_bytes[1]=0; }
    else if (renamed || x->state.dirty) { x->state.dirty=1; x->state.dirty_since=s->now; }
    strcpy(x->path,root); strcpy(x->branch,branch);
    free(c);
    *slot=m; return 0;
}
uint32_t wr_unmount_profile(struct wr_server *s,unsigned m)
{
    if (!s || !s->mounts || m>=s->mount_count || !s->mounts[m].used) return 87;
    if (wr_mount_held(s,m)) return 170;   /* round 3: an open handle keeps the hive loaded */
    unsigned h=WR_HIVE_MOUNT+m;
    uint32_t e=wr_commit(s,h); if (e) return e;   /* a hive that cannot be written stays loaded */
    struct wr_key **k=&s->keys;
    while (*k) {
        struct wr_key *x=*k;
        if (x->hive!=h) { k=&x->next; continue; }
        *k=x->next; free_key(x);
    }
    while (s->mounts[m].stash) { struct wr_key *x=s->mounts[m].stash; s->mounts[m].stash=x->next; free_key(x); }
    memset(&s->mounts[m],0,sizeof(s->mounts[m]));
    return 0;
}
