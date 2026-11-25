/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915: linux/list.h, llist.h, rbtree.h, hashtable.h, xarray.h, idr.h,
 * radix-tree.h for the i915 port (ciuki_i915_linux.h). Semantics follow
 * Linux v6.1.100 for the operations the ported units use; the xarray, idr
 * and radix tree are small linear tables (bounded per object owner), which
 * the port documents as a capacity limit, never as a different result. */
#ifndef CIUKI_I915_STRUCT_H
#define CIUKI_I915_STRUCT_H

/* ---- linux/list.h ------------------------------------------------------- */
struct list_head { struct list_head *next, *prev; };
struct hlist_head { struct hlist_node *first; };
struct hlist_node { struct hlist_node *next, **pprev; };
#define LIST_HEAD_INIT(name) { &(name), &(name) }
#define LIST_HEAD(name) struct list_head name = LIST_HEAD_INIT(name)
#define LIST_POISON1 ((void *)0x100)
#define LIST_POISON2 ((void *)0x122)
static inline void INIT_LIST_HEAD(struct list_head *l) { WRITE_ONCE(l->next, l); l->prev = l; }
static inline void __list_add(struct list_head *n, struct list_head *prev, struct list_head *next)
{ next->prev = n; n->next = next; n->prev = prev; WRITE_ONCE(prev->next, n); }
static inline void list_add(struct list_head *n, struct list_head *head) { __list_add(n, head, head->next); }
static inline void list_add_tail(struct list_head *n, struct list_head *head) { __list_add(n, head->prev, head); }
#define list_add_rcu list_add
#define list_add_tail_rcu list_add_tail
static inline void __list_del(struct list_head *prev, struct list_head *next) { next->prev = prev; WRITE_ONCE(prev->next, next); }
static inline void __list_del_entry(struct list_head *e) { __list_del(e->prev, e->next); }
static inline void list_del(struct list_head *e) { __list_del_entry(e); e->next = LIST_POISON1; e->prev = LIST_POISON2; }
/* include/linux/rculist.h: an RCU reader iterating the entry may still
 * follow its next pointer, so only prev is poisoned. */
static inline void list_del_rcu(struct list_head *e) { __list_del_entry(e); e->prev = LIST_POISON2; }
static inline void list_del_init(struct list_head *e) { __list_del_entry(e); INIT_LIST_HEAD(e); }
#define list_del_init_careful list_del_init
static inline void list_move(struct list_head *e, struct list_head *head) { __list_del_entry(e); list_add(e, head); }
static inline void list_move_tail(struct list_head *e, struct list_head *head) { __list_del_entry(e); list_add_tail(e, head); }
static inline void list_replace(struct list_head *old, struct list_head *n) { n->next = old->next; n->next->prev = n; n->prev = old->prev; n->prev->next = n; }
static inline int list_empty(const struct list_head *head) { return READ_ONCE(head->next) == head; }
#define list_empty_careful list_empty
static inline int list_is_last(const struct list_head *l, const struct list_head *head) { return l->next == head; }
static inline int list_is_first(const struct list_head *l, const struct list_head *head) { return l->prev == head; }
static inline int list_is_head(const struct list_head *l, const struct list_head *head) { return l == head; }
static inline int list_is_singular(const struct list_head *head) { return !list_empty(head) && (head->next == head->prev); }
static inline void __list_splice(const struct list_head *list, struct list_head *prev, struct list_head *next)
{ struct list_head *first = list->next, *last = list->prev; first->prev = prev; prev->next = first; last->next = next; next->prev = last; }
static inline void list_splice(const struct list_head *list, struct list_head *head) { if (!list_empty(list)) __list_splice(list, head, head->next); }
static inline void list_splice_tail(struct list_head *list, struct list_head *head) { if (!list_empty(list)) __list_splice(list, head->prev, head); }
static inline void list_splice_init(struct list_head *list, struct list_head *head) { if (!list_empty(list)) { __list_splice(list, head, head->next); INIT_LIST_HEAD(list); } }
static inline void list_splice_tail_init(struct list_head *list, struct list_head *head) { if (!list_empty(list)) { __list_splice(list, head->prev, head); INIT_LIST_HEAD(list); } }
#define list_entry(ptr, type, member) container_of(ptr, type, member)
#define list_first_entry(ptr, type, member) list_entry((ptr)->next, type, member)
#define list_last_entry(ptr, type, member) list_entry((ptr)->prev, type, member)
#define list_first_entry_or_null(ptr, type, member) ({ struct list_head *head__ = (ptr); struct list_head *pos__ = READ_ONCE(head__->next); pos__ != head__ ? list_entry(pos__, type, member) : NULL; })
#define list_next_entry(pos, member) list_entry((pos)->member.next, typeof(*(pos)), member)
#define list_prev_entry(pos, member) list_entry((pos)->member.prev, typeof(*(pos)), member)
#define list_entry_is_head(pos, head, member) (&pos->member == (head))
#define list_for_each(pos, head) for (pos = (head)->next; pos != (head); pos = pos->next)
#define list_for_each_safe(pos, n, head) for (pos = (head)->next, n = pos->next; pos != (head); pos = n, n = pos->next)
#define list_for_each_entry(pos, head, member) \
    for (pos = list_first_entry(head, typeof(*pos), member); !list_entry_is_head(pos, head, member); pos = list_next_entry(pos, member))
#define list_for_each_entry_rcu(pos, head, member, ...) list_for_each_entry(pos, head, member)
#define list_for_each_entry_reverse(pos, head, member) \
    for (pos = list_last_entry(head, typeof(*pos), member); !list_entry_is_head(pos, head, member); pos = list_prev_entry(pos, member))
#define list_for_each_entry_safe(pos, n, head, member) \
    for (pos = list_first_entry(head, typeof(*pos), member), n = list_next_entry(pos, member); \
         !list_entry_is_head(pos, head, member); pos = n, n = list_next_entry(n, member))
#define list_for_each_entry_safe_reverse(pos, n, head, member) \
    for (pos = list_last_entry(head, typeof(*pos), member), n = list_prev_entry(pos, member); \
         !list_entry_is_head(pos, head, member); pos = n, n = list_prev_entry(n, member))
#define list_for_each_entry_continue(pos, head, member) \
    for (pos = list_next_entry(pos, member); !list_entry_is_head(pos, head, member); pos = list_next_entry(pos, member))
#define list_for_each_entry_continue_reverse(pos, head, member) \
    for (pos = list_prev_entry(pos, member); !list_entry_is_head(pos, head, member); pos = list_prev_entry(pos, member))
#define list_for_each_entry_from(pos, head, member) \
    for (; !list_entry_is_head(pos, head, member); pos = list_next_entry(pos, member))
#define list_for_each_entry_from_reverse(pos, head, member) \
    for (; !list_entry_is_head(pos, head, member); pos = list_prev_entry(pos, member))
#define list_for_each_entry_safe_from(pos, n, head, member) \
    for (n = list_next_entry(pos, member); !list_entry_is_head(pos, head, member); pos = n, n = list_next_entry(n, member))
#define list_safe_reset_next(pos, n, member) n = list_next_entry(pos, member)
#define HLIST_HEAD_INIT { .first = NULL }
#define INIT_HLIST_HEAD(ptr) ((ptr)->first = NULL)
static inline void INIT_HLIST_NODE(struct hlist_node *h) { h->next = NULL; h->pprev = NULL; }
static inline int hlist_unhashed(const struct hlist_node *h) { return !h->pprev; }
static inline int hlist_empty(const struct hlist_head *h) { return !READ_ONCE(h->first); }
static inline void hlist_del(struct hlist_node *n)
{ struct hlist_node *next = n->next, **pprev = n->pprev; *pprev = next; if (next) next->pprev = pprev; n->next = LIST_POISON1; n->pprev = LIST_POISON2; }
static inline void hlist_del_init(struct hlist_node *n) { if (!hlist_unhashed(n)) { struct hlist_node *next = n->next, **pprev = n->pprev; *pprev = next; if (next) next->pprev = pprev; INIT_HLIST_NODE(n); } }
static inline void hlist_del_rcu(struct hlist_node *n)
{ struct hlist_node *next = n->next, **pprev = n->pprev; *pprev = next; if (next) next->pprev = pprev; n->pprev = LIST_POISON2; }
static inline void hlist_add_head(struct hlist_node *n, struct hlist_head *h)
{ struct hlist_node *first = h->first; n->next = first; if (first) first->pprev = &n->next; h->first = n; n->pprev = &h->first; }
#define hlist_add_head_rcu hlist_add_head
#define hlist_entry(ptr, type, member) container_of(ptr, type, member)
#define hlist_entry_safe(ptr, type, member) ({ typeof(ptr) ____ptr = (ptr); ____ptr ? hlist_entry(____ptr, type, member) : NULL; })
#define hlist_for_each_entry(pos, head, member) \
    for (pos = hlist_entry_safe((head)->first, typeof(*(pos)), member); pos; pos = hlist_entry_safe((pos)->member.next, typeof(*(pos)), member))
#define hlist_for_each_entry_rcu(pos, head, member, ...) hlist_for_each_entry(pos, head, member)
#define hlist_for_each_entry_safe(pos, n, head, member) \
    for (pos = hlist_entry_safe((head)->first, typeof(*pos), member); pos && ({ n = pos->member.next; 1; }); pos = hlist_entry_safe(n, typeof(*pos), member))

/* ---- linux/hashtable.h --------------------------------------------------- */
#define DECLARE_HASHTABLE(name, bits) struct hlist_head name[1 << (bits)]
#define DEFINE_HASHTABLE(name, bits) struct hlist_head name[1 << (bits)] = { [0 ... ((1 << (bits)) - 1)] = HLIST_HEAD_INIT }
#define HASH_SIZE(name) (ARRAY_SIZE(name))
#define HASH_BITS(name) ilog2(HASH_SIZE(name))
#define hash_min(val, bits) (sizeof(val) <= 4 ? hash_32(val, bits) : hash_long(val, bits))
static inline void __hash_init(struct hlist_head *ht, unsigned int sz) { for (unsigned int i = 0; i < sz; i++) INIT_HLIST_HEAD(&ht[i]); }
#define hash_init(hashtable) __hash_init(hashtable, HASH_SIZE(hashtable))
#define hash_add(hashtable, node, key) hlist_add_head(node, &hashtable[hash_min(key, HASH_BITS(hashtable))])
#define hash_add_rcu hash_add
#define hash_del(node) hlist_del_init(node)
#define hash_del_rcu hash_del
#define hash_hashed(node) (!hlist_unhashed(node))
#define hash_for_each_possible(name, obj, member, key) hlist_for_each_entry(obj, &name[hash_min(key, HASH_BITS(name))], member)
#define hash_for_each_possible_rcu(name, obj, member, key, ...) hash_for_each_possible(name, obj, member, key)
#define hash_for_each(name, bkt, obj, member) \
    for ((bkt) = 0, obj = NULL; obj == NULL && (bkt) < HASH_SIZE(name); (bkt)++) hlist_for_each_entry(obj, &name[bkt], member)
#define hash_for_each_safe(name, bkt, tmp, obj, member) \
    for ((bkt) = 0, obj = NULL; obj == NULL && (bkt) < HASH_SIZE(name); (bkt)++) hlist_for_each_entry_safe(obj, tmp, &name[bkt], member)

/* ---- linux/llist.h -------------------------------------------------------- */
struct llist_head { struct llist_node *first; };
struct llist_node { struct llist_node *next; };
#define LLIST_HEAD_INIT(name) { NULL }
static inline void init_llist_head(struct llist_head *list) { list->first = NULL; }
static inline void init_llist_node(struct llist_node *node) { node->next = node; }
static inline bool llist_on_list(const struct llist_node *node) { return node->next != node; }
static inline bool llist_empty(const struct llist_head *head) { return READ_ONCE(head->first) == NULL; }
static inline bool llist_add(struct llist_node *n, struct llist_head *head) { n->next = head->first; head->first = n; return n->next == NULL; }
static inline bool llist_add_batch(struct llist_node *f, struct llist_node *l, struct llist_head *head) { l->next = head->first; head->first = f; return l->next == NULL; }
static inline struct llist_node *llist_del_all(struct llist_head *head) { struct llist_node *n = head->first; head->first = NULL; return n; }
static inline struct llist_node *llist_del_first(struct llist_head *head) { struct llist_node *n = head->first; if (n) head->first = n->next; return n; }
static inline struct llist_node *llist_reverse_order(struct llist_node *head)
{ struct llist_node *n = NULL; while (head) { struct llist_node *t = head; head = head->next; t->next = n; n = t; } return n; }
#define llist_entry(ptr, type, member) container_of(ptr, type, member)
#define member_address_is_nonnull(ptr, member) ((uintptr_t)(ptr) + offsetof(typeof(*(ptr)), member) != 0)
#define llist_for_each(pos, node) for ((pos) = (node); pos; (pos) = (pos)->next)
#define llist_for_each_safe(pos, n, node) for ((pos) = (node); (pos) && ((n) = (pos)->next, true); (pos) = (n))
#define llist_for_each_entry(pos, node, member) \
    for ((pos) = llist_entry((node), typeof(*(pos)), member); member_address_is_nonnull(pos, member); (pos) = llist_entry((pos)->member.next, typeof(*(pos)), member))
#define llist_for_each_entry_safe(pos, n, node, member) \
    for (pos = llist_entry((node), typeof(*pos), member); member_address_is_nonnull(pos, member) && \
         (n = llist_entry(pos->member.next, typeof(*n), member), true); pos = n)

/* ---- linux/rbtree.h, rbtree_augmented.h: the upstream headers with the
 * upstream lib/rbtree.c (fx-i915 round 2; balanced, augmented callbacks as
 * drm_mm and interval trees need them). ------------------------------------- */
#include <linux/rbtree.h>
#include <linux/rbtree_augmented.h>

/* ---- linux/xarray.h, idr.h, radix-tree.h --------------------------------
 * fx-i915 round 2: one ordered map (index -> entry) in a sorted array that
 * grows from the owner's allocator (port.c), O(log n) lookups. Semantics of
 * the operations the ported units use follow Linux v6.1.100 lib/xarray.c,
 * lib/idr.c and lib/radix-tree.c (entries, allocation ranges, error
 * entries, iteration order). Replaced by the upstream units when the shared
 * linuxdrm layer (docs/design/gpu-platform-complete.md section 5) lands. */
struct xarray { unsigned int flags; unsigned int count, cap; unsigned long *index; void **slots; };
struct xa_limit { u32 max, min; };
#define XA_LIMIT(_min, _max) (struct xa_limit) { .min = _min, .max = _max }
#define xa_limit_32b XA_LIMIT(0, UINT_MAX)
#define xa_limit_31b XA_LIMIT(0, INT_MAX)
#define XA_FLAGS_LOCK_IRQ 1U
#define XA_FLAGS_LOCK_BH 2U
#define XA_FLAGS_TRACK_FREE 4U
#define XA_FLAGS_ZERO_BUSY 8U
#define XA_FLAGS_ALLOC (XA_FLAGS_TRACK_FREE)
#define XA_FLAGS_ALLOC1 (XA_FLAGS_TRACK_FREE | XA_FLAGS_ZERO_BUSY)
#define XA_PRESENT ((void *)8UL)
#define MAX_ERRNO 4095
static inline void *xa_mk_internal(unsigned long v) { return (void *)((v << 2) | 2); }
static inline unsigned long xa_to_internal(const void *entry) { return (unsigned long)entry >> 2; }
static inline bool xa_is_internal(const void *entry) { return ((unsigned long)entry & 3) == 2; }
static inline bool xa_is_err(const void *entry) { return xa_is_internal(entry) && entry >= xa_mk_internal(-MAX_ERRNO); }
static inline int xa_err(void *entry) { return xa_is_err(entry) ? (int)((long)entry >> 2) : 0; }
#define DEFINE_XARRAY(name) struct xarray name = { 0 }
#define DEFINE_XARRAY_FLAGS(name, f) struct xarray name = { .flags = (f) }
#define DEFINE_XARRAY_ALLOC(name) DEFINE_XARRAY_FLAGS(name, XA_FLAGS_ALLOC)
#define DEFINE_XARRAY_ALLOC1(name) DEFINE_XARRAY_FLAGS(name, XA_FLAGS_ALLOC1)
static inline void xa_init_flags(struct xarray *xa, unsigned int f) { memset(xa, 0, sizeof(*xa)); xa->flags = f; }
static inline void xa_init(struct xarray *xa) { xa_init_flags(xa, 0); }
void *xa_load(struct xarray *, unsigned long);
void *xa_store(struct xarray *, unsigned long, void *, gfp_t);
void *xa_erase(struct xarray *, unsigned long);
void *xa_cmpxchg(struct xarray *, unsigned long, void *, void *, gfp_t);
int xa_insert(struct xarray *, unsigned long, void *, gfp_t);
int xa_alloc(struct xarray *, u32 *, void *, struct xa_limit, gfp_t);
int xa_alloc_cyclic(struct xarray *, u32 *, void *, struct xa_limit, u32 *, gfp_t);
int xa_reserve(struct xarray *, unsigned long, gfp_t);
void xa_destroy(struct xarray *);
/* The first entry with index in [*index, max]; *index is set to it. */
void *xa_find(struct xarray *, unsigned long *, unsigned long, unsigned int);
void *xa_find_after(struct xarray *, unsigned long *, unsigned long, unsigned int);
#define xa_find_ciuki(xa, index, max) xa_find(xa, index, max, 0)
/* Address of the slot holding index (radix_tree_lookup_slot), or NULL. */
void **ciuki_xa_slot(struct xarray *, unsigned long);
static inline bool xa_empty(const struct xarray *xa) { return xa->count == 0; }
static inline bool xa_is_value(const void *e) { return (unsigned long)e & 1; }
static inline void *xa_mk_value(unsigned long v) { return (void *)((v << 1) | 1); }
static inline unsigned long xa_to_value(const void *e) { return (unsigned long)e >> 1; }
#define XA_MARK_0 0U
#define XA_MARK_1 1U
#define XA_FREE_MARK XA_MARK_0
#define xa_lock(xa) ((void)(xa))
#define xa_unlock(xa) ((void)(xa))
#define xa_lock_irq(xa) ((void)(xa))
#define xa_unlock_irq(xa) ((void)(xa))
#define xa_lock_irqsave(xa, f) ((void)((f) = 0))
#define xa_unlock_irqrestore(xa, f) ((void)(f))
#define __xa_store xa_store
#define __xa_erase xa_erase
#define __xa_cmpxchg xa_cmpxchg
#define __xa_insert xa_insert
#define __xa_alloc xa_alloc
#define __xa_alloc_cyclic xa_alloc_cyclic
#define xa_for_each_start(xa, index, entry, start) \
    for (index = (start), entry = xa_find(xa, &index, ULONG_MAX, 0); entry; entry = xa_find_after(xa, &index, ULONG_MAX, 0))
#define xa_for_each(xa, index, entry) xa_for_each_start(xa, index, entry, 0)
#define xa_for_each_range(xa, index, entry, start, last) \
    for (index = (start), entry = xa_find(xa, &index, last, 0); entry; entry = xa_find_after(xa, &index, last, 0))
struct idr { struct xarray idr_rt; unsigned int idr_base, idr_next; };
#define IDR_INIT(name) { .idr_rt = { .flags = XA_FLAGS_ALLOC } }
#define DEFINE_IDR(name) struct idr name = IDR_INIT(name)
static inline void idr_init(struct idr *idr) { memset(idr, 0, sizeof(*idr)); idr->idr_rt.flags = XA_FLAGS_ALLOC; }
static inline void idr_init_base(struct idr *idr, int base) { idr_init(idr); idr->idr_base = (unsigned int)base; }
int idr_alloc(struct idr *, void *, int, int, gfp_t);
int idr_alloc_cyclic(struct idr *, void *, int, int, gfp_t);
void *idr_find(const struct idr *, unsigned long);
void *idr_remove(struct idr *, unsigned long);
void *idr_replace(struct idr *, void *, unsigned long);
void idr_destroy(struct idr *);
int idr_for_each(const struct idr *, int (*)(int, void *, void *), void *);
void *idr_get_next(struct idr *, int *);
static inline bool idr_is_empty(const struct idr *idr) { return idr->idr_rt.count == 0; }
static inline void idr_preload(gfp_t g) { (void)g; }
static inline void idr_preload_end(void) { }
#define idr_for_each_entry(idr, entry, id) for (id = 0; ((entry) = idr_get_next(idr, &(id))) != NULL; id += 1U)
struct ida { struct xarray xa; };
#define IDA_INIT(name) { .xa = { .flags = XA_FLAGS_ALLOC } }
#define DEFINE_IDA(name) struct ida name = IDA_INIT(name)
static inline void ida_init(struct ida *ida) { memset(ida, 0, sizeof(*ida)); ida->xa.flags = XA_FLAGS_ALLOC; }
int ida_alloc_range(struct ida *, unsigned int, unsigned int, gfp_t);
void ida_free(struct ida *, unsigned int);
void ida_destroy(struct ida *);
static inline int ida_alloc(struct ida *ida, gfp_t gfp) { return ida_alloc_range(ida, 0, ~0U, gfp); }
static inline int ida_alloc_min(struct ida *ida, unsigned int min, gfp_t gfp) { return ida_alloc_range(ida, min, ~0U, gfp); }
static inline int ida_alloc_max(struct ida *ida, unsigned int max, gfp_t gfp) { return ida_alloc_range(ida, 0, max, gfp); }
#define ida_simple_get(ida, start, end, gfp) ida_alloc_range(ida, start, (end) - 1, gfp)
#define ida_simple_remove(ida, id) ida_free(ida, id)
/* radix-tree.h (lib/radix-tree.c over the same map). */
struct radix_tree_root { struct xarray xa; };
#define radix_tree_root radix_tree_root
#define RADIX_TREE_INIT(name, mask) { .xa = { 0 } }
#define RADIX_TREE(name, mask) struct radix_tree_root name = RADIX_TREE_INIT(name, mask)
#define INIT_RADIX_TREE(root, mask) memset((root), 0, sizeof(*(root)))
struct radix_tree_iter { unsigned long index, next_index, tags; void *node; };
/* -EEXIST when the index is taken, -ENOMEM (lib/radix-tree.c). */
int radix_tree_insert(struct radix_tree_root *, unsigned long, void *);
static inline void *radix_tree_lookup(const struct radix_tree_root *r, unsigned long index) { return xa_load((struct xarray *)&r->xa, index); }
static inline void **radix_tree_lookup_slot(const struct radix_tree_root *r, unsigned long index) { return ciuki_xa_slot((struct xarray *)&r->xa, index); }
static inline void *radix_tree_deref_slot(void **slot) { return READ_ONCE(*slot); }
static inline void *radix_tree_deref_slot_protected(void **slot, void *lock) { return *slot; }
static inline void *radix_tree_delete(struct radix_tree_root *r, unsigned long index) { return xa_erase(&r->xa, index); }
static inline bool radix_tree_empty(const struct radix_tree_root *r) { return r->xa.count == 0; }
void **ciuki_radix_next(struct radix_tree_root *, struct radix_tree_iter *);
static inline void radix_tree_iter_delete(struct radix_tree_root *r, struct radix_tree_iter *iter, void **slot)
{ (void)slot; xa_erase(&r->xa, iter->index); }
#define radix_tree_for_each_slot(slot, root, iter, start) \
    for ((iter)->next_index = (start); ((slot) = ciuki_radix_next((root), (iter))) != NULL; )
#endif
