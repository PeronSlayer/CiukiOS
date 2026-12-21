"""xddx: how a DDX port is compiled and linked into the kernel.

A port's driver recipe (for example drivers/video/s3virge/build.py) names its
unmodified upstream sources, its port sources and its include directories;
sources() adds the shared X server service layer. combine() produces ONE
relocatable object per driver, with its own copy of the server, whose only
global symbols are that driver's port interface (the host tests and per-port
checks use it).

The kernel links ONE X server for all its native ports (fx-xddxinteg round 5,
link_ports): the server sources are compiled once (server_sources,
server_flags), every native port's own sources once, and one relocatable link
joins them, as one Xorg server process loads several DDX driver modules. The X
server names (xf86Screens, vgaHWInit, ...), driver statics and the soft-float
run-time names (__adddf3, ...) stay private to that object: several ported DDX
drivers link side by side, and no other kernel code can start using floating
point by accident. Per-port server behaviour is registered in each port's
descriptor (xddx.h struct xddx_hooks), never by a global definition."""
# SPDX-License-Identifier: GPL-2.0-only
import subprocess
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
XSERVER = ROOT / "third_party/xorg-server-headers"
# The one libm of the DDX ports (fx-xddxinteg round 2, lead decision): newlib
# 4.5.0.20241231 fdlibm, imported once (third_party/newlib-xddx-math).
MATH = ROOT / "third_party/newlib-xddx-math/upstream/newlib/libm"
NUMERIC = runpy.run_path(str(HERE / 'numeric_build.py'))['sources']()
# One instance of each X server module per port (fx-xddxinteg): the I2C
# protocol, the DDC readers/EDID parser/printer/properties (ddc.c), the EDID,
# CVT and GTF mode policy (monitor.c), CRTC/output dispatch (crtc.c), EXA
# registration (exa.c), the linear offscreen manager (fbman.c), the AGP
# ledger (agp.c), the DDC-only VBE broker (native_ddc.c over the native_vbe.c
# view), CPU object lifetimes (objects.c with the pinned DIX privates,
# callbacks and FB/MI pixmap views), the MI region and XVideo clip views and
# the native vgaHW view; see PATCHES.md for every generated adaptation.
SHARED = (HERE / "xserver.c", HERE / "server.c", HERE / "softfloat.c", HERE / "crtc.c",
          HERE / "i2c.c", HERE / "ddc.c", HERE / "properties.c", HERE / "monitor.c",
          HERE / "exa.c", HERE / "exa_pixmaps.c", HERE / "fbman.c", HERE / "agp.c", HERE / "native_ddc.c", HERE / "objects.c",
          HERE / "dix_resources.c",
          HERE / "dix_legacy.c",
          HERE / "glx.c", HERE / "glx_dri.c", HERE / "glx_remote.c",
          XSERVER / "ciuki/native_xvclip.c", XSERVER / "ciuki/native_regions.c", XSERVER / "ciuki/native_region16.c",
          XSERVER / "ciuki/native_privates.c", XSERVER / "ciuki/native_callbacks.c",
          XSERVER / "ciuki/native_pixmap.c", XSERVER / "ciuki/native_fbpixmap.c", XSERVER / "ciuki/native_mipixmap.c",
          HERE / "fb.c", HERE / "gc.c", HERE / "gcstate.c", HERE / "gc_copy.c", XSERVER / "ciuki/native_migc.c",
          XSERVER / "ciuki/native_fbbitmap.c",
          *[XSERVER / ("ciuki/native_" + n + ".c") for n in
                           ("fbsolid", "fbblt", "fbbltone", "fbtile", "fbstipple", "fbutil", "fbfillrect", "fbfillsp")],
          XSERVER / "ciuki/native_vbe.c",
          XSERVER / "ciuki/gen/vgaHW.c", XSERVER / "src/xaaROP.c",
          HERE / "math/rint.c", HERE / "dri.c", HERE / "dri_ext.c", HERE / "drm.c", HERE / "drm_legacy.c", HERE / "dri2.c", HERE / "cursors.c", HERE / "transform.c",
          HERE / "randr.c", HERE / "randr_core.c",
          HERE / "regions.c", HERE / "damage.c", HERE / "shadow.c", HERE / "io.c", HERE / "timers.c", HERE / "events.c",
          HERE / "xv.c", HERE / "render.c", HERE / "rotate.c", HERE / "libdrm_runtime.c",
          HERE / "numeric.c", *NUMERIC,
          # fx-intelops round 3: the fb/mi units the server calls itself
          # (fbScreenInit's fbAllocatePrivates, fbQueryBestSize and
          # fbUnrealizeFont, miScreenInit's zero-line bias;
          # third_party/xorg-server-headers/ciuki/fbmi_generate.py
          # SCREEN_UNITS).
          *(XSERVER / "ciuki/fbmi" / n for n in ("fballpriv.c", "fbscreen.c", "miscrinit.c")))
# fx-intelops round 3: the xorg-server 1.7.7 fb/mi GC layer (dix/gc.c's
# ChangeGC, fb's GC funcs and ops, the mi span/line/arc/polygon code and
# libXfont's GetGlyphs; ciuki/fbmi_generate.py). A composition whose driver
# calls fb/mi (xf86-video-intel's UXA, intelddx/uxa_build.py) links it
# beside the server; no other port's link or hosted server build carries it.
FBMI = tuple(p for p in sorted((XSERVER / "ciuki/fbmi").glob("*.c"))
             if p.name not in ("fballpriv.c", "fbscreen.c", "miscrinit.c"))
# What a driver's combined object may leave undefined: the kernel's C
# library subset, 64-bit division and the stack protector.
# fx-r300 continuation 20: render.c's weak reference to fbComposite's pixman
# half (render_pixman.c), a server library unit (server_library_units) that
# the kernel and module links add beside the server objects; a composition
# without it composites nothing in software (design 21.31).
ALLOWED_UNDEFINED = {"memcpy", "memmove", "memset", "memcmp", "strlen",
                     "__divdi3", "__udivdi3", "__moddi3", "__umoddi3",
                     "__stack_chk_fail", "__stack_chk_guard", "xddx_pixman_composite",
                     "xddx_pixman_add_traps"}
# fx-intelops round 4: fbScreenInit's fbSetupScreen registrations of the fb
# GC layer (FBMI) come from the port's xddx_hooks fb_layer, not from weak
# references (round 3's fbCreateGC/fbGetSpans/fbGetImage/
# fbChangeWindowAttributes entries above are gone).


def sources(driver_sources, shared=SHARED):
    """The native profile uses SHARED; the firmware profile includes its
    services and VBE views in its translation unit, plus this soft runtime."""
    files = [*driver_sources, *shared]
    missing = [str(f) for f in files if not Path(f).is_file()]
    if missing:
        raise SystemExit(f"xddx: missing {missing}")
    return files


def libm():
    """pow, sin, cos and their newlib kernels (e_sqrt, e_rem_pio2, k_*,
    s_floor, s_scalbn) for a port whose driver calls them (Trident, SiS);
    sqrt, sqrtf, exp, atan and atan2 (math/entries.c over e_sqrt, ef_sqrt,
    e_exp, e_atan2 and s_atan) for pixman's compositor (fx-r300 c17).
    rint is in SHARED; log is Intel's (math/e_log.c + xddx/math/log.c);
    fabs and copysign are the compiler's exact builtins (libc/math.h)."""
    return ([p for p in sorted((MATH / "math").glob("*.c")) if p.name not in ("s_fabs.c", "e_log.c")] +
            [MATH / "common/s_scalbn.c", MATH / "common/s_lrint.c", HERE / "math/pow.c", HERE / "math/fmod.c",
             HERE / "math/entries.c"])


def includes(driver_dirs, freestanding=True):
    """Header search: the driver port's own directories first (its config.h),
    the C library subset (freestanding builds only), the X server service
    shim, the unmodified X server headers, then the newlib math headers
    (fdlibm.h and the xddx/math/include shims; searched last, so no port
    header is shadowed)."""
    dirs = [*driver_dirs] + ([HERE / "include/libc"] if freestanding else []) + [
        HERE / "include", XSERVER / "include", XSERVER / "ciuki", HERE, HERE / "math/include", MATH / "common",
        ROOT / "third_party/libdrm-headers",
        # fx-intelops round 4 item 3: <X11/dri/xf86driproto.h> of the DRI1
        # screen (xorg-server 1.7.7 hw/xfree86/dri), byte for byte.
        ROOT / "third_party/xf86driproto-2.1.0/include"]
    return [arg for d in dirs for arg in ("-I", str(d))]


def flags(frame_limit):
    """The drivers' dialect and configuration macros. Upstream is not
    warning-clean under the kernel's -Wall -Wextra -Werror; the stack frame
    bound stays an error."""
    return ["-std=gnu99", "-Wno-everything", f"-Wframe-larger-than={frame_limit}",
            "-Werror=frame-larger-than", "-DHAVE_CONFIG_H", "-DHAVE_XORG_CONFIG_H"]


def combine(run, objects, output, exports, linker=("ld.lld", "-m", "elf_i386")):
    """Link the objects relocatably and keep only `exports` (a wildcard) global."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run(["llvm-objcopy", "--wildcard", f"--keep-global-symbol={exports}", str(whole), str(output)])
    whole.unlink()
    return output


# ---- one X server for every native port (fx-xddxinteg round 5) ----
# The configuration of the server: what xorg-server 1.7.7's generated
# xorg-server.h defines for a default configure (configure.ac:1062
# AC_DEFINE(RENDER); :1002 AC_DEFINE(PANORAMIX), Xinerama being enabled by
# default at :593; include/cursor.h:58-60 then defines ARGB_CURSOR, see
# include/xddx_dix.h). A port keeps its own driver configuration (its lane's
# config.h; xf86-video-vmware's recipe adds the same two macros). The records
# whose layout depends on it are allocated by the server with the larger
# layout (XAACreateInfoRec, xf86CreateCursorInfoRec), and the server reads no
# member that moves; tests/host/test_xddx.py ServerConfiguration proves it on
# the compiled code.
SERVER_DEFINES = ("-DRENDER=1", "-DPANORAMIX=1")
# One section per function and data object for the kernel's port objects and
# the server, so that link_ports can drop what no exported entry reaches
# (directive fx-xddxinteg round 5, item C).
SECTION_FLAGS = ("-ffunction-sections", "-fdata-sections")
# Server-side sources a native port names beside SHARED: MGA's registrations
# (native_services.c), the SiS EDID copy entry (edid.c), the newlib
# selection (libm) and Intel's log (math/e_log.c and math/log.c).
EXTRA_SERVER = (HERE / "native_services.c", HERE / "edid.c", HERE / "media.c",
                HERE / "native_helpers.c", HERE / "xvmc.c")
LOG = (MATH / "math/e_log.c", HERE / "math/log.c")


def server_sources():
    """Every server source of the native profile, once: SHARED, the extra
    server units, the libm selection and log."""
    return sources([], [*SHARED, *EXTRA_SERVER, *libm(), *LOG])


def server_library_units(frame_limit, folder):
    """Server-side libraries that keep their own upstream configuration and
    are compiled with the server, (source, arguments after the kernel's
    CFLAGS) each: pixman 0.46.4's kernel profile, the Render compositor of
    the server (fx-r300 continuation 17, f7-family-radeon-r300 21.27;
    xddx/pixman_build.py kernel_units). folder receives the generated
    configuration. What no exported entry reaches is dropped by
    link_server/link_ports (--gc-sections), as for every server unit."""
    import runpy
    pixman = runpy.run_path(str(HERE / "pixman_build.py"))
    return pixman["kernel_units"](frame_limit, Path(folder))


def uses_server(files):
    """A native-profile port: its sources contain the shared server
    (xserver.c). The firmware-profile ports (VESA, Savage) compile their
    server views into their own translation unit and are linked alone."""
    return (HERE / "xserver.c").resolve() in {Path(f).resolve() for f in files}


def driver_sources(files):
    """A native port's own sources: its recipe's sources() without the
    server's. A server source a port names but server_sources() lacks would
    stay with the port; link_ports then refuses the duplicate definition."""
    server = {Path(f).resolve() for f in server_sources()}
    return [f for f in files if Path(f).resolve() not in server]


def server_flags(frame_limit):
    """fx-intelops round 3: an undeclared call or implicit int is an error in
    every server unit (after -Wno-everything, so the order matters): a
    unit's missing declaration would otherwise compile into a call to an
    undefined name that only the link of a composition reaching it reports."""
    return [*flags(frame_limit), *SERVER_DEFINES, *SECTION_FLAGS,
            "-Werror=implicit-function-declaration", "-Werror=implicit-int"]


def server_includes(freestanding=True):
    """The server is compiled without any driver directory: no port's
    config.h reaches it (each driver's preprocessed server units were
    identical across ports before the merge, fx-xddxinteg round 5)."""
    return includes([], freestanding)


MERGE_SCRIPT = """SECTIONS
{
  .text : { *(.text .text.*) }
  .rodata : { *(.rodata .rodata.*) }
  .data : { *(.data .data.*) }
  .bss : { *(.bss .bss.* COMMON) }
}
"""


def _symbols(path, *options, nm="llvm-nm"):
    out = subprocess.run([nm, *options, str(path)], capture_output=True, text=True, check=True).stdout
    return [line.split() for line in out.splitlines() if line.strip()]


def link_ports(run, server, ports, output, linker=("ld.lld", "-m", "elf_i386"), allowed=None, imported=None):
    """The server and its DDX ports as ONE relocatable object.

    server: the server's objects (server_sources() compiled with
    server_flags and server_includes), or [] for a firmware-profile port.
    ports: (objects, exports wildcard) per port, each port's own sources
    compiled with its recipe's flags plus SECTION_FLAGS.
      1. Each port is linked relocatably and every defined symbol but its
         exports is made local, so that the internals of two upstream
         drivers never meet. A port that defines a symbol the server defines
         is refused: per-port server behaviour is registered in the port's
         descriptor (xddx.h struct xddx_hooks), and a global definition
         would silently replace it for every port.
      2. The server and the ports are linked relocatably; only the ports'
         exports stay global.
      3. --gc-sections with the exports as the only roots (-u): what no
         exported entry reaches is dropped (lld supports -r --gc-sections).
      4. The sections are merged by kind (.text, .rodata, .data, .bss), so
         that the object stays far inside a module's section limit
         (KMOD_ELF_SECTIONS_MAX) and the kernel link sees four sections.
    Anything left undefined must be in `allowed` (ALLOWED_UNDEFINED).
    imported (fx-kmod K2): the server's global names when the server is NOT
    in this link because the kernel links it once and exports it to modules
    (a module's port, docs/design/kernel-modules.md section 13): a port that
    defines one of them is refused as above, and the port may leave them
    undefined (they become the module's imports of the server).
    Returns output."""
    allowed = ALLOWED_UNDEFINED if allowed is None else allowed
    output = Path(output)
    work = output.with_suffix(".parts")
    work.mkdir(parents=True, exist_ok=True)
    temporary = []
    server_object = None
    server_names = set(imported or ())
    if imported is not None:
        allowed = set(allowed) | server_names
    if server:
        server_object = work / "server.o"
        run([*linker, "-r", "-o", str(server_object), *map(str, server)])
        temporary.append(server_object)
        server_names = {f[-1] for f in _symbols(server_object, "-g", "--defined-only") if len(f) >= 3}
    localized, patterns = [], []
    for index, (objects, exports) in enumerate(ports):
        whole = work / f"port{index}.whole.o"
        run([*linker, "-r", "-o", str(whole), *map(str, objects)])
        defined = {f[-1] for f in _symbols(whole, "-g", "--defined-only") if len(f) >= 3}
        clash = sorted(defined & server_names)
        if clash:
            raise SystemExit(f"xddx link_ports: port {exports} defines server symbols {clash[:12]}: register them in "
                             "the port's struct xddx_hooks (xddx.h) instead")
        local = work / f"port{index}.o"
        run(["llvm-objcopy", "--wildcard", f"--keep-global-symbol={exports}", str(whole), str(local)])
        temporary += [whole, local]
        localized.append(local)
        patterns.append(exports)
    joined = work / "joined.o"
    run([*linker, "-r", "-o", str(joined), *([str(server_object)] if server_object else []), *map(str, localized)])
    kept = work / "kept.o"
    run(["llvm-objcopy", "--wildcard", *[f"--keep-global-symbol={p}" for p in patterns], str(joined), str(kept)])
    roots = sorted(f[-1] for f in _symbols(kept, "-g", "--defined-only") if len(f) >= 3)
    if not roots:
        raise SystemExit(f"xddx link_ports: no exported symbol matches {patterns}")
    script = work / "merge.ld"
    script.write_text(MERGE_SCRIPT)
    run([*linker, "-r", "--gc-sections", *[a for r in roots for a in ("-u", r)], "-T", str(script),
         "-o", str(output), str(kept)])
    temporary += [joined, kept, script]
    for path in temporary:
        path.unlink()
    work.rmdir()
    undefined = {f[-1] for f in _symbols(output, "-u")}
    extra = sorted(undefined - set(allowed))
    if extra:
        raise SystemExit(f"xddx link_ports: {output.name} leaves undefined {extra[:20]}")
    return output


def server_globals(server, nm="llvm-nm"):
    """The global names the server's objects define (what a module's port may
    import from the kernel's one server, fx-kmod K2)."""
    names = set()
    for o in server:
        names |= {f[-1] for f in _symbols(o, "-g", "--defined-only", nm=nm) if len(f) >= 3}
    return names


def link_server(run, server, exports, output, linker=("ld.lld", "-m", "elf_i386"), allowed=None):
    """fx-kmod K2 (docs/design/kernel-modules.md section 13): the kernel's one
    X server with no port linked in. Every DDX port is in its family's
    module and imports the server from the kernel's export table, as Xorg's
    loader resolves a driver module's names against the one server process
    (xorg-server 1.7.7 hw/xfree86/loader/dlloader.c 105-145). Only `exports`
    (the names the modules import) stay global; --gc-sections rooted at them
    drops what no module reaches; the sections are merged by kind as in
    link_ports. Returns output."""
    allowed = ALLOWED_UNDEFINED if allowed is None else allowed
    output = Path(output)
    work = output.with_suffix(".parts")
    work.mkdir(parents=True, exist_ok=True)
    joined, kept, script = work / "server.o", work / "kept.o", work / "merge.ld"
    run([*linker, "-r", "-o", str(joined), *map(str, server)])
    missing = sorted(set(exports) - {f[-1] for f in _symbols(joined, "-g", "--defined-only") if len(f) >= 3})
    if missing:
        raise SystemExit(f"xddx link_server: the server does not define {missing[:12]}")
    run(["llvm-objcopy", *[f"--keep-global-symbol={n}" for n in sorted(exports)], str(joined), str(kept)])
    script.write_text(MERGE_SCRIPT)
    run([*linker, "-r", "--gc-sections", *[a for n in sorted(exports) for a in ("-u", n)], "-T", str(script),
         "-o", str(output), str(kept)])
    for path in (joined, kept, script):
        path.unlink()
    work.rmdir()
    extra = sorted({f[-1] for f in _symbols(output, "-u")} - set(allowed))
    if extra:
        raise SystemExit(f"xddx link_server: {output.name} leaves undefined {extra[:20]}")
    return output
