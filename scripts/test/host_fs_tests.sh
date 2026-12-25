#!/usr/bin/env bash
# Host-only production FAT/VFS qualification; no boot image or QEMU.
set -euo pipefail
cd "$(dirname "$0")/../.."
source tests/host/runner.sh
mkdir -p build/host/fs
exec 9>build/host/fs/test.lock
flock -n 9 || { echo 'Another host filesystem test is running' >&2; exit 1; }
export TMPDIR="$PWD/build/host/fs"
export PYTHONDONTWRITEBYTECODE=1
export ASAN_OPTIONS="detect_leaks=0:halt_on_error=1"
export UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1"
# LSan needs ptrace, unavailable in the implementer's sandbox. ASan and UBSan
# are mandatory; leak detection is explicitly not claimed by this runner.
printf '%s\n' 'SANITIZERS ASan=on UBSan=on LSan=off (sandbox ptrace restriction)'
missing=0
for tool in clang ar python3 mkfs.fat fsck.fat mcopy mmd mdir mtype mdel nm nasm; do
    if ! command -v "$tool" >/dev/null; then printf 'MISSING TOOL: %s\n' "$tool"; missing=1; fi
done
# The full and focused runs use the identical production storage group.
group_w32alias() {
# fx-instwin32: MoveFile of ~GLHnnnn.TMP to a long name (the Wise installer's
# pattern, Python 2.2's Doc\lib) reads a constant number of directory passes;
# the 8.3 aliases are the same lowest free numeric tails.
python3 -B tests/host/fs/w32alias.py "$@"
}
if [[ ${1:-} == --vcache-regressions ]]; then
    ((missing == 0)) || exit 1
    python3 -B tests/host/fs/vcache_regressions.py "${@:2}"
    exit
fi
run_vcache_tests() {
    python3 -B tests/host/fs/fixtures.py
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror -Wno-macro-redefined \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c \
        src/kernel/fs/cache.c src/kernel/fs/partition.c src/kernel/fs/path.c src/kernel/fs/fat.c \
        src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c src/kernel/fs/scandisk.c \
        tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_vcache.c -o build/host/fs/test_vcache
    build/host/fs/test_vcache build/host/fs/fat12.img build/host/fs/fat16.img build/host/fs/fat32.img
}
if [[ ${1:-} == --vcache || ${1:-} == --vcache-core ]]; then
    ((missing == 0)) || exit 1
    host_run_group vcache run_vcache_tests
    if [[ $1 == --vcache-core ]]; then host_summary filesystem-vcache; exit; fi
    host_run_group vcache-wise-enabled python3 -B tests/host/fs/w32alias.py
    host_run_group vcache-wise-disabled python3 -B tests/host/fs/w32alias.py --write-through
    host_summary filesystem-vcache
    exit
fi
if [[ ${1:-} == --w32alias ]]; then
    ((missing == 0)) || exit 1
    host_run_group w32alias group_w32alias
    host_summary filesystem-w32alias
    exit
fi
group_isoalias() {
    python3 -B tests/host/fs/isoalias.py "$@"
}
if [[ ${1:-} == --isoalias ]]; then
    ((missing == 0)) || exit 1
    host_run_group isoalias group_isoalias "${@:2}"
    host_summary filesystem-isoalias
    exit
fi
group_fatalias() {
    python3 -B tests/host/fs/fatalias.py
}
group_cfgloss() {
# fx-cfgloss: Half-Life's config.cfg rewrite across three boots (Win32
# CREATE_ALWAYS/TRUNCATE_EXISTING, DOS device names such as nul:, the legacy
# VFS create/truncate), each boot ending with commit and detach.
python3 -B tests/host/fs/cfgloss.py
}
if [[ ${1:-} == --cfgloss ]]; then
    ((missing == 0)) || exit 1
    host_run_group cfgloss group_cfgloss
    host_summary filesystem-cfgloss
    exit
fi
if [[ ${1:-} == --fatalias ]]; then
    ((missing == 0)) || exit 1
    host_run_group fatalias group_fatalias
    host_summary filesystem-fatalias
    exit
fi
group_storage() {
clang -DFS_HOST -DIS5HL_MEDIA_TEST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs -Isrc/kernel/include \
    src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c src/kernel/fs/ntfs_fs.c src/kernel/fs/ntfs_ro.c src/kernel/fs/mount.c \
    src/kernel/fs/cdview.c src/kernel/core/bootlog.c src/kernel/drivers/blkpart.c src/kernel/probes/fat_probes.c \
    src/kernel/lib/sha256.c src/kernel/lib/fmt.c tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_storage.c \
    -o build/host/fs/test_storage
cp --sparse=always build/host/fs/fat32.img build/host/fs/storage-work.img
build/host/fs/test_storage build/host/fs/storage-work.img build/host/fs/fat12.img build/host/fs/fat16.img
fsck.fat -n build/host/fs/storage-work.img
rm build/host/fs/storage-work.img
}
group_shutdown_layout() {
    python3 -B tests/host/test_shutdown_layout.py
}
if [[ ${1:-} == --shutdown-layout ]]; then
    ((missing == 0)) || exit 1
    host_run_group shutdown-layout group_shutdown_layout
    host_summary filesystem-shutdown-layout
    exit
fi
if [[ ${1:-} == --storage ]]; then
    ((missing == 0)) || exit 1
    python3 tests/host/fs/fixtures.py
    host_run_group storage group_storage
    host_summary filesystem-storage
    exit
fi
if [[ ${1:-} == --hlfix ]]; then
    ((missing == 0)) || exit 1
    host_run_group hlfix python3 -B tests/host/fs/is5hl.py "$2"
    host_summary filesystem-hlfix
    exit
fi
group_cache_reservation() {
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
        src/kernel/drivers/blkpart.c src/kernel/fs/partition.c tests/host/fs/test_cache_reservation.c -o build/host/fs/test_cache_reservation
    build/host/fs/test_cache_reservation
    rm build/host/fs/test_cache_reservation
}
if [[ ${1:-} == --cache-reservation ]]; then
    ((missing == 0)) || exit 1
    host_run_group cache-reservation group_cache_reservation
    host_summary filesystem-cache-reservation
    exit
fi
# fx-q3stab: description slots change free <-> live under identity_lock; the
# identity walk of a write (storage writer, namespace released) never
# dereferences a live slot without a node (trial d44cde08 panic), a release
# never underflows, an open owns its description until it completes.
group_description_slots() {
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
        src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c \
        tests/host/fs/test_description_slots.c -o build/host/fs/test_description_slots
    build/host/fs/test_description_slots
    rm build/host/fs/test_description_slots
}
if [[ ${1:-} == --description-slots ]]; then
    ((missing == 0)) || exit 1
    host_run_group description-slots group_description_slots
    host_summary filesystem-description-slots
    exit
fi
if [[ ${1:-} == --is5hl ]]; then
    ((missing == 0)) || exit 1
    host_run_group is5hl python3 -B tests/host/fs/is5hl.py
    host_run_group is5hl-cost python3 -B tests/host/fs/q3kernel.py
    host_summary filesystem-is5hl
    exit
fi
build_publication_model() {
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
        src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c \
        tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_publication.c -o build/host/fs/test_publication
}
if [[ ${1:-} == --publication ]]; then
    ((missing == 0)) || exit 1
    python3 -B tests/host/fs/fixtures.py
    host_run_group publication-build build_publication_model
    for bits in 12 16 32; do
        host_run_group "publication-fat$bits" build/host/fs/test_publication "build/host/fs/fat${bits}.img"
    done
    host_summary filesystem-publication
    exit
fi
# Both use this runner's established ASan/UBSan and leak-detection policy.
run_update_links_tests() {
    local case_name=$1 test_source
    local -a link_flags=()
    if [[ $case_name == --shell-links ]]; then link_flags=(-Wl,--wrap=vfs_rename); fi
    test_source=test_update_apply
    [[ $case_name != --shell-links ]] || test_source=test_shell_links
    python3 tests/host/fs/fixtures.py
    clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
        -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
        -Isrc/kernel/include -Isrc/kernel/fs \
        src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
        src/kernel/fs/partition.c src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c \
        src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c src/kernel/fs/ntfs_fs.c src/kernel/fs/ntfs_ro.c \
        src/kernel/fs/mount.c src/kernel/core/bootlog.c src/kernel/core/blackbox.c \
        src/kernel/drivers/blkpart.c src/kernel/probes/fat_probes.c \
        src/kernel/lib/sha256.c src/kernel/lib/fmt.c tests/host/fs/fake.c tests/host/fs/scan.c \
        src/kernel/fs/update.c src/kernel/fs/update_manifest.c src/kernel/fs/update_delta.c src/kernel/fs/shell_links.c \
        tests/host/fs/"$test_source.c" "${link_flags[@]}" -o build/host/fs/"$test_source"
    build/host/fs/"$test_source" build/host/fs/fat32.img build/host/fs/fat12.img build/host/fs/fat16.img
}
if [[ ${1:-} == --update || ${1:-} == --shell-links ]]; then
    ((missing == 0)) || exit 1
    host_run_group update-links run_update_links_tests "$1"
    host_summary filesystem-update-links
    exit
fi
if [[ ${1:-} == --scandiskboot ]]; then
    ((missing == 0)) || exit 1
    python3 -B tests/host/fs/test_scandiskboot.py "${@:2}"
    exit 0
fi
# fx-accextend: the journal's placement over free runs and its replay over several runs
# (fs/fatresize.c included whole over a stub libparted seam).
run_journal_place_tests() {
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror -Wno-macro-redefined \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/fatview.c tests/host/fs/test_journal_place.c \
        -o build/host/fs/test_journal_place
    build/host/fs/test_journal_place
    rm -f build/host/fs/test_journal_place
}
if [[ ${1:-} == --diskresize ]]; then
    ((missing == 0)) || exit 1
    python3 -B tests/host/fs/test_isoresize.py
    run_journal_place_tests
    python3 -B tests/host/fs/test_fatresize.py
    python3 -B tests/host/test_loader_resize.py
    python3 -B tests/host/security/test_resize_owner.py
    python3 -B tests/host/test_disk_resize.py
    exit 0
fi
if [[ ${1:-} == --scandisk-skip ]]; then
    ((missing == 0)) || exit 1
    python3 -B tests/host/fs/test_scandisk_skip.py
    exit 0
fi
if [[ ${1:-} == --owner-policy ]]; then
    ((missing == 0)) || exit 1
    python3 -B -m unittest discover -s tests/host/security -p test_owner_policy.py
    exit 0
fi
if [[ ${1:-} == --file-enforcement ]]; then
    ((missing == 0)) || exit 1
    python3 -B -m unittest discover -s tests/host/security -p test_file_enforcement.py
    exit 0
fi
group_policy_coverage() {
# Integration img34: the policy census (every syscall/devctl selector maps to
# one policy class and the test that covers it) was in no suite and rotted.
python3 -B -m unittest discover -s tests/host/security -p test_policy_coverage.py
}
if [[ ${1:-} == --policy-coverage ]]; then
    ((missing == 0)) || exit 1
    host_run_group policy-coverage group_policy_coverage
    host_summary filesystem-policy-coverage
    exit 0
fi
if [[ ${1:-} == --pwst ]]; then
    ((missing == 0)) || exit 1
    python3 -B tests/host/fs/pwst.py
    exit 0
fi
if [[ ${1:-} == --diskmgmt ]]; then
    ((missing == 0)) || exit 1
    bash scripts/test/host_diskmgmt_tests.sh "${@:2}"
    exit 0
fi
if [[ ${1:-} == --libdisk ]]; then
    ((missing == 0)) || exit 1
    python3 -B tests/host/fs/fixtures.py
    source scripts/test/host_disk_library_tests.sh
    host_summary libdisk
    exit $?
fi
if [[ ${1:-} == --diskmgmt-ui ]]; then
    python3 -B tests/host/desktop/test_diskmgmt.py "${@:2}"
    exit 0
fi
if [[ ${1:-} == --chaincache ]]; then
    ((missing == 0)) || exit 1
    python3 -B tests/host/fs/chaincache.py --evidence "${@:2}"
    exit 0
fi
# The RAM logger's production pacing/retention model uses this runner's
# standard filesystem sanitizer policy; no disk/image fixture is needed.
if [[ ${1:-} == --bootlog || ${1:-} == --writer-wake ]]; then
    command -v clang >/dev/null || exit 1
    if [[ ${1:-} == --writer-wake ]]; then
        clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
            -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
            -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
            tests/host/fs/test_cache_writeback.c -Wl,--wrap=clock_gettime,--wrap=pthread_cond_timedwait -o build/host/fs/test_cache_writeback
        build/host/fs/test_cache_writeback
    fi
    clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
        -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -Isrc/kernel/include \
        tests/host/bootlog_test.c -o build/host/fs/bootlog_test
    build/host/fs/bootlog_test
    clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
        -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -Isrc/kernel/include \
        tests/host/bootlog_statistics_test.c src/kernel/lib/fmt.c -o build/host/fs/bootlog_statistics_test
    build/host/fs/bootlog_statistics_test
    exit 0
fi
# fx-fatchain: the pager's cache-accepted reservation against a save append
# (deterministic: the guard's suspend runs the append), bounded concurrent
# pager growth and Half-Life style saves, and the read-only reaction to a
# chain running into a free cluster (one record, no writes, ScanDisk repair).
# Round 2: allocate()'s 256-claim barrier against a save append (allocwin),
# and the writer-turn yields of a 1 MiB data write (datayield).
run_fatchain_tests() {
    trap 'rm -f build/host/fs/fatchain.img build/host/fs/test_fatchain' EXIT
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
        src/kernel/fs/partition.c src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c \
        src/kernel/fs/iso9660.c src/kernel/fs/pagefile.c src/kernel/fs/scandisk.c \
        tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_fatchain.c -o build/host/fs/test_fatchain
    local run
    for run in interleave readonly allocwin datayield 'stress 1 0' 'stress 2 0' 'stress 1 1' 'stress 2 1'; do
        rm -f build/host/fs/fatchain.img
        truncate -s 288M build/host/fs/fatchain.img
        mkfs.fat --invariant -F 32 -S 512 -s 8 -f 2 -i 00C1A051 build/host/fs/fatchain.img > /dev/null
        local -a words=($run)
        timeout 900 build/host/fs/test_fatchain "${words[0]}" build/host/fs/fatchain.img "${words[@]:1}"
        fsck.fat -n build/host/fs/fatchain.img > /dev/null
    done
}
# fx-logonstall: a drive C turn holder inside a nosuspend chunk (the pager's
# RESERVE step) meets another task's barrier held in its device flush, with
# the storage writer parked in a boot-log write on a 128 KiB cache: the
# writer is not woken while nothing changes, and both waiters name the
# barrier's owner (FS_DEPEND_CACHE). Runs with the fatchain group.
run_logonstall_tests() {
    trap 'rm -f build/host/fs/logonstall.img build/host/fs/test_logonstall' EXIT
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
        src/kernel/fs/partition.c src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c \
        src/kernel/fs/iso9660.c src/kernel/fs/pagefile.c src/kernel/fs/scandisk.c \
        tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_logonstall.c -o build/host/fs/test_logonstall
    rm -f build/host/fs/logonstall.img
    truncate -s 288M build/host/fs/logonstall.img
    mkfs.fat --invariant -F 32 -S 512 -s 8 -f 2 -i 00C1A051 build/host/fs/logonstall.img > /dev/null
    timeout 300 build/host/fs/test_logonstall turnwait build/host/fs/logonstall.img
    fsck.fat -n build/host/fs/logonstall.img > /dev/null
}
if [[ ${1:-} == --fatchain || ${1:-} == --logonstall ]]; then
    ((missing == 0)) || exit 1
    [[ ${1:-} == --logonstall ]] || host_run_group fatchain run_fatchain_tests
    host_run_group logonstall run_logonstall_tests
    host_summary filesystem-${1#--}
    exit
fi
# Focused entries keep the filesystem runner lock and sanitizer policy.
run_memory_model_test() {
    clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
        -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -Isrc/kernel/include -Isrc/kernel/fs \
        tests/host/fs/test_host_memory.c src/kernel/fs/fs_port.c -o build/host/fs/test_host_memory
    build/host/fs/test_host_memory
    rm build/host/fs/test_host_memory
}
if [[ ${1:-} == --host-memory ]]; then
    run_memory_model_test
    exit 0
fi
run_ordered_write_tests() {
    python3 tests/host/fs/fixtures.py
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c \
        src/kernel/fs/cache.c src/kernel/fs/partition.c src/kernel/fs/path.c src/kernel/fs/fat.c \
        src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c \
        tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_ordered_write.c \
        -o build/host/fs/test_ordered_write
    build/host/fs/test_ordered_write build/host/fs/fat12.img build/host/fs/fat16.img build/host/fs/fat32.img
    # A fresh sparse host fixture exceeds the production lazy-mount threshold.
    # No copied OS image and no test-only change to that threshold.
    truncate -s 80M build/host/fs/ordered-lazy32.img
    mkfs.fat --invariant -F 32 -S 512 -s 1 -f 2 -i 00C1A026 build/host/fs/ordered-lazy32.img
    build/host/fs/test_ordered_write --lazy-cuts build/host/fs/ordered-lazy32.img
    rm build/host/fs/ordered-lazy32.img
    rm build/host/fs/test_ordered_write
    python3 tests/host/fs/fixtures.py
}
run_directory_growth_tests() {
    python3 tests/host/fs/fixtures.py
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c \
        src/kernel/fs/cache.c src/kernel/fs/partition.c src/kernel/fs/path.c src/kernel/fs/fat.c \
        src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c \
        tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_directory_growth.c \
        -o build/host/fs/test_directory_growth
    truncate -s 80M build/host/fs/directory-lazy32.img
    mkfs.fat --invariant -F 32 -S 512 -s 1 -f 2 -i 00C1A026 build/host/fs/directory-lazy32.img
    mcopy -i build/host/fs/directory-lazy32.img build/host/fs/seed.bin ::SHORT.BIN
    # Sparse host-only fixture: 8-sector clusters require several budget=1
    # turns to validate the zero data beyond the intent sector.
    truncate -s 1G build/host/fs/directory-lazy8.img
    mkfs.fat --invariant -F 32 -S 512 -s 8 -f 2 -i 00C1A027 build/host/fs/directory-lazy8.img
    mcopy -i build/host/fs/directory-lazy8.img build/host/fs/seed.bin ::SHORT.BIN
    build/host/fs/test_directory_growth build/host/fs/fat16.img build/host/fs/fat32.img build/host/fs/directory-lazy32.img build/host/fs/directory-lazy8.img
    rm build/host/fs/directory-lazy32.img build/host/fs/directory-lazy8.img
    rm build/host/fs/test_directory_growth
}
if [[ ${1:-} == --directory-growth ]]; then
    ((missing == 0)) || exit 1
    host_run_group directory-growth run_directory_growth_tests
    host_summary filesystem-directory-growth
    exit
fi
if [[ ${1:-} == --ordered-write ]]; then
    run_ordered_write_tests
    exit 0
fi
host_run_group runner-groups python3 -B tests/host/test_runner_groups.py
host_run_group host-memory run_memory_model_test
run_startup_image_tests() {
    ((missing == 0)) || exit 1
    python3 tests/host/fs/fixtures.py
    clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
        -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -Isrc/kernel/include -Isrc/kernel/fs \
        tests/host/proc/startup_image_test.c tests/host/proc/signal_legacy.c \
        tests/host/proc/desktop_legacy.c src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c \
        src/kernel/fs/cache.c src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c \
        src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c tests/host/fs/fake.c \
        src/kernel/probes/f2_probes_files.c -o build/host/fs/startup_image_test
    build/host/fs/startup_image_test build/host/fs/fat32.img build/host/fs/fat16.img
    nm --defined-only build/host/fs/startup_image_test > build/host/fs/startup-image-symbols.txt
    rm build/host/fs/startup_image_test
}
if [[ ${1:-} == --launch-replay ]]; then
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
        tests/host/fs/test_launch_replay.c -o build/host/fs/test_launch_replay
    build/host/fs/test_launch_replay
    rm build/host/fs/test_launch_replay
    exit 0
fi
if [[ ${1:-} == --startup-image ]]; then
    run_startup_image_tests
    exit 0
fi
if [[ ${1:-} == --boot-convert ]]; then
    ((missing == 0)) || exit 1
    python3 tests/host/test_boot_conversion.py
    exit 0
fi
if [[ ${1:-} == --fat12 ]]; then
    if ((missing)); then echo 'Fixture tests NOT RUN: required tool missing'; exit 1; fi
    python3 tests/host/fs/fat12.py
    exit 0
fi
if [[ ${1:-} == --libsetup ]]; then
    ((missing == 0)) || exit 1
    bash scripts/test/host_libsetup_tests.sh
    exit 0
fi
run_format_tests() {
    ((missing == 0)) || exit 1
    local out=build/host/fs/format type size
    mkdir -p "$out"
    for type in 12 16 32; do
        case $type in 12) size=1440K;; 16) size=16M;; 32) size=64M;; esac
        truncate -s "$size" "$out/fat$type.img"
        mkfs.fat -F "$type" -s 1 "$out/fat$type.img"
    done
    # fx-usbstick round 3: FORMAT on 4 KiB logical blocks (test_format.c
    # sector4k): a blank 512 MiB disk, a mkfs.fat -S 4096 FAT16 superfloppy
    # and the same FAT16 in an MBR partition (type 0Eh) at 4 KiB block 256.
    truncate -s 512M "$out/blank4k.img"
    truncate -s 64M "$out/fat16_4k.img"; mkfs.fat -F 16 -S 4096 -s 1 "$out/fat16_4k.img"
    truncate -s $((256 * 4096 + 64 * 1048576)) "$out/mbr4k.img"
    dd if="$out/fat16_4k.img" of="$out/mbr4k.img" bs=4096 seek=256 conv=notrunc,sparse status=none
    python3 -c 'import struct,sys
f=open(sys.argv[1],"r+b"); f.seek(446); f.write(bytes([0,0,0,0,0x0e,0,0,0])+struct.pack("<II",256,16384))
f.seek(510); f.write(b"\x55\xaa"); f.close()' "$out/mbr4k.img"
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c \
        src/kernel/fs/cache.c src/kernel/fs/partition.c src/kernel/fs/path.c src/kernel/fs/fat.c \
        src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c src/kernel/fs/ntfs_ro.c \
        src/kernel/fs/ntfs_fs.c src/kernel/fs/mount.c src/kernel/fs/disklease.c src/kernel/drivers/blkpart.c \
        src/kernel/lib/fmt.c tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_format.c -o "$out/test_format"
    "$out/test_format" "$out/fat12.img" "$out/fat16.img" "$out/fat32.img" \
        "$out/blank4k.img" "$out/fat16_4k.img" "$out/mbr4k.img"
    for type in 12 16 32; do fsck.fat -n "$out/fat$type.img"; done
    dd if="$out/mbr4k.img" of="$out/part4k.img" bs=4096 skip=256 count=16384 status=none
    fsck.fat -n "$out/blank4k.img"; fsck.fat -n "$out/fat16_4k.img"; fsck.fat -n "$out/part4k.img"
    [[ $(mtype -i "$out/blank4k.img" ::FAT32.TXT) == 'formatted by CiukiOS on 4 KiB blocks' ]]
    [[ $(mtype -i "$out/fat16_4k.img" ::FAT16.TXT) == 'FAT16 on 4 KiB blocks' ]]
    [[ $(mtype -i "$out/part4k.img" ::PART.TXT) == 'partition on 4 KiB blocks' ]]
    mdir -i "$out/blank4k.img" :: | grep 'STICK4K' >/dev/null
    rm "$out/test_format" "$out/fat12.img" "$out/fat16.img" "$out/fat32.img" \
        "$out/blank4k.img" "$out/fat16_4k.img" "$out/mbr4k.img" "$out/part4k.img"
    # fx-usbstick round 4: FORMAT /FS:EXFAT (exfatprogs mkfs.exfat port).
    bash tests/host/fs/format_exfat_run.sh
}
run_maintenance_mount_tests() {
    ((missing == 0)) || exit 1
    local out=build/host/fs/maintenance-mount
    mkdir -p "$out"
    truncate -s $(((66640+2048)*512)) "$out/fixed.img"
    mkfs.fat -F 16 -s 2 -h 2048 --offset 2048 "$out/fixed.img" 33320
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c \
        src/kernel/fs/cache.c src/kernel/fs/partition.c src/kernel/fs/path.c src/kernel/fs/fat.c \
        src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c src/kernel/fs/ntfs_ro.c \
        src/kernel/fs/ntfs_fs.c src/kernel/fs/mount.c src/kernel/drivers/blkpart.c \
        src/kernel/lib/fmt.c tests/host/fs/fake.c tests/host/fs/test_maintenance_mount.c -o "$out/test_mount"
    nasm -f bin src/boot/mbr.asm -o "$out/mbr.bin"
    nasm -f bin src/boot/ciukldr.asm -o "$out/loader.bin"
    python3 - "$out/loader.bin" <<'PYLOADER'
import pathlib,struct,sys,zlib
p=pathlib.Path(sys.argv[1]); b=bytearray(p.read_bytes())
struct.pack_into('<H',b,6,48); struct.pack_into('<I',b,8,zlib.crc32(b[16:])); p.write_bytes(b)
PYLOADER
    "$out/test_mount" "$out/fixed.img" "$out/mbr.bin" "$out/loader.bin"
    rm "$out/test_mount" "$out/fixed.img" "$out/mbr.bin" "$out/loader.bin"
}
if [[ ${1:-} == --maintenance-mount ]]; then
    run_maintenance_mount_tests
    exit 0
fi
run_convert_tests() {
    ((missing == 0)) || exit 1
    local out=build/host/fs/convert
    mkdir -p "$out"
    truncate -s $(((66640+2048)*512)) "$out/fixed.img"
    mkfs.fat -F 16 -s 2 -h 2048 --offset 2048 "$out/fixed.img" 33320
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c \
        src/kernel/fs/cache.c src/kernel/fs/path.c src/kernel/fs/fat.c \
        tests/host/fs/fake.c tests/host/fs/test_convert.c -o "$out/test_convert"
    "$out/test_convert" "$out/fixed.img"
    # Extract only the small fixture partition for the independent checker.
    dd if="$out/fixed.img" of="$out/volume.img" bs=512 skip=2048 count=66640 status=none
    fsck.fat -n "$out/volume.img"
    mdir -i "$out/volume.img" ::
    rm "$out/test_convert" "$out/fixed.img" "$out/volume.img"
    run_maintenance_mount_tests
}
if [[ ${1:-} == --convert ]]; then
    run_convert_tests
    exit 0
fi
run_defrag_tests() {
    ((missing == 0)) || exit 1
    local out=build/host/fs/defrag type size
    mkdir -p "$out"
    for type in 12 16 32; do
        case $type in 12) size=1440K;; 16) size=16M;; 32) size=64M;; esac
        truncate -s "$size" "$out/fat$type.img"
        mkfs.fat -F "$type" -s 1 "$out/fat$type.img"
    done
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c \
        src/kernel/fs/cache.c src/kernel/fs/path.c src/kernel/fs/fat.c \
        tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_defrag.c -o "$out/test_defrag"
    "$out/test_defrag" "$out/fat12.img" "$out/fat16.img" "$out/fat32.img"
    for type in 12 16 32; do fsck.fat -n "$out/fat$type.img"; done
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c \
        src/kernel/fs/cache.c src/kernel/fs/path.c src/kernel/fs/fat.c \
        tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_defrag3.c -o "$out/test_defrag3"
    for type in 12 16 32; do
        for scenario in directories compact; do
            mkfs.fat -F "$type" -s 1 "$out/fat$type.img"
            "$out/test_defrag3" "$out/fat$type.img" "$scenario"
            fsck.fat -n "$out/fat$type.img"
        done
    done
    rm "$out/test_defrag" "$out/test_defrag3" "$out/fat12.img" "$out/fat16.img" "$out/fat32.img"
}
run_startup_tests() {
    ((missing == 0)) || exit 1
    local out=build/host/fs/startup type size
    mkdir -p "$out"
    for type in 12 16 32; do
        case $type in 12) size=1440K;; 16) size=16M;; 32) size=64M;; esac
        truncate -s "$size" "$out/fat$type.img"
        mkfs.fat -F "$type" -s 1 "$out/fat$type.img"
    done
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c \
        src/kernel/fs/cache.c src/kernel/fs/path.c src/kernel/fs/fat.c \
        tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_startup.c -o "$out/test_startup"
    "$out/test_startup" "$out/fat12.img" "$out/fat16.img" "$out/fat32.img"
    for type in 12 16 32; do fsck.fat -n "$out/fat$type.img"; done
    rm "$out/test_startup" "$out/fat12.img" "$out/fat16.img" "$out/fat32.img"
}
if [[ ${1:-} == --startup ]]; then
    run_startup_tests
    exit 0
fi
if [[ ${1:-} == --defrag ]]; then
    run_defrag_tests
    exit 0
fi
if [[ ${1:-} == --format ]]; then
    run_format_tests
    exit 0
fi
group_compile_fs() {
rm -f build/host/fs/test_fs
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c \
    tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_fs.c \
    -o build/host/fs/test_fs
printf '%s\n' 'PASS host compile: clang C17 ASan/UBSan -Wall -Wextra -Werror'

}
host_run_group compile-fs group_compile_fs
host_run_group isoalias group_isoalias
group_blkreq() {
# F1-83: the same bounded request engine used by cache and ATA/USB adapters.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/blkreq.c \
    tests/host/fs/test_blkreq.c -o build/host/fs/test_blkreq
build/host/fs/test_blkreq
# F1-86: exact reservation holder/waiter fields across a slow real FAT write.

}
host_run_group blkreq group_blkreq
group_vfs_contention() {
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c \
    tests/host/fs/test_vfs_contention.c -Wl,--wrap=fs_lock_acquired,--wrap=fs_lock_released -o build/host/fs/test_vfs_contention
build/host/fs/test_vfs_contention

}
host_run_group vfs-contention group_vfs_contention
group_vfs_urgent() {
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/fs_ro.c \
    tests/host/fs/test_vfs_urgent_admission.c -o build/host/fs/test_vfs_urgent_admission
build/host/fs/test_vfs_urgent_admission
rm build/host/fs/test_vfs_urgent_admission

}
host_run_group vfs-urgent group_vfs_urgent
group_t23_holds() {
# f1-87: T23 request mix and 111 ms device commands. The strict amendment-1
# gate also requires bounded logical holds; diagnostics alone cannot pass B.
# f1-93 (unconditional): the 1.0.0 alpha cold paths at 106 ms per command,
# including the DOS VM's logical C: through the production dos_file_volume.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/vm/dos_file_volume.c \
    tests/host/fs/test_t23_holds.c -Wl,--wrap=fs_lock_acquired,--wrap=fs_lock_released -o build/host/fs/test_t23_holds
tag_status=0
build/host/fs/test_t23_holds --missing-tag || tag_status=$?
if [[ $tag_status != 1 ]]; then
    echo 'FAIL: untagged volume hold was accepted' >&2; exit 1
fi
if [[ ${CIUKI_F187_REQUIRE_BOUNDED:-0} == 1 ]]; then
    build/host/fs/test_t23_holds --require-bounded
else
    build/host/fs/test_t23_holds
fi
rm build/host/fs/test_t23_holds

}
host_run_group t23-holds group_t23_holds
group_fat_transactions() {
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c \
    tests/host/fs/test_fat_transactions.c -o build/host/fs/test_fat_transactions
build/host/fs/test_fat_transactions

}
host_run_group fat-transactions group_fat_transactions
group_reader_inheritance() {
# fx-safefirst: every wait for an in-flight open-file read (publication guard,
# incompatible ticket, shared description) or for the publication gate names
# its holder for priority inheritance, and the holder releases the edge.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c \
    tests/host/fs/test_reader_inheritance.c -o build/host/fs/test_reader_inheritance
build/host/fs/test_reader_inheritance
rm build/host/fs/test_reader_inheritance

}
host_run_group reader-inheritance group_reader_inheritance
host_run_group description-slots group_description_slots
group_fat_concurrency() {
rm build/host/fs/test_fat_transactions
# f1-89: concurrent writers/namespace mutators/readers through the public
# VFS; no internal EAGAIN may surface; remount and fsck must be clean.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c \
    tests/host/fs/test_fat_concurrency.c -o build/host/fs/test_fat_concurrency
build/host/fs/test_fat_concurrency build/host/fs/concurrency.img
fsck.fat -n build/host/fs/concurrency.img
rm build/host/fs/concurrency.img build/host/fs/test_fat_concurrency

}
host_run_group fat-concurrency group_fat_concurrency
group_fat_dirrace() {
# fx-fatrace: every published state of a name change decodes as before or
# after it (no EILSEQ, no 8.3 alias, no unknown name), strict and lenient;
# the deterministic slot layouts first, then concurrent writers and readers
# in one folder on a delayed disk; fsck must be clean.
for t in lfn_states dirrace; do
    clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
        -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
        -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
        src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c \
        "tests/host/fs/test_fat_$t.c" -o "build/host/fs/test_fat_$t"
done
build/host/fs/test_fat_lfn_states
for mode in strict lenient; do
    build/host/fs/test_fat_dirrace "$mode" 300 "build/host/fs/dirrace-$mode.img"
    fsck.fat -n "build/host/fs/dirrace-$mode.img"
    rm "build/host/fs/dirrace-$mode.img"
done
rm build/host/fs/test_fat_lfn_states build/host/fs/test_fat_dirrace

}
host_run_group fat-dirrace group_fat_dirrace
host_run_group fatalias group_fatalias
group_blkreq_timer() {
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs tests/host/fs/test_blkreq_timer.c \
    -o build/host/fs/test_blkreq_timer
build/host/fs/test_blkreq_timer

}
host_run_group blkreq-timer group_blkreq_timer
group_cache() {
# f4-04: cache page layouts per device sector size (mixed 512/2048-byte devices).
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    tests/host/fs/test_cache.c -o build/host/fs/test_cache
build/host/fs/test_cache

}
host_run_group cache group_cache
group_launch_replay() {
# fx-launch: the T23 trial 2ca3b0b6 starts replayed on the production cache
# (C4 sizing from the trial's ledger, PATA timing from verbose trials).
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    tests/host/fs/test_launch_replay.c -o build/host/fs/test_launch_replay
build/host/fs/test_launch_replay
rm build/host/fs/test_launch_replay

}
host_run_group launch-replay group_launch_replay
host_run_group cache-reservation group_cache_reservation
group_t23_boot() {
# T23 boot: late FAT32 arrival beside display-marker/boot-log publication.
python3 -B tests/host/test_t23_boot_hang.py

}
host_run_group t23-boot group_t23_boot
group_cache_writeback() {
# F1-82: deterministic dirty-budget/reservation/error cases, then the timed
# 10 MiB production FAT/VFS copy versus a 16 KiB / 20 ms reader.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    tests/host/fs/test_cache_writeback.c -Wl,--wrap=clock_gettime,--wrap=pthread_cond_timedwait -o build/host/fs/test_cache_writeback
build/host/fs/test_cache_writeback

}
host_run_group cache-writeback group_cache_writeback
group_writeback() {
clang -DFS_HOST -DF182_AFTER -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c \
    tests/host/fs/test_writeback.c -Wl,--wrap=cache_read_ahead,--wrap=cache_write,--wrap=cache_write_ordered,--wrap=cache_write_metadata -o build/host/fs/test_writeback
build/host/fs/test_writeback

}
host_run_group writeback group_writeback
group_fat12() {
if ((missing)); then echo 'Fixture tests NOT RUN: required tool missing'; exit 1; fi
python3 tests/host/fs/fat12.py

}
host_run_group fat12 group_fat12
group_fixtures() {
python3 tests/host/fs/fixtures.py

}
host_run_group fixtures group_fixtures
host_run_group ordered-write run_ordered_write_tests
host_run_group vcache run_vcache_tests
host_run_group directory-growth run_directory_growth_tests
group_files_holds() {
# Native desktop path/fd adapters must meet the same cold-device hold bound;
# f1-93 adds stat, executable image read, readdir and open at 106 ms.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -Isrc/kernel/include -Isrc/kernel/fs \
    tests/host/proc/files_holds_test.c tests/host/proc/signal_legacy.c tests/host/proc/desktop_legacy.c \
    src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/path.c \
    src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c tests/host/fs/fake.c \
    src/kernel/probes/f2_probes_files.c -Wl,--wrap=fs_lock_acquired,--wrap=fs_lock_released \
    -o build/host/fs/files_holds_test
build/host/fs/files_holds_test build/host/fs/fat32.img build/host/fs/fat16.img
# f1-93b: the T23 b453bc92 desktop#31 directory compare (2,000 entries, cold
# cache, 106 ms per command, a starved holder that loses 100 ms at every
# preemption point), on the T23 C: geometry (FAT32, 4 KiB clusters, as
# scripts/build_image.py) and on 512-byte clusters. Sorted copy: the
# directory order does not depend on the host file system.
rm -rf build/host/fs/folder-src build/host/fs/folder32.img build/host/fs/folder32s1.img
python3 -c 'import os,sys; r=os.path.join(sys.argv[1],"Desktop"); os.makedirs(r,exist_ok=True); [open(os.path.join(r,"i%04d Desktop item.txt"%i),"wb").close() for i in range(2000)]' build/host/fs/folder-src
truncate -s 288M build/host/fs/folder32.img
mkfs.fat --invariant -F 32 -S 512 -s 8 -f 2 -i 00C1A93B build/host/fs/folder32.img > /dev/null
cp --sparse=always build/host/fs/fat32.img build/host/fs/folder32s1.img
for folder in folder32 folder32s1; do
    MTOOLSRC=build/host/fs/mtoolsrc mmd -i "build/host/fs/$folder.img" ::/Documents ::/Documents/Desktop
    ( export LC_ALL=C; MTOOLSRC=build/host/fs/mtoolsrc mcopy -i "build/host/fs/$folder.img" build/host/fs/folder-src/Desktop/* ::/Documents/Desktop/ )
    MTOOLSRC=build/host/fs/mtoolsrc mmd -i "build/host/fs/$folder.img" "::/Documents/Desktop/Zz Sub"
    build/host/fs/files_holds_test --desktop31 "build/host/fs/$folder.img" build/host/fs/fat16.img
    fsck.fat -n "build/host/fs/$folder.img" > /dev/null
done
rm -rf build/host/fs/folder-src build/host/fs/folder32.img build/host/fs/folder32s1.img
rm build/host/fs/files_holds_test

}
host_run_group files-holds group_files_holds
source scripts/test/host_disk_library_tests.sh
group_libsetup() {
# f9-04: installation transaction over the same production FAT/VFS/lease.
bash scripts/test/host_libsetup_tests.sh

}
host_run_group libsetup group_libsetup
group_pagefile() {
# f0-49: production pagefile adapter: slot map oracle, in-place growth and
# shrink, exclusivity, reserved records, I/O failures and power cuts.
# host_run_group gives this group its own subshell. Release disposable images
# on failure too (including a sanitizer failure after main returns).
trap 'rm -f build/host/fs/pagefile32.img build/host/fs/pagefile-small.img build/host/fs/pagefile-full.img build/host/fs/pagefile-seed.bin build/host/fs/pagefile-oracle.bin build/host/fs/pagergrow-t23.img' EXIT
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c src/kernel/fs/pagefile.c \
    tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_pagefile.c -o build/host/fs/test_pagefile
rm -f build/host/fs/pagefile32.img
truncate -s 288M build/host/fs/pagefile32.img
mkfs.fat --invariant -F 32 -S 512 -s 8 -f 2 -i 00C1A049 build/host/fs/pagefile32.img > /dev/null
MTOOLSRC=build/host/fs/mtoolsrc mcopy -i build/host/fs/pagefile32.img build/host/fs/seed.bin ::/SEED.BIN
cp --sparse=always build/host/fs/fat32.img build/host/fs/pagefile-small.img
cp --sparse=always build/host/fs/fat16.img build/host/fs/pagefile-full.img
build/host/fs/test_pagefile build/host/fs/pagefile32.img build/host/fs/pagefile-small.img build/host/fs/pagefile-full.img
fsck.fat -n build/host/fs/pagefile32.img > /dev/null
MTOOLSRC=build/host/fs/mtoolsrc mcopy -n -i build/host/fs/pagefile32.img ::/SEED.BIN build/host/fs/pagefile-seed.bin
cmp build/host/fs/seed.bin build/host/fs/pagefile-seed.bin
# fx-pagergrow: the cost of one 16 MiB growth, f0-49 and fx-pagergrow paths,
# on a FAT32 volume of the T23's geometry (64 GB sparse, about 120 MB on disk).
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c src/kernel/fs/pagefile.c \
    tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_pagergrow.c -o build/host/fs/test_pagergrow
rm -f build/host/fs/pagergrow-t23.img
truncate -s 64022014976 build/host/fs/pagergrow-t23.img
mkfs.fat --invariant -F 32 -S 512 -s 8 -f 2 -i 00C1A050 build/host/fs/pagergrow-t23.img > /dev/null
build/host/fs/test_pagergrow build/host/fs/pagergrow-t23.img
fsck.fat -n build/host/fs/pagergrow-t23.img > /dev/null
rm -f build/host/fs/pagergrow-t23.img

}
host_run_group pagefile group_pagefile
host_run_group fatchain run_fatchain_tests

group_pwst() {
python3 -B tests/host/fs/pwst.py
}
host_run_group pwst group_pwst
group_cluster_cursor() {
# f3-51c: per-open-file FAT cluster cursor (linear sequential read of a
# 27,336,704-byte games disk on FAT32 with 4 KiB clusters, as C:, plus the
# invalidation rules) and the VFS write generations of the launch digest cache.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c \
    src/kernel/lib/sha256.c tests/host/fs/fake.c tests/host/fs/test_cluster_cursor.c \
    -Wl,--wrap=cache_read_ahead -o build/host/fs/test_cluster_cursor
rm -f build/host/fs/cursor32.img build/host/fs/cursor-game.bin
truncate -s 288M build/host/fs/cursor32.img
mkfs.fat --invariant -F 32 -S 512 -s 8 -f 2 -i 00C1A51C build/host/fs/cursor32.img > /dev/null
cursor_sha="$(python3 - build/host/fs/cursor-game.bin <<'PY'
import hashlib, sys
rows = [bytes((b + j * 7) & 255 for j in range(512)) for b in range(256)]
data = b''.join(rows[(s * 131 + (s >> 8)) & 255] for s in range(27336704 // 512))
open(sys.argv[1], 'wb').write(data)
print(hashlib.sha256(data).hexdigest())
PY
)"
MTOOLSRC=build/host/fs/mtoolsrc mmd -i build/host/fs/cursor32.img ::/GAMES
MTOOLSRC=build/host/fs/mtoolsrc mcopy -i build/host/fs/cursor32.img build/host/fs/cursor-game.bin ::/GAMES/CIUKIGAM.IMG
rm -f build/host/fs/cursor-game.bin
build/host/fs/test_cluster_cursor build/host/fs/cursor32.img "$cursor_sha"
fsck.fat -n build/host/fs/cursor32.img > /dev/null
rm -f build/host/fs/cursor32.img

}
host_run_group cluster-cursor group_cluster_cursor
group_chaincache() {
python3 -B tests/host/fs/chaincache.py
}
host_run_group chaincache group_chaincache
group_w32write() {
# fx-w32write: Win32 WriteFile cost per call (barriers, cache walks, chain
# steps) in the Quake III Demo setup's pattern, with explicit flushes.
python3 -B tests/host/fs/w32write.py
}
host_run_group w32write group_w32write
host_run_group cfgloss group_cfgloss
group_w32bigfind() {
# fx-bigfolders: FindFirstFile/FindNextFile/FindClose list a 50,000-entry
# FAT32 folder completely (long and 8.3-only names, 4 KiB and 512-byte
# clusters), each FindNextFile bounded in FAT link decodes.
python3 -B tests/host/fs/w32bigfind.py
}
host_run_group w32bigfind group_w32bigfind
host_run_group w32alias group_w32alias
host_run_group w32alias-write-through group_w32alias --write-through
group_q3io() {
# fx-q3io: random 512-byte reads across a 46 MB file (contiguous, four
# extents, scattered) bounded per read; appends keep the shared runs; the
# Win32 per-phase cost record of a WriteFile and a CreateDirectory.
python3 -B tests/host/fs/q3io.py
}
host_run_group q3io group_q3io
group_gtaimg() {
# fx-gtatexconv: GTA III's CdStream reads of GTA3.IMG (one-sector probe,
# overlapped ReadFile at OVERLAPPED offsets, the same block again, the
# TXD.IMG writer interleaved) exact at every offset on 4 KiB and 512-byte
# clusters, warm and evicting caches; the [win32] file-load-pattern record
# of a scan and of one block read again.
python3 -B tests/host/fs/gtaimg.py
}
host_run_group gtaimg group_gtaimg
group_q3kernel() {
# fx-q3kernel: the VISE installer's file calls per call kind (CreateDirectory,
# GetFileAttributes, SetFilePointer, ReadFile, CreateFile, WriteFile, flush,
# SetFileTime, CloseHandle, SetFileAttributes): no contiguous PMM run on a
# handle for a small transfer, C2 barriers kept, exact bytes.
python3 -B tests/host/fs/q3kernel.py
}
host_run_group q3kernel group_q3kernel
host_run_group is5hl python3 -B tests/host/fs/is5hl.py
group_fatscan() {
# fx-fatscan: the free-cluster search of a write on a busy 512 MiB FAT32
# volume (100,000 used clusters, a rewritten file in a low hole, busy claims
# of a suspended writer): bounded per write, the hint past every allocation.
python3 -B tests/host/fs/fatscan.py
}
host_run_group fatscan group_fatscan
group_registry_commit() {
# w32srv registry directory commit (apps/w32srv/directory.c over posix_io.c)
# replayed on the production FAT32/VFS with the guest's 4 KiB clusters and an
# mtools-made C:\WINDOWS; first with the F1 write gate closed (negative
# control: EROFS at open, the w32-dialogs symptom on image ec9f5854), then
# open. The slots it leaves are read back independently with mtools.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c \
    tests/host/fs/fake.c tests/host/fs/test_registry_commit.c -o build/host/fs/test_registry_commit
rm -rf build/host/fs/registry32.img build/host/fs/registry-expect build/host/fs/registry-seed-*.bin build/host/fs/registry-mtools-*.bin
truncate -s 288M build/host/fs/registry32.img
mkfs.fat --invariant -F 32 -S 512 -s 8 -f 2 -i 00C1A0E9 build/host/fs/registry32.img > /dev/null
python3 - build/host/fs/registry-seed-system.bin build/host/fs/registry-seed-user.bin <<'PY'
import sys
for path, size, salt in ((sys.argv[1], 6381, 0), (sys.argv[2], 3797, 1)):
    open(path, 'wb').write(b'CRG1' + bytes((i * 13 + salt) & 255 for i in range(size - 4)))
PY
MTOOLSRC=build/host/fs/mtoolsrc mmd -i build/host/fs/registry32.img ::/WINDOWS ::/WINDOWS/SYSTEM ::/WINDOWS/CRASH
MTOOLSRC=build/host/fs/mtoolsrc mcopy -i build/host/fs/registry32.img build/host/fs/registry-seed-system.bin ::/WINDOWS/SYSTEM.CRG.0
MTOOLSRC=build/host/fs/mtoolsrc mcopy -i build/host/fs/registry32.img build/host/fs/registry-seed-user.bin ::/WINDOWS/USER.CRG.0
mkdir -p build/host/fs/registry-expect
build/host/fs/test_registry_commit build/host/fs/registry32.img build/host/fs/registry-expect
fsck.fat -n build/host/fs/registry32.img > /dev/null
for slot in 0 1; do
    MTOOLSRC=build/host/fs/mtoolsrc mcopy -n -i build/host/fs/registry32.img "::/WINDOWS/SERVICE.CRS.$slot" "build/host/fs/registry-mtools-$slot.bin"
    cmp "build/host/fs/registry-expect/SERVICE.CRS.$slot" "build/host/fs/registry-mtools-$slot.bin"
done
printf '%s\n' 'PASS registry-commit mtools readback: SERVICE.CRS.0/1 byte-exact, fsck clean'
rm -rf build/host/fs/registry32.img build/host/fs/registry-expect build/host/fs/registry-seed-*.bin build/host/fs/registry-mtools-*.bin

}
host_run_group registry-commit group_registry_commit
group_w32srv_atoms() {
# fx-w32fix: the w32srv window directory itself (apps/w32srv/directory.c:
# atoms, HWND reservations, the lazy checkpoint) over the production
# FAT32/VFS through posix_io.c's calls, counting device flushes. The first
# Win32 launch of acc-desktop-cd (image a7530f8447db02dc) registers user32's
# ten classes; no atom request may flush or truncate, a checkpoint is its two
# fsyncs, a process crash keeps every atom, the journal stays bounded.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs -Isdk/win32/include src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    src/kernel/fs/partition.c src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c \
    apps/w32srv/registry.c apps/w32srv/storage.c apps/w32srv/defaults.c apps/w32srv/directory.c apps/w32srv/protocol.c \
    tests/host/fs/fake.c tests/host/fs/test_w32srv_atoms.c -o build/host/fs/test_w32srv_atoms
rm -f build/host/fs/w32srv-atoms.img
truncate -s 288M build/host/fs/w32srv-atoms.img
mkfs.fat --invariant -F 32 -S 512 -s 8 -f 2 -i 00C1A0EA build/host/fs/w32srv-atoms.img > /dev/null
MTOOLSRC=build/host/fs/mtoolsrc mmd -i build/host/fs/w32srv-atoms.img ::/WINDOWS
ASAN_OPTIONS=detect_leaks=0 build/host/fs/test_w32srv_atoms build/host/fs/w32srv-atoms.img
fsck.fat -n build/host/fs/w32srv-atoms.img > /dev/null
rm -f build/host/fs/w32srv-atoms.img
}
host_run_group w32srv-atoms group_w32srv_atoms
group_cache_adaptive() {
# F1-85: actual controller, ledger profiles, stream priority/cancellation, FAT EOF.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c \
    tests/host/fs/fake.c tests/host/fs/test_cache_adaptive.c -o build/host/fs/test_cache_adaptive
build/host/fs/test_cache_adaptive build/host/fs/fat16.img

}
host_run_group cache-adaptive group_cache_adaptive
group_cache_readahead_wait() {
# fx-dosdisk: queued read-ahead bounds the storage writer's wait (10 ms retry, not the 250 ms housekeeping wait).
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -fno-omit-frame-pointer -pthread -Isrc/kernel/include -Isrc/kernel/fs \
    src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    tests/host/fs/cache_readahead_wait_test.c -o build/host/fs/cache_readahead_wait_test
build/host/fs/cache_readahead_wait_test

}
host_run_group cache-readahead-wait group_cache_readahead_wait
group_publication() {
# F1-84: common file/page identities and all native/Win32/DOS lock pairs.
build_publication_model

}
host_run_group publication-build group_publication
for bits in 12 16 32; do
    host_run_group "publication-fat$bits" build/host/fs/test_publication "build/host/fs/fat${bits}.img"
done
group_fairness() {
# C3 replay, including the former same-volume ticket as negative control.
clang -DFS_HOST -DF182_AFTER -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c \
    -DCIUKI_USB_HOST -ffunction-sections -fdata-sections -Wl,--gc-sections \
    tests/host/fs/test_fairness.c tests/host/usb/f1_83_source.c \
    src/kernel/usb/usb_core.c src/kernel/usb/ehci.c src/kernel/usb/usb_storage.c src/kernel/usb/uhci.c src/kernel/usb/usb_interrupt.c \
    src/kernel/lib/fmt.c src/kernel/core/bootlog.c src/kernel/drivers/blkpart.c src/kernel/fs/mount.c \
    -Wl,--wrap=cache_read_ahead,--wrap=cache_write,--wrap=cache_write_metadata -o build/host/fs/test_fairness
build/host/fs/test_fairness
rm build/host/fs/test_fairness

}
host_run_group fairness group_fairness
group_capacity() {
# Sparse virtual layouts exercise capacity without creating multi-GiB images.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    src/kernel/fs/fat.c src/kernel/fs/path.c tests/host/fs/test_mount_budget.c \
    -o build/host/fs/test_mount_budget
build/host/fs/test_mount_budget
rm build/host/fs/test_mount_budget

}
host_run_group capacity group_capacity
group_scandiskboot() {
    # Capacity above already runs test_mount_budget. These are the live
    # admission/Skip/progress and worker-ordering large-volume regressions.
    python3 -B tests/host/fs/test_scandiskboot.py test_scandiskboot test_storage_census
}
host_run_group scandiskboot group_scandiskboot
group_throughput() {
# f1-39: production coalescing, shared hits and request accounting.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    src/kernel/fs/fat.c src/kernel/fs/path.c tests/host/fs/test_throughput.c \
    -o build/host/fs/test_throughput
build/host/fs/test_throughput
rm build/host/fs/test_throughput

}
host_run_group throughput group_throughput
group_throughput_dma() {
# F1-44: repeat that exact FAT/cache workload through production ATA DMA.
python3 scripts/test/iso_fixtures.py --out build/host/optical --joliet > build/host/optical-manifest.json
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -Dmain=ata_fixture_main -std=c17 \
    -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -pthread \
    -Isrc/kernel/include -c tests/host/ata_test.c -o build/host/fs/ata_dma_fixture.o
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -DATA_DMA_THROUGHPUT -std=c17 \
    -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs -Itests/host/ata_amd_linux \
    build/host/fs/ata_dma_fixture.o tests/host/ata_amd_oracle.c \
    src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
    src/kernel/fs/fat.c src/kernel/fs/path.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c \
    src/kernel/fs/iso9660.c src/kernel/fs/ntfs_fs.c src/kernel/fs/ntfs_ro.c src/kernel/fs/mount.c \
    src/kernel/core/bootlog.c src/kernel/probes/fat_probes.c src/kernel/lib/sha256.c src/kernel/lib/fmt.c \
    tests/host/fs/test_throughput.c tests/host/entropy/unavailable_stub.c -o build/host/fs/test_throughput_dma
build/host/fs/test_throughput_dma
rm build/host/fs/test_throughput_dma build/host/fs/ata_dma_fixture.o

}
host_run_group throughput-dma group_throughput_dma
group_kernel_compile() {
python3 tests/host/fs/kernel_compile.py

}
host_run_group kernel-compile group_kernel_compile
# fx-bc-ntfsw: NTFS write engine on mkntfs images, ntfs-3g read-back and
# power cuts (needs the ntfs-3g tools; skipped by the test when absent).
# fx-ntfslog: the $LogFile replay of unclean volumes (same tools).
group_ntfs_rw() {
python3 -B -m unittest tests.host.test_ntfs_rw
python3 -B -m unittest tests.host.test_ntfs_fslog

}
host_run_group ntfs-rw group_ntfs_rw
# fx-bc-ntfsw round 2: NTFS writes through the VFS, DOS INT 21h and Win32.
group_ntfs_write_paths() {
python3 -B -m unittest tests.host.test_ntfs_write_paths

}
host_run_group ntfs-write-paths group_ntfs_write_paths
group_write_in_place() {
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -pthread \
    -Isrc/kernel/include -Isrc/kernel/fs src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/partition.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/iso9660.c \
    tests/host/fs/fake.c tests/host/fs/scan.c tests/host/fs/test_write_in_place.c \
    -o build/host/fs/test_write_in_place
build/host/fs/test_write_in_place build/host/fs/fat12.img build/host/fs/fat16.img build/host/fs/fat32.img

}
host_run_group write-in-place group_write_in_place
host_run_group storage group_storage
# Every legacy mode and geometry is independent; write/fsck/readback remain
# one transaction group because the latter checks depend on that write.
: > build/host/fs/crash-fsck.log
host_run_group legacy-cache build/host/fs/test_fs cache build/host/fs/fat16.img
host_run_group legacy-partition build/host/fs/test_fs partition build/host/fs/fat16.img
legacy_write() {
    local image=$1
    cp --sparse=always "$image" build/host/fs/work.img
    build/host/fs/test_fs write build/host/fs/work.img
    fsck.fat -n build/host/fs/work.img
    python3 tests/host/fs/verify.py build/host/fs/work.img
    rm build/host/fs/work.img
}
for bits in 12 16 32; do
    image="build/host/fs/fat${bits}.img"
    for mode in read fault crash txcrash; do
        host_run_group "legacy-fat$bits-$mode" build/host/fs/test_fs "$mode" "$image"
    done
    host_run_group "legacy-fat$bits-write" legacy_write "$image"
done
group_scandisk() {
# G14 ScanDisk engine: damaged mkfs.fat volumes repaired, then fsck.fat -n.
python3 -B tests/host/fs/test_scandisk.py
python3 -B tests/host/fs/test_scandisk_skip.py

}
host_run_group scandisk group_scandisk
group_crash_classifier() {
python3 tests/host/fs/test_crash_classifier.py

}
host_run_group crash-classifier group_crash_classifier
group_classify_crashes() {
python3 tests/host/fs/classify_crashes.py

}
host_run_group classify-crashes group_classify_crashes
group_format() {
run_format_tests

}
host_run_group format group_format
group_diskmgmt() {
bash scripts/test/host_diskmgmt_tests.sh
}
host_run_group diskmgmt group_diskmgmt
group_diskresize() {
# fx-diskresize: GNU parted 3.6's FAT resizer with the CiukiOS journal on
# mkfs.fat images (fsck.fat -n, mtools), power cuts, the production stack
# with a restart, and the loader's replay of a committed journal.
python3 -B tests/host/fs/test_isoresize.py
run_journal_place_tests
python3 -B tests/host/fs/test_fatresize.py
python3 -B tests/host/test_loader_resize.py
# fx-resizeowner: a provisioned C: (production ACCOUNT/OWNER) resized,
# power-cut and defragmented keeps its OWNER store and accounts.
python3 -B tests/host/security/test_resize_owner.py
# fx-accresize, fx-accextend: the acceptance cases acc-disk-resize and acc-disk-extend-big.
python3 -B tests/host/test_disk_resize.py
}
host_run_group diskresize group_diskresize
group_defrag() {
run_defrag_tests

}
host_run_group defrag group_defrag
group_startup() {
run_startup_tests

}
host_run_group startup group_startup
group_startup_image() {
run_startup_image_tests

}
host_run_group startup-image group_startup_image
group_boot_conversion() {
python3 tests/host/test_boot_conversion.py

}
host_run_group boot-conversion group_boot_conversion
group_convert() {
run_convert_tests

}
host_run_group convert group_convert
group_owner_policy() {
# sec-k02 uses this runner's existing filesystem sanitizer policy. The direct
# H02 command retains its default LeakSanitizer setting.
python3 -B -m unittest discover -s tests/host/security -p test_owner_policy.py

}
host_run_group owner-policy group_owner_policy
group_file_enforcement() {
# ---- sec-k03 H04 (one block): subject enforcement on the production VFS. ----
python3 -B -m unittest discover -s tests/host/security -p test_file_enforcement.py

}
host_run_group file-enforcement group_file_enforcement
host_run_group policy-coverage group_policy_coverage
group_runtime_protocol() {
# fx-netnbhd: sec-runtime1 production clients, CSC1 fragmentation and service
# handlers. It was in no suite, so it stopped linking unnoticed when
# fx-deskstall (9129d422b) made win32_native.c call desk_restart_*.
python3 -B -m unittest discover -s tests/host/security -p test_runtime_protocol.py

}
host_run_group runtime-protocol group_runtime_protocol
group_shell_links() { run_update_links_tests --shell-links; }
host_run_group shell-links group_shell_links
group_artifacts() {
# ---- end sec-k03 ----
python3 - <<'PY'
from pathlib import Path
root=Path('build/host/fs')
files=[p for p in root.rglob('*') if p.is_file()]
logical=sum(p.stat().st_size for p in files)
allocated=sum(p.stat().st_blocks*512 for p in files)
# 2026-10-24: 240 MB; fx-23 and G29b-d added ASan test binaries (about 7 MB each).
# 2026-10-30: 260 MB; fx-chaincache added its path and replay binaries.
# 2026-11-08: 280 MB; fx-t31 added the three-log boot-log and storage-wake ASan binaries (266.8 MB logical).
# 2026-11-09: 320 MB; img34 added the fx-ota (update, sshd, netlog), fx-notify, fx-reboot-busy and fx-l10n host binaries (288.8 MB logical).
# 2026-11-27: 450 MB; fx-vcache (write-behind phases, power cuts), fx-instwin32 (w32alias) and the late-November
# storage/installer suites (382.6-393.8 MB logical, 246-271 MB allocated: the FAT images are sparse).
assert logical<450_000_000 and allocated<450_000_000,(logical,allocated)
print(f'ARTIFACTS files={len(files)} logical_bytes={logical} allocated_bytes={allocated} limit=450000000')

PY

}
# fx-usbstick: removable media through the production mount path (GPT,
# MBR above LBA28, NTFS, exFAT when its port is linked); the 140 GiB sparse
# fixture is removed by the script before the artifact budget below.
# fx-usbstick: the Linux v6.12.118 exFAT port behind fs_ro (exfatprogs images,
# fsck.exfat -n after every write scenario).
host_run_group exfat bash tests/host/fs/exfat/run.sh
host_run_group removable-media bash tests/host/fs/removable_run.sh
# fx-usbstick round 2: 4 KiB logical-block disks (sfdisk --sector-size 4096
# tables; FAT, exFAT and NTFS with 4 KiB sectors; Linux refusal rules).
host_run_group sector4k bash tests/host/fs/sector4k_run.sh
host_run_group artifacts group_artifacts
host_summary filesystem
