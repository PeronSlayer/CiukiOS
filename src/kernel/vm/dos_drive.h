/* Private DOS disk-query encoding. No file or raw-sector authority.
 * RBIL DOS 4+/7 DPB; docs/validation/fx-dosdrive.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOS_DRIVE_H
#define CIUKI_DOS_DRIVE_H
#include "../fs/fat.h"
#include "../fs/vfs.h"

/* Only these packets can be read without acquiring raw-sector authority.
 * DOS 4+ BPB_SIZEOF is 25; FAT32's extended BPB is 53 bytes. */
static inline unsigned dos_drive_packet_bytes(unsigned category,unsigned minor) {
    if (category!=8 && category!=0x48) return 0;
    return minor==0x60 ? (category==8 ? 32 : 92) : minor==0x66 ? 25 : minor==0x67 ? 2 : 0;
}
static inline int dos_drive_control_error(unsigned category,unsigned minor) {
    if (category!=8 && category!=0x48) return -FS_EOPNOTSUPP;
    switch (minor) {
    case 0x40: case 0x41: case 0x42: case 0x46: case 0x47: case 0x61: case 0x62:
    case 0x4a: case 0x4b: case 0x6a: case 0x6b:
        return -FS_EACCES; /* no authorized DOS metadata setter or volume lock */
    default: return -FS_EOPNOTSUPP; /* includes removable-media 48h/68h */
    }
}
struct dos_drive_boot_read { struct fat_volume *volume; uint8_t *sector; };
static int dos_drive_boot_read(void *arg) {
    struct dos_drive_boot_read *r=arg;
    return cache_read(r->volume->cache,r->volume->dev,r->volume->start,r->sector);
}
/* Fixed boot-sector metadata only, under the mapped volume's reservation.
 * Nothing here accepts a guest sector number or grants write authority. */
static __attribute__((noinline)) int dos_drive_packet(struct vfs_table *t,unsigned drive,uint32_t generation,
                                                     unsigned category,unsigned minor,uint8_t b[92]) {
    unsigned n=dos_drive_packet_bytes(category,minor);
    if (!n) return dos_drive_control_error(category,minor);
    if ((minor==0x60 && (b[0]&~5u)) || (minor==0x66 && fs_rd16(b)) ||
        (minor==0x67 && b[0])) return -FS_EINVAL;
    struct vfs *space=t->vfs;
    int e=vfs_admit(space,vfs_drive_mask(drive),t->request); if (e) return e;
    struct fat_volume *v=space->volumes[drive];
    if (space->generation[drive]!=generation || !vfs_drive_present(space,drive)) e=-FS_EAGAIN;
    else if (minor==0x67) {
        if (!v) e=vfs_ro_check_locked(space,drive);
        if (!e) { b[0]=0; b[1]=1; } /* access allowed does not imply writable */
    } else if (!v || (category==0x48 && v->type!=32)) e=-FS_EOPNOTSUPP;
    else if (minor==0x66) {
        memset(b,0,25); fs_wr32(b+2,v->volume_serial); memset(b+6,' ',11);
        if (v->volume_label[0]) memcpy(b+6,v->volume_label,strlen(v->volume_label));
        else memcpy(b+6,"NO NAME    ",11);
        memcpy(b+17,v->type==32 ? "FAT32   " : v->type==16 ? "FAT16   " : "FAT12   ",8);
    } else {
        uint8_t boot[512]; struct dos_drive_boot_read read={v,boot};
        struct vfs_io_state io=vfs_io_begin_mode_locked(space,VFS_WINDOW_VALIDATE);
        e=vfs_io_window_call(space,v,false,dos_drive_boot_read,&read);
        vfs_io_end_locked(space,io);
        if (!e && (space->generation[drive]!=generation || space->volumes[drive]!=v)) e=-FS_EAGAIN;
        if (!e) {
            uint8_t special=b[0]; memset(b,0,n); b[0]=special;
            bool removable=(space->drive_flags[drive]&VFS_DRIVE_REMOVABLE)!=0;
            b[1]=removable ? 7 : 5; fs_wr16(b+2,removable ? 0 : 1);
            uint32_t track=(uint32_t)fs_rd16(boot+24)*fs_rd16(boot+26);
            uint64_t cylinders=track ? (v->sectors+track-1)/track : 0;
            fs_wr16(b+4,cylinders>65535 ? 65535 : (uint16_t)cylinders);
            memcpy(b+7,boot+11,category==8 ? 25 : 53);
        }
    }
    vfs_unlock(space); return e;
}

static inline void dos_drive_dpb(uint8_t b[61],unsigned guest,const struct fat_volume *v,
                                 uint32_t clusters,uint32_t free_clusters,unsigned spc) {
    b[0]=(uint8_t)guest;
    fs_wr16(b+2,512); b[4]=(uint8_t)(spc-1); b[5]=0;
    for (unsigned n=spc;n>1;n>>=1) b[5]++;
    fs_wr16(b+6,v ? v->reserved : 1); b[8]=v ? v->fats : 2;
    fs_wr16(b+9,v ? v->root_entries : 512);
    fs_wr16(b+0xb,v && v->type!=32 ? v->data_sector : 0);
    fs_wr16(b+0xd,v && v->type==32 ? 0 : clusters+1);
    fs_wr16(b+0xf,v && v->type!=32 ? v->fat_sectors : 0);
    fs_wr16(b+0x11,v && v->type!=32 ? v->root_sector : 0);
    b[0x17]=v ? v->media : 0xf8; b[0x18]=0;
    fs_wr16(b+0x1d,v && v->next_free<0xffff ? v->next_free : 2);
    fs_wr16(b+0x1f,v && v->type==32 ? (uint16_t)free_clusters : free_clusters>0xfffe ? 0xffff : free_clusters);
    fs_wr16(b+0x21,free_clusters>>16);
    fs_wr16(b+0x23,v && v->type==32 ? v->active_fat|((v->ro_reasons&FAT_RO_ACTIVE_ONLY) ? 0x80 : 0) : 0);
    fs_wr16(b+0x25,v && v->type==32 ? v->fsinfo : 0xffff);
    fs_wr16(b+0x27,v && v->type==32 ? v->backup : 0xffff);
    fs_wr32(b+0x29,v ? v->data_sector : 0);
    fs_wr32(b+0x2d,clusters+1); fs_wr32(b+0x31,v ? v->fat_sectors : 0);
    fs_wr32(b+0x35,v && v->type==32 ? v->root : 0);
    fs_wr32(b+0x39,v ? v->next_free : 2);
}
static inline void dos_drive_space(uint32_t *spc,uint32_t *total,uint32_t *avail) {
    while ((*total>0xfffe || *avail>0xfffe) && *spc<128) {
        *spc*=2; *total/=2; *avail/=2;
    }
    if (*total>0xfffe) *total=0xfffe;
    if (*avail>*total) *avail=*total;
}
#endif
