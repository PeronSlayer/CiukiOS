# Update package streaming and size planning

Research checked on 2026-11-14 before implementation.

The directive `docs/directives/fx-cupsize.md` contains no external URLs or
amendments in this worktree. Relevant primary sources checked:

- Microsoft's [CreateFile sharing rules](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilea)
  keep access and sharing restrictions for the lifetime of the handle.
- Microsoft's [ReadFile contract](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-readfile)
  reads into a caller-sized buffer and reports the actual count. Short reads
  must not be treated as complete package bytes.
- Microsoft's [filesystem comparison](https://learn.microsoft.com/en-us/windows/win32/fileio/filesystem-functionality-comparison/)
  identifies FAT32's roughly 4 GiB file ceiling. The owner's Windows 98
  Resource Kit, read in place at `build/rskt/wrkc10_1.htm`, describes large
  FAT32 files and cluster allocation. Its historical “4 GB minus 2 bytes”
  wording is not used as a CiukiOS format constant: the actual FAT directory
  length and CiukiOS package offsets are unsigned 32-bit values.
- [BearSSL's ECDSA API](https://bearssl.org/apidoc/bearssl__ec_8h.html)
  verifies the manifest digest with the existing P-256 public key. No change
  to signing or trust is needed.

Repository comparison and implementation decision: `update_stage` copies
payloads in 4096-byte chunks and checks the signature before its normal
staging writes. Its unconditional error cleanup could, however, cancel an
existing valid stage after a bad signature or failed read. Cleanup now runs
only once validated staging has started; an unauthenticated package preserves
the previous stage without any write. Its caller incorrectly used `file_image_open_as`, which
snapshots executable bytes under `CIUKI_ELF_BYTES_MAX`. Use a retained regular
file description authorized as the caller for READ, denying write and
delete/rename for its lifetime, and positioned reads of at most 64 KiB. Reuse
the namespace, identity, policy and mandatory-lock machinery, close on every
exit, and reject unsupported sizes with an ordinary error. No executable
snapshot or package-sized allocation is needed. The manifest stays bounded
to 256 KiB; signatures to 80 bytes; file entries to 4096.

The container's real ceiling is 4,294,967,295 bytes **including** its 16-byte
header, manifest and signature. The payload must also fit its u32 field and
the sum of all signed entry payload sizes. Thus its maximum for a particular
manifest/signature is `UINT32_MAX - 16 - manifest_bytes - signature_bytes`.
Individual target/base/delta sizes and payload offsets are u32. Available
system-volume space further limits staging and apply: uploaded package,
cluster-rounded staged files, apply/rollback peak less the old rollback
credit, plus the existing 4 MiB staging margin. `--budget` models this;
there is no universal volume-independent usable maximum.

Agents through img48 are limited to 33,554,432 bytes for the whole package.
The new agent advertises `package-stream=u32` in its capability text. The
builder uses the installed kernel's verified bytes to select that ceiling;
unknown base bytes conservatively select 32 MiB. `--max-part-bytes` can lower
the ceiling but cannot bypass a known/assumed older agent's limit. Planning
combines package bytes, manifest/file-count limits and optional disk budget,
preserves the existing indivisible code group, and moves only the already
approved deferrable data trees. A single file or code group that cannot fit
is refused before writing parts, with a request to bootstrap a newer agent
or use an available delta. No new payload fragmentation format is introduced.

Host evidence and integration limitations are recorded in
`build/codex/fx-cupsize-report.md`.

Host results: the production reader and staging path accept a 34,603,362-byte
container with a 33 MiB payload on fake FAT32 media. The entire page-backed
FS pool is capped to 16 MiB (including its existing 8 MiB cache), and small
heap requests retain the production cap. Sampled extra storage allocation is
four pages (16 KiB); staging reads are at most 4096 bytes for this fixture.
A separate 192 KiB positioned read exercises internal chunking. Bad
signatures and failed reads leave an existing stage intact with zero writes;
write/delete/rename exclusion, reader bounds and final resource release pass.
The standalone UBSan run passes. The existing update apply/rollback and
power-cut harness passes 475,285 checks under UBSan; the caller-policy harness
passes 105,030 checks including stream reads, private-path denial and revoked
credentials. Ten focused planner/CLI/deployment tests and 17 private-payload
regressions pass. ABI layout passes 4200 checks under UBSan, and the API
reference regenerates without a diff (no public ABI/SDK changes).

ASan builds execute the functional checks but LeakSanitizer cannot finish in
this sandbox because ptrace is unavailable. Leak detection was kept enabled;
those runs are recorded as blocked, not green. The lead must rerun them in a
permitted host environment. No OS image, QEMU or hardware evidence was produced.
