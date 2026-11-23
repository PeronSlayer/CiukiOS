/* fx-bigfolders item 8: FindFirstFile/FindNextFile/FindClose over a
 * 50,000-entry FAT32 folder on the production Win32 find service
 * (src/kernel/proc/win32/files.c W32_F_FIRST/W32_F_NEXT over vfs.c/fat.c),
 * which kernel32's FindFirstFileA/W and FindNextFileA/W relay one call per
 * entry (sdk/win32/kernel32/files.c, wide.c) and which Wine 10.0 shell32's
 * CreateFolderEnumList (the common dialog's IShellFolder::EnumObjects) loops
 * over until ERROR_NO_MORE_FILES. Every entry is returned exactly once, with
 * its long name, alias and hidden attribute; "." and ".." are reported as on
 * Windows' FAT; the search ends with ERROR_NO_MORE_FILES (18); FindClose frees
 * the find object. Cost per FindNextFile: FAT link decodes are bounded by a
 * constant (a retained directory position), not by the entry's distance from
 * the start of the directory.
 * SPDX-License-Identifier: GPL-2.0-only */
#define CHAINCACHE_PATHS
#include "../win32/kernel32_files.c"
#include <time.h>
static uint64_t chain_steps, dir_reads;
void fs_host_work(enum fs_work_kind kind, bool logical, unsigned units) {
    (void)logical;
    if (kind == FS_WORK_CHAIN) chain_steps += units;
    else if (kind == FS_WORK_DIR_READ) dir_reads += units;
}
static double now_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}
static unsigned entries, directory_clusters, long_every;
static bool baseline;
static uint8_t *seen;
static struct ciuki_w32_file_args find_call(unsigned action, uint32_t handle) {
    struct ciuki_w32_file_args a = {.action = action, .handle = handle, .path = action == W32_F_FIRST ? USER : 0,
                                    .buffer = USER2, .bytes = sizeof(struct ciuki_w32_file_info)};
    CHECK(!w32_file_call(client_thread, &a));
    return a;
}
/* Name -> entry index; checks the alias and hidden attribute of each. */
static void account(const struct ciuki_w32_file_info *info, unsigned *dots, unsigned *found) {
    unsigned i; char expect[64]; int used = 0;
    if (!strcmp(info->name, ".") || !strcmp(info->name, "..")) {
        CHECK(info->attributes & 0x10); (*dots)++; return;
    }
    if (sscanf(info->name, "Long name %5u.txt%n", &i, &used) == 1 && !info->name[used]) {
        CHECK(i < entries && long_every && i % long_every == 0);
        snprintf(expect, sizeof(expect), "L%07u.TXT", i); CHECK(!strcmp(info->alias, expect));
    } else {
        CHECK(sscanf(info->name, "F%7u.DAT%n", &i, &used) == 1 && !info->name[used]);
        CHECK(i < entries && (!long_every || i % long_every) && !strcmp(info->alias, info->name));
    }
    CHECK(!(info->attributes & 0x10) && !!(info->attributes & 2) == (i % 97 == 0));
    CHECK(!seen[i]); seen[i] = 1; (*found)++;
}
static void list_folder(const char *pattern, const char *label) {
    memset(seen, 0, entries);
    unsigned dots = 0, found = 0, calls = 1, before = core_allocations;
    uint64_t worst = 0;
    put_path(USER, pattern);
    chain_steps = dir_reads = 0;
    double start = now_ms();
    struct ciuki_w32_file_args a = find_call(W32_F_FIRST, 0);
    CHECK(!a.error && a.result);
    uint32_t h = a.result;
    struct ciuki_w32_file_info info;
    CHECK(!ua_read(client->memory, &info, USER2, sizeof(info)));
    account(&info, &dots, &found);
    for (;;) {
        uint64_t steps = chain_steps;
        a = find_call(W32_F_NEXT, h); calls++;
        if (chain_steps - steps > worst) worst = chain_steps - steps;
        if (a.error) break;
        CHECK(!ua_read(client->memory, &info, USER2, sizeof(info)));
        account(&info, &dots, &found);
    }
    double elapsed = now_ms() - start;
    /* FindNextFile's documented end of a search: ERROR_NO_MORE_FILES, and
     * it stays there. */
    CHECK(a.error == 18);
    CHECK(find_call(W32_F_NEXT, h).error == 18);
    printf("W32BIGFIND %s entries=%u dots=%u calls=%u elapsed_ms=%.1f per_call_us=%.2f "
           "fat_link_decodes=%llu worst_call_decodes=%llu directory_slot_reads=%llu directory_clusters=%u\n",
           label, found, dots, calls, elapsed, elapsed * 1000.0 / calls, (unsigned long long)chain_steps,
           (unsigned long long)worst, (unsigned long long)dir_reads, directory_clusters);
    CHECK(found == entries && dots == 2);
    for (unsigned i = 0; i < entries; i++) CHECK(seen[i]);
    /* FindClose (= CloseHandle on the find handle) frees the find object and
     * its search state: nothing retained per entry. */
    CHECK(core_allocations > before);
    close_handle(h);
    CHECK(core_allocations == before);
    CHECK(find_call(W32_F_NEXT, h).error == 6);
    if (!baseline) {
        /* A walk from the start per call costs about entries*clusters/2
         * decodes; the retained position about one per directory cluster. */
        CHECK(worst <= 2);
        CHECK(chain_steps <= 2ull * directory_clusters + 16);
    }
}
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    CHECK(argc == 5 || (argc == 6 && !strcmp(argv[5], "--baseline")));
    entries = (unsigned)strtoul(argv[2], 0, 10); directory_clusters = (unsigned)strtoul(argv[3], 0, 10);
    long_every = (unsigned)strtoul(argv[4], 0, 10); baseline = argc == 6;
    CHECK(entries && directory_clusters && (seen = calloc(entries, 1)));
    ram = calloc(HOST_PAGES, PAGE_SIZE); CHECK(ram); controller.state = T_RUNNING; g_current = &controller; proc_init();
    CHECK(!fake_open(&disk[0], argv[1])); CHECK(!cache_init(&cache, 8u * 1024u * 1024u)); vfs_init(&vfs);
    CHECK(!fat_mount(&volumes[0], &cache, &disk[0].dev, 0, disk[0].dev.capacity, true) && volumes[0].type == 32);
    CHECK(!vfs_attach(&vfs, 2, &volumes[0]) && !files_attach(&vfs, &space));
    client_thread = make_process(proc_supervisor(), &client); g_current = client_thread->task; g_current->state = T_RUNNING;
    static struct w32_process state; client->w32 = &state;
    client->cwd = space->root; px_retain(client->cwd); client->cwd_retain = px_retain; client->cwd_release = px_release;
    struct vfs_request request = {.deadline = UINT64_MAX, .now = win32_file_now, .pause = win32_file_pause,
                                  .site = "win32", .operation = "find"};
    struct fs_request_scope scope; fs_request_enter(&scope, &request);
    /* Wine's CreateFolderEnumList appends "*"; Win32 programs also use "*.*". */
    list_folder("C:\\BIG\\*", "pattern=* cold");
    list_folder("C:\\BIG\\*.*", "pattern=*.* warm");
    /* A filtered search walks the same directory and returns only matches;
     * none at all is FindFirstFile's ERROR_FILE_NOT_FOUND. */
    put_path(USER, "C:\\BIG\\*.txt");
    chain_steps = 0;
    struct ciuki_w32_file_args a = find_call(W32_F_FIRST, 0);
    unsigned long_names = 0;
    if (long_every) {
        CHECK(!a.error && a.result);
        uint32_t h = a.result; long_names = 1;
        while (!(a = find_call(W32_F_NEXT, h)).error) long_names++;
        CHECK(a.error == 18 && long_names == (entries + long_every - 1) / long_every);
        close_handle(h);
    } else CHECK(a.error == 2 && !a.result && core_allocations == 0);
    printf("W32BIGFIND pattern=*.txt matches=%u fat_link_decodes=%llu\n", long_names, (unsigned long long)chain_steps);
    if (!baseline) CHECK(chain_steps <= 2ull * directory_clusters + 16);
    fs_request_leave(&scope);
    client->w32 = 0; CHECK(!core_allocations); all_closed(); stop_collect(client);
    CHECK(!vfs_detach(&vfs, 2)); vfs_destroy(&vfs); cache_destroy(&cache); fake_close(&disk[0]);
    CHECK(!pages_used); free(ram); free(seen);
    puts("PASS fx-bigfolders Win32 FindFirstFile/FindNextFile/FindClose list a 50,000-entry folder completely");
    return 0;
}
