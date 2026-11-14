# Full-screen return during a DOS mode change (fx-dosfix48)

Research checked on 2026-11-14 before implementation.

Microsoft's Windows 98 Resource Kit, chapter 25, "Running Games"
(`/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc25_3.htm`, read-only),
documents Alt+Enter as the full-screen control and lists Alt+Enter, Alt+Tab
and Ctrl+Esc separately among the PIF shortcut settings (table 25.2).
Chapter 28, "The Virtualization Driver" (`wrkc28_3.htm`), describes VxDs
and identifies the VDD. This concerns Windows 9x DOS VMs, not NTVDM.

[Microsoft DDK Q75008, Virtual Display Device I/O Trapping](https://jeffpar.github.io/kbarchive/kb/075/Q75008/)
describes retrapping I/O when the physical display owner loses access and
retaining the VM's register state across an ownership change. This earlier
DDK article supports the ownership mechanism, not a claim about Windows 98
hotkey queue timing. Keeping a return request until the active transfer ends
is the directive's required policy; the cited documentation does not specify
that race's exact implementation.

[VESA VBE Core 3.0](https://pdos.csail.mit.edu/6.828/2018/readings/hardware/vbe3.pdf),
functions 02h and 04h, distinguishes setting a mode from saving/restoring the
adapter state. A guest mode change must retain the existing provider lease
and desktop snapshot unless an explicit return or a real failure requires
the normal return path.

Repository findings and implementation decisions:

- The input handler swallowed Alt+Enter/Alt+Tab while `fullscreen_busy`
  before setting `fullscreen_return`. Queue an owner's return even while
  busy, immediately retrap its VGA ports, and leave physical capture/restore
  to the worker after the mode-change pin is released. Keep the entry
  inhibition when there is no owner, and honor PIF guest shortcut routing.
  Ctrl+Esc currently has no full-screen return action in this handler; it
  continues through the guest keyboard path.
- The bitmap test called `dosvm_fullscreen_mode_changed` without its paired
  `dosvm_fullscreen_mode_begin`. Since fx-dosfsmode, completion deliberately
  does nothing without that transaction. Exercise the real begin/completion
  lifecycle and verify revocation during it and regrant after completion;
  do not restore the former unconditional desktop return.
- After that assertion, the power-entry race test also expected a permanent
  windowed refusal for power's transient inhibition. fx-dosfsmode preserves
  `-EBUSY` for this race; check that result and the complete rollback instead.
- The full default group then reached an unchanged PIF Retain video memory
  oracle requiring the maximum `DOS_VBE_BYTES` allocation. fx-edid allocates
  the advertised backing (1 MiB for this fixture), as already covered by
  fx-vbeacct. Expect `DOS_VBE_LEGACY_BYTES` and verify that the actual backing
  is pinned; leave allocation and PIF policy unchanged.
- The fx-22 coroutine assumed its first worker poll could restore the
  desktop while the mode-set continuation was still pinned. Model subsequent
  worker polls and verify that the completed guest text model survives the
  deferred return, with no early provider restore.

Host commands, results and integration items are recorded in
`build/codex/fx-dosfix48-report.md`. QEMU, image builds and hardware validation
belong to the lead.
