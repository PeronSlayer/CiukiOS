"""HID/PS2 -> real grant -> installed desktop -> focused application.

Run with nice -n 19; sanitizer options are inherited from the caller.
"""
# SPDX-License-Identifier: MIT
from pathlib import Path
import subprocess
import desktop_object
ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'build/host/usb'
SOURCES=['tests/host/usb/input_grant_test.c','tests/host/usb/input_queue.c',
         *('src/kernel/usb/'+n+'.c' for n in ('usb_hid','hid_report','hid_input')),
         'src/kernel/lib/sha256.c','tests/host/usb/hid_support.c',
         'tests/host/proc/signal_legacy.c','src/kernel/lib/fmt.c','src/kernel/probes/selector.c']
def build(consumer):
    OUT.mkdir(parents=True,exist_ok=True)
    binary=OUT/'input_grant_test'
    subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DCIUKI_USB_HOST',
                    '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=undefined',
                    '-I',str(ROOT/'src/kernel/include'),*(str(ROOT/p) for p in SOURCES),
                    str(consumer),'-o',str(binary)],check=True)
    return binary
if __name__=='__main__':
    subprocess.run([str(build(desktop_object.build()))],check=True)
