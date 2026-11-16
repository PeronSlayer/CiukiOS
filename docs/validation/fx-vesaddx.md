# fx-vesaddx: generic VESA display driver (X.Org VESA DDX port)

Date: 2026-11-16. Design: [vesa-ddx-port.md](../design/vesa-ddx-port.md).
Host evidence only; no image was built and no guest was booted.

## Sources

| Source | Use |
| --- | --- |
| [xf86-video-vesa 2.3.0](https://xorg.freedesktop.org/releases/individual/driver/xf86-video-vesa-2.3.0.tar.bz2), `src/vesa.c`, `src/vesa.h`, `man/vesa.man` | The driver, ported whole. Archive SHA-256 `8ed85a0e94523539d81d5ae6639fa22ceb1c1e3baf89128915db65d4d2900d7a`, equal to the staged batch |
| [xorg-server 1.7.7](https://xorg.freedesktop.org/releases/individual/xserver/xorg-server-1.7.7.tar.bz2), `hw/xfree86/vbe/vbe.c`, `vbeModes.c`, `vbe.h`, `vbeModes.h` | The VBE module the driver calls. SHA-256 `54c4d32bfeb8852adbea3ddae6981f3bc2eadb330124d9b35226c617c01926ff`; SHA-1 and MD5 equal to the [release announcement](https://lists.x.org/archives/xorg-announce/2010-May/001310.html) |
| xorg-server 1.7.7 `hw/xfree86/common/xf86Mode.c` (`xf86ValidateModes`, `xf86PruneDriverModes`, `xf86CheckModeForMonitor`), `hw/xfree86/common/xf86str.h`, `hw/xfree86/int10/xf86int10.h`, `hw/xfree86/vgahw/vgaHW.h`, `miext/shadow/shpacked.c` | Reference for the server services the glue implements (names, fields, constants, the packed shadow update loop). Not copied as code |
| [VESA BIOS Extension Core Functions Standard 3.0](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf), functions 00h to 0Bh, 10h (VBE/PM), 11h (VBE/FP), 15h (VBE/DDC) | The BIOS model of the host tests; D11, D14 and D15 of function 02h; the 6-bit DAC default |
| `third_party/xf86-video-savage-2.3.9/ciuki/xserver.h` and `build/codex/fx-savageddx-report.md` of the Savage lane (read on 2026-11-16 15:15) | Style of the shared server layer |

Windows 9x V86 and NT NTVDM are not involved: the driver calls the video
BIOS through the kernel's own BIOS VM.

## Decisions

Recorded with their reasons in the design document (screens per depth, first
use, refresh policy, monitor section, PanelID, display memory, real-mode
pages, adapters outside the PCI match table). Twelve replacements in upstream
text are listed in `third_party/xf86-video-vesa-2.3.0/PATCHES.md` and
`third_party/xorg-server-1.7.7-vbe/PATCHES.md`. Three of them correct
upstream memory errors found by the sanitizers of the host model: the mode
list allocated one byte short (B1), the mode-information copy one byte past a
255-byte structure for VBE 1.x and 2.0 (B5), a shift into the sign bit (B4).

## Host results (2026-11-16, clang, `nice -n 19`)

| Suite | Result |
| --- | --- |
| `tests/host/test_vesa_ddx.py` | 5 tests OK: upstream integrity and views; driver model 10 cases with ASan and UBSan; registry hand-off; canonical i686 flags, no FPU or SIMD instruction, undefined symbols `memcpy`, `memset`, `__udivdi3`, stack protector only; source rule |
| `tests/host/vesa_ddx_test.c` | 10 PASS: ScreenInit/SwitchMode sequences; LeaveVT/EnterVT/CloseScreen; regeneration and cache; palette and DAC; explicit refresh (DDC, 4F0Bh, CRTC block, retry, PanelID); DPMS and blank; banked windows A and B; font save/restore; adapters (PCI class, non-PCI, VBE 1.2, missing or oversized state, pruning); a transport fault at each of the BIOS calls and an allocation failure at each allocation |
| `tests/host/v86_test.c` (production `biosvm.c` and driver; `test_edid.py --v86`) | PASS, 7 270 746 checks, 0 failures |
| `test_edid.py` (default, `--target`, `--indexed`, `--native`) | PASS |
| `test_display_modes` (8), `test_selftest`, `test_savage_reset` (2), `test_display_fallback` (1), `test_accellost`, `test_firmware_records`, `test_boot_modes`, `test_normal_boot`, `test_dosvesa_pm` | OK |
| `test_display_driver_model` | 13 of 14. `test_abi_oracle` stops at `abi_layout_test.c:1458`, `CP_PAGES == 30` (Control Panel page count; no file of this lane) |
| `test_display_driver_names` | 3 of 4. `apps/control/setting_search.h:812` matches the name rule (no file of this lane) |
| `test_kernel_latency` | 15 of 16. `test_scheduler_and_sampler` does not compile at `ciuki/process.h:134` (no file of this lane) |
| `scripts/test/host_kernel_tests.sh` | Stops in the native-layout group (`native_layout_inventory.py --check-classes`, stale `apps/control` rows) and at the ABI oracle above. The groups after that point did not run in the script; the v86 build line it contains was run by hand |

`tests/host/v86_test.c` did not link on the base tree (`storage_probe_readonly`
and `storage_boot_services_start`, used by `init.c` since b50911069); two
stubs were added. The three failures called "no file of this lane" also
occur on the fork point: commit 606e38ee3 exported with `git archive` and the
three tests run there stop at the same lines.

### Windowed frame buffers (second round, 2026-11-16)

| Suite | Result |
| --- | --- |
| `test_vesa_ddx.py` | 6 tests OK (adds `fbdev_windowed_test.c`: start on the text console, mode ranking, shadow as frame buffer, presenter into the shadow, sync rounds, mode change without device window, refused layouts, failed start, safe mode and linear inventories untouched) |
| `vesa_ddx_test.c` banked case | whole-surface sync: no write for an unchanged frame, changed blocks only, forced rewrite |
| `v86_test.c` `test_window_sync` | PASS; total 7 274 694 checks, 0 failures |
| `test_edid.py --loader` | PASS: assembled `mode_validate` and `display_mode_copy` under x86emu, eight windowed scenarios; the linear rule gives the same answers as before |
| `test_loader_model` | 29 OK (adds the windowed inventory rule) |
| `fbdev_test.c` | PASS, 69 648 reference comparisons (linear path) |
| `test_boot_modes`, `test_display_modes`, `test_selftest`, `test_normal_boot`, `test_savage_reset`, `test_display_fallback`, `test_accellost`, `test_firmware_records`, `test_lock_levels`, `test_edid.py` (other modes) | OK |

The loader's second pass over the mode list (`.windowed` in `video_select`)
is assembled and its two routines are executed, but the loop itself runs
only in a real boot.

Evidence that remains for a windowed adapter (QEMU needs a VGA BIOS without
linear modes; otherwise hardware): `[display] windowed_start mode=… result=0`,
`[vesa] Setting up VESA Mode`, a visible desktop, the frame rate of the
window task, a mode change, a VGA full-screen lease and its return.

Not run: `tests/host/test_runner*`, `test_dos_calibrate`, `test_acceptance`
(runner lock), `tests/host/irq_work_replay.py` (its source list was updated).

## Evidence that remains

QEMU (lead), image with this change, serial log:

- `[vesa] driver=xf86-video-vesa-2.3.0 vbe=xorg-server-1.7.7 pci=1234:1111 class=030000 pci_match=1` at the first mode change;
- `[display] mode_driver=vesa engine_driver=swdib` at fbdev bind (standard VGA);
- `[vesa] Setting up VESA Mode 0x… (WxH)` for each mode set, and `[display] mode_path mode=… path=firmware-vbe result=0`;
- no `[vesa] set_mode … result=` record and no `[biosvm] step=failure`;
- time of the first mode change (PreInit queries every BIOS mode twice) and of a DOS full-screen entry and return, against the acceptance budgets;
- `acc-desktop-cd`, the DOS VESA suite and the self-test rows `display.fs_13`, `display.fs_101`, `display.vbe_state`.

Hardware: mode set, VGA lease and return, colour-depth change, DPMS, suspend
and resume on an adapter whose modes the VESA driver sets; `display.vbe_state`
`bytes=` below 8192 (a larger state is not saved and
`[vesa] Cannot allocate memory to save SVGA state.` appears); an indexed
full-screen DOS mode on a BIOS with a switchable DAC (colours at 8-bit
precision); an explicit refresh rate on a CRT.
