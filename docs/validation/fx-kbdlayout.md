# Keyboard layout lifetime and switching

Research checked on 2026-11-15, before implementation.

The Windows 98 Resource Kit, Appendix A, “Using Alternate Keyboards”
(`build/rskt/wrkappa_4.htm`, lines 255–315 in the lead's read-only extraction),
describes the Language tab, installed keyboards, Set as Default, the switch
hotkey and the active keyboard indicator. Chapter 31, “HKEY_CURRENT_USER” and
“HKEY_USERS” (`wrkc31_5.htm`, lines 53–75 and 352–359), separates the current
user's keyboard settings from the default profile used for new users.

The online primary API references supplement that historical source:

- [GetKeyboardLayout](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getkeyboardlayout): input locale belongs to a thread.
- [ActivateKeyboardLayout](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-activatekeyboardlayout): activation affects the calling thread, or its process with KLF_SETFORPROCESS.
- [WM_INPUTLANGCHANGEREQUEST](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-inputlangchangerequest): a taskbar/hotkey selection targets the focused window.

The Resource Kit describes the controls, but does not specify a complete
press/release state machine or guarantee that fullscreen games suppress the
hotkey. Those exact-chord and game-lease rules are explicit CiukiOS directive
requirements, rather than quotations from Microsoft documentation.

Repository audit found switching on modifier press, no cancellation for an
interleaved ordinary key, layout state surviving ordinary focus changes,
profile loading starting from US when its file is missing, and settings reload
replacing the active layout with an older snapshot. Setup already writes its
chosen keyboard and default together. USER has thread-local overrides, but its
global settings snapshot resets them when the desktop's active layout changes.

Implementation decisions: accept a switch only after the complete clean chord
has been released; cancel gestures across input ownership changes and mouse
gestures; suppress them during fullscreen leases. Keep application activation
separate from the persisted user default. Explicit default selection and Setup
save the default; logon restores it. Missing profile settings inherit the machine
configuration, with read failures still reported. The logon configuration remains
the machine's Setup-selected default; a standard user's application locale must
not overwrite another user's or the machine's default.

The desktop protocol (`ciuki/desktop.h` in the installed SDK) adds the
`DESK_INPUT_THREAD_LAYOUT` flag to its existing settings packet, without
changing the packet size or syscall ABI. A
setter must carry a valid window identity, key `DESK_INPUT_LAYOUT`, exactly one
value and no persistence flags. The desktop authenticates the window through
its existing connection/generation checks and requires its Win32 thread
identity. Windows belonging to the same process and GUI thread share the
session locale. A window's state packet carries its active locale in field 1,
the durable default in field 13 and this flag for USER consumers. Connection
queries carry the default in both fields. USER applies a window locale to its
thread instead of resetting every thread's HKL. Native windows receive their
own active locale through the existing layout field.

The existing direct tray selector saves an explicit user's selection as the
user default so that it survives the owner's reported reboot case. Keyboard
Properties Set as Default does the same. Modifier hotkeys and application API
activation remain temporary. A named user's selection writes only the user's
profile; the logon screen reads the machine's Setup-selected default. The
logon reader now honors `keyboard_default` even when `keyboard` contains an
older session selection. Old files with only `keyboard` still work.

Physical edges are observed before accessibility filtering: otherwise the
accessibility engine could consume PrintScreen or NumLock, disguising its
own three-key shortcut as a two-key layout gesture. Focus changes cancel
pending gestures and select the incoming window's locale; locale changes
invalidate the complete composed scene (including Magnifier overlays).

The Keyboard Properties page merges only fields edited since it loaded its
snapshot. Installed-layout changes merge individual changed bits. A repeat
speed, blink or indicator save therefore keeps a different applet's newer
default and installed layouts. The desktop's existing reload/save barrier
continues to order a notified Control Panel save before a pending desktop
save; no new settings writer or machine-wide user write is introduced.

The profile reader is shared by the committed LOGON session's desktop startup,
in-desktop user switching and the native Control Panel adapter. A missing
profile inherits the installation settings; an existing partial profile
inherits its keyboard policy before applying its own records. Explicit user
defaults take precedence. Retained snapshots still refuse vanished files and
directory/I/O failures instead of saving fallback values over them. The account
worker's mailbox and the applet reader use separate scratch storage.

The DOS fullscreen route (`apps/dosbox/dosbox.c`, `fullscreen_enter`) transfers
input ownership to the VM; returning produces the desktop RESYNC path. Its
keyboard translation (`src/kernel/vm/dosvm_kbd.c`) is VM-local and does not
write the desktop's locale. The Win32/native fullscreen route is suppressed
by the desktop display/lease guards. The host regression exercises clean
chords, intervening game keys, focus changes, a lease crossing key edges,
RESYNC, one installed locale, same-thread windows and the foreground indicator.

No new user-visible messages, kernel ABI records, vendored sources or panic
paths are introduced. The new installed desktop-header flag is pinned in
`tests/host/abi_layout_test.c` and the API reference is regenerated. The existing
English and Italian UI labels remain applicable. Runtime hardware/game
confirmation is the lead's integration work; this task performs host
verification only.

Host evidence: the window model reaches PASS for 12,806 full-redraw comparisons
on five renderers, including six randomized sequences per renderer. Production
USER, Control Panel actions/frame checks and the three profile-persistence
checks pass. Setup's supported UBSan mode passes all 68 frame goldens; the
production transaction/configuration fixture reaches 43,192 checks. Seven
changed native translation units compile for i686 with the 4 KiB frame guard.
The ABI oracle reaches 4,308 checks, including the new flag's literal assertion;
the separate devctl uniqueness and generated keyboard-table checks pass.

The sandbox rejects the native 32-bit runtime probe, and LeakSanitizer cannot
complete its required ptrace operation. Layout, account/profile, window-model,
Control Panel job, standard Setup, Setup transaction and ABI sanitizer commands
therefore exit unsuccessfully after their functional PASS results. Leak
detection was left enabled wherever the repository runner enables it. These
runs must be repeated outside that restriction before the lead declares the
host integration gate green. Exact commands and final logs are recorded in
`build/codex/fx-kbdlayout-report.md` in the implementation worktree.
