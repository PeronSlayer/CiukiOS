# fx-ota: network logs, CiukiOS update packages with rollback, LAN debug service

- **Written:** 2026-11-08 23:55 by the lead.
- **Owner decision (2026-11-08 23:53):** implement it now and deliver the next hardware image with the whole system working, so trials no longer need the disk to be removed and rewritten after the first install.
- **Base:** `wt/beta-img32` (the img33 candidate). Lanes in worktrees `/home/peronslayer/Desktop/CiukiOS-wt-fx-ota-<item>`.
- **Research first:** before code, read the primary documentation and record sources and decisions in `docs/design/ciukios-update.md` (shared by the three lanes; each lane owns its section): Windows 98/ME update and recovery (Windows Update catalog and Critical Update Notification, `WININIT.INI` [rename] pending operations, System File Checker, Registry Checker `scanreg /restore`, Windows ME System Restore), Windows XP "Last Known Good Configuration" for the boot-time fallback model, RFC 5424/5426 (syslog over UDP) and Linux netconsole for log streaming, the existing CiukiOS networking (lwIP, DHCP, file sharing), loader one-time boot selection (CiukiDOS restart), the storage contract C2 ordering and power-cut rules, the user-security model (roles, administrator actions), BearSSL for signatures.
- **Constraints:** Windows 98 class behaviour and CiukiOS rules (`AGENTS.md`); evidence stays traceable: every installed state has a composite identity (hash of the manifest of installed system files) printed in the boot log next to the image SHA-256 of the base image; no update may make the machine unbootable (previous version always selectable from the loader); updates touch only files listed in a signed manifest; nothing is reachable from outside the local network; no new external services.

## Items

1. **`netlog`** — live log streaming to the development PC.
   - CiukiOS sends kernel/boot log records and the system log over UDP on the LAN (RFC 5424 framing over RFC 5426, or a documented netconsole-like format) to a configured collector address (DHCP-discovered or set in a settings file on the system volume), from as early as the network is up, with a bounded queue that never blocks logging or the storage path and drops oldest with a counter when the LAN is down.
   - Host side: `scripts/netlog_recv.py` on the development PC writes one file per boot under `legacy/local/physical/<identity>/net/` (untracked), keyed by image SHA-256 + installed identity + boot counter.
   - Off by default on release images; on in trial/debug configurations (settings file).
2. **`update`** — CiukiOS update packages and rollback.
   - Package format (`.cup`): manifest (base image SHA-256 it applies to, target identity, list of files with path, size, SHA-256, action add/replace/remove), payload, detached signature (BearSSL; key pair generated on the development PC, public key in the image; private key kept untracked in `legacy/local/`).
   - Host tool `scripts/make_update.py`: builds a package from the canonical build of a source state against the base image's file set (only changed files), signs it, and serves it (simple HTTP on the LAN, or the existing SMB share) — documented in `docs/build-and-run.md`.
   - CiukiOS side: an update client (administrator only; Control Panel or a CiukiOS Update program, plus an unattended mode for the debug service) downloads, verifies signature and hashes, stages into a pending area on the system volume, and applies at the next boot before any system file is opened (loader/early kernel, like WININIT.INI pending operations), C2-ordered and power-cut safe; the previous version of every replaced file is kept as a rollback set.
   - Loader: a boot menu entry "previous CiukiOS version" (and automatic fallback when the new version fails to reach the desktop N times, like Last Known Good), restoring the rollback set.
   - The boot log prints `[update] identity=... base=... applied=... rollback=...`.
3. **`debug`** — LAN debug service for the lead.
   - Off by default; enabled only by a loader boot option ("CiukiOS with network debugging") or the trial settings file; listens only on the LAN interface; authentication by a shared secret with challenge-response (HMAC-SHA-256), no plaintext secrets; administrator authority, every command logged.
   - Commands: identity/status, fetch logs (BOOT*.LOG, system logs, crash records), list/stat files under the system volume, push and stage an update package (then the update lane applies it), reboot / shut down, run a named diagnostic (bounded list).
   - Host client `scripts/ciuki_remote.py` on the development PC.

Every lane: host tests that fail on the old code; QEMU is run by the lead (network in QEMU user-mode/tap for the end-to-end check). The lead integrates the three lanes into one image and runs an end-to-end QEMU test: boot, logs arrive on the host, an update package built from a one-line change is pushed, applied at reboot, the identity changes, and the loader rollback restores the previous identity.
