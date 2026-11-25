/* SPDX-License-Identifier: GPL-2.0-only */
#include "awe_namespace.h"
#include "am_linux.h"
#undef IS_ENABLED
#define AM_CFG_CONFIG_SND_SEQ_UMP 0
#define AM_CFG_CONFIG_SND_SEQUENCER 1
#define AM_CFG_CONFIG_SND_SEQUENCER_OSS 0
#define IS_ENABLED(x) AM_CFG_##x

#define kstrdup_const(s,f) audiomore_strdup(s)
#define kfree_const(p) audiomore_free((void *)(p))
#define timer_shutdown_sync(t) ((t)->pending=false)
#define try_module_get(m) 1
#define module_put(m) ((void)(m))
#define snd_card_ref(c) (c)
#define snd_card_unref(c) ((void)(c))

#define put_user(v,p) (!audiomore_access(p,sizeof(*(p))) ? -EFAULT : ((*(p))=(v),0))

#define swap(a,b) do {__typeof__(a) am_tmp_=(a);(a)=(b);(b)=am_tmp_;}while(0)

struct audiomore_guard {uint32_t flags;};
static inline struct audiomore_guard audiomore_guard_acquire(spinlock_t *lock){(void)lock;return (struct audiomore_guard){irq_save()};}
static inline void audiomore_guard_release(struct audiomore_guard *g){irq_restore(g->flags);}
#define AM_CONCAT0(a,b) a##b
#define AM_CONCAT(a,b) AM_CONCAT0(a,b)
#define guard(k) struct audiomore_guard AM_CONCAT(am_guard_,__COUNTER__) __attribute__((cleanup(audiomore_guard_release))) = audiomore_guard_acquire
