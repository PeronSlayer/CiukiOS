# fx-q3cpu — Quake III CPU cost on the T23: profile, Mesa's x86 assembly, per-frame overheads

Date: 2026-11-21. Base: `wt/beta-img53L` at `cbe9ce787`. Directive:
`docs/directives/fx-q3cpu.md` (in git history). Host tests only: no QEMU, no image build, no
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

## 9. Round 3 (lead decisions 2026-11-21 18:30)

Implementer date 2026-11-21 19:00 CET. Host evidence only: no QEMU, no image
build, no hardware run. Commands and exit codes: `build/codex/q3cpu-report.md`.

### 9.1 Render3D submit as the Linux DRM ioctl (decision 2)

**Sources.** Linux v6.1.100 `drivers/gpu/drm/drm_ioctl.c` (read from the
gregkh/linux v6.1.100 mirror; git.kernel.org refuses automated fetches):
`drm_ioctl` copies the argument (`copy_from_user` into `kdata`) and calls
`drm_ioctl_kernel` synchronously in the calling task; `drm_ioctl_kernel` runs
the ioctl of a `DRIVER_LEGACY` driver without `DRM_UNLOCKED` under
`drm_global_mutex`. `third_party/linux-savage-drm/savage_drv.c` 51-52
(`DRIVER_LEGACY`), `savage_bci.c` 1091-1095 (`SAVAGE_BCI_CMDBUF` is
`DRM_AUTH`), `savage_state.c` 997-1192 `savage_bci_cmdbuf` (one
`copy_from_user`/`memdup_user` of the commands, the client vertex buffer and
the boxes; verification and emission into the DMA pages; `DMA_FLUSH` at the
end and before returning an error), `savage_bci.c` 523-551
`savage_fake_dma_flush` (pages first..current written into the BCI).
Mesa 7.11.2 `savageioctl.c` 542-631: any refused command buffer is fatal
(`exit(1)`).

**What changed.**

| Step | Round 2 (worker job) | Round 3 (`CIUKI_DRM_CONTROL_REF`) | Linux |
| --- | --- | --- | --- |
| user side | `savage_wire.c` copies header, commands, used vertices and boxes into a retained staging record | the 28-byte `ciuki_drm_cmdbuf_ref` names Mesa's own three ranges | `drm_savage_cmdbuf_t` with the three pointers |
| system call | lease check, arena, `ua_read` of the whole record, job published, worker woken, caller sleeps | lease check, `ua_read` of the 28-byte record, **the control runs in the calling thread** | `drm_ioctl` copies the argument, calls the driver |
| serialization | the single display worker | the service reservation (below), held by the caller | `drm_global_mutex` |
| copy | arena → verifier temp (`memdup`) | user ranges → verifier temp, **once**, at upstream's own `kmalloc_array`/`memdup_user` slots (`stage_copy`); upstream's copies find source = destination (`mesa_drm_copy`) | `copy_from_user`/`memdup_user` |
| verification | CiukiOS preflight, then upstream `savage_bci_cmdbuf` | the same, on the single copy | upstream only |
| emission | fake-DMA flush → `BCI_WRITE` per word into a 512-KiB staged output → owner's PIO after the ioctl | **each fake-DMA flush goes straight to the owner's bounded PIO** (`ciuki_fake_dma_flush` → `host.submit`); no staged output | fake-DMA flush → BCI |
| completion | worker sets done, wakes the caller | returns | returns |

- ABI: `CIUKI_DRM_CONTROL_REF` = 10 (the next DRM kind after
  `CIUKI_DRM_PRESENT_WINDOW` 9; no branch had used 10) and
  `struct ciuki_drm_cmdbuf_ref` (28 bytes, 7 `uint32_t`), rows in
  `tests/host/abi_layout_test.c`. `CIUKI_DRM_CONTROL` with the inline
  `ciuki_drm_cmdbuf` record stays accepted (worker path, now also with the
  direct flush), for an older user DLL or SDK program. `render3d_wire_valid`
  accepts `CONTROL_REF` with 0 or 28 bytes.
- `drm.h`: `struct drm_user_copy` (the transport's `copy_from_user`) and
  `struct drm_control_ref`; optional driver op `control_ref` (absent:
  `EOPNOTSUPP`). Only Savage implements it; the other families keep
  `CONTROL` on the worker (their positional `drm_driver` initializers gain a
  `NULL`).
- Transport (`core/render3d_transport.c`): the **service reservation**
  (`service_enter`/`service_leave`): the display worker holds it around its
  whole poll, a `CONTROL_REF` caller around its control. A `kwait` owner,
  not a kmutex: every kmutex holds preemption off (`sync.c mutex_acquire`
  `kpreempt_hold`), Linux's sleeping mutex does not; a waiter lends the
  holder its priority, and a holder that dies releases it (`owner_died`).
  The cached-caps `QUERY` treats the service as busy while anyone holds it
  (it treated the worker's poll so).
- Savage (`savage3d_owner.c`): `mesa_control_ref`, same client checks and
  `[3d] control` accounting as `mesa_control`; its reader is the transport's.
- Verifier glue (`mesa_drm.c`): the 512-KiB staged output is gone (8 words
  remain for the event's direct BCI words, which the owner replaces with its
  own fence as before); the per-ioctl bound of 131 072 emitted words is kept
  in the flush. **Transactionality:** the preflight still validates the whole
  copied buffer before the first word; if the upstream verifier still refuses
  a later command (Linux then flushes the valid prefix too), the words already
  flushed are on the engine and the client is refused from then on (`-EIO`
  for every later ioctl; Mesa has exited on the first refusal anyway). A
  refusal before any flush changes nothing, as before.
- User side (`sdk/mesa/drivers/savage/savage_wire.c`): every Savage command is
  `CONTROL_REF` in a 32-bit address space (CiukiOS, i686 host builds); a
  64-bit host model cannot name its buffers in 32-bit fields and keeps the
  inline record.
- `[3d] submit` keeps its fields and appends `direct=N lock_us=L
  max_lock_us=M`: `jobs` counts both paths, `direct` the controls run in the
  caller; for them `copy` is entry to the service request, `lock` the wait
  for the service, `dispatch` the control in it (copy, verifier, PIO,
  fences), and wake/housekeeping/resume are 0.

**Per control after the change** (T23 figures of section 8.1, 21-fps second):
the hand-off CPU (~58 us), the user staging and arena copies (2 x ~11.5 KiB)
and the staged-output pass (~3 100 words through a function call each, then
read again by the PIO) disappear; the wake and resume latencies of the
worker hand-off disappear with them; the verifier (~156 us) and the PIO
(~219 us) move from the worker into the game thread. A control larger than
the 16-KiB fake DMA now reaches the engine in several PIO windows, one per
flush (each with the owner's own fence), where it was one window before.

**Host evidence.**
- `mesa_savage_test.c control_ref_path`: 40 indexed draws (48 047 output
  words) per buffer in 14 fake-DMA flushes of at most 4 096 words, every
  flush a whole packet stream, words identical to the inline record;
  `copied_bytes` = commands + vertices + boxes, `recopied_bytes` 0; a fault
  in a range → `-EFAULT`, nothing submitted, client usable; malformed
  records → `-EINVAL`; a TRILIST of 4 vertices (passes the preflight,
  refused by upstream `savage_dispatch_vb_prim`) after a valid draw → the
  prefix reaches the engine (1 submission), `-EINVAL`, then `-EIO`.
- `render3d_completion_test.c` (production transport): `CONTROL_REF` with no
  job, arena, allocation or poll; service held during the control and free
  after; waits for a poll that holds it; `EFAULT`/`EINVAL`/`EACCES`; the
  submit record counts it as direct.
- `mesa_wgl_test.c` i686 (`test_mesa_x86asm`, SSE / `MESA_NO_ASM` /
  `MESA_NO_SSE`): the Quake III, Half-Life and vid_restart replays send all
  1 055 Savage commands as `CONTROL_REF` and pass their pixel and state
  assertions (including no draw relying on state of an earlier submission);
  the 64-bit run sends them inline.

### 9.2 Heap exports (decision 3)

Wine 10.0 `dlls/ntdll/ntdll.spec` 543, 765, 777, 937, 1014, 1040, 1041 and
`dlls/kernelbase/memory.c` 716-769, `dlls/kernel32/kernel32.spec` 801/951/955,
`kernelbase.spec` 658:
- ntdll exports `RtlGetProcessHeaps`, `RtlQueryHeapInformation`,
  `RtlSetHeapInformation`, `RtlGetUserInfoHeap`, `RtlSetUserValueHeap`,
  `RtlSetUserFlagsHeap` over Wine's functions, and `RtlCompactHeap`
  (`ntdll.def`, prototypes in `w32/ntdll.h`).
- `RtlCompactHeap` is the one export that does not call Wine's function:
  Wine 10.0's is a FIXME stub returning 0 (heap.c 2279); the export returns
  the largest committed free block, as Windows documents for HeapCompact, by
  Wine's own walk (the computation kernel32 `HeapCompact` made in round 2),
  and sets `ERROR_INVALID_HANDLE` for an invalid heap.
- kernel32: `GetProcessHeaps` → `RtlGetProcessHeaps` (Windows/Wine
  semantics: nothing stored when the array is too small; it used to store a
  prefix from kernel32's own list); `HeapQueryInformation`/
  `HeapSetInformation` → the Rtl functions with the status as last error
  (new kernel32 exports, as on XP and Wine); `HeapCompact` →
  `RtlCompactHeap` after `SetLastError(0)`. kernel32's own heap list stays
  for the Toolhelp snapshot.
- `win98_exports_test.c` (links `win98.c` without ntdll) models
  `RtlGetProcessHeaps` for its single default heap and checks the short-array
  case.
- Host evidence: `heap_wine_test.c` (x86-64 ASan/UBSan and i686 UBSan): the
  main heap first, all heaps listed, none stored in a short array; the
  compatibility class 0 → 2 (LFH) and its errors; user value/flags of a
  `HEAP_SETTABLE_USER_VALUE` block; `RtlCompactHeap` ≥ the freed block and
  `ERROR_INVALID_HANDLE`. PE link: the seven names are exported.

### 9.3 SList page-fault guard (decision 4)

The core had structured exception handling (TEB chain, `w32_dispatch_exception`,
`w32_unwind` = RtlUnwind, `KiUserExceptionDispatcher`; the contract delivers
`#PF` as `0xC0000005`) but not Wine's `__TRY/__EXCEPT_PAGE_FAULT`. Added:
- `w32/seh_try.h`: Wine 10.0 `include/wine/exception.h` 142-192 (i386) with
  the core's frame; `__wine_setjmpex`/`__wine_longjmp` (winecrt0
  `setjmp.c` 30-51) are `__builtin_setjmp`/`__builtin_longjmp` (frame and
  stack pointers and resume address kept, every other register treated as
  clobbered; no hand-written assembly).
- `ntdll/seh_try.c`: Wine's `__wine_exception_handler_page_fault`,
  `unwind_frame` and `unwind_target` (winecrt0 `exception.c` 67-152): only an
  access violation, not an unwind or nested call; `w32_unwind` to the frame
  (`RtlRaiseStatus` if that fails, as RtlUnwind raises), pop, jump.
- The glue's i386 SList pop is Wine 10.0 `sync.c` 1131-1147: the read of
  `entry->Next` inside the guard; after a fault the compare-exchange fails on
  the changed header and the pop retries.
- Host evidence (`seh_try_test.c`, i686 -O0 and -O2, UBSan, the real core
  dispatcher, a SIGSEGV handler standing in for the kernel's delivery): the
  no-fault path; 101 access violations caught with a frame above unwound
  (dispatched once, unwound once) and the chain restored; other codes,
  unwinds and nested calls passed on; the SList race reproduced with a
  `PROT_NONE` page (the reader's entry popped and released by "another
  thread" before its read faults) → the pop returns the new head. The
  i686 heap build runs its 4-thread LFH stress through the guarded pop.

### 9.4 Contract (decision 1)

`docs/design/win32-personality-contract.md`, "Sections, heaps and file
mappings": the precision of what a freed block keeps under Wine's heap
(links in the first 8 bytes and a back pointer in the last 4 of an ordinary
block; LFH blocks keep their data; large blocks and emptied subheaps are
returned to the system and fault when read, as on NT).

### 9.5 Projection after round 3

Calibration: the round-1 image measured 27.1 fps in the timedemo where
section 5 modelled 22-25 (the model under-estimated by 8-23 %). A typical
second of that run: 29 frames (34.5 ms), game threads 18.1 ms, display
worker 10.1 ms, desktop 1.5 ms per frame, 4.8 ms of other wall time.

| Change | ms/frame | Basis |
| --- | ---: | --- |
| Wine heap (round 2) vs round-1 heap | -0.5 to -1.0 | round 1 left 1.1-2.3 ms of heap per frame (section 5); Wine 1.8x faster per pair on the host (8.2) |
| hand-off CPU of 26.5 controls | -1.5 | 58 us per control (8.1) |
| two payload copies and the staged-output pass | -0.7 to -1.1 | ~23 KiB copied and ~3 100 per-word calls per control |
| wake and resume latency of the hand-off | -0.8 to -2.7 | 30-100 us per control; to be measured by `[3d] submit` on the next run |
| verifier and PIO | 0 (moved) | 7-8 ms/frame leave `display_us` and join `game_us` |

Frame 28.2-31.0 ms: **32-35 fps** by the model; with round 1's measured
under-estimate, up to about 38 fps. **40 fps is not shown.** What remains
between that and 25 ms per frame:

| Lever | Size (ms/frame) | Status |
| --- | ---: | --- |
| PIO of ~82 000 words | 5.4-5.8 | upstream-equivalent: no command DMA on SuperSavage (fx-savageagp) |
| upstream verifier and the CiukiOS preflight | ~4 | the preflight's share is CiukiOS-only; to be split by the next profile |
| full register state per command buffer (`ctxOwner = 0`) | 0.2-0.3 | needs the "state lost" reply (section 8.1) |
| Quake III and Mesa TNL in the game thread | ~13-16 | `[3d] prof64` names the functions on the next run |

### 9.6 Hardware procedure (round 3)

Superseded by section 10.6 (round 4) and then 11.8 (round 5).

1. Canonical image from the integrated tree (`make build-full` under the
   usual scope). `opengl32.dll`'s Savage wire sends `CONTROL_REF` (32-bit);
   no build variant exists or is needed.
2. `acc-t23` first (fx-accept), then `games.q3.timedemo`; the timedemo's fps
   against 27.1 (round 1) and 20.0 (before).
3. Records over the timedemo seconds of the Quake III pid:
   - `[3d] submit`: `direct` ≈ controls per second (all Savage commands),
     `jobs - direct` ≈ the frames' PRESENT jobs; `lock_us`/`max_lock_us` the
     waits for a worker poll; `dispatch_us / direct` the per-control cost now
     in the game thread; `wake_us`, `housekeeping_us`, `resume_us` only from
     the remaining worker jobs;
   - `[3d] cpu`: `display_us` from ~10 ms per frame to the presents and polls
     only; `game_us` up by about the verifier and PIO;
   - `[3d] control`: `controls` and `verify_us` per frame as before;
   - `[3d] prof` / `[3d] prof64`: the hot functions (resolve with the link
     maps);
   - `[3d] mesa ... control_errors`: must stay 0 (a refusal after a flush now
     ends the client with `-EIO`).
4. A Quake III that stops at its first frame with `[3d] mesa control_error
   ... command=1` names a `CONTROL_REF` refusal (error and record in the log).

## 10. Round 4 (lead decisions 2026-11-21 20:59)

Implementer date 2026-11-21 21:26-23:26 CET. Host evidence only: no QEMU, no
image build, no hardware run (the trial machine is away). Commands and exit
codes: `build/codex/q3cpu-report.md`; logs `build/codex/q3cpu4/`.

### 10.1 Every DRM family's CONTROL in the calling thread (decision 1)

**Source.** Linux v6.1.100 `drivers/gpu/drm/drm_ioctl.c` (section 9.1):
`drm_ioctl` copies the ioctl argument into kernel memory (a 128-byte
`stack_kdata`, `kmalloc` above it) and calls `drm_ioctl_kernel`, which runs
the handler in the calling task, under `drm_global_mutex` for an ioctl
without `DRM_UNLOCKED`. That holds for every DRI1 family CiukiOS ports
(mach64, r128, radeon, mga, i810, sis, unichrome; for example
`third_party/linux-dri1-drm/r128/r128_state.c` 1636 `R128_VERTEX` and
`via/via_dri1.c` 3593 `VIA_CMDBUFFER`, both `DRM_AUTH` only). Nouveau's
ioctls (Linux 3.3, `third_party/linux-nouveau-3.3/drivers/gpu/drm/nouveau/
nouveau_channel.c` 484, `NOUVEAU_GEM_PUSHBUF` `DRM_UNLOCKED|DRM_AUTH`) run in
the caller without the global mutex, serialized by the driver's own locks,
which the CiukiOS port reduces to the one-operation-at-a-time rule that the
reservation now provides. tdfx's DRI1 module has no command ioctl (Glide
writes the FIFO); its CiukiOS CONTROL is the copied FIFO submission. The lead's
directive says eight families; the tree has nine besides Savage (the list
above), and all nine are covered, because the change is in the shared glue.

**What changed (shared glue only, `src/kernel/core/render3d_transport.c`).**
`w32_render3d_call` sends `CIUKI_DRM_CONTROL` to `direct_control`, the round-3
CONTROL_REF path: the caller's thread takes the service reservation (the
counterpart of `drm_global_mutex`, held by the display worker around its whole
poll), checks the lease or drawable authority and dispatches through the same
`display_present_drm_control`/`display_drawable_drm_control` →
`drm_dispatch` → family `control` as the worker did. No job, no arena, no
worker wake-up, no completion wait.

- **One copy.** The CONTROL record is read once (`ua_read`) into a *direct
  buffer*, the stand-in for Linux's `kmalloc` of the argument: one retained
  buffer, taken by the caller before the copy (outside the reservation, as
  Linux copies before `drm_global_mutex`), given back after the control,
  freed by the worker's poll once no DRM client is open (`direct_trim`); a
  second caller that finds it taken allocates its own on the same
  `R3D_RAM_LIMIT` ledger. A stopped caller gives it back through
  `proc_thread.cleanup`. Nothing is copied back: the record is input and
  results travel in the arguments (`sequence_lo/hi`), exactly as on the
  worker path.
- `[3d] submit`: the controls of every family count as `direct`; the worker's
  `wake/housekeeping/resume` fields now cover every DRM kind still handed to
  the worker (PRESENT, UPLOAD/READ, OPEN/CLOSE), so `jobs - direct` is the
  frame's presentations and transfers, as the round-3 procedure assumed (it
  counted only worker CONTROLs, which no longer exist).
- Comments: `abi.h` (CONTROL joins CONTROL_REF in the calling thread; no
  record or number changed, the ABI section passes and the API reference was
  regenerated), `docs/design/mesa-drm-port.md` (the contract: every mutable
  request under the service reservation; CONTROL/CONTROL_REF in the caller),
  and the families' serialization notes (`mach64`, `rage128`, `radeon2d`,
  `nv2d`, `tdfx` `mesa_platform.c`, `radeon2d/mesa/port.h`,
  `nv2d/mesa/include/ciuki_nouveau_linux.h`, `sis/mesa_linux.h`): one port
  operation at a time is now guaranteed by the reservation, not by the worker
  being the only caller.
- **Audit for waits on the worker.** A control in the caller holds the
  reservation, so a control that waited for the worker's poll would deadlock
  until its own timeout. Only nouveau has a `poll` op (`drm_reap` →
  `nv_mesa_poll`), and its control steps the port's work itself
  (`ciuki_nv_wait_step` in `nv_mesa_control`); every other family waits on
  its engine with its own bounded loops inside its presenter 3D section
  (mesalock). Savage's ring-full wait (`savage2d_drm_queue` →
  `savage2d_drm_wait`) polls the engine itself. No control depends on the
  worker.
- **Copies against Linux.** The families whose Linux ioctl names a user
  buffer that the port copies with `copy_from_user` (rage128, radeon,
  unichrome, nouveau: their ports map it to a memcpy) still copy the record a
  second time, from the direct buffer, as they copied from the worker's arena
  before: one copy more than Linux. Removing it is a per-family `CONTROL_REF`
  record like Savage's (ABI rows, user wire), decision 1 in the report.

Host evidence: `render3d_completion_test.c` on the production transport
(`test_q3perf3`): 2 001 controls in the calling thread, no worker poll, no
allocation after the first, the stop hook set inside each and cleared after
it, every one counted `direct`; EFAULT, a poll holding the service, a revoked
lease, a second caller with the buffer taken, and close/revoke freeing the
buffer. The family replays call `drm_dispatch` directly, so the transport
change does not alter them; all of them stay green (report, verification
table).

### 10.2 A command buffer refused part-way (decision 2)

As Linux v6.1.100 `savage_state.c` `savage_bci_cmdbuf` (lines 1019-1214 of the
pinned file after this round's three hooks): a refusal after commands were
emitted flushes them (`DMA_FLUSH()` before `goto done` at 1117, 1151, 1164,
1182, 1188 and 1199) and returns the error; the client's next buffers are
accepted. `mesa_drm.c` no longer refuses
the client after such a buffer, no longer restores upstream's shadow state or
the register mirror after a refusal (Linux keeps its shadow state), and flushes
words upstream left in the faked buffer when a draw refusal returns without
`DMA_FLUSH` (the `savage_dispatch_draw` call at 1131-1138, `goto done` with no
flush; Linux sends those words with its next flush).

The reason round 3 refused the client was the CiukiOS preflight's register
mirror: it mirrored the whole buffer before the first word was emitted, so
after a partial buffer it described registers the engine never received
(for example `[STATE dest=other][STATE refused by upstream][STATE
dest=client]` left the engine on `other` and the mirror on the client's
buffer, and a later draw would have been checked against the wrong
destination). The mirror is now written only by a STATE command upstream has
accepted and is about to emit (10.4), so it always describes what the engine
has. Only a **transport** failure ends the client (`-EIO` afterwards): the
owner's PIO failing, or the per-ioctl output bound (131 072 words, a CiukiOS
bound on PIO time) being exceeded; then words upstream produced never reached
the engine and neither its shadow state nor the mirror describes the engine.

Mesa still exits on any refused buffer (`savageioctl.c`
`savageFlushCmdBufLocked`), so Quake III never sends a buffer after a refusal;
the change matters for other clients and for the record (`[3d] mesa close ...
partial=`).

### 10.3 Faked DMA flushes without a fence (decision 3)

Upstream (`third_party/linux-savage-drm/savage_bci.c`, Linux v6.1.100):
- `savage_dma_wait` 358-360: "Faked DMA buffer pages don't age." It returns
  at once for `&dev_priv->fake_dma`: no event is waited for;
- `savage_dma_alloc` 381-435: when the faked buffer is full it calls
  `dev_priv->dma_flush` (403) and goes on filling it from page 0;
- `savage_fake_dma_flush` 523-558: each used page is written into the BCI
  behind `BEGIN_BCI` (FIFO credit only); no event, no WAIT.

So a command buffer larger than the faked buffer reaches the BCI as one
stream with no fence between its flushes. Round 3's "several fenced PIO
windows" (each flush a separate owner window with WAIT + event tag) is not
what upstream does; round 4 copies upstream:
- `mesa_drm_host.submit_more` (optional, last member): `savage_dma_alloc`'s
  flush (`dev_priv->dma_flush` = `ciuki_fake_dma_flush`) goes there without a
  fence; `DMA_FLUSH()` (redefined in `mesa_drm.c` after including
  `savage_bci.c`, glue only) and the ioctl's own final flush go to `submit`,
  whose fence covers the whole control.
- Owner: `savage2d_drm_queue_more` (`owner.c`) sends the words with the same
  checks, FIFO budget, window and setup words as `savage2d_drm_queue`, but no
  fence, no tag and no ring slot (`drm_unfenced` counts them);
  `savage3d_mesa_queue_more` and the owner's `mesa_submit_more` route it. The
  synchronous adapter (`async_ready` false) keeps one fenced and restored
  window per call, because it has no open stream to continue.
- The owner's own time-slicing of one long queue call into several windows
  (`window_closed`, `WAIT_US`) is unchanged: it is the owner's latency bound
  for the desktop, not a faked-DMA flush.

Host evidence: `mesa_savage_test.c continued_flushes` (48 047 words in 14
flushes: 13 continued without a fence and 1 fenced; the same words as with a
fence per flush; a refusal after continued flushes ends with a fenced flush of
the prefix; a failing continued flush ends the client), `mesa_fifo_test.c`
(continued words: no tag, no ring slot, the next fenced queue's ticket and
`savage2d_drm_finish` cover them), and the i686 and 64-bit WGL replays with
`submit_more` in the mock (`mesa_mock.h` carries the submission's state and
scissor blocks across the continuation; no draw relies on an earlier
submission's state).

Quake III's controls average 3 096 words, below the 4 096-word faked buffer,
so most of them were one window already; the change removes one fence per
extra flush of the larger ones.

### 10.4 The CiukiOS preflight (decision 6)

The preflight was a separate pass over the whole copied buffer before
upstream's own walk. It is gone. Each check it made is either removed,
because upstream's verifier makes it, or kept and run once, where upstream
dispatches the command it concerns, through three `#ifdef CIUKI_DRM_PORT`
calls in `third_party/linux-savage-drm/savage_state.c` (inventory row in
`docs/validation/fx-mesasavage.md`): `ciuki_savage_state` after
`savage_verify_state_s4` (line 242), `ciuki_savage_draw` after
`savage_dispatch_vb_prim`'s range check (509) and after
`savage_dispatch_vb_idx`'s stride check (769), each before the command's
words are emitted.

**Removed (upstream's `savage_state.c` checks the same):** a command running
past the buffer (`savage_bci_cmdbuf`: VB_IDX/DMA_IDX 1113-1119, STATE
1147-1153, CLEAR 1160-1166); unknown commands (1179-1184); DMA_PRIM/DMA_IDX
without DMA buffers (`savage_dispatch_dma_prim` 307-310 and
`savage_dispatch_dma_idx` 574-577, "called without dma buffers"); a STATE outside 0x1e..0x39 (`savage_verify_state_s4`); texture
addresses with reserved bits or outside the texture/AGP heap
(`savage_verify_texaddr`); primitive type and vertex count; skip flags above
`SAVAGE_SKIP_ALL_S4`; a vertex size above the stride; a VB_PRIM range outside
the vertex buffer; `dma_idx`/`discard` (ignored upstream without DMA buffers);
CLEAR flag bits outside FRONT/BACK/DEPTH (ignored upstream, no effect); and
the per-ioctl save and restore of upstream's state and the mirror (Linux keeps
its shadow state).

**Kept: the security checks upstream does not make** (Linux trusts the
authenticated DRI client; CiukiOS binds everything to the client's own heap
and drawable):

| Check | Where, how often | Why upstream does not cover it |
| --- | --- | --- |
| clip rectangles inside the drawable (x1<x2, y1<y2, x2<=width, y2<=height) | `buffer_checks`, once per buffer (at most 64) | Linux uses the client's cliprects as given; they place CLEAR's and SWAP's rectangles and the scissor |
| destination = the client's front or back descriptor, depth = the client's depth descriptor | `ciuki_savage_draw`, once per draw after a STATE (cached) | `savage_verify_state_s4` checks only texture addresses; DESTCTRL/ZBUFOFF are unchecked |
| every enabled texture's whole footprint (all mip levels to dMax) in the texture or AGP heap | same | upstream checks only that the base address lies in the heap |
| palette address inside the texture heap | `ciuki_savage_state`, per STATE | TEXPALADDR is not checked upstream |
| each index strictly below the vertex count | `ciuki_savage_draw`, per index | `savage_dispatch_vb_idx` refuses only `idx > vb_size/(vb_stride*4)`, so an index equal to the count reads one vertex past the copied buffer |
| each named vertex finite, position inside the 4096 range | `ciuki_savage_draw`, once per distinct vertex and layout per buffer (stamp memo, one compare per index) | no vertex scan upstream |
| arena bounds (64 KiB commands, 256 KiB vertices, 64 boxes), stride <= 10, dword vertex data | `stage_copy`/`buffer_checks`, once per buffer | CiukiOS's bounded arena (Linux kmallocs any size) |
| at most 131 072 emitted words per ioctl | `fake_flush` | CiukiOS bound on PIO time under the presenter section |
| no direct BCI word except the event's | `mesa_drm_bci_write` | the owner fences every window itself |

**Cost.** Host micro-benchmark (`build/codex/q3cpu4/bench.txt`): one Quake
III-sized buffer (full S4 STATE block, 4 indexed draws of 78 indices over 280
vertices, 3 156 output words) through `mesa_drm_ioctl`, i686 `-O2
-march=pentium3`, median of 9: **2 604 ns** in round 3, **2 098 ns** now
(-19 %); upstream's verifier and the glue alone (checks short-circuited, a
diagnosis build) 1 591 ns. The CiukiOS share falls from 1 013 ns (39 %) to
507 ns (24 %); what remains is one stamp compare per index and one validation
per distinct vertex, the targets check once per STATE, and the boxes once per
buffer. x86-64: 1 678 → 1 487 ns.

### 10.5 Projection after round 4

No hardware figure exists for rounds 2-3 yet; the model stacks on section 9.5
(28.2-31.0 ms per frame, 32-35 fps).

| Change | ms/frame | Basis |
| --- | ---: | --- |
| preflight pass removed, checks inside upstream's walk, no per-ioctl state save | -0.6 to -0.7 | -19 % of the per-control verifier cost (10.4) on the T23's ~120-135 us per control left after round 3 (156 us measured in round 2, minus the staged-output pass round 3 removed), x 26.5 controls |
| one fence per control instead of one per faked-DMA flush | < -0.1 | most Quake III controls fit one 4 096-word flush (average 3 096 words) |
| other families in the caller | 0 | not on the T23 path |

Frame 27.5-30.4 ms: **33-36 fps** by the model; with round 1's measured
under-estimate (8-23 %), up to about 39 fps. **40 fps is still not shown.**
The remaining levers are those of 9.5: the PIO itself (5.4-5.8 ms,
upstream-equivalent), the verifier (now about 3.3 ms with its CiukiOS share
about 0.8 ms), the full register state per command buffer (0.2-0.3 ms,
`ctxOwner = 0`) and Quake III with Mesa TNL in the game thread (13-16 ms, to
be named by `[3d] prof64`).

### 10.6 Hardware procedure (rounds 3 and 4; replaces 9.6)

Superseded by section 11.8 (round 5), which adds the shadow-status records.

1. Canonical image from the integrated tree (`make build-full` under the
   usual scope). No build variant exists or is needed.
2. `acc-t23` first (fx-accept), then `games.q3.timedemo`; the timedemo's fps
   against 27.1 (round 1) and 20.0 (before).
3. Records over the timedemo seconds of the Quake III pid:
   - `[3d] submit`: `direct` = the controls per second (every Savage
     command, now also any family's CONTROL); `jobs - direct` = the frame's
     worker jobs (PRESENT, transfers); `lock_us`/`max_lock_us` the waits for
     a worker poll; `dispatch_us / direct` the per-control cost in the game
     thread; `wake_us`, `housekeeping_us`, `resume_us` only from the
     remaining worker jobs;
   - `[3d] cpu`: `display_us` down to the presents and polls; `game_us` up by
     the verifier and PIO;
   - `[3d] control`: `controls` and `verify_us` per control, to compare with
     round 2's 156 us (expected about 100-125 us);
   - `[3d] prof` / `[3d] prof64`: the hot functions (resolve with the link
     maps);
   - `[3d] mesa close ... flushes= fences= partial=`: `fences` about equal to
     the controls that emitted words, `flushes - fences` the continued faked-DMA
     flushes; `partial` and `control_errors` must stay 0 for Quake III (Mesa
     exits on any refusal).
4. A Quake III that stops at its first frame with `[3d] mesa control_error
   ... command=1` names a refused command buffer (error and record in the
   log); after a transport failure every later control answers `-EIO` (5).

## 11. Round 5 (lead decisions 2026-11-21 23:40)

Implementer date 2026-11-21 23:40 to 2026-11-22 01:58 CET. Host evidence only: no
QEMU, no image build, no hardware run. Commands and exit codes:
`build/codex/q3cpu-report.md`; logs `build/codex/q3cpu5/`.

**Linux source for 11.1 and 11.2.** Linux v6.1.100
`drivers/gpu/drm/drm_ioctl.c` `drm_ioctl` (gregkh/linux v6.1.100 mirror, as
in 9.1): `in_size`/`out_size` come from `_IOC_SIZE(cmd)` and are zeroed
unless both the caller's command and the driver's table entry have
`IOC_IN`/`IOC_OUT`; the argument is copied in (`copy_from_user(kdata, arg,
in_size)`, `-EFAULT` skips the handler and the copy back), the handler runs
(`drm_ioctl_kernel`, under `drm_global_mutex` for a `DRIVER_LEGACY` driver
without `DRM_UNLOCKED`), and then `copy_to_user(arg, kdata, out_size)` runs
whatever the handler returned (even after `drm_ioctl_permit` refused), its
failure turning the result into `-EFAULT`. Linux v3.3 `drivers/gpu/drm/
drm_drv.c` `drm_ioctl` (the nouveau port's DRM core) copies back `usize`
bytes when the caller's command has `IOC_OUT`, also after a handler error.

### 11.1 CONTROL_REF for rage128, radeon, unichrome and nouveau (decision 1)

**Record (ABI).** `struct ciuki_drm_ioctl_ref` (16 bytes:
`argument_address`, `argument_bytes`, `data_address`, `data_bytes`) and
`CIUKI_DRM_IOCTL_ARGUMENT_MAX` (4096) in `abi.h`, with rows in
`tests/host/abi_layout_test.c` (ABI section: 4 767 checks, PASS). No new DRM
kind, syscall or message number: the record travels as `CIUKI_DRM_CONTROL_REF`
(10, round 3), told apart from Savage's 28-byte `ciuki_drm_cmdbuf_ref` by its
size (`render3d_wire_valid` accepts 0, 16 or 28 bytes; `drm_dispatch`
checks the size the transport read, `drm_control_ref.record_bytes`). The
highest DRM kind on the integration branch is 10 (main has none); kind 11
stays free.

**Shared glue** (`core/render3d_transport.c` `direct_control`, `drm.h`):
for a 16-byte record the transport copies the argument once into the
retained direct buffer before taking the service reservation (Linux's kdata,
copied before `drm_global_mutex`), passes it as `drm_control_ref.argument`,
and copies the family's reply bytes of it back after the control (11.2).
`drm_user_copy` gains `write` (`copy_to_user` through `ua_write`). A size
above the bound is `EINVAL`, an argument outside the caller's memory
`EFAULT`, before any copy.

**Per family** (each port copies its data range once, where upstream calls
`copy_from_user`/`copy_to_user`, through the transport's copies):

| Family, command | Kernel copies of the caller's bytes, round 4 | Round 5 | Linux |
| --- | --- | --- | --- |
| unichrome PCICMD | record → direct buffer, then upstream `copy_from_user` → `pci_buf` (2) | caller → `pci_buf` by upstream's `copy_from_user` (`via_dri1.c` 3212) (1) | 1 (`via_dispatch_pci_cmdbuffer`) |
| unichrome ALLOCMEM/FREEMEM | 16-byte record (1) | argument (1), reply copied back | 1 + `_IOWR` copy back |
| rage128 VERTEX/INDICES/BLIT | header and vertices → direct buffer, vertices → DMA buffer (2) | header → argument (1); vertices caller → DMA buffer `m->vertices` (1) | 0 for vertices (client-mapped DMA buffer), SAREA shared |
| rage128 STIPPLE | 2 | upstream `copy_from_user` from the caller (`r128_state.c` 1504) (1) | 1 |
| radeon CMDBUF | record → direct buffer, upstream `drm_buffer_copy_from_user` (2) | caller → the pages `drm_buffer_alloc` then takes; the CiukiOS policy checks that copy, upstream's copy finds source = destination (1) | 1 (`radeon_state.c` 2894-2899) |
| radeon TEXTURE, STIPPLE, CLEAR boxes | 2 | upstream `copy_from_user` from the caller (1) | 1 |
| radeon GART_WRITE (CiukiOS private) | record → direct buffer, → GART pages (2) | caller → staging, → GART pages (2, unchanged) | 0 (client-mapped GART heap) |
| nouveau GEM_PUSHBUF | user-side flattening copy, record → direct buffer, `u_memcpya` from it (2 kernel) | header and the 64-byte request → argument; `u_memcpya` of push/buffers/relocs from the caller (`nouveau_gem.c` 525-540, 551, 668-678); presumed offsets `DRM_COPY_TO_USER` into the caller's list (460) (1) | the same |
| nouveau BO_WRITE / BO_READ (private) | record (with data) → direct buffer, `bo_access` memcpy (2); BO_READ's data never came back (11.2) | caller ↔ object mapping page by page (1) | 0 (mmap) |

- Port glue: `uc_mesa_wire_ref` (unichrome), `r128_mesa_control_ref`,
  `radeon_mesa_control_ref` (with `stage_cmdbuf`), `nv_mesa_control_ref`
  (`pushbuf_ref`, `bo_range_user`), each family's `control_ref` driver op.
  Each port's `copy_from_user` reads the caller's memory only inside its
  `control_ref` (unichrome/r128: a per-call `user`; radeon/nouveau: user
  windows checked before the kernel windows); every other call keeps the
  kernel-window semantics, so a caller's address can never be resolved to
  kernel memory. The nouveau index check of relocations (fx-mesanv) runs on
  the one copy `u_memcpya` takes (`port.c` copy hook) instead of a second
  copy before the ioctl.
- User side (32-bit builds: CiukiOS and i686 host models): `unichrome_wire.c`
  names Mesa's command words; `r128/wire.c` and `radeon/wire.c` name the
  record head and the payload after it (the adapters' own staging copy in
  user space stays); `nouveau/wire.c` sends libdrm's request with its own
  pointers and the BO bytes (`cm_nouveau_request` from `nouveau.c`, which no
  longer flattens or copies BO data into records). 64-bit host models keep
  the inline CONTROL record, as Savage's.
- **Defect found and fixed (radeon port):** `ciuki_radeon_kmalloc(0)`
  returned NULL, so `drm_buffer_alloc`'s zero-byte last page made every
  command buffer of a whole number of pages (4 096, 8 192, ... 65 536 bytes)
  fail with `-ENOMEM`; Linux `mm/slab.c` returns `ZERO_SIZE_PTR`, which
  `kfree` ignores. The port now does the same. `mesa_radeon_test.c`
  `page_multiple`: fails with the round-4 `port.c` (assertion at line 170,
  `build/codex/q3cpu5/logs/mesa_radeon_round4_port.log`), passes now.

**Host evidence.**
- `tests/host/test_mesa_ref_wire.py` (new): the real WGL replays of the four
  families built as i686 ELF (the i686 Mesa of `test_mesa_x86asm`), every
  command a CONTROL_REF through `tests/host/drm_transport_model.h` into the
  production ports: unichrome 89 CONTROL_REF (8 ALLOCMEM replies, 10 492
  data bytes read once), rage128 192 (2 114 748 bytes), radeon 232
  (R100 and R200, 1 474 716 bytes), nouveau 526 through the Linux v3.3 port
  (345 replies, 466 808 bytes read, 16 400 400 written straight into the
  client's BO shadows). All four PASS with their pixel/state assertions.
- `render3d_completion_test.c` (production transport): record, argument and
  data at three addresses; the argument arrives as a kernel copy, the data
  is read and written through `drm_user_copy`, the reply reaches the
  argument, no worker poll, `EINVAL` above the bound, `EFAULT` for an
  argument or data range outside the caller's memory.
- `mesa_radeon_test.c`: the one-copy staging is measured (`staged_bytes` =
  payload: `drm_buffer_copy_from_user` found every byte in place) and a data
  range shorter than `payload_bytes` is refused.

### 11.2 Replies of CONTROL records reach the caller (decision 2)

Before this round the transport never copied a CONTROL record back (round 4
report, decision 2): every reply a family writes into its record was lost on
the real kernel, while the host models passed the caller's own buffer to
`drm_dispatch` and so never saw it. Now `direct_control` copies
`drm_control_out` bytes of the kernel copy back after the control (also after
a handler error, as Linux), `EFAULT` when that copy fails; the driver's
`control_out` (new optional `drm_driver` member) is Linux's `out_size`, a
pure function of the command and the record.

Audit of every family's record:

| Family | Reply in the record | Linux | `control_out` |
| --- | --- | --- | --- |
| Savage, mach64, rage128, radeon, sis, tdfx | none: results travel in the render3d arguments (`sequence_lo/hi`, `ordinal_*`, `pitch`) | | none |
| unichrome | ALLOCMEM `index`, `offset` | `DRM_IOCTL_VIA_ALLOCMEM` is `DRM_IOWR`; FREEMEM, PCICMD, CMDBUFFER `DRM_IOW`, FLUSH `DRM_IO` (`via_drm.h` 86-95) | 16 bytes for ALLOCMEM only (FREEMEM writes nothing and Linux copies nothing back) |
| nouveau | GETPARAM, SETPARAM, CHANNEL_ALLOC, NOTIFIEROBJ_ALLOC, GEM_NEW, GEM_PUSHBUF, GEM_INFO, GEM_FLINK, GEM_OPEN; BO_READ's bytes | the `_IOC_READ` direction of the table entry (`nouveau_channel.c` 475-488, `nouveau_drm.h` 205-216, `drm.h` 637-639) | header + `_IOC_SIZE` of the record; + the flattened buffer list (presumed offsets) for an inline GEM_PUSHBUF; the whole BO_READ record |
| i810 | `last_enqueue`, `last_dispatch`, `last_quiescent` in the SAREA copy | written into the shared SAREA (`i810_dma.c` 955-956, 996, 1019, 1114-1115) | `sizeof(drm_i810_sarea_t)` (the record's head) |
| mga | SET_FENCE's fence; the SAREA copy upstream updated | Mesa `mgaioctl.c` 58 sends SET_FENCE with `drmCommandWriteRead` (`_IOWR`), which v3.3 `drm_ioctl` copies back by the caller's direction; SAREA shared | header + argument + SAREA |

**Tests that fail without the fix.**
- `render3d_completion_test.c` compiled against the round-4 transport core
  (`git show HEAD:src/kernel/core/render3d_transport.c`): assertion at line
  196 (the record's reply bytes), exit 134; with this round's core it passes
  (`CONTROL reply: ... PASS`).
- The WGL replays through `drm_transport_model.h`, with
  `DRM_MODEL_NO_REPLY=1` (the copy back skipped, as the round-4 transport):
  unichrome exit 134 (Mesa `via_alloc_texture` gets index 0 and takes another
  path, `transfer` assertion), nouveau (kernel port) exit 134 (FIFO init
  fails: GEM_INFO `ENOENT`, CHANNEL_FREE `EINVAL`), mga exit 1
  (`drmMgaSetFence: -22`), i810 exit 134 (the replay itself does not depend
  on the ages; the test asserts one reply per control). Without the variable
  all four pass: unichrome 8 replies, nouveau 345, i810 31 of 31, mga 117 of
  117.

### 11.3 PRESENT_PLANE in the wire check (decision 3)

`render3d_wire_valid` had no case for `CIUKI_DRM_PRESENT_PLANE`, so the
single-buffered front flush of `sdk/mesa/device.c` got `EINVAL` from the real
kernel before any driver saw it. It is now accepted with no payload, like
PRESENT (the plane is the resource; `drm_dispatch` checks it).
`render3d_completion_test.c`: PRESENT_PLANE (BACK, 0 bytes) through
`w32_render3d_call` reaches the driver's `present_plane`; with 4 bytes it is
`EINVAL`. The round-4 header returns false for it (scratch check,
`round-4 render3d_wire_valid(PRESENT_PLANE, bytes 0) = 0`).

### 11.4 Transport failure versus refusal (decision 4)

Confirmed by the lead; nothing changed.

### 11.5 Shadow status (decision 5)

Implementer date 2026-11-22 00:00-00:45 CET (a second implementer session of
this round, in the same worktree; host evidence only: no QEMU, no image
build, no hardware run).

**Sources (pinned trees in `third_party/`).**
- xf86-video-savage 2.3.9 (`third_party/xf86-video-savage-2.3.9/upstream/src`):
  - `savage_dri.c` 649-686: SAVAGEDRIScreenInit enables ShadowStatus by
    default for direct rendering, adds one 4096-byte `DRM_CONSISTENT` map
    (`drmAddMap`) and sets `ShadowPhysical`/`ShadowVirtual` to it; 270-320:
    the X server keeps its event counter in word 1023 of the page in step
    with the DRM (Wakeup/BlockHandler).
  - `savage_driver.c` 3292-3307: after DRI init the 2D waits become
    `ShadowWaitQueue`/`ShadowWait`; 3483-3486: when the setting changes after
    ScreenInit, X reruns `SavageInitShadowStatus` + `SavageInitialize2DEngine`;
    3320: `SavageModeInit` (hence `SavageInitialize2DEngine`) runs after
    DRI init, so the first engine program already carries the page;
    430-452 `ShadowWait` (BCI WAIT 2D + event tag, polls
    `ShadowVirtual[eventStatusReg]`); 455-475 `ShadowWaitQueue` (slots capped
    at `bciThresholdHi`, polls `ShadowVirtual[0] & bciUsedMask`); 500-516,
    558-620: `WaitQueue4`/`WaitIdleEmpty4`/`WaitIdle4` switch themselves to
    the shadow variants whenever `ShadowVirtual` is set; 3176-3179
    (`SavageInitStatus`): `bciUsedMask` 0x1fffff, `eventStatusReg` 1 on the
    Savage4 family and SuperSavage; 1926-1939: `bciThresholdHi` = COB/4 + 32
    - 2560 ("max command size: 2560 entries"), `Lo` = Hi - 2560 (32/0 without
    a COB); 3263-3292: DRI requires the COB and is offered on Savage3D/MX,
    Savage4, ProSavage(DDR), Twister and SuperSavage, never Savage2000.
  - `savage_accel.c` 158-195 (`SavageInitialize2DEngine`, Savage4 family and
    SuperSavage): MM48C10 = `((lo & 0x1fffe0) << 11) | ((hi & 0x1fffe0) >> 5)`
    (165-169); with ShadowStatus MM48C0C = `ShadowPhysical | 1` and MM48C18
    |= 0x0E with the COB (0x0A without), otherwise MM48C0C = 0 and 0x0C
    (173-193); `savage_regs.h` 115-123 (MM48C18 bit 1
    `ENABLE_COMMAND_BUF_STATUS_UPDATE`, MM48C0C bit 0
    `ENABLE_SHADOW_STATUS_UPDATE`).
- Linux v6.1.100 savage DRM (`third_party/linux-savage-drm/savage_bci.c`):
  53-79 `savage_bci_wait_fifo_shadow` (wait until `(status_ptr[0] &
  status_used_mask) < bci_threshold_hi`; the debug bound at 61 admits at most
  `cob_size + SAVAGE_BCI_FIFO_SIZE - threshold` words); 134-155
  `savage_bci_wait_event_shadow` (`status_ptr[1] & 0xffff`); 179-201
  `savage_bci_emit_event` (`status_ptr[1023]` coordination with X); 263-266,
  959-988 (freelist and `SAVAGE_BCI_EVENT_WAIT` read `status_ptr[1]`);
  858-878 `savage_do_init_bci` selects the shadow waits when X passed a status
  map, the register waits (`savage_bci_wait_fifo_s4`, 103-124;
  `savage_bci_wait_event_reg`, 158-178) otherwise; `savage_drv.h` 522-525:
  every `BEGIN_BCI(n)` calls `wait_fifo(n)`; `savage_bci.c` 523-558
  `savage_fake_dma_flush` issues one `BEGIN_BCI` per 1024-word faked-DMA page.

**What changed.**

| Step | Upstream with DRI | CiukiOS before | CiukiOS now |
| --- | --- | --- | --- |
| status page | 4096-byte `DRM_CONSISTENT` page at DRI screen init | none (MMIO reads, Linux's path without a page) | one pinned page below 4 GiB (`pmm_alloc_contig`, write-back alias checked with `vmm_cache_alias_ok`, claimed `MM_DMA`, never freed this boot), taken at the DRI screen bring-up of the first Mesa client after the AGP screen part (`savage3d_owner.c` `savage_shadow_screen`, `shadow_platform`) |
| bus mastering | `pci_enable_device` (bridge too) + `pci_set_master` at DRM load | set only by the agp=1 bring-up (`ciuki_agp_set_master`, fx-savageagp fix 5) | required: the page is used only when the AGP screen came up this boot and the card's and its upstream bridge's PCI command bit 2 read back set; no new config-space write |
| register program | `SavageInitialize2DEngine` with ShadowStatus/ShadowPhysical | ShadowStatus off | the same upstream routine: `savage_ddx_shadow_status` (`ddx.c` 667) sets ShadowStatus/ShadowPhysical and reruns `SavageInitialize2DEngine` + `SavageSetGBD` (the pair of `savage_driver.c` 3483-3486); restarts pass it in the DDX config (`engine_ddx.c`, `ddx.c` 296) |
| FIFO credit wait | `savage_bci_wait_fifo_shadow`: word 0 < threshold_hi, one wait per `BEGIN_BCI` (<= 1024 words) | MM48C60 read, exact free count | `owner.c` `fifo_space_shadow` (835): word 0 & 0x1fffff < `shadow_hi` admits min(COB+32-hi = 2560, 1024) words per read; every CiukiOS bound kept (window deadline, read cap, slices, yields, final observation); a sleep only when the floor the page proves (`shadow_lo` = 27 680 entries queued while word 0 >= hi) covers two ticks at the measured drain rate (fx-savageagp feed rule) |
| event wait / ring poll | `status_ptr[1]` | MM48C64 | `drm_event_word` (1096): word 1 of the page; `savage2d_drm_poll` and therefore `savage2d_drm_wait`/`_finish` |
| sleep floor in the event wait | - | MM48C60 read | word 0 floor rule (1170) |
| strict idle proof | (X: `ShadowWait` = WAIT + tag) | MM48C60 + MM48C64 | unchanged on MMIO (owner's WaitIdleEmpty4 predicate, savage2d.h); counted |
| tag rebase after an idle proof | `status_ptr[1023]` software counter | MM48C64 | unchanged on MMIO (one read per idle-to-busy transition); counted |
| desktop 2D waits (DDX) | `ShadowWaitQueue`/`ShadowWait` | MMIO | MMIO: `ShadowVirtual` is left NULL (see below) |
| after a CR66 reset | - | - | `reset_engine` drops `shadow_on` (SavageGEReset does not reprogram MM48C0C); the next `start_engine` re-qualifies (1809) |

**Why the DDX's 2D waits stay on MMIO (decision taken).** With
`ShadowVirtual` set, upstream's `WaitIdle4`/`WaitIdleEmpty4` become
`ShadowWait`, which emits its own event tag; X keeps that tag consistent with
the DRM through the DRI lock and status word 1023. The CiukiOS owner serves 2D
and 3D alone, reconciles its ring tags by exact match (`savage2d_drm_poll`
"unexpected_event") and lets desktop operations run with 3D batches still
queued (`copy_rect` → `savage_ddx_sync`): a DDX tag between two ring tags
would be declared a hang. So only `ShadowStatus` and `ShadowPhysical` are given
to the DDX (the register program is upstream's), and only the DRM waits read
the page, which is what decision 5 names (savage_bci.c's waits). The page's
word 1023 coordination is not needed with a single tag writer.

**CiukiOS-only checks (upstream trusts the page).**
1. Bus mastering proven before use (AGP screen up; card and bridge PCI
   command bit 2 set), so the page is never enabled on a path whose master
   cycles the bridge may not forward (the fx-savageagp freeze class).
2. Qualification after every program (`shadow_qualify`, 1711): WAIT both
   engines + an event tag through the owner's `send_bci_domain`, completion
   proven on MMIO as before, then the same tag in word 1 within
   `SHADOW_LATENCY_US` = 100 us of that proof and word 0 below `shadow_hi`.
   No tag within 20 ms: `no_update`; a tag later than 100 us: `slow_update`;
   bad word 0: `status_word`; then upstream's off program (ShadowStatus reset,
   `SavageInitialize2DEngine` again, `savage_driver.c` 3483-3486), an idle
   proof, and no retry this boot. The 100 us bound keeps a 9x margin under the
   rule's own tolerance: with one 1024-word page admitted per read, a word-0
   update lagging the threshold crossing by less than two pages of PIO
   (about 0.9 ms at 0.45 us per UC write) cannot overrun the COB.
3. Credit capped at one faked-DMA page per read (upstream's per-`BEGIN_BCI`
   wait), not the 2560-entry room in one go.
4. The durable fallback: the page is only used in an agp=1 client, which runs
   under the AGP attempt marker; a freeze leaves the marker, the next boot
   falls back to agp=0 and so also to the registers.

**Records.**
- once, first client: `[3d] shadow screen on=<0|1> reason=<on|agp_off|no_device|device_master|bridge_unknown|bridge_master_off|no_page|page_cache|busy|no_update|slow_update|status_word|chip|no_cob|thresholds> phys= device_command= bridge_command= error=`;
- each qualification: `[accel] savage shadow on phys= tag= word0= lag_us= hi= lo= credit=`
  or `[accel] savage shadow refused reason= phys= tag= word0= word1= lag_us= registers=mmio scope=boot`;
- per second, appended to `[3d] feed`: `shadow=<0|1> shadow_reads=<page reads of the DRM waits> mmio_reads=<status/event register reads of the DRM waits, idle proofs and rebases> shadow_waits=<FIFO credit waits the page answered>`;
  busy/queued/idle keep classifying MMIO reads only (word 0 is a threshold
  snapshot, not the engine's present state).

**Host evidence** (each under `flock build/codex/q3cpu5/test.lock nice -n 19`,
logs `build/codex/q3cpu5/shadow/`, summary `summary.txt`):

| Command | Exit | Result |
| --- | ---: | --- |
| `python3 tests/host/test_savage_shadow.py` (new: `tests/host/savage_shadow_test.c` on the production owner + DDX, a chip model writing the page on tag retire and threshold crossings with a bus latency) | 0 | 7 PASS lines: page qualified (MM48C0C = page\|1, MM48C18 0x0E, MM48C10 hi/lo decode = 30 240/27 680), GPU-bound stream of 3x22 932 words with no overflow and no register read in any credit wait (1 rebase read; the same stream on registers: 4 660 reads); ring completion from the page, no register read; never-updating page refused with upstream's off program (MM48C0C = 0, MM48C18 0x0C) and the register waits carry on; late (>20 ms) and slow (500 us) pages refused, 90 us qualifies; the per-page rule tolerates an 0.8 ms lag without overrun; CR66 reset drops the page, a restart re-qualifies it, a restart without updates turns it off; misaligned/busy enables refused |
| same, `--ubsan` | 0 | |
| `python3 tests/host/test_savage_owner.py` | 0 | production activation unchanged (no page requested) |
| `python3 tests/host/test_mesa_savage.py` | 0 | FIFO, COB, async, feed and sleep models unchanged |
| `python3 -m unittest tests.host.test_q3perf3.Q3Perf3Tests.test_driver_records` | 0 | `[3d] feed` with the four appended fields (`tests/host/mesa_perf_records_test.c` updated) |
| `python3 -m unittest tests.host.test_render3d.RenderTests.test_owner` (final, after the agp=1 bus-master rule) | 0 | variants 1-76 + 24 failure runs; hosted builds take no page (`reason=hosted` asserted); item 6 paths asserted |
| `test_render3d` `test_q3_savage`, `test_mesa_async`, `test_mesa_submission`, `test_worker`, `test_service` | 0 each | |
| `test_savage_ddx.py`, `test_savage_family`, `test_savage_reset`, `test_registry_rollback`, `test_kernel_boot_statics`, `test_edid.py`, `test_xddx`, `test_display_driver_model`, `test_selftest`, `test_area_selftest` | 0 each | |
| kernel compile, `scripts/build_kernel.py` CFLAGS (`-I src/kernel/include -I src/kernel/fs -c`): `s3savage/{owner,ddx,engine_ddx,savage3d,savage3d_owner,platform}.c` | 0 each | `kcc.log` |

Before the change `savage_shadow_test.c` does not build (no
`savage2d_shadow_enable`); its behavioural baseline is the same model stream on
the registers, run in the same binary (4 660 register reads inside the credit
waits of three GPU-bound frames, 33 per frame in the CPU-bound second below).

**`[3d] feed` before/after in the model** (`SAVAGE_SHADOW_FEED`, the round-1
trial's typical second: 29 frames, side=cpu; 26 controls of 3 150 words per
frame, 1 ms of game/Mesa CPU between them, GPU faster than the PIO):

| present_overlap | before: mmio_reads / s (per frame) | after: mmio_reads / s (per frame) | after: shadow_reads / s (per frame) |
| ---: | ---: | ---: | ---: |
| 0 (default: drain + idle proof per frame) | 958 (33.0) | 59 (2.0) | 3 161 (109.0) |
| 1 (Part B: one poll per frame) | 789 (27.2) | 2 (0.1) | 3 050 (105.1) |

The remaining register reads are the strict idle proof of the drained
presentation (present_overlap=0) and the tag rebase.

**Projection delta.** Per-read cost: no measurement of a non-held MMIO status
read on the T23 exists in the repo; the fx-savagecob model uses 1 us
(`docs/validation/fx-savagecob.md` 140), and a typical uncached read across
the AGP bridge is of that order. A RAM read of a line the chip has just
written (snooped, so a cache miss) costs about 0.1 us on a Pentium III-M.
- CPU-bound timedemo (round-1 typical second): 25-31 register reads per frame
  become ~105-109 RAM reads: about 0.02-0.03 ms less per frame (30 reads x
  1 us minus 107 x 0.1 us), i.e. +0.02 fps at 29 fps. **The round-4
  projection (33-36 fps, up to ~39 with round 1's model error) does not
  move**; 40 fps is not shown by this change.
- Backpressure (queue at the COB limit: menu, GPU-bound scenes): on the trial
  machine a status read with the queue full cost about 105 us
  (`fx-savagecob.md` 162-163, the read held while the BCI is full); in shadow
  mode those reads are RAM polls, so the held-read CPU stalls (and the
  interrupt latency they add) disappear. The fx-savageagp feed rule already
  sleeps through most of them; the gain is in the polls that remain.
- If, contrary to the model, non-held reads on the T23 are also slow (several
  us), the timedemo saving scales with them (30 reads x N us per frame); the
  `[3d] feed mmio_reads` field of the next run gives the count to price.

**Hardware procedure items** (folded into 11.8).
1. Run with `display3d.cfg agp=1` (the page requires the agp=1 bring-up's bus
   mastering). With agp=0 expect `[3d] shadow screen on=0 reason=agp_off` and
   the registers as before.
2. At the first Quake III client: `[3d] shadow screen on=1 reason=on
   phys=<below 4 GiB> device_command=<bit 2 set> bridge_command=<bit 2 set>`
   and `[accel] savage shadow on ... lag_us=<small> hi=30240 lo=27680
   credit=2560`. A refusal names its reason (`no_update`, `slow_update` with
   `lag_us`, `bridge_master_off`, ...): the run continues on the registers;
   report the line.
3. Per timedemo second: `[3d] feed ... shadow=1 shadow_reads=<~3 000>
   mmio_reads=<~60 with present_overlap=0, ~0 with 1> shadow_waits=`.
   Compare `[3d] cpu display/game_us` and the timedemo fps with the agp=1 run
   of the previous image.
4. A hang with `shadow=1` (`[accel] savage feed-stop`, `3d-hang
   reason=fifo_timeout|event_timeout`): the AGP attempt marker turns agp (and
   the page) off at the next boot; report both boots' `[accel] savage shadow`
   and `[3d] shadow screen` lines.

**Remaining gaps.**
- The chip's word-0 update rule (writes at the MM48C10 crossings) is read
  from the upstream code; the Savage databook is not public. The CiukiOS
  qualification checks the event word and the lag, not the crossing writes;
  a chip that writes word 1 but never word 0 would show `shadow_waits=0` and
  `fifo_timeout` hangs only if the COB actually fills (the word-0 snapshot of
  the qualification is an empty queue). The first agp=1 run must show
  `shadow_waits>0` in a GPU-bound second (menu) without hangs.
- No page without agp=1 (no Linux-equivalent bus-master bring-up on the
  agp=0 path); a lead/owner decision if wanted (decision needed 1).
- No display3d.cfg switch of its own (the system settings parser is outside
  this lane); the AGP switch and marker cover it (decision needed 2).
- The DDX's desktop waits stay on MMIO by design (above).
- Savage3D/MX/2000 and the other Savage4-class chips are not enabled: CiukiOS
  runs the Savage DRM only on SuperSavage (`savage2d_drm_queue`); the
  qualification refuses any other chip (`chip`).

### 11.6 AGP marker path (decision 6)

**Source.** `config/native-layout-folders.json` (id 50, key `SETTINGS`,
compatibility `/System/Settings`) and its generated
`src/shared/native_machine_locations.inc` (`{50,"/CiukiOS/System/Settings",
"/System/Settings"}`), read through `nl_name_machine_path`
(`src/shared/native_locations.h`); `native_layout_active`
(`src/kernel/fs/native_namespace.c` 319); `core/system_settings.c`
`read_machine_setting` (reads display3d.cfg from `C:\CIUKIOS\SYSTEM\SETTINGS\`
on a native layout, `C:\SYSTEM\SETTINGS\` otherwise); `drivers/video/attempt.c`
`key_path` 54-63 (writes the markers at the logical
`C:/system/settings/accel-<id>-<vendor>-<device>.cfg`, which the layout view
maps to the physical SETTINGS folder, `fs/vfs.c` `layout_view` 1850-1859).
Note: in this tree attempt.c does not itself resolve the folder ID (the
fx-nlclass6 report says it does); its logical path and the layout view give
the same physical folder as folder ID 50.

**Change** (`savage3d_owner.c`): `savage_settings_path` builds paths from
folder ID 50 (`SAVAGE_SETTINGS_FOLDER`) and `native_layout_active()` (weak).
- The AGP fallback rewrite (was `"/System/Settings/" SYSTEM_DISPLAY3D_FILE`,
  line 1951 in the directive) now writes `<SETTINGS>/display3d.cfg`:
  `/CiukiOS/System/Settings/display3d.cfg` on a native layout, the same file
  system_settings.c reads; `/System/Settings/display3d.cfg` otherwise
  (unchanged).
- The marker record (was `marker=C:/system/settings/accel-agp-...cfg`, :1931)
  and its comment (:1904) name the real path: `C:<SETTINGS>/accel-agp-<vendor>-<device>.cfg`.
- The same class, audited in this file: the `[agp] switch` record named
  `C:\SYSTEM\SETTINGS\display3d.cfg`; it now names `C:<SETTINGS>/display3d.cfg`.
  The fallback record appends `path=C:<SETTINGS>/display3d.cfg`.
- Not changed (outside this file/lane, same class): `fs/sysvc_jobs.c` 212
  (`ciuki-update display3d` rewrite, `"/System/Settings/"` literal) and
  attempt.c's logical spelling; both still reach the right file through the
  layout view.

**Host evidence** (`tests/host/savage3d_owner_test.c`, `test_owner`):
variant 76 runs with `native_layout_active()` true and asserts the rewrite path
`/CiukiOS/System/Settings/display3d.cfg`, the marker records
`marker=C:/CiukiOS/System/Settings/accel-agp-5333-8c2e.cfg`, the switch record
`(C:/CiukiOS/System/Settings/display3d.cfg)` and the fallback record's `path=`;
the other variants (74: agp=1) assert the legacy `C:/System/Settings/...`
spellings. Command and exit code in the summary table above.

### 11.7 Projection after round 5

No hardware figure exists for rounds 2-4 yet; the model stacks on 10.5
(27.5-30.4 ms per frame, 33-36 fps).

| Change | ms/frame | Basis |
| --- | ---: | --- |
| shadow status page (agp=1) | -0.02 to -0.03 | 11.5: 25-31 status/event register reads per frame become ~105-109 RAM reads (1 us vs ~0.1 us each) in the CPU-bound second; larger only under backpressure (held reads of ~105 us, fx-savagecob) |
| CONTROL_REF of the other families, CONTROL replies | 0 | not on the T23 path (Savage already sends its 28-byte CONTROL_REF; Savage has no reply bytes: `drm_control_out` returns 0 after one pointer test per control) |
| PRESENT_PLANE accepted | 0 | Quake III is double-buffered; only single-buffered clients' front flushes change (they were refused) |

Frame 27.5-30.4 ms: **33-36 fps** by the model, up to about 39 with round 1's
measured under-estimate; **40 fps is still not shown**. The remaining levers
are those of 10.5: the PIO itself (5.4-5.8 ms, upstream-equivalent), the
verifier (about 3.3 ms, CiukiOS share about 0.8 ms), the full register state
per command buffer (0.2-0.3 ms) and Quake III with Mesa TNL in the game
thread (13-16 ms, to be named by `[3d] prof64`). The next hardware run's
`[3d] feed mmio_reads` prices the register reads that 11.5 removes; if a
non-held read on the T23 costs several microseconds the saving scales with
it.

### 11.8 Hardware procedure (rounds 3 to 5; replaces 10.6)

1. Canonical image from the integrated tree (`make build-full` under the
   usual scope). No build variant exists or is needed.
2. `display3d.cfg agp=1` (the shadow page requires the agp=1 bring-up's bus
   mastering; with agp=0 expect `[3d] shadow screen on=0 reason=agp_off`
   and the registers as before).
3. `acc-t23` first (fx-accept), then `games.q3.timedemo`; the timedemo's fps
   against 27.1 (round 1) and 20.0 (before).
4. At the first Quake III client: `[3d] shadow screen on=1 reason=on
   phys=<below 4 GiB> device_command=<bit 2 set> bridge_command=<bit 2 set>`
   and `[accel] savage shadow on ... lag_us=<small> hi=30240 lo=27680
   credit=2560`. A refusal names its reason (`no_update`, `slow_update`
   with `lag_us`, `bridge_master_off`, ...): the run continues on the
   registers; report the line.
5. Records over the timedemo seconds of the Quake III pid:
   - `[3d] submit`: `direct` = the controls per second (every Savage
     command, any family's CONTROL/CONTROL_REF); `jobs - direct` = the
     frame's worker jobs (PRESENT, transfers); `lock_us`/`max_lock_us` the
     waits for a worker poll; `dispatch_us / direct` the per-control cost in
     the game thread;
   - `[3d] cpu`: `display_us` down to the presents and polls; `game_us` up by
     the verifier and PIO;
   - `[3d] control`: `controls` and `verify_us` per control (expected about
     100-125 us, round 2 measured 156 us);
   - `[3d] feed ... shadow=1 shadow_reads=<~3 000> mmio_reads=<~60 with
     present_overlap=0, ~0 with 1> shadow_waits=`: `shadow_waits>0` in a
     GPU-bound second (the menu) without hangs confirms the chip's word-0
     updates (11.5, remaining gap);
   - `[3d] prof` / `[3d] prof64`: the hot functions (resolve with the link
     maps);
   - `[3d] mesa close ... flushes= fences= partial=`: `fences` about equal to
     the controls that emitted words; `partial` and `control_errors` must
     stay 0 for Quake III.
6. A hang with `shadow=1` (`[accel] savage feed-stop`, `3d-hang
   reason=fifo_timeout|event_timeout`): the AGP attempt marker turns agp
   (and the page) off at the next boot; report both boots' `[accel] savage
   shadow`, `[3d] shadow screen` and `[agp] attempt ... marker=<path>`
   lines (the marker and `[agp] switch` records now name the real SETTINGS
   folder path, 11.6).
7. A Quake III that stops at its first frame with `[3d] mesa control_error
   ... command=1` names a refused command buffer; after a transport failure
   every later control answers `-EIO`.
8. Not on the T23 (host evidence only): the rage128, radeon, unichrome and
   nouveau CONTROL_REF paths and the replies of 11.2; a single-buffered GL
   program on any family now gets its front flush (PRESENT_PLANE) instead of
   `EINVAL`.

## 12. Round 6 (lead decisions 2026-11-22 01:58, item 7 added 02:15)

Implementer date 2026-11-22 01:58 to 04:40 CET. Host evidence only: no QEMU,
no image build, no hardware run. Commands and exit codes:
`build/codex/q3cpu-report.md`; logs `build/codex/q3cpu6/logs/`. The round-5
report is kept as `build/codex/q3cpu5/report-round5.md`.

### 12.1 Shadow page with agp=0 (decision 1)

**Upstream does it on a PCI bus too** (pinned trees):

- xf86-video-savage 2.3.9 `savage_dri.c` 986-997: when AGP is off or its
  initialization fails, SAVAGEDRIScreenInit sets `IsPCI` ("[agp] AGP failed
  to initialize -- falling back to PCI mode") and goes on; 1001 then calls
  SAVAGEDRIMapInit, whose 649-686 enable ShadowStatus for direct rendering
  with no bus condition ("Enable ShadowStatus by default for direct
  rendering", one 4096-byte `DRM_CONSISTENT` map, the same map type as the
  PCI command DMA map of 630-647). `savage_driver.c` 1472 (IsPCI from the
  AGP capability), 1536-1553 (`Option "BusType" "PCI"` on an AGP card),
  1555 (`AgpDMA = !IsPCI`).
- `savage.man` 148-158: the option exists because of "a chip bug in the
  Savage graphics engine that can cause a bus lock when reading the engine
  status register under heavy load ... a large fraction of users with DRI";
  "When DRI is enabled then the default is on". 240-251: BusType PCI on an
  AGP card means "the AGP bus speed is not set and no AGP aperture is
  allocated" (CiukiOS agp=0), with DRI on (253-255).
- Linux v6.1.100 savage DRM (`third_party/linux-savage-drm/savage_bci.c`):
  561-577 `savage_driver_load` calls `pci_set_master` for every Savage, whatever
  the bus; `drivers/gpu/drm/drm_pci.c` `drm_legacy_get_pci_dev` runs
  `pci_enable_device` (whose `pci_enable_device_flags` first runs
  `pci_enable_bridge` on the upstream bridge: decode and bus mastering) for
  every legacy DRM driver (fx-savageagp section 4, citations of
  `drivers/pci/pci.c` 1989-2044); 720-728 take the status map X passed
  whatever `dma_type` is (AGP or PCI, 691-700), and 864-878 select the
  shadow waits whenever that map exists.

**Change.**

| Step | Upstream (PCI mode) | CiukiOS round 5 | CiukiOS now |
| --- | --- | --- | --- |
| bus mastering | DRM load: `pci_enable_device` (bridge first) + `pci_set_master` | only from the agp=1 bring-up (`ciuki_agp_set_master`) | agp=1: unchanged; AGP not up (agp=0, or a refused bring-up): `ciuki_agp_pci_master` (new, `drivers/agp/linux_port.c`): the port's PCI core (`pci_enable_device` with `pci_enable_bridge`, `pci_set_master`, the ported Linux code of fx-savageagp fix 5) on the display function, enumerating the PCI functions itself when no bring-up did; no chipset probe, GATT, aperture or AGP command register. Record `[pci] master device= command= bridge= bridge_command= agp=off` |
| ShadowStatus with DRI | on (unless forced off) | on only with agp=1 (`reason=agp_off` otherwise) | on with agp=0 as with agp=1 (`shadow=auto`, 12.2) |
| CiukiOS checks | - | both bus-master bits read back, qualification | unchanged (they now run on the agp=0 path too) |
| durable fallback | - | the AGP attempt marker (agp=1 only) | a durable attempt of its own, key `shadow` (`accel-shadow-<vendor>-<device>.cfg` in the SETTINGS folder), with the AGP attempt's rules (below) |

**Why the page needs its own durable attempt now.** Round 5's argument for
the page was that it ran only inside agp=1 clients, under the AGP attempt
marker, whose fallback (agp=0 at the next boot) also removed the page. With
the page on agp=0, that net is gone: a freeze caused by the page would
repeat at every Quake III start with the fallback configuration itself.
Windows 98 turns display acceleration features off "so that the computer
can still be used if there is a problem with the display adapter" (Resource
Kit chapter 26, Setting Graphics Compatibility Options), as fx-savageagp
adopted for AGP. So every client that uses the page runs under the
`shadow` attempt (`savage3d_owner.c` `savage_shadow_client`):
- begun before the first page program of the boot, or before the client
  runs on a page an earlier client programmed; the driver load and the page
  allocation come after the begin, so a marker left behind never meets a
  bus-master write of this boot;
- cleared by the client's clean close (after the idle proof, as the AGP
  attempt) and at once if this client ends up without the page (platform,
  qualification or busy engine);
- an engine fault (refused close, failed open) keeps it:
  `[3d] shadow fault reason= shadow= marker=retained next=shadow_off`;
- a marker an earlier client left: the page goes off for the boot (if this
  boot already programmed it, upstream's off program through the new
  `savage2d_shadow_disable`: ShadowStatus reset and SavageInitialize2DEngine
  again, MM48C0C = 0, MM48C18 without the status update, after the queued 2D
  work drained), `display3d.cfg` is rewritten with `shadow=0` and the other
  keys as this boot runs them, the marker is cleared only after the write:
  `[3d] shadow fallback shadow=0 reason=previous_attempt display3d= error=
  marker_cleared= page=off|busy|error retry="ciuki-update display3d
  shadow=auto" path=` (`busy`: 3D work was queued; each later client asks
  again until the page is off);
- a marker that cannot be written: no page for this client (fail closed; an
  already programmed page is turned off the same way).
Both fallbacks can follow one freeze of an agp=1 client; each rewrite now
writes `savage_display3d_now()` (the boot's switches minus what this boot's
fallbacks turned off), so the second keeps the first's decision
(`display3d.cfg` ends with `agp=0` and `shadow=0`). Before, the AGP fallback
wrote a fixed text that would have dropped any `shadow=` line.

**Records** (added to those of 11.5): `[pci] master ...` (agp=0 driver load,
once per boot), `[3d] shadow attempt begin|end pci= marker=C:<SETTINGS>/accel-shadow-<vendor>-<device>.cfg
previous= error=`, `[3d] shadow fallback ...`, `[3d] shadow off reason= on=
error=`, `[accel] savage shadow off reason= phys= registers=mmio scope=boot`,
`[3d] shadow fault ...`. `[3d] shadow screen` now names `switch=` and
`agp=up|off` (and `master_error=` on a platform refusal: `no_master`,
`master`); `reason=agp_off` is gone.

**Host evidence.**
- `tests/host/agp_test.c` (`test_agpgart`): `t23-pci-master`: firmware left
  the PCI-to-AGP bridge with decode and bus master off; without a bring-up
  the driver load enables the bridge (0007h, latency 64) before the card, no
  host-bridge or IGD write, no page allocated, AGP still `not_started`
  (`acquire`/`set_master` answer `-ENODEV`), a second call counted, another
  function refused; `pci-master-failed-bringup`: after a bring-up that found
  no AGP driver, the same devices are used.
- `tests/host/savage3d_owner_test.c` (`test_render3d` `test_owner`, variants
  now 1-81): 77 agp=0 `shadow=auto`: the driver load once (`pci_master;` is
  the only port call), `[3d] shadow screen on=1 reason=on switch=auto
  agp=off`, the page once per boot, every client's attempt open while it runs
  and cleared by its clean close; 78 a `shadow` attempt from an earlier boot:
  no driver load, no page, `display3d.cfg` = `# shadow=0 written by CiukiOS:
  ...\r\nagp=0\r\npresent_overlap=0\r\nshadow=0\r\n`, marker cleared, no I/O
  for later clients; 79 `shadow=0`: no driver load, no marker, no page,
  `reason=switch_off`; 80 agp=1 with both attempts left by one freeze: both
  fallbacks, `display3d.cfg` ends with `agp=0` and `shadow=0`; 81 an attempt
  left earlier in the same boot while the page is on (as a refused close
  leaves it): the next client's fallback asks for the off program, which finds
  3D work queued once (`page=busy`), and the following client turns the page
  off. Variants 1-76 unchanged (the fixture declines the page before 77).
- `tests/host/savage_shadow_test.c`: `shadow_disable`: the off request is
  `-EBUSY` while 3D work is queued, drains queued 2D work, runs upstream's off
  program (MM48C0C = 0, MM48C18 0x0C), no second enable this boot, the
  register waits carry on; nothing to do without a page.

### 12.2 display3d.cfg `shadow=auto|0|1` (decision 2)

X.Org's `Option "ShadowStatus" "boolean"` (`savage_driver.c` 302) is a
tri-state: unset, ConfigShadowStatus off and ForceShadowStatus FALSE, so
SAVAGEDRIScreenInit turns it on for DRI (`savage_dri.c` 650-654); set off,
ForceShadowStatus keeps it off (650); set on, it is on (1363-1371). CiukiOS:
- `shadow=auto` (the default; the key absent) and `shadow=1`: the DRI
  client's page as 12.1. X's other use of `on`, the non-DRI frame-buffer
  status area for the 2D waits (`SavageInitShadowStatus`, `savage_driver.c`
  3192-3213), is not taken: the desktop DDX waits stay on MMIO by design
  (11.5), so `1` and `auto` act the same today (decision needed 2).
- `shadow=0`: no driver load, no page, no marker:
  `[3d] shadow screen on=0 reason=switch_off switch=0 registers=mmio`.

Grammar (`system_settings.h` `system_display3d_parse`): `shadow=auto`,
`shadow=0`, `shadow=1`; any other value invalidates the whole file as for the
other keys (every switch keeps its default). The writers
(`system_display3d_format`; the terminal `DISPLAY3D`; `ciuki-update
display3d`) omit `shadow=auto`, so a file that sets only agp and
present_overlap stays valid for a kernel that predates the key (an update
rollback). Boot record `[settings] display3d agp= present_overlap= shadow=
source=`. Over SSH: `DISPLAY3D` (no argument: `agp= present_overlap=
shadow=`; `DISPLAY3D SHADOW=0|1|AUTO`, keys and values without case, audit
`display3d agp= present_overlap= shadow=`) and `ciuki-update display3d
shadow=auto|0|1` (lower case, as its other keys). `abi.h`'s comment of
`CIUKI_SYSTEM_SETTING_DISPLAY3D` names the key (no new number).

Host evidence: `agp_test.c` `switches` (shadow values, invalid values, the
writers' text round trip for every combination, the weak default `auto`);
`terminal_system_test.c` (`DISPLAY3D` shows `shadow=auto`, `shadow=0` written
and audited, `SHADOW=AUTO` removes the line, `shadow=2` and `shadow=`
refused, file unchanged); `system_services_test.c` (the SYSTEM setting
service accepts `shadow=0`/`auto`, refuses `shadow=2`/`shadow=on` with the
file unchanged).

### 12.3 attempt.c and sysvc_jobs.c through the SETTINGS folder ID (decision 3)

`system_settings.h` `system_settings_path` (new, shared by the three users)
builds `<drive><SETTINGS>/<leaf>` from folder ID 50 (`nl_name_machine_path`,
`native_layout_active`): `/CiukiOS/System/Settings` on a native layout,
`/System/Settings` otherwise. The native path is a fixed point of the layout
view (no view in `fs/native_namespace.inc` has a source that is a prefix of
it; `/System` maps to `/CiukiOS/System`), so the files are the same physical
files the old logical spelling reached; no migration.
- `drivers/video/attempt.c`: the keyed marker (`key_path`), the declared
  attempt files (`declared_path`: a descriptor's `DISPLAY_ATTEMPT_DECLARED`
  prefix is replaced by the folder) and the retry request
  (`DISPLAY_RETRY_LEAF`) are named through the folder ID; no
  `C:/system/settings` literal remains in the file. The descriptors keep
  their declaration grammar (`display_driver.h` `DISPLAY_ATTEMPT_DECLARED`,
  also used by `registry.c` `display_attempt_file`, which matches leaves).
- `fs/sysvc_jobs.c`: the display3d rewrite (was 212) and, in the same
  switch, ipx.cfg (was 198) are named through the folder ID.
- `savage3d_owner.c` `savage_settings_path` now calls the shared helper.

Same class, not changed (outside the two files named; all reach the right
physical file through the layout view): `fs/sysvc.h` `SYSVC_PERFORMANCE`,
`SYSVC_ACCEL_RETRY`, `SYSVC_CLOCK`, `SYSVC_POWER`; `include/ciuki/update.h`
`UPDATE_TRIAL_CFG`; `drivers/video/native.c` 212, `chipshiqv.c`,
`matrox/driver.c`, `sis/register.c`, `s3virge/driver.c` and the other
driver descriptors' own marker paths; `net/network_tcp.c` 89-92,
`fs/network_runtime.c` 375-391, `proc/setup_clock.c`, `drivers/joystick_storage.c`,
`vm/dosvm_game_ports.c`, `include/ciuki/netlog.h`, `ipx_config.h`;
`core/system_settings.c` `read_machine_setting` resolves the folder by the
`NATIVE.LAY` file at boot (before the layout is bound).

Host evidence: `display_attempt_test.c` `native_folder` (standalone run in
`test_display_driver_model`): on a native layout the keyed marker, a declared
file and the retry request live in `C:/CiukiOS/System/Settings`, a file in
the compatibility folder is not read; otherwise `C:/System/Settings`. The
shared VFS fixture compares names without case, as FAT does, so the existing
fixtures keep their logical spellings; `savage2d_test.c` and
`savage3d_owner_test.c` (variant 76 native) follow the new names;
`system_services_test.c` reads the display3d file back.

### 12.4 Radeon GART write with one copy (decision 4)

The private `CM_RADEON_GART_WRITE` (the client's GART heap mirror; Linux's
client writes its GART map itself) took two kernel copies through
CONTROL_REF (caller -> `port.arena` staging -> GART pages). Now
`radeon_mesa_host.gart_write_user` (optional) reads the caller's range
straight into the heap: verifier (`radeon_mesa_control_ref` stages nothing
when the host has it; `control_run` passes the caller's range), owner
(`mesa_owner.c`, quarantine only on a transport error, not on the caller's
`-EFAULT`), platform (`mesa_platform.c`), transport
(`radeon_mesa_cp_gart_write_user`, the same bounds as
`radeon_mesa_cp_gart_write`, a fault leaves a prefix of the client's own heap
written as a faulting `copy_from_user` leaves its destination). The
verifier's bounds check runs before any read. Without the hook (fixtures)
the staging copy remains.

Host evidence: `mesa_radeon_cp_test.c` (one read into the heap, bounds,
`-EFAULT`), `mesa_radeon_test.c` `gart_ref` (one caller read, bytes in the
heap, `gart_bytes`, `-EFAULT` counted as rejected, an out-of-heap range
refused before any read), `test_mesa_ref_wire` radeon (i686, every command a
CONTROL_REF: `2 GART writes (2 read from the caller once)` for R100 and
R200, frames as before), `test_mesa_radeon_wgl` (64-bit inline: `0 read from
the caller`), `radeon_mesa_lock_test.c` stub.

### 12.5 Suite lists (decision 5)

`scripts/test/host_kernel_tests.sh` (run by `make test-host`) now runs
`tests/host/test_savage_shadow.py` and `tests/host/test_mesa_ref_wire.py`
after `test_q3perf3.py`; `make test-host`'s `unittest discover` also finds
`test_mesa_ref_wire` (a unittest module). No other host suite list exists
in the tree (the QEMU suites in `tests/suites/` are not host suites).

### 12.6 Mesa swrast frames and thread stacks (decision 7, added 02:15)

**Who can reach swrast.**
- Native threads: none. The SDK ships no Mesa archive (`sysroot/lib` has
  `libgl.a`, the scalar engine of `sdk/libgl`, under the 4 KiB rule) and no
  program or SDK build script links `sdk/mesa`; `test_mesa_sdk`'s native
  configuration is a link/frame check only. `test_mesa_sdk.py` now asserts
  both facts.
- Win32 threads: every thread that calls GL on an HGLRC bound to a Mesa DRI
  context (`sdk/win32/opengl32/mesa.c`, a qualified hardware device):
  driver fallbacks and the entry points the classic drivers leave to swrast
  (`glCopyPixels`, `glDrawPixels`, `glReadPixels`, `glAccum`, zoomed spans,
  software triangles). Without a qualified device the HGLRC uses the
  opengl32 engine (`provider=software`), not Mesa. Quake III calls GL from its
  main thread, and from the `r_smp` render thread (`CreateThread` with
  stack size 0).

**Their stacks.** `proc/win32/personality.c` `w32_thread_init`: the main
thread reserves the image's `SizeOfStackReserve` and commits
`SizeOfStackCommit`; `CreateThread` without
`STACK_SIZE_PARAM_IS_A_RESERVATION` reserves the image's value too and
commits the requested size (Windows' rules); 1 MiB when the header has none;
growth through a guard page. `quake3.exe` (the demo the trial machine runs,
MSVC 6 linker): reserve 8 MiB (8 388 608), commit 4 KiB. Windows' default,
and what most MSVC images carry, is 1 MiB. The PE Mesa is compiled for
`i686-pc-windows-msvc`, so every frame over 4 KiB calls `__chkstk` first
(`_swrast_CopyPixels`: `call __chkstk`, `IMAGE_REL_I386_REL32`), and
opengl32.dll links `sdk/win32/services/stack.S` (map: `__chkstk` at
`7606f84c`): a large frame commits the stack page by page as on Windows.

**The defect.** Upstream already handles this: Mesa 7.11.2
`src/mesa/main/config.h` 153-167, "XXX: hack to prevent stack overflow on
windows until all temporary arrays [MAX_WIDTH] are allocated from the
heap", sets `MAX_WIDTH`/`MAX_HEIGHT` 4096 and the texture limits that keep
every texture within `MAX_WIDTH` (13 levels, 9 for 3D, 13 for cube maps,
rectangles 4096) under `#ifdef WIN32`; elsewhere `MAX_WIDTH` is 16384
(145-152), for Linux's 8 MiB thread stacks. The PE build undefines `WIN32`
(`sdk/mesa/compat-pe/pe_config.h`, to keep Mesa's legacy ICD and WGL out)
and so lost that block: opengl32.dll ran swrast with the POSIX 16384.

**Change** (no Mesa source edited): `pe_config.h`, force-included first in
every PE Mesa unit, reads `main/config.h` once with `WIN32` defined and then
undefines it; the header's include guard keeps Windows' values for every
later inclusion, and nothing else in config.h tests `WIN32`. The classic
drivers' own limits are all below the new maxima (r200/radeon/nv10/tdfx 12
levels, nv04/sis/unichrome 11 or less; savage, mga, i810, r128, mach64 derive
theirs from their heaps, bounded by `MAX_TEXTURE_LEVELS`).

**Measured** (canonical PE recipe, `sdk/mesa/build.py` `pe=True` with the x86
assembly, plus `-fstack-usage`; logs `pe_stack_before.txt`,
`pe_stack_after.txt`):

| | before (MAX_WIDTH 16384) | after (4096) |
| --- | ---: | ---: |
| largest frame | 327 980 `_swrast_CopyPixels` | 135 208 `_mesa_optimize_program` (shader compiler) |
| largest swrast frame | 327 980 | 82 220 `_swrast_CopyPixels` |
| `zoom_span` / `_swrast_read_rgba_span` / `_swrast_Accum` | 263 868 / 262 164 / 196 784 | 67 260 / 65 556 / 49 328 |
| swrast functions over 4 KiB (22): sum | 1 979 960 | 505 400 |
| all functions over 4 KiB (60): sum | 4 046 760 | 1 306 536 |

The sum over every swrast function above 4 KiB bounds any swrast call chain
(no recursion among them): 1.9 MiB before, more than a 1 MiB Win32 stack,
and 494 KiB now, half of the 1 MiB default. One real chain, a zoomed
`glCopyPixels` (Mesa `s_copypix.c` 150-192, `s_zoom.c` 130/311/323,
`s_span.c` 1134-1143): `_swrast_CopyPixels` (327 980) ->
`_swrast_write_zoomed_rgba_span` -> `zoom_span` (263 868) ->
`_swrast_write_rgba_span` -> `_swrast_stencil_and_ztest_span` (81 964) ->
the depth test: more than 0.64 MiB of swrast frames alone before, about
0.16 MiB now. Every frame over
4 KiB is static (probed by `__chkstk`; no alloca or VLA). The canonical
`scripts/win32/opengl32.py` build links with the change (its ISA and SIMD
audits pass; image size 6 283 264).

**Host evidence.** `tests/host/test_mesa_pe_stack.py` (new): the canonical
PE flags see Windows' limits and no `WIN32` after the configuration (fails
on HEAD's `pe_config.h`: `MAX_WIDTH` 16384, `MAX_TEXTURE_LEVELS` 15); the PE
recipe with `-fstack-usage`: swrast's frames over 4 KiB together at most
512 KiB, the largest swrast frame at most 96 KiB, every large frame static.
`test_mesa_x86asm` (matypes from the PE flags equal upstream's gen_matypes;
COFF assembly; the WGL replay with the assembly) passes. `test_mesa_sdk.py`
(native SDK configuration, unchanged: largest frame 327 980) now asserts that
nothing native links Mesa.

### 12.7 Projection after round 6

No hardware figure since round 1; the model stays at 10.5/11.7: frame
27.5-30.4 ms, **33-36 fps**, up to about 39 with round 1's measured
under-estimate; **40 fps is still not shown**.

| Change | ms/frame | Basis |
| --- | ---: | --- |
| shadow page with agp=0 | -0.02 to -0.03 (agp=0 runs) | as 11.5 for agp=1: 25-31 status/event register reads per frame become page reads; under backpressure the held reads (about 105 us each, fx-savagecob) disappear; `savage.man` 148-158: the page also avoids the status-register bus lock of Savage engines under heavy load |
| durable shadow attempt | 0 per frame | two marker writes per client (open and clean close), bounded to 2 s each, outside the frame path |
| opengl32 MAX_WIDTH 4096 | 0 on the hardware path | swrast runs only in fallbacks; smaller texture-image tables (13 levels) |
| radeon GART write one copy | 0 | not on the T23 path |

### 12.8 Hardware procedure (rounds 3 to 6; replaces 11.8)

1. Canonical image from the integrated tree (`make build-full` under the
   usual scope). No build variant exists or is needed.
2. Two runs, `display3d.cfg` with `shadow` absent (auto): first `agp=0`, then
   `agp=1` (`ciuki-update display3d agp=1`, reboot). `[settings] display3d
   agp= present_overlap= shadow=auto source=`.
3. `acc-t23` first (fx-accept), then `games.q3.timedemo`; fps against 27.1
   (round 1) and 20.0 (before), and the agp=1 run of the previous image.
4. At the first Quake III client:
   - agp=0: `[pci] master device=0000:01:00.0 command=0007
     bridge=0000:00:01.0 bridge_command=0007 agp=off` (a preceding `[agp]
     linux: info 0000:00:01.0: enabling bus mastering` says the firmware
     had left it off); agp=1: `[agp] master ...` as before;
   - `[3d] shadow attempt begin pci=5333:8c2e marker=C:/CiukiOS/System/Settings/accel-shadow-5333-8c2e.cfg
     previous=0 error=0` (the SETTINGS folder of the installed layout);
   - `[3d] shadow screen on=1 reason=on switch=auto agp=off|up phys=<below
     4 GiB> device_command=<bit 2> bridge_command=<bit 2> error=0` and
     `[accel] savage shadow on ... lag_us=<small> hi=30240 lo=27680
     credit=2560`. A refusal names its reason (`no_update`, `slow_update`,
     `bridge_master_off`, `master`, ...) and the run continues on the
     registers; its attempt ends at once (`[3d] shadow attempt end`).
   - At Quake III's exit: `[3d] shadow attempt end ... error=0` (and `[agp]
     attempt end` with agp=1).
5. Records over the timedemo seconds, as 11.8 step 5: `[3d] submit`, `[3d]
   cpu`, `[3d] control`, `[3d] feed ... shadow=1 shadow_reads=<~3 000>
   mmio_reads=<~60 with present_overlap=0, ~0 with 1> shadow_waits=`
   (`shadow_waits>0` in a GPU-bound second, the menu, without hangs confirms
   the chip's word-0 updates), `[3d] prof` / `[3d] prof64`, `[3d] mesa close
   ... flushes= fences= partial=`.
6. A/B for the page: `ciuki-update display3d shadow=0`, reboot, the same
   timedemo: `[3d] shadow screen on=0 reason=switch_off switch=0
   registers=mmio`, no `[pci] master` with agp=0; compare fps and `[3d] feed
   mmio_reads`. Restore with `ciuki-update display3d shadow=auto`. Over SSH,
   `DISPLAY3D` prints `agp= present_overlap= shadow=`.
7. A hang (`[accel] savage feed-stop`, `3d-hang reason=...`, or a freeze):
   at the next boot's first client `[3d] shadow fallback shadow=0
   reason=previous_attempt display3d=shadow=0 error=0 marker_cleared=1
   page=off ...` (with agp=1 also `[agp] fallback agp=0 ...`; display3d.cfg
   then holds both); the boot after reads `[settings] display3d ...
   shadow=0 source=display3d.cfg`. Report both boots' `[pci] master`, `[3d]
   shadow ...`, `[accel] savage shadow ...` and `[agp] ...` lines.
8. Items 7-8 of 11.8 unchanged. Not on the T23 (host evidence only): the
   radeon one-copy GART write (12.4) and the opengl32 swrast limits (12.6;
   Quake III's own stacks are 8 MiB).

### 12.9 Decisions and remaining gaps

Decisions needed (lead/owner):
1. `shadow=1` and `shadow=auto` act the same: X's other meaning of `on`, a
   frame-buffer status area for the 2D DDX waits without DRI
   (`SavageInitShadowStatus`), is not ported because the desktop DDX waits
   stay on MMIO by design (11.5). Port it (the owner's exact-match tag ring
   would need X's word-1023 coordination), or keep `1` as an alias?
2. The same-class literal paths listed in 12.3 (SYSVC_* and update.h macros,
   driver descriptors' own markers, network and clock files): one follow-up
   lane to name them all through the folder IDs?
3. A native Mesa (none is shipped): if ever linked by native programs, its
   GL threads need Linux-sized stacks (8 MiB, glibc's default) or the same
   Windows limits; decide then.
4. Both fallbacks rewrite display3d.cfg from the boot's switches (as the AGP
   fallback did): a `DISPLAY3D` change made earlier in the same boot is
   replaced. Acceptable, or read the file back first?

Remaining gaps:
- 40 fps not shown by the model; the next step needs the trial machine's
  `[3d] submit` / `prof64` / `shadow_waits` figures (decision 6: stop here).
- The page with agp=0 is unproven on hardware; the qualification (one event
  tag within 100 us) is what checks that the PCI-to-AGP bridge forwards the
  chip's writes with AGP off.
- The page stays programmed after the last client (as X keeps it for the
  server's life); the durable attempt covers the clients' lifetime, not
  desktop use after the last one exits.

## 13. Round 7 (lead decisions 2026-11-22 04:38)

Implementer, 2026-11-22. An earlier run of this round stopped at about 03:00
on the account's usage limit; this run went from 05:31 to 08:22 CET. Host evidence only:
no QEMU, no image build, no hardware run. Commands and exit codes are in
`build/codex/q3cpu-report.md`; logs are in `build/codex/q3cpu7/`. The round-6
report is kept as `build/codex/q3cpu6/report-round6.md`. Decisions 3 (other
literal settings paths: another lane), 4 (native Mesa GL thread stacks:
recorded, nothing shipped) and 5 (stop for hardware figures) need no code.

### 13.1 `shadow=1`: X's non-DRI status area for the 2D waits (decision 1)

Upstream (xf86-video-savage 2.3.9, `third_party/xf86-video-savage-2.3.9/upstream`):

- `Option "ShadowStatus" "on"` sets `ShadowStatus`, `ForceShadowStatus` and
  `ConfigShadowStatus` (`savage_driver.c` 1363-1371). `NoPCIRetry` defaults
  to 1 (1212).
- `SavageScreenInit` calls `SavageInitShadowStatus` and clears
  `ShadowCounter` before the mode program (3256-3257).
- `SavageInitShadowStatus` (3192-3219) takes `ShadowStatus` from
  `ConfigShadowStatus` and resets the register waits (`SavageInitStatus`).
  With the option on it points the status area at
  `FbRegion.base + CursorKByte*1024 + 4096 - 32` (the last 32 bytes of the
  4 KiB cursor area, past the 1 KiB cursor image). It installs
  `ShadowWaitQueue`/`ShadowWait` as `WaitQueue`/`WaitIdle`/`WaitIdleEmpty`.
- `SavageInitialize2DEngine` programs `MM48C0C = ShadowPhysical | 1` and
  `MM48C18 |= 0x0E` with the COB (`savage_accel.c` 173-182); off: 0 and
  `0x0C` (183-192).
- `ShadowWait` (`savage_driver.c` 429-452) returns at once without
  `NoPCIRetry`. Otherwise it advances `ShadowCounter` (0 skipped),
  sends `WAIT 2D` and event tag `0x98000000 + ShadowCounter`, and spins until
  status word `eventStatusReg` (1 on the Savage4 family, 3166-3167) holds
  the tag. `ShadowWaitQueue` (454-475) spins on word 0 below
  `bciThresholdHi`, or falls back to `ShadowWait`.
- With DRI, `SAVAGEDRIScreenInit` replaces the area with the DRM page
  (`savage_dri.c` 649-686). The X server and the DRM share one event counter
  through page word 1023 under the DRI lock: `SAVAGEWakeupHandler` fetches it
  (279-289), `SAVAGEBlockHandler` stores it (305-318), and Linux
  `savage_bci_emit_event` reads and writes it
  (`third_party/linux-savage-drm/savage_bci.c` 179-201). When the page goes
  away: `ShadowVirtual`/`ShadowPhysical` are cleared (`savage_dri.c`
  1317-1319), then "Resetting ShadowStatus" runs `SavageInitShadowStatus` and
  `SavageInitialize2DEngine` (`savage_driver.c` 3483-3486; also 3985-3988 at
  close).
- `savage.man` 148-158: "There is a chip bug in the Savage graphics engine
  that can cause a bus lock when reading the engine status register under
  heavy load, such as when scrolling text or dragging windows. [...] This
  uses an alternate method of reading the engine status which is slightly
  more expensive, but avoids the problem."

CiukiOS (files: `s3savage/owner.c`, `engine_ddx.c`, `ddx.c`, `ddx.h`,
`savage2d.h`, `xddx/include/xddx_services.h`; the DDX view:
`third_party/xf86-video-savage-2.3.9/ciuki/{generate.py,entrypoints.inc,
xserver.h}`, `PATCHES.md` item 14):

- **Switch.** `display3d.cfg shadow=1` is `ConfigShadowStatus` for the 2D
  engine. `init_with_io` sets `area_config` only on an eligible engine
  (`savage2d_area_eligible`): SuperSavage (the owner's event tags and the
  qualification are SuperSavage's, as for the page), a COB (upstream's
  threshold rule), and a page-aligned cursor page. Record: `[accel] savage
  shadow area switch=1 config= reason=eligible|chip|no_cob|no_cursor
  refused= phys=`. `auto` and `0` leave everything as in round 6.
- **Program.** The view compiles `SavageInitShadowStatus` unchanged. The
  port calls it where `SavageScreenInit` does (`shadow_program`: screen
  init and attach, before the mode program or `SavageInitialize2DEngine`),
  then sets the owner's DRI page if there is one. The original
  `SavageInitialize2DEngine` writes `MM48C0C`/`MM48C18`; no register
  sequence is added. The hooks it installs are put back to the register
  waits at once (`register_waits`: `SavageInitStatus`, `ShadowVirtual`
  NULL, the port's `NoPCIRetry` unset). The waits are handed over only by
  the owner (below).
- **Proof.** `start_engine` runs `area_qualify` after every program that
  enables the area (the attach, a restart, the page going away). It is the
  same CiukiOS check as the page's (`status_probe`, shared with
  `shadow_qualify`): words 0/1 zeroed, one `WAIT 2D|3D` and event tag, the
  tag in word 1 within `SHADOW_LATENCY_US`, word 0 below `bciThresholdHi`.
  The chip writes its own memory, so no bus-master condition applies. The
  CPU reads the area through the cursor page's uncached mapping. Records:
  `[accel] savage shadow area on phys= tag= word0= lag_us= hi= lo=
  waits=shadow`, or `[accel] savage shadow area refused reason=no_update|
  slow_update|status_word phys= ... waits=mmio scope=boot`. A refusal runs
  upstream's off program for the setting (`savage_ddx_shadow_config(false)`:
  `ConfigShadowStatus` off, `SavageInitShadowStatus`,
  `SavageInitialize2DEngine`, `SavageSetGBD`), proves the engine idle, and
  keeps the area off for the boot (`area_refused`; restarts do not program
  it again). A CR66 reset makes it unproven again (`area_on` false) until a
  restart proves it.
- **The 2D waits.** Around each drawing entry (fill, copy, marked copy,
  pattern, mono expansion, upload, flip, and the marked copy's later
  `exaWaitSync`) the owner plays the X server's DRI lock.
  - `ddx_wake` hands the DDX the owner's last event tag as `ShadowCounter`,
    as `SAVAGEWakeupHandler` does. It turns the waits over
    (`savage_ddx_shadow_waits`: `ShadowWaitQueue`/`ShadowWait`,
    `NoPCIRetry` set as upstream's default, `ShadowVirtual` an address
    token).
  - `ddx_block` takes the DDX's counter back as `SAVAGEBlockHandler` does,
    so the owner's tags and the DDX's form one sequence, and no
    `ShadowWait` can match a stale word. It then restores the register
    waits.
  - `ShadowWait`/`ShadowWaitQueue` read the status words through the new
    optional service `status_read` (`xddx_services.h`; `engine_ddx.c`).
    `generate.py` routes their two `ShadowVirtual[...]` reads (upstream
    446 and 470) to the checked `port_shadow_word`. A read past the entry's
    deadline (`DDX_SHADOW_US` = 500 ms, X's MAXLOOP "0.5 secs") latches an
    error, as a failed register read does.

  The hand-over happens only while no DRM work is outstanding: no ring
  entry, no pending event, and no 3D words queued without a fence
  (`drm_open`, set by `savage2d_drm_queue_more` and cleared by a fence or the
  strict idle proof). The owner's ring reconciles tags by exact match, and
  `ShadowWait`'s `WAIT` is for the 2D engine only; otherwise the entry runs
  on the register waits (the round-5 rule). With the DRI page on and
  `shadow=1`, the waits read the page, as X's 2D waits do with DRI
  (`savage_driver.c` 3304-3307).
- **Page and area.** `savage2d_shadow_enable` moves `MM48C0C` to the page
  (`area_on` false). `savage_ddx_shadow_status(off)` now runs X's
  page-removal sequence, so with `shadow=1` `shadow_off` programs the area
  again and `area_qualify` proves it.
- **Record.** `[accel] driver=savage ... marked=` gains `area=<0|1>
  ddx_shadow=<entries on the shadow> ddx_shadow_reads=<shadow words read>
  ddx_tags=<ShadowWait tags> ddx_status_reads=<the DDX's MM48C60 reads>`
  (cumulative).

Host evidence (`tests/host/savage_shadow_test.c`, run by
`test_savage_shadow.py`, ASan+UBSan and UBSan alone). The fixture's chip
model gets a status writer: area or page word 1 when a tag is published
while `MM48C0C` enables it.
- `area_eligible`.
- `area_on`. `auto` gives no area and register waits. `shadow=1`:
  `MM48C0C = e0100fe0 | 1`, `MM48C18 & 0x0E`, the proof, and `[accel]
  savage shadow area on phys=e0100fe0`. Each fill or copy runs one
  `ShadowWait`: one tag, no `MM48C60` read, and the owner's tag equals the
  chip's event register afterwards. Unfenced 3D words send the entry back
  to the registers. A reset and restart prove the area again.
- `area_refused`. An area that never updates: `MM48C0C = 0`,
  `MM48C18 & 0x0C`, refused for the boot, restarts keep the registers.
- `area_and_page`. The page replaces the area and the DDX waits read the
  page; `savage2d_shadow_disable` programs and proves the area again.
- `area_boot`, the boot path. `display3d.cfg shadow=1` (stubbed
  `system_shadow_setting`) goes through `fbdev_accel_schedule` and
  `init_with_io` under the durable 2D attempt. Records: `[accel] savage
  shadow area switch=1 config=1 reason=eligible refused=0 phys=e07dffe0`
  (cursor page 0x7df000 below the COB), then `... area on phys=e07dffe0`. An
  `fbdev_fill` runs on the area with no `MM48C60` read; with `auto` the same
  boot programs nothing and the fill reads the registers.

Model figures for one 16x8 fill (`SAVAGE_SHADOW_AREA`): registers, 4
`MM48C60` reads; area, 0 `MM48C60` reads, 2 area reads and 1 extra event tag.

Cost: as `savage.man` says, the area is a stability option, not a speed-up.
Each area read is also an uncached read across the bus (VRAM through the
cursor alias), and each sync adds one `WAIT` and one tag. What it removes is
the status-register read that the man page ties to bus locks while scrolling
or dragging windows. Quake III frames are unaffected: the 2D waits are
desktop operations, and while 3D work is queued they stay on the registers.

### 13.2 The fallbacks read display3d.cfg back (decision 2)

- `fs/sysvc.c`: `sysvc_system_rewrite` and the new `sysvc_system_edit` share
  one body. The edit form opens the file as the rewrite always did
  (read/write/create, deny-write). It reads the current text (up to `keep`
  bytes), lets a callback compute the new text, and writes it under the same
  handle; the previous text is put back if the write fails. No other writer
  lands between the read and the write: the SYSTEM setting service opens the
  file the same way, and a concurrent open fails with a sharing error. A file
  larger than `keep`, or one that cannot be read, is passed as unreadable. A
  missing file is created and read as empty. A callback result of 0 writes
  nothing (`-EINVAL`).
- `savage3d_owner.c`: both fallbacks (`savage_agp_fallback`,
  `savage_shadow_fallback`) go through `savage_display3d_rewrite`, which now
  edits rather than rewrites. `savage_display3d_apply` parses the file as
  it is now, changes only the fallback's key (`agp=0` or `shadow=0`), and
  formats the text with the fallback's comment line (127 bytes at most, as
  the setting service writes). A `DISPLAY3D` change made earlier in the boot
  therefore keeps its keys, and so does the other fallback's decision, which
  is already in the file. A file that does not parse (the boot reader took
  the defaults) or cannot be read back gets this boot's switches with the
  fallback's key (round 6's text). The read buffer is 1023 bytes, because the
  boot reader accepts a longer valid file than the setting service writes.
  New record (the 256-byte klog line could not take more fields on the
  fallback records): `[3d] display3d rewrite op=agp-fallback|shadow-fallback
  read=file|empty|invalid|unreadable|format|none agp= present_overlap=
  shadow= error=`.

Host evidence:
- `system_services_test.c` `test_system_edit`, on the real FAT/VFS: the
  edit sees the text the setting service wrote, its result replaces it, 0
  leaves the file unchanged, an over-`keep` file is passed as unreadable, a
  missing file is created and read as empty, and refused arguments make no
  call.
- `savage3d_owner_test.c` (via `test_render3d.py test_owner`): the stub is
  now a stateful `sysvc_system_edit`.
  - New variant 82 is 80 (both attempts left by one freeze) with
    `display3d.cfg` changed by `DISPLAY3D` after the boot read it
    (`present_overlap=1`, `shadow=1`). It ends with `agp=0`,
    `present_overlap=1`, `shadow=0`, and records `read=file agp=0
    present_overlap=1 shadow=1` then `... shadow=0`. Round 6's code would
    have written `present_overlap=0`; the mutation check in the report
    shows that variant 82 fails against it.
  - 76/80 read their boot files back (`read=file`), 78's does not parse
    (`read=invalid`), 81's cannot be read (`read=unreadable`).

### 13.3 Projection after round 7

There has been no hardware figure since round 1, so the model stays at 12.7:
frame 27.5-30.4 ms, **33-36 fps**, up to about 39 with round 1's measured
under-estimate. **40 fps is still not shown.** Neither change is on the
Quake III frame path. The fallback read-back runs once per fallback. The
`shadow=1` area applies to desktop 2D entries only, and only while no 3D
work is queued.

### 13.4 Hardware procedure (rounds 3 to 7; replaces 12.8)

Steps 1-8 of 12.8 are unchanged (the trial machine's `[3d] submit` /
`prof64` / `shadow_waits` figures are the next step). In addition:

9. Fallback read-back, only if a fallback fires (step 7 of 12.8): the boot
   that runs it logs `[3d] display3d rewrite op=... read=file ... error=0`
   next to `[agp] fallback` / `[3d] shadow fallback`. The next boot's
   `[settings] display3d ...` shows the keys a `DISPLAY3D` change set earlier
   that boot.
10. Optional A/B for the 2D area (desktop only, not the timedemo):
    `ciuki-update display3d shadow=1`, then reboot.
    - Expect `[accel] savage shadow area switch=1 config=1 reason=eligible
      refused=0 phys=<cursor page + 0xfe0>`, then `[accel] savage shadow
      area on phys=... lag_us=<small> ... waits=shadow`.
    - Drag windows and scroll a terminal for a minute. `[accel]
      driver=savage ... area=1 ddx_shadow=<rising> ddx_tags=<rising>
      ddx_status_reads=<flat while dragging>`, with no `[accel] savage
      lockup` / `quarantined`.
    - A refusal names its reason, with `waits=mmio scope=boot`.
    - Restore with `ciuki-update display3d shadow=auto`.

## 14. Round 8 (lead decisions 2026-11-22 08:21 and 10:26)

Implementer, 2026-11-22, from 08:21 CET; finished from 10:31 CET after the
lead's "finish round 8" decisions of 10:26 (the area's fallback value
`shadow=auto`, 14.2; the other open points accepted, 14.5). Host evidence
only: no QEMU, no image build, no hardware run. Commands and exit codes are
in `build/codex/q3cpu-report.md`; logs are in `build/codex/q3cpu8/`. The
round-7 report is kept as `build/codex/q3cpu7/report-round7.md`. Decision 3
(stop until the trial machine's figures) needs no code.

### 14.1 `auto`: the 2D waits read the DRI page while it is on (decision 1)

Upstream (xf86-video-savage 2.3.9):

- Without the option, `ShadowStatus`, `ForceShadowStatus` and
  `ConfigShadowStatus` are all FALSE (`savage_driver.c` 1363-1371).
- `SAVAGEDRIScreenInit` turns `ShadowStatus` on for direct rendering unless
  the option forced it off: "Enable ShadowStatus by default for direct
  rendering" (`savage_dri.c` 649-654). It then maps the page (657-686).
- After a successful `SAVAGEDRIScreenInit`, `SavageScreenInit` hooks the
  shadow waits: "If shadow status was enabled for DRI, hook up the shadow
  waiting functions now." The code is `else if (psav->ShadowStatus &&
  !psav->ConfigShadowStatus) { psav->WaitQueue = ShadowWaitQueue;
  psav->WaitIdle = ShadowWait; psav->WaitIdleEmpty = ShadowWait; }`
  (`savage_driver.c` 3302-3307). With the option on,
  `SavageInitShadowStatus` has already hooked them (3211-3213).

So X's 2D waits read the shadow whenever `ShadowStatus` is on: always with
`"on"`, and under `auto` whenever DRI has the page. With `"off"`
(`ForceShadowStatus`) DRI takes no page and the waits stay on the
registers.

CiukiOS (`s3savage/owner.c` `ddx_location`): the `area_config` condition
now applies to the frame-buffer area only. Whenever the page is on and
qualified (`shadow_on`), the DDX's waits get the page around a drawing
entry, with round 7's rules unchanged:
- no ring entry, no pending event and no unfenced 3D words;
- the owner's event tag is handed over and taken back.

The marked copy's EXA sync (`sync_engine`) follows the same rule. With
`shadow=0` the 3D owner never programs the page (`savage_shadow_client`,
`switch_off`), so the 2D waits keep the registers.

Effect. Quake III frames are unaffected: while 3D work is queued, a 2D
entry reads the registers as before. Desktop entries with no 3D work queued
read the page (RAM through a write-back mapping, round 5) instead of
`MM48C60`. Each sync costs one `WAIT` and one event tag, as in round 7's
model (one 16x8 fill: 0 `MM48C60` reads, 2 shadow reads, 1 tag). That
includes desktop use after the last client: the page stays programmed for
the boot.

Host evidence (`savage_shadow_test.c`):
- `page_auto`: `auto`, page enabled. A fill and a copy each run one
  `ShadowWait` on the page, with one page write by the chip model and no
  `MM48C60` read. Unfenced 3D words send a fill back to the registers. With
  the page turned off (`auto`, so no area), fills read the registers.
- Mutation A (round 7's `area_config` gate restored): `page_auto` fails.

### 14.2 The `shadow=1` area: the page's durable attempt and fallback (decision 2)

The model is the page's attempt since round 6 (`savage3d_owner.c`
`savage_shadow_client`):
- a key of its own;
- begun before the program;
- ended by the consumer's clean close;
- a marker an earlier run left turns the feature off for the boot and
  writes `shadow=0` into `display3d.cfg` (the other keys as the file has
  them), then the marker is cleared once the file carries the decision;
- a marker that cannot be written keeps the feature off;
- an engine fault keeps the marker.

The area copies that model except for the value its fallback writes: one
notch down, `shadow=auto`, not `0` (lead decision 2026-11-22 10:26 item 1;
"Fallback" below).

X keeps the area from `SavageScreenInit` to `SavageCloseScreen`
(`savage_driver.c` 3256-3257, 3985-3988). In CiukiOS that span is the 2D
activation, so the activation is the area's consumer.

CiukiOS (`owner.c` `area_attempt_*`, `savage2d.h`, `register.c`):

- **Key.** `shadow-area`, the file `accel-shadow-area-<vendor>-<device>.cfg`
  in the SETTINGS folder, through `display_attempt_marker`. It is not a
  declared attempt file (`attempt_files`), so a leftover never blocks 2D.
  Its own fallback handles it, as for the `agp` and `shadow` keys.
- **Order.** The attach now runs without the area. `init_with_io` only
  records eligibility (`area_eligible`). The record `[accel] savage shadow
  area switch=1 config=1 ...` now means "will be programmed".
  1. The 2D marker is cleared (`savage2d_attempt_end`, in the display
     marker worker).
  2. The area's attempt begins.
  3. The area is programmed on the running engine by X's sequence for a
     setting changed after ScreenInit ("Resetting ShadowStatus":
     `SavageInitShadowStatus`, `SavageInitialize2DEngine`, `SavageSetGBD`;
     `savage_driver.c` 3483-3486; `ddx.c` `savage_ddx_shadow_config`). The
     owner then proves it (`area_qualify`).

  The page is also programmed after the 2D activation. A freeze while the
  area is programmed or proven therefore leaves only the area's marker: the
  next boot keeps 2D acceleration and turns the area off by itself.
  Programming it inside the 2D attempt would leave the 2D attempt retained,
  and 2D would stay off until a user retry. Restarts within the same
  activation (a CR66 reset) program the area at the attach as in round 7,
  under the open attempt.
- **Exclusion.** fbdev admits no drawing request, batch or 3D pin while the
  activation is in progress (`accel_initializing`). But at this point the
  activation's ops are already published, and a CPU drawer still calls
  their `sync`/`cpu_ready`. The program and proof therefore run with the
  presenter and the drawing claim held, as an activation pixel probe does.
  This is the new `fbdev_accel_exclusive`, modelled on `fbdev_accel_probe`.
  Records made meanwhile are kept and written after the lock is released:
  `klog` writes the serial port synchronously, and the presenter must not
  be held across serial output. If a drawer holds the claim, the area stays
  off for that activation (`reason=busy`) and its attempt ends.
- **Endings.**
  - The area refused by the proof (X's off program ran) or `busy`: the
    attempt ends at once (`reason=unused|busy`).
  - An engine fault while programming it: the attempt is kept.
  - The engine's healthy stop (a mode change, a recovery): the next
    activation's `attempt_retire` ends it before its BEGIN (the DM8 worker
    hook, `docs/design/display-driver-model.md`). "Healthy" means no
    quarantine since the area's BEGIN (`engine.timeouts` unchanged).
    Otherwise the attempt is kept and the next BEGIN falls back, as an
    engine fault keeps the page's attempt. The hook returns 0 even when
    its clear fails, so the area never blocks 2D (a leftover is the area's
    own fallback).
  - A clean shutdown, while the engine still runs: the terminal display
    stop comes after the storage stop (`fbdev_power_stop`), so there is a
    new optional driver hook, `attempt_settle(vfs, shutdown)`.
    `core/power.c` `settle_display_attempts` calls it through
    `fbdev_attempts_settle`, after the attempts in progress have ended and
    before the first flush (`reason=shutdown`). The shutdown record
    `[accel] shutdown attempts ... open=` then no longer counts it. A
    refused shutdown calls it with `shutdown=false` and the attempt begins
    again (`reason=resumed`). `-EBUSY` from the attempt store is retried
    within the settle bound.
  - While the DRI page replaces the area (`savage_dri.c` 658-686), the
    attempt stays open, because the area comes back when the page goes
    (`shadow_off`).
- **Fallback.** A marker found at BEGIN means a freeze, a reset or an engine
  fault in an earlier activation of this boot or in an earlier boot.
  - No area for the rest of the boot (`area_attempt.fallen`, no later
    BEGIN).
  - `savage3d_area_fallback_edit` takes `shadow` one notch down with round
    7's edit (lead decision 2026-11-22 10:26 item 1): the file is read back
    and only `shadow` changes, `1` to `auto`; `auto` and `0` stay as the
    file has them (a fallback never raises a switch). `auto` is written as
    no `shadow` line (`system_display3d_format`). Only the area goes; the
    DRI page keeps its own attempt and its own fallback (`shadow=0`).
    Record: `[3d] display3d rewrite op=area-fallback ...`.
    `savage_display3d_now` (the base for a file that cannot be read back)
    reports the boot's switch one notch down after an area fallback, and
    `0` after a page fallback.
  - The marker is cleared only once the file carries the decision.
  - Record: `[accel] savage shadow area fallback shadow=auto
    reason=previous_attempt display3d=shadow=auto|unchanged error=
    marker_cleared= waits=mmio retry="ciuki-update display3d shadow=1"
    path=`.
- **Records.**
  - `[accel] savage shadow area attempt begin|end reason=activation|resumed|
    fallback|unused|busy|stop|shutdown pci= marker= previous= error= us=`
  - `[accel] savage shadow area off reason=marker_unavailable|busy
    waits=mmio`
  - `[accel] savage shadow area fault reason= area= marker=retained
    next=shadow_auto`, written once.

Windows 98's model for this class of failure (Resource Kit chapter 26,
"Setting Graphics Compatibility Options"): "You can disable hardware
acceleration features of the display adapter so that the computer can still
be used if there is a problem with the display adapter". The durable
attempts make that step automatic and limit it to the feature that did not
finish. The same section's Hardware acceleration slider goes down one notch
at a time from Full (`SwCursor=1`, then `Mmio=0` with `SafeMode=1`, then
`SafeMode=2`, the DIB engine only; `build/rskt/wrkc26_5.htm`; chapter 24
"Changing Hardware Acceleration Settings", `wrkc24_3.htm`, points to it):
the area's fallback likewise takes `shadow` one notch down, `1` to `auto`,
and leaves the step to `0` to the page's own attempt.

Host evidence:
- `savage_shadow_test.c` (fbdev worker, production `attempt.c`, the fixture's
  VFS with the area file kept apart from the 2D marker):
  - `area_attempt_lifecycle`. Records in order: BCI test, 2D marker clear,
    area BEGIN, area on. The area's `MM48C0C` is programmed once, by the
    area step, with fbdev's drawing claim held. Desktop fills read the
    area. A healthy stop, then `attempt_retire`, ends the attempt
    (`reason=stop`, file truncated).
  - `area_attempt_fallback`. A marker an earlier boot left: 2D is active,
    no area, the edit is called once, the marker is cleared, and the
    `fallback shadow=auto ... display3d=shadow=auto ... marker_cleared=1`
    record is written. A later activation of the same boot begins nothing. A failed
    edit keeps the marker (`display3d=unchanged error=-5
    marker_cleared=0`).
  - `area_attempt_fault`. A quarantine with the area on: retire and the
    power settle keep the marker, with one record. The next boot falls
    back.
  - `area_attempt_settle`. The settle ends a healthy attempt with the area
    still on, and a refused shutdown begins it again. While `attempt.c`
    refuses BEGIN, the resume fails with `-ECANCELED` and the area runs
    on.
  - `area_attempt_closed`. An unwritable marker keeps the area off
    (`marker_unavailable`). A refused area ends its attempt (`unused`). A
    drawer holding the claim gives `busy`: no program, attempt ended.
- `savage3d_owner_test.c` variant 83 (`test_render3d.py test_owner`):
  boot switch `shadow=1`. `savage3d_area_fallback_edit` on a file changed by
  `DISPLAY3D` (`agp=1`, `present_overlap=1`, `shadow=1`) changes only
  `shadow`, to `auto` (no `shadow` line; text checked byte for byte), with
  its comment line and `op=area-fallback read=file ... shadow=auto`. A file
  at `shadow=0` stays at `0` and one at `auto` stays at `auto` (never
  raised). An unreadable file gets this boot's switches with `shadow=auto`
  (`read=unreadable`, the area-fallen flag on the boot's `1`).
- `power_runtime_test.c`: `fbdev_attempts_settle(true, bound)` runs once per
  settle, after the busy wait (`settle_polls == busy_polls`), before
  storage stops, with the remaining bound (2000-40 after a 40 ms wait, 10
  when the bound is spent). A refused shutdown calls it with `false`.
- Mutations on the final source (each restored and compared byte for byte;
  `build/codex/q3cpu8/final/mutation_*.log`), all exit 1:
  - F (round 7's `area_config` gate back in `ddx_location`, decision 1
    undone): 6 checks fail in `page_auto` and the page/area cases.
  - A (the area's clean close ignoring a quarantine): 4 checks fail in
    `area_attempt_fault`.
  - B (no area step after the BEGIN): 30 checks fail across the area
    cases.
  - C (the step without `fbdev_accel_exclusive`): the exclusivity and
    `busy` checks fail (7).
  - D (`savage_area_notch` writing `0`, the value before the 10:26
    decision) and E (raising `0` to `auto`): variant 83 fails on the
    `1 -> auto` and the never-raised checks respectively.

### 14.3 Projection after round 8

There has been no hardware figure since round 1, so the model stays at 12.7
and 13.3: frame 27.5-30.4 ms, **33-36 fps**, up to about 39 with round 1's
measured under-estimate. **40 fps is still not shown.** Neither change is
on the Quake III frame path:
- the page's 2D waits apply only to desktop entries with no 3D work queued;
- the area's attempt costs two marker writes per activation, and only with
  `shadow=1`.

### 14.4 Hardware procedure (rounds 3 to 8; replaces 13.4)

Steps 1-10 of 13.4 are unchanged (the trial machine's `[3d] submit` /
`prof64` / `shadow_waits` figures are the next step). In addition:

11. `auto` (the default), after Quake III has run once (the page stays
    programmed): on a diagnostic boot (`[accel] driver=savage` is written
    only with diagnostic verbosity), drag windows. Expect `area=0`,
    `ddx_shadow=` and `ddx_tags=` rising, and `ddx_status_reads=` flat, with
    no `[accel] savage lockup` / `quarantined`.
12. `shadow=1`: the boot logs, in order:
    - `[accel] savage shadow area switch=1 config=1 reason=eligible ...`
    - `[accel] savage phase=marker_clear ...`
    - `[accel] savage shadow area attempt begin reason=activation
      pci=5333:8c2e
      marker=C:/CiukiOS/System/Settings/accel-shadow-area-5333-8c2e.cfg
      previous=0 error=0`
    - `[accel] savage shadow area on ...`

    Each mode change (Quake III's) adds `attempt end reason=stop`, then
    `attempt begin reason=activation`. A clean restart writes `[accel]
    savage shadow area attempt end reason=shutdown` before `[accel]
    shutdown attempts busy=0 open=0`, and the next boot's BEGIN shows
    `previous=0`.
13. A freeze or a hard reset with `shadow=1`. Note that switching the
    machine off without a clean shutdown counts too (fail closed). At the
    next boot's 2D activation:
    - `... attempt begin ... previous=1`
    - `[3d] display3d rewrite op=area-fallback read=file ... shadow=auto error=0`
    - `[accel] savage shadow area attempt end reason=fallback`
    - `[accel] savage shadow area fallback shadow=auto ... marker_cleared=1`

    2D acceleration stays on, and so does the DRI page for Quake III under
    its own attempt. The boot after reads `[settings] display3d ...
    shadow=auto`. Restore with `ciuki-update display3d shadow=1`.

### 14.5 Decisions and remaining gaps

Decisions taken by the lead (2026-11-22 10:26, "finish round 8"):
1. The area's fallback writes `shadow=auto`: only the area goes, one notch at
   a time like the Resource Kit's hardware acceleration slider, and the page
   keeps its own attempt. Implemented (`savage_area_notch`; a `0` or `auto`
   already in the file is never raised).
2. The area's span is the whole desktop session, failing closed: accepted.
3. Savage's `attempt_retire` returning 0 for the area: accepted.
4. The `display_driver.attempt_settle` seam with `fbdev_attempts_settle` and
   `fbdev_accel_exclusive`: accepted.

Remaining gaps:
- Under `auto` the 2D waits now read the page after the last client too
  (decision 1, as X does), but the page's attempt ends at the client's
  close, so that use is not covered by a durable attempt (round 6's gap,
  now wider).
- Between the settle and the reset, the area runs uncovered (the brief
  terminal phase), as it does after a refused shutdown whose resume could
  not begin.
- A drawer holding the drawing claim at the area step leaves the area off
  until the next activation (no retry within one).
- No hardware evidence; 40 fps not shown (decision 3: stop here).
