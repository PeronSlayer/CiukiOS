/* Production Setup directory/source adapter on the native kernel harness.
 * Only the libc syscall boundary is replaced. SPDX-License-Identifier: MIT */
#include "../../../apps/setup/native.c"
#include "../../../apps/setup/l10n.h"
#include <assert.h>
#include <stdarg.h>

/* UI/log delivery is outside this filesystem/admission gate. */
void st_record(struct st_app *a,const char *format,...)
{
    (void)a;va_list args;va_start(args,format);vprintf(format,args);va_end(args);puts("");
}
/* Literal production compare_names/st_licences_load bodies, extracted by
 * cd_media_tests. No substitute inventory or error model. */
#include "setup_licences.inc"

int setup_namespace_licences(unsigned expected)
{
    struct st_app *a=calloc(1,sizeof(*a));assert(a);
    a->file=malloc(ST_FILE_BYTES);assert(a->file);
    a->h.list_dir=list_dir;a->h.read_file=read_file;
    int e=st_licences_load(a);
    if(!e) assert(a->licence_count>=expected+2);
    licences_clear(a);free(a->file);free(a);
    return e;
}
