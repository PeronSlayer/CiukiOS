#!/usr/bin/env python3
"""fx-intelops round 3: the xorg-server 1.7.7 fb and mi GC layer of the one
native server (ciuki/fbmi/), generated from the pinned inventory.

xf86-video-intel 2.21.15's UXA (uxa.c, uxa-accel.c, uxa-unaccel.c,
uxa-render.c) wraps the screen's GC, window and Render procedures and
falls back to fb for every operation its acceleration declines, exactly
as an Xorg server's libfb serves it. This generator writes those fb, mi
and dix units from the pristine release files listed in ../UPSTREAM.json
(byte-identical, SHA256SUMS), with fontsproto 2.1.0's font records and
libXfont 1.4.1's GetGlyphs and pattern cache, each unit whole unless a
selection (SELECTED) or an omitted span (OMIT) is named below. Every view
change is listed in ../PATCHES.md "fb/mi GC layer" (G1-G12): the units'
includes replaced by the generated native_fbmi.h (G1, G2), fbGetWindowPixmap
through the screen (G3), the selections (G4), fb24_32.c's omitted screen
resources (G5) and the hand-written native_fbmi_glue.h (G6).

SCREEN_UNITS are server units of every port (xddx/build.py SHARED); the
rest is xddx/build.py FBMI, linked beside a composition that calls fb/mi.

Run with --check to verify the committed output (contents and file set).
SPDX-License-Identifier: MIT
"""
from pathlib import Path
import json
import re
import sys
import tarfile

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "ciuki/fbmi"
REPO = ROOT.parents[1]
XH = REPO / "third_party/xorg-client-headers/upstream/xorgproto-2024.1/include/X11/X.h"
FONTS = REPO / "third_party/fontsproto-2.1.0"
PIXMAN = REPO / "third_party/pixman/pixman-0.46.4.tar.xz"
XFONT = REPO / "third_party/libXfont-1.4.1/src/util"


def read(rel):
    return (ROOT / rel).read_text(errors="surrogateescape")


def pinned(original):
    """The inventory file of one xorg-server-1.7.7 path (each original is
    pinned once, UPSTREAM.json original_paths)."""
    paths = json.loads(read("UPSTREAM.json"))["original_paths"]
    hits = [k for k, v in paths.items() if v == original]
    assert len(hits) == 1, original
    return read(hits[0])


def once(text, old, new):
    assert text.count(old) == 1, old
    return text.replace(old, new)


# Standard C headers stay (the freestanding server's libc subset and the
# compiler's limits.h); every X header include is replaced.
STD = ("stdlib.h", "string.h", "math.h", "stdio.h", "limits.h")
INCLUDE = r"(?m)^[ \t]*#[ \t]*include[ \t]*(?!<(?:%s)>)[<\"][^>\"]+[>\"][^\n]*" % "|".join(re.escape(h) for h in STD)


def strip_includes(text):
    text = re.sub(r"#ifdef HAVE_DIX_CONFIG_H\n#include <dix-config.h>\n#endif\n", "", text)
    return re.sub(INCLUDE + r"\n", "", text)


def guarded_defines(text, origin, skip=()):
    """Every #define of a pinned header, each guarded so the native
    vocabulary keeps an existing definition, inside the header's own
    conditional structure (#if/#ifdef/#ifndef/#elif/#else/#endif kept
    verbatim), so an architecture or configuration block selects its
    definitions exactly as the original header does (servermd.h's
    per-architecture IMAGE_BYTE_ORDER, GLYPHPADBYTES, BITMAP_SCANLINE_UNIT).
    The header's include guard define is dropped; its #ifndef/#endif stay
    and are true."""
    out = "/* #define lines of %s, guarded, in its conditionals. */\n" % origin
    text = re.sub(r"(?s)/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n") if "\n" in m.group(0) else " ", text)
    guard = re.search(r"(?m)^\s*#\s*ifndef\s+(\w+)\s*\n\s*#\s*define\s+\1\b", text)
    lines = text.replace("\\\n", "\x00").splitlines()
    for line in lines:
        if re.match(r"\s*#\s*(?:if|ifdef|ifndef|elif|else|endif)\b", line):
            out += line.replace("\x00", "\\\n").rstrip() + "\n"
            continue
        m = re.match(r"\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)(\(|\s|$)", line)
        if not m or m.group(1) in skip or (guard and m.group(1) == guard.group(1)):
            continue
        out += "#ifndef %s\n%s\n#endif\n" % (m.group(1), line.replace("\x00", "\\\n").rstrip())
    return out


def record(text, start, end_marker):
    a = text.index(start)
    return text[a:text.index(end_marker, a) + len(end_marker)] + "\n"


def macro(text, name, origin):
    """One #define (with its continuation lines), verbatim, with #line."""
    m = re.search(r"(?m)^#define " + re.escape(name) + r"\b(?:.*\\\n)*.*\n", text)
    assert m, name
    return '#line %d "%s"\n' % (text[:m.start()].count("\n") + 1, origin) + m.group(0)


def declaration(text, start, origin):
    """One file-scope declaration starting with `start`, verbatim."""
    a = text.index(start)
    assert text.count(start) == 1, start
    return '#line %d "%s"\n' % (text[:a].count("\n") + 1, origin) + text[a:text.index(";", a) + 1] + "\n"


def function(text, name, origin):
    """One top-level definition, verbatim, with its #line location."""
    m = re.search(r"(?m)^(?:[A-Za-z_][^\n;{}()]*\n)?" + re.escape(name) + r"\s*\([^;{]*\)[^;{}]*\{", text)
    if not m:
        m = re.search(r"(?m)^[A-Za-z_][^\n;{}()]*[ \*]" + re.escape(name) + r"\s*\([^;{]*\)[^;{}]*\{", text)
    assert m, name
    end = text.index("\n}", m.end()) + 2
    return '#line %d "%s"\n' % (text[:m.start()].count("\n") + 1, origin) + text[m.start():end] + "\n"


def notice(text):
    """The leading licence comment(s) of a pristine file and where they end."""
    at = 0
    while True:
        rest = text[at:]
        skip = len(rest) - len(rest.lstrip())
        if not rest.lstrip().startswith("/*"):
            return text[:at], at
        at += skip + rest.lstrip().index("*/") + 2


# ---------------------------------------------------------------- vocabulary
def x_constants():
    out = "/* X protocol constants, xorgproto 2024.1 include/X11/X.h (values as\n * xproto 7.0.16, the 1.7.7 release's): guarded so the native\n * restatements keep their definitions. */\n"
    for line in XH.read_text().splitlines():
        m = re.match(r"#define\s+([A-Za-z_][A-Za-z0-9_]*)\s+(.+?)\s*(?:/\*.*)?$", line)
        if not m or m.group(1) in ("X_H", "X_PROTOCOL", "X_PROTOCOL_REVISION"):
            continue
        out += "#ifndef %s\n#define %s %s\n#endif\n" % (m.group(1), m.group(1), m.group(2))
    return out


def fonts():
    """fontsproto 2.1.0 font.h and fontstruct.h records and macros, with the
    one xproto record they name (Xproto.h xCharInfo)."""
    masks = (FONTS / "fsmasks.h").read_text()
    masks = masks[masks.index("/* font format macros */"):masks.rindex("#endif")]
    font = (FONTS / "font.h").read_text()
    body = font[font.index("#ifndef BitmapFormatByteOrderMask"):font.rindex("#endif")]
    body = strip_includes(body)
    # The native vocabulary's opaque font/charinfo pointer typedefs name
    # these same tags (xddx_dix.h); repeated identical typedefs are C11.
    st = (FONTS / "fontstruct.h").read_text()
    st_body = st[st.index("#define GLYPHPADOPTIONS"):st.index('#include "fontproto.h"')]
    proto = (FONTS / "fontproto.h").read_text()
    xp = (XH.parent / "Xproto.h").read_text()
    ci = xp[xp.rindex("typedef struct {", 0, xp.index("} xCharInfo;")):xp.index("} xCharInfo;") + len("} xCharInfo;")]
    out = "/* fontsproto 2.1.0 (third_party/fontsproto-2.1.0) font.h and\n * fontstruct.h, and xorgproto Xproto.h xCharInfo. */\n"
    out += "#ifndef XDDX_NATIVE_FONTS\n#define XDDX_NATIVE_FONTS\n"
    out += ci + "\n" + strip_includes(masks) + "\n" + body + "\n" + st_body + "\n"
    # fontproto.h prototypes of the font library the DIX names (dixfonts.c).
    pb = proto[proto.index("/* Externally provided functions required by libXfont */"):proto.rindex("#endif")] \
        if "/* Externally provided functions required by libXfont */" in proto else ""
    out += strip_includes(pb)
    out += "#endif\n"
    return out


def fb_header():
    fbh = read("reference/fb.h")
    a = fbh.index("/* Macros for dealing with dashing */")
    b = fbh.index("#define FbPowerOfTwo")
    c = fbh.index("/*\n * fb24_32.c")
    d = fbh.index("#endif /* _FB_H_ */")
    parts = re.split(r"(?=/\*\n \* [a-z0-9_]+\.c\n)", fbh[c:d])
    drop = {"fbcmap.c", "fbpict.c", "fbscreen.c", "fbtrap.c"}
    keep = [p for p in parts if not (re.match(r"/\*\n \* ([a-z0-9_]+\.c)", p) and
                                      re.match(r"/\*\n \* ([a-z0-9_]+\.c)", p).group(1) in drop)]
    tail = "".join(keep)
    # The Render half (fbpict.c image_from_pict & co.) is pixman's, compiled
    # with pixman's configuration by render_pixman.c; its declarations stay out.
    tail = re.sub(r"(?ms)^extern _X_EXPORT [^;]*?pixman_image_t[^;]*;\n", "", tail)
    head = fbh[a:b]
    head = once(head, "#define fbGetWindowPixmap(pWin)\t((PixmapPtr)\\\n"
                "    dixLookupPrivate(&((WindowPtr)(pWin))->devPrivates, fbGetWinPrivateKey()))",
                "/* Native view: the screen's GetWindowPixmap (no fb window private). */\n"
                "#define fbGetWindowPixmap(pWin)\t((*((WindowPtr)(pWin))->drawable.pScreen->GetWindowPixmap)((WindowPtr)(pWin)))")
    return "/* xorg-server 1.7.7 fb/fb.h: GC section and declarations. */\n" + head + tail


MI_HEADERS = ("micoord.h", "mifpoly.h", "mispans.h", "miwideline.h", "miline.h", "miscanfill.h", "mipoly.h",
              "mifillarc.h", "mizerarc.h", "mistruct.h")
# Pinned headers whose #define vocabulary the units use (guarded).
DEFINE_HEADERS = ("reference/gc.h", "reference/pixmap.h", "reference/windowstr.h", "reference/window.h",
                  "reference/misc.h", "reference/servermd.h", "reference/mi.h", "reference/dixfontstr.h",
                  "reference/scrnintstr.h", "reference/dix.h", "reference/resource.h")


def guarded_macro(text, name, origin):
    m = re.search(r"(?m)^#define\s+" + re.escape(name) + r"\b(?:.*\\\n)*.*\n", text)
    assert m, name
    return "#ifndef %s\n/* %s %d */\n%s#endif\n" % (name, origin, text[:m.start()].count("\n") + 1, m.group(0))


def pixman_view():
    """pixman 0.46.4 pixman.h (the in-tree third_party/pixman archive): the
    fixed-point macros render/picture.h's xFixed macros expand to, and the
    two blitters fb calls (fbcopy.c fbCopyNtoN pixman_blt, fbfill.c fbFill
    pixman_fill), which the server's pixman library units define."""
    with tarfile.open(PIXMAN) as t:
        text = t.extractfile("pixman-0.46.4/pixman/pixman.h").read().decode()
    origin = "pixman-0.46.4/pixman/pixman.h"
    out = "/* %s: fixed-point macros and pixman_blt/pixman_fill. */\n" % origin
    out += "typedef int pixman_bool_t;\n"
    out += "typedef int32_t pixman_fixed_16_16_t;\ntypedef pixman_fixed_16_16_t pixman_fixed_t;\n"
    for n in ("pixman_int_to_fixed", "pixman_fixed_e", "pixman_fixed_1", "pixman_fixed_1_minus_e",
              "pixman_fixed_floor", "pixman_fixed_ceil"):
        out += guarded_macro(text, n, origin)
    for n in ("pixman_bool_t pixman_blt", "pixman_bool_t pixman_fill"):
        a = text.index(n)
        out += "/* %s %d */\n%s\n" % (origin, text[:a].count("\n") + 1, text[a:text.index(";", a) + 1])
    pic = pinned("render/picture.h")
    for n in ("xFixedCeil", "xTrapezoidValid"):
        out += guarded_macro(pic, n, "xorg-server-1.7.7 render/picture.h")
    return out


def mi_declarations(used):
    out = ""
    for rel in ("reference/mi.h", "reference/migc.h", "reference/mipict.h", "reference/gc.h",
                "reference/window.h", "reference/dixfont.h"):
        text = read(rel)
        for m in re.finditer(r"(?ms)^extern _X_EXPORT [^;]*?\b([A-Za-z_][A-Za-z0-9_]*)\s*\([^;]*\);", text):
            if m.group(1) in used:
                out += m.group(0) + "\n"
    return out


# ---------------------------------------------------------------- units
FB_WHOLE = ("fb24_32.c", "fballpriv.c", "fbarc.c", "fbbits.c", "fbcopy.c", "fbfill.c", "fbgc.c", "fbgetsp.c", "fbglyph.c",
            "fbimage.c", "fbline.c", "fbpoint.c", "fbpush.c", "fbseg.c", "fbsetsp.c")
MI_WHOLE = ("micopy.c", "mipoly.c", "mipolycon.c", "mipolygen.c", "mipolyutil.c", "mipolyrect.c",
            "mipolyseg.c", "mifillarc.c", "mipolytext.c", "miwideline.c", "mispans.c", "mizerline.c",
            "midash.c", "mitrap.c", "mitri.c", "mizerclip.c")
SELECTED = {
    "fbwindow.c": ("fbChangeWindowAttributes",),
    "migc.c": ("miChangeGC", "miCopyGC", "miChangeClip", "miCopyClip", "miComputeCompositeClip"),
    "mipict.c": ("miIsSolidAlpha",),
    "gc.c": ("extern FontPtr defaultFont", "#define NEXTVAL", "#define NEXT_PTR", "static unsigned char DefaultDash", "CreateDefaultTile",
             "dixChangeGC", "ChangeGC", "DoChangeGC", "FreeGC", "CreateScratchGC"),
    "window.c": ("NotClippedByChildren",),
    "fbscreen.c": ("fbQueryBestSize", "fbUnrealizeFont"),
    "miexpose.c": ("#define RECTLIMIT", "miHandleExposures", "miPaintWindow"),
    "miscrinit.c": ("static int miZeroLineScreenKeyIndex", "DevPrivateKey miZeroLineScreenKey",
                    "miSetZeroLineBias"),
    "dixfonts.c": ("extern FontPtr defaultFont", "static FPEFunctions *fpe_functions", "static FontPatternCachePtr patternCache",
                   "FreeFPE", "CloseFont"),
    "globals.c": ("FontPtr defaultFont",),
}
# Whole units with one span left out (replaced by empty lines, so every
# other line keeps its location): fb24_32.c's fb24_32CreateScreenResources
# and its miScreenInitParmsRec, the CreateScreenResources of a packed 24bpp
# screen over miScreenInit's devPrivate (mi/miscrinit.c
# miCreateScreenResources). The native screen keeps its own screen pixmap
# (xddx/xserver.c fbScreenInit) and never installs it.
OMIT = {"fb24_32.c": ("typedef struct {\n    pointer pbits; \n", "Bool\nfb24_32ModifyPixmapHeader")}
# The units the server itself calls (xserver.c fbScreenInit allocates the fb
# privates and installs fbQueryBestSize/fbUnrealizeFont as fbSetupScreen
# does, and sets the zero-line bias as miScreenInit does): server units of
# every port (xddx/build.py SHARED). The others are the GC layer a
# composition that calls fb/mi links beside the server (xddx/build.py FBMI).
SCREEN_UNITS = ("fballpriv.c", "fbscreen.c", "miscrinit.c")
# The rows of the "fb/mi GC layer" table in third_party/xorg-server-headers/
# PATCHES.md, with where each deviation is applied. The shared-view tests
# (test_openchrome_ddx.py test_shared_service_views, test_intel_uxa.py
# test_fbmi_views_current) require the table and this list to agree.
DEVIATIONS = (
    ("G1", "unit(), xfont_units(): includes replaced by native_fbmi.h"),
    ("G2", "outputs(): x_constants(), fonts(), pixman_view(), fb_header(), mi_declarations()"),
    ("G3", "fb_header(): fbGetWindowPixmap"),
    ("G4", "SELECTED"),
    ("G5", "OMIT"),
    ("G6", "ciuki/fbmi/native_fbmi_glue.h"),
    ("G7", "src/kernel/drivers/video/xddx/include/xddx_dix.h"),
    ("G8", "src/kernel/drivers/video/xddx/xserver.c fbScreenInit, close_screen"),
    ("G9", "src/kernel/drivers/video/xddx/gc_copy.c ValidateGC"),
    ("G10", "src/kernel/drivers/video/xddx/render.c, render_pixman.c"),
    ("G11", "src/kernel/drivers/video/xddx/math/entries.c hypot"),
    ("G12", "src/kernel/drivers/video/xddx/build.py server_flags"),
)


def unit(name):
    text = read("src/" + name)
    origin = "xorg-server-1.7.7/" + json.loads(read("UPSTREAM.json"))["original_paths"]["src/" + name]
    lead, at = notice(text)
    if name in SELECTED:
        body = "".join(macro(text, n[8:], origin) if n.startswith("#define ") else
                       declaration(text, n, origin) if " " in n else
                       function(text, n, origin) for n in SELECTED[name])
        return lead + '\n#include "native_fbmi.h"\n' + body
    rest = text[at:]
    if name in OMIT:
        a, b = OMIT[name]
        i = rest.index(a); j = rest.index(b)
        assert rest.count(a) == 1 and i < j
        rest = rest[:i] + "\n" * rest[i:j].count("\n") + rest[j:]
    if name == "fbbits.c":
        # fbbits.c instantiates fbbits.h once per pixel size: only its
        # leading includes are replaced, the four #include "fbbits.h" stay.
        rest = once(rest, '#ifdef HAVE_DIX_CONFIG_H\n#include <dix-config.h>\n#endif\n', "\n\n\n")
        for h in ('"fb.h"', '"miline.h"', '"mizerarc.h"'):
            rest = once(rest, "#include %s\n" % h, "\n")
    else:
        # Replaced lines become empty lines, so #line keeps every location.
        rest = re.sub(INCLUDE + "$", "", rest)
    return lead + '\n#include "native_fbmi.h"\n#line %d "%s"\n' % (text[:at].count("\n") + 1, origin) + rest


def xfont_units():
    """libXfont 1.4.1, the font library the 1.7.7 server links:
    src/util/fontutil.c GetGlyphs (include/dixfont.h 122 declares it) and
    src/util/patcache.c whole (dixfonts.c CloseFont's
    RemoveCachedFontPattern)."""
    text = (XFONT / "fontutil.c").read_text()
    lead, at = notice(text)
    out = {"fontutil.c": lead + '\n#include "native_fbmi.h"\n' +
           function(text, "GetGlyphs", "libXfont-1.4.1/src/util/fontutil.c")}
    text = (XFONT / "patcache.c").read_text()
    lead, at = notice(text)
    rest = re.sub(r"#ifdef HAVE_CONFIG_H\n#include <config.h>\n#endif\n", "\n\n\n", text[at:])
    rest = re.sub(INCLUDE + "$", "", rest)
    out["patcache.c"] = lead + '\n#include "native_fbmi.h"\n#line %d "%s"\n' % (
        text[:at].count("\n") + 1, "libXfont-1.4.1/src/util/patcache.c") + rest
    return out


def private_header(name):
    text = pinned(("fb/" if name.startswith("fb") else "mi/") + name)
    return strip_includes(text)


def outputs():
    units = {n: unit(n) for n in (*FB_WHOLE, *MI_WHOLE, *SELECTED)}
    used = {"GetGlyphs", "RemoveCachedFontPattern"}
    for t in units.values():
        used |= set(re.findall(r"\b([A-Za-z_][A-Za-z0-9_]*)\s*\(", t))
    header = ("/* Generated by ciuki/fbmi_generate.py from the pinned xorg-server 1.7.7\n"
              " * inventory, fontsproto 2.1.0 and xorgproto 2024.1. Do not edit. */\n"
              "#ifndef XDDX_NATIVE_FBMI_H\n#define XDDX_NATIVE_FBMI_H\n"
              '#include "xddx_gc.h"\n#include "xddx_render.h"\n#include "native_fbmi_glue.h"\n')
    header += x_constants()
    header += guarded_defines((XH.parent / "Xproto.h").read_text(), "xorgproto 2024.1 Xproto.h")
    for h in DEFINE_HEADERS:
        header += guarded_defines(read(h), "xorg-server-1.7.7 " + h.split("/")[1])
    gch = read("reference/gc.h")
    header += "/* include/gc.h ChangeGCVal; mi/mi.h miCopyProc. */\n" + record(gch, "typedef union {", "} ChangeGCVal, *ChangeGCValPtr;")
    wsh = read("reference/windowstr.h")
    header += "/* include/windowstr.h WindowOptRec (the native window view's optional). */\n"
    header += record(wsh, "typedef struct _DevCursorNode {", "} DevCursNodeRec, *DevCursNodePtr, *DevCursorList;")
    header += record(wsh, "typedef struct _WindowOpt {", "} WindowOptRec, *WindowOptPtr;")
    mih = read("reference/mi.h")
    header += record(mih, "typedef void\t(*miCopyProc)", ");")
    header += fonts() + pixman_view() + fb_header()
    for h in MI_HEADERS:
        header += "/* xorg-server 1.7.7 %s, includes removed. */\n" % h + private_header(h)
    header += mi_declarations(used)
    header += "#endif\n"
    files = {"native_fbmi.h": header, "fbbits.h": private_header("fbbits.h"),
             "fb24_32.h": private_header("fb24_32.h")}
    files.update({n: t for n, t in units.items()})
    files.update(xfont_units())
    return files


def main():
    files = outputs()
    if "--check" in sys.argv:
        present = {p.name for p in OUT.iterdir()} - {"native_fbmi_glue.h"}
        if present != set(files):
            raise SystemExit("ciuki/fbmi file set differs: %s" % sorted(present ^ set(files)))
        for n, t in files.items():
            if (OUT / n).read_text(errors="surrogateescape") != t:
                raise SystemExit("stale ciuki/fbmi/" + n)
        print("fb/mi GC layer views PASS")
        return
    OUT.mkdir(exist_ok=True)
    for n, t in files.items():
        (OUT / n).write_text(t, errors="surrogateescape")
    print("wrote", len(files), "files")


if __name__ == "__main__":
    main()
