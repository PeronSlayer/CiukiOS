# Translated reference models

These three adapters are frozen host-only references from the implementation
before `fx-netport` selected whole Linux translation units. `net_test.c` uses
them to retain its independent register/DMA model regressions; they are never
kernel build inputs. The original copyrights/licenses remain in each file.
Shared descriptor/PHY constants still live beside the other historical driver
helpers under `src/kernel/drivers/` for the reference models.

Production `net_forcedeth.c`, `net_r8169.c` and `net_sis900.c` are thin native
callbacks. `netlinux_run.py` compiles those exact entry points and the complete
original Linux units, executes the native callback and lifecycle models, and
checks donor integrity, admission and symbol uniqueness. Passing a reference
model alone is not evidence for the original-unit production path.
