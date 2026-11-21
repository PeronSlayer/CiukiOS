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

Superseded by round 2 (section 8.2): the heap is now Wine 10.0's. The text
below records round 1.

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

## 8. Round 2 (lead decisions 2026-11-21 15:15)

Implementer date 2026-11-21 16:03 CET. Host evidence only: no QEMU, no image
build, no hardware run. The commands and exit codes are in
`build/codex/q3cpu-report.md`.

### 8.1 Render3D: one DRM control, step by step (decision 2)

**Sources.** Mesa 7.11.2 savage (`third_party/mesa-7.11.2/src/mesa/drivers/dri/savage`):
`savagecontext.h` 87 `SAVAGE_CMDBUF_SIZE 1024` (qwords, 8 KiB),
`savage_xmesa.c` 328-330 (command buffer) and 450-458 (client vertex buffer
of `bufferSize` bytes), `savageioctl.c` 542-631 `savageFlushCmdBufLocked`,
`savageioctl.h` (`savageAllocVtxBuf`, `savageAllocCmdBuf`, `savageAllocElts`).
xf86-video-savage 2.3.9 `savage_driver.h` 91-92 `SAVAGE_BUFFER_SIZE (1 << 16)`,
`savage_dri.c` 1107 `bufferSize = SAVAGE_BUFFER_SIZE`. Linux savage DRM
(`third_party/linux-savage-drm/savage_state.c` 997-1077
`savage_bci_cmdbuf`).

**Buffer sizes: identical to upstream.** `sdk/mesa/drivers/savage/savage.c`
passes `bufferSize=65536` (the DDX's `SAVAGE_BUFFER_SIZE`); the 8-KiB command
buffer is Mesa's own constant. Nothing in the CiukiOS glue changes either.

**Flush points: identical to upstream; why about 26 per frame.** Mesa savage
submits a command buffer (one DRM control) when:
- the hardware vertex size changes (`savagetris.c` 1183-1186
  `savageFlushCmdBuf(imesa, GL_TRUE)`: a command buffer carries one
  `vb_stride`). Quake III alternates lightmapped two-texture surfaces and
  single-texture models, sky and effects, so the vertex format changes
  several times a frame;
- the scissor changes (`savagestate.c` 627 `FLUSH_BATCH`);
- the command buffer (8 KiB) or the client vertex buffer (64 KiB) is full;
- at swap (`savageioctl.c` 455-473) and around texture uploads
  (`savagetex.c` 1045-1048), which the trial shows only while loading
  (`upload_bytes=0`).
CiukiOS reports Savage DRM 2.2 (fx-q3mesa2), so Mesa's 2.3+ texture
timestamp flush (`savagetex.c` 1736-1743, one control plus an event per
texture change) is not taken; Linux with DRM 2.4 takes it, so Linux makes
at least as many controls. Trial numbers (netlog boot-000048, `[3d] mesa`
frames 600 to 1200, inside the timedemo): 15 871 controls, 49 130 597 BCI
words and 59 026 draws in 600 frames, i.e. **26.5 controls, 81 884 words and
98 draws per frame, 3.7 draws and 3 096 words per control**. At 3 096 words a
control neither buffer is full: the controls follow the vertex-format and
scissor changes, as upstream.

**One control on the T23 (21-fps timedemo second, netlog lines 9300-9312).**
`[3d] control controls=518 control_us=194326 submit_us=113310 verify_us=80994`,
`[3d] cpu display_us=224137`, `[3d] ops 514.12:490/381` (the game thread's
Render3D calls: 490 calls, 381 ms of wall time).

| Step | CiukiOS | Linux `savage_bci_cmdbuf` | Per control |
| --- | --- | --- | ---: |
| user copy | `savage_wire.c` copies header, used command words, used vertices (trimmed, `savage.c`) and boxes into the retained staging record | none | ~11.5 KiB, ~10 us (estimate: 281 vertices of 32-40 B by `vertex_checks`, ~1.3 KiB of commands) |
| system call + kernel copy | `w32_render3d_call`: lease check, arena, `ua_read` of the record | ioctl entry, `copy_from_user` of the command words, of the whole `vb_size` (Mesa passes the 64-KiB capacity, `savageioctl.c` 572) and of the boxes | CiukiOS ~11.5 KiB; Linux ~65 KiB |
| hand-off | publish the job, wake the display worker, sleep; worker poll housekeeping (`drm_reap`, `idle_trim`, context scan, refresh, step, drawable repaint) before it takes the job; completion wake | none (the ioctl runs in the caller) | worker CPU outside controls: (224 - 194) ms / 518 = **58 us** |
| verifier and emission | `mesa_drm_ioctl`: register/state save, CiukiOS preflight (vertex checks memoized per buffer), the port's `memdup` of the command and vertex words (upstream's `copy_from_user`, `kmalloc` mapped to the temporary arena), upstream `savage_bci_cmdbuf` into the fake-DMA page, `savage_fake_dma_flush` into the staged output | upstream verifier; `savage_fake_dma_flush` writes the BCI directly | `verify_us` 80 994 / 518 = **156 us** |
| PIO | owner writes the staged words to the BCI (66 ns/word: 1.72 M words/s in 113 ms) | same words, same PIO (no command DMA on SuperSavage, fx-savageagp) | `submit_us` 113 310 / 518 = **219 us** |
| fences | `event_wait_us=22` per second | same | ~0 |
| game waiting, not explained by the worker's CPU | | | 381 ms / 490 - (375 + 58) us = **~345 us** |

So per frame the controls cost the game ~20.6 ms of wall time (26.5 x 0.78
ms), of which the worker spends 9.9 ms in controls (PIO 5.8, verifier 4.1)
and 1.5 ms around them. The PIO and the upstream verifier are what Linux does
too. The CiukiOS-only parts are the two extra copies (user staging and the
arena, together less data than Linux's single copy of the 64-KiB vertex
buffer), the worker hand-off (two wake-ups and two context switches per
control, 58 us of housekeeping) and ~9 ms per frame of game waiting that the
records do not attribute.

**What changed in round 2.** To attribute that wait on the next hardware
run, `src/kernel/core/render3d_transport.c` timestamps every DRM control
(TSC, attribution only): system-call entry, publication, the worker's poll
entry, the job taken, completion and the caller running again. Once a
second the lease profile prints:

```
[3d] submit pid=P jobs=N copy_us=A wake_us=B housekeeping_us=C dispatch_us=D resume_us=E max_wake_us=F max_resume_us=G
```

copy = entry to publication (lease check, arena, `ua_read`); wake =
publication to the worker's poll entry; housekeeping = poll entry to the job
taken; dispatch = the job (lease check, verifier, PIO, fences); resume =
completion to the caller running. Sums over the second, in microseconds
(`g_tsc_per_ms`); no record when the second had no control.

**Not changed (decisions, section 8.6).** The flush points and buffer sizes
already match upstream. Removing the CiukiOS-only steps means (a) running
the DRM control in the caller's context as the Linux ioctl does (the display
worker owns the engine today; the owner, presentation and 2D paths would
need one lock instead of the single worker), (b) one copy instead of three
(the kernel reading the three user ranges, an ABI change of the
`CIUKI_DRM_CONTROL` payload), and (c) emitting the BCI words directly instead
of through the staged output. fx-q3mesa2's `ctxOwner = 0` after every
submission (`savage.c`) makes every command buffer start with the full saved
state; the owner keeps the claim between controls since fx-q3mesa §8.2, so
the state is lost only after a release (presentation, transfers, 20-ms
idle). Telling Mesa only then needs a "state lost" reply and a retry from
`cmdBuf.base` (about 2-3 % of the words). None of these is a mechanical
change; none was made.

### 8.2 ntdll heap: Wine 10.0's heap.c (decision 1)

**Version.** Wine 10.0, tag `wine-10.0`, commit
`b073859675060c9211fcbccfd90e4e87520dc2c2`, the version
`config/wine-pin.json` pins for the reused Wine DLLs (archive
`wine-10.0.tar.xz`, SHA-256 `c5e0b3f5...ac3601`, verified locally).
`dlls/ntdll/heap.c` (SHA-256 `7e7869da...6758d7`) and `include/wine/list.h`
(`0a26ad30...f73ae7`) are in `third_party/wine/ntdll/`, recorded in
`third_party/wine/ntdll-sources.json`.

**Changes to the upstream file: one, Wine's own.** Wine commit
`dd22c706cc31b10f3db4e9929a09cbd3393f205b` (Yuxuan Shui, 2025-07-29, after
10.0: "ntdll: Fix inconsistency in LFH block size calculation during
realloc.") adds one line to `heap_resize_block_lfh`,
`block_size = BLOCK_BIN_SIZE( BLOCK_SIZE_BIN( block_size ) );`
(`third_party/wine/ntdll/patches/0001-ntdll-heap-lfh-realloc-bin-size.patch`;
result SHA-256 `25df8eb9...af4f58`). Without it, after an in-place shrink of
an LFH block `HeapSize` reported up to one bin step more than requested and
the existing conformance test (`adapter/runtime_tests.c` `heap_stress`)
failed. With it `HeapSize` is exact on i386; on 64-bit host models
(BLOCK_ALIGN 16, 8-byte header) the shrink can still keep a larger bin, which
the host tests bound and count there only. `sdk/win32/ntdll/heap.c` includes
the file after the glue (`sdk/win32/ntdll/wine_heap/wine_heap_glue.h`; the Wine
header names it includes are one-line headers in that directory, and
`wine_heap/pe/` gives the freestanding PE build `assert.h`, `stdlib.h`,
`stdio.h` and `string.h`). The glue:

- virtual memory: `NtAllocateVirtualMemory` (existing, `native.c`) and a new
  internal `NtFreeVirtualMemory` (`native.c`, not exported) over
  `W32_VM_ALLOC`/`W32_VM_FREE`. The kernel places reservations on the
  64-KiB granularity (`memory.c` `placement`), which Wine's subheap lookup
  needs (`block_get_subheap`). New regions are reserved `MEM_TOP_DOWN`: the
  CiukiOS loader creates the process heap before it maps the EXE
  (`ldr/loader.c` `w32_ldr_start_process`; NT maps the EXE first), and a
  bottom-up heap region could take an EXE's preferred base (titles without
  relocations would not load). The previous heap's runtime allocations were
  top-down as well. `test_loader`'s relocated-EXE case found it;
- locking: the core's critical sections, seen through Wine's field types
  (`DebugInfo` as `RTL_CRITICAL_SECTION_DEBUG *`, same layout, static
  asserts); a private heap's debug block comes from the process heap as
  kernel32 `InitializeCriticalSectionEx` does (`W32_CS_DEBUG_OWNED`), with a
  shared static block if that fails;
- the LFH: `Interlocked*`, `ReadNoFence`/`ReadAcquire`/`WriteRelease`,
  `BitScan*` as compiler atomics; the SList with Wine 10.0 `sync.c`'s
  algorithm on an 8-byte header and CMPXCHG8B (every baseline CPU has it);
  TEB `HeapVirtualAffinity` at 0xfa8 (Wine `winternl.h`; added to
  `struct w32_teb` in `w32/ntdll.h`, inside the NT-reserved area the kernel
  maps zeroed);
- thread exit: `w32_ldr_thread_detach` calls Wine's `heap_thread_detach`
  after releasing the loader lock, as Wine's `LdrShutdownThread` does;
- debug flags: no NtGlobalFlag (0), TRACE/WARN/FIXME compiled out (Wine's
  default), ERR to `w32_diag` at most 8 times per process; last error into
  the TEB (`RtlSetLastWin32ErrorAndNtStatusFromNtStatus`);
- names: Wine's public functions compile as `wine_Rtl*`; the unit exports the
  CiukiOS prototypes over them and applies the f5-16 shims there: heap-zero
  adds `HEAP_ZERO_MEMORY`; heap-pad allocates N more bytes that `RtlSizeHeap`
  and `RtlWalkHeap` do not report (Wine's 16-bit tail field cannot hold up to
  64 KiB of hidden padding, so the pad is part of the block);
- `HEAP_GENERATE_EXCEPTIONS` given to `HeapCreate` applies to every
  `HeapAlloc`/`HeapReAlloc` (Microsoft, HeapCreate; the previous heap did
  so). Wine 10.0 passes only the call's flags to `heap_set_status`; the
  exported wrappers add the heap's flag (`adapter/runtime_tests.c`
  `heap_exceptions` checks it).

Integration changes outside the heap:

- `struct w32_heap_entry` is Wine's `rtl_heap_entry` (28 bytes on i386, the
  size of `PROCESS_HEAP_ENTRY`; the former 32-byte struct overran an
  application's entry in `HeapWalk`) with flag names `W32_HEAP_ENTRY_*`;
- kernel32 `HeapWalk` converts RTL flags to `PROCESS_HEAP_*` both ways
  (Wine 10.0 `dlls/kernelbase/memory.c` HeapWalk); `HeapCompact` counts only
  committed free blocks; Toolhelp `Heap32First/Next` skip region and
  uncommitted entries and pass the previous block's kind back (Wine's walk
  decodes `lpData` from it);
- host transports: `services/ciuki_stub.c` (host harnesses only) answers
  `W32_VM_ALLOC`/`W32_VM_FREE` over the harness's services (its runtime
  allocator for top-down reservations, page mappings otherwise) and releases
  the rest at process exit (`w32_stub_vm_teardown`); the adapter's
  `exec-core` mode creates the process heap through the PE ntdll, as a
  CiukiOS process does;
- every build that compiles `ntdll/heap.c` gets the glue include paths
  (`scripts/win32/builtins.py`, the adapter, the H1 ntdll, the host models).

**Behaviour now Wine's (and NT's), recorded for the lead:**

- the first heap of a process (the loader's) is the main process heap and
  `RtlDestroyHeap` never destroys it;
- blocks of 0x7eff0 bytes and more get their own region, released on free;
  smaller blocks live in subheaps of 1, 2, ... 16 MiB (reserved, committed
  in 64-KiB steps, decommitted beyond 64 KiB of hysteresis);
- a subheap whose only block is freed is released at once: a lone transient
  in an otherwise empty private heap costs reserve + commit + release
  (3 VM calls per pair in `heap_wine_test.c`); with Quake III's msvcrt heap
  holding Mesa's images the per-draw transients make **no** VM call;
- the LFH serves sizes up to 32 KiB without the heap lock once a bin is hot
  (0x10 allocations of the smallest bin, 0x800 of a bin up to 1 KiB, or many
  live blocks); `RtlWalkHeap` lists an LFH group as one busy block, not the
  blocks inside it;
- an invalid or interior pointer is checked from its own header only (no
  segment index): a double free of a block that was merged into its
  predecessor is not detected, as on Windows;
- freed memory is not zeroed or poisoned (contract, "Sections, heaps and file
  mappings"), but the first 8 bytes of a freed block hold the free list's
  links (Wine's `struct entry`; NT keeps its free-list entry there too); the
  previous heap kept every byte;
- `HEAP_TAIL_CHECKING_ENABLED`/`HEAP_FREE_CHECKING_ENABLED` at creation are
  ignored (Wine takes them from the global flags only).

**Host evidence** (`tests/host/win32/heap_wine_test.c`, `heap_scale_test.c`,
on `heap_host_vm.c`, which keeps uncommitted pages `PROT_NONE`):

- the steady Quake III pattern (160 images, 40 000 draws of 1-3 arrays of
  `count*16` bytes): 8 reserves and 122 commits while loading, 0 VM calls
  in the second pass;
- LFH activation, 4 threads x 60 000 operations on one LFH heap, shims,
  exceptions, last error; x86-64 ASan/UBSan and i686 UBSan;
- the previous heap as an oracle of behaviour over 120 000 random steps
  (success, alignment, HeapSize, resize contents, zeroing, foreign pointers,
  walk, validate): equal except the two Wine properties above;
- time per free+allocate pair of small blocks (i686 -O2, host Zen 4, best of
  5; not a T23 figure):

| Live large blocks | Pre-round-1 heap | Round-1 heap (HEAD) | Wine 10.0 heap |
| ---: | ---: | ---: | ---: |
| 16 | 780 ns | 663 ns | 359-375 ns |
| 128 | 2 014 ns | 679 ns | 362-368 ns |
| 600 | 4 106 ns | 679 ns | 364-365 ns |

### 8.3 64-byte profile buckets (decision 3)

`src/kernel/core/lease_perf.inc` keeps a second space-saving table of 128
slots keyed by `EIP & ~63`, filled by the same IRQ0 sample as the 4-KiB
pages, and prints after each `[3d] prof` line:

```
[3d] prof64 pid=P replaced=R top=ADDR:COUNT,ADDR:COUNT,...
```

ADDR is the 64-byte-aligned address (8 hex digits), COUNT the samples in the
second; the 12 largest, then `-` when empty; `replaced` counts slots taken
over by a newcomer (it inherits the count, as the page table does). The
host test (`tests/host/lease_perf_test.c`) checks two functions of one page
apart. Resolve the addresses with the image's link maps
(`opengl32.map`; `/map` of the other builtins).

### 8.4 Wine msvcrt memmove/memset (decision 4)

The reused `msvcrt.dll` is built from the pinned Wine 10.0
(`config/wine-upper.json`). Its `dlls/msvcrt/string.c` already has the
optimized versions upstream: `memmove` (3053-3155) uses `sse2_memmove`
when `sse2_supported` and otherwise copies aligned machine words with a
shift-merge for misaligned sources; `memcpy` calls it; `memset` (3194-3240)
writes 8-byte words and an unrolled 32-byte aligned loop. The Pentium III-M
has no SSE2 and takes the word path. Nothing to do.

### 8.5 Model after round 2

Basis as section 5 (trial, 20.0 fps, 50 ms per frame: game 27.0 ms, display
worker 10.4, desktop 2.1, the rest 10.5).

| Change | ms/frame saved | Basis |
| --- | ---: | --- |
| heap (Wine 10.0) | 5.5-6.1 | trial heap page 6.7 ms/frame; Wine 82-91 % below the trial's heap at 128-600 live large blocks (8.2), round 1's heap 66-83 % |
| `w32_copy`/`w32_fill` (round 1) | 0.5-1.2 | section 5 |
| Mesa SSE paths (round 1) | 0.3-1.0 | section 5 |
| Render3D | 0 | diagnostics only (8.1) |

Game CPU 18.7-20.7 ms per frame. With the rest fixed, 41.7-43.7 ms per
frame, **23-24 fps**; with the rest scaling with busy time, about 24-25 fps.
**The 40-fps target is not reached.** 25 ms per frame needs about 14-15 ms
less, and the remaining levers are:

| Lever | Size (ms/frame) | Status |
| --- | ---: | --- |
| game waiting in controls that the worker's CPU does not explain | ~9 | to be attributed by `[3d] submit` on the next run |
| worker hand-off CPU (58 us x 26.5) and the two extra copies | ~2 | needs decision (a)/(b) |
| verifier pass through staged output and the CiukiOS preflight | part of 4.1 | needs decision (c) |
| full state per command buffer (`ctxOwner = 0`) | 0.2-0.3 | needs the "state lost" protocol |
| PIO (82 k words at 66 ns) | 5.4-5.8 | upstream has no command DMA on SuperSavage |
| Quake III and Mesa TNL in the game thread | ~13-16 | the 64-byte profile names the functions |

### 8.6 Decisions for the lead

1. Confirm the one upstream change to Wine 10.0's heap.c (commit
   `dd22c706`, applied as a listed patch, 8.2) and the two Windows semantics
   kept at the exported wrappers (top-down regions, `HEAP_GENERATE_EXCEPTIONS`
   of `HeapCreate`). Freed blocks now lose their first 8 bytes to the free
   list (NT and Wine do the same); the contract sentence "titles of the era
   read freed blocks" may need that precision.
2. Export the other NT heap functions the Wine file now contains
   (`RtlCompactHeap`, `RtlGetProcessHeaps`, `RtlQueryHeapInformation`,
   `RtlSetHeapInformation`, `RtlGetUserInfoHeap`, `RtlSetUserValueHeap`,
   `RtlSetUserFlagsHeap`; and kernel32 `HeapQueryInformation`,
   `HeapSetInformation`): today they are compiled but not in `ntdll.def`.
3. Render3D: run the DRM control in the caller's context (a), single copy
   (b), direct BCI emission (c), the "state lost" reply. Each is a kernel and
   protocol change; the `[3d] submit` record of the next run sizes them.

### 8.7 Hardware procedure (round 2)

1. Canonical image from the integrated tree (`make build-full` under the
   usual scope). `ntdll.dll` contains `wine_RtlAllocateHeap`
   (`llvm-nm` of `build/apps/win32/ntdll-heap.obj`).
2. `acc-t23` first (fx-accept), then `games.q3.timedemo` with the timedemo
   before/after comparison: the timedemo's own fps line and
   `[3d] second frames=` against 20.0 (trial) and the round-1 image.
3. Records over the timedemo seconds of the Quake III pid:
   - `[3d] cpu` `game_us` (target: below 20 ms per frame);
   - `[3d] prof` and the new `[3d] prof64`: the ntdll pages near
     `0x70000000` should no longer be in the top; resolve the prof64
     addresses against the build's maps (Mesa, quake3.exe ranges);
   - the new `[3d] submit`: `wake_us`, `housekeeping_us`, `resume_us` per job
     against `dispatch_us` (the share Linux does not have);
   - `[3d] vm`: `reserve`/`commit`/`decommit`/`release` instead of `runtime`
     for the heaps; near 0 per second in steady play;
   - `[3d] control`, `[3d] calls`: unchanged by this round.
4. If a title misbehaves with the new heap, the evidence to collect is the
   `[win32]` crash record and any `heap` error lines (`w32_diag` ERR, at most
   8 per process).
