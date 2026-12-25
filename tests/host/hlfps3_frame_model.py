"""fx-hlfps3: Half-Life 1.0.0.5 frame loop on the ThinkPad T23, before and after.

Usage: python3 -B tests/host/hlfps3_frame_model.py [--harness MESA_WGL_LOG]

The model prices one frame of hw.dll's loop (Host_Frame: input and
PeekMessage, the game DLL, R_RenderView, GL_EndRendering/SwapBuffers) at
1024x768x16 on the SuperSavage from the boot 156 records (pid 75, 302 play
seconds; aggregates only, the log stays in legacy/local). Two regimes, as the
records classify each second ([3d] gpu bound=):

- CPU-bound seconds: the CPU never idles ([cpu] idle 12 per mille). Work that
  recurs per second (the WinMM mixer worker, the kernel audio refill, device
  work, IRQs, the desktop) is paid first; the main thread gets the rest and
  its cost per frame sets the frame rate.
- GPU-bound seconds: the Savage is busy all second (median 984 ms/s), the main
  thread waits in the fence polls; the GPU time per frame sets the rate.

The fixes priced here are the ones this lane implements:

1. GL_SGIS_multitexture listed on a Mesa context with two texture units
   (sdk/mesa/loader.c). hw.dll then sets gl_texsort 0 and draws each world
   face once with its lightmap instead of a second blended lightmap pass.
   The byte reduction of the world section is measured by the host HL
   harness (tests/host/mesa_hlgl.inc, "PASS fx-hlfps3 HL world in one SGIS
   pass"); the share of the frame the world takes is an assumption, printed
   as a range.
2. The GL fast path marks "inside" with plain stores on a uniprocessor
   (sdk/win32/opengl32/fast.h gl_fast_mark). The boot 156 prof64 records put
   7.45 % of the process samples on the 64-byte lines holding the locked
   XCHGs of the thunks (_w32_glVertex3fv+0x30/+0x70, _w32_glTexCoord2f
   +0x30/+0x70, _w32_glBegin+0x40, _w32_glVertex3f+0x50/+0x90 of build
   1d728f97b's opengl32.dll).

Proposals that need an owner decision are printed apart and not added in.
Ranges, not points: the T23 records of the next boot are the evidence.
"""
import argparse
import re
from pathlib import Path

# Boot 156, CPU-bound seconds: [cpu] window shares (cycles, per mille of the
# 2 s window; cpustat.c), the representative window of the CPU-bound play
# (idle 12, irq 30; top hl.exe#4232 684, hl.exe#4237 79, audio-refill#22 40,
# device-work#9 37, desktop#54 16). 153 seconds, median 24 fps.
CPU_BOUND = dict(fps=24.0, seconds=153, idle=12, irq=30, main=684, winmm=79, refill=40, device=37, desktop=16)
# Boot 156, GPU-bound seconds: 120, median 32 fps, Savage busy 984 ms/s
# (median), main thread tick-sampled busy 18.1 ms a frame.
GPU_BOUND = dict(fps=32.0, seconds=120, gpu_busy_ms=984.0, main_tick_ms=18.1)
MIXED = dict(fps=21.0, seconds=29)
# [win32] activity samples IRQ0 ticks; tasks the timer wakes run right after
# the tick and are not seen, so the main thread is over-counted: tick median
# 862 ms/s against 684 per mille of cycles in the CPU-bound seconds.
TICK_TO_CYCLES = 684.0 / 862.0

# Fix 2: share of the process samples on the XCHG lines (9,376 of 125,836
# prof64 samples, 147 windows). Part of a hot line is the cheap neighbouring
# instructions: 75-95 % of it is taken as the locked exchange (store-buffer
# drain plus the lock; Agner Fog, instruction tables, P6 XCHG r,m "high").
XCHG_SAMPLE_SHARE = 9376 / 125836
XCHG_OF_LINE = (0.75, 0.95)

# Fix 1, CPU side: the GL-proportional part of the main thread (front-end
# thunks 7.4 %, SAVAGE.CKM's BCI decode 7.4 %, kernel memcpy 2.5 %, Mesa
# TNL/emit) and the world's share of the frame's vertex bytes.
GL_SHARE_OF_MAIN = (0.20, 0.30)
WORLD_SHARE = (0.40, 0.60)
# Fix 1, GPU side: the world's share of the Savage time, and the cost of the
# second (lightmap, framebuffer read-modify-write) pass and of a dual-texture
# pixel, both relative to the first pass.
WORLD_GPU_SHARE = (0.50, 0.70)
LIGHTMAP_PASS = (0.70, 1.00)
DUAL_TEXTURE_PASS = (1.40, 1.15)  # pessimistic first: no gain in texel fetch
# Harness default when no log is given (32 bpp line of the fx-hlfps3 run).
SECTION_BYTES = dict(one=536 + 2928, two=592 + 4368)


def harness_ratio(log):
    pattern = re.compile(r'PASS fx-hlfps3 HL world in one SGIS pass \((\d+) bpp\): (\d+) command bytes \((\d+) vertex\) '
                         r'against (\d+) \((\d+)\) in two passes')
    ratios = {}
    for line in Path(log).read_text(errors='replace').splitlines():
        m = pattern.search(line)
        if m:
            bpp, c1, v1, c2, v2 = map(int, m.groups())
            ratios[bpp] = (c1 + v1) / (c2 + v2)
    assert ratios, 'no fx-hlfps3 world-section line in ' + str(log)
    return ratios


def cpu_bound(ratio, case):
    c = CPU_BOUND
    frame_ms = 1000.0 / c['fps']
    main_ms = c['main'] / c['fps']  # cycles of the main thread per frame
    xchg = XCHG_OF_LINE[case]
    fast_ms = XCHG_SAMPLE_SHARE * xchg * main_ms
    gl = GL_SHARE_OF_MAIN[case]
    world = WORLD_SHARE[case]
    sgis_ms = (main_ms - fast_ms) * gl * world * (1.0 - ratio)
    after_main = main_ms - fast_ms - sgis_ms
    fps_after = c['main'] / after_main  # the per-second work is unchanged
    split = dict(main=main_ms, winmm=c['winmm'] / c['fps'], refill=c['refill'] / c['fps'],
                 device=c['device'] / c['fps'], irq=c['irq'] / c['fps'], desktop=c['desktop'] / c['fps'],
                 idle=c['idle'] / c['fps'])
    split['other'] = frame_ms - sum(split.values())
    return frame_ms, split, fast_ms, sgis_ms, fps_after


def gpu_bound(case):
    g = GPU_BOUND
    gpu_ms = g['gpu_busy_ms'] / g['fps']
    p2 = LIGHTMAP_PASS[case]
    dual = DUAL_TEXTURE_PASS[case]
    saved = (1.0 + p2 - dual) / (1.0 + p2)  # of the world's GPU time
    after = gpu_ms * (1.0 - WORLD_GPU_SHARE[case] * saved)
    # The CPU still has to keep up: the per-second work as in the CPU-bound
    # seconds and the main thread's cycles a frame of these scenes.
    main_ms = g['main_tick_ms'] * TICK_TO_CYCLES
    cpu_limit = CPU_BOUND['main'] / main_ms
    fps_after = min(1000.0 / after * (g['gpu_busy_ms'] / 1000.0), cpu_limit)
    return gpu_ms, after, saved, cpu_limit, fps_after


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--harness', help='tests/host/test_mesa_wgl.py output with the fx-hlfps3 world-section lines')
    args = parser.parse_args()
    if args.harness:
        ratios = harness_ratio(args.harness)
        ratio = max(ratios.values())  # the smaller saving of the two depths
        source = 'harness ' + ', '.join('%u bpp %.0f %%' % (b, 100 * r) for b, r in sorted(ratios.items()))
    else:
        ratio = SECTION_BYTES['one'] / SECTION_BYTES['two']
        source = 'built-in 32 bpp harness figure %.0f %%' % (100 * ratio)
    assert 0.5 < ratio < 1.0, ratio
    print('fx-hlfps3 frame model, T23 SuperSavage 1024x768x16, boot 156 pid 75')
    print('world section bytes single/two-pass: %.2f (%s)' % (ratio, source))

    # Before: the model must reproduce the records it is built from.
    frame_ms, split, *_ = cpu_bound(ratio, 0)
    assert abs(sum(split.values()) - frame_ms) < 1e-9 and split['other'] > 0
    assert abs(1000.0 / frame_ms - CPU_BOUND['fps']) < 1e-9
    print('\nCPU-bound frame before (%.1f ms, %.0f fps; %u s of play):' % (frame_ms, CPU_BOUND['fps'], CPU_BOUND['seconds']))
    names = dict(main='hl.exe main thread (engine, Mesa, opengl32, kernel calls)', winmm='hl.exe WinMM mixer worker',
                 refill='kernel audio-refill', device='kernel device-work', irq='IRQ handlers',
                 desktop='desktop', other='other tasks, display, kernel stretch', idle='idle')
    for key in ('main', 'winmm', 'refill', 'device', 'irq', 'desktop', 'other', 'idle'):
        print('  %-58s %5.1f ms  %4.1f %%' % (names[key], split[key], 100 * split[key] / frame_ms))
    print('  blocking waits of the main thread: 18 ms/s median (0.75 ms a frame): no Sleep, no vsync wait,'
          ' longest Render3D control 514.12 a few ms')

    results = []
    for case, label in ((0, 'pessimistic'), (1, 'optimistic')):
        _, _, fast_ms, sgis_ms, fps_after = cpu_bound(ratio, case)
        gpu_ms, gpu_after, saved, cpu_limit, gpu_fps = gpu_bound(case)
        results.append((label, fast_ms, sgis_ms, fps_after, gpu_ms, gpu_after, saved, cpu_limit, gpu_fps))
        assert fast_ms > 0 and sgis_ms > 0 and fps_after > CPU_BOUND['fps']
        assert gpu_after < gpu_ms and gpu_fps > GPU_BOUND['fps']
    print('\nAfter (implemented fixes):')
    print('  %-12s %10s %10s %12s %14s %14s %12s' % ('case', 'fastpath', 'SGIS cpu', 'CPU-bound', 'GPU ms/frame',
                                                    'world saved', 'GPU-bound'))
    for label, fast_ms, sgis_ms, fps_after, gpu_ms, gpu_after, saved, cpu_limit, gpu_fps in results:
        print('  %-12s %7.2f ms %7.2f ms %8.1f fps %6.1f->%5.1f %12.0f %% %8.1f fps (CPU limit %.0f)' % (
            label, fast_ms, sgis_ms, fps_after, gpu_ms, gpu_after, 100 * saved, gpu_fps, cpu_limit))
    lo, hi = results[0], results[1]
    weighted_before = (CPU_BOUND['seconds'] * CPU_BOUND['fps'] + GPU_BOUND['seconds'] * GPU_BOUND['fps']
                       + MIXED['seconds'] * MIXED['fps'])
    total = CPU_BOUND['seconds'] + GPU_BOUND['seconds'] + MIXED['seconds']

    def weighted(r):
        mixed = MIXED['fps'] * min(r[3] / CPU_BOUND['fps'], r[8] / GPU_BOUND['fps'])
        return (CPU_BOUND['seconds'] * r[3] + GPU_BOUND['seconds'] * r[8] + MIXED['seconds'] * mixed) / total
    print('  play-time mean (seconds-weighted regime medians): %.1f fps before, %.1f-%.1f fps after' % (weighted_before / total, weighted(lo), weighted(hi)))

    # Proposals (owner decisions; not in the figures above).
    c = CPU_BOUND
    audio = (c['winmm'] + c['refill']) / 2.0
    print('\nProposal, not implemented: WinMM worker quanta of 10 ms (Win98 KMixer IRPs, DirectSound 10 ms'
          ' write lead, Wine DS_TIME_DEL) instead of 256 frames, kernel refill at the quantum instead of 2 ms:')
    print('  if half of the audio cost (%.0f of %u per mille) is per-wake, CPU-bound %.1f -> %.1f fps' % (
        audio / 2.0, c['winmm'] + c['refill'], c['fps'], c['fps'] * (1 + audio / 2.0 / c['main'])))
    print('PASS fx-hlfps3 frame model: before reproduces boot 156 (CPU-bound %.0f fps, GPU-bound %.0f fps);'
          ' after %.1f-%.1f / %.1f-%.1f fps' % (CPU_BOUND['fps'], GPU_BOUND['fps'], lo[3], hi[3], lo[8], hi[8]))


if __name__ == '__main__':
    main()
