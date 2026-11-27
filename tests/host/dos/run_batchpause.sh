#!/usr/bin/env bash
# fx-batchpause (BPAUSE): batches that wait for a key (PAUSE, CHOICE, a CALLed
# batch, a program reading the keyboard) as one armed DOS Box launch, with the
# CiukiDOS shell fork on the production VM code with libx86emu. No QEMU,
# systemd scope or OS image. See batchpause.py.
set -euo pipefail
cd "$(dirname "$0")/../../.."
if [[ ! -f /usr/include/x86emu.h ]]; then
    echo 'BPAUSE: unavailable (libx86emu development headers missing)'
    exit 1
fi
ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
    python3 -B tests/host/dos/batchpause.py </dev/null
