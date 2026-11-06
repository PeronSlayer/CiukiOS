/* KERNEL operations that use flat shared services rather than native handles.
 * Heap, selector and task identities remain in runtime_kernel.c.
 * SPDX-License-Identifier: MIT */
#include "internal.h"
static int eq(const char *a,const char *b){while(*a && *a==*b){a++;b++;}return !*a && !*b;}
int w16ui_kernel_export(struct w16ui *c,const struct w16ui_export *e,const uint32_t *a,
                         struct w16ui_scope *s,uintptr_t *out) {
    const char *name=e->name;
    if(eq(name,"lstrcpy") || eq(name,"lstrcat") || eq(name,"lstrcpyn")) {
        int bounded=eq(name,"lstrcpyn");
        uint32_t n=0,offset=0,capacity=bounded?a[2]:65536u-(a[0]&65535);
        if(!capacity){*out=a[0];return 1;}
        const char *input=0;
        if(bounded) {
            char *copy=w16ui_scope_block(c,s,capacity);if(!copy)return 0;
            unsigned limit=65536u-(a[1]&65535),i=0;
            for(;i+1<capacity;i++) {
                if(i==limit || !w16ui_read(c,a[1]+i,copy+i,1))return w16ui_fail(c,487,"win16-string-input-range");
                if(!copy[i])break;
            }
            copy[i]=0;input=copy;
        } else input=w16ui_scope_string(c,s,a[1],0);
        if(!input)return 0;
        if(eq(name,"lstrcat")) {
            const char *prefix=w16ui_scope_string(c,s,a[0],0);if(!prefix)return 0;
            while(prefix[offset])offset++;
        }
        while(input[n])n++;
        if(bounded && n>=capacity)n=capacity-1;
        if(offset>65535u-(a[0]&65535) || n+1>65536u-(a[0]&65535)-offset)
            return w16ui_fail(c,487,"win16-string-output-range");
        if(!w16ui_write(c,a[0]+offset,input,n))return 0;
        const char zero=0;
        if(!w16ui_write(c,a[0]+offset+n,&zero,1))return 0;
        *out=a[0];return 1;
    }
    if(eq(name,"GetDriveType")) {
        char root[]="A:\\";
        if(a[0]>25){*out=0;return 1;}root[0]+=(char)a[0];
        uintptr_t address=c->ops.resolve(c->opaque,"kernel32.dll","GetDriveTypeA");
        if(!address)return w16ui_fail(c,127,"win16-native-export-missing");
        typedef unsigned (W32API *fn)(const char *);
        unsigned type=((fn)address)(root);*out=type<2?0:type==5?3:type;return 1;
    }
    uint32_t result;
    if(!c->ops.kernel)return w16ui_fail(c,50,"win16-kernel-runtime-unbound");
    if(!c->ops.kernel(c->opaque,e->ordinal,a,&result))return 0;
    *out=result;return 1;
}
