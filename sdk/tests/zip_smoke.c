/* SPDX-License-Identifier: MIT. Installed SDK ZIP family link/inspect fixture. */
#include <ciukizip.h>
int main(void)
{
    static const unsigned char empty[]={0x50,0x4b,5,6,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
    ciukizip *z=NULL; uint64_t count=1;
    int error=ciukizip_open_mem(&z,empty,sizeof(empty),NULL);
    if (!error) error=ciukizip_entry_count(z,&count);
    ciukizip_close(z);
    return error || count;
}
