/* Production kernel model for the real CiukiOS services backend. Host mmap
 * mirrors the fixture's fake physical RAM so native H0 C can dereference VAs.
 * This never executes PE code and is not i386 ABI or QEMU evidence.
 * SPDX-License-Identifier: GPL-2.0-only */
#define w32_pe_validate w32_kernel_pe_validate
#define W32_KERNEL_BRIDGE
#include "kernel_core_test.c"
#undef main
#include <stdarg.h>
extern void *mmap(void *, size_t, int, int, int, long);
extern int munmap(void *, size_t);
static struct process *model_process;
static struct proc_thread *model_thread;
static uint32_t record_va;
static uint32_t mirrors[HOST_PAGES];
static unsigned mirror_count, peak_pages, peak_cow;
static unsigned operations[0x109];
static bool observe_protect;
static unsigned last_ptes, last_binds, max_ptes, max_binds, protected_ptes, protected_binds;
static void protection_safe_point(void) {
    unsigned pages = pte_updates - last_ptes, binds = section_bind_calls - last_binds;
    if (pages > max_ptes) max_ptes = pages;
    if (binds > max_binds) max_binds = binds;
    protected_ptes += pages;
    protected_binds += binds;
    last_ptes = pte_updates;
    last_binds = section_bind_calls;
}
void w32_kernel_model_observe_protection(void) { observe_protect = true; }
static char model_root[1024];
/* The kernel logs use protected klog in production; print its exact payload
 * in this fixture too. The inherited harness's silent sink is renamed. */
void klog(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    putchar('\n');
}
static unsigned startup_opens,startup_reads;
static uint64_t startup_bytes;
static int disk_read(void *cookie, uint32_t off, void *dst, uint32_t n) {
    FILE *f = cookie;startup_reads++;startup_bytes+=n;
    if (fseek(f, (long)off, SEEK_SET))
        return -EIO;
    return fread(dst, 1, n, f) == n ? 0 : -EIO;
}
static void disk_close(void *cookie) { fclose(cookie); }
static bool observing_search;
static int search_choice;
static unsigned search_seen;
static const char *search_paths[]={"/EXE/target.exe","/target.exe","/WINDOWS/SYSTEM/target.exe","/WINDOWS/target.exe","/TOOLS/target.exe"};
static int disk_open(void *cwd, const char *path, struct ciuki_file *file) {
    (void)cwd;startup_opens++;
    if(observing_search && strstr(path,"target.exe")) {
        CHECK(search_seen<5&&!strcmp(path,search_paths[search_seen]));
        unsigned at=search_seen++;
        if(search_choice==-2)return -EACCES;
        if(at!=(unsigned)search_choice)return -ENOENT;
        path="/console.exe";
    }
    /* VFAT's 255 Unicode characters can exceed Linux NAME_MAX bytes. Keep
     * the logical path intact in the loader; adapt only this backing open. */
    if(strlen(path)>255 && !strncmp(path,"/caf\xc3\xa9/",7))path="/exports.dll";
    if (!strcmp(path,"/access-denied.exe")) return -EACCES;
    char name[2048];
    if (strlen(model_root) + strlen(path) + 2 >= sizeof(name))
        return -ENOENT;
    snprintf(name, sizeof(name), "%s/%s", model_root, path[0] == '/' ? path + 1 : path);
    FILE *f = fopen(name, "rb");
    if (!f)
        return -ENOENT;
    if (fseek(f, 0, SEEK_END)) {
        fclose(f);
        return -EIO;
    }
    long size = ftell(f);
    if (size < 0 || size > 512 * 1024 * 1024) {
        fclose(f);
        return -ENOEXEC;
    }
    *file = (struct ciuki_file){f, (uint32_t)size, disk_read, disk_close};
    return 0;
}
static bool live_page(uint32_t va) {
    const struct ua_extent *e = ua_find(model_process->memory, va);
    return e && e->w32_state == W32_MEM_COMMIT;
}
static void sync_to_kernel(void) {
    uint8_t bytes[PAGE_SIZE];
    for (unsigned i = 0; i < mirror_count; i++) {
        uint32_t va = mirrors[i];
        struct ua_extent *e = ua_find(model_process->memory, va);
        if (!e || !(e->prot & PROT_WRITE) || !live_page(va))
            continue;
        CHECK(!ua_read(model_process->memory, bytes, va, PAGE_SIZE));
        if (memcmp(bytes, (void *)(uintptr_t)va, PAGE_SIZE))
            CHECK(!ua_write(model_process->memory, va, (void *)(uintptr_t)va, PAGE_SIZE));
    }
}
static void sync_from_kernel(void) {
    for (unsigned i = 0; i < mirror_count;) {
        uint32_t va = mirrors[i];
        if (!live_page(va)) {
            CHECK(!munmap((void *)(uintptr_t)va, PAGE_SIZE));
            mirrors[i] = mirrors[--mirror_count];
        } else
            i++;
    }
    for (struct ua_extent *e = model_process->memory->head; e; e = e->next) {
        if (e->w32_state != W32_MEM_COMMIT)
            continue;
        for (uint32_t va = e->base; va < e->end; va += PAGE_SIZE) {
            bool present = false;
            for (unsigned i = 0; i < mirror_count; i++)
                if (mirrors[i] == va) {
                    present = true;
                    break;
                }
            if (!present) {
                void *m = mmap((void *)(uintptr_t)va, PAGE_SIZE, 3, 0x100022, -1, 0);
                CHECK(m == (void *)(uintptr_t)va && mirror_count < HOST_PAGES);
                mirrors[mirror_count++] = va;
                memset(m, 0, PAGE_SIZE);
            }
            if (e->prot & PROT_READ)
                CHECK(!ua_read(model_process->memory, (void *)(uintptr_t)va, va, PAGE_SIZE));
        }
    }
    if (pages_used > peak_pages)
        peak_pages = pages_used;
    if (w32_accounts.cow_credits > peak_cow)
        peak_cow = w32_accounts.cow_credits;
}
/* fx-hostred2: since fx-hlperf2 (49b263bdc) kernel32's waits pass their
 * handle array on the caller's stack (core.c wait), as ntdll's NtWaitFor*
 * already did and as Wine 10.0's kernelbase WaitForMultipleObjectsEx does
 * (HANDLE hloc[MAXIMUM_WAIT_OBJECTS]); on CiukiOS a thread's stack is user
 * memory. This model runs the SDK on the host C stack, which is no modelled
 * user memory (and above 4 GiB, so K32_PTR keeps only its low half): the
 * kernel's copy_from_user answered EFAULT (ERROR_NOACCESS 998). The record
 * itself is stack data too and is already carried in transport storage; a
 * W32_WAIT array on the record's own stack frame (within 8 KiB of it) is
 * carried the same way, after the record. Any other value, a modelled
 * address included, reaches the kernel unchanged. Returns the caller's
 * value to restore in its record, or 0 when nothing moved. */
#define MODEL_WAIT_HANDLES 256u /* after the record (at most 240 bytes) */
static uint32_t carry_wait_handles(const void *record, uint32_t size) {
    const struct ciuki_w32_wait_args *a = record;
    if (size < sizeof(*a) || a->header.operation != W32_WAIT || !a->count || a->count > 64 || !a->handles)
        return 0;
    uintptr_t frame = (uintptr_t)record, high = frame & ~(uintptr_t)UINT32_MAX;
    uintptr_t at = high | a->handles, bytes = (uintptr_t)a->count * 4u;
    if (!high || at + bytes < frame - 8192 || at > frame + 8192)
        return 0;
    uint32_t carried = record_va + MODEL_WAIT_HANDLES;
    CHECK(!ua_write(model_process->memory, carried, (const void *)at, (uint32_t)bytes));
    CHECK(!ua_write(model_process->memory, record_va + offsetof(struct ciuki_w32_wait_args, handles),
                    &carried, sizeof(carried)));
    return a->handles;
}
int32_t w32_kernel_model_call(void *record, uint32_t size) {
    if (!size) {
        fprintf(stderr, "TERMINATE %u\n", *(uint32_t *)record);
        exit(90);
    }
    sync_to_kernel();
    CHECK(size <= 240);
    CHECK(!ua_write(model_process->memory, record_va, record, size));
    uint32_t caller_handles = carry_wait_handles(record, size);
    uint32_t op = ((struct ciuki_w32_header *)record)->operation;
    if (op < 0x109)
        operations[op]++;
    struct trap_frame tf = {.ebx = record_va, .ecx = size};
    bool track = observe_protect && op == W32_VM_PROTECT;
    if (track) {
        CHECK(!on_preempt_point);
        last_ptes = pte_updates;
        last_binds = section_bind_calls;
        on_preempt_point = protection_safe_point;
    }
    int32_t status = w32_syscall(&tf);
    if (track) {
        /* Count work after the last yield as well; a return is a safe edge. */
        protection_safe_point();
        on_preempt_point = 0;
    }
    if (!status) {
        CHECK(!ua_read(model_process->memory, record, record_va, size));
        if (caller_handles)
            ((struct ciuki_w32_wait_args *)record)->handles = caller_handles;
    }
    sync_from_kernel();
    return status;
}
/* PHASE 0: after the load; 1: after the whole-section RW, R and RX
 * transitions with one private COW page; 2: after a further NOACCESS and RX
 * round trip (fx-hostred2). */
void w32_kernel_model_check_raw_image(uint32_t base, uint32_t bytes, uint32_t phase) {
    static unsigned phase_ptes, phase_binds;
    const bool private_page = phase != 0;
    struct w32_view *v = view_at(model_process->memory, base);
    CHECK(v && v->image && v->cow && v->base == base && v->bytes == bytes);
    struct section_data *s = v->section->u.section;
    CHECK(!v->active && !v->busy && !model_process->memory->pins);
    for (unsigned i = 0; i < bytes / PAGE_SIZE; i++) {
        uint32_t va = base + i * PAGE_SIZE;
        const struct ua_extent *e = ua_find(model_process->memory, va);
        uint32_t *entry = pte(model_process->memory, va, false);
        CHECK(s->pages[i] && entry && (*entry & (PTE_P | PTE_OWN | PTE_U)) ==
                                             (PTE_P | PTE_OWN | PTE_U));
        CHECK(!(*entry & PTE_W));
        CHECK(e && e->w32_protect == (i ? W32_PAGE_EXECUTE_READ : W32_PAGE_READONLY));
        if (i == 1 && private_page) {
            CHECK(!(*entry & PTE_SHARED) && (*entry & ~4095u) != s->pages[i]);
            CHECK(*(uint8_t *)P2V(*entry & ~4095u) == 0x5a);
        } else {
            CHECK((*entry & (PTE_SHARED | PTE_NEW)) == (PTE_SHARED | PTE_NEW));
            CHECK((*entry & ~4095u) == s->pages[i]);
        }
        if (i) CHECK(!*(uint8_t *)P2V(s->pages[i]));
    }
    const unsigned ptes = protected_ptes - phase_ptes, binds = protected_binds - phase_binds;
    phase_ptes = protected_ptes;
    phase_binds = protected_binds;
    printf("%s pages=%u pte_updates=%u binds=%u max_ptes=%u max_binds=%u phase_ptes=%u phase_binds=%u\n",
           phase == 2 ? "RAW_NOACCESS" : private_page ? "RAW_COW" : "RAW_PROTECT", bytes / PAGE_SIZE,
           protected_ptes, protected_binds, max_ptes, max_binds, ptes, binds);
    /* The syscall's output record can add one PTE update after the last
     * 16-image-page slice. Count that fixed transport cost in the bound. */
    CHECK(max_ptes <= 17 && max_binds <= 16);
    /* fx-hostred2: since fx-hlperf4 (e251197f8) set_pte publishes only an
     * entry whose bits change (Intel SDM vol. 3A 4.10.4: an unchanged entry
     * needs no invalidation); before, every protection run rewrote all 2049
     * entries and this fixture counted 4104 and 16399 such rewrites. A shared
     * COW entry is never writable and i686 has no execute bit, so the load's
     * protection runs and the RW, R and RX transitions keep every shared
     * entry bit for bit; the one publication of phase 1 is the private page
     * losing its write permission. The NOACCESS and RX round trip changes
     * every section entry twice: that phase carries the original lower bound,
     * so the 17-update slice bound above is measured on real PTE work. */
    if (phase == 0)
        CHECK(!ptes);
    else if (phase == 1)
        CHECK(ptes == 1);
    else
        CHECK(ptes >= 2 * (bytes / PAGE_SIZE - 1));
    if (private_page) {
        CHECK(w32_accounts.cow_credits == bytes / PAGE_SIZE - 2);
        CHECK(protected_binds >= bytes / PAGE_SIZE);
    } else CHECK(!w32_accounts.cow_credits);
}
void w32_kernel_model_init(const char *root, uint32_t *pid, uint32_t *tid) {
    ram = calloc(HOST_PAGES, PAGE_SIZE);
    CHECK(ram);
    g_current = &controller;
    controller.state = T_RUNNING;
    proc_init();
    CHECK(!proc_prepare(proc_supervisor(), &model_process));
    model_process->personality = PROC_WIN32;
    model_process->memory->win32 = true;
    CHECK(!w32_process_init(model_process));
    CHECK(!proc_thread_prepare(model_process, 0x400000, 0, 0, 0, 0, 0, true, &model_thread));
    model_process->state = PROC_LIVE;
    model_process->published = true;
    g_current = model_thread->task;
    g_current->state = T_RUNNING;
    /* Keep transport storage away from both ends of the app arena: loader
     * allocations use top-down placement; dialogs tests exercise that edge. */
    struct ciuki_w32_vm a = {.address = 0x60000000,
                             .bytes = 4096,
                             .flags = W32_MEM_RESERVE | W32_MEM_COMMIT,
                             .protect = W32_PAGE_READWRITE};
    CHECK(!w32_vm_alloc(model_process->memory, &a));
    record_va = a.address;
    static const struct ciuki_file_ops ops = {.open = disk_open};
    proc_set_file_ops(&ops);
    /* fx-dllcache: the real ntdll loader through W32_LDR_HEADERS and
     * W32_LDR_IMAGE|W32_LDR_CACHED (the modelled key provider of
     * kernel_core_test.c over these disk files). */
    model_keys = getenv("W32_MODEL_IMAGE_CACHE") != 0;
    CHECK(strlen(root) < sizeof(model_root));
    strcpy(model_root, root);
    *pid = model_process->pid;
    *tid = model_thread->tid;
    sync_from_kernel();
}
/* fx-commitwait round 2: the harness's commit model (kernel_core_test.c) for
 * the SDK loader suite: section admissions (MM_USER_SHARED: image sections
 * and their relocated copies) are refused beyond `headroom` pages unless the
 * modelled pagefile grows (by up to `growable` pages); a negative headroom
 * lifts the limit. Returns the growths so far. */
unsigned w32_kernel_model_commit_sections(long long headroom, long long growable) {
    unsigned growths = commit_growths;
    if (headroom < 0) {
        commit_limit = -1; commit_owner = -1; commit_swap = commit_growable = 0;
        return growths;
    }
    commit_owner = MM_USER_SHARED;
    commit_limit = commit_total() + headroom;
    commit_swap = 0;
    commit_growable = growable;
    return growths;
}
/* fx-is5win16b: the Win16 launch below moves the model into the spawned
 * host process; its launcher is discarded with it at the end. */
static struct process *model_launcher;
void w32_kernel_model_finish(void) {
    sync_to_kernel();
    printf("FILE_IO opens=%u reads=%u bytes=%llu\n",startup_opens,startup_reads,(unsigned long long)startup_bytes);
    printf("KERNEL_MODEL peak_pages=%u peak_bytes=%u cow_credits=%u loader_calls=%u vm_calls=%u "
           "protect_calls=%u word_calls=%u\n",
           peak_pages, peak_pages * PAGE_SIZE, peak_cow, operations[W32_LOADER],
           operations[W32_VM_ALLOC], operations[W32_VM_PROTECT], operations[W32_WORD]);
    g_current = &controller;
    proc_discard(model_process);
    if (model_launcher) { proc_discard(model_launcher); model_launcher = 0; }
    if (model_keys) {
        printf("IMAGE_CACHE hits=%u misses=%u relocations=%u variants=%u entries=%u\n", image_cache_stats.hits,
               image_cache_stats.misses, image_cache_stats.relocations, image_cache_stats.variants, image_cache_valid());
        w32_image_cache_flush();
        CHECK(!image_cache_valid());
        model_keys = false;
    }
    for (unsigned i = 0; i < mirror_count; i++)
        CHECK(!munmap((void *)(uintptr_t)mirrors[i], PAGE_SIZE));
    mirror_count = 0;
    proc_set_file_ops(0);
    CHECK(!pages_used && !w32_accounts.objects && !w32_accounts.handles && !w32_accounts.views &&
          !w32_accounts.cow_credits);
    free(ram);
    puts("KERNEL_MODEL teardown PASS");
}

static uint32_t scheduled_word;
static void release_model_word(void) {
    uint32_t zero = 0;
    CHECK(!ua_write(model_process->memory, scheduled_word, &zero, 4));
    CHECK(proc_wake_word(scheduled_word, 1) == 1);
    on_schedule = 0;
}
void w32_kernel_model_release_word(uint32_t address) {
    scheduled_word = address;
    on_schedule = release_model_word;
}

void w32_kernel_model_spawn_test(void){
    struct ciuki_w32_vm scratch={.bytes=4096,.flags=W32_MEM_RESERVE|W32_MEM_COMMIT,.protect=W32_PAGE_READWRITE};
    CHECK(!w32_vm_alloc(model_process->memory,&scratch));
    CHECK(!ua_write(model_process->memory,scratch.address,"/console",9));
    CHECK(!ua_write(model_process->memory,scratch.address+256,"console.exe /unchanged",23));
    CHECK(!ua_write(model_process->memory,scratch.address+512,"A=B\0\0",5));
    struct ciuki_w32_startup startup={.x=7,.width=640,.flags=1,.show=3,.title=scratch.address+1024};
    CHECK(!ua_write(model_process->memory,scratch.address+768,&startup,sizeof(startup)));
    CHECK(!ua_write(model_process->memory,scratch.address+1024,"Fixture title",14));
    struct ciuki_w32_spawn_args a={.image=scratch.address,.command=scratch.address+256,.environment=scratch.address+512,.environment_bytes=5,.flags=4|0x80,.startup=scratch.address+768};
    CHECK(!w32_process_call(model_thread,&a));
    CHECK(!a.error&&a.process_handle&&a.thread_handle&&a.pid&&a.tid);
    struct process *child=proc_find(a.pid);CHECK(child&&child->published&&child->personality==PROC_WIN32);
    struct proc_thread *main=proc_thread_find(child,a.tid);CHECK(main&&main->w32->suspend==1);
    CHECK(child->w32->priority_class==0x80&&main->task->base_priority==proc_priority_win32(0x80,0,false));
    struct ciuki_w32_context_args resume={.action=W32_CTX_RESUME,.thread=a.thread_handle};
    CHECK(!w32_context_call(model_thread,&resume)&&!resume.error&&resume.result==1&&!main->w32->suspend);
    struct ciuki_w32_context_args remote_context={.action=W32_CTX_GET,.thread=a.thread_handle};
    CHECK(!w32_context_call(model_thread,&remote_context)&&remote_context.error==6);
    struct ciuki_w32_system_args terminate={.action=W32_S_TERMINATE_THREAD,.handle=a.thread_handle,.value=0xfeed};
    CHECK(!w32_system_call(model_thread,&terminate)&&!terminate.error&&!terminate.result&&main->w32->terminate_requested&&main->w32->terminate_code==0xfeed);
    uint32_t parameters=0;
    struct ciuki_w32_parameters_v3 v;
    CHECK(!ua_read(child->memory,&parameters,child->w32_peb+0x10,4));
    CHECK(!ua_read(child->memory,&v,parameters,sizeof(v)));
    CHECK(v.inherited.core.version==3&&v.inherited.core.size==sizeof(v));
    CHECK(v.startup.x==7&&v.startup.width==640&&v.startup.show==3&&v.startup.flags==1);
    char title[14];CHECK(!ua_read(child->memory,title,v.startup.title,sizeof(title))&&!strcmp(title,"Fixture title"));
    CHECK(!w32_handle_close(model_process,a.process_handle)&&!w32_handle_close(model_process,a.thread_handle));
    proc_discard(child);
    startup.title=0xdeadc000;
    CHECK(!ua_write(model_process->memory,scratch.address+768,&startup,sizeof(startup)));
    a=(struct ciuki_w32_spawn_args){.image=scratch.address,.command=scratch.address+256,.environment=scratch.address+512,.environment_bytes=5,.startup=scratch.address+768};
    CHECK(!w32_process_call(model_thread,&a)&&a.error==998&&!a.pid&&!a.process_handle&&!a.thread_handle);
    a=(struct ciuki_w32_spawn_args){.image=scratch.address,.command=scratch.address+256,.environment=scratch.address+512,.environment_bytes=5,.flags=0x100};
    CHECK(!w32_process_call(model_thread,&a)&&!a.error&&a.pid);
    child=proc_find(a.pid);CHECK(child&&child->w32->priority_class==0x80);
    main=proc_thread_find(child,a.tid);CHECK(main&&main->task->base_priority==proc_priority_win32(0x80,0,false));
    struct ciuki_w32_system_args priority={.action=W32_S_PROCESS_PRIORITY,.handle=a.process_handle,.value=0x100};
    CHECK(!w32_system_call(model_thread,&priority)&&!priority.error&&child->w32->priority_class==0x80);
    CHECK(!w32_handle_close(model_process,a.process_handle)&&!w32_handle_close(model_process,a.thread_handle));proc_discard(child);
    a=(struct ciuki_w32_spawn_args){.flags=0x20|0x40};
    CHECK(!w32_process_call(model_thread,&a)&&a.error==87&&!a.pid);
    CHECK(!ua_write(model_process->memory,scratch.address,"/not-present.exe",17));
    a=(struct ciuki_w32_spawn_args){.image=scratch.address,.command=scratch.address+256,.environment=scratch.address+512,.environment_bytes=5};
    CHECK(!w32_process_call(model_thread,&a)&&a.error==2&&!a.pid&&!a.process_handle&&!a.thread_handle);
    CHECK(!ua_write(model_process->memory,scratch.address,"/access-denied.exe",19));
    a=(struct ciuki_w32_spawn_args){.image=scratch.address,.command=scratch.address+256,.environment=scratch.address+512,.environment_bytes=5};
    CHECK(!w32_process_call(model_thread,&a)&&a.error==5&&!a.pid&&!a.process_handle&&!a.thread_handle);
    struct ciuki_w32_vm release={.address=scratch.address,.flags=W32_MEM_RELEASE};CHECK(!w32_vm_free(model_process->memory,&release));
    sync_from_kernel();puts("PASS kernel32 kernel CreateProcess search suspended handles rollback");
}

static struct process *race_process;
static void close_during_allocation(void){race_process->w32->closing=true;}
static void exit_during_spawn(void){
    on_preempt_point=0;model_process->state=PROC_STOPPING;model_process->w32->closing=true;
}
void w32_kernel_model_spawn_edges(void){
    struct ciuki_w32_vm scratch={.bytes=4096,.flags=W32_MEM_RESERVE|W32_MEM_COMMIT,.protect=W32_PAGE_READWRITE};
    CHECK(!w32_vm_alloc(model_process->memory,&scratch));
    CHECK(!ua_write(model_process->memory,scratch.address,"target",7));
    CHECK(!ua_write(model_process->memory,scratch.address+256,"target /verbatim",17));
    const char env[]="PATH=C:\\TOOLS\0A=B\0\0";
    CHECK(!ua_write(model_process->memory,scratch.address+512,env,sizeof(env)));
    strcpy(model_process->w32_source_name,"C:\\EXE\\caller.exe");
    for(int choice=0;choice<5;choice++){
        search_choice=choice;search_seen=0;observing_search=true;
        struct ciuki_w32_spawn_args a={.image=scratch.address,.command=scratch.address+256,.environment=scratch.address+512,.environment_bytes=sizeof(env)};
        CHECK(!w32_process_call(model_thread,&a)&&!a.error&&a.pid&&search_seen==(unsigned)choice+1);
        observing_search=false;struct process *child=proc_find(a.pid);CHECK(child&&child->published);
        CHECK(!w32_handle_close(model_process,a.process_handle)&&!w32_handle_close(model_process,a.thread_handle));proc_discard(child);
    }
    search_choice=-2;search_seen=0;observing_search=true;
    struct ciuki_w32_spawn_args a={.image=scratch.address,.command=scratch.address+256,.environment=scratch.address+512,.environment_bytes=sizeof(env)};
    CHECK(!w32_process_call(model_thread,&a)&&a.error==5&&!a.pid&&search_seen==1);observing_search=false;
    CHECK(!ua_write(model_process->memory,scratch.address,"/native-child.exe",18));
    a=(struct ciuki_w32_spawn_args){.image=scratch.address,.command=scratch.address+256,.environment=scratch.address+512,.environment_bytes=sizeof(env),.flags=4};
    CHECK(!w32_process_call(model_thread,&a)&&a.error==120&&!a.pid);
    CHECK(!ua_write(model_process->memory,scratch.address,"/console.exe",13));
    /* fx-updateux: the first load of an image name adds one entry to the caller's update-holder
     * list (proc_update_image_used), kept until the process exits by design. Take the baseline
     * after that first open so only a rollback leak moves it (fx-redfix2). */
    a=(struct ciuki_w32_spawn_args){.image=scratch.address,.command=scratch.address+256,.environment=scratch.address+512,.environment_bytes=sizeof(env)};
    CHECK(!w32_process_call(model_thread,&a)&&!a.error&&a.pid);
    {struct process *warm=proc_find(a.pid);CHECK(warm);CHECK(!w32_handle_close(model_process,a.process_handle)&&!w32_handle_close(model_process,a.thread_handle));proc_discard(warm);}
    unsigned pages=pages_used,objects=w32_accounts.objects,handles=w32_accounts.handles,blocks=heap_blocks,failures=0;
    for(int fail=0;fail<100;fail++){
        a=(struct ciuki_w32_spawn_args){.image=scratch.address,.command=scratch.address+256,.environment=scratch.address+512,.environment_bytes=sizeof(env)};
        alloc_fail=fail;CHECK(!w32_process_call(model_thread,&a));alloc_fail=-1;
        if(!a.error){struct process *child=proc_find(a.pid);CHECK(child);CHECK(!w32_handle_close(model_process,a.process_handle)&&!w32_handle_close(model_process,a.thread_handle));proc_discard(child);}
        else {failures++;CHECK(!a.pid&&!a.process_handle&&!a.thread_handle);}
        CHECK(pages_used==pages&&w32_accounts.objects==objects&&w32_accounts.handles==handles&&heap_blocks==blocks);
    }
    CHECK(failures>20);
    on_preempt_point=exit_during_spawn;
    a=(struct ciuki_w32_spawn_args){.image=scratch.address,.command=scratch.address+256,.environment=scratch.address+512,.environment_bytes=sizeof(env)};
    CHECK(!w32_process_call(model_thread,&a)&&a.error&&!a.pid&&!a.process_handle&&!a.thread_handle&&!on_preempt_point);
    model_process->state=PROC_LIVE;model_process->w32->closing=false;
    CHECK(pages_used==pages&&w32_accounts.objects==objects&&w32_accounts.handles==handles&&heap_blocks==blocks);
    CHECK(!proc_prepare(model_process,&race_process)&&!w32_process_init(race_process));
    struct w32_object *event=w32_object_new(W32_OBJ_EVENT);CHECK(event);uint32_t handle=0xfeed;
    w32_allocation_hook=close_during_allocation;
    CHECK(w32_handle_install(race_process,event,~0u,false,&handle)==5&&handle==0xfeed&&!race_process->w32->handles&&!w32_allocation_hook);
    w32_release(event);proc_discard(race_process);race_process=0;
    CHECK(pages_used==pages&&w32_accounts.objects==objects&&w32_accounts.handles==handles&&heap_blocks==blocks);
    struct ciuki_w32_vm release={.address=scratch.address,.flags=W32_MEM_RELEASE};CHECK(!w32_vm_free(model_process->memory,&release));
    sync_from_kernel();printf("PASS kernel32 search precedence=5 access-denied stop ELF suspension=120 spawn failures=%u handle/exit races rollback\n",failures);
}

/* fx-is5win16b: a Windows NE launched through the real CreateProcess
 * transaction (W32_PROCESS -> process.c -> w32_spawn) by a process outside
 * any Win16 group. The model then continues as the spawned Win16 host, so
 * the caller runs the real ntdll start (w32_ciuki_start) over that
 * process's own retained source, seed views and W32_LOADER, the way
 * CiukiProcessStart does on the real kernel. */
void w32_kernel_model_win16_launch(const char *image, const char *command, char *image_path,
                                   unsigned path_cap, char *command_line, unsigned command_cap,
                                   uint32_t *pid, uint32_t *tid, uint32_t *host_image) {
    struct ciuki_w32_vm scratch={.bytes=4096,.flags=W32_MEM_RESERVE|W32_MEM_COMMIT,.protect=W32_PAGE_READWRITE};
    CHECK(!w32_vm_alloc(model_process->memory,&scratch));
    CHECK(strlen(image)<256 && strlen(command)<256);
    CHECK(!ua_write(model_process->memory,scratch.address,image,(uint32_t)strlen(image)+1));
    CHECK(!ua_write(model_process->memory,scratch.address+256,command,(uint32_t)strlen(command)+1));
    CHECK(!ua_write(model_process->memory,scratch.address+512,"A=B\0\0",5));
    struct ciuki_w32_spawn_args a={.image=scratch.address,.command=scratch.address+256,
        .environment=scratch.address+512,.environment_bytes=5};
    CHECK(!w32_process_call(model_thread,&a));
    if(a.error){printf("REFUSE win16-launch error=%u\n",a.error);exit(1);}
    struct process *child=proc_find(a.pid);
    CHECK(child && child->published && child->personality==PROC_WIN32 && w32_win16_host(child));
    CHECK(!w32_handle_close(model_process,a.process_handle)&&!w32_handle_close(model_process,a.thread_handle));
    struct ciuki_w32_vm release={.address=scratch.address,.flags=W32_MEM_RELEASE};
    CHECK(!w32_vm_free(model_process->memory,&release));
    /* Mirrors belong to one address space: drop the launcher's first. */
    sync_to_kernel();
    for (unsigned i = 0; i < mirror_count; i++)
        CHECK(!munmap((void *)(uintptr_t)mirrors[i], PAGE_SIZE));
    mirror_count = 0;
    model_launcher = model_process;
    model_process = child;
    model_thread = proc_thread_find(child, a.tid);
    CHECK(model_thread);
    g_current = model_thread->task;
    g_current->state = T_RUNNING;
    struct ciuki_w32_vm transport = {.address = 0x60000000, .bytes = 4096,
                                     .flags = W32_MEM_RESERVE | W32_MEM_COMMIT, .protect = W32_PAGE_READWRITE};
    CHECK(!w32_vm_alloc(child->memory, &transport));
    record_va = transport.address;
    uint32_t parameters=0;struct ciuki_w32_parameters core;
    CHECK(!ua_read(child->memory,&parameters,child->w32_peb+0x10,4));
    CHECK(!ua_read(child->memory,&core,parameters,sizeof(core)));
    for(unsigned i=0;;i++){CHECK(i<path_cap&&!ua_read(child->memory,image_path+i,core.image_path+i,1));if(!image_path[i])break;}
    for(unsigned i=0;;i++){CHECK(i<command_cap&&!ua_read(child->memory,command_line+i,core.command_line+i,1));if(!command_line[i])break;}
    *pid=child->pid;*tid=model_thread->tid;*host_image=child->w32_image;
    printf("WIN16_LAUNCH pid=%u image=%s host_image=%08x source_bytes=%u\n",child->pid,image_path,child->w32_image,child->w32_source_bytes);
    sync_from_kernel();
}
/* The bootstrap a Win16 host starts (main.c is5_fallback): the record
 * kernel32 CreateProcessA sends, from the host's thread. The child is a
 * member of the host's group, never its host, never attached. */
void w32_kernel_model_win16_child(const char *image, const char *command) {
    struct ciuki_w32_vm scratch={.bytes=4096,.flags=W32_MEM_RESERVE|W32_MEM_COMMIT,.protect=W32_PAGE_READWRITE};
    CHECK(!w32_vm_alloc(model_process->memory,&scratch));
    CHECK(strlen(image)<256 && strlen(command)<1024);
    CHECK(!ua_write(model_process->memory,scratch.address,image,(uint32_t)strlen(image)+1));
    CHECK(!ua_write(model_process->memory,scratch.address+256,command,(uint32_t)strlen(command)+1));
    CHECK(!ua_write(model_process->memory,scratch.address+2048,"A=B\0\0",5));
    struct ciuki_w32_spawn_args a={.image=scratch.address,.command=scratch.address+256,
        .environment=scratch.address+2048,.environment_bytes=5};
    CHECK(!w32_process_call(model_thread,&a));
    if(a.error){printf("REFUSE is5-fallback spawn error=%u\n",a.error);exit(1);}
    struct process *child=proc_find(a.pid);
    CHECK(child && child->published && child->personality==PROC_WIN32);
    CHECK(child->ppid==model_process->pid && w32_win16_member(child) && !w32_win16_host(child));
    CHECK(child->w32->w16_group==model_process->w32->w16_group && !child->w32->w16_attached);
    printf("WIN16_CHILD pid=%u image=%s member=1 host=0\n",child->pid,child->w32_source_name);
    CHECK(!w32_handle_close(model_process,a.process_handle)&&!w32_handle_close(model_process,a.thread_handle));
    proc_discard(child);
    struct ciuki_w32_vm release={.address=scratch.address,.flags=W32_MEM_RELEASE};
    CHECK(!w32_vm_free(model_process->memory,&release));
    sync_from_kernel();
}
