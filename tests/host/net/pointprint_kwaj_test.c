/* Deterministic KWAJ corruption/cancellation corpus under sanitizers; inputs are
 * authored by the Python oracle. SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_kwaj.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned polls, stop;
static int poll(void *v) { (void)v; polls++; return stop && polls==stop ? -ECANCELED : 0; }
int main(int argc, char **argv)
{
    assert(argc==3);
    FILE *f=fopen(argv[1],"rb"); assert(f);
    static uint8_t raw[1u<<20]; size_t n=fread(raw,1,sizeof(raw),f); assert(n && !fclose(f));
    uint32_t expect=(uint32_t)strtoul(argv[2],NULL,10);
    uint8_t *out=(void *)1; uint32_t bytes=7;
    int e=pp_kwaj_expand(raw,(uint32_t)n,8u<<20,NULL,poll,&out,&bytes);
    assert(!e && out && bytes==expect); free(out);
    unsigned total=polls;
    /* A failing poll at every boundary is returned unchanged with no output. */
    for (unsigned at=1; at<=total; at++) {
        polls=0; stop=at; out=(void *)1; bytes=7;
        e=pp_kwaj_expand(raw,(uint32_t)n,8u<<20,NULL,poll,&out,&bytes);
        assert(e==-ECANCELED && !out && !bytes);
    }
    stop=0;
    /* Every prefix and thousands of deterministic corruptions: any outcome but a
     * crash, a leak or an oversized/inconsistent success is fine. */
    uint8_t *copy=malloc(n+1); assert(copy);
    uint32_t state=0x4b57414au;
    for (unsigned trial=0; trial<4096+n; trial++) {
        memcpy(copy,raw,n); size_t length=n;
        if (trial<n) length=trial;
        else for (unsigned j=0;j<1+trial%6;j++) {
            state=state*1664525u+1013904223u; size_t at=state%n;
            state=state*1664525u+1013904223u; copy[at]=(uint8_t)(state>>24);
        }
        out=(void *)1; bytes=7;
        e=pp_kwaj_expand(copy,(uint32_t)length,1u<<16,NULL,poll,&out,&bytes);
        if (e) assert(e<0 && !out && !bytes);
        else assert(out && bytes<=(1u<<16)), free(out);
    }
    free(copy);
    assert(pp_kwaj_expand(raw,(uint32_t)n,(uint32_t)expect-1,NULL,poll,&out,&bytes)==-EFBIG && !out);
    printf("PASS KWAJ expansion: boundary cancellation, %u prefixes/corruptions, limit\n",4096u+(unsigned)n);
    return 0;
}
