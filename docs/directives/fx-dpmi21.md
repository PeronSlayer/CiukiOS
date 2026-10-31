# fx-dpmi21: protected-mode INT 21h translation behind the advertised MS-DOS DPMI extensions

- **Written:** 2026-10-31 03:21 by the lead. Implementer: a Claude agent (Opus), because Codex is out of usage until 4 November.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dpmi21`, branch `wt/fx-dpmi21` from `wt/fx-dosvm-beta1`.

## Evidence

fx-dosvm-beta1 item 5 (`build/codex/fx-dosvm-beta1-report.md`) moved Jazz Jackrabbit past its F000:104Ch stop. Borland RTM now fails on a pointer returned by INT 21h AH=34h.

The host advertises the MS-DOS DPMI extensions through INT 2Fh AX=168Ah, as Windows 98 does. It does not translate the protected-mode INT 21h calls whose results are real-mode pointers or which pass buffers:
- 34h, the InDOS flag;
- 5D06h, the swappable data area;
- 50h, 51h and 62h, the PSP;
- 09h, a string at DS:DX.

**Lead decision:** keep advertising 168Ah, as Windows 98 does, and implement the translation. Hiding the extensions would diverge from the Windows 98 DPMI host that period programs were written against.

## Scope

1. **Research.** Establish what the Windows 98 DPMI host translates for protected-mode INT 21h, for both 16-bit and 32-bit clients:
   - which functions;
   - how pointer results are returned (selectors to DOS memory, in the caller's bitness);
   - buffer copying through the transfer buffer;
   - what is refused.

   Sources: the DPMI 0.9 and 1.0 specifications, Microsoft's documentation of the MS-DOS extensions API (168Ah vendor entry), the Windows 98 DDK, and the HDPMI, DOSBox-X and DPMI-hosting parts of DOSEMU or FreeDOS where they document the same behaviour. Record the sources and the resulting table in `docs/validation/fx-dpmi21.md`.
2. **Implement the translation** in the VM's DPMI host for at least:
   - 34h, 5D06h, 50h, 51h, 62h and 09h;
   - the other INT 21h functions the research shows Windows 98 translates for protected-mode clients.

   Pointer results become valid selector:offset pairs for the client. Buffers go through the host's transfer buffer with correct sizes and bounds. Unknown or unsafe functions are refused as Windows 98 refuses them, never passed through with raw segments.
3. **Tests.**
   - A host test per function family, for a 16-bit and a 32-bit client, failing before and passing after.
   - Jazz's path replayed from a scratch copy of the shareware archive (`build/downloads/dos-titles/`, read-only; delete the copy afterwards). It reaches its title screen, or the report names the next stop.
4. **Verification.** Run with `nice -n 19` and leak detection:
   - `bash scripts/test/host_kernel_tests.sh --dosvm`;
   - `tests/host/audio/run.sh`;
   - H57 `--deice`;
   - `run_file_api.sh`;
   - `test_kernel_latency.py`.

## Rules

- Never commit or stage. No QEMU, `systemd-run` or image builds.
- Never put game bytes into tracked files.
- Write the report to `build/codex/fx-dpmi21-report.md`.
