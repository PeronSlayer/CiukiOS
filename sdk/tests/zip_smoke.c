/* SPDX-License-Identifier: MIT. Installed SDK ZIP family link/inspect fixture. */
#include <ciukizip.h>
static int discard(void *ctx,const void *data,size_t size)
{ (void)ctx; (void)data; (void)size; return 0; }
int main(void)
{
    static const unsigned char empty[]={0x50,0x4b,5,6,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
    ciukizip *z=NULL; uint64_t count=1;
    int error=ciukizip_open_mem(&z,empty,sizeof(empty),NULL);
    if (!error) error=ciukizip_entry_count(z,&count);
    /* Retain a link-time reference to the public streaming entry point too. */
    if (!error && count) error=ciukizip_extract_stream(z,NULL,discard,NULL,NULL);
    ciukizip_close(z);
    return error || count;
}
