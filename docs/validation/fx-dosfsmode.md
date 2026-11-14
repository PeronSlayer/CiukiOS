# DOS full-screen mode changes (fx-dosfsmode)

Research checked on 2026-11-14 before implementation.

Microsoft's Windows 98 Resource Kit, chapter 25, "Running Games"
(`build/rskt/wrkc25_3.htm`, local read-only copy), describes Alt+Enter and
Screen > Usage > Full-screen as the controls for a game's full-screen usage,
including starting it full screen every time. Its Apps.inf table distinguishes
the `win` usage setting from the `aen` shortcut setting. This is the Windows
9x V86 session model, not Windows NT's NTVDM.
Chapter 28, "The Virtualization Driver" (`wrkc28_3.htm`), identifies the VDD
and describes retaining device state and restoring the correct mode as an
application resumes.

[Microsoft DDK Q75008, Virtual Display Device I/O Trapping](https://jeffpar.github.io/kbarchive/kb/075/Q75008/)
describes the physical display owner, installing a new full-screen VM's state,
and capturing/restoring state when ownership changes. This older DDK article
supports the ownership mechanism; the Windows 98 Resource Kit supplies the
Windows 98 usage policy. A guest mode set is not itself an ownership change.

[VESA VBE Core 3.0](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf),
functions 02h, 03h and 04h, separates setting/querying the current mode from
saving/restoring the adapter state. Keep the original desktop's 04h snapshot
through successive guest 02h mode sets. Continue validating firmware mode
readback, mode information and framebuffer aliases as at initial entry.

[X.Org SavageWriteMode](https://raw.githubusercontent.com/NetBSD/xsrc/trunk/external/mit/xf86-video-savage/dist/src/savage_driver.c)
protects (blanks) the display before programming registers. Initial native
entry inherited blanking from the save operation; repeated native mode sets
must blank again before disabling streams, without saving a new desktop state.

Repository finding: `dosvm_fullscreen_mode_changed` queued a desktop return
for every VBE change, and `display_fullscreen_begin` subsequently refused
entry while the desktop's first repaint was pending. Explicit FULL usage in
the DOS Box also waited for the program's first video frame.

Implementation decision: pin the existing owner across guest video-model
mutation, withdraw/copy back its old direct mappings before changing geometry,
and program the new mode under the same provider and desktop snapshot. Retry
transient busy results within a fixed deadline. A persistent failure requests
the existing contained return path; stop, power, focus and hotkey returns
still take precedence. Explicit PIF FULL/EXCLUSIVE usage requests entry before
launching the command; graphics-only usage can return to its window on text.
Shipped game profiles request FULL, while saved user choices take precedence.
The guest IRQ completion guards exclude the transition wait, following the
existing full-screen parking policy.

Host evidence and outstanding integration validation are recorded in
`build/codex/fx-dosfsmode-report.md`. The lead owns DOS acceptance, the canonical
build and hardware validation.

Host results: the focused VM transition/IRQ-guard tests, display service,
native provider, binary-PIF launch (six groups), Warcraft II, text, six
copy-back races and shortcut inventory/removal pass. Nine changed kernel
units compile for i686 with the canonical 4096-byte stack-frame warning.
Default LeakSanitizer teardown cannot complete in the implementer's sandbox.
The broader direct-VBE test also fails its existing memory-accounting assertion
at `tests/host/dosvm_101_native_test.inc:94`; the same failure was reproduced
using the starting revision's VM sources and fixtures. Neither result is a
green full host suite; see the report for commands and remaining checks.
