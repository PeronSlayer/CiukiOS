# apps/sshd: the CiukiOS SSH service

The SSH server of the trial cycle (`docs/directives/fx-ota.md` item 3;
design `docs/design/ciukios-update.md` sections 11-13): Dropbear 2026.94
ported to the static Ciuki SDK, its scp, and the remote command shell.

- `build_sshd.py`: extracts the pinned upstream archive
  (`config/dropbear.json`, `build/downloads/dropbear/dropbear-2026.94.tar.bz2`,
  nothing is downloaded by the build), applies `patches/`, compiles with
  `ciuki-cc` and installs `/System/Services/sshd`, `/WINDOWS/COMMAND/scp`,
  `/WINDOWS/COMMAND/ciuki-shell` and the licence text.
- `port/`: the configure results (`config.h`, `localoptions.h`) and the
  CiukiOS replacements for fork/exec (spawn), the pty (pipes plus the shell's
  line discipline), authentication lookups (ACCOUNTS service), logging
  (kernel log and `SSH.LOG`), entropy (`getentropy`) and the missing libc
  pieces.
- `patches/0001-ciukios-port.patch`: the upstream changes, every hunk guarded
  by `__CIUKIOS__` so the files keep their upstream behaviour elsewhere.
- `shell/`: `/WINDOWS/COMMAND/ciuki-shell` with the built-ins `ciuki-status`,
  `ciuki-logs`, `ciuki-update`, `ciuki-run`, `ciuki-stop`, `ciuki-screenshot`,
  `reboot`, `shutdown`.

## Notices

Dropbear is Copyright (c) 2002-2020 Matt Johnston and contributors, MIT
licence; it bundles libtomcrypt and libtommath (Tom St Denis and
contributors, MIT/public domain) and the public-domain curve25519 and
ed25519 reference code. The complete notice is the archive's `LICENSE`, also
installed as `/system/licenses/dropbear-2026.94.txt`. The port files under
`port/` and `shell/` are CiukiOS code (MIT).
