#!/usr/bin/env bash
# Focused production DOS bridge, FAT and VFS host qualification.
set -euo pipefail
cd "$(dirname "$0")/../../.."
mkdir -p build/host/dos
source tests/host/runner.sh
group_file_api() {
rm -f build/host/dos/dos_file_api_test
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -fno-omit-frame-pointer -pthread -Isrc/kernel/include -Isrc/kernel/fs \
    -Wl,--wrap=vfs_read,--wrap=vfs_write \
    -Wl,--wrap=malloc,--wrap=calloc,--wrap=aligned_alloc,--wrap=free \
    src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/path.c \
    src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c src/kernel/fs/native_namespace.c \
    src/kernel/vm/dos_file.c src/kernel/vm/dos_file_volume.c src/kernel/vm/dos_unified.c \
    src/kernel/vm/dos_unified_ifs.c tests/host/dos_file_api_test.c \
    -o build/host/dos/dos_file_api_test
ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
    build/host/dos/dos_file_api_test "$@"

}
host_run_group file-api group_file_api "$@"
if [[ ${1:-} == --devices ]]; then host_summary dos-device-paths; exit; fi
group_device_paths() {
ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
    build/host/dos/dos_file_api_test --devices
}
host_run_group device-paths group_device_paths
group_continuation() {
ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
    build/host/dos/dos_file_api_test --continuation

}
host_run_group continuation group_continuation
group_cache_barrier() {
# A cancelled f1-84 waiter must neither steal the barrier nor advance its group.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -fno-omit-frame-pointer -pthread -Isrc/kernel/include -Isrc/kernel/fs \
    src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    tests/host/fs/cache_barrier_request_test.c -o build/host/dos/cache_barrier_request_test
ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
    build/host/dos/cache_barrier_request_test

}
host_run_group cache-barrier group_cache_barrier
group_cache_writer_kick() {
# fx-t31-ui: one storage-writer wake per wait, one schedule per write-back scan.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -fno-omit-frame-pointer -pthread -Isrc/kernel/include -Isrc/kernel/fs \
    src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    tests/host/fs/cache_writer_kick_test.c -o build/host/dos/cache_writer_kick_test
ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
    build/host/dos/cache_writer_kick_test

}
host_run_group cache-writer-kick group_cache_writer_kick
group_admission() {
# Keep H49 itself unchanged; qualify its admission contract together with
# f1-83's ticket retirement and ticket-free per-file read/seek paths.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -fno-omit-frame-pointer -pthread -Isrc/kernel/include -Isrc/kernel/fs \
    src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/fs_ro.c \
    tests/host/fs/test_vfs_admission.c -o build/host/dos/vfs_admission_test
ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
    build/host/dos/vfs_admission_test

}
host_run_group admission group_admission
group_logical_chainwalk() {
# fx-dosvm-beta1: a cold read deep into a 26 MB file on a logical provider
# (the DOS VM's private C:, 2 KiB clusters) reads each FAT sector once.
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -fno-omit-frame-pointer -pthread -Isrc/kernel/include -Isrc/kernel/fs \
    src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c src/kernel/fs/path.c \
    src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c \
    tests/host/dos/chainwalk_logical_test.c -o build/host/dos/chainwalk_logical_test
ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
    build/host/dos/chainwalk_logical_test

}
host_run_group logical-chainwalk group_logical_chainwalk
group_i686() {
# Compile the changed production units with the real i686 kernel flags. This
# is a compile-only host check: no kernel link, DOS disk or OS image build.
python3 -B - <<'PY'
import importlib.util
from pathlib import Path
import subprocess
spec=importlib.util.spec_from_file_location('kernel_flags','scripts/build_kernel.py')
k=importlib.util.module_from_spec(spec); spec.loader.exec_module(k)
for source in ('fs/vfs','fs/owner_layout_roots','vm/dos_file','vm/dos_file_vm','vm/dos_unified','vm/dos_unified_ifs','vm/dosvm_bios','vm/dosvm',
               'core/output','probes/f2_probes_desktop','probes/f3_probes_dos_conformance'):
    unit=source.rsplit('/',1)[-1]
    subprocess.run(['clang',*k.CFLAGS,'-I','src/kernel/include','-c',f'src/kernel/{source}.c',
                    '-o',f'build/host/dos/{unit}.i686.o'],check=True)
print('H50 i686: changed production units compile with kernel frame/integer flags')
PY

}
host_run_group i686 group_i686
group_failure() {
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -Isrc/kernel/include tests/host/dos_file_failure_test.c -o build/host/dos/dos_file_failure_test
# This diagnostics-only test owns no persistent fixture allocations.
ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 build/host/dos/dos_file_failure_test

}
host_run_group failure group_failure
host_summary dos-file-api
