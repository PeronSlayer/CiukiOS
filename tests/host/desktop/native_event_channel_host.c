/* SPDX-License-Identifier: MIT
 * Host packet-channel boundary, isolated from guest ABI POSIX constants. */
#include <sys/socket.h>
#include <unistd.h>
#include <stdint.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
struct ciuki_message;
static int send_error;
static pthread_mutex_t send_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t send_changed=PTHREAD_COND_INITIALIZER;
static int send_hold,send_entered,send_release;
void event_channel_hold(void) { send_hold=1; send_entered=send_release=0; }
void event_channel_wait_sender(void)
{
    pthread_mutex_lock(&send_lock);
    while (!send_entered) pthread_cond_wait(&send_changed,&send_lock);
    pthread_mutex_unlock(&send_lock);
}
void event_channel_release_sender(void)
{
    pthread_mutex_lock(&send_lock);send_release=1;pthread_cond_signal(&send_changed);pthread_mutex_unlock(&send_lock);
}
void event_channel_fail(int error) { send_error=error; }
int ciuki_channel_pair(int fds[2])
{
    if(socketpair(AF_UNIX,SOCK_SEQPACKET,0,fds))return -1;
    for(unsigned i=0;i<2;i++)if(fcntl(fds[i],F_SETFL,O_NONBLOCK)){close(fds[0]);close(fds[1]);return -1;}
    return 0;
}
int ciuki_channel_send(int fd,const struct ciuki_message *m,uint32_t flags)
{
    (void)flags;
    if (send_error) { errno=send_error;send_error=0;return -1; }
    int result=write(fd,m,288)==288 ? 0 : -1;
    pthread_mutex_lock(&send_lock);
    if (send_hold) {
        send_hold=0;send_entered=1;pthread_cond_signal(&send_changed);
        while (!send_release) pthread_cond_wait(&send_changed,&send_lock);
    }
    pthread_mutex_unlock(&send_lock);return result;
}
int ciuki_channel_recv(int fd,struct ciuki_message *m,uint32_t flags)
{
    (void)flags;ssize_t n=read(fd,m,288);
    return n==288 ? 1 : n==0 ? 0 : -1;
}
