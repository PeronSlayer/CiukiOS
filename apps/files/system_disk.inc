/* SPDX-License-Identifier: MIT. Qualified unified CiukiDOS payload only.
 * Prepare a FAT12 diskette transaction in memory; the generation-checked
 * exclusive whole-diskette service publishes its boot sector last. */
#include "system_disk.h"
static unsigned sys_u16(const uint8_t *p) { return p[0]|(unsigned)p[1]<<8; }
int fm_system_boot_patch(const uint8_t boot[512], uint8_t *image, uint32_t sectors)
{
    if (!boot || !image || sectors<720 || sectors>5760 || boot[0]!=0xeb ||
        boot[2]!=0x90 || memcmp(boot+54,"FAT12   ",8) || boot[510]!=0x55 || boot[511]!=0xaa)
        return -EINVAL;
    unsigned spc=image[13],reserved=sys_u16(image+14),roots=sys_u16(image+17);
    unsigned fats=image[16],fat=sys_u16(image+22);
    uint32_t total=sys_u16(image+19);
    if (!total) total=desk_link_get32(image+32);
    uint32_t data=reserved+fats*fat+(roots*32u+511)/512;
    uint32_t clusters=spc && total>data ? (total-data)/spc : 0;
    if (sys_u16(image+11)!=512 || !spc || (spc&(spc-1)) || !reserved ||
        fats!=2 || !fat || !roots || total!=sectors || data>=total || !clusters ||
        clusters>=4085 || ((clusters+2)*3u+1)/2>fat*512u ||
        !sys_u16(image+24) || !sys_u16(image+26) || desk_link_get32(image+28) ||
        image[510]!=0x55 || image[511]!=0xaa) return -EINVAL;
    if (memcmp(image+reserved*512,image+(reserved+fat)*512,fat*512u)) return -EIO;
    /* Geometry, volume ID, label and filesystem ID remain byte for byte. */
    memcpy(image,boot,3); memcpy(image+62,boot+62,448);
    image[36]=0; image[510]=0x55; image[511]=0xaa;
    return 0;
}
static int sys_cancel(const struct fm_system_disk *r)
{ return r->cancel && r->cancel(r->ctx) ? -ECANCELED : 0; }
static unsigned sys_fat_get(const uint8_t *fat,unsigned cluster)
{
    unsigned at=cluster+cluster/2, value=fat[at]|(unsigned)fat[at+1]<<8;
    return cluster&1 ? value>>4 : value&0xfff;
}
static void sys_fat_set(uint8_t *fat,unsigned cluster,unsigned value)
{
    unsigned at=cluster+cluster/2;
    if (cluster&1) { fat[at]=(uint8_t)((fat[at]&15)|(value<<4)); fat[at+1]=(uint8_t)(value>>4); }
    else { fat[at]=(uint8_t)value; fat[at+1]=(uint8_t)((fat[at+1]&0xf0)|(value>>8)); }
}
static int sys_claim_chain(const uint8_t *fat,unsigned clusters,unsigned first,
                            uint8_t used[512],unsigned *length)
{
    *length=0;
    for(unsigned at=first;at;) {
        if(at<2 || at>=clusters+2 || at>=0xff0 || (used[at/8]&(1u<<(at%8))))return -EIO;
        used[at/8]|=(uint8_t)(1u<<(at%8));(*length)++;
        unsigned next=sys_fat_get(fat,at);
        if(next>=0xff8)break;
        if(next<2 || next>=clusters+2 || next>=0xff0)return -EIO;
        at=next;
    }
    return 0;
}
/* Mirrored FATs do not prove unique ownership. Claim every reachable chain
 * before freeing a system file: cross-links must never overwrite user data. */
static int sys_validate_ownership(const uint8_t *image,uint32_t sectors,const struct fm_system_disk *request)
{
    unsigned reserved=sys_u16(image+14),fat_sectors=sys_u16(image+22),roots=sys_u16(image+17);
    unsigned data=reserved+fat_sectors*2+(roots*32u+511)/512;
    unsigned cluster_bytes=image[13]*512u,clusters=(sectors-data)/image[13];
    const uint8_t *fat=image+reserved*512,*root=image+(reserved+fat_sectors*2)*512;
    struct sys_directory { uint16_t first,parent; };
    struct sys_directory *pending=calloc(clusters+1,sizeof(*pending));
    if(!pending)return -ENOMEM;
    uint8_t used[512]={0};unsigned queued=1;int e=0;
    for(unsigned dir=0;dir<queued && !e;dir++) {
        e=sys_cancel(request);if(e)break;
        unsigned first=pending[dir].first,at=first;int finished=0;
        do {
            const uint8_t *entries=first?image+(data+(at-2)*image[13])*512:root;
            unsigned count=first?cluster_bytes/32:roots;
            for(unsigned i=0;i<count && !e;i++) {
                const uint8_t *p=entries+i*32;
                if(!p[0]) { finished=1;break; }
                if(p[0]==0xe5 || (p[11]&0x3f)==15)continue;
                if(p[11]&8) { if(p[11]&16)e=-EIO;continue; }
                unsigned cluster=sys_u16(p+26),length=0;
                if(!memcmp(p,".          ",11) || !memcmp(p,"..         ",11)) {
                    unsigned expected=p[1]=='.'?pending[dir].parent:first;
                    if(!first || !(p[11]&16) || cluster!=expected)e=-EIO;
                    continue;
                }
                e=sys_claim_chain(fat,clusters,cluster,used,&length);if(e)break;
                if(p[11]&16) {
                    if(!cluster || queued>=clusters+1) { e=-EIO;break; }
                    pending[queued++]=(struct sys_directory){(uint16_t)cluster,(uint16_t)first};
                } else if(length!=((uint64_t)desk_link_get32(p+28)+cluster_bytes-1)/cluster_bytes)e=-EIO;
            }
            if(!first || finished || e)break;
            at=sys_fat_get(fat,at);
        } while(at<0xff8);
    }
    for(unsigned at=2;!e && at<clusters+2 && at<0xff0;at++) {
        unsigned value=sys_fat_get(fat,at);
        if(value && value!=0xff7 && !(used[at/8]&(1u<<(at%8))))e=-EIO;
    }
    free(pending);return e;
}
static int sys_install_file(uint8_t *image,uint32_t sectors,const char *name,
                            const uint8_t *bytes,unsigned size,int optional)
{
    unsigned reserved=sys_u16(image+14),fat_sectors=sys_u16(image+22),roots=sys_u16(image+17);
    unsigned data=reserved+fat_sectors*2+(roots*32u+511)/512;
    unsigned cluster_bytes=image[13]*512u,clusters=(sectors-data)/image[13];
    uint8_t *fat=image+reserved*512,*root=image+(reserved+fat_sectors*2)*512,*entry=NULL;
    char shortname[11]; memset(shortname,' ',11);
    const char *dot=strchr(name,'.'); unsigned base=dot ? (unsigned)(dot-name) : (unsigned)strlen(name);
    if (!base || base>8 || (dot && strlen(dot+1)>3)) return -EINVAL;
    memcpy(shortname,name,base); if (dot) memcpy(shortname+8,dot+1,strlen(dot+1));
    for (unsigned i=0;i<roots;i++) {
        uint8_t *p=root+i*32;
        if ((!p[0] || p[0]==0xe5) && !entry) entry=p;
        if (!p[0]) break;
        if (p[0]!=0xe5 && p[11]!=15 && !memcmp(p,shortname,11)) {
            if (p[11]&0x18) return -EISDIR;
            if (optional) return 0;
            entry=p; break;
        }
    }
    if (!entry) return -ENOSPC;
    unsigned old=entry[0] && entry[0]!=0xe5 ? sys_u16(entry+26) : 0;
    /* Validate and release the old chain only in this private snapshot.
     * Any failure discards the entire snapshot without touching the disk. */
    uint8_t seen[512]={0};
    for (unsigned at=old;at;) {
        if (at<2 || at>=clusters+2 || at>=0xff0 || (seen[at/8]&(1u<<(at%8)))) return -EIO;
        seen[at/8]|=(uint8_t)(1u<<(at%8));
        unsigned next=sys_fat_get(fat,at);
        if (next<0xff8 && (next<2 || next>=clusters+2 || next>=0xff0)) return -EIO;
        sys_fat_set(fat,at,0); at=next>=0xff8 ? 0 : next;
    }
    unsigned count=(size+cluster_bytes-1)/cluster_bytes,first=0,last=0,offset=0;
    for (unsigned at=2;count && at<clusters+2 && at<0xff0;at++) if (!sys_fat_get(fat,at)) {
        if (!first) first=at;
        if (last) sys_fat_set(fat,last,at);
        sys_fat_set(fat,at,0xfff); last=at;
        uint8_t *out=image+(data+(at-2)*image[13])*512;
        unsigned n=size-offset<cluster_bytes ? size-offset : cluster_bytes;
        memset(out,0,cluster_bytes); memcpy(out,bytes+offset,n); offset+=n; count--;
    }
    if (count) return -ENOSPC;
    memset(entry,0,32); memcpy(entry,shortname,11); entry[11]=0x20;
    if (!strcmp(name,"KERNEL.SYS") || !strcmp(name,"CIUKIDF.SYS")) entry[11]|=6;
    entry[26]=(uint8_t)first; entry[27]=(uint8_t)(first>>8); entry[24]=0x21; desk_link_put32(entry+28,size);
    memcpy(fat+fat_sectors*512,fat,fat_sectors*512);
    return 0;
}
int fm_system_disk_install(const struct fm_vfs *fs,const struct fm_system_disk *r)
{
    if (!fs || !r || r->drive>=2 || !r->generation || !r->image || r->sectors<720 || r->sectors>5760)
        return -EINVAL;
    uint8_t *boot=NULL,*image=NULL; unsigned n=0;
    int e=op_read(fs,"/system/dos/sys/BOOT12.BIN",&boot,512,&n);
    if (!e && n!=512) e=-EINVAL;
    if (!e) { image=malloc((size_t)r->sectors*1024); if (!image) e=-ENOMEM; }
    struct ciuki_floppy_image request={.version=CIUKI_MEDIA_VERSION,.size=sizeof(request),
        .drive=r->drive,.generation=r->generation,.sectors=r->sectors};
    if (!e) e=sys_cancel(r);
    if (!e) e=r->image(0,&request,image);
    if (!e) memcpy(image+(size_t)r->sectors*512,image,(size_t)r->sectors*512);
    if (!e) e=fm_system_boot_patch(boot,image,r->sectors);
    if (!e) e=sys_validate_ownership(image,r->sectors,r);
    static const char *const names[]={"KERNEL.SYS","COMMAND.COM","CIUKIDF.SYS","FDCONFIG.SYS","FDAUTO.BAT","COPYING.TXT","FREECOM.TXT","SUPPL.TXT"};
    for (unsigned i=0;!e && i<sizeof(names)/sizeof(*names);i++) {
        char path[FM_PATH]; uint8_t *bytes=NULL; unsigned size=0;
        e=fm_join(path,"/system/dos/sys",names[i]);
        if (!e) e=op_read(fs,path,&bytes,256u*1024u,&size);
        if (!e && !size) e=-EINVAL;
        if (!e) e=sys_cancel(r);
        if (!e) e=sys_install_file(image,r->sectors,names[i],bytes,size,i>=3);
        free(bytes);
    }
    if (!e) e=sys_cancel(r);
    /* No cancellation after this boundary; service flushes/read-checks every
     * write and validates the original physical generation before effects. */
    request.flags=CIUKI_FLOPPY_COMPARE;
    if (!e) e=r->image(1,&request,image);
    free(image); free(boot); return e;
}
