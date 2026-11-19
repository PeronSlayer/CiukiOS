/* Observe errors from the guest DOS dispatcher before any IFS callout.
 * Entries match a real IRET continuation (including the DPMI return stub),
 * never a guessed kernel address. No guest state is changed.
 * SPDX-License-Identifier: GPL-2.0-only */
#define DOS_FAILURE_OBSERVERS 16u
#define DOS_FAILURE_PATH 128u
struct dos_failure_entry {
    struct dos_file_frame input;
    uint32_t ifs_failed;
    uint16_t psp;
    unsigned origin;
    char path[DOS_FAILURE_PATH];
};
struct dos_failure_state {
    struct dos_failure_entry entry[DOS_FAILURE_OBSERVERS];
    unsigned count,logged;
    uint64_t next;
};
/* 0: handle/query call; 1: DS:DX; 2: DS:SI; 3: FCB at DS:DX;
 * -1: no DOS file error convention (including AH=59h's error query). */
static int dos_failure_path_kind(uint16_t ax) {
    unsigned ah=ax>>8,al=ax&255;
    if (ah==0x71) {
        if (al==0x60 || al==0x6c || al==0xa9) return 2;
        if (al==0x39 || al==0x3a || al==0x3b || al==0x41 || al==0x43 || al==0x4e || al==0x56 || al==0xa0) return 1;
        return 0; /* unsupported LFN functions return AX=7100h */
    }
    if (ah==0x0f || ah==0x10 || (ah>=0x11 && ah<=0x17) || ah==0x21 || ah==0x22 || ah==0x27 || ah==0x28) return 3;
    if (ah==0x39 || ah==0x3a || ah==0x3b || ah==0x3c || ah==0x3d || ah==0x41 || ah==0x43 ||
        ah==0x4b || ah==0x4e || ah==0x56 || ah==0x5a || ah==0x5b) return 1;
    if (ah==0x60 || ah==0x6c) return 2;
    if (ah==0x36 || ah==0x3e || ah==0x3f || ah==0x40 || ah==0x42 || ah==0x44 || ah==0x45 ||
        ah==0x46 || ah==0x47 || ah==0x4f || ah==0x57 || ah==0x5c || ah==0x68 || ah==0x69 || ah==0x6a || ah==0x73) return 0;
    return -1;
}
static void dos_failure_name(struct dosvm *v,const struct dos_file_frame *f,int kind,char *out) {
    if (!kind) { memcpy(out,"-",2); return; }
    uint32_t off=kind==2 ? f->si : f->dx;
    if (kind==3) {
        uint8_t fcb[44];
        if (off>65536-sizeof(fcb) || dosvm_read(v,vm_ptr(f->ds,off),fcb,sizeof(fcb))) {
            memcpy(out,"<invalid>",10); return;
        }
        const uint8_t *p=fcb+(fcb[0]==255 ? 7 : 0);
        unsigned n=0;
        if (*p && *p<=26) { out[n++]=(char)('A'+*p-1); out[n++]=':'; }
        for (unsigned i=1;i<=8 && p[i]!=' ';i++) out[n++]=p[i]>=32 && p[i]<127 ? (char)p[i] : '?';
        if (p[9]!=' ') { out[n++]='.';
            for (unsigned i=9;i<=11 && p[i]!=' ';i++) out[n++]=p[i]>=32 && p[i]<127 ? (char)p[i] : '?'; }
        out[n]=0; return;
    }
    for (unsigned i=0;i<DOS_FAILURE_PATH-1;i++) {
        uint8_t c;
        if (off+i>=65536 || dosvm_read(v,vm_ptr(f->ds,off+i),&c,1)) {
            memcpy(out,"<invalid>",10); return;
        }
        if (!c) { out[i]=0; return; }
        out[i]=c>=32 && c<127 ? (char)c : '?';
    }
    out[DOS_FAILURE_PATH-1]=0;
}
static void dos_failure_enter(struct dosvm *v,struct dos_failure_state *s,uint32_t failed,
                              uint16_t psp,const struct dos_file_frame *f,unsigned origin) {
    int kind=dos_failure_path_kind(f->ax);
    if (kind<0) return;
    if (s->count==DOS_FAILURE_OBSERVERS) {
        memmove(s->entry,s->entry+1,sizeof(s->entry)-sizeof(s->entry[0])); s->count--;
    }
    struct dos_failure_entry *e=&s->entry[s->count++];
    *e=(struct dos_failure_entry){.input=*f,.ifs_failed=failed,.psp=psp,.origin=origin};
    dos_failure_name(v,f,kind,e->path);
}
static void dos_failure_return(struct dosvm *v,struct dos_failure_state *s,uint32_t failed,
                               const struct dos_file_frame *f) {
    for (unsigned i=s->count;i-- > 0;) {
        struct dos_failure_entry *e=&s->entry[i]; const struct dos_file_frame *in=&e->input;
        if (in->cs!=f->cs || in->ip!=f->ip || in->ss!=f->ss || in->sp!=f->sp) continue;
        s->count=i; /* retire this call and any abandoned nested continuations */
        unsigned ah=in->ax>>8;
        bool fcb=dos_failure_path_kind(in->ax)==3;
        bool error=fcb ? (f->ax&255)==255 : ah==0x36 ? f->ax==0xffff : (f->flags&1)!=0;
        if (!error || failed!=e->ifs_failed) return; /* the IFS already records its own errors */
        /* COMMAND probes these LFN services before using the short-name
         * API. CF=1/AX=7100h is the documented unsupported answer, not a
         * file/device failure. Retire it without consuming the log quota. */
        if ((in->ax==0x7160 || in->ax==0x7147) && f->ax==0x7100) return;
        /* fx-dosarea: FreeCOM's LOADHIGH/LH (FDAUTO.BAT "LH C:\\SHARE.COM")
         * relocates its XMS-swap transient portion by EXECing the invalid
         * name ";=/", which "will fail, but won't display an error message"
         * (FreeCOM shell/loadhigh.c, initialise()). That designed file-not-
         * found is not a failure of the guest's file system either. */
        if (in->ax==0x4b00 && f->ax==2 && !strncmp(e->path,";=/",4)) return;
        uint64_t now=file_wall(v);
        if (s->logged>=8 && now<s->next) return;
        if (s->logged<8) s->logged++;
        s->next=now+1000000u;
        klog("[dosvm] dos-fail fn=%04x name=%s dos=%u bx=%04x origin=%u psp=%04x vm=%u generation=%u",
             (unsigned)in->ax,e->path,(unsigned)(fcb ? f->ax&255 : f->ax),(unsigned)in->bx,
             e->origin,(unsigned)e->psp,v->info.key.id,v->info.key.generation);
        return;
    }
}
