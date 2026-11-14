/* SPDX-License-Identifier: MIT
 * Real ciuki-logs output, with every possible system-log read size. */
#include "../../../apps/sshd/shell/shell.h"
#include <ciuki/recovery.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char *source;
static size_t chunk,used;
static char output[1024];
int ciuki_system_log_read(unsigned scope,const char *name,uint32_t offset,void *out,size_t cap,size_t *got,uint32_t *total)
{
    assert(scope==CIUKI_SYSTEM_LOG_MACHINE && !strcmp(name,"SSH.LOG"));
    *total=(uint32_t)strlen(source);assert(offset<=*total);
    *got=*total-offset;if(*got>cap)*got=cap;if(*got>chunk)*got=chunk;
    memcpy(out,source+offset,*got);return 0;
}
int ciuki_system_log_list(unsigned scope,unsigned index,char name[CIUKI_SYSTEM_LOG_NAME_MAX],uint32_t *total)
{ (void)scope;(void)index;(void)name;(void)total;errno=ENOENT;return -1; }
void shell_write(const struct shell *s,const char *text)
{
    (void)s;size_t n=strlen(text);assert(used+n<sizeof(output));memcpy(output+used,text,n+1);used+=n;
}
void shell_printf(const struct shell *s,const char *format,...)
{ (void)s;(void)format;abort(); }
static void check(const char *in,const char *expected)
{
    source=in;struct shell shell={0};
    for(chunk=1;chunk<=strlen(in)+1;chunk++) {
        used=0;output[0]=0;
        assert(!shell_logs(&shell,"ssh"));assert(!strcmp(output,expected));
    }
}
int main(void)
{
    check("à è é ì í ò ó ù ú À È É Ì Ò Ù ’ « »\n","à è é ì í ò ó ù ú À È É Ì Ò Ù ’ « »\n\n");
    check("a\r\n\t\x1b[2J\x9b\xc2\x9b\xff\xc3","a \n\t.[2J.....\n");
    puts("PASS SSH log UTF-8: accents, all read boundaries, controls and truncated scalars");
    fflush(stdout);return 0;
}
