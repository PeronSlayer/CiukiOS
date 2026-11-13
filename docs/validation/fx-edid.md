# fx-edid: detection and mode inventory

Research recorded on 2026-11-13 (workstation `date` checked before writing).
The directive arrived without the referenced validation file. This document
records the sources checked for this implementation; hardware evidence belongs
to the lead. Private machine logs are not reproduced here.

## Primary sources and implementation decisions

- [VESA E-EDID Release A, Revision 2](https://glenwing.github.io/docs/VESA-EEDID-A2.pdf),
  sections 3.8–3.10 and 5: validate checksums independently; decode established,
  standard, detailed and extension timings. A supported timing is distinct from
  the clock currently programmed. Do not invent monitor identity for a panel
  discovered through registers.
- [X.Org xf86-video-savage, `savage_driver.c`, `SavageGetPanelInfo`](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_driver.c),
  NetBSD upstream mirror inspected on the research date: CR6B.1 reports an
  active LCD. SR61/SR66 and SR69/SR6E encode its dimensions. Read these after
  opening the sequencer lock and restore the lock and index latches. No clock
  or panel routing writes are needed for detection.
- [Linux savagefb, `savagefb_driver.c`](https://raw.githubusercontent.com/torvalds/linux/master/drivers/video/fbdev/savage/savagefb_driver.c),
  upstream snapshot inspected on the research date, `savage_init_hw` and
  `savagefb_check_var`: the same dimension equations apply, and modes exceeding
  an active panel's dimensions are excluded. Its code explicitly does not
  derive a reliable panel clock from those dimensions.
- [Linux neofb, `neofb.c`, `neo_scan_monitor`](https://raw.githubusercontent.com/torvalds/linux/master/drivers/video/fbdev/neofb.c),
  upstream snapshot inspected on the research date: GR20 describes active
  outputs and panel size. Preserve GR09 and the graphics index while reading.
- [ACPI 6.4, Appendix B, `_DDC`](https://uefi.org/htmlspecs/ACPI_Spec_6_4_html/Apx_B_Video_Extensions/output-device-specific-methods.html#ddc-return-the-edid-for-this-device):
  request lengths are codes 1–4 for 128–512 bytes. Evaluate through the existing
  budgeted ACPICA worker, copy a returned Buffer, validate it, and release the
  ACPICA allocation. Do not interpret AML in the loader.
  Table B-2/B-3 of [ACPI 6.4 Appendix B](https://uefi.org/specs/ACPI/6.4_A/Apx_B_Video_Extensions.html)
  identifies integrated panels only for standard IDs (bit 31 and display type
  4), plus the specified legacy `0x110` exception. Combine this with `_DCS`
  active state before applying panel scaling limits; arbitrary vendor IDs
  do not establish a panel type.
- [Intel/Chips OC69030 VGA BIOS OEM Reference Guide, revision 1.0](https://www.versalogic.com/wp-content/themes/vsl-new/assets/resources/support/pdf/69030BG.pdf),
  section 7.2: VBE/DDC 4F15/00 reports capabilities for a controller unit;
  4F15/01 returns EDID. The service does not enumerate a port count. Probe a
  bounded set of units, retain the successful unit, and retry reads. A failed
  capabilities query must not suppress a working read on a buggy BIOS.
- [VESA VBE 2.0, revision 1.1](https://www.phatcode.net/res/221/files/vbe20.pdf),
  functions 00–02 and 05: enumerate actual mode IDs and coherent mode info;
  distinguish banked and linear access, indexed colour and direct colour.
  Guest mode IDs are virtual tokens. Never expose a physical host aperture as
  the guest's physical framebuffer token.
- [Linux DRM v6.12, `drm_edid.c`](https://raw.githubusercontent.com/torvalds/linux/v6.12/drivers/gpu/drm/drm_edid.c):
  deduplicate timing tuples;
  handle standard-timing aspect ratios by EDID revision; reject malformed CTA
  data-block lengths and checksum failures independently of the base block.
- X.Org xserver 21.1.25, `hw/xfree86/int10/vbe.c`, `VBEReadPanelID`,
  and `vbe.h`, `vbePanelID` ([source mirror](https://fossies.org/linux/xorg-server/hw/xfree86/int10/vbe.h)):
  4F11/01, CX=DX=0 returns a 32-byte panel description whose first words are
  horizontal and vertical size. Accept a successful bounded reply as panel
  identification. It does not establish which output is active. Chip-specific
  active-output registers take precedence; do not synthesize clock timings.
- Microsoft [EnumDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumdisplaysettingsa),
  [ChangeDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa)
  and [IDirectDraw7::EnumDisplayModes](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/nf-ddraw-idirectdraw7-enumdisplaymodes):
  enumerate distinct resolution/depth tuples, retain the running layout and
  make enumerated modes acceptable to the existing CDS_TEST/virtual presenter
  path. DirectDraw's transport record must hold the complete native inventory;
  deduplicate each emitted tuple and retain descriptor/callback filtering.

The local Windows 98 Resource Kit text was searched read-only. It is supporting
historical context, not a specification for EDID register programming. It is
neither copied nor redistributed.

## Scope and safety

Preserve firmware mode setting and the existing native VGA takeover sequences.
New virtual DOS modes must use the firmware full-screen provider unless a native
provider already implements their exact timing and format. Panel size alone
does not authorize fabricating a hardware mode or a refresh clock. Preserve the
current desktop mode even when monitor capabilities cannot be read.

The old desktop framebuffer accepted only direct-colour layouts. Offering
8-bit modes also requires programming a fixed RGB 3:3:2 palette with VBE
function 09h and encoding pixels to those indices. VBE function 02h resets DAC
precision to six bits (VBE 2.0, sections 4.2 and 4.11). The internal framebuffer
record describes the index encoding; the boot handoff retains zero physical
direct-colour masks. Full-screen return restores the saved BIOS DAC state.

No QEMU, image build, systemd scope, commit or diary edit is part of this lane.
The implementer report records host evidence, limits and expected boot records.

## Implemented coverage and limits

The base decoder covers EDID 1.3/1.4 explicit detailed, established I/II/III,
standard, additional-standard and CVT-code timings, plus monitor name and
vertical range limits. It deduplicates tuples and calculates DTD rates from
their totals. CTA video data blocks cover VIC 1–127 and CTA DTDs. Unknown
extensions, vendor/extended CTA video collections, failed blocks and capacity
overflow set `CIUKI_MONITOR_INCOMPLETE`. Range-based GTF/CVT mode synthesis,
DisplayID/VTB and newer CTA timing collections are not implemented.

Firmware discovery currently probes controller units 0–3 and retains the first
valid base plus up to three extensions. ACPI examines up to four active/unknown
output devices. There is one monitor record, rather than a multihead topology.
Register fallback covers mobile Savage and NeoMagic; other chip families have
the generic VBE/FP and ACPI paths. Chip dimensions do not supply a verified
pixel clock. Firmware modes remain the authority for physical mode setting.

The 128-entry hardware inventory admits packed linear modes in the VBE 2.0
mode-ID space, 320x200 through 2048x2048; the desktop admits 640x480 and larger
at 8/16/24/32 bpp. Banked-only, planar, larger and OEM modes outside that space
are not desktop scanout modes. DOS exposes the existing VGA/legacy tuples,
five small logical sizes, and up to 48 detected resolutions at 8/15/16/32 bpp.
The boot desktop size receives the first group. An exact BIOS format may use
the existing exclusive provider; other formats retain windowed presentation.
Do not interpret this bounded implementation as universal EDID qualification.
