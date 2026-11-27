#!/usr/bin/env python3
"""Reproducible compilation view of xf86-video-vmware 13.4.0 for CiukiOS.

upstream/ is the release archive byte for byte (SHA256SUMS). The kernel
compiles every legacy-path source of src/Makefile.am as it is except
vmware.c, whose view gen/vmware.c is the upstream file with the exact-match
insertions listed in PATCHES below (each documented in ../PATCHES.md). Every
insertion only adds a branch around, or code after, upstream code; no
upstream line is removed or edited. Never edits upstream/. --check verifies
the release inventory and that the view is current; it never writes.
"""
from pathlib import Path
import hashlib
import sys

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / 'upstream/src'
# (file, old, new, PATCHES.md item): each old string must occur exactly once.
PATCHES = [
    # Item 8: VMWAREPreInit saves the VGA state (VMWARESave -> vgaHWSave)
    # before anything has set hwp->IOBase; only VMWAREScreenInit calls
    # vgaHWGetIOBase (vmware.c:1393-1394), and xorg-server 1.7.7's
    # vgaHWGetHWRec leaves IOBase 0 (hw/xfree86/vgahw/vgaHW.c:1625-1716). The
    # CRTC index/data and input status 1 accesses would go to ports 04h, 05h
    # and 0Ah, the ISA DMA controller. The view sets the base first.
    ('vmware.c',
     '#ifdef HAVE_XORG_SERVER_1_12_0\n'
     '    vgaHWSetStdFuncs(VGAHWPTR(pScrn));\n'
     '#endif\n'
     '\n'
     '    /*\n'
     '     * Save the current video state.',
     '#ifdef HAVE_XORG_SERVER_1_12_0\n'
     '    vgaHWSetStdFuncs(VGAHWPTR(pScrn));\n'
     '#endif\n'
     '    /* CiukiOS view (PATCHES.md item 8): the VGA base before VMWARESave. */\n'
     '    vgaHWGetIOBase(VGAHWPTR(pScrn));\n'
     '\n'
     '    /*\n'
     '     * Save the current video state.',
     8),
    # Item 5: a FIFO or framebuffer mapping the platform refused ends
    # ScreenInit/EnterVT instead of being dereferenced. VMWAREInitFIFO
    # returns void and VMWAREScreenInit ignores VMWAREMapMem's result.
    ('vmware.c',
     '    VMWAREInitFIFO(pScrn);\n'
     '\n'
     '    /* Initialise the first mode */\n',
     '    VMWAREInitFIFO(pScrn);\n'
     '    /* CiukiOS view (PATCHES.md item 5): no FIFO mapping, no screen. */\n'
     '    {\n'
     '        extern Bool ciuki_vmware_fifo_mapped(ScrnInfoPtr);\n'
     '        if (!ciuki_vmware_fifo_mapped(pScrn)) return FALSE;\n'
     '    }\n'
     '\n'
     '    /* Initialise the first mode */\n',
     5),
    ('vmware.c',
     '    VMWAREMapMem(pScrn);\n',
     '    VMWAREMapMem(pScrn);\n'
     '    /* CiukiOS view (PATCHES.md item 5): no framebuffer mapping, no\n'
     '     * screen (the server role then runs LeaveVT: the mode is set). */\n'
     '    if (!pVMWARE->FbBase) return FALSE;\n',
     5),
    ('vmware.c',
     '    if (!pVMWARE->SavedReg.svga_fifo_enabled) {       \n'
     '        VMWAREInitFIFO(pScrn);\n'
     '    }\n',
     '    if (!pVMWARE->SavedReg.svga_fifo_enabled) {       \n'
     '        VMWAREInitFIFO(pScrn);\n'
     '    }\n'
     '    /* CiukiOS view (PATCHES.md item 5): no FIFO mapping, no EnterVT. */\n'
     '    {\n'
     '        extern Bool ciuki_vmware_fifo_mapped(ScrnInfoPtr);\n'
     '        if (!ciuki_vmware_fifo_mapped(pScrn)) return FALSE;\n'
     '    }\n',
     5),
    # Item 6: the frame the firmware and the CiukiOS presenter show is kept
    # when the screen is attached at the firmware's geometry.
    ('vmware.c',
     '    memset(pVMWARE->FbBase, 0, pVMWARE->FbSize);\n',
     '    /* CiukiOS view (PATCHES.md item 6): an attached screen keeps the\n'
     '     * frame the presenter drew; the full-screen update below shows it. */\n'
     '    {\n'
     '        extern int ciuki_vmware_scanout_kept(void);\n'
     '        if (!ciuki_vmware_scanout_kept())\n'
     '    memset(pVMWARE->FbBase, 0, pVMWARE->FbSize);\n'
     '    }\n',
     6),
    # Item 7: the FIFO steps of VMWARELeaveVT/VMWAREEnterVT as entry points
    # for the FIFO hand-over to the vmwgfx kernel port.
    ('vmware.c',
     '#ifdef XFree86LOADER\n'
     'void\n'
     'VMWARERefSymLists(void)\n'
     '{\n'
     '    LoaderRefSymLists(vgahwSymbols, fbSymbols, ramdacSymbols,\n'
     '\t\t      shadowfbSymbols, NULL);\n'
     '}\n'
     '#endif\t/* XFree86LOADER */\n',
     '#ifdef XFree86LOADER\n'
     'void\n'
     'VMWARERefSymLists(void)\n'
     '{\n'
     '    LoaderRefSymLists(vgahwSymbols, fbSymbols, ramdacSymbols,\n'
     '\t\t      shadowfbSymbols, NULL);\n'
     '}\n'
     '#endif\t/* XFree86LOADER */\n'
     '\n'
     '/* CiukiOS view (PATCHES.md item 7): VMWARERestore\'s and VMWAREEnterVT\'s\n'
     ' * FIFO steps, which are static above, for ciuki/vmware_port.c. */\n'
     'void ciuki_vmware_stop_fifo(ScrnInfoPtr pScrn) { VMWAREStopFIFO(pScrn); }\n'
     'void ciuki_vmware_init_fifo(ScrnInfoPtr pScrn) { VMWAREInitFIFO(pScrn); }\n',
     7),
]


def render():
    views = {}
    for name in sorted({p[0] for p in PATCHES}):
        code = (SRC / name).read_text()
        for file, old, new, _ in PATCHES:
            if file != name:
                continue
            if code.count(old) != 1:
                raise ValueError(f'{name}: patch anchor not found exactly once: {old!r}')
            code = code.replace(old, new)
        header = (f'/* GENERATED by ciuki/generate.py from upstream/src/{name} of xf86-video-vmware 13.4.0.\n'
                  ' * Do not edit: change generate.py and ../PATCHES.md. */\n'
                  f'#line 1 "xf86-video-vmware-13.4.0/src/{name}"\n')
        views[name] = header + code
    return views


def verify():
    listed = set()
    for row in (ROOT / 'SHA256SUMS').read_text().splitlines():
        digest, name = row.split('  ', 1)
        listed.add(name)
        if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest:
            raise ValueError('upstream file changed: ' + name)
    actual = {str(p.relative_to(ROOT)) for p in (ROOT / 'upstream').rglob('*') if p.is_file()}
    if actual != listed:
        raise ValueError('upstream file inventory changed: ' + repr(sorted(actual ^ listed)))
    return len(listed)


def main():
    count = verify()
    check = '--check' in sys.argv
    for name, content in render().items():
        path = ROOT / 'ciuki/gen' / name
        if check:
            if not path.is_file() or path.read_text() != content:
                raise ValueError('stale generated view: ' + name)
        else:
            path.parent.mkdir(exist_ok=True)
            path.write_text(content)
    print(f'vmware DDX: {count} pristine release files and the generated compilation view PASS')


if __name__ == '__main__':
    main()
