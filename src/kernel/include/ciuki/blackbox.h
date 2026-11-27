/* Raw reserved-sector recorder. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_BLACKBOX_H
#define CIUKI_BLACKBOX_H
#include <stddef.h>
#include "ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include <stdint.h>
#include <stdbool.h>
#define BLACKBOX_DESCRIPTOR 8u
#define BLACKBOX_FIRST 32u
#define BLACKBOX_SECTORS 128u
#define BLACKBOX_RESERVED (BLACKBOX_FIRST + BLACKBOX_SECTORS)
#define BLACKBOX_REPLAY_BYTES (BLACKBOX_SECTORS * 512u)
struct blkdev;
void blackbox_serial_replay(const char *, size_t); /* output sink, no recapture */
/* Bind only a verified system partition before FAT mount. Replay callback
 * receives bounded [blackbox] lines; no logging is done by this module. */
int blackbox_bind(struct blkdev *, uint64_t start, uint64_t count,
                  void (*serial)(const char *, size_t));
void blackbox_capture(const char *, size_t); /* RAM only, any producer */
CKM_EXPORT bool blackbox_available(void); /* validated descriptor and durable device */
CKM_EXPORT int blackbox_checkpoint(void); /* rare checkpoint/shutdown: drain full bounded RAM */
int blackbox_flush(void); /* direct writes + device flush, task context */
void blackbox_panic(const char *, size_t); /* bounded emergency callback */
/* Asynchronous checkpoint: a dedicated flusher (kernel task; host thread)
 * started once with the storage writer. A request never waits for storage;
 * served counts the requests whose checkpoint has finished. */
int blackbox_flusher_start(void);
void blackbox_flush_request(void);
uint32_t blackbox_flush_served(void);
#ifdef FS_HOST
void blackbox_flusher_stop(void); /* host tests: join the flusher thread */
#endif
const char *blackbox_replay(size_t *);
void blackbox_reset(void); /* quiescent detach */
#endif
