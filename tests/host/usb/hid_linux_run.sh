#!/usr/bin/env bash
# fx-usbhid: the Linux v6.12 HID core port on the host (ASan/UBSan), with
# the trial receiver's descriptors and Linux's own HID selftest devices.
# Also checks that the keycode table matches its generator.
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
out="$root/build/host/hid-linux"
mkdir -p "$out"
export TMPDIR="$out"
# The vendored upstream bytes are unmodified (UPSTREAM.json "modified_files" is empty).
(cd "$root/third_party/linux-hid" && sha256sum --quiet -c SHA256SUMS)
python3 -B "$root/tests/host/usb/gen_hid_keycodes.py" --check
python3 -B "$root/tests/host/usb/hid_linux_fixtures.py" "$out/linux_hid_fixtures.h"
L="$root/third_party/linux-hid"
# Linux's UBSAN leaves signed overflow alone (it builds with -fno-strict-overflow).
flags=(-std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize=signed-integer-overflow,shift
       -fno-sanitize-recover=undefined -fno-builtin
       $(python3 -B -c "import runpy;print(' '.join(runpy.run_path('$root/src/kernel/usb/hid_linux/build.py')['flags']()))"))
inc=(-I "$root/src/kernel/usb/hid_linux/include" -I "$L/include" -I "$L/include/uapi" -I "$root/src/kernel/include")
objs=()
for c in "$L"/drivers/hid/hid-core.c "$L"/drivers/hid/hid-input.c "$L"/drivers/hid/hid-generic.c \
         "$L"/drivers/hid/hid-quirks.c "$root/src/kernel/usb/hid_linux/linux_port.c"; do
    o="$out/$(basename "${c%.c}").o"
    clang -Wall -Wextra -Werror "${flags[@]}" "${inc[@]}" -c "$c" -o "$o"
    objs+=("$o")
done
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/src/kernel/include" -I "$root/tests/host/usb" -I "$out" \
    "$root/tests/host/usb/hid_linux_test.c" "${objs[@]}" -o "$out/hid_linux_test"
ASAN_OPTIONS=detect_leaks=1 "$out/hid_linux_test"
# fx-phantomclick: the production platform allocator (hid_platform.c, only its
# physical-to-host pointer line patched) under the same core objects.
sed 's/P2V(/host_p2v(/g' "$root/src/kernel/usb/hid_platform.c" > "$out/hid_platform_patched.c"
grep -q 'host_p2v(phys)' "$out/hid_platform_patched.c"
clang -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/src/kernel/include" -I "$root/tests/host/usb" -I "$out" \
    "$root/tests/host/usb/hid_platform_test.c" "$out"/hid-core.o "$out"/hid-input.o "$out"/hid-generic.o \
    "$out"/hid-quirks.o "$out"/linux_port.o -o "$out/hid_platform_test"
ASAN_OPTIONS=detect_leaks=1 "$out/hid_platform_test"
