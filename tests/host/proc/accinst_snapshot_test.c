/* Production image snapshots with generated headers and virtual SFX payloads.
 * No private installer bytes are needed. SPDX-License-Identifier: MIT */
#include <ciuki/abi.h>
#include "fat.h"
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define PAGE_SIZE 4096u
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
static uint8_t *pages[64];
static unsigned held;
static unsigned allocations, fail_allocation, reads, fail_read;
static uint32_t pmm_alloc(void) {
    if (++allocations == fail_allocation) return 0;
    for (unsigned i=1;i<ARRAY_SIZE(pages);i++) if (!pages[i]) {
        pages[i]=calloc(1,PAGE_SIZE);assert(pages[i]);held++;return i;
    }
    return 0;
}
static void pmm_free(uint32_t i) { assert(pages[i]);free(pages[i]);pages[i]=0;held--; }
#define P2V(i) ((void *)pages[(i)])
#define kfree free
static void (*klog)(const char *, ...);
#include "accinst_snapshot.inc"
static uint8_t head[8192], buffer[BLKDEV_READ_BYTES];
static uint32_t furthest;
static void put16(unsigned at,uint32_t n) { head[at]=(uint8_t)n;head[at+1]=(uint8_t)(n>>8); }
static void put32(unsigned at,uint32_t n) { put16(at,n);put16(at+2,n>>16); }
static int read_source(struct image_source *s,uint32_t at,uint32_t n) {
    if (++reads == fail_read) return -EIO;
    if(at+n>furthest)furthest=at+n;
    memset(s->buffer,0,n);
    if(at<sizeof(head)){unsigned take=sizeof(head)-at;if(take>n)take=n;memcpy(s->buffer,head+at,take);}
    return 0;
}
/* fx-peimage: a keyed open (the image cache's) of a PE whose view is past
 * the snapshot bound gets a paged image: the snapshot keeps only the first
 * run, the size is the view, the rest is read on demand from the file.
 * Unsigned and signed (a certificate after an overlay) WinZip-like layouts,
 * 64 MiB + 8 KiB of mapped payload; the plain open still refuses them. */
static void paged_view(void) {
    const unsigned pe=128, payload=64u*1024*1024+8192, raw=1024;
    for(unsigned sign=0;sign<2;sign++) {
        const uint32_t view=raw+payload, file_bytes=view+(sign ? 1024u*1024+8 : 0);
        memset(head,0,sizeof(head));furthest=0;
        head[0]='M';head[1]='Z';put32(60,pe);memcpy(head+pe,"PE\0\0",4);
        put16(pe+6,2);put16(pe+20,224);put16(pe+24,0x10b);
        put32(pe+84,512);put32(pe+116,16);
        if(sign){put32(pe+152,view+1024*1024);put32(pe+156,8);}
        memcpy(head+pe+248,".text",5);
        put32(pe+256,4096);put32(pe+260,4096);put32(pe+264,512);put32(pe+268,512);
        memcpy(head+pe+288,"_winzip_",8);
        put32(pe+296,payload);put32(pe+300,8192);put32(pe+304,payload);put32(pe+308,raw);
        put32(pe+324,0x42000040);
        for(unsigned keyed=0;keyed<2;keyed++){
            struct file_image *im=calloc(1,sizeof(*im));assert(im);im->bytes=file_bytes;
            struct image_source source={.read=read_source,.buffer=buffer,.paged_ok=keyed};
            int result=image_snapshot(im,&source);
            assert(result==(keyed ? 0 : -ENOEXEC));
            assert(furthest==BLKDEV_READ_BYTES);  /* neither reads past the first run */
            if(keyed){
                assert(im->paged && im->bytes==view && im->pages==BLKDEV_READ_BYTES/PAGE_SIZE && held==im->pages+1); /* + one list page */
                uint8_t copy[sizeof(head)];
                assert(!image_read(im,0,copy,sizeof(copy)) && !memcmp(copy,head,sizeof(head)));
                assert(image_read(im,BLKDEV_READ_BYTES,copy,1)==-ENOEXEC); /* the backing's, not the snapshot's */
            }
            image_close(im);assert(!held);
        }
    }
    puts("PASS fx-peimage paged view: 64 MiB+ signed/unsigned SFX views paged for keyed opens (first run only, size = view), refused by the plain open");
}
static void mapped_payload_boundary(void) {
    /* A packer can put its payload in a real, discardable PE section.
     * Unlike a certificate or overlay, that section belongs to the image.
     * fx-peimage: the plain (snapshot) open keeps refusing it past 32 MiB;
     * only a keyed open pages it (paged_view above). */
    const unsigned pe=128, file_bytes=55647232;
    for(unsigned mapped=0;mapped<2;mapped++) {
        memset(head,0,sizeof(head));furthest=0;
        head[0]='M';head[1]='Z';put32(60,pe);memcpy(head+pe,"PE\0\0",4);
        put16(pe+6,2);put16(pe+20,224);put16(pe+24,0x10b);
        put32(pe+84,512);put32(pe+116,16);
        memcpy(head+pe+248,".text",5);
        put32(pe+256,4096);put32(pe+260,4096);
        put32(pe+264,4096);put32(pe+268,4096);
        memcpy(head+pe+288,"_packed_",8);
        put32(pe+296,mapped ? file_bytes-8192 : 0);put32(pe+300,8192);
        put32(pe+304,mapped ? file_bytes-8192 : 0);put32(pe+308,8192);
        put32(pe+324,0x42000040); /* initialized, readable, discardable */
        struct file_image *im=calloc(1,sizeof(*im));assert(im);im->bytes=file_bytes;
        struct image_source source={.read=read_source,.buffer=buffer};
        uint32_t view=0;assert(image_pe_view(im,&source,&view)==1);
        assert(view==(mapped ? file_bytes : 8192));
        int result=image_snapshot(im,&source);
        assert(result==(mapped ? -ENOEXEC : 0));
        assert(furthest==BLKDEV_READ_BYTES);
        image_close(im);assert(!held);
    }
    puts("PASS mapped payload boundary: discardable section counts, overlay does not; the snapshot open refuses >32 MiB views");
}
static int snapshot_attempt(void) {
    struct file_image *im=calloc(1,sizeof(*im));assert(im);
    im->bytes=64u*1024*1024;
    struct image_source source={.read=read_source,.buffer=buffer};
    allocations=reads=0;
    int result=image_snapshot(im,&source);
    if (!result) {
        uint8_t copy[sizeof(head)];
        assert(im->bytes==3*BLKDEV_READ_BYTES);
        assert(!image_read(im,0,copy,sizeof(copy)) && !memcmp(copy,head,sizeof(head)));
    }
    /* image_snapshot_open closes this private snapshot on every error;
     * exercise the same release after partial reads and page allocations. */
    image_close(im);assert(!held);
    return result;
}
static void snapshot_failure_cleanup(void) {
    const unsigned pe=128;
    memset(head,0,sizeof(head));
    head[0]='M';head[1]='Z';put32(60,pe);memcpy(head+pe,"PE\0\0",4);
    put16(pe+6,1);put16(pe+20,224);put16(pe+24,0x10b);
    put32(pe+84,512);put32(pe+116,16);
    put32(pe+264,3*BLKDEV_READ_BYTES-4096);put32(pe+268,4096);
    fail_allocation=fail_read=0;
    assert(!snapshot_attempt());
    const unsigned allocation_count=allocations, read_count=reads;
    assert(allocation_count>BLKDEV_READ_BYTES/PAGE_SIZE && read_count==3);
    for(unsigned failure=1;failure<=allocation_count;failure++) {
        fail_allocation=failure;
        assert(snapshot_attempt()==-ENOMEM);
        fail_allocation=0;
        assert(!snapshot_attempt());
    }
    for(unsigned failure=1;failure<=read_count;failure++) {
        fail_read=failure;
        assert(snapshot_attempt()==-EIO);
        fail_read=0;
        assert(!snapshot_attempt());
    }
    printf("PASS snapshot rollback: %u allocation failures, %u read failures, zero retained pages and successful retries\n",
           allocation_count,read_count);
}
int main(void) {
    for(unsigned unaligned=0;unaligned<2;unaligned++) {
    unsigned pe=128+unaligned;memset(head,0,sizeof(head));
    head[0]='M';head[1]='Z';put32(60,pe);memcpy(head+pe,"PE\0\0",4);
    put16(pe+6,1);put16(pe+20,224);put16(pe+24,0x10b);put32(pe+84,512);put32(pe+116,16);
    /* One section at 4 KiB, 4 KiB of raw data. Certificate follows a large
     * self-extracting overlay, neither is part of the mapped image. */
    put32(pe+264,4096);put32(pe+268,4096);put32(pe+152,64u*1024*1024-8);put32(pe+156,8);
    struct file_image *im=calloc(1,sizeof(*im));assert(im);im->bytes=64u*1024*1024;
    struct image_source source={.read=read_source,.buffer=buffer};
    assert(!image_snapshot(im,&source));
    assert(im->bytes==8192 && furthest==BLKDEV_READ_BYTES && im->pages==BLKDEV_READ_BYTES/PAGE_SIZE);
    uint8_t copy[8192];assert(!image_read(im,0,copy,sizeof(copy)) && !memcmp(copy,head,sizeof(head)));
    assert(image_read(im,8192,copy,1)==-EIO);
    image_close(im);assert(!held);
    }
    mapped_payload_boundary();
    paged_view();
    snapshot_failure_cleanup();
    puts("PASS signed installer snapshot: aligned/unaligned PE, overlay/certificate unread, original headers, 32 MiB snapshot cap (paged above it for keyed opens), no leaked pages");
}
