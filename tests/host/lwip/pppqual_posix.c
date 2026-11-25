/* POSIX side of the fx-pppqual CiukiOS endpoint (pppqual_test.c): the
 * serial line (a pty master whose slave the independent pppd opens), the
 * TUN device that carries the lwIP LAN for the PPTP case, and the command
 * channel. Kept apart because the kernel ABI headers redefine POSIX names.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <net/if.h>
#include <linux/if_tun.h>
/* Nonblocking transfer: bytes moved, -1 for "try again", -2 for an error
 * (EIO: the slave side is closed, the modem's carrier is gone). */
int line_io(int fd,void *bytes,unsigned n,int write_)
{
    ssize_t r=write_ ? write(fd,bytes,n) : read(fd,bytes,n);
    if(r<0)return errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR ? -1 : -2;
    if(!r)return write_ ? -1 : -2;
    return (int)r;
}
void line_nonblock(int fd) {fcntl(fd,F_SETFL,fcntl(fd,F_GETFL)|O_NONBLOCK);}
int tun_open(const char *name)
{
    int fd=open("/dev/net/tun",O_RDWR|O_CLOEXEC);if(fd<0)return -1;
    struct ifreq r;memset(&r,0,sizeof(r));r.ifr_flags=IFF_TUN|IFF_NO_PI;snprintf(r.ifr_name,sizeof(r.ifr_name),"%s",name);
    if(ioctl(fd,TUNSETIFF,&r)<0) {close(fd);return -1;}
    return fd;
}
int tun_read(int fd,void *b,unsigned n,int ms)
{
    struct pollfd q={.fd=fd,.events=POLLIN};
    if(poll(&q,1,ms)<=0)return 0;
    ssize_t r=read(fd,b,n);return r<0 ? 0 : (int)r;
}
int tun_write(int fd,const void *b,unsigned n) {return write(fd,b,n)==(ssize_t)n ? 0 : -1;}
/* One command line from stdin, without the newline; 0 at end of input. */
int command_line(char *out,unsigned size)
{
    if(!fgets(out,(int)size,stdin))return 0;
    out[strcspn(out,"\r\n")]=0;return 1;
}
void say(const char *text) {fputs(text,stdout);fputc('\n',stdout);fflush(stdout);}
void quit_now(int code) {fflush(stdout);_exit(code);}
