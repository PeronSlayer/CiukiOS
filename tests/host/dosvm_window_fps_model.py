"""fx-doswin: frame cost and frame rate of an 800x600x8 VBE game in a DOS window.

Usage: python3 -B tests/host/dosvm_window_fps_model.py BEFORE_BENCH AFTER_BENCH

BEFORE_BENCH and AFTER_BENCH are the outputs of tests/host/dosvm_present_bench
(the production kernel presenter, built before and after the change). The
model prices one window frame on the ThinkPad T23 and the Armada E500 from:

- host-measured CPU stages (kernel harvest + palette/coverage conversion +
  shared-surface rows; the DOS Box Fit pass), scaled by a stated CPU factor;
- bus stages counted exactly (UC store transactions of the desktop present)
  and priced with the E500 boot-152 records;
- the boot-152 in-game desktop records (aggregates only; no private trace).

It prints a cost table and frame rates, and asserts that the "before" model
reproduces the frame rate the boot-152 records imply (about 1 frame/s).
Host nanoseconds are not target evidence; the hardware trial is.
"""
import argparse
import re
from pathlib import Path

# Host: AMD Ryzen 7 7800X3D (5.05 GHz boost). Targets: T23 Pentium III-M
# 1133 MHz (docs/validation), E500 Pentium III 796 MHz (boot 152
# "clock_mhz=796"). IPC ratio for scalar integer loops assumed 3 (2..4 range
# printed as sensitivity): Zen 4 vs P6.
HOST_GHZ = 5.0
IPC_RATIO = 3.0
CPU = {"T23": 1.133, "E500": 0.796}

# Window geometry: the kernel presents 640x480 (vbe_render coverage of
# 800x600); the DOS Box Fit viewport shows 640x452 of it (window.h).
VIEW_W, VIEW_H, KERNEL_H = 640, 452, 480
VIEW_PX = VIEW_W * VIEW_H

# Boot 152 (E500), seven 2 s desktop turn-cost samples while Duke Nukem 3D
# ran windowed in mode 103h (boot1.log after "[dosvm-window] video ...
# vbe=103"): sums of window_ms, busy_ms, scene_px, lfb_bytes, composite_ms,
# present_ms.
E500_GAME = dict(window_ms=14542, busy_ms=13481, scene_px=3990656, lfb_bytes=10553856,
                 composite_ms=972, present_ms=5963)
# Five desktop-only samples before the game (lines 2334, 2443, 2668, 2771,
# 2861): uncontended prices of the same 24 bpp byte-store present and the
# composition.
E500_IDLE = dict(lfb_bytes=10528857, present_ms=1633, scene_px=2493237, composite_ms=258)
# T23 (Savage, write-combined LFB): kernel row present 6.33 ns a byte
# (apps/desktop/compositor.c, fx-animfluid), composed DOS rows about 50 us of
# desktop time per 640-pixel row (docs/validation/fx-doswin3.md round 3).
T23_PRESENT_NS_PER_BYTE = 6.33
T23_COMPOSE_NS_PER_PX = 50000 / 640
T23_BYTES_PER_PX = 2          # 1024x768x16 (565 rep movsd path, unchanged)
VM_SHARE = 0.5                # boot 152 windowed "[dosvm] perf busy_pm" 448..538


def bench(path):
    text = Path(path).read_text()
    def value(pattern):
        m = re.search(pattern, text)
        return int(m[1]) if m else None
    return dict(
        full=value(r"pattern=vbe-800x600x8-full .*?present_ns_per_frame=(\d+)"),
        idle=value(r"pattern=vbe-800x600x8-idle .*?present_ns_per_frame=(\d+)"),
        fit=value(r"stage=dosbox-fit .*?ns_per_frame=(\d+)"),
    )


def row_bytes_stores(address, count):
    """Stores swdib.c row_bytes issues: head bytes, dwords, tail bytes."""
    head = min((4 - address % 4) % 4, count)
    rest = count - head
    return head + rest // 4 + rest % 4


def stores_24bpp(x, width, packed):
    """UC store transactions for one 24 bpp row of `width` pixels at x."""
    if not packed:                      # pixel(): three byte stores a pixel
        return 3 * width
    dst, total = 3 * x, 0               # present_packed_row (pitch 3072 is dword aligned)
    while width:
        n = min(64, width)
        while n < width and n > 3 and (dst + 3 * n) % 4:
            n -= 1
        total += row_bytes_stores(dst, 3 * n)
        dst += 3 * n
        width -= n
    return total


def mean_stores(packed):
    return sum(stores_24bpp(x, VIEW_W, packed) for x in range(4)) / 4.0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    args = parser.parse_args()
    before, after = bench(args.before), bench(args.after)
    fit_ns = after["fit"] or before["fit"]
    assert before["full"] and after["full"] and fit_ns, "bench logs lack the fx-dosfit/fx-doswin lines"

    # Bus side: exact transaction counts.
    old_row, new_row = mean_stores(False), mean_stores(True)
    # 1920 bytes: 480 dwords, plus at most 3 head and 3 tail bytes on an unaligned x.
    assert old_row == 1920 and all(stores_24bpp(x, VIEW_W, True) <= 486 for x in range(4)), (old_row, new_row)
    idle_ns_store = E500_IDLE["present_ms"] * 1e6 / E500_IDLE["lfb_bytes"]      # byte stores
    idle_ns_px = E500_IDLE["composite_ms"] * 1e6 / E500_IDLE["scene_px"]
    game_ns_store = E500_GAME["present_ms"] * 1e6 / E500_GAME["lfb_bytes"]
    game_ns_px = E500_GAME["composite_ms"] * 1e6 / E500_GAME["scene_px"]
    frames = E500_GAME["scene_px"] / VIEW_PX
    observed_fps = frames / (E500_GAME["window_ms"] / 1000)
    other_share = (E500_GAME["busy_ms"] - E500_GAME["present_ms"] - E500_GAME["composite_ms"]) / E500_GAME["window_ms"]
    print(f"bus: 24bpp UC stores per 640-px row before={old_row:.0f} after={new_row:.2f} "
          f"ratio={new_row/old_row:.4f}")
    print(f"E500 boot152 prices: idle {idle_ns_store:.0f} ns/store {idle_ns_px:.0f} ns/px; "
          f"in game (wall, CPU shared with the VM) {game_ns_store:.0f} ns/store {game_ns_px:.0f} ns/px")
    print(f"E500 boot152 observed: {frames:.1f} full-window frames in {E500_GAME['window_ms']} ms = "
          f"{observed_fps:.2f} fps; desktop time outside present/composition {other_share:.0%} of wall")

    # In-game reconstruction: the desktop is the bottleneck (busy 93% of wall).
    def ingame_fps(store_ratio):
        present = VIEW_PX * 3 * game_ns_store * store_ratio / 1e9
        compose = VIEW_PX * game_ns_px / 1e9
        return (1 - other_share) / (present + compose)
    fps_before = ingame_fps(1.0)
    fps_after = ingame_fps(new_row / old_row)
    assert 0.5 * observed_fps <= fps_before <= 2.0 * observed_fps, (fps_before, observed_fps)
    print(f"E500 in-game reconstruction: before {fps_before:.2f} fps (observed {observed_fps:.2f}), "
          f"after {fps_after:.2f} fps (present stage x{new_row/old_row:.3f}, other desktop time unchanged)")

    print("\nUncontended frame cost, ms per full 800x600 frame (all 452 viewport rows changed)")
    print("machine  stage                      before    after")
    results = {}
    for machine, ghz in CPU.items():
        factor = HOST_GHZ / ghz * IPC_RATIO
        stages = {}
        for label, b in (("before", before), ("after", after)):
            kernel = b["full"] * factor / 1e6
            harvest = (b["idle"] or 0) * factor / 1e6
            fit = fit_ns * factor / 1e6
            if machine == "E500":
                compose = VIEW_PX * idle_ns_px / 1e6
                present = VIEW_H * (old_row if label == "before" else new_row) * idle_ns_store / 1e6
            else:
                compose = VIEW_PX * T23_COMPOSE_NS_PER_PX / 1e6
                present = VIEW_PX * T23_BYTES_PER_PX * T23_PRESENT_NS_PER_BYTE / 1e6
            stages[label] = dict(harvest=harvest, kernel=kernel, fit=fit, compose=compose, present=present)
        for stage in ("harvest", "kernel", "fit", "compose", "present"):
            print(f"{machine:7}  {stage:24} {stages['before'][stage]:8.2f} {stages['after'][stage]:8.2f}")
        tb, ta = (sum(stages[k].values()) for k in ("before", "after"))
        direct = ta - stages["after"]["compose"]
        results[machine] = (tb, ta)
        print(f"{machine:7}  {'total':24} {tb:8.2f} {ta:8.2f}   (direct present, no composition: {direct:.2f})")
        print(f"{machine:7}  fps ceiling (path only)   {1000/tb:8.1f} {1000/ta:8.1f}   direct {1000/direct:.1f}")
        print(f"{machine:7}  fps with the VM at {VM_SHARE:.0%}     {1000*(1-VM_SHARE)/tb:8.1f} "
              f"{1000*(1-VM_SHARE)/ta:8.1f}   direct {1000*(1-VM_SHARE)/direct:.1f}")
        # Partial frame: an 80-row status band = 64 kernel rows, about 60 viewport rows.
        share = 64 / KERNEL_H
        pb = share * (stages["before"]["kernel"] + stages["before"]["fit"] + stages["before"]["compose"] + stages["before"]["present"]) + stages["before"]["harvest"]
        pa = share * (stages["after"]["kernel"] + stages["after"]["fit"] + stages["after"]["compose"] + stages["after"]["present"]) + stages["after"]["harvest"]
        print(f"{machine:7}  partial frame (80-row band) {pb:6.2f} {pa:8.2f} ms")
        for ipc in (2.0, 4.0):
            f2 = HOST_GHZ / ghz * ipc
            cpu_b = (before["full"] + (before["idle"] or 0) + fit_ns) * f2 / 1e6
            cpu_a = (after["full"] + (after["idle"] or 0) + fit_ns) * f2 / 1e6
            bus_b = stages["before"]["compose"] + stages["before"]["present"]
            bus_a = stages["after"]["compose"] + stages["after"]["present"]
            print(f"{machine:7}  sensitivity IPC ratio {ipc:.0f}: total {cpu_b+bus_b:7.2f} {cpu_a+bus_a:8.2f} ms")
    assert results["E500"][1] < results["E500"][0] * 0.6 and results["T23"][1] < results["T23"][0]
    print("\nModel: CPU stages are host ns x (host GHz / target GHz) x IPC ratio; the E500 bus and")
    print("composition prices are boot-152 desktop records; T23 prices are earlier trial figures.")
    print("Not a hardware measurement: the trial records listed in build/codex/doswin-report.md decide.")


if __name__ == "__main__":
    main()
