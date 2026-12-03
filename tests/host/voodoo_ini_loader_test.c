/* SPDX-License-Identifier: MIT. Actual client INI file discovery/cache. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
const char *cm_voodoo_ini_get(const char *);
void cm_voodoo_ini_reset(void);
static pthread_barrier_t start;
static void *lookup(void *name)
{
    int status=pthread_barrier_wait(&start);
    assert(!status || status==PTHREAD_BARRIER_SERIAL_THREAD);
    for (unsigned i=0;i<20;i++) assert(!strcmp(cm_voodoo_ini_get(name),"1.6"));
    return NULL;
}

static void write_file(const char *name, const char *text)
{
    FILE *f=fopen(name,"w"); assert(f); assert(fputs(text,f)>=0); assert(!fclose(f));
}
int main(void)
{
    char directory[]="/tmp/ciuki-ini-XXXXXX";
    assert(mkdtemp(directory));
    char file[512], paths[1024];
#ifdef CIUKI_GLIDE_SST1
    const char *file_env="VOODOO_FILE", *path_env="VOODOO_PATH", *leaf="voodoo.ini";
    const char *text="[CFG]\nSST_GAMMA=1.6\n";
    const char *key="SST_GAMMA";
#else
    const char *file_env="VOODOO2_FILE", *path_env="VOODOO2_PATH", *leaf="voodoo2.ini";
    const char *text="[Voodoo2]\nSSTV2_GAMMA=1.6\n";
    const char *key="SSTV2_GAMMA";
#endif
    snprintf(file,sizeof file,"%s/%s",directory,leaf);
    write_file(file,text);
    assert(!setenv(file_env,file,1));
    pthread_t workers[4];
    assert(!pthread_barrier_init(&start,NULL,4));
    for (unsigned i=0;i<4;i++) assert(!pthread_create(&workers[i],NULL,lookup,(void *)key));
    for (unsigned i=0;i<4;i++) assert(!pthread_join(workers[i],NULL));
    assert(!pthread_barrier_destroy(&start));
    assert(!strcmp(cm_voodoo_ini_get(key),"1.6"));
    write_file(file,"[DAC]\nDEVICE=missing manufacturer\n");
    assert(!strcmp(cm_voodoo_ini_get(key),"1.6")); /* cached owned text */
    cm_voodoo_ini_reset(); assert(!cm_voodoo_ini_get(key));
    write_file(file,text); cm_voodoo_ini_reset();
    assert(!unsetenv(file_env));
    snprintf(paths,sizeof paths,"/ciuki-does-not-exist;%s",directory);
    assert(!setenv(path_env,paths,1));
    assert(!strcmp(cm_voodoo_ini_get(key),"1.6"));
#ifndef CIUKI_GLIDE_SST1
    char legacy[512]; snprintf(legacy,sizeof legacy,"%s/voodoo2.var",directory);
    write_file(legacy,"[Voodoo2]\nSSTV2_GAMMA=1.8\n");
    cm_voodoo_ini_reset(); assert(!strcmp(cm_voodoo_ini_get(key),"1.8"));
    assert(!unlink(legacy));
#endif
    cm_voodoo_ini_reset(); assert(!unsetenv(path_env));
    assert(!setenv("PATH",paths,1));
    assert(!strcmp(cm_voodoo_ini_get(key),"1.6"));
    cm_voodoo_ini_reset();
    /* Explicit missing override must not fall through to a different INI. */
    assert(!setenv(file_env,"/ciuki-does-not-exist.ini",1));
    assert(!cm_voodoo_ini_get(key)); cm_voodoo_ini_reset();
    assert(!unlink(file)); assert(!rmdir(directory));
    puts("actual client INI: override, malformed-file cleanup, immutable cache, explicit path, PATH fallback, missing override PASS");
    return 0;
}
