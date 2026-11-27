/* INT 21h/5Fh through the same IFS/MPR session as native/Win32 callers.
 * Microsoft MS-DOS Encyclopedia, Function 5Fh. SPDX-License-Identifier: MIT */
#include "../fs/vfs_network.h"
#pragma weak vfs_network_resolve
#pragma weak vfs_network_mapping
#ifndef DNET_STATE
#define DNET_STATE struct dos_file
#define DNET_FRAME struct dos_file_frame
#endif
#ifndef DNET_NAME
#define DNET_NAME(d,in,out,cap,upper) dos_name(in,out,cap,upper)
#endif
static struct vfs_table *network_table(DNET_STATE *d)
{
    for(unsigned i=0;i<26;i++) if(d->view[i].table && d->view[i].table->subject && d->view[i].table->vfs->network) return d->view[i].table;
    return 0;
}
static int network_string(DNET_STATE *d,struct dos_file_far from,char *out,unsigned cap,unsigned *consumed)
{
    unsigned at=0;
    for(unsigned i=0;i<128;i++) {
        if(i>65535u-from.off) return BAD_POINTER;
        struct dos_file_far a={(uint16_t)(from.off+i),from.seg}; uint8_t c;
        if(!check(d,a,1,false)) return BAD_POINTER; read_guest(d,a,&c,1);
        if(!c) { out[at]=0; if(consumed) *consumed=i+1; return 0; }
        uint16_t u=path_from_oem(c,d->ops.country==39 ? 850 : 437); char encoded[4]; int e=path_from_ucs2(&u,1,encoded,sizeof(encoded)); if(e) return e;
        unsigned n=(unsigned)strlen(encoded); if(at+n>=cap) return -FS_ENAMETOOLONG;
        memcpy(out+at,encoded,n); at+=n;
    }
    return -FS_ENAMETOOLONG;
}
static int network_service(DNET_STATE *d,DNET_FRAME *f)
{
    struct vfs_table *t=network_table(d); unsigned op=f->ax&255;
    if(!t || !vfs_network_mapping || op<2 || op>4) return -FS_EOPNOTSUPP;
    struct np_mapping *m=fs_contig_alloc(sizeof(*m)); if(!m) return -FS_ENOMEM;
    memset(m,0,sizeof(*m)); int e=0; bool connected=false;
    char local[16]={0},remote[384]={0},password[128]={0};
    struct dos_file_far a={f->si,f->ds},b={f->di,f->es};
    if(op==2) {
        e=vfs_network_mapping(t,2,m,0,f->bx,&connected);
        if(e==-FS_ENOENT) e=NO_MORE;
        if(!e) {
            local[0]=(char)m->letter; local[1]=':';
            e=DNET_NAME(d,m->target,remote,128,false);
            if(!e && (!check(d,a,strlen(local)+1,true) || !check(d,b,strlen(remote)+1,true))) e=BAD_POINTER;
            if(!e) { write_guest(d,a,local,strlen(local)+1); write_guest(d,b,remote,strlen(remote)+1);
                f->bx=(uint16_t)((connected ? 0 : 0x100)|4); f->cx=(uint16_t)m->dos_data; }
        }
    } else {
        e=network_string(d,a,local,sizeof(local),0);
        if(!e && (!local[0] || local[1]!=':' || local[2])) e=-FS_EINVAL;
        if(!e) m->letter=path_upper((uint8_t)local[0]);
        if(!e && op==3) {
            if((f->bx&255)!=4) e=-FS_EOPNOTSUPP;
            unsigned consumed=0;
            if(!e) e=network_string(d,b,remote,sizeof(remote),&consumed);
            if(!e && consumed>65535u-b.off) e=BAD_POINTER;
            if(!e) { b.off=(uint16_t)(b.off+consumed); e=network_string(d,b,password,sizeof(password),0); }
            if(!e) {
                /* Older DOS syntax permits a single leading backslash. */
                size_t n=strlen(remote); unsigned prefix=remote[0]=='\\' && remote[1]!='\\' ? 1 : 0;
                if(n+prefix>=sizeof(m->target)) e=-FS_ENAMETOOLONG;
                else { if(prefix) m->target[0]='\\'; memcpy(m->target+prefix,remote,n+1); m->dos_data=f->cx; }
            }
        }
        if(!e) e=vfs_network_mapping(t,op,m,password,0,&connected);
    }
    volatile unsigned char *wipe=(void *)password; for(unsigned i=0;i<sizeof(password);i++) wipe[i]=0;
    fs_contig_free(m,sizeof(*m)); return e;
}
#undef DNET_STATE
#undef DNET_FRAME
