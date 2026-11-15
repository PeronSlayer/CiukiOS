/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Host I/O seam for authored CHM fixtures: the repository's complete
 * libmspack reader extracts a requested stream. No CHM parser in the test. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include "mspack.h"
struct io { FILE *stream; int owned; };
static struct mspack_file *open_file(struct mspack_system *system,const char *path,int mode)
{
    struct io *file=malloc(sizeof(*file));(void)system;
    if(!file)return NULL;
    file->owned=mode!=MSPACK_SYS_OPEN_WRITE;
    file->stream=file->owned?fopen(path,"rb"):stdout;
    if(!file->stream){free(file);return NULL;}
    return (struct mspack_file *)file;
}
static void close_file(struct mspack_file *handle)
{ struct io *file=(void *)handle;if(file->owned)fclose(file->stream);else fflush(file->stream);free(file); }
static int read_file(struct mspack_file *handle,void *out,int bytes)
{ struct io *file=(void *)handle;size_t n=fread(out,1,bytes,file->stream);return ferror(file->stream)?-1:(int)n; }
static int write_file(struct mspack_file *handle,void *in,int bytes)
{ struct io *file=(void *)handle;return fwrite(in,1,bytes,file->stream)==(size_t)bytes?bytes:-1; }
static int seek_file(struct mspack_file *handle,off_t offset,int mode)
{ return fseeko(((struct io *)handle)->stream,offset,mode==MSPACK_SYS_SEEK_START?SEEK_SET:mode==MSPACK_SYS_SEEK_CUR?SEEK_CUR:SEEK_END); }
static off_t tell_file(struct mspack_file *handle) { return ftello(((struct io *)handle)->stream); }
static void message(struct mspack_file *file,const char *format,...) { (void)file;(void)format; }
static void *allocate(struct mspack_system *system,size_t bytes) { (void)system;return malloc(bytes); }
static void copy(void *from,void *to,size_t bytes) { memcpy(to,from,bytes); }
static struct mspack_system system_io={open_file,close_file,read_file,write_file,seek_file,tell_file,message,allocate,free,copy,NULL};
struct mspack_system *mspack_default_system=&system_io;
int mspack_valid_system(struct mspack_system *system) { return system && system->open && system->alloc && system->copy; }
int mspack_sys_filelen(struct mspack_system *system,struct mspack_file *file,off_t *length)
{
    off_t old=system->tell(file);
    if(old<0 || system->seek(file,0,MSPACK_SYS_SEEK_END))return MSPACK_ERR_SEEK;
    *length=system->tell(file);
    return *length<0 || system->seek(file,old,MSPACK_SYS_SEEK_START)?MSPACK_ERR_SEEK:MSPACK_ERR_OK;
}
int main(int argc,char **argv)
{
    struct mschm_decompressor *decoder;
    struct mschmd_header *header;
    struct mschmd_file *file;
    int result=1;
    if(argc!=3)return 2;
    decoder=mspack_create_chm_decompressor(&system_io);if(!decoder)return 3;
    header=decoder->open(decoder,argv[1]);if(!header){mspack_destroy_chm_decompressor(decoder);return 4;}
    for(file=header->files;file;file=file->next)if(!strcasecmp(file->filename,argv[2])) {
        result=decoder->extract(decoder,file,"stdout");break;
    }
    decoder->close(decoder,header);mspack_destroy_chm_decompressor(decoder);return result;
}
