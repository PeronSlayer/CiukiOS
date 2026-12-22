#!/usr/bin/env python3
"""CiukiOS hardware support ledger (fx-hwevidence).

config/hardware-support.json records, for every device class and GPU family
of the 1998-2004 baseline, the exact PCI/USB IDs (vendor, device, subsystem,
revision ranges), the driver that owns them, the support tier of each
function and diagnostic evidence with its provenance. Observed "works" status
is separate from implementation and admission: display drivers attempt functional
bring-up on the running machine without waiting for field reports. An ID outside
the ledger stays unknown.

  hwledger.py generate [--check]       rebuild the families from FAMILIES (verified
                                       against the driver sources), keep evidence
  hwledger.py check [--upstream-root D] schema, source agreement, evidence rules, privacy
  hwledger.py ingest BUNDLE.zip [--report-id ID] [--board NAME] [--dry-run]
                                       tester log bundle (fx-testerlogs CIUKILOG.ZIP)
  hwledger.py record --family F --id VVVV:DDDD --function FN --result R --tier T ...
                                       host / QEMU / lab-board evidence entered by the lead
  hwledger.py report [--format md|json] per-device works / partial / fails / untested

Design and sources: docs/design/hardware-baseline.md ("Hardware evidence"),
docs/validation/fx-hwevidence.md.
"""
import argparse
import datetime
import hashlib
import io
import json
import os
from pathlib import Path
import re
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
LEDGER = ROOT / "config/hardware-support.json"
SCHEMA_FILE = ROOT / "config/hardware-support.schema.json"
SCHEMA = "ciukios-hardware-support/1"
MANIFEST_SCHEMA = "ciukios-hwmanifest/1"

FUNCTIONS = ("2d", "opengl", "direct3d", "audio_playback", "audio_capture", "network", "ata_modes",
             "usb", "input", "power", "optical")
# Support tiers: what the code provides for the function, never what was observed.
TIERS = ("implemented", "partial", "fallback", "absent", "not-applicable", "undecided", "runtime")
# Evidence results. "bound": the driver started on that device, the function was
# not exercised; "detected": the ID was seen without an owning driver.
RESULTS = ("works", "partial", "fails", "bound", "detected")
EVIDENCE_TIERS = ("host", "qemu", "hardware", "tester")
FIELD_TIERS = ("hardware", "tester")  # the only tiers that set a release-notes status
HEX4 = re.compile(r"^[0-9a-f]{4}$")
HEX2 = re.compile(r"^[0-9a-f]{2}$")
SHA = re.compile(r"^[0-9a-f]{64}$")

# ---------------------------------------------------------------- source extraction
def _strip_comments(text):
    return re.sub(r"/\*.*?\*/|//[^\n]*", " ", text, flags=re.S)

def _braced(text, start):
    """The text between the brace at or after start and its partner."""
    i = text.index("{", start)
    depth = 0
    for k in range(i, len(text)):
        if text[k] == "{":
            depth += 1
        elif text[k] == "}":
            depth -= 1
            if not depth:
                return text[i + 1:k]
    raise ValueError("unbalanced braces")

def _num(s):
    return int(s, 0)

class Source:
    """One authoritative match site in the tree (or a cached upstream file)."""
    def __init__(self, kind, path, name=None, lhs=None, ops=("eq",), vendor_lhs=None, vendor=None, macro=None,
                 upstream=False, note=None):
        self.kind, self.path, self.name, self.lhs, self.ops = kind, path, name, lhs, tuple(ops)
        self.vendor_lhs, self.vendor, self.macro, self.upstream, self.note = vendor_lhs, vendor, macro, upstream, note

    def key(self):
        name = "+".join(self.name) if isinstance(self.name, tuple) else (self.name or self.macro or "")
        return f"{self.kind}:{self.path}:{name}"

    def describe(self):
        d = {"kind": self.kind, "path": self.path}
        if self.name:
            d["symbol"] = "+".join(self.name) if isinstance(self.name, tuple) else self.name
        if self.macro:
            d["macro"] = self.macro
        if self.upstream:
            d["upstream"] = True
        return d

    def extract(self, root):
        """(set of (vendor, device) or device-only ints, set of vendor ints or None)."""
        path = Path(root) / self.path
        text = _strip_comments(path.read_text(errors="replace"))
        if self.kind == "table":
            m = re.search(r"\b" + re.escape(self.name) + r"\s*\[\s*\]\s*=", text)
            if not m:
                raise ValueError(f"{self.path}: table {self.name} not found")
            body = _braced(text, m.end())
            pairs = {(_num(v), _num(d)) for v, d in re.findall(r"\{\s*(0x[0-9a-fA-F]+)\s*,\s*(0x[0-9a-fA-F]+)", body)}
            # Complete Linux audio ports consume their upstream PCI tables
            # directly. Resolve macros from the same pinned source tree.
            linux_rows = re.findall(r"PCI_(VDEVICE|DEVICE)\(\s*(\w+)\s*,\s*(\w+)\s*\)", body)
            if linux_rows:
                header = next((parent / "include/linux/pci_ids.h" for parent in path.parents
                               if (parent / "include/linux/pci_ids.h").is_file()), None)
                if header is None:
                    raise ValueError(f"{self.path}: missing pinned pci_ids.h")
                definitions = dict(re.findall(r"^#define\s+(\w+)\s+(0x[0-9a-fA-F]+)\b", header.read_text(), re.M))
                def number(value):
                    return _num(definitions.get(value, value))
                for macro, vendor, device in linux_rows:
                    if macro == "VDEVICE":
                        vendor = "PCI_VENDOR_ID_" + vendor
                    pairs.add((number(vendor), number(device)))
            return pairs, None
        if self.kind == "xmacro":
            region = text
            if self.name:  # a "#define NAME(X) \" block
                m = re.search(r"#define\s+" + re.escape(self.name) + r"\s*\(\s*X\s*\)((?:[^\n]*\\\n)*[^\n]*)", text)
                if not m:
                    raise ValueError(f"{self.path}: define {self.name} not found")
                region = m.group(1)
            out = {}
            for dev, group in re.findall(re.escape(self.macro) + r"\(\s*(0x[0-9a-fA-F]+)\s*,\s*([A-Za-z0-9_]+)\s*\)", region):
                out[_num(dev)] = group
            return out, None
        if self.kind == "match":
            pairs = set()
            for fname in (self.name if isinstance(self.name, tuple) else (self.name,)):
                m = re.search(r"\b" + re.escape(fname) + r"\s*\([^;{)]*\)\s*\{", text)
                if not m:
                    raise ValueError(f"{self.path}: function {fname} not found")
                body = _braced(text, m.end() - 1)
                lit = r"(0x[0-9a-fA-F]+|\d+)"
                pats = []
                if self.vendor_lhs:
                    pats.append(("v", re.escape(self.vendor_lhs) + r"\s*[!=]=\s*" + lit))
                lhs = self.lhs if self.lhs.startswith("(?") else re.escape(self.lhs)
                if "eq" in self.ops:
                    pats.append(("d", lhs + r"\s*==\s*" + lit))
                if "ne" in self.ops:
                    pats.append(("d", lhs + r"\s*!=\s*" + lit))
                if "case" in self.ops:
                    pats.append(("d", r"\bcase\s+" + lit + r"\s*:"))
                hits = sorted((mm.start(), kind, _num(mm.group(1))) for kind, rx in pats for mm in re.finditer(rx, body))
                vendor = None  # each device literal belongs to the vendor literal before it
                for _, kind, value in hits:
                    if kind == "v":
                        vendor = value
                    else:
                        pairs.add((vendor, value))
            return pairs, None
        if self.kind == "codec":
            return {_num(x) for x in re.findall(r"(?:STANDARD|CODEC)\(\s*(0x[0-9a-fA-F]{8})|\{\s*(0x[0-9a-fA-F]{8})\s*,", text)
                    for x in x if x}, None
        if self.kind == "upstream-table":
            m = re.search(r"\b" + re.escape(self.name) + r"\s*\[\s*\]\s*=", text)
            body = _braced(text, m.end())
            pairs = set()
            for v, d in re.findall(r"PCI_(?:VDEVICE|DEVICE)\(\s*(\w+)\s*,\s*(\w+)\s*\)", body):
                pairs.add((v, d))
            for v, d in re.findall(r"\{\s*(PCI_VENDOR_ID_\w+|0x[0-9a-fA-F]+)\s*,\s*(PCI_DEVICE_ID_\w+|0x[0-9a-fA-F]+)", body):
                pairs.add((v, d))
            return pairs, None
        raise ValueError(f"unknown source kind {self.kind}")

def T(path, name):
    return Source("table", path, name)

def XM(path, macro, define=None):
    return Source("xmacro", path, define, macro=macro)

def M(path, name, lhs="p->device", ops=("eq",), vendor_lhs="p->vendor"):
    return Source("match", path, name, lhs=lhs, ops=ops, vendor_lhs=vendor_lhs)

def UP(path, name, note):
    return Source("upstream-table", path, name, upstream=True, note=note)

# ---------------------------------------------------------------- the families
LINUX61 = ("Linux 6.1 (build/downloads/batch2/linux-6.1.tar.xz, SHA-256 "
           "2ca1f17051a430f6fed1196e4952717507171acfd97d96577212502703b25deb)")

def fn(tier, basis):
    return {"tier": tier, "basis": basis}

def gpu(t2d, b2d, tgl, bgl, td3d, bd3d):
    return {"2d": fn(t2d, b2d), "opengl": fn(tgl, bgl), "direct3d": fn(td3d, bd3d)}

D3D_SHARED = "Wine 9.0 WineD3D compatibility subset over this family's GL provider; device caps follow the live GL implementation (docs/design/wine9-direct3d-port.md)"
D3D_NONE = "no hardware GL provider: Direct3D runs only on the software renderer"
INTEL_UXA_2D = "xf86-video-intel 2.21.15 UXA compiled whole with the xorg-server 1.7.7 fb/mi layer as the i915 DRM master of the owner, intel2d fills/copies through UXA hooks, DRI2 presents as the server's copy, host-tested; INTEL.CKM links in the scripts/build_kernel.py module stage (host build), canonical image build pending; Round 8 retained-fault retirement is implemented and its 855GM/945GM fixtures compile/link, with i386 execution still an outside-sandbox lead gate (docs/design/intel-ddx-port.md)"
INTEL_GEN3_GL = "Mesa 21.3.9 Gallium i915 (ciukigl-i915.dll) + Linux v6.1.100 i915; WGL full-screen DRI2 copies, windowed present, single-buffered D24 flushes and share groups through the UXA DRM master host-tested on the 945GM model (tests/host/test_intel_uxa.py); gdi32 ranks pixel formats through the DRM QUERY, so D16 formats (no Z16 in the Gallium i915 screen) are not offered as accelerated; DRM admission follows functional bring-up and fault containment on the running machine (docs/design/f7-family-intel-gen2-gen3.md)"
INTEL_GEN3_IDS = "xf86-video-intel 2.21.15 src/i915_pciids.h; Linux v6.1.100 include/drm/i915_pciids.h"

NV30_DDX_LINK = "NOUVEAU61_LINK=True after accelerated X.Org nouveau DDX 2D integration"
NV30_DDX_RUNTIME = ("xf86-video-nouveau 1.0.1 EXA on NVIDIA.CKM nouveau 6.1.100 DRM/KMS; "
                    "pinned front-buffer production owner and original KMS cursor; original Render rotation "
                    "and cached supply-policy service host-tested; bound PCI config/peer/save/restore/D-state "
                    "services and complete original CH7006/SiI164 encoder drivers with shared I2C "
                    "binding/lifetime/allocation-failure fixtures implemented; vblank/MSC waits "
                    "routed to the display file, the Gallium swap interval and C51 UMA ownership by "
                    "E820 proof host-tested (fx-gpunv); retained console Stand by (nouveau's own "
                    "suspend/resume, D3hot through the owner's proof, LeaveVT/EnterVT on the pinned "
                    "front) host-tested (fx-nvops A6); native rotated/multihead publication, movable "
                    "NV61 CPU views and remaining owner services incomplete "
                    "(docs/validation/fx-nvops.md)")
NV30_GL = ("Mesa 21.3.9 Gallium nv30 + Linux 6.1.100 nouveau in NVIDIA.CKM; " + NV30_DDX_LINK +
                  "; live bind/fence authorizes hardware, marker diagnostics never veto "
                  "(docs/design/f7-family-nvidia-nv30.md)")
NV30_D3D = "Wine 9.0 WineD3D over the linked Gallium nv30/OpenGL provider (NOUVEAU61_LINK=True); per-family caps and client evidence pending"

def F(fid, cls, name, driver, functions, source=None, select=None, ids=None, groups=None, vendor=None, upstream="",
      notes="", bus="pci"):
    if cls == "display" and fid not in ("display.nvidia.nv04", "display.nvidia.nv1x-nv2x"):
        policy = ("fx-gpugates: implemented paths attempt functional bring-up on this machine; live faults are "
                  "contained for this boot, attempts recorded, raster comparisons and tester/board history diagnostic. "
                  "Absent/incomplete paths are not enabled by this policy.")
        notes = (notes + " " + policy).strip()
    return {"id": fid, "class": cls, "name": name, "driver": driver, "functions": functions, "source": source,
            "select": select, "ids": ids, "groups": groups, "vendor": vendor, "upstream": upstream, "notes": notes, "bus": bus}

def I(vendor, device, label="", rev=None, sv=None, sd=None, bus="pci"):
    e = {"bus": bus, "vendor": vendor, "device": device}
    if sv is not None:
        e["subsystem_vendor"], e["subsystem_device"] = sv, sd
    if rev is not None:
        e["revision"] = rev
    if label:
        e["label"] = label
    return e

def L(driver, label, kind=None):
    e = {"bus": "legacy", "driver": driver, "label": label}
    if kind:
        e["kind"] = kind
    return e

def C(cls, label, bus="pci"):
    return {"bus": bus, "class": cls, "label": label}

V = "src/kernel/drivers/video/"
DR = "src/kernel/drivers/"
SAVAGE_LABELS = {"SAVAGE_3D": "Savage3D", "SAVAGE_MX": "Savage/MX-IX", "SAVAGE_4": "Savage4", "SAVAGE_PRO": "ProSavage",
                 "SAVAGE_TWISTER": "Twister", "SAVAGE_DDR": "ProSavage DDR", "SAVAGE_SUPER": "SuperSavage",
                 "SAVAGE_2000": "Savage2000"}
MACH64 = T(V + "mach64/driver.c", "matches")
NV2D = T(V + "nv2d/matches.h", "nv2d_matches")
RADEON = XM(V + "radeon2d/driver.c", "X", "RADEON_CHIPS")
TDFX = T(V + "tdfx/driver.c", "matches")
MATROX = T(V + "matrox/driver.c", "matches")
AC97 = M(DR + "ac97.c", "supported")

FAMILIES = [
    # ---------------- display: S3
    F("display.s3.savage", "display", "S3 Savage3D / Savage4 / Savage/MX-IX / ProSavage / Twister / SuperSavage / Savage2000",
      "s3savage", gpu("implemented", "whole X.Org savage 2.3.9 DDX port (docs/design/savage-ddx-port.md)",
                      "partial", "complete Mesa 7.11.2 savage + Linux savage DRM verifier/PIO; vertex/BCI DMA off as upstream on SuperSavage, Linux lifecycle adapted (docs/validation/fx-mesasavage.md)",
                      "partial", "WineD3D on Savage Mesa with truthful reduced TextureOpCaps (docs/design/direct3d-savage-qualification.md)"),
      source=XM(V + "s3savage/savage_ids.h", "SAVAGE_DEVICE"), groups=SAVAGE_LABELS, vendor="5333",
      upstream="M7 savage/, Linux v6.1.100 drivers/gpu/drm/savage, xf86-video-savage 2.3.9",
      notes="Exact-chip item (fx-gpuhist round 27): the 32K-colour modes run the DDX at depth 15 as xf86-video-savage 2.3.9 "
            "offers it (SavagePreInit depth 15 at 16 bpp; SavageModeInit CR67 0x20, 0x30 on the mobile series; XAA plane "
            "mask 0x7FFF; cursor colours at depth 15), published as X1R5G5B5; the colours and timing of a 15-bpp mode on a "
            "Savage board are unverified."),
    F("display.s3.virge", "display", "S3 ViRGE / VX / DX / GX / GX2 / MX, Trio3D", "s3virge",
      gpu("implemented", "whole xf86-video-s3virge 1.10.4 DDX (docs/design/f7-family-s3-virge.md)",
          "absent", "Original ViRGE DDX/DMA packaged in S3.CKM with one shared DRI server; round 18: page-aligned VRAM partition planner, DB019-B depth/texture verifier grammar, pin/verify/revoke providers over the partition, measured pool budget and the production caller s3virge_3d_session_open; round 19: 3D lines and points admitted and a window clip authority (the desktop's boxes) in the verifier and owner; round 20: the render3d/DRM frontend (private DRM driver 20, s3v_3d_drm.c: DRI1 choreography, copied staging streams, verified dispatch, kernel-composed swap and window PRESENT), the client library, the X-less loader of the original Mesa 6.5.3 s3v client and the ciukigl-s3v.dll module (opengl32 family 20, staged in the image) run on the host models only: no board has executed any of it and rasterization is not modelled; round 21: glClear of the back and depth planes is the 2D Rectangle Fill of DB019-B 15.4.4 (a D5 verifier grammar for the client's own planes, the driver's hardware branch with CiukiOS corrections), a window of a 15/16-bit desktop reaches the module through opengl32's window branch, also in a process whose first context is a window, and the module runs through the production WGL front end on the host model, which found and fixed a defect (the context re-bound before every call) the module test had not (docs/design/gpu-historical-ports.md Rounds 18-22; round 22: the frontend over the real retained owner and a register-level, DMA-executing chip model found and fixed the DRI1 hardware lock, the context lifetime, the completion of sent buffers, the pins between requests and the stuck-engine error)",
          "absent", D3D_NONE),
      source=T(V + "s3virge/driver.c", "matches"), upstream="xf86-video-s3virge 1.10.4",
      notes="Exact-chip items for the 5631 ViRGE 3D grammar (S3 databook DB019-B, Aug 1996; no board has run it): "
            "(1) with texture wrapping off a texel outside the 2^s square of level 0 is read from the border colour register "
            "(15.4.8, Lighting) and with wrapping on the texture repeats, so every texel read stays inside TEX_BASE + the chain; the chain of a "
            "mipmapped filter mode (M1TPP..M8TPP) is bounded as 2^(s+1) rows of SOURCE STRIDE bytes (Mesa's s3vSetTexImages stacks "
            "the levels at one pitch; the databook does not give the chain layout, one row more covers the neighbour texel of the last "
            "level) and a flat filter (1TPP, 4TPP) as 2^s rows; (2) Z is 16 bits per pixel at Z_BASE with Z_STRIDE equal to the "
            "colour stride at 16 bpp; MUX buffering (z in the colour words) is refused; (3) round 19: 3D lines (3D COMMAND 1000, registers "
            "0xb144..0xb17c) are admitted, a point is a line of one scanline (the databook has no point command; Mesa 6.5.3's s3v_point is "
            "empty), each scanline's X is XSTART + XDELTA * row in S11.20 and may leave the surface by two pixels (the half-pixel extension of "
            "an X-major line) because the clip registers, which the verifier binds to the surface or the window box, are what the chip "
            "applies to every pixel it writes; the 3D-line register block 0xb0d4 is the alias of the triangle block 0xb4d4 (Table 19-1) and "
            "its 0xb154/0xb160/0xb164/0xb168 are assumed unused; YU/YV video textures stay refused; (3b) round 19, windowed clients: the "
            "clip registers are relative to DEST_BASE (19.4), a windowed client's DEST_BASE is its window's corner pixel on the screen plane, "
            "and every rectangle a client programs there has to lie inside ONE of the desktop's boxes (DRI1 clients repeat a command per "
            "box); the same stream under a kernel-side per-box copy is a swap the chip is never asked to do for 3D; (4) 3D is 16 bpp, at "
            "most 1024 wide, on 2 or 4 MiB boards, full screen or windowed; (5) the page holding the 1 KiB hardware cursor is never lent to 3D; (6) reads outside the pinned heap "
            "for out-of-range U/V with wrapping off are assumed impossible as the databook says, not measured on silicon; (7) round 20: the "
            "kernel's CPU view of the off-screen planes needs a write-combined or uniformly uncached alias of the BAR (refused otherwise, as the Riva 128's), "
            "the 5:5:5 (XRGB1555) colour words of the 3D engine match the mode the display driver runs, a windowed request shares the engine with the "
            "desktop's 2D accelerator and hands it back after every request (upstream 2D state restore), the kernel swap is one BitBLT per visible box "
            "whose source rows are the back plane's at the window origin, and the ViRGE's 2D rectangle fill was not used for glClear in round 20; (8) round 21: the 2D Rectangle Fill (DB019-B 15.4.4 and 19.4) clears the client's back and depth planes: ROP 0xF0 with the pattern 'forced to a 1' is assumed to write the pattern foreground colour (bits 15-0 at 16 bits per pixel) over the rectangle at RDEST_XY cut by the inclusive hardware clip (HC, bit 1; width field W-1, height field H), the packet is the driver's own (SRC_BASE 0, the source XY 0) and leaves the 3D state registers 0xb4d4.. alone, a colour-masked clear stays on the CPU (round 27: a scissored clear is the same fill, note 12), and round 22: the screen plane of a single-buffered lease context is cleared by the same fill (the front branch of the clip state programs RWIDTH W-1, RHEIGHT H and the window corner as RDEST_XY); (9) round 21: a window of the 15/16-bit desktop is an opengl32 window-branch client for this family: the kernel's windowed QUERY and OPEN, the module's windowed session and the kernel swap per desktop box run at the desktop's own 5:5:5 depth, as the Windows 98 ViRGE drivers drew windows at the desktop depth; (10) round 22: the command DMA protocol of the original module (0x8590 base | size code 2, 0x8594 write pointer with the UPDATE bit 16, 0x8598 read pointer, 0x859C enable, 0x850C reset pulse, CR66 bit 1; a transfer fetched from system memory when the engine gets to it, executed packet by packet; 2D rectangle fill and BitBLT at 0xa50c, the Gouraud triangle at 0xb57c, the 3D line at 0xb17c) is what a register-level chip model of the databook does on the host over the REAL retained owner (tests/host/s3v_retained_test.c); the exact fetch timing, FIFO depth, edge pixel rules and the idle status bits (0x8504 bit 13, 0x850C bit 9) are unverified on silicon; a desktop exposure repaint skips a back plane the client has begun to overwrite; (11) round 26: the edge rule of the original client (Mesa 6.5.3 s3v_tritmp.h SET_VERT/SET_LINE_VERT: y = drawable height - win.y, x = win.x * 2^20; HW_CLIP_ON always, CLIP_L_R/CLIP_T_B bound to the drawable) is admitted: a triangle or line edge at x = width and a Y START of height, one column and one row past the surface, are left to the inclusive hardware clip (DB019-B 19.4 CLIP_L_R/CLIP_T_B, effective with CMD_SET HC, which every admitted stream sets, the state block's clip registers verified as the surface, the window box or a rectangle of the client's plane); that the chip computes no address and writes no pixel for the clipped column/row is unverified on silicon; and an x1r5g5b5 frame shown on the 5:6:5 desktop is converted by the CPU from the back plane inside the kernel's swap (pixman's rule; the 2D BitBLT has no format conversion), whose timing on the board is unmeasured; front-buffer 3D drawing on a 5:6:5 screen is not converted (the 3D engine writes ZRGB1555 only); (12) round 27: a scissored glClear is the 2D Rectangle Fill with CLIP_L_R/CLIP_T_B set to the scissor box (the box the original s3vDDClear computed and left unused), assumed to cut the fill as it cuts triangles (HC), and glDrawBuffer(GL_FRONT) of a double-buffered lease context moves DEST_BASE, the clip and the fill to the screen plane (the plane the original s3vDDSetDrawBuffer recorded in drawOffset); both are unverified on silicon; (13) round 28: a stream holding a whole state block and no primitive (the original s3vStartPrimitive writes the state block before the triangle function, which may drop every triangle after it) is admitted and assumed to draw nothing, because the verified CMD_SET has autoexecute on (DB019-B 15.4.3: the command runs only when the highest register of its type is written), and a triangle whose setup would make a span end before its start on some row (the L/R bit of DB019-B p. 15-23, 3D triangle drawing, is defined only by the side of the 02 edge) is dropped by the client and refused by the verifier, so what the engine does with such a span is never exercised; both are unverified on silicon.",
      ids=[I("5333", "5631", "ViRGE"), I("5333", "883d", "ViRGE/VX"), I("5333", "8a01", "ViRGE/DX-GX"),
           I("5333", "8a10", "ViRGE/GX2"), I("5333", "8c01", "ViRGE/MX"), I("5333", "8c03", "ViRGE/MX+"),
           I("5333", "8904", "Trio3D"), I("5333", "8a13", "Trio3D/2X")]),
    F("display.s3.trio64", "display", "S3 Trio64 / Trio64V+ / Trio64V2", "s3trio64",
      gpu("partial", "native Trio64 engine on an eligible VBE mode; no whole DDX (fx-cxhwmatrix: base-display regression row)",
          "not-applicable", "no 3D engine (Round 2 lead decision 2026-11-25)",
          "not-applicable", D3D_NONE),
      source=T(V + "s3trio64/engine.c", "matches"),
      ids=[I("5333", "8811", "Trio32/64/64V+"), I("5333", "8814", "Trio64UV+"), I("5333", "8901", "Trio64V2/DX-GX")]),
    # ---------------- display: ATI
    F("display.ati.mach64-2d", "display", "ATI Mach64 GX / CX / CT / ET / VT / VT3 / VT4", "mach64",
      gpu("implemented", "whole xf86-video-mach64 6.9.7 DDX (docs/design/mach64-ddx-port.md)",
          "not-applicable", "no 3D engine (lead decision 2026-11-25: early Mach64 GX/CX/VT get no 3D)",
          "not-applicable", "no 3D engine"),
      source=MACH64, upstream="xf86-video-mach64 6.9.7",
      ids=[I("1002", "4758", "Mach64 GX"), I("1002", "4358", "Mach64 CX"), I("1002", "4354", "Mach64 CT"),
           I("1002", "4554", "Mach64 ET"), I("1002", "5654", "Mach64 VT"), I("1002", "5655", "Mach64 VT3"),
           I("1002", "5656", "Mach64 VT4")]),
    F("display.ati.rage-early", "display", "ATI 3D Rage / Rage II / Rage II+DVD / Rage IIC / Rage LT", "mach64",
      gpu("implemented", "whole xf86-video-mach64 6.9.7 DDX",
          "absent", "3D engine present, but upstream DRI starts at the 3D Rage Pro (xf86-video-mach64 atiscreen.c:401-407); source-archaeology lane",
          "absent", D3D_NONE),
      source=MACH64, upstream="xf86-video-mach64 6.9.7",
      ids=[I("1002", "4754", "3D Rage I/II (GT)"), I("1002", "4755", "3D Rage II+DVD"), I("1002", "4756", "3D Rage IIC"),
           I("1002", "4757", "3D Rage IIC AGP"), I("1002", "4759", "3D Rage IIC"), I("1002", "475a", "3D Rage IIC AGP"),
           I("1002", "4c47", "3D Rage LT")]),
    F("display.ati.rage-pro", "display", "ATI 3D Rage Pro / Rage LT Pro / Rage XL-XC / Rage Mobility", "mach64",
      gpu("implemented", "whole xf86-video-mach64 6.9.7 DDX, firmware scanout kept, LCD stretch",
          "partial", "complete Mesa 7.11.2 mach64 + drm.git libdrm-2.4.14 mach64 in MMIO pseudo-DMA mode; IRQ/bus-master DMA not admitted (docs/validation/fx-mesamach64.md)",
          "partial", D3D_SHARED),
      source=MACH64, upstream="M7 mach64/, drm.git ac71f0849928 shared-core/mach64_*, xf86-video-mach64 6.9.7",
      ids=[I("1002", "4742", "3D Rage Pro AGP 2x (GB)"), I("1002", "4744", "3D Rage Pro AGP 1x (GD)"),
           I("1002", "4749", "3D Rage Pro (GI)"), I("1002", "4750", "3D Rage Pro PCI (GP)"), I("1002", "4751", "3D Rage Pro (GQ)"),
           I("1002", "4c42", "Rage LT Pro AGP 2x"), I("1002", "4c44", "Rage LT Pro AGP 1x"), I("1002", "4c49", "Rage LT Pro"),
           I("1002", "4c50", "Rage LT Pro PCI"), I("1002", "4c51", "Rage LT Pro"), I("1002", "474c", "Rage XC"),
           I("1002", "474d", "Rage XL AGP"), I("1002", "474e", "Rage XC AGP"), I("1002", "474f", "Rage XC"),
           I("1002", "4752", "Rage XL"), I("1002", "4753", "Rage XC"), I("1002", "4c4d", "Rage Mobility P/M AGP 2x"),
           I("1002", "4c4e", "Rage Mobility L AGP 2x"), I("1002", "4c52", "Rage Mobility P/M"),
           I("1002", "4c53", "Rage Mobility L")]),
    F("display.ati.rage128", "display", "ATI Rage 128 / Rage 128 Pro / Rage Mobility 128", "rage128",
      gpu("partial", "native donor-based 2D; whole xf86-video-r128 DDX not ported",
          "partial", "complete Mesa 7.11.2 r128 + Linux CCE/verifier/private PCI GART; AGP, IRQ/vblank, raw DMA and flips excluded (docs/validation/fx-mesar128.md)",
          "partial", D3D_SHARED),
      source=T(V + "rage128/driver.c", "matches"), vendor="1002", select=["0000-ffff"],
      upstream="M7 r128/, Linux v6.1.100 drivers/gpu/drm/r128"),
    F("display.ati.radeon-r100", "display", "ATI Radeon R100 / RV100 / RV200 (Radeon 7xxx, Mobility M6/M7)", "radeon2d",
      gpu("partial", "ATI 6.14.6 KMS/EXA on Linux 6.1.100 host-tested for R100/RV100/RV200, including production takeover selection, freeze/thaw and firmware handback; native fallback retained; full-family admission remains incomplete (docs/design/f7-family-radeon-r300.md, fx-radeonops Round 2 continuation)",
          "partial", "complete Mesa 7.11.2 radeon GEM/CS with Linux 6.1.100 KMS; classic capability queries, 32-bit raw-tiled WGL/reset/resize and original RGB565/Z16/Z24/S8 span readback host-tested; canonical clipping/strip cases, shared span-scissor correction and single-level texture sampling/combining including the GEM TFACTOR emission fix host-tested; whole upstream move/sync and benchmark paths with cleanup/fault fixtures host-tested; full raster precision/state, IGP and later admission rows incomplete; Linux v4.4 DRI1 fallback retained (docs/design/mesa-drm-port.md)",
          "partial", D3D_SHARED),
      source=RADEON, groups={"R100": "R100/RV100/RV200"}, vendor="1002",
      upstream="M7 radeon/, Linux 6.1.100 radeon KMS; v4.4 DRI1 fallback"),
    F("display.ati.radeon-r200", "display", "ATI Radeon R200 / RV250 / RV280 (Radeon 8500-9200, Mobility M9)", "radeon2d",
      gpu("partial", "ATI 6.14.6 KMS/EXA on Linux 6.1.100 host-tested for R200/RV250/RV280, including production takeover selection, freeze/thaw and firmware handback; native fallback retained; full-family admission remains incomplete (docs/design/f7-family-radeon-r300.md, fx-radeonops Round 2 continuation)",
          "partial", "complete Mesa 7.11.2 r200 GEM/CS with Linux 6.1.100 KMS; classic capability queries, 32-bit raw-tiled WGL/reset/resize and original RGB565/Z16/Z24/S8 span readback host-tested; canonical clipping/strip cases, shared span-scissor correction and single-level texture sampling/combining including TCL coordinate passthrough host-tested; whole upstream move/sync and benchmark paths with cleanup/fault fixtures host-tested; full raster precision/state, IGP and later admission rows incomplete; Linux v4.4 DRI1 fallback retained (docs/design/mesa-drm-port.md)",
          "partial", D3D_SHARED),
      source=RADEON, groups={"R200": "R200/RV250/RV280"}, vendor="1002",
      upstream="M7 r200/, Linux 6.1.100 radeon KMS; v4.4 DRI1 fallback"),
    F("display.ati.radeon-r300", "display", "ATI Radeon R300 / R350 / RV350 / RV380 (Radeon 9500-9800, X300-X600)", "radeon2d",
      gpu("partial", "complete xf86-video-ati 6.14.6 KMS/EXA composition on unified xddx; whole-VRAM Linux 6.1.100 KMS provider and native scanout worker, all 44 frozen R3xx primaries nominated; independent KMS nomination after read-only native layout refusal; 45 R300/R4xx synthetic-board lifecycle fixtures; full output/OEM and family admission obligations remain (docs/design/f7-family-radeon-r300.md, fx-radeonops)",
          "partial", "Mesa 21.3.9 Gallium r300 + Linux 6.1.100 KMS/TTM/GEM; authenticated DRI2 GPU copy for fullscreen/windowed present and kept-client buffer invalidation, host component evidence; whole upstream move/sync and benchmark paths with cleanup/fault fixtures host-tested; native guest/CPU fallback where takeover fails (docs/design/f7-family-radeon-r300.md)",
          "partial", D3D_SHARED),
      source=RADEON, groups={"R300": "R300 class"}, vendor="1002", upstream="Mesa 21.3.9 r300, Linux v6.1.100 radeon KMS"),
    F("display.ati.radeon-r4xx", "display", "ATI Radeon R420 / R423 / R430 (X800 family)", "radeon2d",
      gpu("partial", "same complete ATI 6.14.6 KMS/EXA and Linux 6.1.100 provider/worker as R300; all 49 frozen R4xx primaries nominated; independent KMS nomination after read-only native layout refusal; connected synthetic R420/R423/RV410 lifecycle fixtures, full output/OEM admission still open (docs/design/f7-family-radeon-r300.md, fx-radeonops)",
          "partial", "same Gallium r300/KMS DRI2 fullscreen/windowed GPU-copy route and host-evidence limits as R300; whole upstream move/sync and benchmark paths with cleanup fixtures host-tested; master family decoded by the module, later IDs retained beyond baseline",
          "partial", D3D_SHARED),
      source=RADEON, groups={"R4XX": "R4xx"}, vendor="1002", upstream="Mesa 21.3.9 r300, Linux v6.1.100 radeon KMS"),
    F("display.ati.radeon-igp", "display", "ATI Radeon IGP RS100 / RS200 / RS300 (IGP 320/340/345, 7000 IGP, 9000/9100 IGP)", "radeon2d",
      gpu("partial", "Linux 6.1.100 radeon KMS provider only (native 2D refused read-only, KMS nominated): the NB_TOM stolen range is proved by the shared linuxdrm E820 rule before the bind, ati-agp 6.1.100 serves the host-bridge GART; host-tested on RS100/RS200/RS300 models with matching and non-matching E820 maps; RS400/RS480 and later IGPs not admitted (docs/design/f7-family-radeon-r300.md, fx-radeonops row 4)",
          "partial", "same Mesa 7.11.2 radeon (RS100/RS200) and r200 (RS300) GEM/CS paths as the R100/R200 families over the IGP KMS provider; the upstream chip tables admit these IDs; IGP-specific GL behaviour is not host-tested (docs/design/mesa-drm-port.md)",
          "partial", D3D_SHARED),
      source=RADEON, groups={"IGP": "RS100/RS200/RS300 IGP"}, vendor="1002",
      upstream="M7 radeon/ and r200/, Linux 6.1.100 radeon KMS, Linux 6.1.100 ati-agp"),
    # ---------------- display: NVIDIA
    F("display.nvidia.riva128", "display", "NVIDIA/SGS-Thomson RIVA 128 (NV03)", "riva128",
      gpu("partial", "independent native PIO owner derived from X.Org nv",
          "absent", "R3D_UNQUALIFIED; whole Utah-GLX NV03 (Debian cvs-20010702, Mesa 3.2 core) built for host, native SDK and PE; RIVA128.CKM carries the D5 verifier/executor, the retained 3D session (depth 15 only, copied streams, idle/revoke/2D hand-back) and its DRM frontend (render3d backend, private DRM id 16, display-lease authentication, copied SUBMIT/IDLE, bounded UPLOAD/READ through the kernel's own view of the leased VRAM); the Utah client library keeps a RAM shadow coherent through those requests; chip model is CiukiOS-written; round 17: ciukigl-riva128.dll (Utah-GLX NV03 behind opengl32's module selection, family 16, a module-private XFree86 3.3 server emulation for WGL, a 5-5-5 lease admitted for this family only) builds as a PE image and renders a hardware frame through the production WGL front end on the host model; round 18: staged in the image as C:\\WINDOWS\\SYSTEM\\CIUKIGL-RIVA128.DLL (scripts/win32/glmodules.py), follows a new lease after a revoke (new kernel session, texture heap replayed, 3D state reloaded); round 19: windowed kernel session (clip authority, kernel-composed present_window, 2D hand-back per request); round 20: windowed double-buffered module contexts (cm_device_window_present 1, the kernel composes per box with the window origin, state replay at the head of every stream after the 2D hand-back); round 21: reached from a 15/16-bit desktop (opengl32's window branch) and from a process whose first context is a window (a metadata QUERY names family 16, the 16-bit request is tried as a plain OPEN and then as the windowed one), a single-buffered window context gives its region back; no exact-chip evidence (docs/design/gpu-historical-ports.md Rounds 16-18)",
          "absent", D3D_NONE),
      source=T(V + "riva128/driver.c", "matches"), ids=[I("12d2", "0018", "RIVA 128/128ZX")],
      notes="Exact-chip items for the Riva 128 3D grammar (no NVIDIA register documentation exists; envytools' NV3 3D page is a stub): "
            "(1) a triangle draw is a vertex write whose index bits 11:4 are set; (2) the texture Control/Filter/FogColor/AlphaTest "
            "words carry no addresses; (3) texture coordinates wrap/clamp inside the declared size; (4) the clip at stream start is the "
            "widest; (5) the NV3 3D pixel format is depth 15 (5-5-5) as the XFree86 nv driver runs the chip, with Utah's ARGB4444/RGB565 "
            "texture formats unchanged; (6) the kernel's CPU view of the leased VRAM (texture and plane transfers) is one write-combined "
            "alias when the framebuffer range covers it, else one uncached alias when no mixed-type alias exists, else the session is "
            "refused; whether the chip's PCI bus mastering and posted writes need a read-back barrier after UPLOAD before the next "
            "stream is unverified on silicon (the owner proves idle before every stream); (7) opengl32 refuses a XRGB1555 lease for "
            "every family with RGB565 16-bit buffers and lifts that refusal only when the kernel's QUERY names family 16, the Riva 128, "
            "whose session admits no other 16-bit mode (a 5:5:5 scanout of the NV03 front plane is unverified on silicon); (8) round 19: "
            "the kernel offers a windowed session (a window drawable's OPEN that asks for it: the desktop's boxes reach the verifier, "
            "which refuses any screen-plane write outside them, the swap is a kernel-composed copy of the back plane through the "
            "clip into each box, the 2D objects go back to the desktop after every request and the desktop's own 2D operations no "
            "longer end the session); the module draws windowed contexts (round 20 double-buffered; round 22 single-buffered too and glDrawBuffer(GL_FRONT): a window's front buffer is its picture, the back plane the kernel copies into the boxes, never the screen plane, and a desktop exposure repaint skips a frame the client has begun to overwrite, its own swap follows) and the "
            "engine sharing with the desktop's 2D accelerator (objects re-armed after each request) is unverified on silicon; (9) after a revoke the next lease starts "
            "a new kernel session from the 2D hand-back state; the client replays the whole texture heap from its RAM shadow and "
            "the driver reloads its cached 3D state (render surfaces, triangle object, pixel sync); the planes are the new "
            "session's and the program redraws: unverified on silicon, together with whether the chip keeps any texture state "
            "across the hand-back; (10) round 28: a texture level one texel wide (the last level of a mipmap chain, or a 1x1 "
            "texture) is uploaded as the original loader writes it, two texels per 32-bit word, with the second half now a copy of "
            "the first instead of a read past the image; that the chip samples only the low half of such a row is unverified on "
            "silicon."),
    F("display.nvidia.nv04", "display", "NVIDIA RIVA TNT / TNT2 / Vanta / Aladdin TNT2 (NV04/NV05)", "nv2d",
      gpu("partial", "complete nouveau 1.0.1 DDX on the retained v3.3 native KMS device: EXA fill/copy/sync, original KMS cursor and actual-front publication; stable movable GEM CPU views and original Render rotation with retained PM host-tested; v3.3 vblank/MSC/event waits and the client swap interval host-tested (fx-gpunv), nForce/nForce2 UMA by E820/top-of-memory proof host-tested, Aladdin TNT2 UMA declined (no upstream size reading); native multihead/rotated publication and whole-family services incomplete",
          "partial", "complete Mesa 7.11.2 nouveau_vieux + libdrm 2.4.33; Linux v3.3 3D/TTM/GEM plus VBIOS/clock/GPIO/I2C and NV04-NV2x PM; bounded ROM-copy/destructive-memory lease interfaces, rasterizing triangle model, automatic native/PE disposable-context bootstrap and software fallback host-tested; Mesa sub-owner unload hooks; client-bound kernel provisional admission, presentation gate and durable session/boot refusal host-tested; v3.3 AGP/TTM bridge with production requester binding and freeable acquired-aperture WC/UC mappings, sticky free/release errors and coherent rendered-AGP/hang/bus fixtures; shared requester-bound PCI ROM assignment in parent bridge windows, bound-primary VGA shadow and exact decoder restoration/quarantine; shared exclusive whole-BAR BIOS aperture service and serialized v3.3 IRQ personality through DRI1 with synchronous detach and K2 reference scanning; NVIDIA.CKM v3.3 packaging, versioned AGP service imports, declared 3D attempt and private unload/quarantine proof implemented; 93-unit v3.3 port builds original NV04-NV2x display/output, MXM and KMS object/mode/EDID helpers with LVDS ACPI _DDC EDID and lid services, with real-IRQ vblank and copy-checked event lifetime regressions; original CH7006/SIL164 encoders and device-scoped I2C binding plus explicit KMS allocation/unwind patches implemented; private native scanout BO/mode/flip/verified-restore transactions with original legacy/explicit DCB routing and allocation/fault fixtures; built native display provider with a distinct quiesced BAR0 grant, deferred post-BIOS heap/tail acquisition, atomic retained heap partition and alias-free fbdev publication/reacquisition; advertised native provider shares a retained KMS device/server with fresh drained GL drawables, client-bound admission and native presenter/stop; actual display/fbdev different- and same-layout console-return fixtures, native rendered reuse and held IRQ retries implemented; ordinary-render pre-claim console adoption with stale-grant refusal, native packed DOS leases and retained console sleep/resume implemented; bound PCI config/capability/header-control save/verified restore and D0/D3 services implemented with inaccessible-device I/O containment; whole original external I2C monitoring drivers, device-bound read-only PM/sensor attributes, cache-error rollback, and versioned existing-platform power/backlight snapshots with original synchronous PM notifier implemented; original retained-device PCI PM with bounded BO backups, complete CPU-alias/BAR1 retirement, retained requester AGP, drained IRQ, exclusive resume POST, fresh heap authority and fresh console/client generations implemented; all ten chip models pass retained cycles and transition faults, with fresh Mesa PCI/AGP rendering after resume (docs/validation/fx-nvvieux.md); trusted v3.3 display-file transport with original authentication/KMS, retained GEM/pin/TTM views, and complete nouveau 1.0.1 DDX KMS/EXA/DRI2/VT host composition implemented on ten direct and ten synthetic bridge models; production DDX front publication with exact GEM/pin/registry-view lifetimes, borrowed Mesa GL, native DOS/console return and retained PCI/AGP PM integration implemented; exact permanent-channel admission oracle and front/master withdrawal exclusion host-tested; complete original DRM/DDX/Mesa GPU composition and separate production display/fbdev/presenter fixtures pass on the ten discrete models; WGL_EXT_swap_control on the v3.3 vblank wait host-tested; a hang follows upstream (no channel recovery before NV50: the client gets the error, the device stays retained and quarantined); remaining DDX/platform services and whole-family admission remain incomplete (docs/validation/fx-nvops.md)",
          "partial", "Wine 9.0 WineD3D over this family's GL provider (docs/design/wine9-direct3d-port.md); per-family caps and client evidence pending"),
      source=NV2D, vendor="10de", select=["0020-002f", "00a0"], upstream="M7 nouveau/, Linux v3.3 drivers/gpu/drm/nouveau"),
    F("display.nvidia.nv1x-nv2x", "display", "NVIDIA GeForce 256 / 2 / 4 MX / nForce IGP (NV1x), GeForce3 / 4 Ti (NV2x)", "nv2d",
      gpu("partial", "complete nouveau 1.0.1 DDX on the retained v3.3 native KMS device: EXA fill/copy/sync, original KMS cursor and actual-front publication; stable movable GEM CPU views and original Render rotation with retained PM host-tested; v3.3 vblank/MSC/event waits and the client swap interval host-tested (fx-gpunv), nForce/nForce2 UMA by E820/top-of-memory proof host-tested, Aladdin TNT2 UMA declined (no upstream size reading); native multihead/rotated publication and whole-family services incomplete",
          "partial", "same nouveau_vieux client and v3.3 VBIOS/clock/GPIO/I2C/PM extension; rasterizing triangle model, automatic native/PE disposable-context bootstrap/software fallback and Mesa sub-owner unload hooks, ROM-copy/destructive-memory lease interfaces; v3.3 AGP/TTM bridge with production requester/aperture binding, sticky cleanup-error containment and coherent rendered-AGP/hang/bus fixtures; shared requester-bound PCI ROM assignment in parent bridge windows, bound-primary VGA shadow and exact decoder restoration/quarantine; shared exclusive whole-BAR BIOS aperture service and serialized v3.3 IRQ personality through DRI1 with synchronous detach and K2 reference scanning; NVIDIA.CKM v3.3 packaging, versioned AGP service imports, declared 3D attempt and private unload/quarantine proof implemented; 93-unit v3.3 port builds original NV04-NV2x display/output, MXM and KMS object/mode/EDID helpers with LVDS ACPI _DDC EDID and lid services, with real-IRQ vblank and copy-checked event lifetime regressions; original CH7006/SIL164 encoders and device-scoped I2C binding plus explicit KMS allocation/unwind patches implemented; private native scanout BO/mode/flip/verified-restore transactions with original legacy/explicit DCB routing and allocation/fault fixtures; built native display provider with a distinct quiesced BAR0 grant, deferred post-BIOS heap/tail acquisition, atomic retained heap partition and alias-free fbdev publication/reacquisition; advertised native provider shares a retained KMS device/server with fresh drained GL drawables, client-bound admission and native presenter/stop; actual display/fbdev different- and same-layout console-return fixtures, native rendered reuse and held IRQ retries implemented; ordinary-render pre-claim console adoption with stale-grant refusal, native packed DOS leases and retained console sleep/resume implemented; bound PCI config/capability/header-control save/verified restore and D0/D3 services implemented with inaccessible-device I/O containment; whole original external I2C monitoring drivers, device-bound read-only PM/sensor attributes, cache-error rollback, and versioned existing-platform power/backlight snapshots with original synchronous PM notifier implemented; original retained-device PCI PM with bounded BO backups, complete CPU-alias/BAR1 retirement, retained requester AGP, drained IRQ, exclusive resume POST, fresh heap authority and fresh console/client generations implemented; all ten chip models pass retained cycles and transition faults, with fresh Mesa PCI/AGP rendering after resume; client-bound provisional admission, presentation gate and durable session/boot refusal host-tested (docs/validation/fx-nvvieux.md); trusted v3.3 display-file transport with original authentication/KMS, retained GEM/pin/TTM views, and complete nouveau 1.0.1 DDX KMS/EXA/DRI2/VT host composition implemented on ten direct and ten synthetic bridge models; production DDX front publication with exact GEM/pin/registry-view lifetimes, borrowed Mesa GL, native DOS/console return and retained PCI/AGP PM integration implemented; exact permanent-channel admission oracle and front/master withdrawal exclusion host-tested; complete original DRM/DDX/Mesa GPU composition and separate production display/fbdev/presenter fixtures pass on the ten discrete models; WGL_EXT_swap_control on the v3.3 vblank wait host-tested; a hang follows upstream (no channel recovery before NV50: the client gets the error, the device stays retained and quarantined); remaining DDX/platform services and whole-family admission remain incomplete (docs/validation/fx-nvops.md)",
          "partial", "Wine 9.0 WineD3D over this family's GL provider (docs/design/wine9-direct3d-port.md); per-family caps and client evidence pending"),
      source=NV2D, vendor="10de", select=["0100-0103", "0110-0113", "0150-0153", "0170-018f", "01a0", "01f0", "0200-0203", "0250-028f"],
      upstream="M7 nouveau/, Linux v3.3 drivers/gpu/drm/nouveau"),
    F("display.nvidia.nv3x-nv4x", "display", "NVIDIA GeForce FX (NV3x), GeForce 6 (NV4x), C51 IGP", "nv2d",
      gpu("partial", NV30_DDX_RUNTIME,
          "partial", NV30_GL + "; C51 UMA ownership by E820 proof host-tested, hardware evidence pending",
          "partial", NV30_D3D),
      source=NV2D, vendor="10de", select=["0300-034f", "0040-004f", "00c0-00cf", "0140-014f", "0160-016f", "0210-024f"],
      upstream="Mesa 21.3.9 nv30, Linux v6.1.100 nouveau"),
    # fx-nv30 round 5 (owner decision 2026-11-25: every graphics-card family): GeForce 7 and the
    # nForce IGPs of xf86-video-nv's NVKnownChipsets join nv2d (f7-family-nvidia-nv30.md 17.5)
    F("display.nvidia.g7x", "display", "NVIDIA GeForce 7 (G70, G71, G72, G73; desktop, Go and Quadro)", "nv2d",
      gpu("partial", NV30_DDX_RUNTIME,
          "partial", NV30_GL,
          "partial", NV30_D3D),
      source=NV2D, vendor="10de", select=["0090-009f", "01d0-01df", "0290-029f", "0390-039f"],
      upstream="Mesa 21.3.9 nv30, Linux v6.1.100 nouveau"),
    F("display.nvidia.nforce-igp-nv4x", "display", "NVIDIA nForce IGP C61, MCP67/68 (GeForce 6100/6150SE, 7025/7050/7150M)", "nv2d",
      gpu("partial", NV30_DDX_RUNTIME + "; UMA owned only through the shared stolen-memory rule (display_stolen_memory: E820 top of memory, memory manager, PCI BAR, boot registry claim; size from PFB 0x10020c as Linux v6.1.100 ramnv44.c), hardware evidence pending (f7-family-nvidia-nv30.md 32.2, 34.1)",
          "absent", "no IGP 3D path host-tested; Mesa 21.3.9 gives NV68 no 3D class",
          "absent", D3D_NONE),
      source=NV2D, vendor="10de", select=["03d0-03df", "0530-053f"]),
    F("display.nvidia.pcx-bridged", "display", "NVIDIA PCI Express/AGP bridged boards (00f1-00ff, 02e0-02e4; architecture read from BAR0+1800)", "nv2d",
      gpu("partial", "whole xf86-video-nouveau 1.0.1 DDX selected by the resolved GPU; PCX NV34/NV35/NV36/NV40 and reverse AGP-HSI NV43 original-module KMS/EXA/Xv/DRI2/VT/teardown host models, separate platform RAMIN/PCI identity/handback fixtures; v3.3 verified GPU/PCI identity split and ten synthetic older-bridge original-DDX KMS/EXA/DRI2/VT models implemented; production v3.3 front/PM integration remains incomplete (docs/validation/fx-nvops.md)",
          "runtime", "architecture is resolved at run time from BAR0+1800; never inferred from a PCX PCI ID; the underlying GPU selects original instance memory/MMU and Mesa shader class; whole-family admission remains incomplete (docs/validation/fx-nvops.md)",
          "runtime", "follows the detected architecture; no architecture in manifest means unresolved"),
      source=NV2D, vendor="10de", select=["00f0-00ff", "02e0-02ef"]),
    # ---------------- display: 3dfx
    F("display.3dfx.banshee", "display", "3dfx Voodoo Banshee / Velocity", "tdfx",
      gpu("implemented", "whole xf86-video-tdfx 1.5.0 DDX (docs/validation/fx-gap61-tdfxddx.md)",
          "implemented", "complete Mesa 7.11.2 tdfx + Glide3x h5 + Linux tdfx module through the tdfx 3D owner lifecycle (fx-tdfxold): "
          "0003 Banshee as a one-TMU H3 chip (no TMU1 page), 0004 as Glide's two-TMU SST_DEVICE_ID_H4 with identity-only "
          "Glide/Mesa hunks (docs/validation/fx-tdfxold.md); presenter-serialized OPEN and finite FIFO waits with retained "
          "ownership on timeout/dead MMIO (docs/validation/fx-tdfxops.md)",
          "partial", D3D_SHARED),
      source=TDFX, ids=[I("121a", "0003", "Voodoo Banshee"), I("121a", "0004", "Velocity 100/200")],
      upstream="M7 tdfx/, Glide3x h5, Linux v6.2 drivers/gpu/drm/tdfx",
      notes="Retail Velocity 100/200 boards also report 121a:0005 with subsystems 121a:004b/004c (pci.ids): Voodoo3 "
            "silicon, both TMUs used as by Glide/Mesa on Linux (the Windows driver turned the second off)."),
    # fx-tdfxold: the 3D-only pass-through add-in boards (no VGA/2D engine).
    F("display.3dfx.voodoo-graphics", "display", "3dfx Voodoo Graphics / Voodoo2 (3D-only pass-through add-in boards)", "voodoo",
      gpu("not-applicable", "3D-only add-in board, no 2D engine; Linux sstfb drives its framebuffer as an fbdev console, CiukiOS keeps the screen on "
          "the primary adapter (directive fx-tdfxold)",
          "implemented", "owner decision 2026-11-25 (fx-voodoo12): supported for the beta without SLI; kernel owner bound at boot (memory "
          "from Glide's detection at the first query, bring-up with Glide's clocks, delays and monitor sense at the first session, "
          "MTRR write combining without PAT) behind CIUKI_DRM_VOODOO_TOKEN; round 3: ciukigl-voodoo1/2.dll = complete Mesa 6.2.1 "
          "fxMesa over Glide3x sst1/cvg clients, verified streams, draw on the host model (\"1.2 Mesa 6.2.1\"); round 4: exact "
          "colours on the host model, the Display page's settings for OpenGL too, the two modules and glide2x/glide3x.dll (with a "
          "window copy without the relay) in C:\\WINDOWS\\SYSTEM of the image; round 5: the board shut down into pass-through "
          "after each program as Glide and the 3dfx Windows 9x driver do (nothing at APM standby), the Voodoo Graphics page "
          "through GLIDEENV.BAT as 3DFXPS.DLL, fog/trilinear/LFB pipeline; admission uses live Glide bring-up and fault containment, board reports diagnostic; "
          "fx-tdfxops continuation 11: complete original non-Linux INI parser helpers and six-operation DAC interpreter/search, "
          "actual four-client file/CFG fallback, native callback/fault/allocation/concurrency tests and PE link/nm evidence; "
          "continuation 12 connects original custom DAC detection/clock/video transactions through copied per-session requests; "
          "fx-tdfxfin also uses complete original built-in ICS/ATT/TI detection on both chips, with callback-fault and restoration tests; "
          "Part 2 ports original built-in indexed DAC/PLL/video-mode programming and selects custom-only DAC clients before detection; "
          "Part 3 ports 40 complete original per-chip rendering/idle/reset/resolution/gamma-table/relay and CVG FIFO/LFB/silicon/delay/monitor functions, "
          "with bounded checked accesses, native register-model fault sweeps and canonical no-FPU target checks; "
          "Part 4 ports 43 further complete original register/information/sizing/clock/buffer/shutdown and SLI-detection functions, "
          "preserving per-chip probes, retry/revision policy, optional INI shutdown entries and checked settling intervals; "
          "Part 5 retains 17 further complete original video/timing/gamma/runtime-PLL/Canopus functions (100 total), "
          "with private integer-only math, mutable timing isolation, nonlinear gamma and original-video access-failure fixtures; "
          "its continuation connects actual Glide2x/Glide3x scalar/RGB gamma callers to those original kernel bodies through copied values/settings; "
          "Part 6 connects raw original video callers, complete alternate timings and all 75 copied video settings, including CFG-only files, "
          "with native four-client and binding/lifetime fixtures; "
          "Part 7 retains six further original paired setup/shutdown, SST-1 PCI-owner/triple-flag functions (106 total), "
          "private owned initializer APIs and two-domain register/fault fixtures; actual CVG AllocBuffers callers now reach "
          "the original selector with copied ownership, retained verifier state and the original OPEN storage/FIFO boundary; "
          "Part 8 connects production two-board claims/mappings, original paired discovery/video/setup/shutdown, packed storage/readback and client peer-result transport; native fixtures cover clean handback, unconnected cards, second-domain reservation failures and retained slave hangs; complete i386 Glide/fxMesa sessions, alternate monitor-master selection and SST-1 triple-buffer storage remain incomplete; "
          "Part 9 connects actual paired monitor/master routing and SST-1 three-color/no-aux storage through the original selector and live init callers, "
          "including three-slot clearing, FIFO separation, original third-color read correction, actual client buffer bookkeeping and bounded display-swap completion; "
          "native original-client/register/binding fixtures cover selected-peer lifecycle, all three colors, pending swaps and retained failure; "
          "complete i386 sessions and exact arbitrary LFB store events remain incomplete",
          "partial", "fx-voodoo12 round 3: WineD3D over the board's Mesa 6.2.1 fxMesa as Direct3D's second adapter (DirectDraw "
          "non-display device, D3D8/9 adapter 1), feature level 6 (Voodoo2) / 5 (Voodoo Graphics) from the measured GL strings, "
          "legacy texture environment, backbuffer offscreen, full screen only; round 4: the 3dfx kits' DirectDraw driver GUIDs and "
          "strings (\"3dfx DirectX Driver\"/mm3dfx, \"Voodoo2 DirectX 7 Driver\"/3dfxV2); round 5: DirectDraw honours the GUID a "
          "program passes (NULL/primary, the present board's kit GUID, any other refused); runtime attempts and failures logged, board reports diagnostic"),
      source=T(V + "voodoo/driver.c", "matches"),
      ids=[I("121a", "0001", "Voodoo Graphics"), I("121a", "0002", "Voodoo2")],
      upstream="Mesa 6.2.1 src/mesa/drivers/glide, Glide3x/Glide2x sst1/cvg, Linux v6.1 sstfb.c (fx-voodoo12)"),
    F("display.3dfx.voodoo3", "display", "3dfx Voodoo3", "tdfx",
      gpu("implemented", "whole xf86-video-tdfx 1.5.0 DDX",
          "implemented", "complete Mesa 7.11.2 tdfx + Glide3x h5 + Linux tdfx module with the copied CMDFIFO verifier "
          "(docs/validation/fx-mesatdfx.md); presenter-serialized OPEN and finite FIFO waits with retained ownership on "
          "timeout/dead MMIO (docs/validation/fx-tdfxops.md)",
          "partial", D3D_SHARED),
      source=TDFX, ids=[I("121a", "0005", "Voodoo3")], upstream="M7 tdfx/, Glide3x h5, Linux v6.2 drivers/gpu/drm/tdfx"),
    F("display.3dfx.vsa100", "display", "3dfx Voodoo4 / Voodoo5 (VSA-100)", "tdfx",
      gpu("implemented", "whole xf86-video-tdfx 1.5.0 DDX; slave dies hidden from the display selector",
          "partial", "Voodoo4 0007 admitted (fx-tdfxall); production Mesa tdfx/Glide split-scanline SLI on two/four dies, "
          "original Glide slave initialization and render masks, independent claimed apertures/FIFOs, replicated textures, "
          "packed colour/depth and both fullscreen/clipped-window presentation through original gather/pack routines; "
          "host register-model and full Mesa/Glide/DRM evidence (fx-tdfxops continuation 7); "
          "boards inherited in SLI/AA still refuse to VESA; presenter-serialized OPEN and finite FIFO "
          "waits with retained ownership on timeout/dead MMIO; production per-slave decode ownership and PCI assignment rollback "
          "through original Glide mapSlavePhysical; automatic 2D reset recovery invalidates old 3D users, retires their queues/handles "
          "after a proved baseline restore and runs fresh same-mode 3D admission; original individual-chip SLI/AA readback "
          "is host-tested; production FIFO lend/reclaim and PCI assignment handback prove every discovered die and both FIFOs idle; "
          "the one/two/four-die transport coordinates independent verified streams and retains failed writers, with host fixtures; "
          "old contexts are retired, never resumed; original whole FSAA topology/jitter/control capture and independent primary/secondary "
          "sample gathering have 120 exact host cases (fx-tdfxops continuation 8); continuation 9 connects forced FSAA on one/two/four dies, "
          "owned secondary attachments, sample-preserving swap/transfers and original resolve to complete Mesa/WGL sessions; "
          "continuation 10 carries all 28 original jitter overrides through the copied configuration and corrects four-chip legacy AA "
          "to four SLI groups with two samples per chip; host original-source, actual-owner and complete Mesa/WGL fixtures cover it; "
          "explicit multisample visuals remain incomplete; "
          "verifier uses original Glide "
          "linear/tiled/compressed/multibase layout routines "
          "(docs/validation/fx-tdfxops.md)",
          "partial", D3D_SHARED),
      source=TDFX, ids=[I("121a", "0007", "Voodoo4 (VSA-100)"), I("121a", "0009", "Voodoo5 (VSA-100)")],
      upstream="M7 tdfx/, Glide3x h5, Linux v6.2 drivers/gpu/drm/tdfx"),
    # ---------------- display: Matrox
    F("display.matrox.g200", "display", "Matrox G200 (PCI/AGP)", "matrox",
      gpu("partial", "native 2D; whole xf86-video-mga DDX absent",
          "partial", "complete Mesa 7.11.2 mga + Linux WARP/DMA/private GART (docs/validation/fx-mesamga.md)",
          "partial", D3D_SHARED),
      source=MATROX, ids=[I("102b", "0520", "G200 PCI"), I("102b", "0521", "G200 AGP")],
      upstream="M7 mga/, Linux v6.1.100 drivers/gpu/drm/mga"),
    F("display.matrox.g400-g550", "display", "Matrox G400 / G450 / G550", "matrox",
      gpu("partial", "native 2D; later chips grouped behind G400 behaviour",
          "partial", "same Mesa/MGA WARP/DMA port on the upstream chip/revision table; outputs and memory checked at bring-up, live faults quarantined",
          "partial", D3D_SHARED),
      source=MATROX, ids=[I("102b", "0525", "G400", rev="00-7f"), I("102b", "0525", "G450", rev="80-ff"),
                          I("102b", "2527", "G550")],
      notes="G400 and G450 share 0525; X.Org mga treats revision 0x80 and above as G450.",
      upstream="M7 mga/, Linux v6.1.100 drivers/gpu/drm/mga"),
    # ---------------- display: Intel
    F("display.intel.i740", "display", "Intel i740", "i740",
      gpu("partial", "native LP_FIFO 2D, optional cursor",
          "partial", "R3D_UNQUALIFIED; grammar derived from Intel's PV4.0 Windows 98 driver for interoperability (docs/design/i740-3d-commands.md); fx-i740 round 3: INTEL.CKM runs verified streams from kernel batch buffers in contiguous system pages as Intel's driver does (chained 8 KiB buffers, LP_FIFO kick, store-dword fence), textures in an AGP range taken from the agpgart port (8086:7800; fx-i740 round 4: on with display3d.cfg agp=auto, VGARTD's 2x/SBA command, gfxdd32's texture budget committed 1 MiB at a time; round 5: display3d.cfg agp_rate=1x as VGARTD's Force1XRate), owner wiring with marker/presenter section/2D yield/stop and the DRM frontend (private id 19); the Mesa 6.5.3 renderer with its DRI bootstrap and CPU-span fallback is CIUKIGL-I740.DLL, which opengl32 loads for family 19; fx-i740win: window drawables too, as a windowed session of private window-sized planes whose frames the kernel copies into the window's visible boxes with the 2D blitter (one xf86-video-i740 i740_accel.c screen-to-screen packet per box from the batch buffers), on the R5G6B5 desktop (opengl32's 16-bit window families); host-model evidence only, no exact-chip evidence",
          "absent", D3D_NONE),
      source=T(V + "i740/driver.c", "matches"), ids=[I("8086", "7800", "i740 AGP"), I("8086", "00d1", "i740 PCI")],
      notes="Round 17 (2026-11-28): no public document defines the 3D instruction encoding (Intel 290617 is API level, 290618 "
            "leaves the instruction interface out of scope, the XFree86 i740 DDX defines only the 2D client 0x60000000 packet). "
            "fx-i740 round 2 (owner decision 2026-11-28, EU Directive 2009/24/EC art. 6, Law 633/1941 art. 64-quater): grammar "
            "derived by capture and disassembly of Intel's PV4.0 driver (gfxglicd/gfxgldev/gfxdd32; vendor files never committed); "
            "every captured vendor stream passes the CiukiOS verifier. fx-i740 round 3: batch-buffer execution, AGP textures, "
            "owner wiring, DRM id 19, CIUKIGL-I740.DLL (WGL). fx-i740 round 4: agp=auto|0|1 family default on, AGP command "
            "and texture budget copied from Intel's VGARTD.VXD/GFX.vxd/gfxdd32.dll. fx-i740 round 5: agp_rate=auto|1x (Force1XRate), "
            "texture memory managed as gfxgldev.dll does (eviction by GL priority then creation order, pending stream flushed, "
            "-ENOMEM from agpgart retried in written pages, software only when nothing helps), the client's AGP image sparse, "
            "register 08 identified as specular enable (colour sum on the chip) and register 13 as the LOD bias from the D3D HAL. "
            "fx-i740 round 6: GL_EXT_paletted_texture and GL_EXT_cull_vertex as in Intel's ICD string, GL_EXT_secondary_color/fog_coord/"
            "texture_lod_bias (register 13 over the HAL's -64..63 range), WineD3D card 8086:7800 with Intel's HAL blend caps, "
            "opengl32 selecting the module from one QUERY as Windows 98's opengl32 reads OpenGLDrivers, native module ciuki-i740.o. "
            "Exact-chip items (docs/design/i740-3d-commands.md): "
            "(1) the kernel's batch chain from contiguous system pages runs and stores its fence as Intel's driver's does "
            "(snooping of the batch fetch and the fence store, AGP 2x with SBA as VGARTD programs it, agp_rate=1x where a board fails at 2x); (2) PCI i740 boards (00d1): the texture memory "
            "behind the board's own PCI-to-AGP bridge (Real3D) has no agpgart driver and no public description, so their "
            "sessions run without textures (software fallback; accepted by the lead 2026-11-28 as a limit of the sources); Intel's packages support 7800 only; "
            "(3) meanings of registers 01, 02, 0B, 0C, 14, 17, 1B-1F, 20-26 (emitted at their defaults only); (4) alpha "
            "reference low bits, colour-info bit 26, texture format bit 8; (5) recovery after INST_PARSER_ERROR; (6) palette entry "
            "width beyond 16 bits; (7) the chip's own LOD estimate and interpolation precision (the host model follows the D3D "
            "convention the HAL passes through: integer pixel centres, top-left rule, register 13 as LOD bias); (8) register 13 "
            "values other than 0x70/0x78 and 8-bit index formats with fewer than 256 palette entries."),
    F("display.intel.i810", "display", "Intel i810 / i810-DC100 / i810E / i815", "i810",
      gpu("partial", "complete xf86-video-intel 2.21.15 legacy/i810 candidate host-tested on the unified xddx server; typed kernel AGP and whole-aperture GTT handover with the original DDX host-tested on shared physical pages; fbdev aperture and retained native-front publication/attachment with original 2D/cursor/DPMS, indexed/RGB555/RGB565/packed24 layouts and palette restoration host-tested on all four chips at 32/64 MiB, including attached loss/hang retention and firmware handback; with i810_dri.c the DDX is a live xorg-server 1.7.7 DRI1 master of the Linux v6.1.100 i810 DRM module, host-tested; INTEL.CKM now stages the DDX owner in place of the native descriptor, with read-only firmware DDC/monitor wiring and common activation/automatic handback; native module clients now have isolated offscreen planes and retired fullscreen, selected-plane and clipped window publication; the real Mesa provider drives private native GLX prepare/commit, rollback, bind/swap, disconnect and reconnect in the host composition; canonical link/load, normal LeakSanitizer and exact-chip operational admission remain lead gates (docs/design/intel-ddx-port.md Round 8, docs/design/i810-drm-complete.md)",
          "partial", "complete Mesa 7.11.2 i810 + Linux verifier/emitters; hardware DMA, AGP/mmap lifecycle, overlay/pageflip excluded (docs/validation/fx-mesai810.md); Mesa 7.11.2 i810 clear/swap through the Linux v6.1.100 i810 DMA module under a live X DRI1 master host-tested end to end; staged in INTEL.CKM; its live-module isolated fullscreen/selected-plane/window presentation and real native Mesa/GLX lifecycle are implemented and host-composed through the production backend/SDK device API; no canonical image or exact-chip evidence is claimed here (docs/design/i810-drm-complete.md Round 8)",
          "partial", D3D_SHARED),
      source=T(V + "intelddx/driver.c", "matches"),
      ids=[I("8086", "7121", "i810"), I("8086", "7123", "i810-DC100"), I("8086", "7125", "i810E"), I("8086", "1132", "i815")],
      upstream="M7 i810/, Linux v6.1.100 drivers/gpu/drm/i810"),
    F("display.intel.gen2", "display", "Intel i830M / i845G / i855GM / i865G", "intel2d",
      gpu("partial", "native intel2d and persistent Linux i915 KMS console with live ownership/publication checks; upstream overlay, resident GEM backing, physical/GGTT cursor and gen2 render wedge host-model tested; shared original GEM_MMAP file/VMA transport host-tested; native primary/master/map/event transport and persistent-owner seam host-tested with a model VM; shared complete Linux DMI decoder/matcher and original AOpen no-LVDS quirk host-tested; kernel lazy CPU/GTT BO mapper, fault scope and default persistent-owner installation host-tested; all five native libdrm-intel 2.4.33 BO units, shared freestanding runtime, default kernel CPU/GTT mapper scope, original relocation/exec and AUB capture host-model tested; " + INTEL_UXA_2D,
          "partial", "Mesa 7.11.2 classic i915 + Linux v6.1.100 i915; WGL full-screen, windowed and single-buffered presents through the UXA DRM master host-tested on the 855GM model (tests/host/test_intel_uxa.py); DRM admission follows functional bring-up and fault containment on the running machine (docs/design/f7-family-intel-gen2-gen3.md)",
          "partial", D3D_SHARED),
      source=T(V + "intel2d/driver.c", "gen2_matches"),
      ids=[I("8086", "3577", "i830M"), I("8086", "2562", "i845G"), I("8086", "3582", "i852GM/i855GM"), I("8086", "2572", "i865G")]),
    F("display.intel.i915g", "display", "Intel i915G / E7221 (gen3)", "intel2d",
      gpu("partial", "native intel2d and persistent Linux i915 KMS console; upstream overlay, resident GEM backing, physical cursor and same-mode gen3 reset host-model tested; failed reset follows upstream with retained CPU-console fallback; shared original GEM_MMAP file/VMA transport host-tested; native primary/master/map/event transport and persistent-owner seam host-tested with a model VM; shared complete Linux DMI decoder/matcher and original AOpen no-LVDS quirk host-tested; kernel lazy CPU/GTT BO mapper, fault scope and default persistent-owner installation host-tested; all five native libdrm-intel 2.4.33 BO units, shared freestanding runtime, default kernel CPU/GTT mapper scope, original relocation/exec and AUB capture host-model tested; " + INTEL_UXA_2D,
          "partial", "Mesa 21.3.9 Gallium i915 on 915G, Mesa 7.11.2 classic i915 on E7221; Linux v6.1.100 i915 with per-boot functional bring-up and fault containment; the Gallium client through WGL on the UXA DRM master host-tested on the 945GM model, no exact-chip evidence (docs/design/f7-family-intel-gen2-gen3.md)",
          "partial", D3D_SHARED),
      source=T(V + "intel2d/driver.c", "gen3_matches"),
      ids=[I("8086", "2582", "i915G"), I("8086", "258a", "E7221")], upstream=INTEL_GEN3_IDS),
    F("display.intel.i915gm", "display", "Intel i915GM (gen3)", "intel2d",
      gpu("partial", "native intel2d and persistent Linux i915 KMS console; upstream overlay, resident GEM backing, physical cursor and same-mode gen3 reset host-model tested; failed reset follows upstream with retained CPU-console fallback; shared original GEM_MMAP file/VMA transport host-tested; native primary/master/map/event transport and persistent-owner seam host-tested with a model VM; shared complete Linux DMI decoder/matcher and original AOpen no-LVDS quirk host-tested; kernel lazy CPU/GTT BO mapper, fault scope and default persistent-owner installation host-tested; all five native libdrm-intel 2.4.33 BO units, shared freestanding runtime, default kernel CPU/GTT mapper scope, original relocation/exec and AUB capture host-model tested; " + INTEL_UXA_2D,
          "partial", INTEL_GEN3_GL, "partial", D3D_SHARED),
      source=T(V + "intel2d/driver.c", "gen3_matches"),
      ids=[I("8086", "2592", "i915GM")], upstream=INTEL_GEN3_IDS),
    F("display.intel.i945g", "display", "Intel i945G (gen3)", "intel2d",
      gpu("partial", "native intel2d and persistent Linux i915 KMS console; upstream overlay, resident GEM backing, physical cursor and same-mode gen3 reset host-model tested; failed reset follows upstream with retained CPU-console fallback; shared original GEM_MMAP file/VMA transport host-tested; native primary/master/map/event transport and persistent-owner seam host-tested with a model VM; shared complete Linux DMI decoder/matcher and original AOpen no-LVDS quirk host-tested; kernel lazy CPU/GTT BO mapper, fault scope and default persistent-owner installation host-tested; all five native libdrm-intel 2.4.33 BO units, shared freestanding runtime, default kernel CPU/GTT mapper scope, original relocation/exec and AUB capture host-model tested; " + INTEL_UXA_2D,
          "partial", INTEL_GEN3_GL, "partial", D3D_SHARED),
      source=T(V + "intel2d/driver.c", "gen3_matches"),
      ids=[I("8086", "2772", "i945G")], upstream=INTEL_GEN3_IDS),
    F("display.intel.i945gm", "display", "Intel i945GM / i945GME (gen3)", "intel2d",
      gpu("partial", "native intel2d and persistent Linux i915 KMS console; upstream overlay, resident GEM backing, physical cursor and same-mode gen3 reset host-model tested; failed reset follows upstream with retained CPU-console fallback; shared original GEM_MMAP file/VMA transport host-tested; native primary/master/map/event transport and persistent-owner seam host-tested with a model VM; shared complete Linux DMI decoder/matcher and original AOpen no-LVDS quirk host-tested; kernel lazy CPU/GTT BO mapper, fault scope and default persistent-owner installation host-tested; all five native libdrm-intel 2.4.33 BO units, shared freestanding runtime, default kernel CPU/GTT mapper scope, original relocation/exec and AUB capture host-model tested; " + INTEL_UXA_2D,
          "partial", INTEL_GEN3_GL, "partial", D3D_SHARED),
      source=T(V + "intel2d/driver.c", "gen3_matches"),
      ids=[I("8086", "27a2", "i945GM"), I("8086", "27ae", "i945GME")], upstream=INTEL_GEN3_IDS),
    # ---------------- display: SiS, VIA, Cirrus, Trident, VMware, others
    F("display.sis.300", "display", "SiS 300 / 305 / 540 / 630 / 730", "sis300",
      gpu("partial", "native 2D from SiS/fbdev/X.Org algorithms; whole SiS DDX absent",
          "partial", "complete Mesa 7.11.2 sis + Linux allocator; AGP/queue/bump/palette not admitted; Ciuki verifier is local work (docs/validation/fx-mesasis.md)",
          "partial", D3D_SHARED),
      source=T(V + "sis/register.c", "matches300"),
      ids=[I("1039", "0300", "SiS 300/305"), I("1039", "5300", "SiS 540"), I("1039", "6300", "SiS 630/730")],
      upstream="M7 sis/, Linux v6.1.100 drivers/gpu/drm/sis"),
    F("display.sis.315", "display", "SiS 315 / 330 / 650 / 661 / 740 / 741 / 760 family", "sis315",
      gpu("partial", "native 2D, separate descriptor",
          "partial", "R3D_UNQUALIFIED (fx-sis315 round 3, lead decision 2026-11-28): grammar derived from SiS's own Windows "
          "ICD under the owner's interoperability decision of 2026-11-28 (docs/design/sis315-3d-commands.md); the CiukiOS "
          "renderer inside Mesa 6.5.3 (sdk/mesa-historical/sis315_*.c: fog, stencil, culling, mipmaps, two units, every "
          "environment, the ICD's upload formats, 32-bit depth, chip-clipped primitives, on-chip transform and lighting as "
          "the ICD programs it), the kernel verifier, executor and "
          "owner in SIS.CKM with the first-use functional test (a hang quarantines the provider, wrong pixels lose only the 3D "
          "path), the DRM frontend (private id 17) with the kernel-side swap, and CIUKIGL-SIS315.DLL, which opengl32 loads for "
          "family 17; classes 0x400 and 0x800 only (0310/0315 refused, E1); host-model evidence only, no exact-chip evidence",
          "absent", D3D_NONE),
      source=T(V + "sis/register.c", "matches315"),
      ids=[I("1039", "0310", "SiS 315H"), I("1039", "0315", "SiS 315"), I("1039", "0325", "SiS 315PRO"),
           I("1039", "5315", "SiS 550"), I("1039", "6325", "SiS 650/651/661/740/741/760"), I("1039", "0330", "SiS 330 (Xabre)"),
           I("1039", "6330", "SiS 661/741/760 (Mirage)")],
      notes="Exact-chip items of the 315/330 3D engine (docs/design/sis315-3d-commands.md Section 10; the grammar comes from "
            "captures and disassembly of the vendor ICD 6.14.10.3652, chip classes 0x400 = 315PRO/325/650/661/741 and 0x800 = "
            "330/660/760; the vendor test regenerates the captures from the owner's pack): E1 the original 315/315H (PCI "
            "0310/0315, ICD class 0x200) has no 3D builders in the ICD, grammar unknown, refused by the session plan; E2 the "
            "engine's VM base (CiukiOS assumes 0, video-memory offsets); E3 the effect of the per-batch flush and end sequences "
            "and of the fixed context words, reproduced word for word; E4 whether class 0x800 needs 0x8AC0 (AGP vertex buffer "
            "base) with in-queue vertices; E5 that the clip rectangle 0x8B64/0x8B68 bounds every 3D pixel write including the "
            "guard band and the pre-transformed clear and bitmap quads (the verifier relies on it), and that the clear quad's "
            "clip one column and one row past the drawable (the ICD's words, copied) writes no pixel there (the verifier "
            "admits it only when those bytes are the session's texture heap); E6 in-queue vertex packets without the "
            "AGP vertex buffer on both classes; E7 the per-pixel rules of fog, LOD selection, mirror/border sampling and the "
            "stencil/depth order (model assumptions); E8 3D idle/reset (Q_STATUS bits 28/25) and its effect on the 2D engine; "
            "E9 sampling at the vendor display driver's 16- and 32-byte texture pitches (the harness compared pixels at 64); "
            "E10 the chip's 24/8 depth field in the stencil layout (CiukiOS converts and switches as the ICD does, the "
            "32-bit encoding shifted right by two) and its reading of the ICD's order-dependent 0x8B0C word (depth writes "
            "when bits 23:0 are zero with 0x8B04 bit 11 clear; stencil write mask from 0x8B0C or 0x8B54); E11 near/far clipping by the transform engine; E12 the first-use functional test's two pixels; "
            "E13 the unit +0x14 texture-invalidate word and the border colour register; E14 stencil test with the 32-bit "
            "layout, which the ICD sends after a first stencil use in GL_SELECT (CiukiOS sends the same words, the verifier "
            "admits them on the 32-bit depth surface; the model reads the stencil in bits 31:24 over the 26-bit depth "
            "field; the first board check reads the words back); E15 the hardware glBitmap the ICD sends (copied): 0x8B04 bit 28, "
            "0x8B00 texture bits 0x1400 without bit 9, the 16-bit texel format 0x62 (0xFFFF set, 0 clear), 0x8BAC/0x8BB0, "
            "the seven-word window-coordinate vertex (depth, 1/w), and the chip's coverage of the quad at fractional raster "
            "positions (the model reads bit 28 as dropping texels of alpha 0 and colour from the vertex); E16 the chip's "
            "transform-and-lighting engine as the ICD programs it (copied, round 9): the model evaluates GL's per-vertex "
            "lighting from the material, light-model and slot words and adds the separate specular colour before texturing; "
            "the per-vertex/per-pixel rules and clamp points are the board check (draw zlit, compare pixels); E17 the chip's "
            "provoking vertex for flat shading (CiukiOS sends the GL provoking vertex's colour and normal for every vertex); "
            "E18 vertex packets beyond the largest capture (33792 words), up to SIS315_3D_MAX_PACKET (37520), as the "
            "ICD capacity rule permits for eleven-word vertex arrays; E19 fx-sis315win's distinct-surface 2D copy: "
            "source/destination bases 0x8200/0x8210, pitches 0x8204/0x8214, DEV_HEIGHT 0xFFF, ROP 0xCC and "
            "colour depth in 0x823C, in VRAM-queue records between 3D records as xf86-video-sis 0.12.0's "
            "SiSPrepareCopy/SiSCopy programs it (sis315-3d-commands.md Section 12 in the window-present lane). "
            "The first board run must present a window and read back its pixels; the lane's first-use test also "
            "checks the copy on each session. "
            "A 315PRO/650/661/741 (class 0x400) or "
            "330/660/760 (class 0x800) board is needed for the first hardware run."),
    F("display.via.unichrome", "display", "VIA/S3 UniChrome / UniChrome Pro", "unichrome",
      gpu("partial", "kernel-nominated OpenChrome 0.6.0 operational 2D on the unified server; actual DDX Copy activation, VRAM/VGA leases, 3D heap exclusion, repeated UMS generations, active CRTC VT, EXA/ARGB and 0.2.903 mono cursor host-tested; canonical full 640x480 16/32-bpp DRI1/Mesa draw/swap, visible-front and live-client VT composition host-tested on K8M800; whole original XvMC application frontend host-tested (fx-chromefin Parts 8-9); no rotation on VIA (absent upstream, owner decision 2026-12-21); hang recovery, H6 and live-context DOS in separate lanes (docs/design/openchrome-ddx-port.md)",
          "partial", "complete Mesa 7.11.2 unichrome + Linux v6.1.100 VIA DRM module; verifier/PIO, AGP ring, IRQ/vblank and video DMA host-tested (docs/design/via-drm-complete.md)",
          "partial", D3D_SHARED),
      source=T(V + "unichrome/driver.c", "matches"),
      ids=[I("1106", "3122", "UniChrome (CLE266)"), I("1106", "7205", "UniChrome (KM400/KN400)"),
           I("1106", "3108", "UniChrome Pro (K8M800)"), I("1106", "3118", "UniChrome Pro (CN400/PM800)")],
      upstream="M7 unichrome/, Linux v6.1.100 drivers/gpu/drm/via, xf86-video-openchrome 0.6.0",
      notes="Host evidence only: actual Mesa ring replay, native WGL fullscreen/window present, "
            "OpenChrome source/EXA/UMA/cursor/overlay fixtures and shared desired-mode/I2C services. "
            "Final integration preserves resident-primary drawing through the actual DDX, disjoint claimed rows, original viewport callbacks and checked retrace; guarded bidirectional copies and revoked-row refusal pass the kernel adapter model. "
            "Whole DRI offscreen helpers are host-tested through the actual existing master/module DMA model: aligned CPU/DMA save/restore, bounded retries, retained uncertain completion and refused ring STOP. This is separate from complete DRI1 screen/VT qualification. Pinned DMA snapshot backing and actual HAVE_DRI entry-point refusal/retention are separately host-tested; shared upstream libdrm legacy wrappers are connected. "
            "The complete shared X.Org 1.7.7 XvMC screen/protocol/resource service is owner-bound and host-tested; actual VIA context/surface/subpicture callbacks run on a host-only canonical-master binding with allocation/map/compose-fault retention. "
            "Authenticated typed surface/subpicture copies use the original VIA allocation layouts and complete client MPEG/normal/Pro HQV waits. A subsequent private native frame binding imports complete begin/slice/flush/sync and normal/Pro MPEG packet functions, resolves target/past/future together and submits through the same actual master/module. K8M800 PCI and actual-ID PM800 Pro AGP compositions pass at both desktop depths; literal framing, matrices, unaligned exact-end slices, retry/fault retention and completed-DMA cleanup are host-tested. These are packet/status and lifetime results, with no decoded-pixel or complete application/Xlib frontend claim and no client hardware map. "
            "Part 2 additionally binds complete upstream subpicture clear/composite and both viaBlit encoders to typed owned BOs: canonical K8M800 PCI/PM800 Pro AGP fixtures check exact clipped IA44/AI44 pixels, padded/exact-end sources, short extremes, smaller children and allocation/identity/map/wait/submission retention. "
            "Part 3 additionally binds whole upstream palette, Blend/Blend2 and status functions: literal normal/Pro palette registers, original YV12/NV12 plane copies, typed common-parent exclusion, deferred association/name retirement and failed-submit/BO-release retention are host-tested. Decoded-MPEG qualification remains open. "
            "Native subpicture retirement and XVideo handoff use both whole original disable encoders, actual selected-BO checks, secondary-HQV handling, port-zero bounds and checked disable readback before BO/name retirement; stop failures retain backing. "
            "Part 4 additionally binds whole upstream PutSurface/hide and context query/set/get attributes to owned resources and actual XVideo on the canonical master: normal/Pro field/progressive packets, plane/control words, selected subpictures, repeated 16/32-bpp generations, bounds/stale/foreign/OOM refusals and retained submission failure are host-tested. HQV idle/completed-flip status is modeled; no overlay raster or decoded-MPEG pixels are inferred. No hang recovery, positive H6 or live-context DOS claim is added. "
            "Part 5 additionally retains the four original quantizer tables with each native context and rehydrates temporary frame encoders. Whole original defaults/load functions and normal/Pro packet encoders, selective inline/deferred loads, actual module words, context alternation, child-held parent/name reuse, VT persistence and allocation/submit/wait/late-authority refusal are host-tested on K8M800/PM800 at both desktop depths. Shared typed context/surface staging commits CPU metadata only after final client/VT/owner checks. This closes native state persistence, not MPEG decoded pixels or the independent recovery/H6/live-context DOS obligations. "
            "Part 6 extends final guarded CPU publication to native palette, deferred blend association, attributes and saved display/region state. Typed mixed children keep their common parent and resource exclusion through the final client/VT/owner check; single-child reads also recheck active VT. Canonical K8M800/PM800 fixtures retain CPU metadata after completed original module/overlay work is refused by the final authority check, then retry successfully. MPEG pixels and recovery/H6/live-context DOS remain separate. "
            "Part 7 adds the authenticated copied native application/logical-file bridge, private DIX identities/names, whole original discovery/lifecycle handlers and existing complete decoder/video functions. Media-only OPEN leaves the Mesa heap unclaimed; actual locked drawable clips and the fbdev presenter control each request. Native/file fixtures exercise the operation set, payload bounds and copies, retained close failures, overlay-cache return and subsequent WGL/DOS use. DRI1 allocations reserve their leading alignment gap before publishing logical BOs. MPEG decoded pixels and the independent recovery/H6/live-context DOS obligations remain separate. "
            "Part 8 retains the whole original normal/Pro application, DRI protocol/drawable and low-level library sources. Original connection/context/surface/subpicture constructors and retirement serve the copied channel on the existing authenticated master, with exact private kernel aliases and actual timestamp/Pro-scale BO leases. Original drawable hashes own copied clip arrays; signed-short offscreen destinations use the actual DDX clip helper. Constructor allocation cuts and retained low-level BO retirement are host-tested. Rotation closes for this lane by upstream-source finding (empty 0.6.0 hooks, removed by b2479a), with no runtime rotation claim or local replacement. MPEG decoded pixels, physical boards and parallel H6/recovery/live-DOS qualification remain separate. Parts 9-10 (reviews r1-r2) route every XF86DRI context and connection request through the compiled X.Org 1.7.7 dri.c functions (drawable requests stay local, PATCHES 46a) on its own authenticated DRM file and context (Linux v6.1.100 magic/context rules), use upstream time budgets with frozen-clock bounds, close open XvMC sessions during ordinary/recovery mode admission, lease revocation (including orphaned leases), kmod hand-back and power stop and request the window clip only for XvMC; batch/quarantine retirement requires Part 12 below. Host tests drive the real drawable module, media exclusion and via_platform.c, with a model of the DRM transport. Part 10 adds stop-task authority, resumable DRI/file teardown with preallocated release records, kept window-clip routing and removal of unused DRI select-loop handlers. Part 11 supplies presenter exclusion for batch recovery and shutdown settle, stop-task authority for quarantine recovery, and production fbdev exclusion/scope tests. Part 12 admits only the presenter stop task on a quarantined engine, after its sync proves cpu_safe, to the original XvMC and Mesa teardown, retaining framebuffer/generation/I/O/memory checks. Review r5 found that production via_platform.c still refused the DRI1 authority, master transport and VT snapshot on that engine; Part 13 gives them the same stop-scoped rule and takes the stop's idle proof through the lease-checked engine quiesce before DRI resume. A production composition (real fbdev batch recovery, quarantine recovery and mode change; production via_platform.c, VIA master and transport, 3D and Mesa/XvMC owners; the DDX stop with the original CloseScreen/LeaveVT) retires a live Mesa client and an open XvMC session on the quarantined engine at 16 and 32 bpp: the fence leaves RECOVERING for STOPPED/CPU_SAFE, software presents resume, another task and a stop without idle proof stay refused, and each reverted gate fails it. The terminal power_stopped latch survives recovery before or during its stop pause yield (p1 A/B), a mode commit/end after the power stop (p3) and a change that waited behind it (p3b): every clear site releases changing to that latch. The owner decided on 2026-12-21 that VIA keeps no rotation, as upstream and Windows 98. Review r6 found that the stop skipped the resident release on a quarantined engine, which Part 13's composition could not see without driver.c; Part 14 admits the home-only release (flip to row 0, retrace wait, resident rows 0) for the idle-proven stop task and links driver.c into the composition, whose measured baselines after the stop are: client, file and XvMC/Mesa session retired, no WGL host block, fbdev window not entered, mapped or held, no DMA snapshot page or pin, no DIX client, the unichrome-resident claim released with its mapping, scanout at row 0, and after module exit the pre-start claims plus the fbdev frame, no MMIO alias or reserved window, with 800x600, 1024x768 and 1280x1024 frames admitted (32 bpp claims a band in all cases; 16 bpp asserts the measured refusal: the EXA row limit lies inside the DDX's 2 MiB BO). The common native attach refuses after a terminal power stop. A live UniChrome GL application survives a recovery stop, a mode change and a lease revoke through the common lost-device path: the device reopens on its own lease or the next one (cm_device_follow), on that new kernel client the UniChrome reopened hook evicts every card texture to a system copy as upstream viaSwapOutWork so the new client allocates it again (a paused lease resumes on the client it kept, whose allocations stay: rebound only, fx-chromefin Part 16), a replay the kernel refuses leaves the device lost until the next present reopens it, and the kernel revokes a retired client's SAREA view to private zero pages (drm/shared_map.c, as TTM's dummy page after unplug); the UNMAP of a context destroyed while lost goes through the process's next client, never for an address a live view of the process maps again (an UNMAP the kernel ran and answered EACCES, fx-chromefin Part 17). A FREEMEM set aside during a pause or a composed period is sent again after the resume on the same client and dropped with its client on a reopen; Mesa 7.11.2 viaSwapOutWork no longer reads the buffer its move freed. "
            "The shared pre-unlink retirement guard now retains DIX children, references and closing client identity on a refused actual VIA destructor; completed cleanup is never repeated after subsequent context/authority refusal. Full 640x480 canonical Mesa draw/swap and live-client VT pass at 16/32 bpp with the remaining-heap texture plan. "
            "A canonical same-owner WGL host composition uses the real frontend, copied DRM dispatcher, module and kernel Mesa presenter at 16/32 bpp, with fullscreen/window pixels, native Copy, live-client VT and busy close over three generations. It now links actual display/fbdev and BIOS broker/VESA transactions through one production resource registry: live clients refuse DOS before firmware, closed-client mode 13h obtains VGA exclusively, conflicting native restart refuses, firmware readback commits a fresh display generation, and the next DDX/WGL generation renders again. Qualification, authority, CPU/BIOS execution and physical hardware remain model inputs; live-context preservation through DOS is not supplied. "
            "The shared libdrm core's borrowed existing-master transport is host-tested for native ring stop/restart, IRQ/vblank, DMA readback, SAREA-only views, descriptor validation, generation retention and allocation cuts. Whole X.Org DRI1 screen initialization and actual VIA EnterVT/LeaveVT/CloseScreen now pass an existing-master host fixture with original IGA2 saves, DMA snapshots and reverse teardown; the canonical adapter now compiles the complete DRI1 unit and a combined K8M800 fixture uses the exact visible front lease, disjoint actual Mesa client, upstream block/wakeup lock handoff, live-client VT and repeated reverse teardown. BO allocator/release failures retain leases; multi-page DMA descriptor boundaries are corrected and covered. This does not establish H6 AGP execution, complete WGL/DOS or board qualification. "
            "Complete 0.2.903 CLE266/KM400 mono cursor with BO, panel and actual UMS VT retention is host-tested. "
            "Repeated complete UMS generations, non-DDC output probing, active CRTC VT, early ScreenInit allocation cuts and proven-stop abort are host-tested. "
            "The H6 marker destination operand is corrected and its emitted BLT is register-model tested. The actual VX800/855/900 IDs are absent from the pinned Linux module; host tests prove creation refusal before hardware/allocation, not H6 AGP/IRQ qualification. "
            "Kernel 2D nomination and the canonical UNICHROM.CKM importer are connected; exact BO leases exclude the existing 3D heap. "
            "Complete retained-client DDX DRI/VT/DOS restoration, "
            "H6 AGP regulator/IRQ qualification and GPU-hang recovery without a mode change remain open (separate lanes). "
            "No VIA board qualification is claimed."),
    F("display.cirrus.gd54xx", "display", "Cirrus Logic GD5430 / GD5434 / GD5436 / GD5446 / GD5480 (Alpine)", "cirrus",
      gpu("implemented", "whole xf86-video-cirrus 1.5.3 Alpine DDX on shared xddx (docs/design/cirrus-ddx-port.md)",
          "not-applicable", "no 3D engine (lead decision 2026-11-25)", "not-applicable", "no 3D engine"),
      source=T(V + "cirrus/driver.c", "matches"),
      ids=[I("1013", "00a0", "CLGD5430"), I("1013", "00a4", "CLGD5434-4"), I("1013", "00a8", "CLGD5434-8"),
           I("1013", "00ac", "CLGD5436"), I("1013", "00b8", "CLGD5446"), I("1013", "00bc", "CLGD5480")],
      upstream="xf86-video-cirrus 1.5.3 src/cir_driver.c CIRChipsets/CIRProbe, src/cir_pcirename.h"),
    F("display.cirrus.gd75xx", "display", "Cirrus Logic GD7548 / GD7555 / GD7556 (mobile Alpine)", "cirrus",
      gpu("implemented", "whole xf86-video-cirrus 1.5.3 Alpine DDX on shared xddx (docs/design/cirrus-ddx-port.md)",
          "not-applicable", "no 3D engine", "not-applicable", "no 3D engine"),
      source=T(V + "cirrus/driver.c", "matches"),
      ids=[I("1013", "0038", "CL-GD7548"), I("1013", "0040", "CL-GD7555"), I("1013", "004c", "CL-GD7556")],
      upstream="xf86-video-cirrus 1.5.3 src/cir_driver.c CIRChipsets/CIRProbe, src/cir_pcirename.h"),
    F("display.cirrus.laguna", "display", "Cirrus Logic GD5462 / GD5464 / GD5464BD / GD5465 (Laguna)", "cirrus",
      gpu("implemented", "whole xf86-video-cirrus 1.5.3 Laguna DDX on shared xddx (docs/design/cirrus-ddx-port.md)",
          "absent", "no merged Laguna hardware GL renderer", "absent", D3D_NONE),
      source=T(V + "cirrus/driver.c", "matches"),
      ids=[I("1013", "00d0", "CL-GD5462"), I("1013", "00d4", "CL-GD5464"),
           I("1013", "00d5", "CL-GD5464BD"), I("1013", "00d6", "CL-GD5465")],
      upstream="xf86-video-cirrus 1.5.3 src/cir_driver.c CIRChipsets/CIRProbe, src/cir_pcirename.h"),
    F("display.trident.blade", "display", "Trident Blade3D / CyberBlade", "trident_blade",
      gpu("implemented", "whole xf86-video-trident 1.4.0 DDX on shared xddx (docs/design/trident-ddx-port.md)",
          "absent", "R3D_NOT_IMPLEMENTED (host-model evidence only; no Trident board has run it); no complete open GL renderer exists for any Blade (Mesa 6.5.3 trident-0-0-2 is the DRI author's unfinished XP experiment, identical in Mesa 7.5.2). CiukiOS completes it inside Mesa 6.5.3. Blade engine (9880, 8400/8420, 8500/8520, 8600/8620): one grammar from the VIA VT8601A manual with the encodings of Trident's own Windows 2000 Blade 3D ICD (polygon opcode 0101, Z in buffer units, Z-write mode bits, alpha/texture fields, no setup-limit gate; derived for interoperability, docs/design/trident-blade-3d-commands.md): Z test/write 16/24-bit, alpha test, blending, texture unit 0 with perspective, register-pair records executed in record order. XP engine (9910, 8820): the command-DMA grammar of Trident's Blade XP ICD: Z test/write/function, alpha test, blending, 565/8888, Z16/Z32, executed from a granted DRI1 bus-master buffer with the vendor kick (length shift from the PCI revision) and idle. Round 3: ONE Trident owner (the retained DRI1 owner of fx-gpuhist round 18, trident_3d_owner.c) for every 3D chip with the real verify provider; one DRM frontend (trident_3d_drm.c, private DRM id 21: 17 and 19 went to the SiS 315 and i740 lanes) with lease and windowed sessions, kernel swap and the durable 3D attempt marker (SETTINGS accel-3d-trident-1023-<device>.cfg, 3D-only attempt bit); the client library, X-less loader and cm_* module ciukigl-trident.dll (opengl32 family 21, staged in C:\\WINDOWS\\SYSTEM); independent kernel verifiers and chip models for both engines (gpu-historical-ports.md Rounds 17, 17b, 17c). Round 3 also admits, from the vendor ICDs' own sequences: Blade GL_DECAL (texture colour function 3) and minify-bilinear without mipmaps, Blade fog as the ICD does it (vertex colours blended on the CPU, untextured), XP one-pixel lines and points and XP per-vertex fog (0x2c0c colour, 0x2c10 start, 0x2c14 1/(end-start), factor in the fog dword). Round 4 admits, again from the vendor ICDs' own sequences (and the VT8601A pp.117-128 field definitions): Blade rasterization-engine lines and points (Bresenham edge, colour and Z parameters; smooth, flat, Z, alpha test, blending), stippled lines on both engines (Blade 0x216c style, XP 0x2c8c with the draw-word restart), wide lines as the vendors draw them (one record per minor offset, up to 8 pixels), XP polygon stipple (table 3), strip and fan continuation words on both engines (grammar, verifiers, chip models), glClear with the engines' fills (Blade fill; XP 2D fill below 4 MiB) for colour and 16-bit Z, the vendors' truncated placement of non-integer points and lines, and the Blade drawing command written after the state it latches (p.126, the vendor's order). Round 5 (lead decisions of 2026-11-29): the 24-bit Z in the vendors' encodings (Blade 1 - z with the compare codes unchanged, XP 32-bit Z as z x 0xffffffff; Mesa's 24-bit depth mapped in the span glue) with the hardware glClear extended to it, XP 2D fills at any base inside the card's 16 MiB, the XP texture unit admitted from the vendor's own records (both texture blocks word for word: seven texel formats, MODULATE/DECAL/REPLACE, nearest/linear/mipmap filters with every level's base, pitch and size, perspective W; residency in the owner's heap), and the render-stage hook that sends Mesa's triangle strips and fans as the engines' strip records. Round 6 (lead decisions of 2026-11-29): the XP texture blocks once per texture state and submission as the ICD sends them (the kernel verifier admits a block-less textured record only after a verified load in the same stream), XP triangles at the vendor's placement (GL minus half a pixel, y also minus 2^-11), XP GL_BLEND with the environment colour (RGBA, RGB, LUMINANCE) and GL_CLAMP (0x2d00 bits 1/4, 0x2d10 bits 15/14 with linear minification), Blade textured RE lines and points (VT8601A p.122 texture and perspective parameters, the vendor's W/U/V normalisation), Blade points up to 8 pixels (one record per column), the Blade -z=32 path for a 32-bit Z visual (none exposed today), textured Blade strips and indexed (glDrawElements) strips and fans on both engines. Round 7 (lead decisions of 2026-11-29): XP textured lines (stippled and wide too) and points with the textured triangle's vertex layout, XP points up to 8 pixels as the ICD's grid of one-pixel points over GL 1.1's square, XP wide lines on the ICD's own minor offsets (x-major from -(w >> 1), y-major from -((w + 1) >> 1)), XP GL_BLEND on ALPHA as the vendor's MODULATE A8 record (GL's identical result) and on LUMINANCE_ALPHA/INTENSITY with the vendor's words where nothing reads the alpha result. Never programmed by the vendor ICDs (GL_INVALID_ENUM), so Mesa draws them: GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT, GL_SEPARATE_SPECULAR_COLOR. The Blade display driver (trid3d.dll) offers 16-bit Z formats only, so no 32-bit Z Blade visual. Round 8 (lead decisions of 2026-11-29): the XP ICD's second texture unit (GL_ARB_multitexture, two units on the XP engine only) from its own records: both units' blocks in one load, unit 1's combiner/format/filter/wrap fields, the shared level slots, the second U/V pair on triangles, strips, fans, lines and points; Trident on opengl32's 16-bit window list for R5G6B5 desktops. Round 9 (lead decisions of 2026-11-29): 5:5:5 desktops too (the 3D planes stay R5G6B5; the kernel converts each lease swap and window present with fx-gpuhist round 25's pixman rule, and the client draws and clears the 5:5:5 screen plane only on its CPU path), unit 1's GL_NEAREST-minify/GL_LINEAR-magnify pair with the vendor's words, and unit 1 alone as the ICD's first stage (its texture, coordinates and own environment colour; Mesa 6.5.3 mga's vertex rule). Not yet: exact-chip evidence",
          "absent", D3D_NONE),
      source=T(V + "trident/driver.c", "matches"),
      ids=[I("1023", "9880", "Blade3D"), I("1023", "9540", "CyberBlade/e4"), I("1023", "8400", "CyberBlade/i7"),
           I("1023", "8420", "CyberBlade/i7D"), I("1023", "8500", "CyberBlade/i1"), I("1023", "8520", "CyberBlade/i1D"),
           I("1023", "8600", "CyberBlade/Ai1"), I("1023", "8620", "CyberBlade/Ai1D"), I("1023", "9910", "BladeXP"),
           I("1023", "8820", "CyberBladeXPAi1"), I("1023", "2100", "CyberBladeXP4"), I("1023", "2200", "XP5")],
      upstream="xf86-video-trident 1.4.0 src/trident_driver.c TRIDENTChipsets/TRIDENTPciChipsets",
      notes="Exact-chip items for the Blade-engine and XP grammars (docs/design/trident-blade-3d-commands.md; the VT8601A documents the i1 registers, Trident's ICDs show their use): "
            "(1) units of the setup engine's W (CiukiOS sends 1/w scaled into (0,1] per triangle; the vendor sends W = 1 in ortho); "
            "(2) Z in buffer units without normalisation (x 0xffff00 for a 16-bit buffer); round 5 (lead decision 1): the Blade 24-bit Z in a 32-bit slot as the ICD's 24-bit pixel format sends it, vertices and RE Z (1 - z) x 0xffffff / 2, clear (1 - z) x 0xffffff | 0x80000000, compare codes unchanged; the chip model stores twice the value in bits 23-0 and compares de-inverted values, which the VT8601A neither confirms nor states per depth (its compare text is 'current less than memory' for every depth, its 24-bit format p.133 the low 24 bits); the ICD's -z=32 format programs the same registers with z x 2^23 and a clear of z x 0x7fffff80, so one of the two vendor paths cannot match silicon; "
            "(3) Z-write mode of 0x214c bits 6-5 (vendor: 01 = no write, 10 = write where alpha passed; the manual gives bit 5 the opposite polarity); "
            "(4) polygon opcode 0101 (vendor) instead of the manual's 1110, which X.Org blade_xaa.c uses for blits, on 8500/8520/8600/8620 (the Blade 3D package lists 9880/8400/8500); "
            "(5) the 3D engine of the DSTN (8420, 8520) and Ai1 (8600, 8620) parts is the Blade engine as their 2D engine is (X.Org); "
            "(6) destination alpha of a 565 target is unspecified, so DST_ALPHA factors and ALPHA_SATURATE stay on the software path there; "
            "(7) the size and delta limits of p.110 are not a gate (lead decision 2026-11-28: the vendor ICD sends larger triangles; a real fault is a stalled idle proof, which quarantines the device); alpha reference bits 2-0 cleared as the vendor does; "
            "(8) mip LOD selection is not used; texture residency is ARGB8888 only; round 3: the vendor's DECAL (texture colour function 11, reserved in the manual) is admitted as GL_DECAL (texel over fragment by texel alpha, fragment alpha), and minify bilinear (bit 22) without mipmaps as the vendor sends it for GL_LINEAR; "
            "(9) the kernel entries' CPU view of the leased VRAM is one write-combined alias when the framebuffer range covers it, else one uncached alias when no mixed-type alias exists, else the session is refused; "
            "(10) XP: DMA length shift 13 below PCI revision 0x10 else 10 (the vendor's device-extension +0x130 taken to be the PCI revision), 0x2368 bit 0 clear for the PCI bus-master buffer of the shared DMA pool, base/pitch/clip ranges (CiukiOS: 3D bases below 8 MiB, 2D fill bases below 16 MiB, pitch up to 8192 bytes in 16-byte units, 2047 x 2047, y up to height + 1/8 as upstream's viewport places the top row), the 32-bit Z stored as z x 0xffffffff (the ICD's clear); XP4/XP5 (2100/2200) have no 3D evidence; "
            "(11) the kernel swap is a CPU copy of the back plane through the kernel's views (the DDX blit cannot address the DDX's back offset as off-screen rows); round 4: glClear of colour and 16-bit Z is the engines' fill (Blade fill without clipping; XP 2D solid fill with the vendor's two 1x1 repeats), the rest Mesa's software clear; (12) round 3, XP lines and points: the vendor sends x and height - 1 - y of the GL window position; round 4: both ICDs truncate a non-integer window position first (point:10.75:10.25 -> (10, 53)); the line's end-pixel rule and its attribute interpolation are unverified (the XP chip model steps max(|dx|,|dy|) pixels, last excluded); (13) round 3, fog: the XP engine is taken to blend RGB toward 0x2c0c by the interpolated per-vertex factor of the fog dword with alpha kept; the roles of 0x2c10 (start) and 0x2c14 (1/(end - start), 0 for EXP) when a factor is present are unknown (written as the vendor does); the Blade fog is the vendor's CPU blend of the vertex colours, so it is exact only at the vertices (Gouraud between them); "
            "(14) round 4, Blade RE lines: the VT8601A calls the end coordinate inclusive, yet the vendor's one-pixel point record has end = start + 1, so CiukiOS (and the chip model) light the start pixel up to, not including, the end; the tie of the error term (zero: no minor step) and a 45-degree line walked along y (vendor) are the model's; the vendor's start colour is its truncated 8-bit colour while its gradient comes from the float colour (up to 1.5 colour units apart over a line); "
            "(15) round 4, line stipple: the Blade style count restarts when 0x216c is written (p.128) and advances once per walked pixel; the vendor rewrites it for every segment of a line strip (a GL deviation), CiukiOS only where GL restarts the pattern; the XP restart is draw bit 20 (the vendor sets it on a strip's first segment only); a wide stippled line restarts on every parallel record; "
            "(16) round 4, XP polygon stipple: the ICD loads table 3 entry k with GL mask row 31 - k for every window height, so the model uses entry (screen row mod 32), bit 31 - (x mod 32); the alignment for heights that are not a multiple of 32 is unverified; "
            "(17) round 4, strip/fan continuations: Blade p.117 replaces the working vertex of bits 20-19; the XP's 0x3881 is taken to keep slots (a, c) and 0x7081 (c, b), the reading under which the vendor's strip and fan orders give GL's triangles; "
            "(18) round 4, the XP 2D destination 0x2150 = pitch bytes << 18 | base >> 4 (vendor, X.Org, upstream); round 5 (lead decision 2, driver rule 1): fills at any 16-byte aligned base below the card's 16 MiB (the pitch is a multiple of 16 bytes, so its field starts at bit 22 above a 22-bit base field; the hardware's field widths are unverified, an engine fault is contained by the executor); "
            "(19) round 4, the Blade drawing command latches the environment registers (p.126), so CiukiOS writes it after the Z, alpha, texture and style state, as the vendor ICD does (the earlier record wrote it first); "
            "(20) round 5, XP '24-bit' depth: for a 24-bit pixel format (16- or 32-bit mode) the XP ICD programs the 16-bit Z unit (0x2c28 bit 17 clear) at a 3 x width pitch with 1 - z vertices and clears it with a 24-bit value through a 16-bit fill over 2 x width bytes per row; no register selects a packed 24-bit format, so it is not admitted (decision requested); "
            "(21) round 5, XP texture unit: copied from the ICD's records (two blocks, 0x2d00 low byte 0x09 then 0x80, constants 0x2d0c/0x2d10/0x2d94); the combiner word 0x2d04 per environment and format is the vendor's, read by the chip model as colour selector bits 15-8 and alpha selector bits 7-0 (the reading under which every captured word gives its GL environment; the upper half is unexplained); REPLACE on an ALPHA texture uses the word that keeps the fragment alpha (a GL deviation, left to Mesa); "
            "(22) round 5, XP texture LOD: 0x2d30 bits 31-28 = max(log2 w, log2 h) when the minify and magnify filters differ, 0x2dd4 = 4096 / max(w, 4) in 31-16 and 4096 / h (4 below height 8) in 15-0, as the ICD writes them; the engine's own LOD arithmetic is unknown (the chip model uses GL 1.1 section 3.8.5 per pixel); round 6: GL_CLAMP is 0x2d00 bits 1/4 (the round-5 captures passed GL_REPEAT only; GL_CLAMP_TO_EDGE change no register); "
            "(23) round 5, XP texels: row-major at width x bytes per texel per level (the ICD's own packing, also for widths below 8 bytes), formats ARGB4444/RGB565/ARGB1555/A8/L8/A8L8/I8 with the ICD's truncation; "
            "(24) round 5, strips: the render-stage hook sends runs of up to 32 vertices as one strip/fan record; flat shading, polygon stipple and textured Blade strips keep the per-triangle records (round 6: textured Blade strips and glDrawElements strips/fans too); "
            "(25) round 6 (lead decision 4), XP placement: the ICD sends triangle vertices at GL x - 0.5 and h - y - 0.5 - 2^-11 (C:triangle, texquad:); CiukiOS copies it and the chip model samples pixel (x, y) at integer positions; the engine's sampling point and edge rule are unverified; "
            "(26) round 6 (lead decision 3), XP texture load: the ICD loads the two blocks once per texture state and its later triangles carry none (texquad:3), and on a filter or environment change reloads block 1 only; CiukiOS sends both blocks once per state and submission and the kernel verifier tracks the load per stream; whether the texture registers survive another client's stream or the 2D engine in between is not relied upon; "
            "(27) round 6, XP BLEND: combiner words 0x04d01214 (4444, 1555) and 0x04d01212 (565, L8; also A8, A8L8, I8, which keep the fragment alpha where GL does not and stay on Mesa), environment colour in 0x2d08 (every environment) and 0x2d2c (BLEND) as A8 R5 G6 B5 at 16 bpp and A8R8G8B8 at 32 bpp, rounded; the chip model reads 0x2d04 bits 23-16 = 0xd0 as C_f (1 - C_t) + C_c C_t; "
            "(28) round 6, XP GL_CLAMP: 0x2d00 bits 1 (s) / 4 (t) of block 1, and 0x2d10 bits 15 / 14 in both blocks when the minification filter is linear; the chip model clamps to the edge texels, whether the engine blends a border colour under linear filtering is unknown; "
            "(29) round 6, Blade textured RE lines and points (VT8601A p.122): U, V in 16.16, W in 4.28 with the vendor's normalisation (line W = 0.5 q / max q, point W = q, U = u W, V = v W), gradients per major step truncated toward zero; the step at which the RE samples the perspective-correct coordinate is the chip model's (u = U / W at walked step i); "
            "(30) round 6, Blade wide points: n records of one column each from the top-left pixel of GL 1.1's square, error term 1 and an end coordinate n + 1 rows below (size 1: end one row below, error term 0); under the round-4 end rule a record covers n + 1 rows, one more than GL; which one the silicon draws is unverified; "
            "(31) round 6 (lead decision 2), Blade -z=32: a 32-bit Z visual uses the vendor's -z=32 path (vertex z x 0xffffff / 2, RE Z 25.7 of it, clear z x 0x7fffff80) on the same 0x21d8 as the -z=24 path ((1 - z) x 0xffffff / 2); at most one of the two compare readings can be the silicon's (the chip model offers both); CiukiOS exposes no 32-bit Z visual on the Blade today (round 7: the vendor's Windows 2000 display driver trid3d.dll, which supplies the Blade ICD's pixel formats, offers 16-bit Z only, also at 32 bpp); "
            "(32) round 7, XP textured lines and points (tline:, tpoint:): vertex X Y [Z] W ARGB [fog] U V as on triangles, placed as the untextured ones; the chip model samples s, t perspective-correct per stepped pixel of a line (LOD from one step) and a point with the magnification filter; the engine's own sampling step and LOD are unverified; "
            "(33) round 7, XP wide points (ps:N,point:): n x n one-pixel point commands (each its own format and draw word) from the top-left pixel of GL 1.1's square, rows then columns; coverage follows the round-4 point rule, unverified on silicon; "
            "(34) round 7, XP wide lines (lw:1..6 in four directions): the ICD's minor offsets are -(w >> 1).. on x-major lines (along h - 1 - y) and -((w + 1) >> 1).. on y-major lines (along x), asymmetric for odd widths on y-major lines, copied as the vendor sends them; "
            "(35) round 7, XP BLEND on LUMINANCE_ALPHA and INTENSITY: the vendor's words (0x04d01212, 0x2d00 bit 28) read under the chip model as GL's BLEND colour with the fragment alpha kept; CiukiOS sends them only where no alpha test, no source-alpha blend factor and no stored alpha observes the alpha result, so an unverified alpha reading cannot change the image; "
            "(36) round 8, XP GL_ARB_multitexture (texdef:, mtri, mprim: on the XP ICD): unit 1's combiner selectors 0x82/0x84/0x42/0x44 read by the chip model as unit 0's 0x12/0x11/0x22/0x21 with the previous stage as the fragment, 0x2d10 bit 19/26 and the 0x2dd8 reciprocals copied as the vendor writes them, unverified on silicon; "
            "(37) round 8, XP filter quirk: for unit 1 GL_NEAREST minification without mipmaps and GL_LINEAR magnification the ICD sets the minify-linear bits of both units; round 9 (lead decision 2): CiukiOS sends the vendor's words, so on the silicon both units may minify linearly where GL asks for nearest (the chip model reads the minify bits only when a unit minifies); what the engine does with the pair is unverified; "
            "(38) round 8, XP level slots: the vendor's sharing of the twelve level slots between the units (shrunk chains when a + b > 10) and the last-slot fields 0x2d30/0x2d34 bits 31-28; the chip model selects among each unit's own slots, the engine's level selection is unverified; "
            "(39) round 9, XP unit 1 alone: the ICD programs it as the first stage (unit 0's blocks and one U/V pair) with unit 1's own environment colour in 0x2d08/0x2d2c (captures with differing colours per unit); CiukiOS sends the same words; that the engine's first stage does not read unit 0's disabled state is the vendor's assumption, unverified on silicon; "
            "(40) round 9, 5:5:5 desktops: the 3D engines render R5G6B5 into the back plane and the kernel converts the copied frame to X1R5G5B5 (pixman 0.42.2's channel rule, the green's top five bits) in place after the lease swap's CPU copy and drm.c's window present (one pass after the copy, so the screen briefly holds unconverted pixels); the engine never writes the 5:5:5 screen plane (front-buffer draws and clears go to the CPU spans); whether a Blade or XP can render X1R5G5B5 directly is not known from any source. "
            "Documents only the owner could provide: the Trident CyberBladeXP/XP4/Blade3D programming manuals (none public) "
            "and a register trace of the vendor driver on a real 9880, 8500 or 9910."),
    F("display.vmware.svga", "display", "VMware SVGA II", "vmwaresvga",
      gpu("partial", "whole xf86-video-vmware 13.4.0 DDX on the shared xddx layer: hardware cursor, CPU drawing presented by the device (docs/design/f7-family-vmware-svga3d.md S14.7)",
          "partial", "whole Linux 6.1.100 vmwgfx on the shared linuxdrm layer + Mesa 21.3.9 Gallium svga, host-tested on an SVGA II model; needs an SVGA3D host (VirtualBox VMSVGA, VMware), stock QEMU refuses (no_pitchlock); no hypervisor evidence yet (S15)",
          "partial", D3D_SHARED),
      source=T(V + "vmwaresvga/driver.c", "matches"), ids=[I("15ad", "0405", "SVGA II")],
      upstream="xf86-video-vmware 13.4.0, Linux v6.1.100 drivers/gpu/drm/vmwgfx, MG21 svga",
      notes="R3-4 (lead 2026-11-25, recorded as it is): the DDX attaches only at its default mode or larger (vmware.c:630-643, VMW_MIN_INITIAL 800x600); a smaller firmware desktop gets no 2D owner (software renderer, no 3D)."),
    F("display.neomagic", "display", "NeoMagic MagicGraph 128 / 128V / 128ZV / 128ZV+ / 128XD / 256AV / 256ZX / 256XL+", "neomagic",
      gpu("partial", "native 2D on an eligible VBE mode",
          "not-applicable", "no 3D engine (Round 2 lead decision 2026-11-25)", "not-applicable", D3D_NONE),
      source=T(V + "neomagic/driver.c", "matches"), vendor="10c8", select=["0000-ffff"]),
    F("display.chips.hiqv", "display", "Chips & Technologies 65550 / 65554 / 65555 (HiQV)", "chipshiqv",
      gpu("partial", "native HiQV 2D", "not-applicable", "no 3D engine (Round 2 lead decision 2026-11-25)", "not-applicable", D3D_NONE),
      source=T(V + "chipshiqv/chipshiqv.c", "hiqv_matches"), vendor="102c", select=["0000-ffff"]),
    F("display.vesa", "display", "Any VBE 2.0+ adapter (generic framebuffer)", "vesa",
      gpu("fallback", "VBE linear framebuffer + shared software renderer (docs/design/hardware-baseline.md)",
          "fallback", "software rasterizer", "fallback", D3D_NONE),
      ids=[C("0300", "VGA-compatible display controller")]),
    # ---------------- audio
    F("audio.intel.ich-ac97", "audio", "Intel ICH / ICH0 / ICH2 / ICH3 / ICH4 / ICH5 AC'97", "ac97",
      {"audio_playback": fn("implemented", "bounded DMA/codec engine, Linux v6.12 sound/pci/intel8x0.c model"),
       "audio_capture": fn("implemented", "capture and restore integrated (docs/validation/f4-31-audio-audit.md)")},
      source=AC97, ids=[I("8086", "2415", "82801AA (ICH)"), I("8086", "2425", "82801AB (ICH0)"), I("8086", "2445", "82801BA (ICH2)"),
                        I("8086", "2485", "82801CA (ICH3)"), I("8086", "24c5", "82801DB (ICH4)"), I("8086", "24d5", "82801EB (ICH5)")]),
    F("audio.sis.7012", "audio", "SiS 7012 AC'97", "ac97",
      {"audio_playback": fn("implemented", "intel8x0-derived engine with SiS layout"),
       "audio_capture": fn("implemented", "shared AC'97 capture path")},
      source=AC97, ids=[I("1039", "7012", "SiS7012")]),
    F("audio.nvidia.nforce", "audio", "NVIDIA nForce / nForce2 / nForce3 audio", "ac97",
      {"audio_playback": fn("implemented", "intel8x0-derived IDs with separate route/quirks (docs/validation/f4-audio-second-set.md)"),
       "audio_capture": fn("implemented", "shared AC'97 capture path")},
      source=AC97, ids=[I("10de", "01b1", "nForce"), I("10de", "006a", "nForce2"), I("10de", "00da", "nForce3"),
                        I("10de", "00ea", "nForce3 250"), I("10de", "008a", "MCP2S/nForce2 400")],
      notes="MCP04/CK804/MCP51 share the upstream DEVICE_NFORCE layout; separate row audio.nvidia.mcp."),
    F("audio.nvidia.mcp", "audio", "NVIDIA MCP04 / CK804 (nForce4) / MCP51 audio", "ac97",
      {"audio_playback": fn("implemented", "DEVICE_NFORCE transport and firmware pin/bitmap route proof (docs/validation/fx-audioroute.md)"),
       "audio_capture": fn("implemented", "shared AC97 copied capture")},
      source=AC97, ids=[I("10de", "003a", "MCP04"), I("10de", "0059", "CK804"), I("10de", "026b", "MCP51")],
      notes="Host register models only; analogue/IRQ/firmware qualification requires real boards or tester logs."),
    F("audio.intel.ich-esb-440mx", "audio", "Intel 6300ESB / ICH6 / ICH7 / ESB2 and 440MX AC'97", "ac97",
      {"audio_playback": fn("implemented", "D30IP/D30IR firmware routing; 6300ESB D31:F5; 440MX UC DMA cache lease (docs/validation/fx-audioroute.md)"),
       "audio_capture": fn("implemented", "copied capture, 440MX UC DMA cache lease")},
      source=AC97, ids=[I("8086", "25a6", "6300ESB"), I("8086", "266e", "ICH6"), I("8086", "27de", "ICH7"), I("8086", "2698", "ESB2"),
                        I("8086", "7195", "440MX")],
      notes="Host register/cache models only; real 440MX erratum relief and firmware routes need boards/tester logs."),
    F("audio.amd.amd768-8111", "audio", "AMD-768 / AMD-8111 AC'97", "ac97",
      {"audio_playback": fn("implemented", "DEVICE_INTEL layout with amd756/8111 PIRQ readback (docs/validation/fx-audioroute.md)"),
       "audio_capture": fn("implemented", "shared AC97 copied capture")},
      source=AC97, ids=[I("1022", "7445", "AMD-768"), I("1022", "746d", "AMD-8111")],
      notes="Host router/transport fixtures only; board/tester IRQ and analogue evidence outstanding."),
    F("audio.ali.m5455", "audio", "ALi M5455 AC'97", "ac97",
      {"audio_playback": fn("implemented", "intel8x0 ALi layout"), "audio_capture": fn("implemented", "shared AC'97 capture path")},
      source=AC97, ids=[I("10b9", "5455", "M5455")]),
    F("audio.ac97.codecs", "audio", "AC'97 codecs (AD188x/198x, ALC65x/85x, CMI9738/9, CS4297A/4299, VT1616, STAC97xx, WM97xx)", "ac97",
      {"audio_playback": fn("implemented", "per-codec quirk tables + generic fallback (ac97_codec.c, Linux v6.12 ac97_patch.c)")},
      source=Source("codec", DR + "ac97_codec.c"), bus="ac97",
      notes="Codec IDs are AC'97 registers 7Ch/7Eh, not PCI IDs; the device inventory does not report them yet, so bundles cannot attribute evidence to a codec."),
    F("audio.creative.sb16", "audio", "Creative Sound Blaster 16 (ISA)", "sb16",
      {"audio_playback": fn("implemented", "physical ISA DSP/DMA engine; fixed fallback resources must match the board"),
       "audio_capture": fn("implemented", "16-bit ADC on DMA5 with copied capture (sb16.c sb_input_*)")},
      ids=[L("sb16", "Sound Blaster 16 (legacy ISA)")] + [L("sb16-pnp-"+x.lower(), "ISA PnP card " + x + " (logical IDs verified by upstream table)") for x in ['CTLXXXX', 'CTL0024', 'CTL0025', 'CTL0026', 'CTL0027', 'CTL0028', 'CTL0029', 'CTL002a', 'CTL002b', 'CTL002c', 'CTL0035', 'CTL0039', 'CTL0042', 'CTL0043', 'CTL0044', 'CTL0045', 'CTL0046', 'CTL0047', 'CTL0048', 'CTL0051', 'CTL0054', 'CTL0070', 'CTL0080', 'CTL0086', 'CTL009a', 'CTL009c', 'CTL009d', 'CTL009e', 'CTL009f', 'CTL00b2', 'CTL00c1', 'CTL00c3', 'CTL00c5', 'CTL00c7', 'CTL00e4', 'CTL00e9', 'CTL00ed', 'CTL00f0', 'tBA03b0']], bus="legacy",
      notes="Jumpered fallback and complete Linux v6.12 ISA PnP/SB16 tables; PnP cards must permit the exclusively claimed 220h/IRQ5/DMA1/DMA5 tuple. EMU8000/EMUX native MIDI with optional user-owned SFNT bank; no AWE suspend support upstream. See fx-audiomore validation."),
    F("audio.ess.maestro", "audio", "ESS Maestro-1 / Maestro-2 / Maestro-2E", "maestro",
      {"audio_playback": fn("implemented", "codec/APU/WaveCache engine (Linux v6.12 es1968.c)"),
       "audio_capture": fn("implemented", "recording and resume present")},
      source=M(DR + "maestro.c", "maestro_match"),
      ids=[I("1285", "0100", "Maestro-1"), I("125d", "1968", "Maestro-2"), I("125d", "1978", "Maestro-2E")],
      notes="Maestro3/Allegro: audio.ess.maestro3; Solo-1: audio.ess.solo1; ISA AudioDrive chips have no driver."),
    F("audio.ess.maestro3", "audio", "ESS Maestro3 / Allegro / Canyon3D-2", "maestro3",
      {"audio_playback": fn("implemented", "unmodified Linux v6.12 sound/pci/maestro3.c + ASSP firmware over native glue (docs/design/fx-audioqual-maestro3.md)"),
       "audio_capture": fn("implemented", "upstream ADC1 client, copied capture")},
      source=M(DR + "maestro3/native.c", "maestro3_match", ops=("case",)),
      ids=[I("125d", "1988", "Allegro-1 (ES1988)"), I("125d", "1989", "Allegro (ES1989)"), I("125d", "1990", "Canyon3D-2LE"),
           I("125d", "1992", "Canyon3D-2"), I("125d", "1998", "Maestro3 (ES1998)"), I("125d", "1999", "Maestro3-1"),
           I("125d", "199a", "Maestro3 HW"), I("125d", "199b", "Maestro3-2")],
      upstream="Linux v6.12 sound/pci/maestro3.c (git blob f4d21197); linux-firmware 20241110 ess/maestro3_assp_*.fw",
      notes="Hardware-volume buttons only reset their counters (no ALSA control table); MPU-401 is not enabled upstream either."),
    F("audio.ess.solo1", "audio", "ESS Solo-1 (ES1938/ES1946/ES1969)", "audiomore",
      {"audio_playback": fn("implemented", "complete Linux v6.12 es1938.c with native cyclic DMA"),
       "audio_capture": fn("implemented", "upstream ADC and one-byte-skew copy callback")},
      source=T(DR + "audiomore/native.c", "audiomore_ids"), ids=[I("125d", "1969", "Solo-1")],
      upstream="Linux v6.12 sound/pci/es1938.c",
      notes="Upstream OPL3/MPU401/gameport and PM callbacks compiled; host evidence only, boards unqualified."),
    F("audio.ensoniq.es1370", "audio", "Ensoniq AudioPCI ES1370", "es137x",
      {"audio_playback": fn("implemented", "DAC/AK4531 cyclic DMA (Linux v6.12 ens1370.c)"),
       "audio_capture": fn("implemented", "complete Linux v6.12 AudioPCI ADC over native glue (fx-audiotrident)")},
      source=T("third_party/linux-audiotrident/upstream/sound/pci/ens1370.c", "snd_audiopci_ids"), ids=[I("1274", "5000", "ES1370")]),
    F("audio.ensoniq.es1371", "audio", "Ensoniq/Creative ES1371 / ES1373 / CT5880", "es137x",
      {"audio_playback": fn("implemented", "SRC/AC'97 engine (Linux v6.12 ens1371.c)"),
       "audio_capture": fn("implemented", "complete Linux v6.12 AudioPCI ADC over native glue (fx-audiotrident)")},
      source=T("third_party/linux-audiotrident/upstream/sound/pci/ens1370.c", "snd_audiopci_ids"), ids=[I("1274", "1371", "ES1371/ES1373"), I("1274", "5880", "CT5880")]),
    F("audio.yamaha.ymfpci", "audio", "Yamaha DS-XG YMF724 / 740 / 744 / 754", "ymfpci",
      {"audio_playback": fn("implemented", "YMFPCI engine with vendored microcode (third_party/yamaha)"),
       "audio_capture": fn("implemented", "capture/restore/release present")},
      source=M(DR + "ymfpci.c", "ymfpci_match", ops=("case",)),
      ids=[I("1073", "0004", "YMF724"), I("1073", "000d", "YMF724F"), I("1073", "000a", "YMF740"), I("1073", "000c", "YMF740C"),
           I("1073", "0010", "YMF744"), I("1073", "0012", "YMF754")]),
    F("audio.via.82xx", "audio", "VIA VT82C686 / VT8233 / VT8233A / VT8235 / VT8237 AC'97", "via82xx",
      {"audio_playback": fn("implemented", "VT82C686/VT8233-class engines (Linux v6.12 via82xx.c)"),
       "audio_capture": fn("implemented", "capture present")},
      source=M(DR + "via82xx.c", "via82xx_match"),
      ids=[I("1106", "3058", "VT82C686"), I("1106", "3059", "VT8233-class (all revisions)")],
      notes="Linux via823x_cards: 10h pre-8233, 20h VT8233C, 30h VT8233, 40h VT8233A, 50h VT8235, 60h VT8237, 70h VT8251; unknown revisions use VT8233. Host admission covers every revision byte; board/tester evidence remains required."),
    F("audio.cmedia.cmipci", "audio", "C-Media CMI8338 / CMI8738", "cmipci",
      {"audio_playback": fn("implemented", "PCI DMA + mixer (Linux v6.12 cmipci.c)"), "audio_capture": fn("implemented", "capture present")},
      source=M(DR + "cmipci.c", "cmipci_match"),
      ids=[I("13f6", "0100", "CMI8338A"), I("13f6", "0101", "CMI8338B"), I("13f6", "0111", "CMI8738"), I("13f6", "0112", "CMI8738B"),
           I("10b9", "0111", "CMI8738 (ALi vendor ID)")]),
    F("audio.crystal.cs46xx", "audio", "Cirrus Logic/Crystal CS4280 / CS4612 / CS4615 (SoundFusion)", "crystal",
      {"audio_playback": fn("implemented", "Linux v6.12 cs46xx/ with NEW_DSP firmware over native glue (third_party/linux-crystal)"),
       "audio_capture": fn("implemented", "upstream capture PCM, copied capture")},
      source=M(DR + "crystal/native.c", "crystal_match"),
      ids=[I("1013", "6001", "CS4280/CS4610"), I("1013", "6003", "CS4612/CS4614/CS4622/CS4624/CS4630"), I("1013", "6004", "CS4615")],
      upstream="Linux v6.12 sound/pci/cs46xx"),
    F("audio.crystal.cs4281", "audio", "Cirrus Logic/Crystal CS4281", "crystal",
      {"audio_playback": fn("implemented", "Linux v6.12 sound/pci/cs4281.c over native glue (third_party/linux-crystal)"),
       "audio_capture": fn("implemented", "upstream capture PCM, copied capture")},
      source=M(DR + "crystal/native.c", "crystal_match"), ids=[I("1013", "6005", "CS4281")],
      upstream="Linux v6.12 sound/pci/cs4281.c"),
    F("audio.creative.emu10k1", "audio", "Creative SB Live! / Audigy / Audigy 2 and ZS", "emu10k1",
      {"audio_playback": fn("implemented", "complete Linux v6.12 EMU10K1 core, FX8010 default DSP patch and P16V 24-bit playback; host model"),
       "audio_capture": fn("implemented", "upstream ADC PCM through native copied capture; host model")},
      source=M(DR + "emu10k1/native.c", "emu10k1_match"), ids=[I("1102", "0002", "EMU10K1"), I("1102", "0004", "Audigy / Audigy 2 / ZS, ordered upstream subsystem/revision table")],
      upstream="Linux v6.12 sound/pci/emu10k1/ (complete directory, third_party/linux-emu10k1)",
      notes="Host evidence only; analog routing, shared INTx and power need boards/tester logs. Professional E-MU FPGA boards require separately supplied firmware; no hardware legacy SB emulation."),
    F("audio.creative.audigy2-value", "audio", "Creative Audigy 2 Value / Audigy 4 (CA0108)", "emu10k1",
      {"audio_playback": fn("implemented", "upstream CA0108/P17V initialization, DSP and PCM; host model"),
       "audio_capture": fn("implemented", "upstream ADC PCM and mixer; copied capture host model")},
      source=M(DR + "emu10k1/native.c", "emu10k1_match"), ids=[I("1102", "0008", "Audigy 2 Value SB0400 / CA0108")],
      upstream="Linux v6.12 sound/pci/emu10k1/",
      notes="Not CA0106 (1102:0007); no physical qualification claimed."),
    F("audio.creative.emu10k1x", "audio", "Creative Dell Sound Blaster Live! (EMU10K1X)", "emu10k1",
      {"audio_playback": fn("implemented", "complete upstream emu10k1x.c, native stereo PCM"),
       "audio_capture": fn("implemented", "upstream capture PCM through native copied capture")},
      source=M(DR + "emu10k1/native.c", "emu10k1_match"), ids=[I("1102", "0006", "EMU10K1X")],
      upstream="Linux v6.12 sound/pci/emu10k1/emu10k1x.c",
      notes="Separate engine with no FX8010 DSP; board/tester evidence still needed."),
    F("audio.ectiva.ev1938", "audio", "Ectiva EV1938 (ES1371 clone)", "es137x",
      {"audio_playback": fn("implemented", "complete Linux v6.12 CHIP1371: EV_1938_CODEC_MAGIC and revision quirks (fx-audiotrident)"),
       "audio_capture": fn("implemented", "complete upstream capture through copied native input (fx-audiotrident)")},
      source=T("third_party/linux-audiotrident/upstream/sound/pci/ens1370.c", "snd_audiopci_ids"), ids=[I("1102", "8938", "EV1938")],
      upstream="Linux v6.12 sound/pci/ens1371.c (ens1370.c with CHIP1371)"),
    F("audio.aureal.vortex1", "audio", "Aureal AU8820", "audiomore",
      {"audio_playback": fn("implemented", "complete Linux v6.12 au8820.c and shared au88x0 sources"),
       "audio_capture": fn("implemented", "upstream ADC client over native capture service")},
      source=T(DR + "audiomore/native.c", "audiomore_ids"), ids=[I("12eb", "0001", "AU8820")],
      upstream="Linux v6.12 sound/pci/au88x0/",
      notes="Host model only. Exact upstream VIA/AMD AGP bridge workaround uses a shared PCI CPU-access lease with masked restoration. No upstream PM callbacks; native resume rebuilds and proves DMA."),
    F("audio.aureal.vortex2", "audio", "Aureal AU8830", "audiomore",
      {"audio_playback": fn("implemented", "complete Linux v6.12 au8830.c and shared au88x0 sources"),
       "audio_capture": fn("implemented", "upstream ADC client over native capture service")},
      source=T(DR + "audiomore/native.c", "audiomore_ids"), ids=[I("12eb", "0002", "AU8830")],
      upstream="Linux v6.12 sound/pci/au88x0/",
      notes="Host model only. Exact upstream VIA/AMD AGP bridge workaround uses a shared PCI CPU-access lease with masked restoration. No upstream PM callbacks; native resume rebuilds and proves DMA."),
    F("audio.aureal.advantage", "audio", "Aureal AU8810", "audiomore",
      {"audio_playback": fn("implemented", "complete Linux v6.12 au8810.c and shared au88x0 sources"),
       "audio_capture": fn("implemented", "upstream ADC client over native capture service")},
      source=T(DR + "audiomore/native.c", "audiomore_ids"), ids=[I("12eb", "0003", "AU8810")],
      upstream="Linux v6.12 sound/pci/au88x0/",
      notes="Host model only. Exact upstream VIA/AMD AGP bridge workaround uses a shared PCI CPU-access lease with masked restoration. No upstream PM callbacks; native resume rebuilds and proves DMA."),
    F("audio.trident.4dwave", "audio", "Trident 4DWave DX / NX", "trident",
      {"audio_playback": fn("implemented", "Trident DX/NX engine (Linux v6.12 trident/)"), "audio_capture": fn("implemented", "capture present")},
      source=T("third_party/linux-audiotrident/upstream/sound/pci/trident/trident.c", "snd_trident_ids"), ids=[I("1023", "2000", "4DWave DX"), I("1023", "2001", "4DWave NX")],
      notes="SiS 7018 (same upstream trident driver, SiS init path) is audio.sis.7018."),
    F("audio.sis.7018", "audio", "SiS 7018 (Trident-derived) audio", "trident",
      {"audio_playback": fn("implemented", "complete Linux v6.12 Trident SI7018 reset, AC97 and PCM paths (fx-audiotrident)"),
       "audio_capture": fn("implemented", "complete upstream capture through copied native input (fx-audiotrident)")},
      source=T("third_party/linux-audiotrident/upstream/sound/pci/trident/trident.c", "snd_trident_ids"), ids=[I("1039", "7018", "SI7018")],
      upstream="Linux v6.12 sound/pci/trident/"),
    F("audio.ali.m5451", "audio", "ALi M5451", "ali5451",
      {"audio_playback": fn("implemented", "ALi5451 engine (Linux v6.12 ali5451/)"), "audio_capture": fn("implemented", "capture present")},
      source=M(DR + "ali5451.c", "ali5451_match", ops=("ne",)), ids=[I("10b9", "5451", "M5451")]),
    # ---------------- network
    # fx-ndis: installed-package opportunities, not an admission table.
    F("net.ndis.intel-e100-other", "network", "Intel PRO/100 additional INF IDs", "ndis",
      {"network": fn("partial", "INF selection and isolated NT5 host; original-package limits and runtime traffic remain (docs/design/ndis-pack-inventory.md)")},
      ids=[I("8086", "103c"), I("8086", "103d"), I("8086", "103e"), I("8086", "1050"), I("8086", "1051"), I("8086", "1052"), I("8086", "1053"), I("8086", "1054"), I("8086", "1055"), I("8086", "1056"), I("8086", "1057"), I("8086", "2449")],
      notes="Native drivers keep priority. No per-binary evidence gate; actual imports, resource checks and functional bring-up decide. No board success recorded."),
    F("net.ndis.intel-e1000-other", "network", "Intel PRO/1000 additional INF IDs", "ndis",
      {"network": fn("partial", "INF selection and isolated NT5 host; original-package limits and runtime traffic remain (docs/design/ndis-pack-inventory.md)")},
      ids=[I("8086", "1000"), I("8086", "1001"), I("8086", "1004"), I("8086", "1008"), I("8086", "1009"), I("8086", "100c"), I("8086", "100d"), I("8086", "1010"), I("8086", "1011"), I("8086", "1012"), I("8086", "1013")],
      notes="Native drivers keep priority. No per-binary evidence gate; actual imports, resource checks and functional bring-up decide. No board success recorded."),
    F("net.ndis.3com-typhoon", "network", "3Com 3CR990 Typhoon", "ndis",
      {"network": fn("partial", "INF selection and isolated NT5 host; original-package limits and runtime traffic remain (docs/design/ndis-pack-inventory.md)")},
      ids=[I("10b7", "9902"), I("10b7", "9903"), I("10b7", "9904"), I("10b7", "9905"), I("10b7", "9908"), I("10b7", "9909")],
      notes="Native drivers keep priority. No per-binary evidence gate; actual imports, resource checks and functional bring-up decide. No board success recorded."),
    F("net.ndis.broadcom-netxtreme", "network", "Broadcom early NetXtreme", "ndis",
      {"network": fn("partial", "INF selection and isolated NT5 host; original-package limits and runtime traffic remain (docs/design/ndis-pack-inventory.md)")},
      ids=[I("14e4", "1644"), I("14e4", "1645"), I("14e4", "1646"), I("14e4", "1647"), I("14e4", "1648"), I("14e4", "1653")],
      notes="Native drivers keep priority. No per-binary evidence gate; actual imports, resource checks and functional bring-up decide. No board success recorded."),
    F("net.ndis.syskonnect-genesis", "network", "SysKonnect Genesis", "ndis",
      {"network": fn("partial", "INF selection and isolated NT5 host; original-package limits and runtime traffic remain (docs/design/ndis-pack-inventory.md)")},
      ids=[I("1148", "4300")],
      notes="Native drivers keep priority. No per-binary evidence gate; actual imports, resource checks and functional bring-up decide. No board success recorded."),
    F("net.ndis.accton-1216", "network", "3M VOL-N100VF+TX / Accton", "ndis",
      {"network": fn("partial", "INF selection and isolated NT5 host; original-package limits and runtime traffic remain (docs/design/ndis-pack-inventory.md)")},
      ids=[I("1113", "1216")],
      notes="Native drivers keep priority. No per-binary evidence gate; actual imports, resource checks and functional bring-up decide. No board success recorded."),
    F("net.intel.e100", "network", "Intel PRO/100 (8255x)", "e100",
      {"network": fn("implemented", "native e100 with firmware/rings/MII (Linux v6.12 e100.c)")},
      source=M(DR + "net_e100.c", "e100_match"), vendor="8086", select=["0000-ffff"]),
    F("net.intel.e1000", "network", "Intel PRO/1000 (8254x)", "e1000",
      {"network": fn("implemented", "native e1000 (Linux v6.12 e1000/)")},
      source=M(DR + "net_e1000.c", "e1_match"), vendor="8086", select=["0000-ffff"]),
    F("net.realtek.8139", "network", "Realtek RTL8139 / 8139C / 8139D", "rtl8139",
      {"network": fn("implemented", "native ring driver (Linux v6.12 8139too.c)")},
      source=M(DR + "net_rtl8139.c", "rtl_match"), ids=[I("10ec", "8139", "RTL8139 C-mode", rev="00-1f")]),
    F("net.realtek.8169", "network", "Realtek RTL8169 / 8110 PCI and first RTL8168 PCIe MAC", "r8169",
      {"network": fn("implemented", "Linux v6.12 MAC 02-06/11 plus historical MAC 01/TBI PHY/start/DMA path; exact XID and applicable PHY/TBI required")},
      source=M(DR + "net_r8169.c", "r69_match"),
      ids=[I("10ec", "8169", "RTL8169/8110S"), I("10ec", "8167", "RTL8169SC/8110SC"), I("10ec", "8129", "RTL8129 class"),
           I("1186", "4300", "D-Link DGE-528T"), I("1186", "4302", "D-Link DGE-530T rev C"), I("1259", "c107", "Allied Telesyn"),
           I("16ec", "0116", "USR997902"), I("1737", "1032", "Linksys EG1032 v3", sv="ffff", sd="0024"),
           I("10ec", "8168", "RTL8168 XID 300 only"), I("10ff", "8168", "NCube XID 300 only"),
           I("0001", "8168", "XID 300 only", sv="ffff", sd="2410")],
      notes="Only first PCIe MAC 11 (XID 300/7c8) admitted on 8168 identities; other PCIe revisions remain absent. Original 2004 RTL8168/8111 part/XID correspondence remains unproved. Subsystem vendor ffff means any.",
      upstream="Linux v6.12 drivers/net/ethernet/realtek/r8169_main.c"),
    F("net.3com.3c90x", "network", "3Com 3c905B / 3c905C / 3c920", "3c90x",
      {"network": fn("implemented", "native 3c90x (Linux v6.12 3c59x.c)")},
      source=M(DR + "net_3c90x.c", "xl_match"), ids=[I("10b7", "9050", "3c905 (Boomerang)"), I("10b7", "9055", "3c905B"),
                                                     I("10b7", "9200", "3c905C")]),
    F("net.dec.tulip", "network", "DEC 21140 / 21143 (Tulip)", "tulip",
      {"network": fn("implemented", "native tulip, exact matches only (Linux v6.12 tulip/)")},
      source=M(DR + "net_tulip.c", "tu_match"), ids=[I("1011", "0009", "21140"), I("1011", "0019", "21142/21143")]),
    F("net.ne2000.pci", "network", "NE2000-compatible PCI (Realtek RTL8029)", "ne2000",
      {"network": fn("implemented", "native NE2000 PCI path (Linux v6.12 ne2k-pci.c)")},
      source=M(DR + "net_ne2000.c", "ne_match"), ids=[I("10ec", "8029", "RTL8029(AS)")]),
    F("net.via.rhine", "network", "VIA Rhine / Rhine II / Rhine III", "rhine",
      {"network": fn("implemented", "native Rhine (Linux v6.12 via-rhine.c)")},
      source=M(DR + "net_rhine.c", "rh_match"), ids=[I("1106", "3043", "VT86C100A Rhine"), I("1106", "3065", "VT6102 Rhine II"),
                                                     I("1106", "3106", "VT6105 Rhine III")]),
    F("net.sis.900", "network", "SiS 900 / 7016", "sis900",
      {"network": fn("implemented", "Linux v6.12 sis900 MAC/PHY/DMA platform port")},
      source=M(DR + "net_sis900.c", "sis_match"),
      ids=[I("1039", "0900", "SiS900"), I("1039", "7016", "SiS7016")], upstream="Linux v6.12 sis900.c"),
    F("net.nvidia.forcedeth", "network", "NVIDIA nForce / nForce2 / nForce3 / CK804 / MCP04 Ethernet", "forcedeth",
      {"network": fn("implemented", "Linux v6.12 forcedeth 0.64, all eleven MACs through MCP04, descriptor v1/v2/v3")},
      source=M(DR + "net_forcedeth.c", "nf_match"),
      ids=[I("10de", "01c3", "nForce"), I("10de", "0066", "nForce2"), I("10de", "00d6", "nForce2 (MCP2A)"), I("10de", "0086", "nForce3"),
           I("10de", "008c", "nForce3 (MCP2S)"), I("10de", "00e6", "nForce3 250"), I("10de", "00df", "nForce3 250"),
           I("10de", "0056", "CK804"), I("10de", "0057", "CK804"), I("10de", "0037", "MCP04"), I("10de", "0038", "MCP04")],
      notes="MCP51 (0268) and later are after 2004 and outside this row.", upstream="Linux v6.12 forcedeth.c"),
    F("net.nvidia.forcedeth-later", "network", "NVIDIA MCP51 and later Ethernet (outside baseline)", "",
      {"network": fn("absent", "later silicon; no platform sequences ported")},
      source=UP("third_party/linux-forcedeth/forcedeth.c", "pci_tbl", "Linux v6.12 forcedeth 0.64, pinned original"),
      ids=[I("10de", "0268", "MCP51"),
           I("10de", "0269", "MCP51"),
           I("10de", "0372", "MCP55"),
           I("10de", "0373", "MCP55"),
           I("10de", "03e5", "MCP61"),
           I("10de", "03e6", "MCP61"),
           I("10de", "03ee", "MCP61"),
           I("10de", "03ef", "MCP61"),
           I("10de", "0450", "MCP65"),
           I("10de", "0451", "MCP65"),
           I("10de", "0452", "MCP65"),
           I("10de", "0453", "MCP65"),
           I("10de", "054c", "MCP67"),
           I("10de", "054d", "MCP67"),
           I("10de", "054e", "MCP67"),
           I("10de", "054f", "MCP67"),
           I("10de", "07dc", "MCP73"),
           I("10de", "07dd", "MCP73"),
           I("10de", "07de", "MCP73"),
           I("10de", "07df", "MCP73"),
           I("10de", "0760", "MCP77"),
           I("10de", "0761", "MCP77"),
           I("10de", "0762", "MCP77"),
           I("10de", "0763", "MCP77"),
           I("10de", "0ab0", "MCP79"),
           I("10de", "0ab1", "MCP79"),
           I("10de", "0ab2", "MCP79"),
           I("10de", "0ab3", "MCP79"),
           I("10de", "0d7d", "MCP89")],
      upstream="Linux v6.12 drivers/net/ethernet/nvidia/forcedeth.c, complete pci_tbl",
      notes="All remaining upstream pci_tbl entries. No 1998-2004 MAC is hidden here; no hardware qualification claimed."),
    F("net.realtek.r8169-later", "network", "Realtek r8169 later PCIe families (unported)", "",
      {"network": fn("absent", "Later PCIe paths and firmware sequences not ported; see docs/design/rtl8169-port.md")},
      source=UP("third_party/linux-r8169-6.12/upstream/r8169_main.c", "rtl8169_pci_tbl", "Linux v6.12 pinned original"),
      ids=[I("10ec", "2502"), I("10ec", "2600"), I("10ec", "8136"), I("10ec", "8161"), I("10ec", "8162"),
           I("10ec", "8125"), I("10ec", "8126"), I("10ec", "3000")],
      upstream="Linux v6.12 drivers/net/ethernet/realtek/r8169_main.c, rtl_chip_infos and rtl8169_pci_tbl",
      notes="Absent named rtl_chip_infos MAC records: 07,08,09,10,14,17,18,19,20,21,22,23,24,25,26,28,29,30,31,32,33,34,35,36,37,38,39,40,42,43,44,46,48,51,52,53,61,63,65,66. Exact names and firmware operands: docs/design/rtl8169-port.md#complete-named-chip-accounting. Later XIDs sharing implemented PCI identities remain absent. Historical MAC 01/TBI is adapted separately in the implemented row."),
    F("net.amd.pcnet", "network", "AMD PCnet-PCI / PCnet-FAST (79C97x)", "pcnet",
      {"network": fn("implemented", "native PCnet (Linux v6.12 pcnet32.c)")},
      source=M(DR + "net_pcnet.c", "pc_match"), ids=[I("1022", "2000", "79C970/79C97x")]),
    # fx-netport2: compiled units and remaining source-only families. Host
    # models establish code behaviour, never physical qualification.
    F("net.realtek.8139cp", "network", "Realtek RTL8139C+", "8139cp",
      {"network": fn("implemented", "complete Linux v6.12 unit; EEPROM/PHY/rings/IRQ/unload chip model")},
      source=M(DR + "netlinux/8139cp.c", "nlc_cp_match"), ids=[I("10ec", "8139", "RTL8139C+", rev="20-ff")],
      notes="C-mode owns revisions 00-1f. TTTech MC322 is not admitted.", upstream="Linux v6.12 realtek/8139cp.c"),
    F("net.natsemi.dp83815", "network", "National Semiconductor DP83815/DP83816", "natsemi",
      {"network": fn("implemented", "complete Linux v6.12 unit; EEPROM/integrated PHY/rings/read-clear IRQ/unload chip model")},
      source=M(DR + "netlinux/natsemi.c", "nlc_ns_match"), ids=[I("100b", "0020", "DP83815/DP83816")],
      notes="External-PHY Aculab subsystem remains without chip-model evidence.", upstream="Linux v6.12 natsemi/natsemi.c"),
    F("net.smsc.epic100", "network", "SMSC EPIC/100 and EPIC/C", "epic100",
      {"network": fn("implemented", "complete Linux v6.12 unit; MAC/MDIO/rings/W1C IRQ/unload chip model")},
      source=M(DR + "netlinux/epic100.c", "nlc_epic_match"), ids=[I("10b8", "0005", "83c170"),I("10b8", "0006", "83c175")],
      notes="Host model exercises 83c170 with MII; 83c175 and no-MII subsystem need separate evidence.", upstream="Linux v6.12 smsc/epic100.c"),
    F("net.via.velocity", "network", "VIA Velocity VT6122", "via-velocity",
      {"network": fn("implemented", "complete Linux v6.12 unit; MDIO/rings/set-clear registers/W1C IRQ/unload chip model")},
      source=M(DR + "netlinux/via_velocity.c", "nlc_velocity_match"), ids=[I("1106", "3119", "VT6122")],
      notes="PCI native owner handles stop/reprobe; Linux platform/Device Tree and Linux PM callbacks are not exposed.", upstream="Linux v6.12 via/via-velocity.c"),
    F("net.broadcom.b44", "network", "Broadcom BCM4401", "b44",
      {"network": fn("implemented", "complete Linux v6.12 unit; PCI SSB/SPROM/PHY/rings/IRQ/unload and native power chip models")},
      source=M(DR + "netlinux/b44.c", "nlc_b44_match"),
      ids=[I("14e4", "4401"),I("14e4", "4402"),I("14e4", "170c")],
      notes="PCI BCM4401 only; SPROM revisions 1/2 with valid CRC/MAC; four RX and three TX pending. BCM47xx SoC and switch pseudo-PHY are not exposed.",
      upstream="Linux v6.12 broadcom/b44.c; private PCI SSB services"),
    F("net.marvell.skge", "network", "Marvell Yukon / SysKonnect skge", "skge",
      {"network": fn("implemented", "complete Linux v6.12 unit; independent dual-port DMA/PHY/IRQ/filter/power/unload chip models")},
      source=UP("third_party/linux-netport2-6.12/marvell/skge.c", "skge_id_table", "Linux v6.12 donor via netlinux/skge.c; 1186:4302 removed by upstream d01103fdcb87"),
      ids=[I("1148", "4320"),I("11ab", "4320"),I("10b7", "1700"),I("10b7", "80eb"),
           I("1186", "4b01"),I("1186", "4c00"),I("11ab", "5005"),I("1371", "434e"),
           I("1737", "1064"),I("1737", "1032",sv="ffff",sd="0015")],
      notes="Yukon, Yukon-Lite and Yukon-LP; CONFIG_SKGE_GENESIS disabled. Two ports share one seven-page arena and IRQ; ordinary NETIF_MAX applies.",
      upstream="Linux v6.12 marvell/skge.c and skge.h"),
    F("net.marvell.sky2", "network", "Marvell Yukon-2 sky2", "sky2",
      {"network": fn("implemented", "complete Linux v6.12 unit; dual-port list/status rings, PHY/IRQ/filter/power/unload chip models")},
      source=UP("third_party/linux-netport2-6.12/marvell/sky2.c", "sky2_id_table", "Linux v6.12 donor via netlinux/sky2.c"),
      ids=[I("11ab", "4362"),I("11ab", "4361")],
      notes="Host models cover Yukon-XL, EC and EX. Other donor chip variants lack separate model evidence. Native faults retain shared DMA instead of the independent donor restart.",
      upstream="Linux v6.12 marvell/sky2.c and sky2.h"),
    F("net.3com.3c509", "network", "ISA 3Com EtherLink III", "3c509",
      {"network": fn("implemented", "complete Linux v6.12 unit; shared ISA PnP leases, PIO FIFO/IRQ/link/filter/power/unload models")},
      source=UP("third_party/linux-netport2-6.12/3com/3c509.c", "el3_pnp_ids", "Linux v6.12 complete donor through netlinux ISA wrapper"),
      ids=[L("3c509", "TCM5090/5091/5094/5095/5098 and PNP80f7/80f8")],bus="legacy", notes="PnP logical IDs only; no unleased ISA contention scan or EISA probe. Link modeled on 10baseT."),
    F("net.3com.3c515", "network", "ISA 3Com Fast EtherLink 3c515", "3c515",
      {"network": fn("implemented", "complete Linux v6.12 unit; ISA PnP/cascade, PIO/fragment/ring DMA, IRQ/power/fault chip models")},
      source=UP("third_party/linux-netport2-6.12/3com/3c515.c", "corkscrew_isapnp_adapters", "Linux v6.12 complete donor through netlinux ISA wrapper"),
      ids=[L("3c515", "TCM5051")],bus="legacy", notes="TCM5051, ISA cascade channels 5-7. RX/TX rings 8/4; checked 24-bit mappings, PIO fallback when the low DMA arena is unavailable. Descriptor and fragment modes have host evidence, not physical qualification."),
    F("net.ne2000.isapnp", "network", "ISA PnP NE2000 clones", "ne-isapnp",
      {"network": fn("implemented", "complete Linux v6.12 ne/lib8390 units; shared ISA PnP, PIO remote DMA, ring/IRQ/filter/power/unload models")},
      source=UP("third_party/linux-netport2-6.12/8390/ne.c", "isapnp_clone_list", "Linux v6.12 complete donor through netlinux ISA wrapper"),
      ids=[L("ne-isapnp", "AXE2011, EDI0216 and PNP80d6")],bus="legacy", notes="16-bit NE2000 remote-DMA/ring model. Link is reported unknown; no universal link sensor exists. No broad ISA probe."),
    # ---------------- ATA
    F("storage.sata.libata", "storage", "SATA controllers (2002-2004): SiI, VIA, NVIDIA, SiS, ULi, K2, Promise and Intel IDE/AHCI", "sata-libata",
      {"ata_modes": fn("implemented", "Linux v6.12 controller register/packet adaptations; native ATA disk PIO/DMA, shared block queue/cache and RAID screening (fx-sata)")},
      source=T(DR + "sata_controller.c", "sata_ids"),
      ids=[I(v,d) for v,ds in (
          ("1095",("3112","3512","3114")), ("1106",("3149","3249")),
          ("10de",("008e","00e3","00ee","0054","0055","0036","003e")),
          ("1039",("0180","0181")), ("10b9",("5287","5289")), ("1166",("0240",)),
          ("105a",("3371","3373","3375","3376","3570","3571","3574","3577","3d73","3d75")),
          ("8086",("24d1","24df","25a3","25b0","2651","2652","2653","27c1","27c5"))) for d in ds],
      upstream="Linux v6.12 drivers/ata, SHA-256 pins in third_party/linux-sata/UPSTREAM.json",
      notes="PCI class/personality gates in sata_match. ATA fixed disks, 512-byte logical sectors, no NCQ/PMP/ATAPI or suspend replay. Combined ICH/SiS and optional VIA/Promise PATA channels use donor timings/cable limits. Host register models do not establish hardware qualification."),
    F("storage.intel.piix", "storage", "Intel PIIX / PIIX3 / PIIX4 / ICH0-ICH6 IDE", "ata (chipset: piix)",
      {"ata_modes": fn("implemented", "PIO, bus-master DMA and chipset timings; PIIX3 no UDMA, 450NX erratum refused (ata_piix.c)")},
      source=M(DR + "ata_piix.c", "ata_piix_detect", ops=("case",), vendor_lhs=None), vendor="8086", select=["0000-ffff"],
      notes="UDMA ceiling per ID: see ata_piix_detect; 7010 (PIIX3) runs multiword DMA/PIO only."),
    F("storage.via", "storage", "VIA VT82C586 / 596 / 686 / 8231 / 8233 / 8235 / 8237 IDE", "ata (chipset: via)",
      {"ata_modes": fn("implemented", "bridge-keyed timings and UDMA ceilings (ata_via.c, Linux v6.12 pata_via.c)")},
      source=M(DR + "ata_via.c", "ata_via_detect", lhs="s->pci->device", ops=("ne",), vendor_lhs=None),
      ids=[I("1106", "0571", "VT82C586/686/823x IDE"), I("1106", "1571", "VT82C416/VT8235 IDE")]),
    F("storage.sis", "storage", "SiS 5513 IDE (5513 through 965 bridges)", "ata (chipset: sis)",
      {"ata_modes": fn("implemented", "bridge-keyed timings (ata_sis.c, Linux v6.12 pata_sis.c)")},
      source=M(DR + "ata_sis.c", "ata_sis_detect", lhs="s->pci->device", ops=("ne",), vendor_lhs=None), ids=[I("1039", "5513", "SiS5513 IDE")]),
    F("storage.ali", "storage", "ALi M5229 IDE", "ata (chipset: ali)",
      {"ata_modes": fn("implemented", "timing/cable handling (ata_ali.c, Linux v6.12 pata_ali.c)")},
      source=M(DR + "ata_ali.c", "ata_ali_detect", lhs="s->pci->device", ops=("ne",), vendor_lhs=None), ids=[I("10b9", "5229", "M5229")]),
    F("storage.nvidia.nforce", "storage", "NVIDIA nForce / nForce2 / nForce3 / CK804 / MCP04 IDE", "ata (chipset: nv)",
      {"ata_modes": fn("implemented", "NVIDIA-only pata_amd adaptation, UDMA limits (ata_nv.c)")},
      source=M(DR + "ata_nv.c", "ata_nv_detect", lhs="s->pci->device", ops=("case",), vendor_lhs=None),
      ids=[I("10de", "01bc", "nForce IDE"), I("10de", "0065", "nForce2 IDE"), I("10de", "0085", "nForce2-S IDE"),
           I("10de", "00d5", "nForce3 IDE"), I("10de", "00e5", "nForce3-S IDE"), I("10de", "0053", "CK804 IDE"),
           I("10de", "0035", "MCP04 IDE")]),
    F("storage.amd", "storage", "AMD 755 / 756 / 766 / 768 / 8111 IDE", "ata (generic)",
      {"ata_modes": fn("fallback", "generic compatible IDE PIO only; no AMD timing adapter (lane fx-ata-amd)")},
      source=UP("linux-6.1/drivers/ata/pata_amd.c", "amd", LINUX61),
      ids=[I("1022", "7401", "AMD-755 (Cobra)"), I("1022", "7409", "AMD-756 (Viper)"), I("1022", "7411", "AMD-766"),
           I("1022", "7441", "AMD-768"), I("1022", "7469", "AMD-8111")], upstream="Linux v6.12 pata_amd.c (proposed)"),
    F("storage.promise", "storage", "Promise Ultra33/66/100/133 and Ultra TX2/TX4 PATA", "ata (add-in: promise)",
      {"ata_modes": fn("implemented", "old/new Promise PATA resources and timings; RAID personality not inferred (ata_addin.c)")},
      source=Source("match", DR + "ata_addin.c", ("ata_addin_match", "pdc_new_id"), lhs=r"(?:p->device|\bid)", ops=("eq",), vendor_lhs="p->vendor"),
      ids=[I("105a", "4d33", "Ultra33 (PDC20246)"), I("105a", "4d38", "Ultra66 (PDC20262)"), I("105a", "0d30", "Ultra100 (PDC20265)"),
           I("105a", "4d30", "Ultra100 (PDC20267)"), I("105a", "4d68", "Ultra100 TX2 (PDC20268)"),
           I("105a", "4d69", "Ultra133 TX2 (PDC20269)"), I("105a", "6269", "Ultra133 TX2 (PDC20271)"),
           I("105a", "1275", "PDC20275"), I("105a", "5275", "PDC20276"), I("105a", "7275", "PDC20277")]),
    F("storage.highpoint", "storage", "HighPoint HPT36x / HPT37x", "ata (add-in: highpoint)",
      {"ata_modes": fn("implemented", "HPT36x/37x timings/PLL rules and Linux SATA bridge mode/cable filters (ata_addin.c, ata_highpoint.c)")},
      source=Source("match", DR + "ata_addin.c", ("ata_addin_match", "pdc_new_id"), lhs=r"(?:p->device|\bid)", ops=("eq",), vendor_lhs="p->vendor"),
      ids=[I("1103", "0004", "HPT366/368", rev="00-02"), I("1103", "0004", "HPT370/370A", rev="03-04"),
           I("1103", "0004", "HPT372", rev="05-05"), I("1103", "0004", "HPT372N", rev="06-06"),
           I("1103", "0005", "HPT372A/372N"), I("1103", "0008", "HPT374"), I("1103", "0009", "HPT372N")],
      notes="0004 above revision 6 is refused. HPT372/374/372N apply the Linux v6.12 Marvell bridge filter; HPT370/370A retain their own drive filters."),
    F("storage.ata.generic", "storage", "Any compatibility-mode IDE controller (PIO)", "ata-pio",
      {"ata_modes": fn("fallback", "legacy 1F0h/170h task files, PIO only (docs/design/hardware-baseline.md)")},
      ids=[C("0101", "IDE controller")]),
    F("optical.atapi", "storage", "ATAPI CD-ROM / CD-RW / DVD-ROM drives", "optical",
      {"optical": fn("implemented", "ATAPI transport, ISO9660/Joliet, tray/media; no UDF/CSS (src/kernel/drivers/optical*.c)")},
      ids=[{"bus": "legacy", "kind": "cdrom", "label": "ATAPI optical drive"}], bus="legacy"),
    # ---------------- USB
    F("usb.uhci", "usb", "USB UHCI host controllers (Intel PIIX/ICH, VIA)", "uhci",
      {"usb": fn("implemented", "enumeration/transfers/IRQ/BIOS handoff/suspend (UHCI 1.1, Linux v6.12 uhci-hcd)")},
      ids=[C("0c0300", "UHCI")]),
    F("usb.ohci", "usb", "USB OHCI host controllers (SiS, ALi, nVidia, NEC, OPTi)", "ohci",
      {"usb": fn("implemented", "HCD/completion and suspend/resume (OHCI 1.0a)")}, ids=[C("0c0310", "OHCI")]),
    F("usb.ehci", "usb", "USB 2.0 EHCI host controllers", "ehci",
      {"usb": fn("implemented", "high-speed transfers, TT/companion routing, suspend (EHCI 1.0)")}, ids=[C("0c0320", "EHCI")]),
    F("usb.hid", "usb", "USB HID keyboards, mice and game controllers", "usbhid",
      {"input": fn("implemented", "Linux v6.12 hid-core/hid-input/hid-generic port (docs/validation/fx-usbhid.md)")},
      ids=[C("03", "HID interface", bus="usb")], bus="usb"),
    F("usb.storage", "usb", "USB mass storage (bulk-only, SCSI transparent)", "usb-storage",
      {"usb": fn("implemented", "BOT/SCSI with Linux v6.12 unusual_devs quirks; no UAS")}, ids=[C("08", "Mass storage interface", bus="usb")],
      bus="usb"),
    # ---------------- input, power
    F("input.ps2", "input", "PS/2 keyboard and mouse (i8042)", "i8042",
      {"input": fn("implemented", "native i8042 with wheel/touchpad; firmware-first E500 rule")},
      ids=[L("i8042", "native i8042"), L("firmware-input", "firmware-owned input (E500 rule)")], bus="legacy"),
    F("input.serial-mouse", "input", "Serial mice (Microsoft / Logitech / Mouse Systems / wheel)", "serial",
      {"input": fn("implemented", "native COM ownership/probe and decoders (serial_protocol.c)")}, ids=[], bus="legacy",
      notes="The device inventory has no serial-mouse record; evidence can only come from host/QEMU/board records."),
    F("power.apm", "power", "APM 1.2 BIOS", "apm",
      {"power": fn("partial", "BIOS provider with fail-safe refusal; post-fix success not established (docs/validation/fx-apm2.md)")},
      ids=[{"bus": "platform", "provider": "apm", "label": "APM BIOS"}], bus="platform"),
    F("power.acpi", "power", "ACPI (ACPICA 20260930)", "acpi",
      {"power": fn("partial", "ACPICA inventory/AML/EC/S5/S1/S3; sleep/resume not proven universally (docs/design/power-policy.md)")},
      ids=[{"bus": "platform", "provider": "acpi", "label": "ACPI firmware"}], bus="platform"),
]

# ---------------------------------------------------------------- generation and source agreement
def _ranges(select):
    out = []
    for r in select or ():
        a, _, b = r.partition("-")
        out.append((int(a, 16), int(b or a, 16)))
    return out

def _in(ranges, dev):
    return any(a <= dev <= b for a, b in ranges)

def entry_key(e):
    """Stable key of one ledger ID entry (Windows most-specific-first order)."""
    parts = [e.get("bus", "pci")]
    for k in ("vendor", "device"):
        if k in e:
            parts.append(e[k])
    if "subsystem_vendor" in e:
        parts.append("sub" + e["subsystem_vendor"] + e["subsystem_device"])
    if "revision" in e:
        parts.append("rev" + e["revision"])
    for k in ("class", "codec", "driver", "kind", "provider"):
        if k in e:
            parts.append(f"{k}={e[k]}")
    return ":".join(parts)

def beyond_baseline(entry):
    """Known later refreshes retained from driver matches, without qualification."""
    vendor, device = entry.get("vendor"), entry.get("device", "")
    if vendor == "10de" and device:
        n = int(device, 16)
        if n in (0x0144, 0x0146, 0x0148, 0x0149, 0x0160, 0x0163, 0x0164, 0x0165,
                 0x0166, 0x0167, 0x0168, 0x0169) or 0x0220 <= n <= 0x024f:
            return "NV43M/NV44 later refresh or C51, after 2004; retained driver match; NV44 0161 TurboCache dates to December 2004"
        if (0x0090 <= n <= 0x009f or 0x01d0 <= n <= 0x01df or 0x0290 <= n <= 0x029f or 0x0390 <= n <= 0x039f
                or 0x02e0 <= n <= 0x02ef or n == 0x016a):
            return "GeForce 7 (2005-2006); fx-nv30 round 5 under the owner decision of 2026-11-25"
        if 0x03d0 <= n <= 0x03df or 0x0530 <= n <= 0x053f:
            return "nForce 4xx/6xx IGP (2005-2007); retained driver match, UMA owned only with the E820 proof (f7-family-nvidia-nv30.md 32.2)"
    if vendor == "8086" and device in ("27df", "269e", "2850"):
        return "ICH7/ESB2/ICH8 IDE, after 2004; retained driver match (ICH6 266f is 2004)"
    if vendor == "8086" and device in ("2772", "27a2", "27ae"):
        return "945G/945GM/945GME, after 2004; retained gen3 driver match (docs/design/f7-family-intel-gen2-gen3.md)"
    return None

def build_families(root=ROOT, upstream_root=None):
    """(families for the ledger, errors). Hand-listed IDs are checked against the
    driver's own match site; selected IDs are taken from it."""
    errors, families, coverage = [], [], {}
    cache = {}
    for spec in FAMILIES:
        src = spec["source"]
        ids = [dict(e) for e in spec["ids"]] if spec["ids"] is not None else None
        extracted = None
        if src is not None and not src.upstream:
            if src.key() not in cache:
                try:
                    cache[src.key()] = src.extract(root)
                except (OSError, ValueError) as exc:
                    errors.append(f"{spec['id']}: cannot read {src.path}: {exc}")
                    cache[src.key()] = None
            extracted = cache[src.key()]
        elif src is not None and upstream_root:
            try:
                extracted = src.extract(upstream_root)
            except (OSError, ValueError, AttributeError) as exc:
                errors.append(f"{spec['id']}: cannot read upstream {src.path}: {exc}")
        if extracted is not None and src.kind == "xmacro":
            table, _ = extracted
            vendor = spec["vendor"]
            want = spec["groups"] or {}
            ids = [I(vendor, f"{dev:04x}", want[g]) for dev, g in table.items() if g in want]
            v = int(vendor, 16)
            coverage.setdefault(src.key(), [{(v, d) for d in table}, set()])[1].update((v, int(e["device"], 16)) for e in ids)
        elif extracted is not None and src.kind == "codec":
            codecs, _ = extracted
            ids = [{"bus": "ac97", "codec": f"{c:08x}"} for c in sorted(codecs)]
        elif extracted is not None and src.kind == "upstream-table":
            pass  # verified in check_upstream
        elif extracted is not None:
            found, _ = extracted          # {(vendor or None, device)}
            if spec["select"]:
                rng, want = _ranges(spec["select"]), int(spec["vendor"], 16)
                pick = sorted({d for v, d in found if v in (want, None) and _in(rng, d)})
                ids = [I(spec["vendor"], f"{d:04x}") for d in pick]
            for e in ids or ():
                if e.get("bus") != "pci" or "vendor" not in e:
                    continue
                pair = (int(e["vendor"], 16), int(e["device"], 16))
                if pair not in found and (None, pair[1]) not in found:
                    errors.append(f"{spec['id']}: {e['vendor']}:{e['device']} is not matched by {src.path} {src.describe().get('symbol')}")
            cov = coverage.setdefault(src.key(), [set(found), set()])
            cov[1].update((int(e["vendor"], 16), int(e["device"], 16)) for e in ids or () if "device" in e)
        if ids is None:
            ids = []
        fam = {"id": spec["id"], "class": spec["class"], "name": spec["name"], "bus": spec["bus"],
               "owner": {"driver": spec["driver"] or None, "source": src.describe() if src else None},
               "functions": spec["functions"], "ids": ids}
        if spec["upstream"]:
            fam["upstream"] = spec["upstream"]
        if spec["notes"]:
            fam["notes"] = spec["notes"]
        if fam["id"] == "display.nvidia.pcx-bridged":
            for name in ("opengl", "direct3d"):
                fam["functions"][name] = dict(fam["functions"][name], runtime_families={
                    "NV04-NV05": "display.nvidia.nv04", "NV1x-NV2x": "display.nvidia.nv1x-nv2x",
                    "NV3x-NV4x": "display.nvidia.nv3x-nv4x", "G7x": "display.nvidia.g7x"})
        for entry in ids:
            basis = beyond_baseline(entry)
            if basis:
                entry["scope"], entry["scope_basis"] = "beyond-baseline", basis
        families.append(fam)
    for key, (found, used) in sorted(coverage.items()):
        used_devices = {d for v, d in used}
        missing = sorted((v or 0, d) for v, d in found if (v, d) not in used and not (v is None and d in used_devices))
        if missing:
            errors.append(f"{key}: IDs matched by the driver but in no ledger family: " +
                          " ".join(f"{v:04x}:{d:04x}" if v else f"????:{d:04x}" for v, d in missing))
    errors += overlap_errors(families)
    return families, errors

def overlap_errors(families):
    """Two families must never claim the same ID at the same specificity."""
    seen, errors = {}, []
    for fam in families:
        for e in fam["ids"]:
            k = entry_key(e)
            if k in seen and seen[k] != fam["id"]:
                errors.append(f"{k} claimed by {seen[k]} and {fam['id']}")
            seen.setdefault(k, fam["id"])
    return errors

def check_upstream(families, upstream_root):
    """Upstream-only families against an extracted upstream tree (optional)."""
    errors, notes = [], []
    pci_ids = Path(upstream_root) / "linux-6.1/include/linux/pci_ids.h"
    macros = {}
    if pci_ids.exists():
        for name, value in re.findall(r"#define\s+(PCI_(?:VENDOR|DEVICE)_ID_\w+)\s+(0x[0-9a-fA-F]+)", pci_ids.read_text(errors="replace")):
            macros[name] = int(value, 16)
    vendor_short = {"REALTEK": 0x10ec, "NCUBE": 0x10ff, "DLINK": 0x1186, "AT": 0x1259, "USR": 0x16ec, "CIRRUS": 0x1013,
                    "AMD": 0x1022, "NVIDIA": 0x10de}
    for spec in FAMILIES:
        src = spec["source"]
        if not src or not src.upstream:
            continue
        path = Path(upstream_root) / src.path
        if not path.exists():
            notes.append(f"{spec['id']}: upstream {src.path} not present under {upstream_root}; not re-verified")
            continue
        pairs, _ = src.extract(upstream_root)
        resolved = set()
        for v, d in pairs:
            vv = vendor_short.get(v, macros.get(v, macros.get("PCI_VENDOR_ID_" + v, None))) if not v.startswith("0x") else int(v, 16)
            dd = int(d, 16) if d.startswith("0x") or d.startswith("0X") else macros.get(d)
            if vv is not None and dd is not None:
                resolved.add((vv, dd))
        fam = next(f for f in families if f["id"] == spec["id"])
        for e in fam["ids"]:
            if (int(e["vendor"], 16), int(e["device"], 16)) not in resolved:
                errors.append(f"{spec['id']}: {e['vendor']}:{e['device']} not in upstream {src.path} {src.name}")
        notes.append(f"{spec['id']}: {len(fam['ids'])} IDs verified against {src.path}")
    return errors, notes

# ---------------------------------------------------------------- ledger I/O and schema
def load(path=LEDGER):
    with open(path, encoding="utf-8") as f:
        return json.load(f)

def dump(ledger):
    return json.dumps(ledger, indent=1, ensure_ascii=True) + "\n"

def save(ledger, path=LEDGER):
    text = dump(ledger)
    tmp = Path(str(path) + ".tmp")
    tmp.write_text(text, encoding="utf-8")
    os.replace(tmp, path)

def new_ledger(families, previous=None):
    previous = previous or {}
    return {"schema": SCHEMA,
            "generated_by": "scripts/hwledger.py generate (families: FAMILIES in that script, verified against the driver sources)",
            "baseline": {"years": "1998-2004", "document": "docs/design/hardware-baseline.md#hardware-evidence",
                         "matrix": "fx-cxhwmatrix audit 2026-11-25 (docs/validation/fx-hwevidence.md)"},
            "families": families,
            "evidence": previous.get("evidence", []),
            "unknown_devices": previous.get("unknown_devices", [])}

def validate_schema(value, schema, where="$", defs=None):
    """The JSON Schema subset config/hardware-support.schema.json uses."""
    defs = defs if defs is not None else schema.get("$defs", {})
    errors = []
    if "$ref" in schema:
        return validate_schema(value, defs[schema["$ref"].split("/")[-1]], where, defs)
    if "anyOf" in schema:
        if all(validate_schema(value, s, where, defs) for s in schema["anyOf"]):
            errors.append(f"{where}: matches no allowed form")
        return errors
    types = schema.get("type")
    if types:
        types = types if isinstance(types, list) else [types]
        ok = any((t == "object" and isinstance(value, dict)) or (t == "array" and isinstance(value, list)) or
                 (t == "string" and isinstance(value, str)) or (t == "null" and value is None) or
                 (t == "boolean" and isinstance(value, bool)) or
                 (t == "integer" and isinstance(value, int) and not isinstance(value, bool)) for t in types)
        if not ok:
            return [f"{where}: expected {'/'.join(types)}"]
    if "enum" in schema and value not in schema["enum"]:
        errors.append(f"{where}: {value!r} not in {schema['enum']}")
    if "const" in schema and value != schema["const"]:
        errors.append(f"{where}: must be {schema['const']!r}")
    if isinstance(value, str) and "pattern" in schema and not re.search(schema["pattern"], value):
        errors.append(f"{where}: {value!r} does not match {schema['pattern']}")
    if isinstance(value, dict):
        for k in schema.get("required", []):
            if k not in value:
                errors.append(f"{where}: missing {k}")
        props = schema.get("properties", {})
        for k, v in value.items():
            if k in props:
                errors += validate_schema(v, props[k], f"{where}.{k}", defs)
            elif schema.get("additionalProperties") is False:
                errors.append(f"{where}: unexpected key {k}")
            elif isinstance(schema.get("additionalProperties"), dict):
                errors += validate_schema(v, schema["additionalProperties"], f"{where}.{k}", defs)
    if isinstance(value, list) and "items" in schema:
        for i, v in enumerate(value):
            errors += validate_schema(v, schema["items"], f"{where}[{i}]", defs)
    return errors

# ---------------------------------------------------------------- privacy guard
PERSONAL = [
    ("ip_address", re.compile(r"(?<![\d.])(?!127\.)(?!0\.0\.0\.0)(?:\d{1,3}\.){3}\d{1,3}(?![\d.])")),
    ("mac_address", re.compile(r"\b[0-9A-Fa-f]{2}(?:[:-][0-9A-Fa-f]{2}){5}\b")),
    ("email", re.compile(r"[\w.+-]+@[\w-]+\.[\w.-]+")),
    ("url", re.compile(r"\b[a-z][a-z0-9+.-]*://", re.I)),
    ("user_path", re.compile(r"(?i)(?:[/\\](?:users|home|documents[ ]and[ ]settings|prof[i]les)[/\\])")),
]

def personal(text):
    for name, rx in PERSONAL:
        if isinstance(text, str) and rx.search(text):
            return name
    return None

def scrub_value(v, warnings, where):
    if isinstance(v, str):
        p = personal(v)
        if p:
            warnings.append(f"{where}: dropped a value that looks like {p}")
            return None
        return v
    if isinstance(v, dict):
        return {k: scrub_value(x, warnings, f"{where}.{k}") for k, x in v.items()}
    if isinstance(v, list):
        return [scrub_value(x, warnings, f"{where}[{i}]") for i, x in enumerate(v)]
    return v

def walk_strings(v, where="$"):
    if isinstance(v, str):
        yield where, v
    elif isinstance(v, dict):
        for k, x in v.items():
            yield from walk_strings(x, f"{where}.{k}")
    elif isinstance(v, list):
        for i, x in enumerate(v):
            yield from walk_strings(x, f"{where}[{i}]")

# ---------------------------------------------------------------- matching observed devices
def _rev_ok(spec, rev):
    if rev is None:
        return False
    a, _, b = spec.partition("-")
    return int(a, 16) <= int(rev, 16) <= int(b or a, 16)

def specificity(entry, dev):
    """Windows most-specific-first (VEN&DEV&SUBSYS&REV ... CC): higher is more
    specific; -1 is no match. A field the observation lacks cannot match."""
    bus = entry.get("bus", "pci")
    if "provider" in entry:
        return 0 if dev.get("provider") == entry["provider"] else -1
    if bus in ("legacy", "platform"):
        if dev.get("bus") not in ("legacy", "loader"):
            return -1
        if "driver" in entry and dev.get("driver") != entry["driver"]:
            return -1
        if "kind" in entry and dev.get("kind") != entry["kind"]:
            return -1
        return 0
    if dev.get("bus") != bus:
        return -1
    if "class" in entry and "vendor" not in entry:
        return 0 if (dev.get("class") or "").startswith(entry["class"]) else -1
    if dev.get("vendor") != entry.get("vendor") or dev.get("device") != entry.get("device"):
        return -1
    score = 1
    if "subsystem_vendor" in entry:
        sv, sd = dev.get("subsystem_vendor"), dev.get("subsystem_device")
        if sd != entry["subsystem_device"] or (entry["subsystem_vendor"] != "ffff" and sv != entry["subsystem_vendor"]):
            return -1
        score += 2
    if "revision" in entry:
        if not _rev_ok(entry["revision"], dev.get("revision")):
            return -1
        score += 1
    return score

def resolve(families, dev):
    """(family, entry) of the most specific match, ("ambiguous", None) or (None, None)."""
    best, hits = -1, []
    for fam in families:
        for e in fam["ids"]:
            s = specificity(e, dev)
            if s > best:
                best, hits = s, [(fam, e)]
            elif s == best and s >= 0:
                hits.append((fam, e))
    # An entry qualified by a revision or subsystem the observation does not
    # carry (CIUKIREP.TXT has neither) is undecidable: never fall back to a
    # less specific entry (VEN&DEV or the class) as if it had not matched.
    for fam in families:
        for e in fam["ids"]:
            if e.get("bus", "pci") == dev.get("bus") and e.get("vendor") == dev.get("vendor") and \
                    e.get("device") == dev.get("device") and \
                    (("revision" in e and dev.get("revision") is None) or
                     ("subsystem_device" in e and dev.get("subsystem_device") is None)):
                return "ambiguous", None
    if best < 0:
        return None, None
    if len({id(f) for f, _ in hits}) > 1 or len(hits) > 1:
        return "ambiguous", None
    return hits[0]

# ---------------------------------------------------------------- bundles
BUNDLE_LIMIT = 64 * 1024 * 1024
ENTRY_LIMIT = 16 * 1024 * 1024
CHECK_FUNCTIONS = [  # AREAREPORT check id prefix -> (function, device selector)
    ("gfx.gl_", "opengl", "display"), ("kernel.display.gl_draw", "opengl", "display"),
    ("kernel.display.3d_qualification", "opengl", "display"), ("games.q3.", "opengl", "display"),
    ("gfx.d3d", "direct3d", "display"), ("kernel.display.2d_engine", "2d", "display"),
    ("kernel.display.accel_after", "2d", "display"), ("kernel.display.info", "2d", "display"),
    ("kernel.display.mode_", "2d", "display"), ("kernel.display.win32_mode", "2d", "display"),
    ("kernel.audio.", "audio_playback", "sound"), ("acc.recorder", "audio_capture", "sound"),
    ("kernel.network.", "network", "network"), ("kernel.storage.ata", "ata_modes", "ide"),
    ("kernel.usb.", "usb", "usbhost"), ("kernel.optical.", "optical", "cdrom"),
    ("kernel.power.apm", "power", "apm"), ("kernel.power.acpi", "power", "acpi"), ("hw.standby", "power", "power"),
]

def _read_member(z, name):
    info = z.getinfo(name)
    if info.file_size > ENTRY_LIMIT:
        raise ValueError(f"{name}: {info.file_size} bytes exceeds the entry limit")
    return z.read(name)

def _hex(s, n):
    return isinstance(s, str) and re.fullmatch(r"[0-9a-f]{%d}" % n, s) is not None

def parse_manifest(data):
    m = json.loads(data.decode("ascii"))
    if not isinstance(m, dict) or m.get("schema") != MANIFEST_SCHEMA:
        raise ValueError("not a ciukios-hwmanifest/1 document")
    devices = m.get("devices")
    if not isinstance(devices, list) or len(devices) > 256:
        raise ValueError("devices must be a list of at most 256 records")
    out = []
    for d in devices:
        if not isinstance(d, dict) or d.get("bus") not in ("legacy", "pci", "loader", "usb", "unknown"):
            raise ValueError("invalid device record")
        for k, n in (("vendor", 4), ("device", 4), ("subsystem_vendor", 4), ("subsystem_device", 4), ("revision", 2), ("class", 6)):
            if not _hex(d.get(k), n):
                raise ValueError(f"device field {k} is not {n} hex digits")
        out.append({k: d.get(k) for k in ("bus", "location", "vendor", "device", "subsystem_vendor", "subsystem_device", "revision",
                                          "class", "kind", "state", "driver", "binding", "name")})
    m["devices"] = out
    return m

REP_DEVICE = re.compile(r"^id=(\d+) ([0-9a-f]{2}):([0-9a-f]{2})\.(\d) ([0-9a-f]{4}):([0-9a-f]{4}) class=([0-9a-f]{2}):([0-9a-f]{2}):([0-9a-f]{2}) state=(\d+)")

def parse_ciukirep(text):
    """Fallback for a bundle without HWMANIFEST.JSON: CIUKIREP.TXT has vendor,
    device and class but no subsystem or revision (those entries stay unresolved)."""
    states = {0: "ready", 1: "absent", 2: "quarantined", 3: "firmware_first"}
    devices, section, current, display = [], None, None, None
    smbios = {}
    for line in text.splitlines():
        if line.startswith("[") and line.endswith("]"):
            section = line[1:-1]
            current = None
            continue
        m = REP_DEVICE.match(line)
        if m and section in ("PCI devices", "USB devices"):
            current = {"bus": "pci" if section.startswith("PCI") else "usb", "location": f"{m[2]}:{m[3]}.{m[4]}",
                       "vendor": m[5], "device": m[6], "subsystem_vendor": None, "subsystem_device": None, "revision": None,
                       "class": m[7] + m[8] + m[9], "kind": None, "state": states.get(int(m[10]), f"state-{m[10]}"),
                       "driver": None, "binding": None, "name": None}
            devices.append(current)
            continue
        if current is not None and line.startswith("Driver: "):
            v = line[8:].strip()
            current["driver"] = None if v in ("unavailable", "") else v
        if section == "SMBIOS":
            for key, field in (("Vendor: ", "vendor"), ("Product: ", "product")):
                if line.startswith(key):
                    smbios[field] = line[len(key):].strip()
        if section == "Display" and line.startswith("PCI "):
            mm = re.match(r"PCI ([0-9a-f]{4}):([0-9a-f]{4})", line)
            if mm:
                display = {"pci_vendor": mm[1], "pci_device": mm[2]}
    for d in devices:
        if d["bus"] == "pci":
            d["kind"] = {"03": "display", "04": "sound", "02": "network"}.get(d["class"][:2])
    return {"schema": "ciukirep-fallback", "devices": devices, "display": display, "smbios": smbios or None,
            "network": None, "power": None, "failures": [], "build": None}

def parse_areareport(text):
    checks = []
    for line in text.splitlines():
        m = re.match(r"^CHECK (PASS|FAIL|SKIP|KERNEL|PENDING) (\S+) ", line)
        if m:
            reason = re.search(r"\breason=(\S+)", line)
            checks.append((m[1], m[2], reason[1] if reason else None))
    return checks

def _selector_devices(manifest, selector):
    devs = manifest["devices"]
    if selector == "display":
        d = manifest.get("display") or {}
        hits = [x for x in devs if x["bus"] == "pci" and x["vendor"] == d.get("pci_vendor") and x["device"] == d.get("pci_device")]
        return hits
    if selector == "sound":
        return [x for x in devs if x["bus"] in ("pci", "legacy") and x.get("kind") == "sound" and x["state"] == "ready"
                and x.get("driver")]
    if selector == "network":
        drv = (manifest.get("network") or {}).get("driver")
        hits = [x for x in devs if x.get("kind") == "network" and x["state"] == "ready" and x.get("driver")]
        named = [x for x in hits if drv and x.get("driver") == drv]
        return named or hits
    if selector == "ide":
        return [x for x in devs if x["bus"] == "pci" and (x.get("class") or "").startswith("0101") and x["state"] == "ready"]
    if selector == "usbhost":
        return [x for x in devs if x["bus"] == "pci" and (x.get("class") or "").startswith("0c03") and x["state"] == "ready"]
    if selector == "cdrom":
        return [x for x in devs if x.get("kind") == "cdrom" and x["state"] == "ready"]
    if selector in ("apm", "acpi", "power"):
        prov = (manifest.get("power") or {}).get("provider")
        if prov in ("apm", "acpi") and (selector == "power" or selector == prov):
            return [{"bus": "platform", "provider": prov}]
        return []
    return []

def _observed(dev):
    keep = ("bus", "vendor", "device", "subsystem_vendor", "subsystem_device", "revision", "class", "driver", "kind", "provider")
    return {k: dev[k] for k in keep if dev.get(k) is not None}

def _evidence_id(e):
    key = json.dumps([e["tier"], e["provenance"].get("bundle_sha256") or e["provenance"].get("case") or e["provenance"].get("test"),
                      e["family"], e["entry"], e["observed"], e["function"], e["result"]], sort_keys=True)
    return "ev-" + hashlib.sha256(key.encode()).hexdigest()[:16]

def ingest(ledger, bundle_path, report_id=None, board=None, date=None):
    """New evidence entries and unknown devices from one tester bundle.
    Returns (added evidence, added unknown, unattributed lines, warnings)."""
    raw = Path(bundle_path).read_bytes()
    if len(raw) > BUNDLE_LIMIT:
        raise ValueError("bundle larger than 64 MiB")
    bundle_sha = hashlib.sha256(raw).hexdigest()
    warnings, unattributed = [], []
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        names = set(z.namelist())
        if sum(i.file_size for i in z.infolist()) > BUNDLE_LIMIT:
            raise ValueError("bundle expands beyond 64 MiB")
        manifest_sha = None
        if "HARDWARE/HWMANIFEST.JSON" in names:
            data = _read_member(z, "HARDWARE/HWMANIFEST.JSON")
            manifest_sha = hashlib.sha256(data).hexdigest()
            manifest = parse_manifest(data)
        elif "HARDWARE/CIUKIREP.TXT" in names:
            manifest = parse_ciukirep(_read_member(z, "HARDWARE/CIUKIREP.TXT").decode("latin-1"))
            warnings.append("no HWMANIFEST.JSON: devices taken from CIUKIREP.TXT (no subsystem/revision)")
        else:
            raise ValueError("bundle has neither HARDWARE/HWMANIFEST.JSON nor HARDWARE/CIUKIREP.TXT")
        checks = []
        for name in ("SELFTEST/AREAREPORT.TXT", "AREAREPORT.TXT"):
            if name in names:
                checks = parse_areareport(_read_member(z, name).decode("latin-1"))
                break
        boot = None
        for name in ("BOOT/BOOT.LOG", "BOOT.LOG"):
            if name in names:
                boot = hashlib.sha256(_read_member(z, name)).hexdigest()
                break
    build = manifest.get("build") or {}
    smb = manifest.get("smbios") or {}
    tier = "hardware" if board else "tester"
    prov = {"report_id": report_id or "TR-" + bundle_sha[:12], "bundle_sha256": bundle_sha, "manifest_sha256": manifest_sha,
            "boot_log_sha256": boot,
            "build": {k: build.get(k) for k in ("kernel_build", "source_commit", "kernel_elf_sha256", "build_manifest_id")
                      if build.get(k)} or None,
            "machine": {k: smb.get(k) for k in ("vendor", "product", "bios_version") if smb.get(k)} or None}
    if board:
        prov["board"] = board
    prov = scrub_value(prov, warnings, "provenance")
    date = date or datetime.date.today().isoformat()
    families = ledger["families"]
    existing = {e["id"] for e in ledger["evidence"]}
    added, unknown_added = [], []

    def add(fam, entry, dev, function, result, detail=None):
        e = {"family": fam["id"], "entry": entry_key(entry), "observed": _observed(dev), "function": function,
             "result": result, "tier": tier, "provenance": prov, "date": date}
        if detail:
            e["detail"] = detail
        e["id"] = _evidence_id(e)
        e = scrub_value(e, warnings, "evidence")
        if e["id"] not in existing:
            existing.add(e["id"])
            ledger["evidence"].append(e)
            added.append(e)

    # Bindings and failures, one entry per observed device.
    for dev in manifest["devices"]:
        if dev["bus"] not in ("pci", "usb", "legacy"):
            continue
        fam, entry = resolve(families, dev)
        if fam == "ambiguous":
            unattributed.append(f"{dev['bus']} {dev.get('vendor')}:{dev.get('device')} matches several ledger entries; not attributed")
            continue
        if fam is None:
            if dev["bus"] in ("pci", "usb"):
                u = {k: dev.get(k) for k in ("bus", "vendor", "device", "subsystem_vendor", "subsystem_device", "revision", "class",
                                             "driver", "state")}
                u = scrub_value(u, warnings, "unknown_device")
                key = json.dumps({k: u[k] for k in ("bus", "vendor", "device", "subsystem_vendor", "subsystem_device", "revision")},
                                 sort_keys=True)
                rec = next((x for x in ledger["unknown_devices"] if x["key"] == key), None)
                if rec is None:
                    rec = {"key": key, "device": u, "reports": []}
                    ledger["unknown_devices"].append(rec)
                    unknown_added.append(rec)
                if prov["report_id"] not in rec["reports"]:
                    rec["reports"].append(prov["report_id"])
            continue
        if dev["state"] in ("quarantined", "absent"):
            add(fam, entry, dev, "binding", "fails", (dev.get("binding") or dev["state"])[:80])
        elif dev.get("driver"):
            add(fam, entry, dev, "binding", "bound")
        else:
            add(fam, entry, dev, "binding", "detected")
    for f in manifest.get("failures") or ():
        if isinstance(f, dict) and f.get("kind") == "display_engine":
            for dev in _selector_devices(manifest, "display"):
                fam, entry = resolve(families, dev)
                if fam and fam != "ambiguous":
                    add(fam, entry, dev, "2d", "fails", "display engine quarantined")
    # Self-test checks.
    for status, check, reason in checks:
        if status not in ("PASS", "FAIL"):
            continue
        rule = next((r for r in CHECK_FUNCTIONS if check.startswith(r[0])), None)
        if not rule:
            continue
        _, function, selector = rule
        targets = _selector_devices(manifest, selector)
        if len(targets) != 1:
            unattributed.append(f"self-test {check} {status}: {len(targets)} candidate devices for {selector}; not attributed")
            continue
        dev = targets[0]
        fam, entry = resolve(families, dev)
        if not fam or fam == "ambiguous":
            unattributed.append(f"self-test {check} {status}: device not resolved in the ledger")
            continue
        add(fam, entry, dev, function, "works" if status == "PASS" else "fails",
            f"self-test {check}" + (f" reason={reason}" if reason else ""))
    return added, unknown_added, unattributed, warnings

# ---------------------------------------------------------------- evidence rules
def evidence_errors(ledger):
    errors = []
    fams = {f["id"]: f for f in ledger["families"]}
    ids = set()
    for i, e in enumerate(ledger.get("evidence", [])):
        where = f"evidence[{i}]"
        if e.get("id") in ids:
            errors.append(f"{where}: duplicate id {e.get('id')}")
        ids.add(e.get("id"))
        fam = fams.get(e.get("family"))
        if not fam:
            errors.append(f"{where}: unknown family {e.get('family')}")
            continue
        if e.get("entry") not in {entry_key(x) for x in fam["ids"]}:
            errors.append(f"{where}: {e.get('entry')} is not an ID entry of {fam['id']}")
        if e.get("function") != "binding" and e.get("function") not in fam["functions"]:
            errors.append(f"{where}: function {e.get('function')} is not listed for {fam['id']}")
        p, tier = e.get("provenance") or {}, e.get("tier")
        need = {"host": ("test",), "qemu": ("case", "image_sha256"), "hardware": ("board",),
                "tester": ("report_id", "bundle_sha256")}.get(tier, ())
        for k in need:
            if not p.get(k):
                errors.append(f"{where}: {tier} evidence needs provenance.{k}")
        if tier == "hardware" and not (p.get("boot_log_sha256") or p.get("image_sha256") or p.get("bundle_sha256")):
            errors.append(f"{where}: hardware evidence needs a boot log, image or bundle hash")
        for k in ("image_sha256", "bundle_sha256", "boot_log_sha256", "manifest_sha256"):
            if p.get(k) is not None and not SHA.match(p[k]):
                errors.append(f"{where}: provenance.{k} is not a SHA-256")
        if e.get("result") in ("works", "partial") and tier in FIELD_TIERS and e.get("function") == "binding":
            errors.append(f"{where}: a binding is 'bound', never 'works'")
        if e.get("id") and e["id"] != _evidence_id(e):
            errors.append(f"{where}: id does not match its content")
    return errors

def check(ledger, root=ROOT, upstream_root=None):
    errors, notes = [], []
    schema = json.loads(SCHEMA_FILE.read_text())
    errors += validate_schema(ledger, schema)
    if errors:
        return errors, notes
    families, gen_errors = build_families(root)
    errors += gen_errors
    if families != ledger["families"]:
        errors.append("families differ from `hwledger.py generate`: the ledger is stale or was edited by hand")
    errors += overlap_errors(ledger["families"])
    errors += evidence_errors(ledger)
    for where, s in walk_strings(ledger):
        p = personal(s)
        if p:
            errors.append(f"{where}: looks like personal data ({p})")
    for fam in ledger["families"]:
        for name, f in fam["functions"].items():
            if name not in FUNCTIONS:
                errors.append(f"{fam['id']}: unknown function {name}")
        if any(f["tier"] in ("implemented", "partial") for f in fam["functions"].values()) and not fam["owner"]["driver"]:
            errors.append(f"{fam['id']}: a supported tier needs an owning driver")
        if not fam["owner"]["driver"] and any(f["tier"] not in ("absent", "undecided", "not-applicable") for f in fam["functions"].values()):
            errors.append(f"{fam['id']}: no driver, so every tier must be absent, undecided or not-applicable")
        for name, function in fam["functions"].items():
            targets = function.get("runtime_families", {})
            if (function["tier"] == "runtime") != bool(targets):
                errors.append(f"{fam['id']}.{name}: runtime tier needs runtime_families, other tiers forbid it")
            for target in targets.values():
                peer = next((f for f in ledger["families"] if f["id"] == target), None)
                if not peer or name not in peer["functions"] or peer["functions"][name]["tier"] == "runtime":
                    errors.append(f"{fam['id']}.{name}: invalid runtime family {target}")
        for entry in fam["ids"]:
            if (entry.get("scope") == "beyond-baseline") != bool(entry.get("scope_basis")):
                errors.append(f"{fam['id']}: beyond-baseline needs scope_basis")
    if upstream_root:
        e2, n2 = check_upstream(ledger["families"], upstream_root)
        errors += e2
        notes += n2
    else:
        notes.append("upstream-only families (no CiukiOS driver yet) not re-verified: pass --upstream-root")
    return errors, notes

# ---------------------------------------------------------------- report
STATUS_ORDER = ("works", "partial", "fails", "untested")

def entry_status(fam, entry_k, evidence):
    """works / partial / fails / untested for one ledger ID entry, from field
    (hardware/tester) evidence only. Host and QEMU evidence never set it."""
    field = [e for e in evidence if e["family"] == fam["id"] and e["entry"] == entry_k and e["tier"] in FIELD_TIERS]
    wanted = [n for n, f in fam["functions"].items() if f["tier"] in ("implemented", "partial", "fallback")]
    per = {}
    for e in field:
        per.setdefault(e["function"], set()).add(e["result"])
    works = {n for n, r in per.items() if n != "binding" and ("works" in r or "partial" in r)}
    fails = {n for n, r in per.items() if "fails" in r}
    if not works and not fails:
        return "untested", per
    if fails and not works:
        return "fails", per
    unresolved = any(f["tier"] == "runtime" for f in fam["functions"].values())
    if not fails and wanted and not unresolved and all(n in works for n in wanted) and not any("partial" in per[n] for n in works):
        return "works", per
    return "partial", per

def report(ledger, fmt="md", all_entries=False):
    ev = ledger.get("evidence", [])
    rows = []
    for fam in ledger["families"]:
        for entry in fam["ids"]:
            k = entry_key(entry)
            status, per = entry_status(fam, k, ev)
            lab = [e for e in ev if e["family"] == fam["id"] and e["entry"] == k and e["tier"] in ("host", "qemu")]
            reports = sorted({e["provenance"].get("report_id") or e["provenance"].get("board") for e in ev
                              if e["family"] == fam["id"] and e["entry"] == k and e["tier"] in FIELD_TIERS} - {None})
            rows.append({"family": fam["id"], "class": fam["class"], "entry": k, "label": entry.get("label", ""),
                         "driver": fam["owner"]["driver"], "status": status,
                         "scope": entry.get("scope", "baseline"), "scope_basis": entry.get("scope_basis"),
                         "functions": {n: sorted(r) for n, r in sorted(per.items())},
                         "tiers": {n: f["tier"] for n, f in fam["functions"].items()},
                         "lab_evidence": sorted({f"{e['tier']}:{e['function']}={e['result']}" for e in lab}),
                         "reports": reports})
    unknown = [u["device"] | {"reports": u["reports"]} for u in ledger.get("unknown_devices", [])]
    if fmt == "json":
        return json.dumps({"schema": "ciukios-hardware-report/1", "devices": rows, "unknown": unknown}, indent=1) + "\n"
    titles = {"display": "Display", "audio": "Audio", "network": "Network", "storage": "Storage and optical", "usb": "USB",
              "input": "Input", "power": "Power"}
    out = ["# CiukiOS hardware support (from config/hardware-support.json)", "",
           "Diagnostic status comes only from hardware and tester reports: **works** (every supported function observed working), "
           "**partial** (some functions work, others fail or are unobserved), **fails**, **untested** (no field report "
           "exercised it; a bound driver alone is untested). Tiers say what the code provides, not what was observed; "
           "an ID that is not listed is unknown, not supported. Display admission depends on functional bring-up "
           "and fault containment on the running machine; these diagnostic statuses never gate a feature.", ""]
    totals = {st: sum(1 for r in rows if r["status"] == st) for st in STATUS_ORDER}
    out.append("Totals (ID entries): " + ", ".join(f"{st} {totals[st]}" for st in STATUS_ORDER) +
               f"; unknown devices reported {len(unknown)}.")
    out += ["", "## Families", "", "| Family | Name | Driver | Tiers | IDs | works | partial | fails | untested |",
            "| --- | --- | --- | --- | --- | --- | --- | --- | --- |"]
    for fam in ledger["families"]:
        sel = [r for r in rows if r["family"] == fam["id"]]
        tiers = ", ".join(f"{n} {f['tier']}" for n, f in fam["functions"].items())
        counts = " | ".join(str(sum(1 for r in sel if r["status"] == st)) for st in STATUS_ORDER)
        out.append(f"| {fam['id']} | {fam['name']} | {fam['owner']['driver'] or 'none'} | {tiers} | {len(sel)} | {counts} |")
    for cls, title in titles.items():
        sel = [r for r in rows if r["class"] == cls and (all_entries or r["reports"])]
        if not sel:
            continue
        out += ["", f"## {title}: " + ("every ID entry" if all_entries else "devices with field reports"), "",
                "| Family | ID entry | Device | Scope | Status | Field results | Lab evidence | Reports |",
                "| --- | --- | --- | --- | --- | --- | --- | --- |"]
        for r in sel:
            res = "; ".join(f"{n}: {'/'.join(v)}" for n, v in r["functions"].items()) or "-"
            out.append(f"| {r['family']} | `{r['entry']}` | {r['label'] or '-'} | {r['scope']} | {r['status']} | {res} | "
                       f"{', '.join(r['lab_evidence']) or '-'} | {', '.join(r['reports']) or '-'} |")
    out += ["", "## Unknown devices (seen in reports, not in the ledger: no support claim)", ""]
    if unknown:
        out += ["| Bus | Vendor:Device | Subsystem | Rev | Class | Driver | Reports |", "| --- | --- | --- | --- | --- | --- | --- |"]
        for u in unknown:
            out.append(f"| {u.get('bus')} | {u.get('vendor')}:{u.get('device')} | {u.get('subsystem_vendor')}:{u.get('subsystem_device')} | "
                       f"{u.get('revision')} | {u.get('class')} | {u.get('driver') or 'none'} | {', '.join(u['reports'])} |")
    else:
        out.append("None reported.")
    return "\n".join(out) + "\n"

# ---------------------------------------------------------------- CLI
def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--ledger", type=Path, default=LEDGER)
    sub = ap.add_subparsers(dest="cmd", required=True)
    g = sub.add_parser("generate")
    g.add_argument("--check", action="store_true", help="exit 1 if the ledger's families are not what generate would write")
    c = sub.add_parser("check")
    c.add_argument("--upstream-root", type=Path)
    i = sub.add_parser("ingest")
    i.add_argument("bundle", type=Path)
    i.add_argument("--report-id")
    i.add_argument("--board", help="a lab board (hardware tier) instead of a tester report")
    i.add_argument("--date")
    i.add_argument("--dry-run", action="store_true")
    r = sub.add_parser("record")
    r.add_argument("--family", required=True)
    r.add_argument("--entry", required=True, help="an ID entry key as `hwledger.py report` prints it")
    r.add_argument("--function", required=True)
    r.add_argument("--result", required=True, choices=RESULTS)
    r.add_argument("--tier", required=True, choices=EVIDENCE_TIERS)
    r.add_argument("--test")
    r.add_argument("--case")
    r.add_argument("--image-sha256")
    r.add_argument("--board")
    r.add_argument("--boot-log-sha256")
    r.add_argument("--detail")
    r.add_argument("--date")
    p = sub.add_parser("report")
    p.add_argument("--format", choices=("md", "json"), default="md")
    p.add_argument("--output", type=Path)
    p.add_argument("--all", action="store_true", help="list every ID entry, not only those with field reports")
    a = ap.parse_args(argv)

    if a.cmd == "generate":
        previous = load(a.ledger) if a.ledger.exists() else None
        families, errors = build_families()
        for e in errors:
            print("error:", e, file=sys.stderr)
        if errors:
            return 1
        ledger = new_ledger(families, previous)
        if a.check:
            if not previous or previous.get("families") != families:
                print("error: config/hardware-support.json is stale; run scripts/hwledger.py generate", file=sys.stderr)
                return 1
            print(f"hwledger: families current ({len(families)} families, {sum(len(f['ids']) for f in families)} ID entries)")
            return 0
        save(ledger, a.ledger)
        print(f"hwledger: wrote {a.ledger} ({len(families)} families, {sum(len(f['ids']) for f in families)} ID entries, "
              f"{len(ledger['evidence'])} evidence entries kept)")
        return 0
    ledger = load(a.ledger)
    if a.cmd == "check":
        errors, notes = check(ledger, upstream_root=a.upstream_root)
        for n in notes:
            print("note:", n)
        for e in errors:
            print("error:", e, file=sys.stderr)
        if errors:
            return 1
        print(f"hwledger: check passed ({len(ledger['families'])} families, {len(ledger['evidence'])} evidence entries, "
              f"{len(ledger['unknown_devices'])} unknown devices)")
        return 0
    if a.cmd == "ingest":
        errors, _ = check(ledger)
        if errors:
            for e in errors:
                print("error:", e, file=sys.stderr)
            print("error: the ledger does not check; nothing ingested", file=sys.stderr)
            return 1
        try:
            added, unknown, unattributed, warnings = ingest(ledger, a.bundle, a.report_id, a.board, a.date)
        except (ValueError, KeyError, zipfile.BadZipFile, json.JSONDecodeError, UnicodeDecodeError) as exc:
            print(f"error: {a.bundle}: {exc}; ledger unchanged", file=sys.stderr)
            return 1
        errors, _ = check(ledger)
        if errors:
            for e in errors:
                print("error:", e, file=sys.stderr)
            print("error: the result would not check; ledger unchanged", file=sys.stderr)
            return 1
        for w in warnings:
            print("warning:", w)
        for u in unattributed:
            print("unattributed:", u)
        print(f"hwledger: {len(added)} evidence entries and {len(unknown)} unknown devices from {a.bundle.name}"
              + (" (dry run)" if a.dry_run else ""))
        if not a.dry_run:
            save(ledger, a.ledger)
        return 0
    if a.cmd == "record":
        fam = next((f for f in ledger["families"] if f["id"] == a.family), None)
        if not fam:
            print(f"error: no family {a.family}", file=sys.stderr)
            return 1
        entry = next((x for x in fam["ids"] if entry_key(x) == a.entry), None)
        if not entry:
            print(f"error: {a.entry} is not an ID entry of {a.family}", file=sys.stderr)
            return 1
        prov = {k: v for k, v in (("test", a.test), ("case", a.case), ("image_sha256", a.image_sha256), ("board", a.board),
                                  ("boot_log_sha256", a.boot_log_sha256)) if v}
        # An ID entry's label and baseline scope describe the entry, not the
        # observed device (the evidence schema's observed keys).
        e = {"family": fam["id"], "entry": a.entry,
             "observed": {k: v for k, v in entry.items() if k not in ("label", "scope", "scope_basis")},
             "function": a.function, "result": a.result, "tier": a.tier, "provenance": prov,
             "date": a.date or datetime.date.today().isoformat()}
        if a.detail:
            e["detail"] = a.detail
        e["id"] = _evidence_id(e)
        if any(x["id"] == e["id"] for x in ledger["evidence"]):
            print("hwledger: already recorded")
            return 0
        ledger["evidence"].append(e)
        errors, _ = check(ledger)
        if errors:
            for x in errors:
                print("error:", x, file=sys.stderr)
            print("error: not recorded", file=sys.stderr)
            return 1
        save(ledger, a.ledger)
        print(f"hwledger: recorded {e['id']}")
        return 0
    if a.cmd == "report":
        text = report(ledger, a.format, a.all)
        if a.output:
            a.output.write_text(text)
        else:
            sys.stdout.write(text)
        return 0
    return 2

if __name__ == "__main__":
    sys.exit(main())
