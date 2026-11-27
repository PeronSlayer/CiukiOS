/* Canonical CiukiDOS DFV2 consumer of the shared session redirector.
 * Private records only; the guest's existing AH bitmap/IFS callouts suffice.
 * SPDX-License-Identifier: GPL-2.0-only */
static bool ifs_network_check(struct dfv2_ifs *s,struct dos_file_far p,size_t n,bool write)
{ return n<=65536u-p.off&&s->ops.check(s->ops.arg,lin(p),n,write); }
static void ifs_network_read(struct dfv2_ifs *s,struct dos_file_far p,void *out,size_t n)
{ s->ops.read(s->ops.arg,lin(p),out,n); }
static void ifs_network_write(struct dfv2_ifs *s,struct dos_file_far p,const void *in,size_t n)
{ s->ops.write(s->ops.arg,lin(p),in,n); }
static int ifs_network_name(struct dfv2_ifs *s,const char *in,char *out,unsigned capacity,bool upper)
{
    unsigned n=0;
    while(*in) {
        uint16_t c;if(path_decode(&in,&c))return -FS_EILSEQ;
        if(upper)c=path_upper(c);int byte=path_oem(c,s->ops.country==39 ? 850 : 437);
        if(byte<0||n+1>=capacity)return -FS_ENAMETOOLONG;
        out[n++]=c=='/'?'\\':(char)byte;
    }
    out[n]=0;return 0;
}
#define DNET_STATE struct dfv2_ifs
#define DNET_FRAME struct dfv2_call
#define check ifs_network_check
#define read_guest ifs_network_read
#define write_guest ifs_network_write
#define DNET_NAME(d,in,out,cap,upper) ifs_network_name(d,in,out,cap,upper)
#define BAD_POINTER IFS_BAD_POINTER
#define NO_MORE IFS_NO_MORE
#include "dos_file_network.inc"
#undef NO_MORE
#undef BAD_POINTER
#undef DNET_NAME
#undef write_guest
#undef read_guest
#undef check
/* FreeDOS truename passes UNC unchanged and current_ldt=FFFF:FFFF to the
 * redirector. Keep that device-less identity in the SFT rather than borrowing
 * a mapped letter (which could be removed independently). */
static int network_unc(struct dfv2_ifs *s,char *path,unsigned *guest)
{
    struct vfs_table *t=network_table(s);
    if(!t||!vfs_network_resolve)return -FS_ENXIO;
    char *normalized=fs_contig_alloc(FS_PATH_BYTES);if(!normalized)return -FS_ENOMEM;
    int e=vfs_network_resolve(t,path,normalized);
    if(e>0) {
        memcpy(path,normalized,strlen(normalized)+1);
        s->view[26]=(struct dfv2_ifs_view){.table=t,.drive=2,.generation=t->vfs->generation[2],.network=true};
        s->owned|=1u<<26;*guest=26;e=0;
    } else if(!e)e=-FS_EINVAL;
    fs_contig_free(normalized,FS_PATH_BYTES);return e;
}
/* The VM's private C: and authorized host views keep their existing CDS
 * identities. Network letters use the same local-IFS transport bit, with
 * IOCTL reporting remote status; no physical DPB or sector I/O is invented. */
static void network_sync(struct dfv2_ifs *s)
{
    struct vfs_table *t=network_table(s);if(!t||!vfs_network_mapping)return;
    const struct dfv2_layout *l=layout(s);if(!l->cds_stride||l->cds_stride<88)return;
    struct np_mapping *m=fs_contig_alloc(sizeof(*m));if(!m)return;
    uint32_t seen=0;
    for(unsigned i=0;i<26;i++) {
        bool connected=false;memset(m,0,sizeof(*m));
        int e=vfs_network_mapping(t,2,m,0,i,&connected);if(e) { if(e!=-FS_ENOENT)seen=~0u;break; }
        if(m->letter<'A'||m->letter>'Z')continue;unsigned g=m->letter-'A';
        if(g>=l->cds_count||(s->view[g].table&&!s->view[g].network))continue;
        struct dos_file_far p=plus(l->cds,g*l->cds_stride);uint8_t cds[88];
        if(!grd(s,p,cds,sizeof(cds))||!ifs_network_check(s,p,sizeof(cds),true))continue;
        if(!s->view[g].network&&(u16(cds+0x43)&0xf000))continue;
        seen|=1u<<g;
        if(!s->view[g].network||!(u16(cds+0x43)&DFV2_CDS_IFS)) {
            memset(cds,0,sizeof(cds));cds[0]=(uint8_t)('A'+g);cds[1]=':';cds[2]='\\';
            w16(cds+0x43,DFV2_CDS_IFS);w16(cds+0x4f,2);cds[0x51]=2;
            if(!gwr(s,p,cds,sizeof(cds)))continue;
            s->view[g]=(struct dfv2_ifs_view){.table=t,.drive=(uint8_t)g,.generation=t->vfs->generation[g],.network=true};
            s->owned|=1u<<g;
        }
    }
    for(unsigned g=0;g<26;g++)if(s->view[g].network&&!(seen&(1u<<g))) {
        uint8_t empty[88]={0};struct dos_file_far p=plus(l->cds,g*l->cds_stride);
        /* Retain the tombstone view/owned bit for old SFTs. Chaining those
         * handles into the local FAT path after force removal is unsafe. */
        (void)gwr(s,p,empty,sizeof(empty));
    }
    fs_contig_free(m,sizeof(*m));
}
static int network_direct(struct dfv2_ifs *s,struct dfv2_call *k)
{
    unsigned op=k->ax&255,g=26;
    if(op==3) {
        char drive[16];int e=network_string(s,at(k->ds,k->si),drive,sizeof(drive),0);if(e)return e;
        unsigned letter=path_upper((uint8_t)drive[0]);
        if(!drive[0]||drive[1]!=':'||drive[2]||letter<'A'||letter>'Z')return -FS_EINVAL;
        g=letter-'A';if(g>=layout(s)->cds_count)return IFS_BAD_DRIVE;
        uint8_t cds[88];struct dos_file_far p=plus(layout(s)->cds,g*layout(s)->cds_stride);
        if(!grd(s,p,cds,sizeof(cds))||!ifs_network_check(s,p,sizeof(cds),true))return IFS_BAD_POINTER;
        if(!s->view[g].network&&(s->view[g].table||(u16(cds+0x43)&0xf000)))return -FS_EEXIST;
    }
    int e=network_service(s,k);
    if(!e) {
        network_sync(s);
        if(op==3&&(g>=26||!s->view[g].network)) {
            struct np_mapping rollback={.letter='A'+g};bool connected=false;
            (void)vfs_network_mapping(network_table(s),4,&rollback,0,0,&connected);
            e=-FS_ENOMEM;
        }
    }
    return e;
}
