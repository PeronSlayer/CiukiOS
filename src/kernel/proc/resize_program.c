/* Execute the independent FAT utility before mounts or under an editor lease.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/process.h>
#include <ciuki/security.h>
#include "../fs/resize_program.h"
#include "../fs/fatview.h"
#include "../fs/partition.h"

static struct blkdev *system_disk;
static uint32_t worker_pid;
static struct task *worker_task;
static resize_program_io operation_io;
static void *operation_ctx;
static const struct vfs_request *operation_request;
static struct ciuki_block_job arguments, completion;
static bool completed;
static uint32_t caller_pid;
static int worker_status;

/* A DONE packet does not excuse a subsequent fault. Cancellation of the
 * initiating process also ends its private worker before its context retires. */
void resize_program_stopping(struct process *p)
{
    if (p->pid == worker_pid) worker_status = p->status;
    else if (caller_pid && p->pid == caller_pid) {
        struct process *worker = proc_find(worker_pid);
        if (worker) proc_stop(worker, 1, SIGKILL);
    }
}

/* Fixed by disk enumeration, never by a user pathname or environment. */
void resize_program_source(struct blkdev *disk) { system_disk = disk; }
struct executable {
    struct blkdev *disk;
    uint64_t start, count;
    struct fatview view;
    struct fatview_entry entry;
};
static int source_read(void *ctx, uint64_t sector, uint32_t count, void *b)
{
    struct executable *x = ctx;
    if (sector >= x->count || count > x->count - sector) return -EIO;
    return x->disk->read(x->disk, x->start + sector, count, b);
}
static int executable_read(void *ctx, uint32_t offset, void *out, uint32_t bytes)
{
    struct executable *x = ctx;
    if (offset > x->entry.size || bytes > x->entry.size - offset) return -EIO;
    uint8_t *dst = out;
    while (bytes) {
        uint64_t sector;
        int e = fatview_file_sector(&x->view, &x->entry, offset / 512, &sector);
        if (!e) e = source_read(x, sector, 1, x->view.sector);
        if (e) return e;
        unsigned within = offset % 512, n = 512 - within;
        if (n > bytes) n = bytes;
        memcpy(dst, x->view.sector + within, n);
        bytes -= n; offset += n; dst += n;
    }
    return 0;
}
static int executable_open(struct executable *x, struct ciuki_file *file)
{
    if (!system_disk) return -ENODEV;
    struct partition_table *table = fs_page_alloc();
    if (!table) return -ENOMEM;
    int e = partition_scan(system_disk, table);
    if (!e) {
        e = -ENOENT;
        for (unsigned i = 0; i < table->count; i++) {
            const struct partition *p = &table->entries[i];
            if (p->logical || p->start != g_boot.partition_lba || !partition_fat_type(p->type)) continue;
            x->disk = system_disk; x->start = p->start; x->count = p->count;
            e = fatview_open(&x->view, source_read, x);
            if (!e && x->view.sectors > x->count) e = -EIO;
            if (!e) {
                e = fatview_lookup(&x->view, "/CiukiOS/System/fatresz", &x->entry);
                if (e == -FS_ENOENT) e = fatview_lookup(&x->view, "/System/fatresz", &x->entry);
            }
            if (!e && (x->entry.attr & 0x10)) e = -ENOEXEC;
            if (!e) *file = (struct ciuki_file){ x, x->entry.size, executable_read, 0 };
            break;
        }
    }
    fs_page_free(table);
    return e;
}

int resize_program_run(struct blkdev *disk, struct ciuki_block_job *job, resize_program_io io, void *ctx)
{
    (void)disk;
    /* Atomic admission also covers the preparation phase, which can sleep. */
    static uint32_t occupied;
    if (__atomic_exchange_n(&occupied, 1, __ATOMIC_ACQUIRE)) return -EBUSY;
    struct executable *x = fs_page_alloc();
    struct ciuki_file file = {0};
    struct proc_strings *strings = proc_strings_new();
    struct elf_image *image = fs_page_alloc();
    struct process *p = 0;
    struct proc_thread *thread = 0;
    uint32_t esp = 0;
    _Static_assert(sizeof(*x) <= 4096, "utility FAT reader page");
    _Static_assert(sizeof(*image) <= 4096, "utility ELF page");
    int e = x && strings && image ? 0 : -ENOMEM;
    const struct ciuki_file_ops *files = proc_get_file_ops();
    /* Online and Setup (whose system image is on the CD) use the ordinary
     * immutable executable snapshot. Only pre-mount startup uses raw FAT. */
    if (!e && files && files->open) e = files->open(proc_supervisor()->cwd, "/System/fatresz", &file);
    else if (!e) e = executable_open(x, &file);
    if (!e) e = proc_strings_add(strings, "fatresz", sizeof("fatresz"), false);
    if (!e) e = proc_prepare(proc_supervisor(), &p);
    if (!e) e = security_resize_prepare(p);
    if (!e) proc_set_name(p, "fatresz");
    if (!e) e = elf_validate(&file, image);
    if (!e) e = elf_load(&file, image, p->memory);
    if (!e) e = proc_thread_prepare(p, image->entry, 0, 0, CIUKI_THREAD_STACK_DEFAULT, 0, 0, true, &thread);
    if (!e) e = proc_stack_build(p->memory, strings, image->entry, thread->tls, &esp);
    if (!e && !security_process_live(p)) e = -EACCES;
    if (!e && proc_current_stopping()) e = -EINTR;
    /* All executable bytes are private now. There is no open file, mounted
     * volume, inherited descriptor or executable read during the operation. */
    if (file.close) file.close(file.cookie);
    fs_page_free(x); fs_page_free(image); proc_strings_free(strings);
    if (!e) {
        task_native_frame(thread->task, esp);
        arguments = *job; memset(&completion, 0, sizeof(completion)); completed = false;
        operation_io = io; operation_ctx = ctx; operation_request = fs_request_current();
        struct process *caller = proc_current();
        caller_pid = caller ? caller->pid : 0; worker_status = -1;
        worker_pid = p->pid; worker_task = thread->task;
        klog("[resize] utility pid=%u mode=%u", worker_pid, job->mode);
        proc_publish(p, CIUKI_SPAWN_NEW_GROUP);
        /* PID 1 retires the process before this grant/context can disappear.
         * Do not retain p: the supervisor may already have reaped it. */
        while (proc_find(worker_pid)) task_sleep_ms(1);
        klog("[resize] utility exit pid=%u status=%d result=%d", worker_pid, worker_status,
             completed ? completion.result : -EIO);
        worker_pid = 0; worker_task = 0; operation_io = 0; operation_ctx = 0;
        operation_request = 0;
        caller_pid = 0;
        e = completed && !worker_status ? completion.result : -EIO;
        if (completed) *job = completion;
    } else if (p) proc_discard(p);
    __atomic_store_n(&occupied, 0, __ATOMIC_RELEASE);
    return e;
}

int resize_program_call(uint32_t address, uint32_t bytes)
{
    struct process *p = proc_current();
    if (!p || p->pid != worker_pid || g_current != worker_task || !operation_io || completed) return -EPERM;
    if (bytes != sizeof(struct ciuki_block_job)) return -EINVAL;
    struct ciuki_block_job j;
    int e = ua_read(p->memory, &j, address, sizeof(j));
    if (e) return e;
    if (j.version != CIUKI_BLOCK_JOB_VERSION || j.size != sizeof(j) || j.reserved) return -EINVAL;
    if (j.operation == CIUKI_BLOCK_JOB_START) j = arguments;
    else if (j.operation == CIUKI_BLOCK_JOB_DONE) {
        if (j.result > 0) return -EINVAL;
        completion = j; completed = true;
    } else {
        void *buffer = 0;
        bool read = j.operation == CIUKI_BLOCK_JOB_READ, write = j.operation == CIUKI_BLOCK_JOB_WRITE;
        j.mode = arguments.mode; /* immutable authority; never trust the packet */
        if (read || write) {
            if (!j.count || j.count > CIUKI_BLOCK_JOB_SECTORS || j.sector >= arguments.disk_sectors ||
                j.count > arguments.disk_sectors - j.sector) return -EINVAL;
            buffer = fs_contig_alloc((size_t)j.count * 512);
            if (!buffer) return -ENOMEM;
            if (write) e = ua_read(p->memory, buffer, j.buffer, j.count * 512);
        }
        if (!e) {
            /* Keep the initiating storage deadline/cancellation and request
             * accounting while the raw I/O executes on the worker task. */
            struct fs_request_scope scope;
            if (operation_request) fs_request_enter(&scope, operation_request);
            e = fs_request_check();
            if (!e) e = operation_io(operation_ctx, &j, buffer);
            if (operation_request) fs_request_leave(&scope);
        }
        if (!e && read) e = ua_write(p->memory, j.buffer, buffer, j.count * 512);
        if (buffer) fs_contig_free(buffer, (size_t)j.count * 512);
    }
    if (!e) e = ua_write(p->memory, address, &j, sizeof(j));
    return e;
}
