/* Independent Python-authored cabinet vectors, real production decoder.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_cab.h"
#include <ciuki/sha256.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct fixture { unsigned polls, fail; int error; };
static int poll(void *v)
{ struct fixture *f=v; f->polls++; return f->polls==f->fail ? f->error : 0; }
static uint8_t *load(const char *path, long *length)
{
    FILE *file=fopen(path,"rb"); assert(file && !fseek(file,0,SEEK_END));
    *length=ftell(file); assert(*length>=0 && *length<=PP_FILE_BYTES+1);
    rewind(file); uint8_t *raw=malloc((size_t)*length+1); assert(raw);
    assert(fread(raw,1,(size_t)*length,file)==(size_t)*length && !fclose(file));
    return raw;
}
int main(int argc, char **argv)
{
    assert(argc>=7);
    long length; uint8_t *raw=load(argv[1],&length);
    if (!strcmp(argv[2],"link")) { /* header link fields of one cabinet, no decoding */
        struct pp_cab_link l; int e=pp_cab_link(raw,(uint32_t)length,&l);
        if (e!=atoi(argv[3])) fprintf(stderr,"link got %d expected %s\n",e,argv[3]);
        assert(e==atoi(argv[3]));
        if (!e) printf("LINK:%u,%u,%u,%s,%s,%s,%s\n",l.flags,l.set_id,l.index,l.prev,l.next,l.prev_disk,l.next_disk);
        free(raw); return 0;
    }
    unsigned parts=1+(unsigned)(argc-7); struct pp_cab_part part[PP_CAB_SET+1]; uint8_t *extra[PP_CAB_SET+1];
    assert(parts<=PP_CAB_SET+1);
    part[0].data=raw; part[0].bytes=(uint32_t)length;
    for (unsigned i=1;i<parts;i++) {
        long n; extra[i]=load(argv[6+i],&n); part[i].data=extra[i]; part[i].bytes=(uint32_t)n;
    }
    struct fixture f={0,(unsigned)atoi(argv[4]),atoi(argv[5])};
    uint32_t limit=(uint32_t)strtoul(argv[6],NULL,10);
    struct pp_cab *cab=(void *)(uintptr_t)1;
    if (!strcmp(argv[2],"fuzz")) {
        uint8_t *mutated=malloc((size_t)length); assert(mutated); uint32_t state=0x203604;
        for (unsigned i=0;i<4096;i++) {
            memcpy(mutated,raw,(size_t)length); unsigned bytes=(unsigned)length;
            if (i<(unsigned)length) bytes=i;
            else for (unsigned j=0;j<1+i%8;j++) {
                state=state*1664525u+1013904223u; unsigned at=state%(unsigned)length;
                state=state*1664525u+1013904223u; mutated[at]=(uint8_t)(state>>24);
            }
            cab=(void *)(uintptr_t)1;
            int e=pp_cab_open(mutated,bytes,&f,poll,&cab); assert(e<=0);
            if (e) assert(!cab); else pp_cab_close(cab);
        }
        free(mutated); free(raw); puts("PASS 4096 malformed cabinet cases"); return 0;
    }
    int e=pp_cab_open_set(part,parts,limit,&f,poll,&cab);
    if (e) assert(!cab);
    memset(raw,0xa5,(size_t)length); free(raw); /* Owned output survives source loss. */
    for (unsigned i=1;i<parts;i++) { memset(extra[i],0xa5,part[i].bytes); free(extra[i]); }
    uint32_t size=0;
    if (!e) e=pp_cab_size(cab,argv[2],&size);
    if (e!=atoi(argv[3])) fprintf(stderr,"cab got %d expected %s (polls %u)\n",e,argv[3],f.polls);
    assert(e==atoi(argv[3]));
    if (!e) {
        struct sha256_ctx hash; sha256_init(&hash); uint8_t data[1023], digest[32];
        for (uint32_t at=0;at<size;) {
            int n=pp_cab_read(cab,argv[2],at,data,sizeof(data)); assert(n>0 && n<=(int)sizeof(data));
            sha256_update(&hash,data,(unsigned)n); at+=(unsigned)n;
        }
        assert(!pp_cab_read(cab,argv[2],size,data,1));
        assert(pp_cab_read(cab,argv[2],size+1,data,1)==-EINVAL);
        assert(pp_cab_read(cab,argv[2],0,NULL,1)==-EINVAL);
        assert(pp_cab_size(cab,"missing",&size)==-ENOENT && !size);
        assert(pp_cab_read(cab,"missing",0,data,1)==-ENOENT);
        sha256_final(&hash,digest); printf("HASH:"); for (unsigned i=0;i<32;i++) printf("%02x",digest[i]);
        printf("\nWORK:%u\n",pp_cab_work(cab));
    }
    pp_cab_close(cab); printf("POLLS:%u\n",f.polls); return 0;
}
