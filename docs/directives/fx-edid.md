# fx-edid: displays and resolutions detected completely (EDID, panel, VBE), offered to desktop, Win32 and DOS

- **Lead:** Claude.
- **Implementer:** Codex gpt-6.1-sol.
- **Effort:** xhigh, with --search.
- **Date:** 2026-11-13 16:35.
- **Base:** wt/beta-img44, the build installed on the owner's trial machine.
- **Deadline:** report by 21:00 CET.
- **Rules:**
  - follow AGENTS.md "Driver method": trust the hardware, and copy working sequences from Linux, X.Org, Mesa and the manufacturers' documents, recording file and version;
  - research first, with the sources in docs/validation/fx-edid.md;
  - host tests that fail on the old code;
  - no commit, no QEMU, no image builds;
  - report in build/codex/fx-edid.md.

## Owner's request (in Italian, translated)

> I would like all screen resolutions to be detected correctly. In Quake 1 the screen resolution currently in use is not offered, and I want the same for the other games, so EDID working 100%.

## Evidence from the owner's machine

The machine is a laptop with an S3 SuperSavage on an LCD panel, ICH4 chipset. It is private: read it in place and never copy it into tracked files.

- `/home/peronslayer/Desktop/CiukiOS/legacy/local/physical/7b994efd/boot-log-0913.txt` (self-test boot) reports `check=display.info mode=0x118 width=1024 height=768 bpp=32 vbe=0x200 vram_kib=15168 modes=16 edid=0 panel=0`. So the EDID is not read and the panel size is unknown.
- In the same log, `native_supersavage ... panel=02 ... refusal=active-lcd`.
- DOS Quake (VESA through the DOS VM's virtual VBE) does not offer the current desktop resolution.

## Task

1. **Detection, in the loader and the kernel.**
   - Read EDID through VBE/DDC (INT 10h 4F15h: BL=00h capabilities, BL=01h blocks, every controller port the BIOS reports, with retries).
   - Fall back the way Linux and X.Org do for laptop panels:
     - the Savage panel size and timings from the chip registers, as in xf86-video-savage `savage_driver.c` (SavageGetPanelInfo) and Linux `drivers/video/fbdev/savage`;
     - VBE OEM and panel extensions where the Savage BIOS provides them;
     - for other drivers, their own panel registers;
     - the ACPI `_DDC` method if present.
   - Parse EDID 1.3/1.4 completely: preferred and detailed timings, standard and established timings, and CEA extension blocks if any.
   - Record `edid=1`, `panel=<w>x<h>` and the list of modes in the boot log and the self-test.
2. **The complete mode list.** Every VBE BIOS mode, filtered by what the panel or monitor supports, plus the panel's native size. Each resolution must appear at 8, 16 and 32 bpp where the hardware can do them. Expose the list consistently to:
   - the desktop and Display Properties: the list of resolutions, with the native size marked;
   - Win32: EnumDisplaySettings and ChangeDisplaySettings;
   - the DOS VMs' virtual VBE (4F00h mode list, 4F01h info, 4F02h set). DOS games such as Quake, Duke3D and Warcraft II must see the current desktop resolution and every real mode, at least 320x200 up to the panel's native size, at 8/15/16/32 bpp as the hardware allows. Keep the existing VM display paths (direct VGA ownership at full screen, scaled windowed presentation) working for the new modes.
3. **Host tests:** EDID parsing on real EDID samples (include a laptop panel without EDID); the Savage panel register path; mode-list consistency across the three consumers; the DOS VBE mode list containing the current desktop mode.
4. **Report:** the expected boot-log records the lead can check on the owner's machine.
