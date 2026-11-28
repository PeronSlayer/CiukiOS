# Patch 0001: reproducible date

The lead authorised this patch in f3-55 Amendment 1 (2026-10-21) after the
pinned native Open Watcom 1.9 compiler rejected redefinition of its predefined
`__DATE__` macro with E1100. The kernel is **unmodified except patch 0001
(reproducible date)**. The untouched nested source archive and its ledger
remain the upstream authority.

`0001-reproducible-date.patch` SHA-256:
`816cca4f5bd4542013073cbd60246b78e9342db200262cb6a941aafd543c8045`.

The only two timestamp uses in the pinned K2043 archive are
`hdr/version.h:48` (kernel banner) and `sys/sys.c:989` (SYS banner). Both use
`CIUKI_BUILD_DATE` after this patch and fall back to upstream `__DATE__` when
the macro is absent. There is no `__TIME__` or `__TIMESTAMP__` use in this
archive. No executable logic or other string changes. Source line endings
are preserved. FreeCOM changes belong to f3-58.

`../build.json` pins the K2043 release date `May 14 2021`, time `00:00:00`,
UTC epoch 1620950400, patch hash and both changed file hashes. The date is
confirmed by `APPINFO/KERNEL.LSM` in the pinned kernel package. Amendment 3
passes the two build macros through the generated external forced include
`ciuki-build-date.h`, using only the space-free relative command-line token
`-fi=../ciuki-build-date.h`. It never redefines `__DATE__` or `__TIME__`.
The exact header is part of the build record and corresponding-source bundle.
The native compiler probe uses the same option and SYS working directory.
All 181 source hashes and both external inputs are checked after make.

The external `MAKE` setting also supplies the forced include through wmake's
command-line `CFLAGST` override: `sys/makefile` does not consume `ALLCFLAGS`.
That override retains the exact upstream Watcom flags and Linux `.obj`
suffix. The two date sites therefore receive the same fixed manifest values.

Research: [K2043 release](https://github.com/FDOS/kernel/releases/tag/ke2043),
[Open Watcom 1.9 release](https://github.com/open-watcom/open-watcom-1.9/releases/tag/ow1.9),
[getting started](https://open-watcom.github.io/open-watcom-1.9/c_readme.html),
[compiler forced-include option](https://open-watcom.github.io/open-watcom-1.9/cguide.html),
[wmake command-line macro precedence](https://open-watcom.github.io/open-watcom-1.9/tools.html#Open_Watcom_Make_Command_Line_Format).
The checked local inputs are the release archives, never master sources.

Amendment 3 supersedes the masked vendor byte comparison: UPX 5.2.1 rejects
the flattened SYS wrapper with `NotPackedException`; no wrapper reconstruction
is required. UPX's unused pin and unpack tooling are removed. Acceptance is
byte-identical raw rebuilds under different observed host dates, roots and
input mtimes, plus 100% identical results in the unchanged f3-48 differential
battery (lead-run). A host qualification does not claim behavioural success.
The original vendor hash and size accompany the raw rebuild's size and Wlink
section layout. Input mtimes 946684800 and 1609459200 are separate from both
the fixed release date and the observed host clock.

# Patch 0003: the shell announces its state (FreeCOM 0.85a)

fx-batchpause (2026-11-27). The first change to the pinned FreeCOM 0.85a
sources (`../../freecom-0.85a-sources.zip`); the rest of f3-58 (branding,
ported commands) is not part of it. `../shell.json` pins the patch and the
SHA-256 of its four postimages; `scripts/unified_shell.py` applies it with
exact context (no offset or fuzz) and builds the shell with upstream's own
`build.sh wc <language>` and the Open Watcom 1.9 tools of
`config/openwatcom.json`, once for English and once for Italian.

| File | Change |
| --- | --- |
| `include/batch.h` | `CIUKI_SHELL_BUSY` 0, `CIUKI_SHELL_PROMPT` 1, `CIUKI_SHELL_BATCH` 2 and the prototype of `ciukiShellState` |
| `shell/batch.c` | `ciukiShellState(state)`: INT 2Fh AX=C149h BX=4853h CX=0002h, DH=state, DL=batch files in progress (contexts with a file name, 255 at most). Called at the end of `batch()` (a batch file starts) and in `exit_batch()` after a batch file's context is removed (not for a FOR context) |
| `shell/command.c` | `process_input()`: `ciukiShellState(CIUKI_SHELL_PROMPT)` before the interactive `readcommand` and `ciukiShellState(CIUKI_SHELL_BUSY)` after it |
| `shell/ver.c` | Upstream version/compiler/swap string unchanged; the date is the constant `Nov 27 2026 00:00:00` instead of `__DATE__ " " __TIME__` (Open Watcom 1.9 refuses to redefine those macros, as patch 0001 records) |

The call needs no answer and no monitor: multiplex number C1h with BX=4853h
is served by nobody else and returns with the registers unchanged. The DOS VM
monitor's side is `src/kernel/vm/dosvm.c` `dosvm_shell_state`
(`docs/design/execution-abi.md`, fx-batchpause). New code is
GPL-2.0-or-later (CiukiOS contributors); each changed file carries a dated
notice of the change. The binary links the Open Watcom 1.9 small-model DOS C
library (`lib286/dos/clibs.lib`, Sybase Open Watcom Public License 1.0), as
the release binary links a later Open Watcom runtime.

To change the patch: `python3 scripts/unified_shell.py --checkout
build/<dir>`, edit, then `--refresh build/<dir>` rewrites the patch,
`shell.json` and the two `ciuki-shell` ledger rows.

# fx-doslongpath (2026-11-28): long paths in patches 0002 and 0003

Decisions and sources: `docs/validation/fx-doslongpath.md`.

Patch 0002 (kernel), two hunks:

| File | Change |
| --- | --- |
| `kernel/task.c` | `ENV_KEEPFREE` is `0x83`, as upstream FreeDOS master: the child environment holds the 2-byte string count and `truename()`'s full program path (127 characters + NUL). The decimal `83` let an 81-127 character program path overrun the block into the next MCB |
| `kernel/newstuff.c` | `truename()` refuses a 128th character before storing the terminator, which would otherwise land past the 128-byte `PriPathName`/`SecPathName` (`addChar` is unchanged, so UNC names keep their capacity) |

Patch 0003 (FreeCOM), five more postimages, each with a dated notice:

| File | Change |
| --- | --- |
| `lib/prprompt.c` | `$P`: the AX=7147h buffer is 260 bytes (static); `MAXDIR` (66) overflowed with a long current directory |
| `lib/lfnfuncs.c` | `getshortfilename()`: the AX=7160h CL=01h result buffer is 260 bytes |
| `cmd/dir.c` | `printLFNname()`: the reconstructed short path is bounded before `sprintf()` (static 260/270-byte buffers) |
| `lib/filecomp.c` | TAB completion: buffers sized from `MAX_INTERNAL_COMMAND_SIZE` and 260 (static); a completion that would not fit the command line is refused |
| `lib/exec.c` | XMS swap: a program name that does not fit `dosCMDNAME` (128 bytes) is executed without swapping instead of overflowing it (the `assert` is compiled out of the release) |
