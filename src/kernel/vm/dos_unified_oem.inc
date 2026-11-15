/* CP850 presentation of legacy CP437 short aliases. Included by the IFS.
 * SPDX-License-Identifier: GPL-2.0-only */
static bool oem_representable(const char *p) {
    while (*p) {
        uint16_t ch; if (path_decode(&p,&ch) || path_oem(ch,850)<0) return false;
    }
    return true;
}
/* The fixed-width tail encodes the actual entry index, so generated aliases
 * cannot collide with one another or change when a preceding file is deleted.
 * All candidate prefixes are legal DOS characters. Real names have priority.
 * Exhaustion is an explicit error, never an ambiguous replacement spelling. */
static const char oem_prefixes[]="_$!#%&()-@^`{}0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static int short_name(struct dfv2_ifs *s,struct vfs_table *t,const struct vfs_find *directory,const struct fat_entry *ent) {
    const char *plain=plain_short_name(s,ent);
    if (s->ops.country!=39 || oem_representable(plain)) {
        if (strlen(plain)>=sizeof(s->oem_short)) return -FS_ENAMETOOLONG;
        if (plain!=s->oem_short) memcpy(s->oem_short,plain,strlen(plain)+1);
        return 0;
    }
    /* Native FAT directories have at most 65536 entries. Other providers
     * must supply their own usable aliases rather than share a FAT index. */
    if (directory->ro || directory->network || ent->index>=999999u) return -FS_EILSEQ;
    char candidate[35]; uint16_t units[13]; unsigned n=0;
    units[n++]='_'; units[n++]='~';
    unsigned number=ent->index+1,divisor=100000;
    for (unsigned i=0;i<6;i++,divisor/=10) units[n++]=(uint16_t)('0'+number/divisor%10);
    const char *extension=ent->alias[0] ? ent->alias : ent->name,*dot=0;
    for (const char *p=extension;*p;p++) if (*p=='.') dot=p;
    if (dot && dot[1]) {
        units[n++]='.'; extension=dot+1;
        while (*extension && n<12) {
            uint16_t ch; if (path_decode(&extension,&ch)) return -FS_EILSEQ;
            uint16_t up=path_upper(ch); if (path_oem(up,850)>=0) ch=up;
            units[n++]=path_oem(ch,850)<0 ? '_' : ch;
        }
    }
    for (unsigned prefix=0;prefix<sizeof(oem_prefixes)-1;prefix++) {
        units[0]=(uint8_t)oem_prefixes[prefix];
        int e=path_from_ucs2(units,n,candidate,sizeof(candidate)); if (e) return e;
        s->oem.collision_find=*directory;
        s->oem.collision_find.cursor=0; s->oem.collision_find.attr_mask=0x37;
        memcpy(s->oem.collision_find.pattern,"*",2);
        bool collision=false;
        while (!(e=vfs_find_next(t,&s->oem.collision_find,&s->oem.collision))) {
            const struct fat_entry *other=&s->oem.collision;
            if (other->index==ent->index) continue;
            plain=plain_short_name(s,other);
            if (path_equal(candidate,other->name) || path_equal(candidate,other->alias) ||
                (oem_representable(plain) && path_equal(candidate,plain))) { collision=true; break; }
        }
        if (e && e!=-FS_ENOENT) return e;
        if (!collision) { memcpy(s->oem_short,candidate,strlen(candidate)+1); return 0; }
    }
    return -FS_EEXIST;
}
static int short_path(struct dfv2_ifs *s,struct vfs_table *t,const char *native,const struct fat_entry *ent) {
    const char *plain=plain_short_name(s,ent);
    if (s->ops.country!=39 || oem_representable(plain)) {
        if (strlen(plain)>=sizeof(s->oem_short)) return -FS_ENAMETOOLONG;
        if (plain!=s->oem_short) memcpy(s->oem_short,plain,strlen(plain)+1);
        return 0;
    }
    size_t parent=(size_t)(leaf(native)-native);
    if (parent+2>sizeof(s->oem.walk)) return -FS_ENAMETOOLONG;
    memcpy(s->oem.walk,native,parent); memcpy(s->oem.walk+parent,"*",2);
    int e=vfs_find_first(t,s->oem.walk,0x37,&s->oem.find,&s->oem.entry);
    return e && e!=-FS_ENOENT ? e : short_name(s,t,&s->oem.find,ent);
}
static bool oem_generated_shape(const char *p,unsigned n) {
    if (n<8 || n>18 || (n>8 && p[8]!='.') || p[1]!='~') return false;
    bool prefix=false;
    for (unsigned i=0;i<sizeof(oem_prefixes)-1;i++) if (path_upper((uint8_t)p[0])==(uint8_t)oem_prefixes[i]) prefix=true;
    for (unsigned i=2;i<8;i++) if (p[i]<'0' || p[i]>'9') return false;
    return prefix;
}
/* Translate returned session aliases component by component before VFS and
 * host-gate operations. Ordinary paths pay no directory walk. The last
 * component may be absent (create/rename) or a wildcard (find/delete). */
static int oem_resolve(struct dfv2_ifs *s,struct vfs_table *t,char *native) {
    if (s->ops.country!=39) return 0;
    unsigned at=3;
    if (native[0]=='\\' && native[1]=='\\') {
        at=2; for (unsigned part=0;part<2;part++) { while (native[at] && native[at]!='\\') at++; if (native[at]) at++; }
    }
    while (native[at]) {
        unsigned end=at; while (native[end] && native[end]!='\\') end++;
        unsigned n=end-at;
        if (oem_generated_shape(native+at,n)) {
            memcpy(s->oem.walk,native,end); s->oem.walk[end]=0;
            int e=vfs_stat(t,s->oem.walk,&s->oem.entry);
            if (e && e!=-FS_ENOENT) return e;
            if (e) {
                memcpy(s->oem.component,native+at,n); s->oem.component[n]=0;
                memcpy(s->oem.walk+at,"*",2);
                e=vfs_find_first(t,s->oem.walk,0x37,&s->oem.find,&s->oem.entry);
                while (!e) {
                    const char *plain=plain_short_name(s,&s->oem.entry);
                    if (!oem_representable(plain)) {
                        e=short_name(s,t,&s->oem.find,&s->oem.entry); if (e) return e;
                        if (path_equal(s->oem.component,s->oem_short)) break;
                    }
                    e=vfs_find_next(t,&s->oem.find,&s->oem.entry);
                }
                if (e && e!=-FS_ENOENT) return e;
                if (!e) {
                    const char *actual=s->oem.entry.alias[0] ? s->oem.entry.alias : s->oem.entry.name;
                    size_t size=strlen(actual),tail=strlen(native+end);
                    if (at+size+tail+1>FS_PATH_BYTES) return -FS_ENAMETOOLONG;
                    memmove(native+at+size,native+end,tail+1); memcpy(native+at,actual,size); end=at+(unsigned)size;
                }
            }
        }
        at=end; if (native[at]) at++;
    }
    return 0;
}
