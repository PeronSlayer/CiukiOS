# Duke3D SVGA mapping and DOS audio lifetime

Directive: [fx-duke3dsvga](../directives/fx-duke3dsvga.md).

## Research and implementation decision

- [DPMI specification, 0800h](https://www.delorie.com/djgpp/doc/dpmi/api/310800.html):
  a device mapping may return an existing virtualized region. General RAM,
  low memory and host-owned ranges must remain inaccessible. Preserve the
  VM-local LFB token and its RAM/temporary display-lease backing.
- [VESA VBE/Core 2.0](https://www.phatcode.net/res/221/files/vbe20.pdf),
  functions 00h/01h: TotalMemory is capacity in 64 KiB units; PhysBasePtr
  identifies the linear framebuffer. Both the window and fullscreen BIOS
  publish E0000000h, independently of the physical adapter BAR.
- [Build engine author's VESA notes](https://advsys.net/ken/build.htm),
  “VESA 2.0 patch”: failed DPMI 0800h causes Duke3D/Shadow Warrior to exit
  after setting SVGA, often leaving an unreadable screen. Windows 95/98/ME
  support the LFB path; the author's NT workaround is not the desired fix.
- [DPMI 0009h](https://www.delorie.com/djgpp/doc/dpmi/api/310009.html) requires
  descriptor DPL equal to caller CPL. The trial's CX=8092h asks for DPL 0,
  invalid for the CPL 3 client. Keep the refusal.
  [0001h](https://www.delorie.com/djgpp/doc/dpmi/api/310001.html) cannot free a
  descriptor allocated with 0100h; DOS-memory blocks require 0101h. The
  existing DOS/4GW cleanup-sweep test covers that refusal.
- [Creative Sound Blaster Hardware Programming Guide](https://www.phatcode.net/res/243/files/sbhwpg.pdf),
  sections 2-3 and 3-5–3-6: reset initializes the DSP; auto-init DMA repeats
  blocks until explicitly stopped. An application return alone cannot stop
  an emulated DMA engine. Reset the complete virtual audio adapter at the
  observed outer EXEC completion, including queued and rendered sound.
- Microsoft *Windows 98 Resource Kit*, chapter 28, “The Virtualization
  Driver” and “Virtual Machine Manager”, owner's read-only
  `build/rskt/wrkc28_3.htm` and `wrkc28_4.htm`: each DOS application has a VM;
  VxDs maintain and restore each application's device state. The earlier
  [Microsoft VMM DDK lifecycle contract](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/),
  sections 17.4.2–17.4.3, specifies non-runnable suspension and device
  notification before VM destruction. These are V86/VxD lifecycle semantics,
  not NTVDM. Retaining a Finished window must not retain sounding devices.
  Suspend freezes devices and silences the mixer; resume restores the
  retained virtual state, rather than resetting an application's DMA setup.
  Chapter 25, `wrkc25_1.htm` explicitly includes timers and sound in DOS
  device virtualization, and `wrkc25_3.htm` documents keeping a completed
  batch's VM window open with “Close on exit” unselected. Window retention
  is separate from the lifetime of the completed application's device use.

Repository comparison: `dosvm_vbe_init()` admitted the largest offered
frame (3 MiB on a 1024x768x32 inventory), or the firmware's larger VRAM size.
`dosvm_vbe_map()` correctly used E0000000h but can refuse the trial's
003FFFFFh-byte request either at that capacity check or when allocating
the entire host-sized aperture from the guest's pool. The original failure
record does not distinguish those branches. Give the virtual adapter a 4 MiB
minimum, consistently advertised and backed lazily, growing with offered
modes rather than the host's total VRAM. Keep its 16 MiB ceiling,
existing pool quota, pin accounting, exact mapping bounds and direct lease
revocation. This costs 1 MiB more on the 3 MiB inventory, and 3 MiB more on
the legacy-only inventory, only once VBE is used. A 16 MiB hardware aperture
with the same modes now retains 4 MiB instead of 16 MiB. No VM memory limit
or hardware RAM reservation changes. The supplied T23 boot evidence reports
523260 KiB usable RAM, 859 free DMA pages and 125216 free NORMAL pages;
the first ledger has 2850 reserved DMA pages and 768 reserved NORMAL pages.
These are measurements from that boot, not a new hardware qualification.
The bounded first-map records now name size, capacity, hardware VRAM, pool
usage and quota so the lead can confirm which old failure applied.

[Quake's original DOS VESA backend](https://github.com/id-Software/Quake/blob/master/WinQuake/vid_ext.c),
`VID_InitExtra`, also requests a fixed 400000h-byte DPMI mapping after
reading PhysBasePtr. The minimum covers both this request and Build's
003FFFFFh request; callers need not request only the visible frame size.

## Title audit

The installed calibration for Duke3D and Shadow Warrior uses their original
320x200 screen configuration. The normal Duke acceptance case supplies no
`video_mode` override. Its passing VGA path does not qualify VESA mapping.
The existing [DOS VESA suite](../../tests/suites/dos-vesa.json) supplies three
Duke SVGA overrides; their live execution and checkpoint qualification remain
with the lead.

The pinned installed Duke3D and Shadow Warrior executables both contain the
Build physical-to-linear mapping failure diagnostic. Descent II's installed
executable contains a VESA DPMI-mapping failure status, so its high-resolution
initialization belongs in this audit too; a string identifies a code path,
not proof that a particular mode executed it. Quake's published backend
explicitly maps 4 MiB from the mode's PhysBasePtr; its installed default
selects VGA. Blood is absent from the configured title inventory. All these
clients, when using INT 31h/0800h, enter the same checked mapper, independent
of extender. The host tests cover both 16- and 32-bit clients, the Build and
Quake sizes, all three SVGA geometries, allocation pressure and the display
lease. They do not establish gameplay compatibility of the title binaries.

The observed outer EXEC return previously only published PROGRAM_RETURNED.
The VM clock kept advancing SB auto-init DMA, and the mixer retained OPL,
MIDI and DAC state even when the VM was parked. Reset at outer completion;
discard producer queues and invalidate the consumer's cached render state.
Suspension uses the same consumer invalidation while retaining guest device
registers and DMA position. Physical MIDI cleanup remains on the audio worker.
Reset marks DMA windows for unpinning at the monitor's existing settle point;
an inner EXEC return preserves the outer program's devices. Suspension still
collects cadence diagnostics while device time and sample production freeze.

Host verification, the title audit and required lead QEMU/T23 checks are
recorded in `build/codex/fx-duke3dsvga-report.md`.
