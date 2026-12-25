/* Deterministic two-producer replay of Wine's patched legacy_rejection.
 * The native rendering test separately checks the actual format conversion.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <string.h>
typedef int LONG, BOOL, HRESULT;
typedef unsigned GLenum;
struct wined3d_format { unsigned id, alpha_size; };
struct wined3d_texture { struct {const struct wined3d_format *format;} resource; };
enum { WINED3D_TSS_COLOR_OP, WINED3D_TSS_COLOR_ARG1, WINED3D_TSS_COLOR_ARG2,
       WINED3D_TSS_ALPHA_OP, WINED3D_TSS_ALPHA_ARG1, WINED3D_TSS_ALPHA_ARG2 };
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define WARN(...) ((void)0)
#define legacy_s3tc(f) 0
#define ciuki_d3dformat(id) (id)
static unsigned records, order[32];
static void ciuki_texture_diag(const char *event, const uint32_t *v, unsigned n)
{
    assert(!strcmp(event,"d3d-texenv") && n==15 && records<32); /* fx-gtatexenv: + applied */
    order[records++]=v[1];
}
static void produce(unsigned color);
static LONG InterlockedIncrement(LONG *p)
{
    LONG n=++*p;
    if(n==1) {
        produce(2);
        assert(records==1 && order[0]==2);
    }
    return n;
}
static LONG InterlockedCompareExchange(LONG *p,LONG value,LONG test)
{
    LONG old=*p;
    if(old==test) *p=value;
    return old;
}
static void InterlockedExchange(LONG *p,LONG value) { *p=value; }
#include "rejection.inc"
static void produce(unsigned color)
{
    uint32_t tss[6]={color};
    legacy_rejection(tss,NULL,0,0,0,0,0,-1,0);
}
int main(void)
{
    produce(1);
    assert(records==2 && order[1]==1);
    produce(1);produce(2);
    assert(records==2);
    for(unsigned i=3;i<100;i++) produce(i);
    assert(records==32 && order[31]==32);
    return 0;
}
