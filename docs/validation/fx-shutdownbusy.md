# Shutdown holders and native-layout recovery

Research consulted before implementation:

- Microsoft [KB238096, shutdown operations](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/238/096.HTM): finish pending writes, flush caches, close programs and stop drivers before power removal.
- Microsoft [FAT specification, section 4.2](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf): FAT[1] distinguishes an incomplete dismount from a disk I/O error. A busy software owner must retire before any clean flag is published.
- Windows 98 Resource Kit, read in place under the lead clone's `build/rskt`: `wrkc10_1.htm` (ScanDisk repairs before continuing boot), `wrkc10_6.htm` (improper shutdown and hard-error flags), `wrkc27_2.htm` (automatic ScanDisk after improper shutdown), `wrkc31_4.htm` (registry flush).

Repository decisions: shutdown must check suspended VFS transactions as well
as open handles and identities before setting `stopped`. Its reservation tag
must exclude data readers throughout commit and detach. A terminal failed
dismount must not reopen the pagefile on a partially detached namespace.
Reserved boot-log recovery must follow the physical native System/Logs
directory as well as the legacy layout. Early RAM records must be published
after layout binding, before settings and other named-file boot consumers.
The raw recorder checkpoints the RAM prefix after enumeration and before
integrity, then again before layout selection. These writes obey the
existing startup policy: read-only probes and Setup do not acquire a new
checkpoint obligation. A delayed writer activation is awaited before the
fixed disk-log watermark; an unavailable sink reveals the error console.
The report records reproductions, limitations and the lead's guest checks.

Host validation is `nice -n 19 bash scripts/test/host_fs_tests.sh
--shutdown-layout`, including a real blocked cold lookup, native named
holders, pagefile detachment, ScanDisk and both FAT recovery paths, the
desktop locale parser, early-log ordering, native namespace and process
end. `--storage` and `--scandiskboot` cover the broader storage and bounded
integrity regressions. The existing filesystem runner sanitizer policy
applies unchanged. Guest desktop handover and the original T23 incident
remain the lead's integration checks; old logs do not identify the
historical task or the exact stalled instruction.

The dirty native fixture also exposed different log-recovery costs: the
synchronous recovery already stops after a zero run beyond the maximum
legitimate prefix/ring gap, while the bounded census reads the complete
2.75 MiB reservation sector by sector. Apply the same termination rule to
both paths, retaining bounded turns and validating only the owned chain.
