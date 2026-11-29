/* fx-ndis round 17 (lead decision 3): Windows 98 install selection on the
 * owner's driver pack (read-only; skipped when the pack is absent; nothing
 * of it is copied into the repository). argv: pack root, temporary store.
 * Each INF is previewed from its media folder, installed into the temporary
 * store, passes the trusted staged reparse and is removed.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "apps/control/driver_pack.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
static int read_package(void *ctx,const char *name,uint32_t off,void *out,size_t cap,size_t *got)
{
    char p[1024];snprintf(p,sizeof(p),"%s/%s",(const char *)ctx,name);
    int fd=open(p,O_RDONLY);if(fd<0) return -1;
    ssize_t n=pread(fd,out,cap,off);close(fd);if(n<0) return -1;*got=(size_t)n;return 0;
}
struct expect {
    const char *dir,*inf; struct ndp_device dev;
    int win98; const char *install,*binary,*service;
};
int main(int argc,char **argv)
{
    if(argc!=3) return 2;
    setvbuf(stdout,NULL,_IONBF,0);
    static const struct expect cases[]={
        /* Realtek's 98/ME media: Windows 98 installs RTL8139.ndi with
         * Rtnic.sys (the NT section's Rtnicxp.sys is not on this media). */
        {"added/Realtek RTL8100 Series 98ME/98ME","Netrtlx.inf",
         {.vendor=0x10ec,.device=0x8139,.sub_vendor=0x10ec,.sub_device=0x8139,.revision=0x10},1,"RTL8139.ndi","Rtnic.sys","Rtnic"},
        /* 3Com 3C905B (W9X90XBC.INF): its Windows 98 miniport El90xBC3.sys
         * is not in this folder; the NT install is used. */
        {"Driver/D","W9X90XBC.INF",{.vendor=0x10b7,.device=0x9200},0,NULL,NULL,NULL},
        /* Cisco Aironet 340/350 (netX500.inf): PCX500.sys serves both. */
        {"Driver/D","netX500.inf",{.vendor=0x14b9,.device=0x2500},1,NULL,"PCX500.sys",NULL},
        /* Linksys WMP54GS ($Windows 95$): the Windows 98 install of
         * BCMWL5.SYS, on the media beside the NT files. */
        {"Driver/D/A1100","WMP54GSa.inf",{.vendor=0x14e4,.device=0x4318,.sub_vendor=0x1737,.sub_device=0x0042},1,NULL,"BCMWL5.SYS",NULL},
    };
    struct dp_plan *plan=malloc(sizeof(*plan));assert(plan);
    unsigned checks=0;
    for(unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++) {
        const struct expect *c=&cases[i];char root[1024],reason[160],installed[1024];
        snprintf(root,sizeof(root),"%s/%s",argv[1],c->dir);
        int e=dp_preview(plan,root,c->inf,&c->dev,reason);
        printf("%s/%s: %d %s [win98=%u install=%s service=%s binary=%s media=%s]\n",c->dir,c->inf,e,reason,plan->win98,
               plan->manifest.install,plan->manifest.service,plan->manifest.files[plan->manifest.binary].name,plan->manifest.media);
        assert(!e && (int)plan->win98==c->win98);
        const struct ndp_manifest *m=&plan->manifest;
        if(c->win98) assert(!m->services[0]);else assert(strcasestr(m->install,".nt") && m->services[0]);
        if(c->install) assert(!strcasecmp(m->install,c->install));
        if(c->binary) assert(!strcasecmp(m->files[m->binary].name,c->binary));
        if(c->service) assert(!strcasecmp(m->service,c->service));
        /* DIRID 1's folder is the media folder, as Win32 names it. */
        assert(m->media[0]=='C' && m->media[1]==':' && strstr(m->media,c->dir[0]=='a'?"98ME":"Driver"));
        /* Stage the verified files as the SYSTEM transaction stages them
         * (store names) and run the trusted reparse on that snapshot. */
        snprintf(installed,sizeof(installed),"%s/%s",argv[2],m->package);
        assert(!mkdir(installed,0700));
        for(unsigned f=0;f<m->file_count;f++) assert(!dp_extract_verified(plan,f,root,installed,m->files[f].name));
        {   /* registry.ndp: the manifest's value region, as the store writes it. */
            char file[1200];snprintf(file,sizeof(file),"%s/registry.ndp",installed);
            int fd=open(file,O_WRONLY|O_CREAT|O_EXCL,0600);assert(fd>=0);size_t n=ndp_registry_bytes(m);
            assert(!n || write(fd,ndp_registry_tail(m),n)==(ssize_t)n);assert(!close(fd));
        }
        e=dp_verify_staged(m,read_package,installed,reason);if(e) printf("verify: %d %s\n",e,reason);assert(!e);
        for(unsigned f=0;f<m->file_count;f++) { char file[1200];snprintf(file,sizeof(file),"%s/%s",installed,m->files[f].name);assert(!unlink(file)); }
        { char file[1200];snprintf(file,sizeof(file),"%s/registry.ndp",installed);assert(!unlink(file)); }
        assert(!rmdir(installed));
        checks+=8;
    }
    free(plan);
    printf("PASS fx-ndis round 17 pack selection: %u checks, %zu INFs\n",checks,sizeof(cases)/sizeof(*cases));
    return 0;
}
