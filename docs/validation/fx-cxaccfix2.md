# fx-cxaccfix2: acceptance evidence corrections

Research and evidence checked on 2026-11-24 before implementation.

## Program Manager

The read-only FAT32 walk of run `4390f549` finds the 598-byte log at
`C:\CiukiOS\Users\CiukiUser\AppData\Local\Temp\SHELLAUD.LOG`.
All five `progman_*` values are 1. The run's disk report already finds the
Uninstall key and `Ciuki Audit\Audit Item.lnk`, targeting `ONCE.EXE`.
The failed file check names `C:\WINDOWS\TEMP\SHELLAUD.LOG`.

[Microsoft GetTempPath](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-gettemppatha)
selects the process's temporary directory from its environment. A fixed Windows
directory is not a universal temporary directory. The local Windows 98 Resource
Kit, chapter 25, `wrkc25_2.htm`, describes converting Program Manager groups
into Start menu entries; `wrkc25_6.htm` describes installer DDE requests creating
groups and shortcuts. These match the successful group/link evidence.

Repository comparison: `src/kernel/fs/native_namespace.inc` projects
`/Windows/TEMP` into the committed session's `AppData/Local/Temp`.
`scripts/test/native_paths.py` intentionally canonicalizes profile paths with
their owner, without guessing a session for an offline reader. Decision: the
Program Manager case must name CiukiUser's actual log explicitly; retain its
registry, link and negative-result checks. The disk spec uses the canonical
evidence spelling `C:\WINDOWS\Profiles\CiukiUser\AppData\Local\Temp\SHELLAUD.LOG`:
the inventory resolves it to the native physical path for content reads and
reports that same logical spelling in its file delta. No product namespace
change is needed.

## NTFS

[QEMU QMP reference, BlockStats and query-blockstats](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-query-blockstats)
distinguishes the backend `device` from `node-name`, `qdev`, and recursive
protocol/backing statistics. With `query-nodes` omitted it returns backend
statistics. The existing `-drive ...,id=ciuki-ntfs` and top-level `device` lookup
are correct: run `df4b5c37` contains that backend and its initial counters.

The guest actually reports `END status=FAIL`. `parser.check()` raises before
the final `query-blockstats`, and post-run fixture verification overwrites that
failure with "NTFS fixture lacks QMP block statistics". Decision: collect final
backend statistics before teardown on failed observations as well as passes,
retain fixture verification errors separately, and preserve a prior guest or
runner failure. Do not substitute protocol-node statistics or invent zeros.
The underlying guest failure remains a separate lead investigation; fixing
the diagnostic must not turn its failed run into a pass.
