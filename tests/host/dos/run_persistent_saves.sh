#!/usr/bin/env bash
# Production persistent DOS data tests, ASan/UBSan and default leak detection.
set -euo pipefail
cd "$(dirname "$0")/../../.."
mkdir -p build/host/dos
python3 -B - <<'PY'
from pathlib import Path
source=Path('src/kernel/vm/dosvm.c').read_text()
stop=source[source.index('int dosvm_stop('):source.index('\nstatic bool wake_condition(')]
destroy=source[source.index('int dosvm_destroy('):source.index('\n/* A game creation keeps its reservation')]
owner_publish='static void owner_publish(struct dosvm *v, struct task *t) { v->task = t; }\n'  # production keeps an owner cache beside v->task
Path('build/host/dos/durability_destroy.inc').write_text(owner_publish+stop+destroy)
PY
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -ffunction-sections -fdata-sections -fno-omit-frame-pointer -pthread -Isrc/kernel/include \
    -include tests/host/dos/durability_cpu_shim.h \
    -c src/kernel/vm/dosvm_disk.c -o build/host/dos/durability_disk.o
clang -DFS_HOST -D_POSIX_C_SOURCE=200809L -std=c17 -Wall -Wextra -Werror \
    -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -Wl,--wrap=vfs_stat,--wrap=dos_save_commit,--wrap=dos_save_writeback,--wrap=vfs_journal_write,--wrap=vfs_journal_append,--wrap=fat_transaction_run,--wrap=vfs_write -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -fno-omit-frame-pointer -pthread -Isrc/kernel/include -Isrc/kernel/fs -Ibuild/host/dos \
    src/kernel/fs/fs_port.c src/kernel/fs/blkreq.c src/kernel/fs/cache.c \
    src/kernel/fs/path.c src/kernel/fs/fat.c src/kernel/fs/vfs.c src/kernel/fs/fs_ro.c \
    src/kernel/fs/partition.c src/kernel/drivers/blkpart.c src/kernel/lib/sha256.c \
    src/kernel/vm/dos_save.c src/kernel/vm/dos_save_store.c src/kernel/vm/dosvm_saves.c src/kernel/vm/dosvm_titles.c src/kernel/vm/dos_titles.c src/kernel/fs/program_tree.c src/kernel/vm/dos_file_volume.c src/kernel/vm/dos_identity.c \
    src/kernel/vm/dos_file.c src/kernel/vm/dos_unified.c src/kernel/vm/dos_unified_ifs.c \
    src/kernel/lib/fmt.c \
    tests/host/dos/durability_provider.c tests/host/dos/durability_teardown.c build/host/dos/durability_disk.o \
    tests/host/dos/persistent_saves_test.c -o build/host/dos/persistent_saves_test
# Preserve caller sanitizer options while always retaining the failure gate.
# No leak-detection override is supplied by the script.
ASAN_OPTIONS="${ASAN_OPTIONS:+$ASAN_OPTIONS:}halt_on_error=1" UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
    build/host/dos/persistent_saves_test "$@"
