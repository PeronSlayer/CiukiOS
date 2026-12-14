# fx-dpmi21: protected-mode INT 21h behind the MS-DOS DPMI extensions

Research and implementation: 2026-10-31, directive
`docs/directives/fx-dpmi21.md` (in git history). Host evidence only (no QEMU, no image); the
implementation report with the exact commands is
`build/codex/fx-dpmi21-report.md`. This is the Windows 9x VMM DOS-session
interface (a DPMI host in a V86 VM), not Windows NT NTVDM.

## Problem

Since fx-dpmi16 the host answers INT 2Fh/168Ah `MS-DOS`, as Windows 98 does.
A client that finds the extensions calls DOS with `INT 21h` in protected
mode and passes selectors. The host reflected those calls like any other
interrupt (DPMI 0.9 section 3.2: general registers cross, segment registers
are undefined): DOS saw DS=ES=0, and DOS's segment results came back as raw
paragraphs. Borland RTM (Jazz Jackrabbit, fx-dosvm-beta1 item 5) then wrote
through the InDOS pointer of INT 21h/34h (`mov byte es:[bx],1` with ES=00D9h,
a paragraph, as a selector) and stopped with #GP at 00B7:1E58.

## Sources

- Microsoft, [MS-DOS API Extensions for DPMI Hosts, pre-release 0.04](https://docs.pcjs.org/specs/dpmi/1991_03_11-MSDOS_DPMI_EXTENSIONS.pdf)
  (1991-03-11), the document behind the 168Ah `MS-DOS` answer:
  - section 2: "The MS-DOS extensions are supported by all versions of
    Enhanced mode Windows";
  - section 5 (32-bit programs): pointers are 48-bit; 3Fh/40h take ECX;
    "Hosts that support 32-bit programs will ignore and not modify the high
    word of an extended register unless the DOS or BIOS call returns a
    pointer";
  - section 6: data a call needs is copied to a real-mode buffer, DOS gets a
    pointer to the copy, large reads are split and "invisible to the
    caller"; flags and all non-segment registers come back;
  - section 7: the protected-mode DTA is mapped to the real-mode DTA, and is
    the PSP selector while the DTA is PSP:80h;
  - section 8.1: INT 20h/25h/26h/27h and INT 21h 00h, 0Fh, 10h, 14h-16h,
    21h-24h, 27h, 28h "are not supported in protected mode. They will fail
    if called";
  - section 8.2: 25h/35h set/get the protected-mode vector; 31h keeps
    protected-mode memory (fx-dosvm-beta1); 32h and 65h return real-mode
    addresses inside their buffers; 44h 02h-05h over 2 KiB may fail outside
    the first megabyte; 44h/0Ch only minor codes 45h/65h; 48h-4Ah allocate
    protected-mode memory, (E)BX=-1 asks for the largest block; 4Bh only
    AL=0, environment ignored, 32-bit block with an FWORD command tail.
- DPMI Committee, [DPMI 0.9](https://www.phatcode.net/res/262/files/dpmi09.html)
  sections 3.2 (default reflection) and 8.3 (0002h segment-to-descriptor:
  shared, never freed).
- HDPMI (HX DOS extender 3.24, Japheth), a DPMI host that implements the
  same extension for 16- and 32-bit clients:
  [HDPMI.TXT](https://github.com/Baron-von-Riedesel/HX/blob/master/Src/HDPMI/HDPMI.TXT)
  section 6.9 (the translated function list, 8 KiB static translation
  buffer, temporary 64 KiB buffer for large reads and writes),
  [INT21API.ASM](https://github.com/Baron-von-Riedesel/HX/blob/master/Src/HDPMI/INT21API.ASM)
  (jump table; 34h/52h `es_segm2sel` with `movzx ebx,bx`; 51h/62h
  `getpspsel`; 50h `bx_sel2segm`; 5Dh: 00h-05h error, 06h DS:SI translated,
  07h-09h passed, 0Ah 22 bytes copied; FCB I/O `unsuppcall`; the EXEC block
  "used by Win9x, WinXP, DPMIONE and 32RTM": for 32 bit no environment and
  QWORD pointers),
  [HELPERS.ASM](https://github.com/Baron-von-Riedesel/HX/blob/master/Src/HDPMI/HELPERS.ASM)
  and [I31SEL.ASM](https://github.com/Baron-von-Riedesel/HX/blob/master/Src/HDPMI/I31SEL.ASM)
  (`allocxsel`: one cached selector per real-mode segment, the PSP
  selector reused).
- DOSEMU2, [MS-DOS API translator](https://github.com/dosemu2/dosemu2/blob/devel/src/plugin/msdos/msdos.c)
  (`msdos_pre_extender`/`msdos_post_extender`): `TRANSLATE_S` of ES for
  34h/35h/52h, DS for 32h, 5D06h/5D0Bh and 6300h, ES for 59h only when
  AX=22h; 51h/62h return the client's PSP selector; 2Fh returns the PSP
  selector for the default DTA; 09h copied to the '$'.
- Ralf Brown's Interrupt List, [INT 21h](https://www.ctyme.com/intr/int-21.htm),
  for each function's real-mode registers and buffer sizes (FCB 37/44
  bytes, find data 43 bytes, LFN find data 318 bytes, volume serial 25
  bytes, SDA pointer in DS:SI with sizes in CX/DX).
- The local Windows 98 Resource Kit extractions (`build/rskt`, `build/rskt2`
  of the primary checkout) contain no mention of DPMI or of the
  protected-mode DOS translation; they give no register-level detail.

No Windows 98 runtime was measured for this directive. The table below
follows the extension document; where the document is silent (exact
refusal codes, buffer sizes of the less common calls) it follows HDPMI and
DOSEMU, which implement it for the same programs. Windows 98's own
translation buffer size is not documented in these sources.

## Function table

"Reflect" is the default reflection: EAX-EBP and flags cross unchanged,
DS=ES=0 in real mode, the caller's selectors restored. "TLB" is the host's
translation buffer (below). Pointer results are selectors whose base is
DOS's segment, from the shared 0002h alias pool; a 32-bit client's offset
register is zero-extended for them (section 5).

| AH (AL) | Extension document / reference hosts | CiukiOS (fx-dpmi21) |
| --- | --- | --- |
| 01h-08h, 0Bh, 0Dh, 0Eh, 18h-1Eh not listed below, 2Ah-2Eh, 30h, 33h, 36h, 37h, 3Eh, 42h, 45h, 46h, 4Dh, 54h, 58h, 5Ch, 66h-68h, 6Ah, 6Bh, unknown functions | section 8: everything not listed works as in real mode; nothing to translate | reflect (unchanged from before) |
| 00h, 31h, 4Ch | sections 8.2, 8.2.2, 8.2.9 | existing termination/resident paths |
| 09h | copied to a real-mode buffer (section 6; HDPMI `copy$_dsdx_2_tlb`, DOSEMU) | '$' string through the TLB, 2 KiB per DOS call, at most 64 KiB, cut at the segment limit; AL=24h, (E)DX kept |
| 0Ah, 0C0Ah | HDPMI `intr210A` | buffer (max+2 bytes) in and out |
| 0Fh, 10h, 14h-16h, 21h-24h, 27h, 28h | section 8.1.2: not supported, fail | CF=1, AL=FFh, DOS not called, `[dpmi] dos_refused` |
| 11h-13h, 17h | supported (not in 8.1.2); HDPMI `intr2111` | FCB (37 bytes, 44 extended) in and out; 11h/12h also the DTA result |
| 1Ah, 2Fh | section 7; HDPMI `dtaadr`; DOSEMU `user_dta_sel` | 1Ah records the protected-mode DTA; DOS's DTA is that memory below 1 MiB, else a 128-byte per-client mirror in the TLB; 2Fh returns the recorded DTA, before any 1Ah DOS's DTA (PSP:80h as the PSP selector, otherwise a selector for its segment) |
| 1Bh, 1Ch, 1Fh, 32h | DS:BX pointers (HDPMI `ds_segm2sel`, DOSEMU) | DS translated unless AL=FFh |
| 25h, 35h | section 8.2.1: protected-mode vectors | INT 31h 0205h/0204h rules; the IVT is untouched |
| 26h, 55h | PSP segment in DX (HDPMI 55h) | DX selector to segment; refused when it names no DOS memory |
| 29h | HDPMI `intr2129` | DS:SI string (128 bytes) in, ES:DI FCB in and out, SI advanced by what DOS parsed |
| 34h, 52h | HDPMI `es_segm2sel`, DOSEMU | ES translated, (E)BX offset |
| 38h | section 8.2.3: 34-byte buffer | DX=FFFFh reflect; else 34 bytes in and out |
| 39h-3Dh, 41h, 43h, 5Bh, 6Ch | ASCIIZ copied (section 6) | ASCIIZ up to 271 bytes and NUL |
| 3Fh, 40h | section 8.2.4: ECX/EAX for 32 bit; split through the buffer | a buffer below 1 MiB goes to DOS by its segment (up to FFF0h per call); otherwise TLB chunks (up to 15.5 KiB); the count stops at the segment limit; AX/EAX is the total, CF only when nothing moved |
| 44h 02h-05h | section 8.2.5 | CX bytes through the TLB; larger than the free TLB: refused (AX=8) |
| 44h 0Ch | section 8.2.6: only minor codes 45h/65h | 2 bytes; other minor codes refused |
| 44h 0Dh | HDPMI translates the block | 46h/66h 25 bytes, 47h/67h/68h 2 bytes, 60h up to 50h bytes; 4Ah/4Bh/6Ah-6Ch/70h/71h reflect; others refused |
| 44h other | register based | reflect |
| 47h | HDPMI `intr2147` | DS:SI ASCIIZ (64 bytes) out |
| 48h, 49h, 4Ah | section 8.2.7; HDPMI `intr2148` (0501h and selector tiles) | DPMI memory with one selector (32 bit) or 64 KiB tiles, the first covering the block (16 bit); -1 gives CF, AX=8, (E)BX=largest; 49h/4Ah on a 0100h block as 0101h/0102h, on another conventional selector by its segment; anything else AX=9 |
| 4Bh | section 8.2.8; HDPMI EXECPM | AL=0: path, block, command tail (128) and FCBs (37) copied, environment 0 unless a 16-bit block names DOS memory; AL≠0 refused |
| 4Eh, 4Fh | path and DTA copy (HDPMI, DOSEMU) | ASCIIZ; the 43-byte result reaches a DTA above 1 MiB |
| 50h | HDPMI `bx_sel2segm` | selector to segment; refused when it names no DOS memory |
| 51h, 62h | HDPMI `getpspsel`, DOSEMU | the client's PSP selector; another PSP gets a selector |
| 53h | HDPMI | BPB (53 bytes) in, DPB (61) in and out |
| 56h | two ASCIIZ | DS:DX and ES:DI |
| 57h 02h/03h | extended attributes (no DOS 7 support) | refused |
| 59h | ES:DI only for AX=22h (HDPMI, DOSEMU) | ES translated when AX=22h |
| 5Ah | ASCIIZ out with the new name | in and out through the NUL |
| 5Dh | HDPMI `subsys5d`, DOSEMU | 06h/0Bh DS:SI translated; 07h-09h reflect; 0Ah 22 bytes in; others refused |
| 5Eh | HDPMI 5E00h | 00h 16 bytes out, 01h 16 in, 02h CX (≤ 64) in, 03h 64 out, 04h/05h reflect; others refused |
| 5Fh | DOSEMU | 00h/01h/07h/08h reflect, 02h/05h 16 + 128 bytes out, 03h/04h in; others refused |
| 60h | DS:SI to ES:DI | ASCIIZ in, 128-byte ASCIIZ out |
| 63h | 00h returns DS:SI | DS translated when AL returns 0 |
| 65h | section 8.2.10: inner pointers stay real-mode | 00h-07h ES:DI (CX bytes), 21h/A1h DS:DX (CX), 22h/A2h ASCIIZ, 20h/23h/A0h reflect; others refused |
| 69h | 25-byte serial block | 00h/01h in and out; others refused |
| 70h 00h-02h | Windows 95 international ES:DI | refused |
| 71h | HDPMI LFN set | 39h-3Bh, 41h-43h, 47h, 4Eh, 4Fh, 56h, 60h, 6Ch, A0h, A1h, A6h-A9h, AAh translated; others CF, AX=7100h (LFN not supported) |
| 73h | HDPMI 02h-05h | 00h reflect, 02h/03h buffers (≤ 256 bytes); others CF, AX=7300h |

A pointer that is not the client's memory (bad selector, offset past the
limit, unmapped page) is refused with CF and AX=5; no TLB space, transition
record or real-mode stack left gives CF and AX=8. Every refusal leaves one
rate-limited record `[dpmi] dos_refused vm= client= ax= bx= cx= dx= ds= es=
why=` (the first eight, then one per second).

## Decisions

- **Keep 168Ah and translate** (lead decision in the directive). Hiding the
  extensions would diverge from the Windows 98 host the programs target.
- **Translation buffer.** 16 KiB at C2000h-C5FFFh, writable guest pages
  inside the existing C0000h-C7FFFh reservation, below the real-mode host
  stack (`dos-dpmi-contract.md` amendment). It is neither conventional nor
  UMB memory, so no program loses memory to it. The first 512 bytes hold one
  128-byte DTA mirror per client; the rest is a stack of per-call buffers
  that every transition record gives back, like the real-mode stack, so a
  nested call (an IRQ handler's INT 21h, a child's EXEC) gets its own space.
  HDPMI uses 8 KiB plus a temporary 64 KiB buffer; here large transfers are
  chunked and conventional-memory buffers go to DOS directly (HDPMI's
  `?OPTIMIZETLBCOPY`).
- **Pointer results** use the 0002h alias pool (one shared selector per
  segment, never freed), as HDPMI's `allocxsel` cache and DOSEMU's
  `ConvertSegmentToDescriptor` do.
- **Unknown functions** keep the default reflection with DS=ES=0: a
  register-only vendor call still works, and no selector reaches DOS as a
  segment. Known pointer calls the table does not translate are refused.
- **Multi-call operations** (09h, 3Fh, 40h) keep their progress in the
  transition record and issue the next DOS call from the host stub, so the
  client sees one INT 21h; the DOS file observer sees each DOS return before
  the next call.

## Jazz Jackrabbit (shareware, `jazz.zip`)

Host replay with the production DOS VM/DPMI code and libx86emu
(`tests/host/dosvm_guest.c`), on the hash-pinned FreeDOS 1.3 reference guest
and on the kernel=unified CiukiDOS guest (the fork qualified by the H57 run),
from a scratch copy of `build/downloads/dos-titles/jazz.zip` (SHA-256
`ed025415c0bc5ebc3a41e7a070551bdfdfb0b65b5314241152d8bd31f87c22da`),
deleted afterwards. Not QEMU or hardware evidence.

- Before: `#GP` at 00B7:1E58 on the InDOS pointer, then RTM's register dump
  printed through untranslated 09h (garbage from 0000:DX).
- After the translation, two host-replay CPU gaps showed up and were fixed
  in the test CPU (`tests/host/dosvm_guest_cpu.c`), not in the kernel:
  LAR/LSL/VERR/VERW with a memory operand (RTM's `lar ax,[bp+4]` at
  00B7:9316 raised #UD), and segment faults that left libx86emu's register
  changes behind (RTM's `retf` into a not-present JAZZ.EXE segment was
  retried with ESP four bytes too high). A real CPU does neither.
- Then: RTM loads JAZZ.EXE through translated 3Dh/3Fh/42h calls, the game
  sets mode 13h and shows its own "Please run SETUP to configure your sound
  card" screen (no SOUNDCRD.INF: the shareware archive ships unconfigured).
  With SETUP.EXE run first as in the owner's playbook (SB16 at A220 I7 D1
  H5), JAZZ.EXE opens SOUNDCRD.INF, shows its first-run "Gameplay options"
  dialog and, after Done, its title screen ("Jazz Jackrabbit, (C) 1994 Epic
  MegaGames"). No `[dpmi] dos_refused` record, no VM fault, 0 unexpected
  CPU events. The unified guest reaches the same title screen with its
  files served by the VMM's DOS file API (1,101 translated calls: 1,005
  3Fh, 27 3Dh, 23 40h, 28 50h, 14 51h, one each 34h, 5D06h, 2Fh, 3Ch).
- Separate finding on the unified guest only, not a DPMI path: SETUP.EXE
  (real mode) changes directory with INT 21h/3Bh `C:\JAZZ\` (trailing
  backslash); the prompt then reads `C:\JAZZ\>` and the next `JAZZ.EXE`
  resolves (INT 21h/7160h) to `C:\JAZZ\JAZZ\JAZZ.EXE`, error 3. The FreeDOS
  reference guest runs the same sequence correctly. The replay retypes
  `CD \JAZZ` between the two programs; the defect is left to its own
  directive.
