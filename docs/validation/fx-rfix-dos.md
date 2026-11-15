# DOS CP850 cross-review corrections

Scope: all five findings in `build/codex/reviews/fx-doscp850-review-0509.md`.
The seven-line `fx-rfix-dos` directive contains no further amendments or lead
notes. The M02 requirement is conditional on an fx-gaps-a review; no such review
is supplied in this worktree.

Research and implementation decisions, recorded before implementation:

- The [FreeDOS COUNTRY source](https://github.com/FDOS/country/blob/master/country.asm)
  and the pinned K2043 table both map CP850 byte 98h to decimal 99 (`c`).
  [Microsoft's CP850 mapping](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/PC/CP850.TXT)
  identifies 98h as U+00FF. Its uppercase U+0178 is absent from CP850. Preserve
  98h, just as the IFS preserves that Unicode spelling, and restore the binding's
  idempotence invariant for Italian as well as English. Keep all other pinned
  table entries unchanged; document and hash the fork modification.
- [Microsoft's FAT specification 1.03](https://www.cs.fsu.edu/~cop4610t/assignments/project3/spec/fatspec.pdf),
  pp. 30–32, requires collision checking after lossy OEM conversion. Native FAT
  remains CP437. Legacy aliases absent from CP850 need distinct, resolvable
  session aliases. Derive their numeric tails from the stable directory entry
  index, check against real names and directly representable session names,
  and resolve each input component through that same view. Do not mutate disk
  aliases or use a lossy `_` spelling as an object address. Keep native names
  for access checks and wildcard deletion.
- [GetOEMCP](https://learn.microsoft.com/en-us/windows/win32/api/winnls/nf-winnls-getoemcp)
  identifies the system OEM page; [OemToChar](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-oemtochara)
  converts OEM to ANSI or Unicode. All eight USER32 OEM conversion entry points
  must select the same 437/850 page as KERNEL32, retaining ANSI 1252 and existing
  buffer, terminator and in-place behaviour.
- [SeaBIOS keyboard source](https://github.com/coreboot/seabios/blob/master/src/kbd.c),
  `scan_to_keycode`, establishes Alt+number-row BIOS words 7800h–8300h.
  Keep these through Italian punctuation translation while preserving AltGr
  and Ctrl+Alt layout translation. [Microsoft's Italian layout](https://learn.microsoft.com/en-us/globalization/keyboards/kbdit)
  and [FreeDOS KEYB](https://help.fdos.org/en/hhstndrd/base/keyb.htm) confirm the
  layout/BIOS translation boundary.
- [Microsoft's CP437 mapping](https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/PC/CP437.TXT)
  defines the VGA ROM font byte positions. Console history stays Latin-1;
  convert at the VGA text-memory boundary. Use `?` for unrepresentable glyphs
  rather than displaying unrelated symbols. LFB glyphs and serial bytes retain
  their existing encodings.

The owner's read-only Windows 98 Resource Kit extraction was inspected at
`/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkappa_3.htm:655–691`.
Appendix A distinguishes the installed MS-DOS page from Windows regional
settings and describes CHANGECP changing fonts/configuration for later sessions.
These corrections retain fixed-session Windows 9x V86 behaviour. They do not
introduce NTVDM or live DOS page switching. Microsoft
[COUNTRY.TXT](https://jeffpar.github.io/kbarchive/kb/117/Q117850/), section 4,
confirms Italy 039, OEM850 and IT 141/142. FreeDOS
[COUNTRY](https://help.fdos.org/en/hhstndrd/cnfigsys/country.htm),
[NLSFUNC](https://help.fdos.org/en/hhstndrd/base/nlsfunc.htm) and
[DISPLAY](https://help.fdos.org/en/hhstndrd/base/display.htm) separate NLS,
page switching and font responsibilities.

Host verification and finding-to-test locators are recorded in
`build/codex/fx-rfix-dos-report.md`. Guest, image and hardware qualification
remain with the lead.

Host outcomes: fork provenance passes 12 tests; the latency suite exits zero
with 15 passes and its existing LSan-related skip (the console regression
passes). The standalone binding matrix reaches 557 checks with zero failures.
The file API fixture passes the new enumeration/literal-find/open/delete,
LFN, directory and wildcard checks and reports zero live allocations at cleanup.
The USER32 PE census and compiled dialog PE-loader retries pass after staging
the unchanged, hash-verified local Wine headers. The keyboard fixture passes
the number-row and retained Italian Alt+ISO chords and the CP850 font checks.

Several aggregate commands still exit nonzero because LSan cannot inspect
sandbox processes; their leak detection was retained. The separate WinEvent
assertion at `tests/host/win32/dialogs/dialogs.inc:1023` also reproduces with
the original USER32 text unit. These remain lead-owned validation items;
functional PASS markers do not close the integrated host gate. Exact commands,
exit statuses and before-fix controls are in the report above.
