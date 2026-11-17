# fx-accresize — QEMU acceptance case for Disk Management Resize/Move (fx-diskresize part B)

Write acceptance case `acc-disk-resize` in the existing framework (scripts/test/acceptance.py, acc-t23 list):
1. A qcow2 overlay of 4 GiB over the canonical image; at run time, without copying the image, add a FAT32 D: right
   after C: with files of known hashes on C: and D:.
2. Drive Disk Management as a user: move D:'s start right by 512 MiB, extend C: into the freed space (scheduled for
   the next start), restart through the Start menu.
3. Evidence: `[resize] online disk=0 result=0`, `[resize] start-up disk=0 ... result=0`, C: ~1 GiB, file hashes
   unchanged, host-side `fsck.fat -n` clean on both partitions after shutdown.
4. Selftests where the framework has them; no QEMU, no image builds, no commits. Report build/codex/fx-accresize-report.md.
