# fx-q3gl43: display handoff and Quake III startup

## Research and implementation decision

Research checked on 2026-11-13, before implementation:

- [X.Org xf86-video-savage 2.3.9 source release](https://www.x.org/releases/individual/driver/xf86-video-savage-2.3.9.tar.bz2),
  `src/savage_driver.c`, `SavageGetPanelInfo`, `SavageWriteMode` and
  `SavageSwitchMode`. The locally retained upstream source identifies
  CR6B bit 1 as ActiveLCD. `UseBIOS` defaults to true; the driver uses
  `SavageSetVESAMode` for VESA modes. Its
  [official manual](https://xorg.freedesktop.org/archive/X11R7.5/doc/man/man4/savage.4.html)
  explains that the BIOS knows mobile LCD timing requirements. Preserve
  firmware ownership of panel mode programming; do not admit CRT timing
  recipes merely by dropping the ActiveLCD predicate.
- [id Software Quake III, `code/win32/win_glimp.c`](https://github.com/id-Software/Quake-III-Arena/blob/master/code/win32/win_glimp.c),
  `GLW_SetMode`, `GLW_CreateWindow`, `GLW_InitDriver` and
  `GLW_StartDriverAndSetMode`: the fullscreen CDS request precedes WGL.
  After unsuccessful CDS attempts it can create a working windowed GL
  context and still return `RSERR_INVALID_FULLSCREEN`, leading to another
  driver attempt. A provider-selection record alone does not prove
  fullscreen startup, a frame, or a failed hardware renderer.
- [Microsoft ChangeDisplaySettingsA](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-changedisplaysettingsa):
  success describes an accepted mode change; `CDS_TEST` is a query and
  NULL/0 restores the default. Preserve failure reporting and restoration.
  This API reference establishes the interface, not Windows 98 internals.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc24_4.htm`,
  display troubleshooting: adapter-specific drivers, resolution/depth and
  initialization must be checked together. It supplies no SuperSavage
  panel register recipe. No Resource Kit text or private log is copied.

The hardware capture was read in place. Line 526 is a checkpoint before
the suspend call; line 529 refuses before `desktop-revoke`. Lines 1071–1073
report `suspend=-16`, zero mode-set duration and the unchanged desktop.
`grants.c` can refuse suspension for a current presenter, an existing
suspension, or an inactive session. The old self-test loop stops after the
first EBUSY because its loop guard requires the previous error to be zero.
Fullscreen also checks for an idle presenter before several operations that
can yield, then makes one suspend attempt. Another desktop present can start
in that interval. Fix this class by reserving the presentation gate before
draining existing presentations, with the existing 250 ms fullscreen
presenter budget and a bounded sleep count.
Competing holders and concealed sessions still refuse; timeout releases only
the caller's reservation. No firmware or framebuffer revoke may precede
successful drainage.

Lines 538–540, 811–813 and 943–945 are clean native ActiveLCD refusals.
The same boot subsequently completes firmware DOS fullscreen (615, 839,
1012–1069). These are not evidence of an unsupported LCD. Retain and test
the native-refusal-to-firmware fallback.

Quake III's render3d context is selected at line 6305 on the unchanged
1024x768 desktop generation. This is consistent with the windowed fallback
in `GLW_SetMode`; it is an inference, not a captured application return code.
The earlier temporary windows at 6176–6187
are created and focus returns to Files; the real game window appears at
6192–6200. There is no kernel present-lease grant record or desktop lease
callback record for this launch. Line 6338 attempts Glide3X and line 6399
exits normally. The apparent pre-kernel CDS refusal was silent; instrument
the USER and desktop stages as well as the kernel handoff. Do not claim the
capture proves that Quake III reached a hardware mode set.

## Verification

The class audit also found batch preflight yielding after its initial grant
check. Recheck authority immediately before publishing its fence and
incrementing the presenter count; a batch prepared before a handoff must
not publish after the drain completes. `grant_present` already rechecks
after allocation, and accelerator submission does not yield between its
authority check and presenter registration.

Additional upstream cross-checks used the retained primary sources:
[Mesa 7.7](https://archive.mesa3d.org/older-versions/7.x/7.7/MesaLib-7.7.tar.bz2),
`src/mesa/drivers/dri/savage/savageioctl.c`, `savageDDFinish`, flushes pending
commands before waiting for engine completion;
[Linux 6.1](https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/drivers/gpu/drm/savage/savage_bci.c?h=v6.1),
`savage_bci_emit_event` and `savage_bci_wait_event_reg`, distinguish queued
work from completed events and retain bounded hardware waits. The change
addresses the preceding software admission gate; existing engine fences,
stop, reset and firmware programming remain responsible for hardware
quiescence. No driver code or new register sequence is imported.

An extra ABI run exposed two stale `DESK_V3_STYLES==3647` assertions in the
existing oracle: the already integrated exact-frame and sizing constants
make the mask 130623. Update the literal expectations and pin those existing
constants. No public header or ABI layout changes. The normal ABI command
passes its 4161 contract checks, then fails because this sandbox prevents
LeakSanitizer's ptrace operation; leak detection is not disabled.

Host commands, results, regression evidence and remaining hardware checks
are recorded in `build/codex/fx-q3gl43-report.md`.
