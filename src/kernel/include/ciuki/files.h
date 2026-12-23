/* F2 native file view. Lock order: namespace -> volume -> cache -> device.
 * VFS_IO releases namespace during filesystem work. No ABI records here.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_FILES_H
#define CIUKI_FILES_H
#include <ciuki/process.h>
#include <ciuki/pollwait.h>
#include "../../fs/vfs.h"

enum px_kind { PX_FILE, PX_DIRECTORY, PX_NULL, PX_CONSOLE, PX_MNT, PX_DEV, PX_AUDIO, PX_MIXER, PX_NET, PX_MEDIA, PX_COM, PX_LPT, PX_DISK, PX_DRM,
    PX_SESSION /* fx-idlework2: /dev/session change readiness */ };
struct px_namespace;
struct px_network_node;
struct px_lookup_cache;
struct px_node {
    struct px_network_node *network;
    struct px_namespace *space;
    struct px_node *next, *parent;
    struct fat_volume *volume;
    struct fs_ro_volume *ro;
    uint64_t ro_id, ro_size;
    struct fat_entry entry;
    /* fx-chainwalk: FAT runs learned by every description of this identity,
     * under the namespace lock. A reader that opens per access (the Quake III
     * Demo setup reading its archive) otherwise walked the chain from its
     * first cluster on every read. The chain generation retires them.
     * Allocated only for a chain learned past FAT_SHARE_CLUSTERS clusters,
     * freed with the node; a pointer keeps the node in its kheap class.
     * Round 2: plus checkpoints of a fragmented chain (PX_SHARED_POINTS). */
    struct fat_share *runs;
    struct vfs_node *legacy;
    struct ciuki_timespec ctime;
    uint64_t ino;
    struct policy_label policy;
    uint32_t refs, generation, drive;
    unsigned file_sections; /* distinct local Win32 section backings */
    enum px_kind kind;
    bool linked, mountpoint, delete_pending, writing, namespace_busy;
    /* fx-chainwalk round 3: the chain may have changed outside the px and
     * legacy paths (a defragmentation move); the next lookup replaces the
     * entry with its fresh decode before any open. */
    bool stale;
};
struct audio_stream;
struct audio_dma_device;
struct file_description {
    struct proc_object object;
    int network_token;
    unsigned network_open_flags;
    struct file_description *next;
    struct px_node *node;
    struct audio_stream *audio;
    struct audio_dma_device *capture_device; /* chosen once for this open description */
    uint32_t capture_generation, capture_source, capture_gain;
    struct vfs_file_identity *identity; /* common FAT identity retained through final close */
    struct vfs_node lock_node;
    struct vfs_description lock_description;
    struct vfs_lock_owner lock_owner;
    uint32_t share_access; /* Win32 read/write/delete; native derives access from flags */
    bool win32, delete_on_close;
    bool win32_relay_active; /* namespace-protected synchronous Win32 file operation */
    bool mixer_control;
    uint64_t position;
    uint32_t references, flags, deny, cursor, stream;
    uint32_t com_generation, lpt_generation;
    /* fx-26: /dev/mixer and /dev/media poll readiness: the state this
     * description last read (master fingerprint, media serial). POLLIN
     * while the current state differs or nothing was read yet. */
    uint32_t observed;
    bool observed_valid;
    /* fx-idlework2: the native directory watch of a directory description
     * (CIUKI_DIR_WATCH, dirwatch.c); removed at the final close. */
    struct vfs_watch *dir_watch;
    struct vfs *dir_watch_vfs;
    /* fx-pollherd round 2: the poll entries of that watch (ciuki/pollwait.h;
     * an inotify group's notification_waitq in Linux). A poll retains the
     * description, so the head outlives every entry on it. */
    struct poll_head dir_poll;
    struct fat_cursor fat_cursor; /* serialized description I/O; private FAT reads need no drive hold */
    struct fat_dir_hint dir_hint; /* f1-93b readdir position of cursor; namespace + volume reservation */
    /* sec-k03: opener's retained subject (NULL only for kernel-internal
     * descriptions) and the POLICY_* rights granted at open; rights only
     * shrink and every later operation is checked against them. */
    struct security_subject *subject;
    uint32_t granted;
};
struct px_namespace {
    struct vfs *vfs;
    struct px_namespace *next;
    struct px_node *nodes, *root, *mnt, *dev, *null, *console, *audio, *mixer, *net, *media, *session;
    struct px_node *dri, *drm; /* shared /dev/dri/card0 control endpoint */
    struct px_node *com[CIUKI_COM_MAX];
    struct px_node *lpt[CIUKI_LPT_MAX];
    struct px_node *disks[CIUKI_DISK_SLOTS]; /* f9-02 /dev/ata0..15; node->drive is the ATA slot */
    struct file_description *descriptions;
    uint64_t next_ino;
    uint64_t share_clock; /* fx-chainwalk round 2: recency of shared runs */
    struct px_lookup_cache *lookup; /* private, bounded resolved-name hints */
};
struct px_path {
    struct px_node *node, *parent;
    char name[FS_NAME_BYTES];
    bool trailing, dot;
    bool view;
    /* fx-dllcache2: in, an executable image search candidate (set only by
     * px_resolve_image_as_locked; its negative lookups are remembered). */
    bool image_probe;
    /* fx-ntfsbeta: in, set only by px_resolve_entry_as_locked: the final
     * component may be an entry whose content the filesystem does not open
     * (fs_ro_lookup_entry). */
    bool entry_leaf;
    /* fx-ntfsreparse: out, how many junctions and symbolic links the walk
     * followed (0: none); hop is the resolver's own state, never set by a
     * caller. */
    uint8_t reparsed;
    struct px_hop *hop;
};
struct file_ledger { uint32_t nodes, descriptions, pins; };

int files_attach(struct vfs *vfs, struct px_namespace **out);
struct px_namespace *files_namespace_locked(struct vfs *); /* no allocation */
void files_detach(struct vfs *vfs); /* quiescent, from vfs_destroy */
void files_snapshot(struct px_namespace *space, struct file_ledger *out);
int files_bootstrap(struct vfs *vfs); /* install PID 1 cwd, stdio and loader */
int files_stdio(struct process *p);
int files_session_console(struct process *p, int32_t *console); /* sec-k07 */
void px_retain(void *node);
/* Pins all borrowed native identities across a bounded FAT transaction. */
int px_fat_transaction_locked(struct px_node *,struct px_node *,struct px_node *,struct fat_transaction_args);
/* f1-89: writer turn for every drive a path can reach, before resolving it;
 * release with vfs_turn_drop_locked(vfs, *turn). */
int px_turn_take_path_locked(struct px_namespace *,struct px_node *cwd,const char *path,uint32_t *turn);
void px_release(void *node);
int px_error(int error);
/* All *_locked helpers require vfs_lock/vfs_unlock. They reserve their
 * volume set before borrowing identities; filesystem work uses VFS_IO.
 * Paths are copied once by
 * syscalls; missing_leaf admits only a missing FINAL ordinary component. */
int px_validate(const char *path);
int px_resolve_locked(struct px_namespace *, struct px_node *cwd, const char *,
                      bool missing_leaf, struct px_path *out);
int px_getcwd_locked(struct px_node *, char out[CIUKI_PATH_MAX]);
int px_chdir(struct process *, const char *);
/* Prepare a fresh cwd from the boot namespace root, without copying a
 * service's cwd capability across credentials. Unpublished child only. */
int px_security_cwd(struct process *, const char *);
int px_stat_locked(struct px_node *, struct ciuki_stat *);
/* G6 file_info (call 98): check validates the copied record; get fills it
 * for a resolved node; set takes the writer turn, resolves and publishes. */
int px_file_info_check(const struct ciuki_file_info *);
int px_file_info_get_locked(struct px_node *, struct ciuki_file_info *);
int px_file_info_set_locked(struct px_namespace *, struct px_node *cwd, const char *,
                            const struct ciuki_file_info *);
int px_mkdir_locked(struct px_namespace *, struct px_node *, const char *, uint32_t);
int px_remove_locked(struct px_namespace *, struct px_node *, const char *, bool directory);
int px_rename_locked(struct px_namespace *, struct px_node *, const char *, const char *);
int px_getdents_locked(struct file_description *, struct ciuki_dirent *);
void px_changed_locked(struct px_node *);
int px_drop_locked(struct px_node *);
int px_share_locked(struct px_node *, uint32_t access, uint32_t deny);
/* fx-hlacc3: the file is mapped now as a process's EXE or a loaded DLL
 * (w32_image_entry_mapped); px_share_locked refuses write and delete access. */
bool px_image_in_use_locked(const struct px_node *);
/* fx-hlacc3 round 3: px_share_locked access flag of a rename's source: a
 * mapped image may be renamed (fastfat), only replacing it is refused. */
#define PX_SHARE_RENAME_SOURCE 0x100u
int px_range_locked(struct px_node *, uint64_t start, uint64_t length);
int px_description_range_locked(struct file_description *, uint64_t, uint64_t, bool write);
int px_delete_finish_locked(struct px_node *);
int px_open_locked(struct px_namespace *, struct px_node *, const char *, uint32_t,
                   struct file_description *);
uint32_t file_description_count(void);
int file_open_flags(uint32_t flags, uint32_t mode);
int file_fd_slot(const struct process *, unsigned start);
int file_fd_reserve(struct process *);
int file_fd_publish(struct process *, int, struct proc_object *, uint32_t);
void file_fd_cancel(struct process *, int);
struct proc_object *file_fd_object(const struct process *, int32_t fd);
struct file_description *file_fd(const struct process *, int32_t fd);
/* fx-xf5 round 3: call 101 CIUKI_SECURITY_SERVICE_FILE's source, retained
 * (fdtable.c); win32 names a Win32 file handle (win32/objects.c). */
int file_handover_object(struct process *, uint32_t file, bool win32, struct proc_object **, uint32_t *access);
struct file_description *w32_file_description(struct process *, uint32_t handle);
struct file_description *file_description_new(uint32_t flags);
int file_description_close(struct file_description *);
/* Metadata reference only; does not enable mmap or create a dirty page copy. */
int file_mapping_identity(struct file_description *, uint64_t page_index, struct vfs_page_identity **);
int file_close(struct process *, int32_t fd);
int file_socket_close_wait_udp(struct process *, int32_t fd);
int file_dup(struct process *, int32_t fd, int32_t target, bool exact, uint32_t flags);
int file_fcntl(struct process *, int32_t fd, uint32_t cmd, uint32_t arg);
/* fx-11: the F_SETFL argument as POSIX.1-2017 fcntl() and Linux fcntl(2)
 * define it. Access-mode and open-only (creation) bits in the argument are
 * ignored, so the portable fcntl(fd,F_SETFL,fcntl(fd,F_GETFL)|O_NONBLOCK)
 * works on every description: F_GETFL reports the access mode (O_RDWR for
 * sockets and channels). O_APPEND and O_NONBLOCK are the settable status
 * flags; any other bit fails EINVAL. Returns the bits to store, or -EINVAL. */
#define FILE_SETFL_IGNORED (O_ACCMODE | O_CREAT | O_EXCL | O_TRUNC | O_DIRECTORY | O_CLOEXEC)
static inline int file_setfl_bits(uint32_t arg)
{
    arg &= ~(uint32_t)FILE_SETFL_IGNORED;
    return (arg & ~(uint32_t)(O_APPEND | O_NONBLOCK)) ? -EINVAL : (int)arg;
}
int file_open(struct process *, const char *, uint32_t flags, uint32_t mode);
/* Private Point and Print source, ordinary retained read-only/CLOEXEC fd. */
int file_network_source_open(struct process *,const char *);
int file_seek_locked(struct file_description *, int64_t off, uint32_t whence, int64_t *out);
/* fx-q3load: cached read at the description's position under one namespace
 * hold; false (nothing consumed) when file_io_locked must run instead. */
bool file_read_cached_locked(struct file_description *, void *, size_t, size_t *done);
int file_io_locked(struct file_description *, void *, size_t, bool write,
                    bool positioned, uint64_t offset, size_t *done);
int file_truncate_locked(struct file_description *, uint64_t length);
int file_sync_locked(struct file_description *);
int device_open(enum px_kind kind, uint32_t flags);
int device_write(const void *, uint32_t bytes);
bool file_syscall(struct trap_frame *tf); /* true only for rows 29..51 */
/* Raw disk nodes (drivers/disk_dev.c). Presence needs no lock; open and the
 * write gate run with the namespace lock held. The open checks its supplied
 * retained subject, including when a SYSTEM worker resolves for a client. */
bool disk_node_present(unsigned slot) __attribute__((weak));
int disk_node_open_locked(unsigned slot, const struct security_subject *) __attribute__((weak));
bool disk_write_denied(unsigned drive) __attribute__((weak));
int disk_node_io(struct process *, unsigned slot, bool write, uint64_t offset, void *, uint32_t bytes) __attribute__((weak));
int disk_node_sync(struct process *, unsigned slot) __attribute__((weak));
int disk_devctl(struct process *, int32_t fd, uint32_t op, uint32_t address, uint32_t bytes) __attribute__((weak));
static inline bool px_write_denied(const struct px_node *n)
{
    return n && n->volume && disk_write_denied && disk_write_denied(n->drive);
}

/* F1 integration notifications, under the SAME namespace lock. The legacy
 * VFS uses weak imports so its standalone harness retains no proc dependency. */
int px_legacy_share(struct vfs *, struct fat_volume *, const struct fat_entry *, unsigned, unsigned, unsigned, uint64_t);
bool px_legacy_busy(struct vfs *, struct fat_volume *, const struct fat_entry *);
bool px_legacy_image(struct vfs *, struct fat_volume *, const struct fat_entry *);
/* Confirmed bytes require ctime notification even when FAT metadata is equal. */
void px_legacy_changed(struct vfs *, struct fat_volume *, const struct fat_entry *, const struct fat_entry *, bool committed_write);
int px_legacy_closed(struct vfs *, struct vfs_node *);
bool px_volume_busy(struct vfs *, struct fat_volume *);
void px_volume_detached(struct vfs *, unsigned drive);
/* fx-chainwalk round 3, namespace lock held. pinned: a named file of this
 * volume is referenced (resolved, retained or being written), so its chain
 * must not move. changed: chains moved outside the px and legacy paths;
 * every node drops its shared runs and an unreferenced one is refreshed by
 * its next lookup. */
bool px_volume_pinned(struct vfs *, struct fat_volume *);
void px_volume_changed(struct vfs *, struct fat_volume *);
/* fx-inuse round 3: around one defragmentation step or migration turn
 * (vfs_relocation_locked): begin records the objects the volume's restart
 * pins hold (fat_volume pin_slots); end carries the pins of the objects a
 * relocation moved (fat_pin_moved) and frees the record. false: no memory
 * for the record. */
bool px_volume_relocating(struct vfs *, struct fat_volume *, bool begin);
bool px_ro_busy(struct vfs *, struct fs_ro_volume *);
int px_ro_check_locked(struct px_node *);
int vfs_directory_pinned(struct vfs *, struct fat_volume *, uint32_t directory);
int vfs_directory_contains(struct vfs *, struct fat_volume *, uint32_t ancestor, uint32_t directory);

/* ---- sec-k03: subject-attributed file, handle and mapping entry points ----
 * Every user frontend (native syscalls, Win32 file/section/view/loader, the
 * legacy VFS tables) authorizes the resolved object with the caller's
 * retained subject. A NULL subject denies (K4). The historical names above
 * (px_open_locked, px_mkdir_locked, px_remove_locked, px_rename_locked,
 * px_file_info_set_locked, px_resolve_locked) are kernel-internal SYSTEM work
 * and equal the *_as forms with PX_KERNEL; user frontends never call them. */
extern const char px_kernel_actor;
#define PX_KERNEL ((const struct security_subject *)(const void *)&px_kernel_actor)
int px_resolve_as_locked(struct px_namespace *, struct px_node *cwd, const char *, bool missing_leaf,
                         const struct security_subject *, struct px_path *);
/* fx-dllcache2: the same resolution for an executable image search candidate
 * (DLL search order, CreateProcess search path): a name found missing in a
 * directory is not looked up again while that directory is unchanged. */
int px_resolve_image_as_locked(struct px_namespace *, struct px_node *cwd, const char *,
                               const struct security_subject *, struct px_path *);
/* fx-ntfsbeta: the same resolution for a name operation (stat, file
 * attributes, delete, rename): the final component may be an entry whose
 * content the filesystem does not open (an NTFS EFS-encrypted file, a
 * junction or a symbolic link: fs_ro_lookup_entry), as Windows reports,
 * deletes and renames those without the key or the target. Every earlier
 * component is traversed as usual (such an entry is never entered). The
 * caller must not open, list, enter or create inside the node it returns. */
int px_resolve_entry_as_locked(struct px_namespace *, struct px_node *cwd, const char *, bool missing_leaf,
                               const struct security_subject *, struct px_path *);
int px_open_as_locked(struct px_namespace *, struct px_node *, const char *, uint32_t,
                      struct file_description *, const struct security_subject *);
/* fx-ntfsreparse: kernel-internal px_open_as_locked flag, never an O_* bit
 * (file_open_flags refuses it from user space): a junction or symbolic link
 * named last is opened itself, for reading its attributes only (Win32
 * CreateFile FILE_FLAG_OPEN_REPARSE_POINT: "Normal reparse point processing
 * will not occur; CreateFile will attempt to open the reparse point"). Any
 * other object opens as without the flag. */
#define PX_O_ENTRY 0x40000000u
/* fx-w32files item 1: kernel-internal px_open_as_locked flag, never an O_*
 * bit (file_open_flags refuses it from user space; network opens never pass
 * it to the provider): the description is granted POLICY_META without write
 * access to the data, checked against the policy and the volume's writable
 * state at open (Win32 FILE_WRITE_ATTRIBUTES, FILE_WRITE_EA, WRITE_DAC,
 * WRITE_OWNER without FILE_WRITE_DATA). With PX_O_ENTRY it also opens an EFS
 * file without its key as itself (an attribute-only handle). Its value is
 * clear of the O_* bits and of NP_OPEN_* (network_provider.h). */
#define PX_O_META 0x08000000u
/* fx-ntfsreparse: call 98 CIUKI_FILE_INFO_LINK (abi.h struct ciuki_file_link). */
int px_file_link_as_locked(struct px_namespace *, struct px_node *cwd, const char *path,
                           struct ciuki_file_link *, const struct security_subject *);
int px_mkdir_as_locked(struct px_namespace *, struct px_node *, const char *, uint32_t,
                       const struct security_subject *);
int px_create_hint_as_locked(struct px_namespace *, struct px_node *, const char *, uint8_t,
                             unsigned, const struct security_subject *);
int px_remove_as_locked(struct px_namespace *, struct px_node *, const char *, bool directory,
                        const struct security_subject *);
/* Read-only unlink/rmdir preflight; no namespace reservation or mutation. */
int px_remove_match_as_locked(struct px_namespace *, struct px_node *, const char *,
                              const struct ciuki_file_remove *, const struct security_subject *);
int px_remove_check_as_locked(struct px_namespace *, struct px_node *, const char *, bool directory,
                              const struct security_subject *);
int px_rename_as_locked(struct px_namespace *, struct px_node *, const char *, const char *,
                        const struct security_subject *);
int px_file_info_set_as_locked(struct px_namespace *, struct px_node *cwd, const char *,
                               const struct ciuki_file_info *, const struct security_subject *);
/* fx-ntfswrite round 4: one bounded step of a compression change (call 98,
 * CIUKI_FILE_INFO_COMPRESSION_STEP); updates position, total and state. */
int px_compression_step_as_locked(struct px_namespace *, struct px_node *cwd, const char *,
                                  struct ciuki_compression_step *, const struct security_subject *);
/* fx-inuse: what keeps the object at path "in use" (call 98,
 * CIUKI_FILE_INFO_HOLDER); fills kind, owner, pid, process and object. */
int px_file_holder_as_locked(struct px_namespace *, struct px_node *cwd, const char *,
                             struct ciuki_file_holder *, const struct security_subject *);
/* The same on an already resolved node (the Win32 FSCTL relay). */
int px_compression_step_node_locked(struct px_node *, struct ciuki_compression_step *);

/* Win32 DeleteFile on a resolved node: REMOVE intent now, deletion possibly
 * deferred to the last close of the same identity. */
int px_delete_as_locked(struct px_node *, const struct security_subject *);
/* POLICY_* decision for a resolved node (devices: none; unbound volume:
 * unmanaged rule). */
int px_policy_check_locked(struct px_node *, const struct security_subject *, unsigned access);
/* fx-layout: the system directory (C:\System, on layout 1 its backing
 * C:\CiukiOS\System) and the Windows compatibility directory (C:\WINDOWS,
 * on layout 1 C:\CiukiOS\System\Compat\Windows), by resolved object. */
bool px_system_directory(const struct px_node *);
bool px_windows_directory(const struct px_node *);
/* fx-updatedist round 3: inside C:\System\Update\Cache (the update download
 * cache), by resolved objects; under the namespace lock. */
bool px_update_cache_member(const struct px_node *);
/* Description rights for the CALLING process (or SYSTEM kernel context):
 * frozen rights at open, live subject, then the current label. */
int file_description_authorize_locked(struct file_description *, unsigned access);
/* Executable snapshot authorized as `subject` (READ|EXEC on the actual
 * object, before any byte is read or a cached snapshot is reused). */
int file_image_open_as(struct px_node *cwd, const struct security_subject *, const char *, bool whole,
                       struct ciuki_file *);
/* Non-executable regular file, READ as subject, no snapshot/loader limit.
 * Holds write/delete denial until close; read is exact, positioned and
 * internally chunked. bytes is u32 (larger files return -EFBIG). */
int file_stream_open_as(struct px_node *cwd, const struct security_subject *, const char *,
                        struct ciuki_file *);
/* Same resolution/authorization without a snapshot (cached-image reuse). */
int file_image_authorize(struct px_node *cwd, const struct security_subject *, const char *);
/* fx-dllcache: the content version of an executable image, the Win32 image
 * cache's key (imagecache.c). FAT: the f3-51c version of its location
 * (volume attachment and media generation, write generation, first
 * cluster, size, write stamp); a read-only volume: the object under the
 * drive's attachment generation. Equal keys denote the same bytes for this
 * session; network files and devices have no key. vfs/volume are compared,
 * never dereferenced by the cache. */
enum { FILE_IMAGE_KEY_FAT = 1, FILE_IMAGE_KEY_RO = 2 };
struct file_image_key {
    void *vfs, *volume;
    uint64_t mount, write_generation, object;
    uint32_t kind, drive, drive_generation, parent, index, first, size;
    uint16_t write_date, write_time;
};
static inline bool file_image_key_equal(const struct file_image_key *a, const struct file_image_key *b)
{
    return a->kind && a->kind == b->kind && a->vfs == b->vfs && a->volume == b->volume && a->mount == b->mount &&
        a->write_generation == b->write_generation && a->object == b->object && a->drive == b->drive &&
        a->drive_generation == b->drive_generation && a->parent == b->parent && a->index == b->index &&
        a->first == b->first && a->size == b->size && a->write_date == b->write_date && a->write_time == b->write_time;
}
/* Resolution, READ|EXEC authorization, share and mandatory-lock checks of
 * an image open, without reading: the key of the object (-EOPNOTSUPP when
 * it has none). Every cached load passes here: the cache is never a grant. */
int file_image_key_as(struct px_node *cwd, const struct security_subject *, const char *, struct file_image_key *);
/* file_image_open_as(whole=false) plus the key of the bytes read (kind 0
 * when they belong to no stable version). */
int file_image_open_keyed_as(struct px_node *cwd, const struct security_subject *, const char *, struct ciuki_file *,
                             struct file_image_key *);
/* Still the same bytes (no write, truncation, rename, unlink, dismount or
 * media change since), without resolving the path again. */
bool file_image_key_current(const struct file_image_key *);
/* fx-hlacc3 (win32/imagecache.c): the FAT file at this directory location
 * (volume, parent cluster, entry index, first cluster) is mapped now as a
 * process's EXE or as a loaded DLL; it cannot be deleted, renamed or opened
 * for writing until it is unmapped, as on Windows 98. */
bool w32_image_entry_mapped(const void *vfs, const void *volume, uint32_t parent, uint32_t index, uint32_t first);
/* A VFS counter watch on a FAT key, so later unrelated changes cannot
 * evict its write generation to the change floor (serial 0: none needed). */
int file_image_key_watch(const struct file_image_key *, uint64_t *serial);
void file_image_key_unwatch(const struct file_image_key *, uint64_t serial);
/* fx-peimage (fdtable.c): a keyed open of a PE whose loader view exceeds
 * CIUKI_ELF_BYTES_MAX returns a paged file: its read serves the loader view
 * from the file on demand, through a backing the image section keeps. The
 * backing is held by that file, each image cache reference and each mapped
 * view; while held, the file is in use (writes and deletion refused, rename
 * allowed, as for a mapped image). Unheld, it detaches and retains nothing.
 * Reads: -ENXIO when the medium or volume is gone, -EIO on a read error. */
struct file_image_backing;
struct file_image_backing *file_image_backing_of(const struct ciuki_file *);
int file_image_backing_read(struct file_image_backing *, uint32_t offset, void *dst, uint32_t bytes);
void file_image_backing_get(struct file_image_backing *);
void file_image_backing_put(struct file_image_backing *);
int file_image_backing_hold(struct file_image_backing *);
void file_image_backing_unhold(struct file_image_backing *);
bool file_image_backing_attached(const struct file_image_backing *);
uint32_t file_image_backing_bytes(const struct file_image_backing *);
/* Move the attachment of fresh (a paged file of the same version, opened
 * now) to a detached backing, with one hold for the caller. */
int file_image_backing_adopt(struct file_image_backing *, const struct ciuki_file *fresh);
/* fx-peimage round 2: the disk a paged image pages from, for the "insert
 * the disk" prompt; 0 when its file can be read (attached again to the same
 * file on the reinserted disk, resolved and authorized as subject), -ENXIO
 * for an empty drive, -EXDEV for another disk there (fdtable.c). */
struct file_image_medium {
    uint32_t drive, serial;
    bool serial_valid;
    char label[34];
};
int file_image_backing_medium(struct file_image_backing *, struct px_node *cwd, const struct security_subject *subject,
                              struct file_image_medium *out);
/* The FAT file at this location is held by a paged image (posixpath.c). */
bool file_image_backing_mapped(const void *vfs, const void *volume, uint32_t parent, uint32_t index, uint32_t first);
/* The process's retained subject; NULL (denied) when it has none. Only a
 * standalone harness without proc/security.c attributes to PX_KERNEL. */
const struct security_subject *px_process_subject(const struct process *);
/* Stale creator-root OWNER intent reconciled from namespace evidence; the
 * caller holds the drive's writer turn (also usable once at mount). */
int px_creator_reconcile_locked(struct px_namespace *, unsigned drive);
/* ---- end sec-k03 --------------------------------------------------------- */
/* fx-idlework2 (dirwatch.c): CIUKI_DIR_WATCH on a directory description,
 * its poll readiness (POLLIN while a change is pending) and the final-close
 * removal. */
int file_dir_watch(struct process *, struct file_description *, uint32_t address, uint32_t bytes);
int file_dir_watch_events(struct file_description *);
void file_dir_watch_close(struct file_description *);
#endif
