/* Windows 95/98 long-file-name search and volume services for a Win16 program
 * (INT 21h AX=714Eh FindFirst, 714Fh FindNext, 71A1h FindClose, 71A0h volume
 * information), served only to the Win16 host origin (DOS_FILE_HOST): the
 * V86 DOS box answers the same functions through the IFS (dos_unified_lfn.inc),
 * which this file mirrors register for register. One name space: the search
 * runs on the native VFS with long-name matching (VFS_FIND_LFN), exactly as
 * the IFS does, so a long name, its real alias and the 8.3 form seen by
 * 4Eh/4Fh are the same directory entry. Included only by dos_file.c.
 *
 * Sources (read 2026-11-19; the decisions are in docs/validation/fx-inst-win16.md):
 *  - Ralf Brown's Interrupt List 61, INT 21/AX=714Eh, 714Fh, 71A0h, 71A1h
 *    (https://fd.lod.bz/rbil/interrup/dos_kernel/21714e.html and siblings):
 *    registers, the 318-byte FindData record (tables 01778-01780), the
 *    volume flags (table 01783), "CF set on call", short name empty without
 *    a long-name entry (Windows 95B).
 *  - Microsoft Long Filename Specification 0.5, section 6 (karry.cz mirror):
 *    explicit search handles, allowable/required attribute masks.
 *  - DOSBox-X src/dos/dos.cpp DOS_Int21_714e/714f/71a0/71a1 (explicit handle,
 *    AX=4Fxxh after FindNext, "FAT" with CX=255 DX=260 BX=4006h).
 *  - FreeDOS kernel/inthndlr.c case 0x71 (WITHLFNAPI): 714Eh/714Fh/71A0h/71A1h
 *    are reserved and answered "unsupported" (AX=7100h); FreeDOS has no
 *    implementation to follow, only that error convention.
 *  - Wine 10.0 dlls/krnl386.exe16/int21.c INT21_LongFilename: the Win16-side
 *    behaviour (OEM names, handle in AX, GetVolumeInformation + 4000h).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "dos_lfn_time.inc"
#define LFN_MAX_PATH 260u
#define LFN_RECORD 318u
/* FindData text fields: the pinned CP437 page; an unrepresentable character
 * becomes '_' and sets the matching Unicode conversion flag (RBIL #01780). */
static int lfn_oem(const char *utf8,uint8_t *out,unsigned capacity,unsigned *flags,unsigned bit) {
    unsigned n=0;
    while (*utf8) {
        uint16_t ch; if (path_decode(&utf8,&ch)) return -FS_EILSEQ;
        if (n+1>=capacity) return -FS_ENAMETOOLONG;
        int byte=path_cp437(ch); if (byte<0) { byte='_'; *flags|=bit; }
        out[n++]=(uint8_t)byte;
    }
    out[n]=0; return (int)n;
}
static bool lfn_served(uint16_t ax) { return ax==0x714e || ax==0x714f || ax==0x71a0 || ax==0x71a1; }
/* The FindData record of one directory entry, written to ES:DI. */
static int lfn_find_data(struct dos_file *d,struct dos_file_frame *f,const struct fat_entry *entry) {
    uint8_t b[LFN_RECORD]; unsigned flags=0; memset(b,0,sizeof(b));
    fs_wr32(b,entry->attr); lfn_times(b+4,entry,f->si==1); fs_wr32(b+0x20,entry->size);
    int e=lfn_oem(entry->name,b+0x2c,LFN_MAX_PATH,&flags,1); if (e<0) return e;
    const char *alias=entry->alias[0] ? entry->alias : entry->name;
    /* RBIL 714Eh note (Windows 95B): the short name is empty when the file
     * has no long-name entry and the name is already its 8.3 form. */
    if (entry->lfn_count || !path_equal(entry->name,alias)) {
        e=lfn_oem(alias,b+0x130,14,&flags,2); if (e<0) return e;
    }
    write_guest(d,(struct dos_file_far){f->di,f->es},b,sizeof(b));
    f->cx=(uint16_t)flags; return 0;
}
/* Skip entries that lack a required attribute (CH); the end of the directory
 * is DOS error 18 for both calls, as in the IFS (lfn_find_entry). */
static int lfn_match(struct dos_file_cursor *c,struct fat_entry *entry,int e) {
    for (unsigned guard=0;!e;guard++) {
        if (guard>=65536u) return -FS_ELOOP;
        if ((entry->attr&c->required)==c->required) return 0;
        e=vfs_find_next(c->table,&c->find,entry);
    }
    return e==-FS_ENOENT ? NO_MORE : e;
}
static struct dos_file_cursor *lfn_cursor(struct dos_file *d,struct dos_file_process *p,unsigned handle) {
    for (unsigned i=0;i<DOS_FILE_SEARCHES;i++) {
        struct dos_file_cursor *c=&d->cursor[i];
        if (c->used && c->lfn && c->handle==handle && c->psp==p->psp) return c;
    }
    return 0;
}
static int lfn_find(struct dos_file *d,struct dos_file_process *p,struct dos_file_frame *f,bool first) {
    if (f->si>1) return -FS_EINVAL;
    if (!check(d,(struct dos_file_far){f->di,f->es},LFN_RECORD,true)) return BAD_POINTER;
    reap_cursors(d);
    struct fat_entry entry; int e;
    if (first) {
        char path[FS_PATH_BYTES],native[FS_PATH_BYTES]; struct vfs_table *t; unsigned g;
        e=guest_string(d,f->ds,f->dx,path); if (e) return e;
        struct dos_file_cursor *c=0;
        /* A live handle is never evicted to make room for another search. */
        for (unsigned i=0;i<DOS_FILE_SEARCHES;i++) if (!d->cursor[i].used) { c=&d->cursor[i]; break; }
        if (!c) return -FS_EMFILE;
        e=route(d,path,&t,native,&g,false); if (e) return e;
        struct vfs_find find;
        /* No VFS_FIND_DOS: native long-name matching, plus the native aliases. */
        e=vfs_find_first(t,native,(uint8_t)((f->cx&0x3f)|VFS_FIND_LFN),&find,&entry);
        if (e && e!=-FS_ENOENT) return e;
        if (!e) {
            *c=(struct dos_file_cursor){.lfn=true,.id=++d->search_sequence,.psp=p->psp,.drive=(uint8_t)g,
                .required=(uint8_t)(f->cx>>8),.find=find,.table=t};
            e=lfn_match(c,&entry,0);
        } else e=NO_MORE;
        /* A missing ancestor is path-not-found (3), not "no more files" (18). */
        if (e==NO_MORE) { int pe=path_error(t,native,-FS_ENOENT); e=pe==-FS_ENOENT ? NO_MORE : pe; }
        if (!e) e=lfn_find_data(d,f,&entry);
        if (e) return e;
        bool clash;
        do {
            if (++d->lfn_next==0 || d->lfn_next==0xffff) d->lfn_next=1;
            clash=false;
            for (unsigned i=0;i<DOS_FILE_SEARCHES;i++)
                if (d->cursor[i].used && d->cursor[i].lfn && d->cursor[i].handle==d->lfn_next) clash=true;
        } while (clash);
        c->handle=d->lfn_next; c->used=true; f->ax=c->handle; return 0;
    }
    struct dos_file_cursor *c=lfn_cursor(d,p,f->bx);
    if (!c) return -FS_EBADF;
    c->table->request=&d->request; c->table->owner=owner(d,p->psp); d->active_drive=c->drive;
    struct vfs_find old=c->find;
    e=lfn_match(c,&entry,vfs_find_next(c->table,&c->find,&entry));
    if (!e) e=lfn_find_data(d,f,&entry);
    if (e) { c->find=old; return e; }
    f->ax=(uint16_t)(0x4f00|(f->bx&255)); return 0;
}
/* 71A0h: file-system name, flags 4006h (case preserved, Unicode names, LFN
 * functions: RBIL #01783; 4002h on a CD), longest component 255 and path 260. Windows 98
 * names a FAT32 volume "FAT32" (Wine returns the host name the same way);
 * the V86 IFS (dos_unified_lfn.inc) gives the same answer since round 3. */
static int lfn_volume(struct dos_file *d,struct dos_file_frame *f) {
    char path[FS_PATH_BYTES],native[FS_PATH_BYTES]; struct vfs_table *t; unsigned g;
    int e=guest_string(d,f->ds,f->dx,path); if (e) return e;
    e=route(d,path,&t,native,&g,false); if (e) return e;
    unsigned drive=(unsigned)(native[0]-'A');
    if (drive>=26) return -FS_EOPNOTSUPP;
    const struct fat_volume *v=t->vfs->volumes[drive];
    const struct fs_ro_volume *ro=t->vfs->ro_volumes[drive];
    const char *fs=v ? (v->type==32 ? "FAT32" : "FAT") :
        ro && ro->ops && !strncmp(ro->ops->name,"ntfs",5) ? "NTFS" : ro ? "CDFS" : 0;
    if (!fs) return -FS_EOPNOTSUPP;
    unsigned n=(unsigned)strlen(fs)+1;
    if (f->cx<n) return LFN_BAD_LENGTH;
    struct dos_file_far out={f->di,f->es};
    if (!check(d,out,n,true)) return BAD_POINTER;
    write_guest(d,out,fs,n);
    /* fx-scrun: a CD (CDFS) stores no Unicode names: FS_UNICODE_STORED_ON_DISK
     * (4) is clear, as in the Win32 flags (sdk/win32/kernel32/files.c
     * k32_volume_flags: Storm's CD check needs the bit clear on CDFS). */
    f->ax=0; f->bx=v || !strncmp(fs,"NTFS",5) ? 0x4006 : 0x4002; f->cx=255; f->dx=LFN_MAX_PATH; return 0;
}
static int lfn_service(struct dos_file *d,struct dos_file_process *p,struct dos_file_frame *f) {
    switch (f->ax&255) {
    case 0x4e: return lfn_find(d,p,f,true);
    case 0x4f: return lfn_find(d,p,f,false);
    case 0xa0: return lfn_volume(d,f);
    default: { /* 71A1h */
        struct dos_file_cursor *c=lfn_cursor(d,p,f->bx);
        if (!c) return -FS_EBADF;
        c->used=false; return 0;
    }
    }
}
