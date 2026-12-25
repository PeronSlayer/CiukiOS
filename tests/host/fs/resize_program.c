/* Host adapter for the same independent executable and block-job protocol.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include <sys/socket.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#pragma clang diagnostic ignored "-Wmacro-redefined"
#include "../../../src/kernel/fs/resize_program.h"
#ifndef CIUKI_FATRESZ_HOST_PATH
#define CIUKI_FATRESZ_HOST_PATH "build/host/fatresize/fatresz"
#endif

static int transfer(int fd, void *p, size_t n, int writing)
{
    uint8_t *b = p;
    while (n) {
        ssize_t r = writing ? write(fd, b, n) : read(fd, b, n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { fprintf(stderr, "parent transfer fd=%d n=%zu writing=%d r=%ld errno=%d\n", fd, n, writing, (long)r, errno); return -FS_EIO; }
        b += r; n -= (size_t)r;
    }
    return 0;
}
int resize_program_run(struct blkdev *disk, struct ciuki_block_job *job, resize_program_io io, void *ctx)
{
    (void)disk;
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair)) return -FS_EIO;
    pid_t pid = fork();
    if (!pid) {
        if (dup2(pair[1], 0) < 0 || dup2(pair[1], 1) < 0) _exit(126);
        if (syscall(SYS_close_range, 3u, ~0u, 0)) { perror("fatresz close_range"); _exit(126); }
        const char *path = getenv("CIUKI_FATRESZ_HOST");
        if (!path) path = CIUKI_FATRESZ_HOST_PATH;
        execl(path, "fatresz", (char *)0);
        perror("fatresz exec"); _exit(127);
    }
    close(pair[1]);
    if (pid < 0) { close(pair[0]); return -FS_EIO; }
    struct sigaction ignored = {0}, previous;
    ignored.sa_handler = (void (*)(int))1;
    sigemptyset(&ignored.sa_mask);
    sigaction(SIGPIPE, &ignored, &previous);
    uint8_t *buffer = malloc(CIUKI_BLOCK_JOB_SECTORS * 512u);
    bool done = false;
    unsigned writes = 0;
    const char *fault = getenv("CIUKI_FATRESZ_KILL_AFTER_WRITES");
    unsigned kill_after = fault ? (unsigned)strtoul(fault, 0, 10) : 0;
    int e = buffer ? 0 : -FS_ENOMEM;
    while (!e && !done) {
        struct ciuki_block_job j;
        e = transfer(pair[0], &j, sizeof(j), 0);
        if (e) break;
        int32_t result = 0;
        if (j.version != CIUKI_BLOCK_JOB_VERSION || j.size != sizeof(j) || j.reserved) { e = -FS_EINVAL; break; }
        if (j.operation == CIUKI_BLOCK_JOB_START) j = *job;
        else if (j.operation == CIUKI_BLOCK_JOB_DONE) { *job = j; done = true; }
        else {
            j.mode = job->mode;
            bool data = j.operation == CIUKI_BLOCK_JOB_READ || j.operation == CIUKI_BLOCK_JOB_WRITE;
            if (data && (!j.count || j.count > CIUKI_BLOCK_JOB_SECTORS || j.sector >= job->disk_sectors ||
                         j.count > job->disk_sectors - j.sector)) { e = -FS_EINVAL; break; }
            if (j.operation == CIUKI_BLOCK_JOB_WRITE && transfer(pair[0], buffer, j.count * 512u, 0)) { e = -FS_EIO; break; }
            result = io(ctx, &j, buffer);
            if (j.operation == CIUKI_BLOCK_JOB_WRITE && kill_after && ++writes == kill_after) {
                kill(pid, SIGKILL);
                e = -FS_EIO;
                break;
            }
        }
        e = transfer(pair[0], &result, sizeof(result), 1);
        if (!e) e = transfer(pair[0], &j, sizeof(j), 1);
        if (!e && !result && j.operation == CIUKI_BLOCK_JOB_READ) e = transfer(pair[0], buffer, j.count * 512u, 1);
    }
    close(pair[0]); free(buffer);
    sigaction(SIGPIPE, &previous, 0);
    int status;
    while (waitpid(pid, &status, 0) < 0) if (errno != EINTR) return -FS_EIO;
    if (!e && (!done || !WIFEXITED(status) || WEXITSTATUS(status))) e = -FS_EIO;
    if (e) fprintf(stderr, "fatresz host transport error=%d done=%d status=%d\n", e, done, status);
    return e ? e : job->result;
}
