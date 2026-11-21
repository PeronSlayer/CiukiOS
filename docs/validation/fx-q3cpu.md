# fx-q3cpu — Quake III CPU cost on the T23: profile, Mesa's x86 assembly, per-frame overheads

Date: 2026-11-21. Base: `wt/beta-img53L` at `cbe9ce787`. Directive:
`docs/directives/fx-q3cpu.md`. Host tests only: no QEMU, no image build, no
hardware run in this lane. The fps figures in section 6 are a model, not a
measurement.

## 1. Profile of the trial timedemo (step 1)

Source: netlog `boot-000048-d44cde08` (private, read in place). Build
`14e547fde04e`. Between that build and `cbe9ce787`, `git diff` shows no change
under `sdk/win32`, `sdk/mesa`, `scripts/win32` or `third_party`.

**Symbols.** The Win32 builtins of the `wt/beta-img53L` image build
(`c3fa2e3cf`, same sources) were re-linked from their own objects with
`/map`. The re-linked `opengl32.dll` (sha256 `b992a693…`, base `0x710a0000`)
and `user32.dll` (`e23b98dc…`, base `0x70450000`) are byte-identical to the
built ones. A second link with `/debug:symtab /opt:ref /opt:icf` has the
same `.text` size and instruction stream and also names the static
functions. ntdll (`0x70000000`) and Wine's msvcrt (`0x748f0000`) were
resolved from their export tables. Kernel pages are counted as one group:
`src/kernel` changed between the trial build and the base, so `VMM.ELF`
offsets are not exact.

**Window.** The timedemo seconds of pid 19 (netlog lines 8527–10140):
67 seconds and 42 003 samples, of which 37 497 user and 4 506 kernel. The
per-second `top=` lists the 10 hottest 4-KiB pages and covers 46.1 % of the
samples. The rest are spread over pages that never reach a top 10. So the
module shares below are lower bounds.

| Module | Samples in the top-10 pages | Share | Hot functions on those pages |
| --- | ---: | ---: | --- |
| ntdll.dll | 8 978 | **21.4 %** | page `0x7000e000` alone: `RtlAllocateHeap`/`RtlFreeHeap` (segment walk `owner()`, `bin_take`) |
| user32.dll | 3 142 | 7.5 % | `0x704da000` (5.5 %): `w32_copy`/`w32_fill` byte loops (user32's `memcpy`/`memset`), `__chkstk`, `desk_notify_messages`, `w32r_*`; `0x70470000` (1.9 %): `u32_display_cache`, `w32_user_display_poll/clip/lease` |
| opengl32.dll (Mesa) | 2 341 | ≥5.6 % | TNL `emit_*` vertex emitters, `_tnl_draw_prims`, `cliptest_points*`, `transform_points*`, `_mesa_update_state_locked`, `savage_run_render` |
| quake3.exe | 2 205 | ≥5.2 % | game code (no symbols) |
| msvcrt.dll (Wine 10) | 1 724 | 4.1 % | page `0x7493d000`: `memmove`, `memset` |
| kernel | 759 | ≥1.8 % | |
| user shared page `0x7ffe0000` | 197 | 0.5 % | system-call gate |

Per second in the same window: 20.0 frames (13–30). `[3d] cpu` gives
game threads 540.7 ms, display worker 207.2 ms and desktop 42.1 ms.
`[3d] calls` gives 1 690 system calls (84 per frame), user 556 ms and kernel
66 ms. `[3d] control` gives 568 Render3D controls (28 per frame) with
73.2 ms of verification. `[3d] vm` gives 196 one-page runtime allocations,
each released again (W32_VM ops 3.0/4.0, about 10 ms of syscalls a second).
Per frame that is 27.0 ms of game CPU and 10.4 ms of display-worker CPU.

The largest CiukiOS-owned cost is the ntdll heap. Its segment lookup
`owner()` walked the whole segment list. Each `RtlFreeHeap` called it six
times (block, both neighbours and three more in `free_locked`), and each
call touches one header page per segment. Two more list walks found the
initial segment. Quake III's process heap holds Mesa's texture images, and
every image of 64 KiB or more gets its own growth segment, so there are
hundreds of segments. Mesa 7.11.2 TNL allocates and frees conversion space
on every draw (`t_draw.c` `get_space`/`free_space`), which is upstream
behaviour.

## 2. Mesa 7.11.2's x86 assembly with runtime CPU selection (step 2)

### 2.1 Upstream facts

Sources: the official release `MesaLib-7.11.2.tar.bz2` (sha256
`57746aa8…`, the archive recorded in `third_party/mesa-7.11.2/UPSTREAM.json`;
URL https://archive.mesa3d.org/older-versions/7.x/7.11.2/MesaLib-7.11.2.tar.bz2).
freedesktop.org's GitLab refuses automated fetches, so the build files were
read from this archive.

- `configure.ac` 403–489. `--enable-asm` is the default. For `i?86` on
  `linux*`/`*freebsd*`/`dragonfly*`/`*netbsd*`, `asm_arch=x86` gives
  `ASM_FLAGS="-DUSE_X86_ASM -DUSE_MMX_ASM -DUSE_3DNOW_ASM -DUSE_SSE_ASM"`,
  `MESA_ASM_SOURCES='$(X86_SOURCES)'` and `GLAPI_ASM_SOURCES='$(X86_API)'`.
  Lines 416–423 turn the assembly off when cross compiling, only because
  `gen_matypes` must run.
- `configs/linux-dri-x86`: the same three variables.
- `src/mesa/sources.mak` 268–295: `ASM_C_SOURCES` (already part of
  `MESA_SOURCES`) and `X86_SOURCES` (17 `.S` files).
  `src/mapi/glapi/sources.mak` 12–13: `X86_API = glapi_x86.S`.
- `src/mesa/x86/Makefile`: `matypes.h` is the output of `gen_matypes`,
  built with the Mesa headers.
- `src/mesa/SConscript` 380–452 and `src/mapi/glapi/SConscript` 49–75: the
  same flags and file lists for `machine == 'x86'`. Both are gated on
  `env['gcc'] and env['platform'] != 'windows'`. `src/mesa/Makefile.mgw`
  133–136 enables them for MinGW with `X86=1`, and its header (line 33)
  says that setting "can't work". This port is the Linux DRI driver, built
  for a PE container with clang's GNU assembler, so the Linux configuration
  applies (AGENTS.md driver rule 3).
- `src/mesa/x86/common_x86.c`. `_mesa_get_x86_features` probes CPUID
  (EFLAGS.ID, leaf 1 EDX, leaf 0x80000001) for FPU, CMOV, MMX, SSE, SSE2,
  3DNow!, 3DNow!+ and MMX+, and honours `MESA_NO_ASM`, `MESA_NO_MMX`,
  `MESA_NO_3DNOW` and `MESA_NO_SSE`. `_mesa_check_os_sse_support` checks the
  OS on FreeBSD/NetBSD/OpenBSD (sysctl) and WIN32 (SEH probe). Elsewhere,
  Linux included, it leaves SSE on ("all 2.4 (and later) Linux kernels
  provide full SSE support on all processors that expose SSE via the CPUID
  mechanism"). The PE build undefines `_WIN32`/`WIN32`
  (`sdk/mesa/compat-pe/pe_config.h`), so it takes the Linux path.
  `x86_xform.c` installs the x87 transforms when any feature bit is set,
  then the 3DNow! set on `cpu_has_3dnow` and the SSE set on `cpu_has_xmm`.
  `tnl/t_vertex.c` 529–531 adds the SSE vertex-emit code generator
  (`t_vertex_sse.c`, `x86/rtasm/x86sse.c`). `main/imports.h` 285–380 uses
  x87 `fistp` for IROUND/IFLOOR/ICEIL. `savagetris.c` 78 and
  `tnl_dd/t_dd_triemit.h` 9 copy vertices with `rep movsl`.

### 2.2 Operating-system support (CiukiOS)

Intel SDM Vol. 3A, chapter 13.1 ("operating system support for SSE"): the
OS sets CR4.OSFXSR (bit 9) and saves state with FXSAVE/FXRSTOR on task
switches. It sets CR4.OSXMMEXCPT (bit 10) to receive #XM. Without
OSFXSR, SSE instructions raise #UD. `src/kernel/core/fpu.c` does this:

- `policy_cr4` sets OSFXSR|OSXMMEXCPT for Win32 tasks when CPUID has FXSR
  and SSE. `fpu_task_switch` changes CR4 only when the next task's
  personality differs.
- `fpu_handle_nm` saves the outgoing owner and restores the incoming task
  with FXSAVE/FXRSTOR (FNSAVE/FRSTOR without FXSR). The XMM registers and
  MXCSR are part of the per-task image. Win32 tasks start from an image with
  MXCSR `0x1F80` and FCW `0x027F`.
- Native ELF tasks run with OSFXSR clear. For that reason the assembly is on
  only in the PE build (`sdk/mesa/build.py`: `x86_asm` defaults to `pe`).
  Native SDK and host builds keep the C paths unless asked.
- CiukiOS uses 32-bit non-PAE paging (no NX), so the heap memory used by
  Mesa's code generator is executable. That matches the `malloc` fallback in
  upstream `main/execmem.c` and `mapi/u_execmem.c` for this platform.

Paths per baseline CPU (`docs/design/hardware-baseline.md`), all chosen at
run time from one image:

| CPU | CPUID features used | Mesa paths |
| --- | --- | --- |
| Pentium Pro | FPU, CMOV | x87 assembly transforms and clip tests |
| Pentium II, Celeron (Mendocino) | + MMX | x87 transforms; MMX span readers and blend (software paths) |
| Pentium III, T23 Pentium III-M, Celeron (Coppermine), VIA C3 Nehemiah | + SSE (FXSR) | SSE transforms and normals, SSE vertex-emit code generation |
| Pentium 4 | + SSE2 | as Pentium III; SSE2 span reader |
| Athlon, Duron (pre-XP) | MMX, 3DNow!, 3DNow!+ | 3DNow! transforms and normals |
| Athlon XP | + SSE | 3DNow! and SSE sets (SSE installed last, as upstream) |

With `MESA_NO_ASM` set in the environment, every CPU uses the C paths.

### 2.3 Build (`sdk/mesa/build.py`, `scripts/win32/opengl32.py`)

- `X86_ASM_FLAGS` and `x86_sources()` read `X86_SOURCES` and `X86_API` from
  the upstream make files, as the other source lists do. That is 18 files.
- **matypes.h without running a target program.** `matypes()` parses
  `gen_matypes.c`'s `main()`; it fails closed if `main()` holds anything
  else. The target compiler, with the library's own flags, evaluates each
  `OFFSET`/`SIZEOF`/`DEFINE` value into an array, and the values are read
  back from its `-S` output. The text is what the `printf` calls write. The
  PE header has the MSVC-target struct layout. For example `CTX_DRIVER_CTX`
  is 900 and `CTX_LIGHT_ENABLED` 39 860.
- The assembler gets every `-D`/`-U` of the C flags (upstream assembles with
  its CFLAGS). This matters: without `PTHREADS`, the host's `glapi_x86.S`
  emitted 16-byte stubs while C computed 32-byte spacing, and
  `glGetIntegerv` reached the wrong stub. The host test found this.
  `-D__STDC__=1` is added because GCC's preprocessor defines it for `.S`
  files and clang's does not, and `assyntax.h` 80–86 otherwise pastes names
  with `x/**/y`.
- **COFF.** For the PE target, `-D__MINGW32__=1` selects upstream's own COFF
  branch: `assyntax.h` `GLNAME` adds the C underscore (258–262), `HIDDEN` is
  empty (1738–1744), and `glapi_x86.S` `GLOBL_FN` has no ELF `.type`.
  `read_rgba_span_x86.S` does not use `assyntax.h` and is empty under
  `__MINGW32__` (its line 34), while `spantmp2.h` still calls it. So it is
  built from a checked copy (`adapt_asm`): the guard drops `__MINGW32__`, the
  11 ELF-only `.hidden`/`.type`/`.size` lines are removed, and the 8 C names
  get the COFF underscore. Any other upstream text fails the build.
- **ISA audit.** SIMD instructions are allowed in Mesa's x86 assembly objects
  (Intel SDM vol. 1 ch. 9–11; AMD 3DNow! Technology Manual 21928; CPUID probe
  `pushfl`/`popfl`) and nowhere else in Mesa. Two exceptions: the `emms` that
  ends upstream's `ReadRGBASpan_MMX/_SSE/_SSE2` (`spantmp2.h` 459–463,
  installed only on CPUID MMX/SSE), and `via_sse_memcpy`. Nothing calls the
  latter (`via_tex.c` 928 and `via_tris.c` 58 are `#if 0`), and the link map
  must show it is not in the DLL. C code generation is unchanged:
  `-march=pentiumpro -mno-sse -mno-sse2 -mno-mmx`.
- Result: `opengl32.dll` is 0x5fe000 bytes (was 0x603000), sha256
  `89b125a7…` at base `0x710a0000` (with the section 3.2 `bytes.c`), built from all 541 translation units in
  about 66 s. Builtins placed after it (glu32, tapi32, …) move down 64 KiB.
  No base of those is pinned in `config/`.

### 2.4 Host evidence (`tests/host/test_mesa_x86asm.py`)

1. `matypes()` with the i686 ELF flags equals the output of upstream
   `gen_matypes.c` compiled with the same flags and run (91 definitions).
   The PE header has the same names.
2. All 18 files, assembled for COFF as above, have the instruction streams
   of the pristine files assembled as upstream does on Linux (i386 ELF, same
   defines and `matypes.h`, non-PIC as the PE image). Every global gets the
   COFF underscore.
3. The real Mesa savage → DRI → WGL replay (`tests/host/mesa_wgl_test.c`),
   built for i686 with the assembly, passes three times: with the SSE paths
   this host's CPUID selects, with `MESA_NO_ASM`, and with `MESA_NO_SSE`
   (x87 assembly).

`tests/host/q3mesa_bench.py x86asm` (i686, host Ryzen 7 7800X3D, best of 3;
a microbenchmark, not a gate):

| Build | ns per glDrawElements | ns per triangle |
| --- | ---: | ---: |
| PE-equivalent C flags (`ciukios`) | 2 169–2 188 | 81.9–83.3 |
| + Mesa x86 assembly, SSE selected | 2 293–2 324 | 70.6–72.1 |
| same binary, `MESA_NO_SSE` (x87 assembly) | 2 283–2 296 | 83.4–84.4 |
| same binary, `MESA_NO_CODEGEN` | 2 282–2 509 | 75.4–81.9 |
| same binary, `MESA_NO_ASM` | 2 156–2 184 | 86.6–87.7 |

On this host the SSE paths save about 14 % per triangle and cost about 5 %
per draw. The x87 assembly is about level with the compiler's x87 code.
The Pentium III's x87 unit is relatively slower than a Zen 4's, so the
per-triangle gain there should be larger. That is not measured.

## 3. CiukiOS per-frame overheads removed (step 3)

### 3.1 ntdll heap (`sdk/win32/ntdll/heap.c`)

- `owner()` binary-searches an address-sorted segment index, which grows by
  doubling through the same services allocator. `find()` checks the
  physical neighbours against the segment it found. Segments never overlap,
  so this is the former `owner(x) == s`. `RtlFreeHeap` and
  `RtlReAllocateHeap` pass that segment to `free_locked`.
- The initial segment is remembered, so there is no list walk on each free.
- The retained-free total (RETAINED_FREE, fx-q3mesa) is a running sum. The
  scan for the smallest kept segment runs only when something must be
  returned. A kept segment stops counting when its only block is allocated.
- Each bin keeps an upper bound of its capacities. A bin that cannot hold
  the request is skipped, and a walk that finds nothing makes the bound
  exact. The block chosen is the same as before.

Windows and Wine find a block's segment from its header in constant time.
NT's `HEAP_ENTRY.SegmentIndex` indexes `HEAP.Segments[]`. This heap keeps
its foreign-pointer rejection (an index lookup instead of a header field)
and its decisions.

Evidence: `tests/host/win32/heap_scale_test.c`, run by
`tests/host/win32/test_kernel32.py`.

- **Differential test.** The previous heap (`heap_oracle.c`, frozen from
  `cbe9ce787`) and the new one run identical random streams: alloc,
  zeroing, free, double free, realloc in place, size, interior and foreign
  pointers. Segments are placed at random addresses, so index order is not
  creation order. Every live block is compared as (segment ordinal,
  offset), along with every map and unmap decision. The streams run with
  plain, tail-checking and free-checking heaps, under ASan and UBSan.
- **Mutation check.** Dropping the kept-bytes decrement, or skewing the
  binary search, makes the test fail.
- **Timing** (i686 `-O2`, ns per free+alloc pair of small blocks):

| Live growth segments | Previous heap | New heap | Ratio |
| ---: | ---: | ---: | ---: |
| 16 | 186 | 74 | 2.5× |
| 128 | 2 045 | 164 | 12.5× |
| 600 | 8 451 | 517 | 16.3× |

The remaining growth with the segment count is first-fit scanning inside a
logarithmic bin: 45 list steps per pair at 600 segments, against 4 at 16.
That is the block-choice policy, kept unchanged on purpose (section 7).

### 3.2 Built-in DLL `memcpy`/`memset` (`sdk/win32/services/bytes.c`)

`w32_copy` and `w32_fill` copied one byte per iteration. They are user32's
`memcpy` and `memset` (`user32/runtime.c` 533–540), and every built-in that
links `bytes.c` uses them. They now move aligned 32-bit words, unrolled by
four, and only when source and destination share their alignment. Words go
in the same forward order and every load may alias every earlier store, so
the result equals the byte loop for every input, overlapping ones included.
`tests/host/win32/bytes_equivalence_test.c` checks 115 200 cases (24×24
alignments, lengths 0–199, disjoint and overlapping, both directions) on
x86-64 and i686. The PE objects contain no libcall (`-fno-builtin`).

### 3.3 Not changed, with the per-frame comparison

- **Wine msvcrt `memmove`/`memset` (4.1 %).** This is the reused Wine 10
  DLL, pinned in `config/wine-upper.json`. Mesa's own `memcpy` calls land
  there, as they would under Wine.
- **Render3D: 28 controls and about 84 system calls per frame, plus 10.4 ms
  of display-worker CPU per frame.** Each control is a DRM command-buffer
  ioctl, verified in the kernel and fed to the Savage BCI by PIO. Linux's
  savage DRM does the same in `savage_bci_cmdbuf` (verification, then
  fake-DMA copy within the ioctl; fx-savageagp found command DMA off
  upstream on the SuperSavage). Windows 98's S3 ICD avoids the per-submit
  kernel verify. Neither change is a CPU fix in this lane (decision 2).
- **196 one-page runtime allocations a second.** About 10 per frame, about
  1 % of the CPU. The 4-KiB profile cannot attribute them (decision 3).
- **user32's display snapshot (1.9 %).** `u32_display_cache()` rewrites all
  512 window slots with sequentially consistent stores on every call. The
  GL lease path returns early while the mode is unchanged. Its callers per
  frame need the 64-byte profile (decision 3).

## 4. Hardware procedure for the lead (games.q3 self-test)

1. Build the canonical image from the integrated tree (`make build-full`
   under the usual scope). The build log must show
   `Mesa Savage: 541 translation units` and an `opengl32.dll` from the
   x86-assembly build, which `opengl32-audit.json` names in its `dispatch`
   field.
2. Run the T23 self-test item `games.q3.timedemo` (`acc-t23` first,
   according to the fx-accept rule).
3. Read these records for the Quake III pid, over the timedemo seconds:
   - `[3d] second … frames=` and the timedemo's own result line: fps
     against 20.0 (12–17 per the directive's records).
   - `[3d] cpu game_us display_us desktop_us`: game CPU per frame
     against 27.0 ms.
   - `[3d] prof … top=`: page `0x7000e000` (ntdll heap) should fall from
     21 % to a few percent. Pages in `0x710a1000…` (opengl32) should show the
     SSE code. `_mesa_sse_transform_*` and `_mesa_x86_cliptest_*` sit in the
     assembly objects (resolve them with that build's link map,
     `build/apps/win32/opengl32-objects/opengl32.map`, which
     `scripts/win32/opengl32.py` now writes).
   - `[3d] calls syscalls=` and `[3d] control controls=`: unchanged by this
     lane (84/28 per frame).
   - `[3d] vm runtime=`: unchanged (about 196/s).
4. If Quake III fails at start-up or renders wrongly, set `MESA_NO_ASM=1`
   in Quake III's environment and repeat once (Mesa's own switch: the C
   paths in the same image). `MESA_NO_SSE=1` isolates the SSE paths.

## 5. Model (step 4)

Basis: section 1 per frame at 20.0 fps (50 ms). Game threads 27.0 ms of CPU,
display worker 10.4 ms, desktop 2.1 ms, the rest (about 10.5 ms) not
running the game.

| Change | ms/frame saved | Basis |
| --- | ---: | --- |
| heap | 4.5–6.3 | 21.4 % of the game samples × (622 ms/s ÷ 20 fps) = 6.7 ms; 85–94 % less at 128–600 segments (3.1); assumed 4.5 at worst |
| `w32_copy`/`w32_fill` | 0.5–1.2 | page `0x704da000` = 1.7 ms/frame; part of it is the byte loops |
| Mesa SSE paths | 0.3–1.0 | Mesa about 13–16 ms/frame by the fx-q3mesa scale (per draw/triangle × draws/triangles); about 14 % less per triangle and 5 % more per draw on the host |

Expected game CPU is 19–22 ms per frame. If the 10.5 ms not spent on the
game stays per frame, a frame is 42–45 ms, or about **22–24 fps** in the
timedemo, from 20. If it scales with the busy time, about 23–25 fps. This
lane does not reach the 40 fps target. Section 7 lists what remains.

## 6. Verification

The commands and exit codes are in `build/codex/q3cpu-report.md`.

## 7. Decisions and remaining gaps

1. **Heap block choice.** First fit inside logarithmic bins is kept so that
   decisions stay identical to the previous heap, which the differential
   test proves. Its scan still grows with fragmentation (section 3.1). A
   best-fit or size-sorted large list, which NT's FreeLists[0] keeps
   ascending, would bound it but changes which block is reused. That is
   for the lead.
2. **Render3D submission cost** (display worker 10.4 ms/frame, 28 verified
   controls/frame). This is the largest remaining fixed cost and it is
   Linux-equivalent. Options are fewer, larger submissions from Mesa's
   savage DMA buffer size (upstream `SAVAGE_CMDBUF_SIZE`), a cheaper
   verifier, or the shadow-status page (fx-savageagp decision 1).
   Owner or lead decision.
3. **Profiler granularity.** Of the samples, 54 % fall outside the
   per-second top 10, and 4-KiB pages hold several functions. A
   `[3d] prof64` line (64-byte buckets, same IRQ budget) would name the
   functions on the next hardware run. Proposed, not implemented (kernel
   diagnostic change).
4. **Native SDK Mesa** keeps the C paths. Native tasks run with SSE off by
   kernel policy. Enabling MMX/3DNow!/x87 assembly there would need a
   separate decision.
5. **40 fps target.** About 22–25 fps is modelled after this lane. The rest
   needs decisions 2 and 3 and a profile of Quake III's own code (about half
   of the unlisted samples).
