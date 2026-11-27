# fx-safefirst — first boot in Safe Mode: OWNER op=2 hangs 60 s, accounts never open, logon unavailable

QEMU acceptance `acc-safe-restart-shutdown` (qemu-t23, integration head 0975e5e6a, canonical image 080f5cac built
04:01 from 8030b9b2a) failed at step s1-welcome: the welcome list never appeared in 900 s. Serial (whole run):
`build/codex/safe-first-boot-serial.log`; runner output `build/codex/acc-acc-safe-restart-shutdown.log`.

Sequence (first boot, Safe Mode `[logon] trusted logon starting safe=1`):
- `[owner] system volume C: unprovisioned ...`, `[accounts] sealed service starting ... store=unprovisioned`
- `[accounts] first-boot step=entropy-sid error=-11` (retried), three `OWNER refused op=10 ... result=-2`
- `[owner] store open volume=... fresh=1 profiles=0`, `policy bound`
- `[logon] screen unavailable`
- `[accounts] OWNER timeout op=2 phase=reply request_bytes=544 received_bytes=0 elapsed_ms=60000`
- `[accounts] first-boot step=commit error=-11` — then nothing more from accounts until the case timed out.

The same case passed earlier on 2026-11-16 (build before fx-ownertimeout da1a741cf). Since then merged: fx-ownertimeout
(accounts 60 s hashing deadline, EAGAIN on lost reply, first-boot backoff; owner_vfs tree digest reruns under the
drive writer turn 4c89ffa8b), fx-diskresize (logon volume offers, ScanDisk skip policy), fx-resizeowner
(owner.c/owner_store.c/owner_system.c, defrag pinning, owner_relocate.c), fx-q3lease, fx-dosvesa.
acc-accounts (normal boot, first boot) PASSES on the same image.

Required:
1. Find what OWNER op=2 waits on in Safe Mode (kernel side: owner service/request path, drive writer turn, tree
   digest, whatever blocks) and why accounts then stops retrying (first-boot backoff must keep going and logon
   must show "Preparing accounts…" style starting state, never a dead "unavailable").
2. Fix the cause (not by lengthening timeouts); keep Safe Mode semantics. Check which merged lane introduced it
   (git log / bisect reasoning on the files) and say so.
3. Host tests reproducing the Safe Mode first-boot sequence (accounts + OWNER fakes or the production service the
   existing security tests use) that fail on the old code and pass with the fix; existing security/accounts/logon
   suites green.
4. No QEMU, no image builds, no commits. Report: build/codex/fx-safefirst-report.md.
