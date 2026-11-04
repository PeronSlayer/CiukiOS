#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
out="$root/build/host/joystick"
mkdir -p "$out/settings"
export TMPDIR="$out"
source "$root/tests/host/runner.sh"
group_storage() {
clang -D_POSIX_C_SOURCE=200809L -std=c17 -O1 -g -Wall -Wextra -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/src/kernel/include" "$root/tests/host/joystick/storage_test.c" \
    "$root/src/kernel/drivers/joystick_storage.c" "$root/src/kernel/lib/fmt.c" -o "$out/storage_test"
"$out/storage_test"

}
host_run_group storage group_storage
group_persistence() {
clang -D_POSIX_C_SOURCE=200809L "-DDOSBOX_SETTINGS_DIR=\"$out/settings\"" -std=c17 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
    -Wl,--gc-sections -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -include "$root/tests/host/joystick/shim.h" -I "$root/src/kernel/include" \
    "$root/tests/host/joystick/persistence_test.c" "$root/src/kernel/drivers/joystick_settings.c" "$root/src/kernel/lib/fmt.c" "$root/src/kernel/drivers/gameport.c" \
    "$root/src/kernel/drivers/joystick_virtual.c" "$root/src/kernel/usb/hid_input.c" "$root/src/kernel/lib/sha256.c" \
    "$root/src/kernel/vm/dosvm_joystick.c" "$root/src/kernel/vm/v86.c" \
    "$root/src/kernel/vm/dosvm_pic.c" -o "$out/persistence_test"
"$out/persistence_test"

}
host_run_group persistence group_persistence
group_joystick() {
clang -D_POSIX_C_SOURCE=200809L "-DDOSBOX_SETTINGS_DIR=\"$out/settings\"" -std=c17 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
    -Wl,--gc-sections -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -include "$root/tests/host/joystick/shim.h" -I "$root/src/kernel/include" \
    "$root/tests/host/joystick/joystick_test.c" "$root/src/kernel/drivers/gameport.c" \
    "$root/src/kernel/drivers/joystick_virtual.c" "$root/src/kernel/usb/hid_input.c" "$root/src/kernel/lib/sha256.c" \
    "$root/src/kernel/vm/dosvm_joystick.c" "$root/src/kernel/vm/v86.c" \
    "$root/src/kernel/vm/dosvm_pic.c" -o "$out/joystick_test"
"$out/joystick_test"

}
host_run_group joystick group_joystick
group_identity() {
# Instrument the production topology traversal; no model hook in the kernel.
python3 - "$root" "$out" <<'PY'
from pathlib import Path
import sys
root,out=map(Path,sys.argv[1:])
source=(root/'src/kernel/usb/hid_input.c').read_text()
loop='while (p->parent) {'
assert source.count(loop)==1
source='void joystick_identity_model_link(void);\n'+source.replace(loop,loop+' joystick_identity_model_link();')
(out/'identity_hid_input.c').write_text(source)
PY
clang -D_POSIX_C_SOURCE=200809L -DJOYSTICK_IDENTITY_TEST -std=c17 -O1 -g -Wall -Wextra -Werror \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -Wl,--wrap=sha256 -Wl,--wrap=usb_hid_query \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -include "$root/tests/host/joystick/shim.h" -I "$root/src/kernel/include" \
    "$root/tests/host/joystick/identity_test.c" "$root/src/kernel/drivers/gameport.c" \
    "$out/identity_hid_input.c" "$root/src/kernel/lib/sha256.c" -o "$out/identity_test"
"$out/identity_test"
}
host_run_group identity group_identity
host_summary joystick
