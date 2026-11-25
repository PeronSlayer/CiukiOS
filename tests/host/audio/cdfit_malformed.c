#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "../../../apps/desktop/midi_synth.c"
int main(int argc,char **argv)
{
    assert(argc==3);FILE *f=fopen(argv[1],"rb");assert(f && !fseek(f,0,SEEK_END));
    long n=ftell(f);assert(n>0 && !fseek(f,0,SEEK_SET));
    void *p=malloc((size_t)n);assert(p && fread(p,1,(size_t)n,f)==(size_t)n && !fclose(f));
    struct ms_engine *engine=ms_create();assert(engine);
    int e=ms_load(engine,p,(unsigned)n,UINT64_MAX);
    if(!!e!=atoi(argv[2])){fprintf(stderr,"%s: got %d\n",argv[1],e);abort();}
    ms_destroy(engine);free(p);return 0;
}
