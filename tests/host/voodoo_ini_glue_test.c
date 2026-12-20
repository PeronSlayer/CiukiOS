/* SPDX-License-Identifier: MIT. Run the actual client binding/getenv code
 * with file and registry inputs; no board/address-size-dependent path runs. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "sdk/voodoo/glide/glue.h"
static unsigned registry_level;
static unsigned registry(const char *path, const char *name, char *out, unsigned bytes)
{
    (void)name;
    unsigned level = strstr(path,"\\Glide") ? 1 : 2;
    if (level != registry_level || bytes < 4) return 0;
    memcpy(out,level==1 ? "2.1" : "2.2",4); return 3;
}
int main(void)
{
    char file[]="/tmp/ciuki-ini-glue-XXXXXX";
    int fd=mkstemp(file); assert(fd>=0);
    FILE *f=fdopen(fd,"w"); assert(f);
#ifdef CIUKI_GLIDE_SST1
    const char *key="SST_GAMMA", *file_key="VOODOO_FILE";
    assert(fputs("[CFG]\nSST_GAMMA=1.6\n",f)>=0);
#else
    const char *key="SSTV2_GAMMA", *file_key="VOODOO2_FILE";
    assert(fputs("[Voodoo2]\nSSTV2_GAMMA=1.6\n",f)>=0);
#endif
    assert(!fclose(f)); assert(!setenv(file_key,file,1)); assert(!unsetenv(key));
    struct cm_voodoo_glide_io io={.registry=registry};
    cm_voodoo_glide_bind(&io);
    assert(!strcmp(cm_voodoo_glide_getenv(key),"1.6"));
    for(registry_level=1;registry_level<=2;registry_level++) {
#ifdef CIUKI_GLIDE_SST1
        assert(!strcmp(cm_voodoo_glide_getenv(key),"1.6"));
#else
        assert(!strcmp(cm_voodoo_glide_getenv(key),registry_level==1 ? "2.1" : "2.2"));
#endif
    }
    assert(!setenv(key,"3.0",1)); assert(!strcmp(cm_voodoo_glide_getenv(key),"3.0"));
    assert(!setenv(key,"",1)); assert(!strcmp(cm_voodoo_glide_getenv(key),""));
    assert(!unsetenv(key)); registry_level=0;
    cm_voodoo_glide_bind(NULL); /* frees all file state */
    assert(!unlink(file)); assert(!unsetenv(file_key));
    puts("actual client bind/getenv: environment, CVG registry, original file fallback and unbind cleanup PASS");
    return 0;
}
