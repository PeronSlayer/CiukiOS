/* Driver's actual custom-EDID path, with read-only option/file providers.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "third_party/xf86-video-ati-6.14.6/ciuki/gen/radeon_output.c"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include <assert.h>
#include <stdlib.h>
static unsigned live, attempts, refuse, opens, closes;
static long result = 128;
static unsigned char edid[128];
static void *allocate(void *ctx, size_t size)
{ (void)ctx; if (++attempts == refuse) return NULL; void *p=calloc(1,size); if(p)live++; return p; }
static void release(void *ctx, void *p, size_t size) { (void)ctx; (void)size; assert(p && live);live--;free(p); }
static int file_open(void *ctx, const char *path, void **handle)
{ (void)ctx; assert(!strcmp(path,"edid"));opens++;*handle=edid;return 0; }
static long file_read(void *ctx, void *handle, void *out, size_t size)
{ (void)ctx; assert(handle==edid && size==128); if(result>=0)memcpy(out,edid,(size_t)result); return result; }
static int file_close(void *ctx, void *handle) { (void)ctx; assert(handle==edid);closes++;return 0; }
static void cleanup(RADEONOutputPrivatePtr private)
{
    if(private->custom_mon) {xfree(private->custom_mon->rawData);xfree(private->custom_mon);}
    private->custom_mon=NULL;private->custom_edid=FALSE;
}
int main(void)
{
    struct xddx_services services={.alloc=allocate,.free=release,.file_open=file_open,.file_read=file_read,.file_close=file_close};
    struct xddx p={.sv=&services};xddx_current=&p;
    /* Literal, immutable option: upstream's temporary token delimiters must
     * not corrupt the caller's configuration or its second output. */
    const char *option="VGA-0:edid:digital;DVI-0:edid:analog";
    OptionInfoRec options[]={{OPTION_CUSTOM_EDID,"CustomEDID",OPTV_STRING,{.str=(char *)option},TRUE},{-1,NULL,OPTV_NONE,{0},FALSE}};
    RADEONInfoRec info={.Options=options};ScrnInfoRec scrn={.driverPrivate=&info};
    RADEONOutputPrivateRec private={0};xf86OutputRec output={.scrn=&scrn,.driver_private=&private,.name="VGA-0"};
    const unsigned char magic[8]={0,255,255,255,255,255,255,0};memcpy(edid,magic,8);
    edid[18]=1;edid[19]=3;
    for(unsigned i=0;i<127;i++)edid[127]-=edid[i];
    unsigned start=attempts;RADEONGetHardCodedEDIDFromFile(&output);
    assert(private.custom_edid && private.custom_mon && (private.custom_mon->rawData[0x14]&128));
    unsigned allocations=attempts-start;cleanup(&private);assert(!live && opens==closes);
    assert(!strcmp(option,"VGA-0:edid:digital;DVI-0:edid:analog"));
    RADEONGetHardCodedEDIDFromFile(&output);
    RADEONGetHardCodedEDIDFromFile(&output); /* replace the old custom snapshot */
    xf86MonPtr clone=xddx_edid_clone(private.custom_mon);assert(clone);
    cleanup(&private);assert(clone->rawData[18]==1);xfree(clone->rawData);xfree(clone);assert(!live);
    for(unsigned fail=1;fail<=allocations;fail++) {
        refuse=attempts+fail;RADEONGetHardCodedEDIDFromFile(&output);refuse=0;
        assert(!private.custom_edid && !private.custom_mon && !live && opens==closes);
    }
    for(result=-1;result<128;result++) {
        RADEONGetHardCodedEDIDFromFile(&output);assert(!private.custom_mon && !live && opens==closes);
    }
    edid[10]^=1;RADEONGetHardCodedEDIDFromFile(&output);assert(!private.custom_edid && !live);edid[10]^=1;
    edid[0]=1;edid[127]--;RADEONGetHardCodedEDIDFromFile(&output);assert(!private.custom_edid && !live);
    edid[0]=0;edid[127]++;
    output.name="DVI-0";RADEONGetHardCodedEDIDFromFile(&output);
    assert(private.custom_edid && !(private.custom_mon->rawData[0x14]&128));cleanup(&private);
    output.name="VGA-1";RADEONGetHardCodedEDIDFromFile(&output);assert(!private.custom_edid && !live);
    services.file_open=NULL;output.name="VGA-0";RADEONGetHardCodedEDIDFromFile(&output);
    assert(!private.custom_edid && !private.custom_mon && !live && opens==closes);
    xddx_free_all();xddx_current=NULL;
    puts("Radeon custom EDID: PASS (immutable options, two outputs, forced type, OOM, short/error reads, header/checksum failure, missing provider, cleanup)");
    return 0;
}
