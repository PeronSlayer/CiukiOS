/* Open Watcom/CauseWay adapter, GPL-2.0-or-later. */
#ifndef CIUKI_DOSFSCK_VOLUME_H
#define CIUKI_DOSFSCK_VOLUME_H
int rescue_open(const char *, int);
int rescue_close(int);
long long rescue_seek(int,long long,int);
int rescue_read(int,void *,unsigned);
int rescue_write(int,const void *,unsigned);
#endif
