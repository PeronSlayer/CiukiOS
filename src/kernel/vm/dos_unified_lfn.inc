/* Windows 98 DOS-box LFN services over the live IFS. Included only by
 * dos_unified_ifs.c. Register/record sources: docs/validation/fx-lfn.md.
 * SPDX-License-Identifier: GPL-2.0-only */
static const uint16_t ansi[32]={0x20ac,0x81,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,
            0x2c6,0x2030,0x160,0x2039,0x152,0x8d,0x17d,0x8f,0x90,0x2018,0x2019,0x201c,
            0x201d,0x2022,0x2013,0x2014,0x2dc,0x2122,0x161,0x203a,0x153,0x9d,0x17e,0x178};

static int lfn_ansi(uint16_t c) {
    if (c<0x80 || (c>=0xa0 && c<=0xff)) return c;
    for (unsigned i=0;i<32;i++) if (ansi[i]==c) return (int)(0x80+i);
    return -1;
}

extern int32_t timezone_offset_at(int64_t) __attribute__((weak));
extern int64_t timezone_local_utc(int64_t) __attribute__((weak));

static uint16_t lfn_psp(struct dfv2_ifs *s) {
    uint8_t b[2]; return grd(s,layout(s)->field[DFV2_PSP],b,2) ? u16(b) : 0;
}
static bool lfn_output(struct dfv2_ifs *s,struct dos_file_far p,unsigned n) {
    return n<=65536u-p.off && s->ops.check(s->ops.arg,lin(p),n,true);
}
static int lfn_string(struct dfv2_ifs *s,struct dos_file_far p,char *out,unsigned charset) {
    unsigned n=0,step=charset==2 ? 2 : 1;
    for (;n<261;n++) {
        uint8_t b[2];
        if (n*step+step>65536u-p.off || !grd(s,plus(p,n*step),b,step)) return IFS_BAD_POINTER;
        uint16_t c=step==2 ? u16(b) : charset==1 ? path_from_oem(b[0],s->ops.country==39 ? 850 : 437) : b[0];
        /* CP1252's defined 80h-9Fh mapping; undefined bytes retain their
         * code point, as the native Unicode boundary does. */
        if (!step || charset>2) return -FS_EINVAL;
        if (charset==0 && c>=0x80 && c<=0x9f) c=ansi[c-0x80];
        if (!c) break;
        s->lfn.unicode[n]=c;
    }
    if (n==261) return -FS_ENAMETOOLONG;
    return path_from_ucs2(s->lfn.unicode,n,out,FS_PATH_BYTES);
}
/* UTF-8 -> the pinned DOS OEM code page, with replacement reporting. */
static int lfn_oem(struct dfv2_ifs *s,const char *name,uint8_t *out,unsigned capacity,unsigned *flags,unsigned bit) {
    unsigned n=0;
    while (*name) {
        uint16_t c; int e=path_decode(&name,&c); if (e) return e;
        if (n+1>=capacity) return -FS_ENAMETOOLONG;
        int cp=path_oem(c,s->ops.country==39 ? 850 : 437); if (cp<0) { cp='_'; if (flags) *flags|=bit; }
        out[n++]=(uint8_t)cp;
    }
    out[n]=0; return (int)n;
}
static int lfn_cds(struct dfv2_ifs *s,unsigned g,char *out) {
    uint8_t b[67];
    if (g>=layout(s)->cds_count || !grd(s,plus(layout(s)->cds,g*layout(s)->cds_stride),b,sizeof(b))) return IFS_BAD_POINTER;
    unsigned n=0; while (n<sizeof(b) && b[n]) n++;
    if (n==sizeof(b) || n<3) return IFS_BAD_DRIVE;
    for (unsigned i=0;i<n;i++) s->lfn.unicode[i]=path_from_oem(b[i],s->ops.country==39 ? 850 : 437);
    return path_from_ucs2(s->lfn.unicode,n,out,FS_PATH_BYTES);
}
/* SUBST has no native side name table: the guest CDS is the association,
 * exactly as in K2043's short-name truename. root is its hidden prefix,
 * walk is the virtual current directory, g is the owned backing drive. */
static int lfn_drive(struct dfv2_ifs *s,unsigned logical,unsigned *g) {
    if (logical>=26 || logical>=layout(s)->cds_count) return IFS_BAD_DRIVE;
    uint8_t c[88];
    if (!grd(s,plus(layout(s)->cds,logical*layout(s)->cds_stride),c,sizeof(c))) return IFS_BAD_POINTER;
    unsigned n=0; while (n<67 && c[n]) n++;
    if (n==67 || n<3) return IFS_BAD_DRIVE;
    *g=logical; s->lfn.logical=logical; s->lfn.subst=(u16(c+0x43)&0x1000)!=0;
    if (s->lfn.subst) {
        if (c[0]<'A' || c[0]>'Z' || c[1]!=':' || c[2]!='\\') return IFS_BAD_DRIVE;
        *g=c[0]-'A';
        unsigned root=u16(c+0x4f); if (root<2 || root>n || (c[root] && c[root]!='\\')) return IFS_BAD_DRIVE;
        for (unsigned i=0;i<root;i++) s->lfn.unicode[i]=path_from_oem(c[i],s->ops.country==39 ? 850 : 437);
        int e=path_from_ucs2(s->lfn.unicode,root,s->lfn.root,FS_PATH_BYTES); if (e) return e;
        s->lfn.unicode[0]=(uint16_t)('A'+logical); s->lfn.unicode[1]=':';
        unsigned used=2;
        if (!c[root]) s->lfn.unicode[used++]='\\';
        else for (unsigned i=root;i<n;i++) s->lfn.unicode[used++]=path_from_oem(c[i],s->ops.country==39 ? 850 : 437);
        e=path_from_ucs2(s->lfn.unicode,used,s->lfn.walk,FS_PATH_BYTES); if (e) return e;
    } else {
        int e=lfn_cds(s,logical,s->lfn.walk); if (e) return e;
        s->lfn.root[0]=(char)('A'+logical); s->lfn.root[1]=':'; s->lfn.root[2]=0;
    }
    if (!(s->owned&(1u<<*g))) return IFS_CHAIN;
    s->lfn.drive=*g; return view_live(s,*g);
}
/* Resolve a DOS name relative to the actual CDS. Native paths always use
 * the mapped drive; guest drive is kept separately for returned names. */
static int lfn_path(struct dfv2_ifs *s,struct dos_file_far p,char *out,unsigned *g) {
    int e=lfn_string(s,p,out,1); if (e) return e;
    if((out[0]=='\\'||out[0]=='/')&&(out[1]=='\\'||out[1]=='/')) {
        s->lfn.absolute=true;s->lfn.drive_only=false;s->lfn.subst=false;
        e=network_unc(s,out,g);if(!e)s->lfn.drive=*g;return e;
    }
    s->lfn.absolute=out[0]=='\\' || out[0]=='/' || (out[0] && out[1]==':' && (out[2]=='\\' || out[2]=='/'));
    s->lfn.drive_only=out[0] && out[1]==':' && !out[2];
    uint8_t current; if (!grd(s,layout(s)->field[DFV2_DRIVE],&current,1)) return IFS_BAD_POINTER;
    unsigned d=current;
    if (out[0] && out[1]==':') {
        char c=out[0]; if (c>='a' && c<='z') c-=32;
        if (c<'A' || c>'Z') return IFS_BAD_PARENT;
        d=(unsigned)(c-'A');
    }
    unsigned backing;
    e=lfn_drive(s,d,&backing); if (e) return e;
    if (!out[0] || (out[0]=='\\' && out[1]=='\\')) return IFS_BAD_PARENT;
    /* Authorize traversal before syntactic '..' elimination. Otherwise a
     * denied ancestor could disappear before the object gate sees it. */
    const struct dos_host_gate *gate=gate_of(s,backing);
    if (gate) {
        const char *tail=out+(out[1]==':' ? 2 : 0);
        char *raw=s->lfn.resolved; size_t n=strlen(s->lfn.root);
        memcpy(raw,s->lfn.root,n+1); raw[0]=(char)('A'+s->view[backing].drive);
        if (*tail!='\\' && *tail!='/') {
            size_t cwd=strlen(s->lfn.walk+2);
            memcpy(raw+n,s->lfn.walk+2,cwd); n+=cwd;
            if (raw[n-1]!='\\' && raw[n-1]!='/') raw[n++]='\\';
        }
        size_t rest=strlen(tail); if (n+rest+1>FS_PATH_BYTES) return -FS_ENAMETOOLONG;
        memcpy(raw+n,tail,rest+1);
        /* Wildcards are search syntax, not an object component. Check the
         * real parent here; enumeration retains and filters its children. */
        char *last=(char *)leaf(raw);
        if (wildcard(last)) { if (last>raw+3) last--; *last=0; }
        e=gate->check(gate,use(s,s->view[backing].table,lfn_psp(s)),raw,POLICY_READ);
        if (e && e!=-FS_ENOENT && e!=-FS_ENOTDIR) return gate_denied(s,e);
    }
    for (char *c=s->lfn.walk+2;*c;c++) if (*c=='\\') *c='/';
    unsigned resolved;
    e=path_normalize(out,d,s->lfn.walk+2,&resolved,s->lfn.normalized); if (e) return e;
    if (resolved!=d) return IFS_BAD_DRIVE;
    size_t root=strlen(s->lfn.root),suffix=strlen(s->lfn.normalized);
    if (root+suffix+1>FS_PATH_BYTES) return -FS_ENAMETOOLONG;
    memcpy(out,s->lfn.root,root); out[0]=(char)('A'+s->view[backing].drive);
    memcpy(out+root,s->lfn.normalized,suffix+1);
    for (char *c=out+2;*c;c++) if (*c=='/') *c='\\';
    *g=backing; return oem_resolve(s,use(s,s->view[backing].table,lfn_psp(s)),out);
}
static int lfn_gate(struct dfv2_ifs *s,unsigned g,struct vfs_table *t,const char *name) {
    const struct dos_host_gate *gate=gate_of(s,g);
    return gate ? gate_denied(s,gate->check(gate,t,name,POLICY_READ)) : 0;
}
/* Resolve each component against the same VFAT entries used by Files.
 * The result uses real long names or actual (collision-resolved) aliases. */
static int lfn_resolve(struct dfv2_ifs *s,unsigned g,const char *name,bool short_form) {
    char *walk=s->lfn.walk,*out=s->lfn.resolved;
    struct vfs_table *t=use(s,s->view[g].table,lfn_psp(s));
    unsigned root=3;
    if(g==26) {
        const char *end=name+2;while(*end&&*end!='\\')end++;
        if(!*end)return IFS_BAD_PARENT;end++;while(*end&&*end!='\\')end++;
        root=(unsigned)(end-name);memcpy(walk,name,root);memcpy(out,name,root);
        if(*end) { walk[root]='\\';out[root]='\\';root++; }
        walk[root]=out[root]=0;
    } else {
        walk[0]=name[0]; walk[1]=':'; walk[2]='\\'; walk[3]=0;
        out[0]=(char)('A'+g); out[1]=':'; out[2]='\\'; out[3]=0;
    }
    const char *p=name+root; unsigned used=root,walked=root;
    while (*p=='\\') p++;
    while (*p) {
        const char *end=p; while (*end && *end!='\\') end++;
        unsigned n=(unsigned)(end-p);
        if (walked+n+1>=FS_PATH_BYTES) return -FS_ENAMETOOLONG;
        memcpy(walk+walked,p,n); walk[walked+n]=0;
        int e=lfn_gate(s,g,t,walk); if (e) return e;
        if(s->view[g].network) {
            struct vfs_find find;
            e=vfs_find_first(t,walk,0x37,&find,&s->lfn.entry);
        } else e=vfs_stat(t,walk,&s->lfn.entry);
        if (e) return *end && (e==-FS_ENOENT || e==-FS_ENOTDIR) ? IFS_BAD_PARENT : path_error(t,walk,e);
        if (short_form && (e=short_path(s,t,walk,&s->lfn.entry))) return e;
        const char *component=short_form ? s->oem_short : s->lfn.entry.name;
        n=(unsigned)strlen(component); if (used+n+2>FS_PATH_BYTES) return -FS_ENAMETOOLONG;
        memcpy(out+used,component,n); used+=n; out[used]=0;
        walked=(unsigned)strlen(walk);
        /* fx-cdslash: separators after a component (a CDS that 3Bh left as
         * "C:\JAZZ\", a doubled separator) name no further component: no
         * empty element, no trailing separator, no second lookup of one
         * directory. */
        while (*end=='\\') end++;
        if (*end) {
            if (!(s->lfn.entry.attr&FAT_ATTR_DIR)) return IFS_BAD_PARENT;
            out[used++]='\\'; out[used]=0; walk[walked++]='\\'; walk[walked]=0;
        }
        p=end;
    }
    return 0;
}
static int lfn_virtual(struct dfv2_ifs *s,unsigned g,bool short_form) {
    if (!s->lfn.subst) return 0;
    /* Resolve the base in the same format, so Unicode/long components do
     * not get sliced using the short CDS's byte count. */
    memcpy(s->lfn.path[1],s->lfn.resolved,strlen(s->lfn.resolved)+1);
    size_t n=strlen(s->lfn.root); memcpy(s->lfn.normalized,s->lfn.root,n+1);
    if (n==2) { s->lfn.normalized[n++]='\\'; s->lfn.normalized[n]=0; }
    s->lfn.normalized[0]=(char)('A'+s->view[g].drive);
    int e=lfn_resolve(s,g,s->lfn.normalized,short_form); if (e) return e;
    n=strlen(s->lfn.resolved); if (n && s->lfn.resolved[n-1]=='\\') n--;
    if (strncmp(s->lfn.path[1],s->lfn.resolved,n)) return IFS_BAD_PARENT;
    const char *tail=s->lfn.path[1]+n;
    s->lfn.resolved[0]=(char)('A'+s->lfn.logical); s->lfn.resolved[1]=':';
    if (!*tail) { s->lfn.resolved[2]='\\'; s->lfn.resolved[3]=0; }
    else memcpy(s->lfn.resolved+2,tail,strlen(tail)+1);
    return 0;
}

static bool lfn_leap(unsigned y) { return !(y%4) && (y%100 || !(y%400)); }
static unsigned lfn_month(unsigned y,unsigned m) {
    static const uint8_t days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return days[m-1]+(m==2 && lfn_leap(y));
}
static int lfn_filetime(uint16_t date,uint16_t time,unsigned hundredths,uint64_t *out) {
    unsigned y=1980+(date>>9),m=(date>>5)&15,d=date&31;
    unsigned h=time>>11,min=(time>>5)&63,sec=(time&31)*2;
    if (!m || m>12 || !d || d>lfn_month(y,m) || h>23 || min>59 || sec>59 || hundredths>199) return -FS_EINVAL;
    int64_t days=0;
    for (unsigned i=1970;i<y;i++) days+=365+lfn_leap(i);
    for (unsigned i=1;i<m;i++) days+=lfn_month(y,i);
    int64_t seconds=(days+d-1)*86400+h*3600+min*60+sec+hundredths/100;
    if (timezone_local_utc) seconds=timezone_local_utc(seconds);
    *out=(uint64_t)(seconds+11644473600LL)*10000000u+(hundredths%100)*100000u; return 0;
}
static int lfn_dostime(uint64_t ft,uint16_t *date,uint16_t *time,unsigned *hundredths) {
    uint64_t whole=ft/10000000u;
    if (whole>16000000000ULL) return -FS_EINVAL;
    int64_t seconds=(int64_t)whole-11644473600LL;
    if (timezone_offset_at) seconds+=timezone_offset_at(seconds);
    if (seconds<315532800LL || seconds>=4354819200LL) return -FS_EINVAL;
    int64_t days=seconds/86400,rem=seconds%86400; unsigned y=1970,m=1;
    while (days>=365+lfn_leap(y)) { days-=365+lfn_leap(y); y++; }
    while (days>=lfn_month(y,m)) { days-=lfn_month(y,m); m++; }
    *date=(uint16_t)((y-1980)<<9|m<<5|(unsigned)(days+1));
    *time=(uint16_t)((unsigned)(rem/3600)<<11|(unsigned)(rem/60%60)<<5|(unsigned)(rem%60/2));
    *hundredths=(unsigned)(rem%2)*100+(unsigned)(ft%10000000u/100000u); return 0;
}
static void lfn_stamp(uint8_t *b,uint16_t date,uint16_t time,unsigned hundredths,bool dos) {
    uint64_t ft=0;
    if (dos) { w16(b,time); w16(b+2,date); return; }
    if (date) (void)lfn_filetime(date,time,hundredths,&ft);
    w32(b,(uint32_t)ft); w32(b+4,(uint32_t)(ft>>32));
}
static void lfn_times(uint8_t *b,const struct fat_entry *e,bool dos) {
    lfn_stamp(b,e->times.create_date,e->times.create_time,e->times.create_tenths,dos);
    lfn_stamp(b+8,e->times.access_date,0,0,dos);
    lfn_stamp(b+16,e->times.write_date,e->times.write_time,0,dos);
    if (!dos && e->provider_times) {
        const uint64_t ft[]={e->create_filetime,e->access_filetime,e->write_filetime};
        for (unsigned i=0;i<3;i++) if (ft[i]) { w32(b+8*i,(uint32_t)ft[i]); w32(b+8*i+4,(uint32_t)(ft[i]>>32)); }
    }
}
static int lfn_jft(struct dfv2_ifs *s,uint16_t psp,struct dos_file_far *jft,unsigned *count) {
    uint8_t b[6]; if (!psp || !grd(s,at(psp,0x32),b,6)) return IFS_BAD_POINTER;
    *count=u16(b); *jft=at(u16(b+4),u16(b+2));
    if (!*count || *count>255 || *count>65536u-jft->off || !s->ops.check(s->ops.arg,lin(*jft),*count,false)) return IFS_BAD_POINTER;
    return 0;
}
static int lfn_handle(struct dfv2_ifs *s,unsigned handle,struct sft *f,struct dfv2_ifs_file **r) {
    struct dos_file_far jft; unsigned count; int e=lfn_jft(s,lfn_psp(s),&jft,&count); if (e) return e;
    uint8_t index; if (handle>=count || !grd(s,plus(jft,handle),&index,1) || index>=layout(s)->sft_count) return -FS_EBADF;
    if (s->file[index].used) s->lfn.drive=s->file[index].guest;
    struct dos_file_far p=layout(s)->slot[index]; struct dfv2_call k={.es=p.seg,.di=p.off}; unsigned i;
    e=file_of(s,&k,f,r,&i); return e==IFS_CHAIN ? -FS_EBADF : e;
}
static int lfn_free_handle(struct dfv2_ifs *s,unsigned *handle_out,unsigned *index_out,struct dos_file_far *jft_out) {
    struct dos_file_far jft; unsigned count;
    int e=lfn_jft(s,lfn_psp(s),&jft,&count); if (e) return e;
    unsigned handle=count,index=layout(s)->sft_count; uint8_t entry;
    for (unsigned i=0;i<count;i++) {
        if (!grd(s,plus(jft,i),&entry,1)) return IFS_BAD_POINTER;
        if (entry==255) { handle=i; break; }
    }
    struct sft f;
    for (unsigned i=0;i<layout(s)->sft_count;i++) {
        if (!sft_read(s,i,&f)) return IFS_BAD_POINTER;
        if (!u16(f.b)) { index=i; break; }
    }
    if (handle==count || index==layout(s)->sft_count) return IFS_DOS(4);
    if (!lfn_output(s,plus(jft,handle),1) || !lfn_output(s,layout(s)->slot[index],59)) return IFS_BAD_POINTER;
    *handle_out=handle; *index_out=index; *jft_out=jft; return 0;
}
/* Character devices remain guest-driver objects. Use K2043 DeviceOpenSft's
 * ordinary SFT representation, so NUL/CON are never created as FAT files.
 * Drivers requiring an explicit OPEN request use the documented 7100h
 * fallback to the guest's old open API, which can execute that request. */
static int lfn_device_open(struct dfv2_ifs *s,struct dfv2_call *k) {
    int e=lfn_string(s,at(k->ds,k->si),s->lfn.path[0],1); if (e) return e;
    if(s->lfn.path[0][0]=='\\'&&s->lfn.path[0][1]=='\\')return IFS_CHAIN;
    struct dos_file_far dev; uint16_t attr;
    e=device_lookup(s,s->lfn.path[0],&dev,&attr); if (e<=0) return e ? e : IFS_CHAIN;
    unsigned g;
    if ((e=lfn_path(s,at(k->ds,k->si),s->lfn.path[0],&g))) return e;
    /* K2043 opens devices on redirected drives without a parent lookup.
     * lfn_path still checks the host gate's traversal before normalization. */
    uint8_t wanted[11]; fcb_name(s,leaf(s->lfn.path[0]),wanted);
    unsigned mode=k->bx,access=mode&7,action=k->dx;
    if ((access>2 && access!=4) || ((mode>>4)&7)>4 || (mode&0x9808) ||
        (action!=1 && action!=2 && action!=0x10 && action!=0x11 && action!=0x12)) return IFS_BAD_MODE;
    if (attr&0x800) return IFS_DOS(0x7100);
    unsigned handle,index; struct dos_file_far jft;
    if ((e=lfn_free_handle(s,&handle,&index,&jft))) return e;
    if (s->file[index].used) release_file(s,&s->file[index]);
    struct sft f={0}; uint16_t date,time; uint8_t tenths; fs_timestamp(&date,&time,&tenths);
    w16(f.b,1); w16(f.b+2,(mode&~7u)|(access==4 ? 0 : access)); f.b[4]=0x40;
    w16(f.b+5,(attr&~0x8060u)|0xc0); w16(f.b+7,dev.off); w16(f.b+9,dev.seg);
    w16(f.b+0xd,time); w16(f.b+0xf,date); w16(f.b+0x31,lfn_psp(s)); w16(f.b+0x33,0xffff);
    memset(f.b+0x20,' ',11); memcpy(f.b+0x20,wanted,8); uint8_t entry=(uint8_t)index;
    if (!sft_write(s,index,&f) || !gwr(s,plus(jft,handle),&entry,1)) return IFS_BAD_POINTER;
    k->ax=(uint16_t)handle; k->cx=1; return 0;
}
static int lfn_open(struct dfv2_ifs *s,struct dfv2_call *k,char *name,unsigned g) {
    unsigned mode=k->bx,access=mode&7,action=k->dx,flags=0;
    if ((access>2 && access!=4) || ((mode>>4)&7)>4 || (mode&0x9808) ||
        (action!=1 && action!=2 && action!=0x10 && action!=0x11 && action!=0x12)) return IFS_BAD_MODE;
    if (k->cx&~0x27u) return -FS_EACCES;
    if (action&0x10) flags|=VFS_CREATE;
    if (!(action&15)) flags|=VFS_EXCLUSIVE;
    if ((action&15)==2) flags|=VFS_TRUNCATE;
    unsigned native_access=access==0 || access==4 ? VFS_READ : access==1 ? VFS_WRITE : VFS_READ|VFS_WRITE;
    bool open_first=action==0x11 && !(native_access&VFS_WRITE);
    if (s->view[g].readonly && ((native_access&VFS_WRITE) || (flags && !open_first))) return -FS_EACCES;
    if (open_first) flags&=~VFS_CREATE;
    if (!open_first && ((native_access&VFS_WRITE) || (flags&(VFS_CREATE|VFS_TRUNCATE))) && s->write_ready) {
        int admitted=s->write_ready(s->host.arg); if (admitted) return admitted;
    }
    uint16_t psp=lfn_psp(s); struct dos_file_far jft; unsigned handle,index;
    int e=lfn_free_handle(s,&handle,&index,&jft); if (e) return e;
    struct vfs_table *t=use(s,s->view[g].table,psp);
    if ((e=lfn_gate(s,g,t,name)) && !(e==-FS_ENOENT && ((flags&VFS_CREATE) || open_first))) return e;
    static const enum vfs_share shares[]={VFS_DENY_ALL,VFS_DENY_ALL,VFS_DENY_WRITE,VFS_DENY_READ,VFS_DENY_NONE};
    unsigned status;
    int h=vfs_open_lfn_claim(t,name,native_access|flags,shares[(mode>>4)&7],(uint8_t)k->cx,
        (mode>>4)&7,&status,(mode&0x400) ? k->di : 0,access!=4 && !s->view[g].readonly);
    if (open_first && h==-FS_ENOENT) {
        if (s->view[g].readonly) return -FS_EACCES;
        if (s->write_ready && (e=s->write_ready(s->host.arg))) return e;
        h=vfs_open_lfn_claim(t,name,native_access|flags|VFS_CREATE,shares[(mode>>4)&7],(uint8_t)k->cx,
            (mode>>4)&7,&status,(mode&0x400) ? k->di : 0,access!=4);
    }
    if (h<0) return path_error(t,name,h);
    void *object=0; const struct dos_host_gate *gate=gate_of(s,g);
    if (gate && (e=gate->retain(gate,t,name,POLICY_READ|(native_access&VFS_WRITE ? POLICY_WRITE : 0),h,&object))) { (void)vfs_close(t,h); return gate_denied(s,e); }
    uint64_t position;
    if ((e=vfs_handle_stat(t,h,&s->lfn.entry,&position))) {
        (void)vfs_close(t,h); if (object) gate->release(gate,t,object); return e;
    }
    struct dfv2_ifs_file *r=&s->file[index]; if (r->used) release_file(s,r);
    *r=(struct dfv2_ifs_file){.used=true,.guest=(uint8_t)g,.handle=h,.nonce=++s->nonce,
        .generation=s->view[g].generation,.table=t,.object=object,.dirty=status!=1,.unbuffered=(mode&0x100)!=0};
    struct sft f={0}; w16(f.b,1); w16(f.b+2,mode);
    f.b[4]=s->lfn.entry.attr; w16(f.b+5,SFT_FSHARED|SFT_FCLEAN|g);
    w16(f.b+0xd,s->lfn.entry.times.write_time); w16(f.b+0xf,s->lfn.entry.times.write_date);
    w32(f.b+0x11,s->lfn.entry.size); w32(f.b+0x1b,r->nonce); w16(f.b+0x31,psp);
    if ((e=short_path(s,t,name,&s->lfn.entry))) { release_file(s,r); return e; }
    fcb_name(s,s->oem_short,f.b+0x20); uint8_t entry=(uint8_t)index;
    /* Both destinations were checked before the native open. */
    if (!sft_write(s,index,&f) || !gwr(s,plus(jft,handle),&entry,1)) { release_file(s,r); return IFS_BAD_POINTER; }
    k->ax=(uint16_t)handle; k->cx=(uint16_t)status; s->stats.opens++; return 0;
}

static int lfn_find_entry(struct dfv2_ifs *s,struct dfv2_ifs_search *c,int e) {
    const struct dos_host_gate *gate=gate_of(s,c->guest);
    for (unsigned guard=0;!e;guard++) {
        if (guard>=65536u) return -FS_ELOOP;
        if (gate) e=find_filtered(s,gate,c->table,c->directory,&c->find,&s->lfn.entry,e);
        if (e || (s->lfn.entry.attr&c->required)==c->required) break;
        e=vfs_find_next(c->table,&c->find,&s->lfn.entry);
    }
    return e==-FS_ENOENT ? IFS_DOS(18) : e;
}
static int lfn_find_data(struct dfv2_ifs *s,struct dfv2_call *k,const struct dfv2_ifs_search *c) {
    uint8_t *b=s->lfn.record; unsigned flags=0; memset(b,0,318);
    w32(b,s->lfn.entry.attr); lfn_times(b+4,&s->lfn.entry,k->si==1); w32(b+0x20,s->lfn.entry.size);
    int e=lfn_oem(s,s->lfn.entry.name,b+0x2c,260,&flags,1); if (e<0) return e;
    e=short_name(s,c->table,&c->find,&s->lfn.entry); if (e) return e;
    if (s->lfn.entry.lfn_count || !path_equal(s->lfn.entry.name,s->oem_short)) {
        e=lfn_oem(s,s->oem_short,b+0x130,14,&flags,2); if (e<0) return e;
    }
    if (!ugwr(s,at(k->es,k->di),b,318)) return IFS_BAD_POINTER;
    k->cx=(uint16_t)flags; s->stats.finds++; return 0;
}
static int lfn_find(struct dfv2_ifs *s,struct dfv2_call *k,bool first) {
    if (k->si>1) return -FS_EINVAL;
    if (!lfn_output(s,at(k->es,k->di),318)) return IFS_BAD_POINTER;
    uint16_t psp=lfn_psp(s); struct dfv2_ifs_search *c=0;
    if (first) {
        unsigned g; char *name=s->lfn.path[0]; int e=lfn_path(s,at(k->ds,k->dx),name,&g); if (e) return e;
        for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) if (!s->search[i].used) { c=&s->search[i]; break; }
        if (!c) return IFS_DOS(4);
        *c=(struct dfv2_ifs_search){.lfn=true,.guest=(uint8_t)g,.psp=psp,.required=(uint8_t)(k->cx>>8),
            .table=use(s,s->view[g].table,psp)};
        struct dos_file_far dev; uint16_t dev_attr;
        e=device_lookup(s,name,&dev,&dev_attr);
        if (e<0) return e;
        c->device=e!=0;
        if (c->device) {
            if ((e=device_parent(s,g,c->table,name))) return e;
            if (c->required&~0x40u) return IFS_DOS(18);
            c->find.drive=s->view[g].drive; c->find.generation=c->table->vfs->generation[c->find.drive];
            if ((e=device_entry(s,name,&s->lfn.entry))) return e;
            memcpy(c->find.pattern,s->lfn.entry.name,strlen(s->lfn.entry.name)+1);
            e=lfn_find_data(s,k,c);
        } else {
            const struct dos_host_gate *gate=gate_of(s,g);
            if (gate) {
                size_t cut=(size_t)(leaf(name)-name); if (cut>3) cut--;
                memcpy(s->lfn.walk,name,cut); s->lfn.walk[cut]=0;
                e=gate->retain(gate,c->table,s->lfn.walk,POLICY_READ,-1,&c->directory);
                if (e) { search_drop(s,c); return gate_denied(s,e); }
            }
            /* No VFS_FIND_DOS: native long-name matching, plus native aliases. */
            e=vfs_find_first(c->table,name,(uint8_t)((k->cx&0x3f)|VFS_FIND_LFN),&c->find,&s->lfn.entry);
            e=lfn_find_entry(s,c,e);
            if (e==IFS_DOS(18)) { int pe=path_error(c->table,name,-FS_ENOENT); if (pe!=-FS_ENOENT) e=pe; }
            if (!e) e=lfn_find_data(s,k,c);
        }
        if (e) { search_drop(s,c); return e; }
        /* A live handle is never evicted to make room for another search. */
        bool clash;
        do {
            if (++s->lfn.next_search==0 || s->lfn.next_search==0xffff) s->lfn.next_search=1;
            clash=false;
            for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++)
                if (s->search[i].used && s->search[i].lfn && s->search[i].handle==s->lfn.next_search) clash=true;
        } while (clash);
        c->handle=s->lfn.next_search; c->used=true; k->ax=c->handle; return 0;
    }
    for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) if (s->search[i].used && s->search[i].lfn &&
        s->search[i].handle==k->bx && s->search[i].psp==psp) { c=&s->search[i]; break; }
    if (!c) return -FS_EBADF;
    int e=view_live(s,c->guest); if (e) return e;
    if (c->device) return IFS_DOS(18);
    use(s,c->table,psp); struct vfs_find old=c->find;
    e=lfn_find_entry(s,c,vfs_find_next(c->table,&c->find,&s->lfn.entry));
    if (!e) e=lfn_find_data(s,k,c);
    if (e) c->find=old; else k->ax=(uint16_t)(0x4f00|(k->bx&255));
    return e;
}
static int lfn_attr(struct dfv2_ifs *s,struct dfv2_call *k,char *name,unsigned g) {
    unsigned action=k->bx&255; if (action>8) return -FS_EINVAL;
    struct vfs_table *t=use(s,s->view[g].table,lfn_psp(s));
    if ((action==1 || action==3 || action==5 || action==7) && s->view[g].readonly) return -FS_EACCES;
    int e=lfn_gate(s,g,t,name); if (e) return e;
    e=vfs_stat(t,name,&s->lfn.entry); if (e) return path_error(t,name,e);
    struct fat_times times=s->lfn.entry.times;
    switch (action) {
    case 0: k->cx=s->lfn.entry.attr; return 0;
    case 1: if (k->cx&~0x27u) return -FS_EACCES; return vfs_attrib(t,name,(uint8_t)k->cx);
    case 2: {
        uint32_t cluster=512; struct fat_volume *v=t->vfs->volumes[s->view[g].drive]; if (v) cluster=(uint32_t)v->spc*512;
        uint64_t size=((uint64_t)s->lfn.entry.size+cluster-1)/cluster*cluster;
        k->ax=(uint16_t)size; k->dx=(uint16_t)(size>>16); return 0;
    }
    case 3: times.write_date=k->di; times.write_time=k->cx; break;
    case 4: k->di=times.write_date; k->cx=times.write_time; return 0;
    case 5: times.access_date=k->di; break;
    case 6: k->di=times.access_date; return 0;
    case 7: if (k->si>199) return -FS_EINVAL; times.create_date=k->di; times.create_time=k->cx; times.create_tenths=(uint8_t)k->si; break;
    case 8: k->di=times.create_date; k->cx=times.create_time; k->si=times.create_tenths; return 0;
    }
    uint64_t ft; e=lfn_filetime(k->di,action==5 ? 0 : k->cx,action==7 ? k->si : 0,&ft);
    /* fx-bc-nw4: only the time this call names (a network file sends one
     * field; FAT keeps the other two exactly as stored). */
    return e ? e : vfs_set_times(t,name,&times,action==3 ? VFS_TIME_WRITE : action==5 ? VFS_TIME_ACCESS : VFS_TIME_CREATE);
}
static int lfn_delete(struct dfv2_ifs *s,struct dfv2_call *k,char *name,unsigned g) {
    if (s->view[g].readonly) return -FS_EACCES;
    if (k->si>1) return -FS_EINVAL;
    struct vfs_table *t=use(s,s->view[g].table,lfn_psp(s));
    if (!k->si) return wildcard(name) ? IFS_BAD_PARENT : path_error(t,name,vfs_delete(t,name));
    unsigned deleted=0; int e=0;
    for (unsigned guard=0;guard<65536u;guard++) {
        struct vfs_find find;
        e=vfs_find_first(t,name,(uint8_t)(k->cx&0x27),&find,&s->lfn.entry);
        while (!e && ((s->lfn.entry.attr&(k->cx>>8))!=(k->cx>>8) || (s->lfn.entry.attr&FAT_ATTR_DIR)))
            e=vfs_find_next(t,&find,&s->lfn.entry);
        if (e) break;
        size_t n=(size_t)(leaf(name)-name); memcpy(s->lfn.walk,name,n);
        const char *alias=s->lfn.entry.alias[0] ? s->lfn.entry.alias : s->lfn.entry.name;
        if (n+strlen(alias)+1>FS_PATH_BYTES) return -FS_ENAMETOOLONG;
        memcpy(s->lfn.walk+n,alias,strlen(alias)+1);
        e=vfs_delete(t,s->lfn.walk); if (e) return e; deleted++;
    }
    return !e ? -FS_ELOOP : e==-FS_ENOENT && deleted ? 0 : path_error(t,name,e);
}
static int lfn_subst(struct dfv2_ifs *s,struct dfv2_call *k) {
    unsigned action=k->bx>>8,drive=k->bx&255;
    uint8_t current; if (!grd(s,layout(s)->field[DFV2_DRIVE],&current,1)) return IFS_BAD_POINTER;
    if (action>2) return -FS_EINVAL;
    if (!drive && action) return IFS_BAD_DRIVE;
    unsigned target=drive ? drive-1 : current;
    if (target>=layout(s)->cds_count || target>=26) return IFS_BAD_DRIVE;
    struct dos_file_far cds=plus(layout(s)->cds,target*layout(s)->cds_stride); uint8_t c[88];
    if (!grd(s,cds,c,sizeof(c))) return IFS_BAD_POINTER;
    if (action) {
        if (!(u16(c+0x43)&0x1000) || (s->owned&(1u<<target))) return IFS_BAD_DRIVE;
        if (action==1) {
            if (current==target) return IFS_BAD_DRIVE;
            memset(c,0,sizeof(c)); c[0]=(uint8_t)('A'+target); c[1]=':'; c[2]='\\'; w16(c+0x4f,2);
            return gwr(s,cds,c,sizeof(c)) ? 0 : IFS_BAD_POINTER;
        }
        unsigned g; int e=lfn_drive(s,target,&g); if (e) return e==IFS_CHAIN ? IFS_BAD_DRIVE : e;
        size_t n=strlen(s->lfn.root); memcpy(s->lfn.path[0],s->lfn.root,n+1);
        if (n==2) { s->lfn.path[0][n++]='\\'; s->lfn.path[0][n]=0; }
        s->lfn.path[0][0]=(char)('A'+s->view[g].drive);
        if ((e=lfn_resolve(s,g,s->lfn.path[0],false))) return e;
        e=lfn_oem(s,s->lfn.resolved,s->lfn.raw,261,0,0); if (e<0) return e;
        return ugwr(s,at(k->ds,k->dx),s->lfn.raw,(unsigned)e+1) ? 0 : IFS_BAD_POINTER;
    }
    if ((s->owned&(1u<<target)) || (u16(c+0x43)&0xf000)) return -FS_EACCES;
    unsigned g; int e=lfn_path(s,at(k->ds,k->dx),s->lfn.path[0],&g);
    if (e) return e==IFS_CHAIN ? IFS_BAD_DRIVE : e;
    if ((e=lfn_resolve(s,g,s->lfn.path[0],true))) return e;
    if (s->lfn.path[0][3] && !(s->lfn.entry.attr&FAT_ATTR_DIR)) return IFS_BAD_PARENT;
    e=lfn_oem(s,s->lfn.resolved,s->lfn.raw,67,0,0); if (e<0) return e;
    /* Preflight the entire CDS before publishing the association. */
    if (!lfn_output(s,cds,sizeof(c))) return IFS_BAD_POINTER;
    memset(c,0,sizeof(c)); memcpy(c,s->lfn.raw,(unsigned)e+1);
    w16(c+0x43,0x5000); w16(c+0x4f,(unsigned)e==3 ? 2 : (unsigned)e); c[0x51]=2;
    struct dos_file_far dp=drive_dpb(s,g); w16(c+0x45,dp.off); w16(c+0x47,dp.seg);
    return gwr(s,cds,c,sizeof(c)) ? 0 : IFS_BAD_POINTER;
}
static int lfn_service(struct dfv2_ifs *s,struct dfv2_call *k) {
    unsigned sub=k->ax&255,g=0; int e; char *name=s->lfn.path[0];
    if (sub==0xa7) {
        uint64_t ft; uint8_t b[8];
        if ((k->bx&255)==1) {
            e=lfn_filetime(k->dx,k->cx,k->bx>>8,&ft); if (e) return e;
            w32(b,(uint32_t)ft); w32(b+4,(uint32_t)(ft>>32));
            return ugwr(s,at(k->es,k->di),b,8) ? 0 : IFS_BAD_POINTER;
        }
        if (k->bx&255) return -FS_EINVAL;
        if (!grd(s,at(k->ds,k->si),b,8)) return IFS_BAD_POINTER;
        unsigned hundredths; ft=u32(b)|(uint64_t)u32(b+4)<<32;
        e=lfn_dostime(ft,&k->dx,&k->cx,&hundredths); if (!e) k->bx=(uint16_t)(hundredths<<8); return e;
    }
    if (sub==0xa8) {
        unsigned input=k->dx&15,output=(k->dx>>4)&15,format=k->dx>>8;
        if (input>2 || output>2 || format>1) return -FS_EINVAL;
        if ((e=lfn_string(s,at(k->ds,k->si),name,input))) return e;
        for (const char *p=name;*p;p++) if (*p=='\\' || *p=='/' || *p==':') return IFS_BAD_PARENT;
        unsigned n; if ((e=path_validate_name(name,s->lfn.unicode,&n))) return e;
        uint8_t basis[11]; e=fat_alias_basis_oem(s->lfn.unicode,n,basis,s->ops.country==39 ? 850 : 437); if (e<0) return e;
        uint16_t unicode[13]; unsigned used=0;
        for (unsigned i=0;i<11;i++) {
            if (format && basis[i]==' ') continue;
            if (format && i==8 && basis[8]!=' ') unicode[used++]='.';
            unicode[used++]=path_from_oem(i==0 && basis[i]==5 ? 0xe5 : basis[i],s->ops.country==39 ? 850 : 437);
        }
        uint8_t b[28]={0}; n=0;
        for (unsigned i=0;i<used;i++) {
            if (output==2) { w16(b+n,unicode[i]); n+=2; }
            else { int cp=output==1 ? path_oem(unicode[i],s->ops.country==39 ? 850 : 437) : lfn_ansi(unicode[i]); b[n++]=(uint8_t)(cp<0 ? '_' : cp); }
        }
        n+=output==2 ? 2 : 1;
        return ugwr(s,at(k->es,k->di),b,n) ? 0 : IFS_BAD_POINTER;
    }
    if (sub==0xa1) {
        uint16_t psp=lfn_psp(s);
        for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) if (s->search[i].used && s->search[i].lfn &&
            s->search[i].handle==k->bx && s->search[i].psp==psp) { search_drop(s,&s->search[i]); return 0; }
        return -FS_EBADF;
    }
    if (sub==0x4e || sub==0x4f) return lfn_find(s,k,sub==0x4e);
    if (sub==0xa6) {
        if (!lfn_output(s,at(k->ds,k->dx),52)) return IFS_BAD_POINTER;
        struct sft f; struct dfv2_ifs_file *r=0; if ((e=lfn_handle(s,k->bx,&f,&r))) return e;
        const struct dos_host_gate *gate=gate_of(s,r->guest);
        if (gate && (e=gate->recheck(gate,r->table,r->object,POLICY_READ))) return gate_denied(s,e);
        uint64_t position; if ((e=vfs_handle_stat(r->table,r->handle,&s->lfn.entry,&position))) return e;
        uint8_t *b=s->lfn.record; memset(b,0,52); w32(b,s->lfn.entry.attr); lfn_times(b+4,&s->lfn.entry,false);
        struct fat_volume *v=r->table->vfs->volumes[s->view[r->guest].drive];
        struct fs_ro_volume *ro=r->table->vfs->ro_volumes[s->view[r->guest].drive];
        uint64_t serial=ro ? ro->volume_identity : 0;
        w32(b+0x1c,v ? v->volume_serial : (uint32_t)serial^(uint32_t)(serial>>32)); w32(b+0x24,s->lfn.entry.size); w32(b+0x28,1);
        w32(b+0x2c,(uint32_t)(s->lfn.entry.identity>>32)); w32(b+0x30,(uint32_t)s->lfn.entry.identity);
        return ugwr(s,at(k->ds,k->dx),b,52) ? 0 : IFS_BAD_POINTER;
    }
    if (sub==0xaa) return lfn_subst(s,k);
    if (sub==0x47) {
        unsigned drive=k->dx&255; uint8_t current;
        if (!grd(s,layout(s)->field[DFV2_DRIVE],&current,1)) return IFS_BAD_POINTER;
        unsigned logical=drive ? drive-1 : current;
        if ((e=lfn_drive(s,logical,&g))) return e;
        size_t n=strlen(s->lfn.root),suffix=strlen(s->lfn.walk+2);
        if (n+suffix+1>FS_PATH_BYTES) return -FS_ENAMETOOLONG;
        memcpy(name,s->lfn.root,n); memcpy(name+n,s->lfn.walk+2,suffix+1);
        name[0]=(char)('A'+s->view[g].drive);
        if ((e=lfn_resolve(s,g,name,false))) return e;
        if ((e=lfn_virtual(s,g,false))) return e;
        e=lfn_oem(s,s->lfn.resolved+3,s->lfn.raw,261,0,0); if (e<0) return e;
        return ugwr(s,at(k->ds,k->si),s->lfn.raw,(unsigned)e+1) ? 0 : IFS_BAD_POINTER;
    }
    if (sub!=0x39 && sub!=0x3a && sub!=0x3b && sub!=0x41 && sub!=0x43 && sub!=0x56 && sub!=0x60 && sub!=0x6c && sub!=0xa0)
        return IFS_DOS(0x7100);
    /* fx-bc-dospipe: the bound standard-handle names have no long-name
     * object: 7160h does not resolve them (FreeCOM's getshortfilename keeps
     * the name) and the others refuse them, so FreeCOM's lfn_creat falls back
     * to INT 21h/3Ch and its open to 3Dh, the redirector opens (pipe_open). */
    if (stdio_name(s,at(k->ds,sub==0x60 || sub==0x6c ? k->si : k->dx))) return IFS_DOS(sub==0x60 ? 3 : 5);
    e=lfn_path(s,at(k->ds,sub==0x60 || sub==0x6c ? k->si : k->dx),name,&g); if (e) return e;
    struct vfs_table *t=use(s,s->view[g].table,lfn_psp(s));
    if (sub==0x6c) return lfn_open(s,k,name,g);
    if (sub==0x43) return lfn_attr(s,k,name,g);
    if (sub==0x41) return lfn_delete(s,k,name,g);
    if (sub==0xa0) {
        struct fs_ro_volume *ro=t->vfs->ro_volumes[s->view[g].drive];
        const char *fs=t->vfs->volumes[s->view[g].drive] ? "FAT" :
            ro && ro->ops && !strncmp(ro->ops->name,"ntfs",5) ? "NTFS" : "CDFS";
        unsigned n=(unsigned)strlen(fs)+1;
        if (k->cx<n) return IFS_DOS(24);
        if (!ugwr(s,at(k->es,k->di),fs,n)) return IFS_BAD_POINTER;
        k->ax=0; k->bx=0x4006; k->cx=255; k->dx=260; return 0;
    }
    if (sub==0x60) {
        unsigned form=k->cx&255; if (form>2 || (k->cx>>8 && k->cx>>8!=0x80)) return -FS_EINVAL;
        if (s->lfn.drive_only) return -FS_ENOENT;
        if (!form) {
            unsigned n; e=path_to_ucs2(name,s->lfn.unicode,260,&n); if (e) return e;
            for (unsigned i=0;i<n;i++) s->lfn.unicode[i]=path_upper(s->lfn.unicode[i]);
            e=path_from_ucs2(s->lfn.unicode,n,s->lfn.resolved,FS_PATH_BYTES); if (e) return e;
            if(g<26)s->lfn.resolved[0]=(char)('A'+g);
        }
        else if ((e=lfn_resolve(s,g,name,form==1))) return e;
        if ((k->cx&0x8000) && !form && s->lfn.subst) {
            /* Syntactic canonicalization must not look up a nonexistent leaf,
             * including when preserving the SUBST letter. */
            size_t root=strlen(s->lfn.root);
            const char *tail=s->lfn.resolved+root;
            memmove(s->lfn.resolved+2,tail,strlen(tail)+1);
            s->lfn.resolved[0]=(char)('A'+s->lfn.logical);
        } else if ((k->cx&0x8000) && (e=lfn_virtual(s,g,form!=2))) return e;
        e=lfn_oem(s,s->lfn.resolved,s->lfn.raw,form==1 ? 67 : 261,0,0); if (e<0) return e;
        return ugwr(s,at(k->es,k->di),s->lfn.raw,(unsigned)e+1) ? 0 : IFS_BAD_POINTER;
    }
    if (sub==0x3b) {
        if(g==26)return IFS_BAD_PARENT; /* DOS has no UNC current drive/CDS. */
        if ((e=lfn_resolve(s,g,name,true))) return e==-FS_ENOENT || e==-FS_ENOTDIR ? IFS_BAD_PARENT : e;
        if (name[3] && !(s->lfn.entry.attr&FAT_ATTR_DIR)) return IFS_BAD_PARENT;
        e=lfn_oem(s,s->lfn.resolved,s->lfn.raw,67,0,0); if (e<0) return e;
        /* The ordinary DOS API keeps the same CDS and can immediately use
         * relative short names in the new directory. */
        struct dos_file_far cds=plus(layout(s)->cds,s->lfn.logical*layout(s)->cds_stride);
        return gwr(s,cds,s->lfn.raw,(unsigned)e+1) ? 0 : IFS_BAD_POINTER;
    }
    if (s->view[g].readonly) return -FS_EACCES;
    if (sub==0x39) { e=vfs_mkdir(t,name,0); return e==-FS_EEXIST ? -FS_EACCES : path_error(t,name,e); }
    if (sub==0x3a) {
        if ((e=lfn_resolve(s,g,name,true))) return e==-FS_ENOENT || e==-FS_ENOTDIR ? IFS_BAD_PARENT : e;
        if (cds_current(s,g,s->lfn.resolved)) return IFS_CURRENT_DIRECTORY;
        e=vfs_rmdir(t,name); return e==-FS_ENOENT || e==-FS_ENOTDIR ? IFS_BAD_PARENT : e;
    }
    unsigned h; char *to=s->lfn.path[1]; e=lfn_path(s,at(k->es,k->di),to,&h);
    if (e==IFS_CHAIN || (!e && h!=g)) return IFS_DOS(17);
    if (e) return e;
    return path_error(t,name,vfs_rename(t,name,to));
}
/* Failure evidence uses the original registers, never resolver scratch left
 * by another call. Keep the redirector's bounded OEM leaf preview; requests
 * with no name (or an unreadable name) still retain their function/error. */
static void lfn_failure_name(struct dfv2_ifs *s,const struct dfv2_call *k,char out[13]) {
    unsigned sub=k->ax&255,charset=1; const char *name=0;
    out[0]=0;
    if (sub==0xa6) {
        struct dos_file_far jft; unsigned count; uint8_t index;
        if (lfn_jft(s,lfn_psp(s),&jft,&count) || k->bx>=count ||
            !grd(s,plus(jft,k->bx),&index,1) || index>=layout(s)->sft_count) return;
        struct dos_file_far p=layout(s)->slot[index];
        struct dfv2_call handle={.es=p.seg,.di=p.off};
        failure_name(s,&handle,0x06,out); return;
    }
    if (sub==0x4f || sub==0xa1) {
        for (unsigned i=0;i<DFV2_IFS_SEARCHES;i++) {
            struct dfv2_ifs_search *c=&s->search[i];
            if (c->used && c->lfn && c->psp==lfn_psp(s) && c->handle==k->bx) { name=c->find.pattern; break; }
        }
    } else {
        unsigned off=k->dx;
        switch (sub) {
        case 0xa8: charset=k->dx&15; if (charset>2) return; /* fall through */
        case 0x60: case 0x6c: off=k->si; break;
        case 0xaa: if (k->bx>>8) return; break; /* create SUBST only */
        case 0x39: case 0x3a: case 0x3b: case 0x41: case 0x43:
        case 0x4e: case 0x56: case 0xa0: break;
        default: return; /* time conversion, drive query, unsupported call */
        }
        if (lfn_string(s,at(k->ds,(uint16_t)off),s->lfn.path[0],charset)) return;
        name=s->lfn.path[0];
        for (const char *p=name;*p;p++) if (*p=='\\' || *p=='/' || *p==':') name=p+1;
    }
    if (!name) return;
    unsigned n=0;
    while (*name && n<12) {
        uint16_t c; if (path_decode(&name,&c)) { out[0]=0; return; }
        int cp=path_oem(c,s->ops.country==39 ? 850 : 437); out[n++]=(char)(cp<0 ? '_' : cp);
    }
    out[n]=0;
}
/* Journal admission can itself fail before the service parses the name.
 * Select its real backing drive first, so that such an INT24 names the
 * request's drive, including SUBST, rather than the preceding request's. */
static int lfn_mutation_drive(struct dfv2_ifs *s,const struct dfv2_call *k) {
    uint8_t current,b[2];
    if (!grd(s,layout(s)->field[DFV2_DRIVE],&current,1) ||
        !grd(s,at(k->ds,(k->ax&255)==0x6c ? k->si : k->dx),b,2)) return IFS_BAD_POINTER;
    unsigned logical=current;
    /* fx-bc-nw4: a UNC name belongs to no drive letter (view 26); the
     * current drive's view says nothing about it. */
    if ((b[0]=='\\' || b[0]=='/') && (b[1]=='\\' || b[1]=='/')) return s->view[26].readonly ? -FS_EACCES : 0;
    if (b[1]==':') {
        unsigned c=b[0]; if (c>='a' && c<='z') c-=32;
        if (c<'A' || c>'Z') return IFS_BAD_PARENT;
        logical=c-'A';
    }
    unsigned g; int e=lfn_drive(s,logical,&g);
    return e ? e : s->view[g].readonly ? -FS_EACCES : 0;
}
