/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LWIP_SYS_ARCH_H
#define CIUKI_LWIP_SYS_ARCH_H
struct cu_sem;
struct cu_mutex;
struct cu_mbox;
typedef struct cu_sem *sys_sem_t;
typedef struct cu_mutex *sys_mutex_t;
typedef struct cu_mbox *sys_mbox_t;
typedef uintptr_t sys_thread_t;
#define SYS_SEM_NULL NULL
#define SYS_MBOX_NULL NULL
#define sys_sem_valid(s) (*(s) != NULL)
#define sys_sem_set_invalid(s) (*(s) = NULL)
#define sys_mutex_valid(s) (*(s) != NULL)
#define sys_mutex_set_invalid(s) (*(s) = NULL)
#define sys_mbox_valid(s) (*(s) != NULL)
#define sys_mbox_set_invalid(s) (*(s) = NULL)
/* Cancellation is deliberately excluded from internal lwIP completions. */
uint64_t cu_now(void);
void cu_sleep(unsigned);
void cu_yield(void);
uintptr_t cu_identity(void);
unsigned cu_arch_bytes(void);
/* fx-bootmap: the mailbox pool, before any lwIP initialization (0, or -1). */
int cu_arch_init(void);
unsigned cu_mbox_bytes(void);
unsigned cu_mbox_count(sys_mbox_t);
unsigned cu_change_snapshot(void);
void cu_changed(void);
void cu_changed_irq(void);
void cu_wait_change(unsigned, uint64_t);
/* fx-5 follow-up: a stack mutex that nests kernel mutexes names its lock
 * class and level (ciuki/sync.h). No effect in the pthread host build. */
void ciuki_lwip_mutex_class(sys_mutex_t *, const char *name, signed char level);
#ifdef LWIP_HOST
void cu_host_join(sys_thread_t);
void cu_host_shutdown(void);
void cu_host_clock_offset(uint64_t);
#endif
#endif
