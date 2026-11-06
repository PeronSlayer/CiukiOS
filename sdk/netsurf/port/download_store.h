/* Streamed download storage; no network/toolkit dependency. SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOWNLOAD_STORE_H
#define CIUKI_DOWNLOAD_STORE_H
#include <stddef.h>
/* Private frontend state, never part of the public SDK/ABI. */
#define CIUKI_DOWNLOAD_BUFFER (64u * 1024u)
struct ciuki_download_store {
    int fd, complete;
    size_t bytes, quota, buffered;
    unsigned char *buffer;
    char temporary[560], name[128];
    int confirm_open;
};
int ciuki_download_begin(struct ciuki_download_store *,const char *directory,const char *suggested);
int ciuki_download_write(struct ciuki_download_store *,const void *,size_t);
int ciuki_download_complete(struct ciuki_download_store *);
int ciuki_download_save(struct ciuki_download_store *,const char *destination);
void ciuki_download_discard(struct ciuki_download_store *);
/* Private frontend worker API. start moves storage ownership on success;
 * a NULL destination flushes staging, otherwise it saves a complete file.
 * take returns 0 while busy, 1 with ownership/result; error is an errno value.
 * abandon cancels and transfers cleanup to the worker, without waiting. */
struct ciuki_download_task;
struct ciuki_download_task *ciuki_download_task_start(struct ciuki_download_store *,const char *destination);
/* Optional save-completion policy runs on the existing disk worker. Its
 * result is copied to store.confirm_open; NULL retains confirmation. */
struct ciuki_download_task *ciuki_download_task_start_checked(struct ciuki_download_store *,const char *destination,int (*confirm)(const char *));
int ciuki_download_task_take(struct ciuki_download_task *,struct ciuki_download_store *,size_t *progress,int *error);
void ciuki_download_task_cancel(struct ciuki_download_task *);
void ciuki_download_task_abandon(struct ciuki_download_task *);
#endif
