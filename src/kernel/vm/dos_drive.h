/* Private DOS disk-query encoding. No file or raw-sector authority.
 * RBIL DOS 4+/7 DPB; docs/validation/fx-dosdrive.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOS_DRIVE_H
#define CIUKI_DOS_DRIVE_H
#include "../fs/fat.h"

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
