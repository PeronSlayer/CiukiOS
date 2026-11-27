#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
out="$root/build/host/usb"
mkdir -p "$out"
export TMPDIR="$out"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -DCIUKI_USB_HOST -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/src/kernel/include" "$root/tests/host/usb/usb_test.c" \
    "$root/src/kernel/usb/usb_core.c" "$root/src/kernel/usb/ehci.c" "$root/src/kernel/usb/uhci.c" "$root/src/kernel/usb/usb_interrupt.c" \
    "$root/src/kernel/usb/ohci.c" "$root/src/kernel/usb/usb_hub.c" \
    "$root/src/kernel/usb/usb_hid.c" "$root/src/kernel/usb/hid_report.c" \
    "$root/src/kernel/usb/hid_input.c" "$root/src/kernel/lib/sha256.c" "$root/tests/host/usb/hid_support.c" "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/usb/usb_storage.c" "$root/src/kernel/lib/fmt.c" -o "$out/usb_test"
ASAN_OPTIONS=detect_leaks=0 "$out/usb_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -DCIUKI_USB_HOST -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/src/kernel/include" "$root/tests/host/usb/service_test.c" "$root/src/kernel/usb/ehci.c" \
    "$root/src/kernel/usb/uhci.c" "$root/src/kernel/usb/usb_interrupt.c" "$root/src/kernel/usb/ohci.c" \
    "$root/src/kernel/usb/usb_hub.c" "$root/src/kernel/usb/usb_hid.c" "$root/src/kernel/usb/hid_report.c" \
    "$root/src/kernel/usb/hid_input.c" "$root/src/kernel/lib/sha256.c" "$root/tests/host/usb/hid_support.c" \
    "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/usb/usb_storage.c" "$root/src/kernel/lib/fmt.c" -o "$out/service_test"
for mode in ready diagnostic csc-cleared empty create-failed input-create-failed hid-worker safe forced firmware none \
    shutdown shutdown-busy shutdown-stuck \
    phased-delays done-head-interleave fatal-relatched fatal-persistent fatal-reasserted fatal-gate-stuck \
    fatal-source-stuck fatal-run-stuck fatal-halt-stuck fatal-bme-stuck \
    completion-uhci-irq completion-uhci-lost completion-uhci-poll \
    completion-ohci-irq completion-ohci-lost completion-ohci-poll; do
    ASAN_OPTIONS=detect_leaks=0 "$out/service_test" "$mode"
done
# f1-51: production HID, i8042 merged queue and desktop grants on fake RAM.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -DCIUKI_USB_HOST -ffunction-sections -fdata-sections \
    -Wl,--gc-sections -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/src/kernel/include" "$root/tests/host/usb/input_grant_test.c" \
    "$root/tests/host/usb/input_queue.c" "$root/src/kernel/usb/usb_hid.c" "$root/src/kernel/usb/hid_report.c" \
    "$root/src/kernel/usb/hid_input.c" "$root/src/kernel/lib/sha256.c" "$root/tests/host/usb/hid_support.c" \
    "$root/tests/host/proc/signal_legacy.c" "$root/src/kernel/lib/fmt.c" \
    "$root/src/kernel/probes/selector.c" \
    -o "$out/input_grant_test"
ASAN_OPTIONS=detect_leaks=0 "$out/input_grant_test"

# fx-usbhid: the Linux v6.12 HID core port alone (real descriptors, fuzz),
# then end to end through usb_hid.c, the production queue and a user grant.
bash "$root/tests/host/usb/hid_linux_run.sh"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -DCIUKI_USB_HOST -ffunction-sections -fdata-sections \
    -Wl,--gc-sections -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -DCIUKI_HID_LINUX_E2E -I "$root/src/kernel/include" -I "$root/tests/host/usb" "$root/tests/host/usb/input_grant_test.c" \
    "$root/tests/host/usb/input_queue.c" "$root/src/kernel/usb/usb_hid.c" "$root/src/kernel/usb/hid_report.c" \
    "$root/src/kernel/usb/hid_input.c" "$root/src/kernel/lib/sha256.c" "$root/tests/host/usb/hid_support.c" \
    "$root/tests/host/proc/signal_legacy.c" "$root/src/kernel/lib/fmt.c" \
    "$root/src/kernel/probes/selector.c" "$root"/build/host/hid-linux/hid-*.o "$root/build/host/hid-linux/linux_port.o" \
    -o "$out/input_grant_linux_test"
ASAN_OPTIONS=detect_leaks=0 "$out/input_grant_linux_test" --linux

# f1-52: both real packet engines, BOT waiting and the real merged input queue.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -Wno-unused-function \
    -DCIUKI_USB_HOST -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/src/kernel/include" "$root/tests/host/usb/latency_test.c" \
    "$root/tests/host/usb/input_queue.c" "$root/src/kernel/usb/usb_core.c" "$root/src/kernel/usb/ehci.c" \
    "$root/src/kernel/usb/usb_hid.c" "$root/src/kernel/usb/hid_report.c" \
    "$root/src/kernel/usb/hid_input.c" "$root/src/kernel/lib/sha256.c" "$root/tests/host/usb/hid_support.c" "$root/src/kernel/usb/usb_hub.c" \
    "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/usb/usb_storage.c" "$root/src/kernel/usb/usb_interrupt.c" \
    "$root/src/kernel/usb/uhci.c" "$root/src/kernel/usb/ohci.c" "$root/src/kernel/lib/fmt.c" \
    -o "$out/latency_test"
ASAN_OPTIONS=detect_leaks=0 "$out/latency_test"

# f0-21: exact native task creation and worker loops, independent controllers.
python3 - "$root" "$out" <<'PYTHON'
from pathlib import Path
import re, sys
root, out = map(Path, sys.argv[1:])
s = (root / "src/kernel/usb/usb_core.c").read_text()
body = ""
for name in ("periodic_scan", "usb_hid_deadline", "native_now", "on_worker", "worker_phase", "worker_task_text", "worker_idle", "usb_worker_watch", "usb_worker_report", "service", "rh_timer_event", "input_service", "start_services"):
    m = re.search(r"^(?:static )?[^\n]+\b" + name + r"\([^\n]*\)\s*\{", s, re.M)
    assert m, name
    depth, end = 1, m.end()
    while depth:
        depth += (s[end] == "{") - (s[end] == "}"); end += 1
    body += s[m.start():end] + "\n"
(out / "usb_worker_replay.inc").write_text(body)
PYTHON
clang -std=c17 -O1 -g -Wall -Wextra -Werror -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
    -fsanitize=address,undefined -I "$root/src/kernel/include" -I "$out" \
    "$root/tests/host/usb/workers_test.c" -o "$out/workers_test"
ASAN_OPTIONS=detect_leaks=0 "$out/workers_test"

# fx-bc multimedia: actual PID provider with authored descriptor/control peer.
nice -n 19 clang -std=c17 -O1 -g -Wall -Wextra -Werror -DCIUKI_USB_HOST \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I "$root/src/kernel/include" "$root/tests/host/usb/force_test.c" \
    "$root/src/kernel/usb/hid_report.c" -o "$out/force_test"
ASAN_OPTIONS=detect_leaks=0 "$out/force_test"
