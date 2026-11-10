#!/usr/bin/env bash
# fx-t34-dos: DOS handle read/seek cost in the DOS Box (DOSFIO), real mode
# and DOS/4GW, on the kernel-only and the monitor route, on the production VM
# code with libx86emu. No QEMU, systemd scope or OS image. See dos_fileio.py.
set -euo pipefail
cd "$(dirname "$0")/../../.."
if [[ ! -f /usr/include/x86emu.h ]]; then
    echo 'DOSFIO: unavailable (libx86emu development headers missing)'
    exit 1
fi
ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
    python3 -B tests/host/dos/dos_fileio.py </dev/null
