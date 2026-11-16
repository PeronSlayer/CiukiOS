# Layout-1 DOS Quake launch and device paths

Research checked before implementation on 2026-11-16:

- [Microsoft MS-DOS Encyclopedia, system calls](https://www.pcjs.org/documents/books/mspl13/msdos/encyclopedia/section5/):
  EXEC receives an ASCIIZ program name and a separate parameter block; FCB
  searches and handle searches have different result formats. INT 21h/1Bh
  queries allocation information; INT 2Fh/111Bh is redirector FindFirst.
- [FreeDOS `DosFindFirst` and `DosFindNext`](https://github.com/FDOS/kernel/blob/master/kernel/dosfns.c)
  and the repository's pinned K2043 source: exact character-device searches
  produce one attribute-40h entry, a current timestamp and no successor.
  Redirector dispatch precedes the local device branch. The local-device
  parent check (`newstuff.c`, `CDS_MODE_CHECK_DEV_PATH`) is skipped for
  redirected drives. The real dispatcher regression confirms that legacy
  device opens on IFS drives accept a missing parent; searches fail with 3.
- [RBIL, Windows 95 LFN FindFirst](https://fd.lod.bz/rbil/interrup/dos_kernel/21714e.html)
  and [classic FindFirst](https://fd.lod.bz/rbil/interrup/dos_kernel/214e.html):
  LFN searches own explicit handles and must be closed; classic searches use
  the DTA. Keep these lifetimes separate.
- [Wine's upstream file conformance tests](https://github.com/wine-mirror/wine/blob/master/dlls/kernel32/tests/file.c),
  `test_FindFirstFileA`: the recorded Windows 9x result for `NUL`/`LPT1`
  is FILE_ATTRIBUTE_DEVICE; the next call reports no more files. A missing
  parent fails. This supports using the same single-device result in the
  Windows 9x LFN interface; it is not evidence about NTVDM.
- [FreeCOM `loadhigh.c`](https://github.com/FDOS/freecom/blob/master/shell/loadhigh.c),
  checked against the pinned 0.85a source archive: `exec(";=/","",0)` is
  intentional. The invalid filename exercises transient-code relocation
  before LOADHIGH. Its DOS error 2 is not command-line corruption.
- Windows 98 Resource Kit, supplied read-only `wrkc28_5.htm`, IFS Manager,
  VFAT and VCACHE sections: DOS sessions share protected-mode filesystem and
  disk resources. Do not bypass the user's VFS gate or fall back to raw FAT.

The supplied serial log records 34 MiB free at initial pagefile growth and
a low-disk-space notification before the game launch. Copying PAK0.PAK
continues after the device probes and intentional EXEC failure, then a
delete/cleanup request fails with DOS error 39 (`1113h`, `-FS_ENOSPC`). The desktop journal reports
35,259,904 bytes against a 268,435,456-byte quota. Thus quota exhaustion is
not established; host-volume exhaustion is the leading explanation. The
exact image/overlay and its remaining free clusters are needed for final
confirmation. A new image needs enough host space for media, the journal,
the pagefile and ordinary system writes. No limits or image recipe are
changed by this device compatibility fix.

A read-only FAT count on the lead's layout-1 baseline finds 17,863 free
4-KiB clusters (73,166,848 bytes). Its manifest's DOS-base SHA-256 matches
the serial log. The 17 pinned Quake files occupy 19,689,472 host bytes;
the initial pagefile occupies 16,777,216 bytes. Their minimum journal data
records require another 39,317,504 bytes, before metadata, repeated writes,
commit markers or other system activity. That budget already exceeds the
baseline's free space by 2,617,344 bytes. The failed overlay was not supplied;
the baseline comparison does not establish its exact final allocation map.

Implementation decisions: give classic and LFN exact device searches the
same device metadata, validate their real parent through the existing VFS
and host gate, and keep LFN device handles exhausted until explicit close.
LFN device opens keep the measured legacy open behavior while checking host
gate traversal before publishing an SFT/JFT.
Wildcard searches must not synthesize devices. Device attributes are not
FAT objects; preserve the existing DOS attribute-query error. Device names
come from the installed guest character-driver chain, rather than a fixed
list. Disk-full diagnostics must distinguish a retryable full journal from
a revoked/read-only one.

The focused production FAT/VFS matrix passes under UBSan on logical and
physical providers, both layouts and CP437/850, including an eight-character
OEM device name longer than eight UTF-8 bytes. A matching pinned fork runs
the real dispatcher, FCB and EXEC regression under libx86emu: both PASS
markers, zero guest INT 13h after IFS activation and zero retained handles
after teardown. ASan/UBSan reaches these same assertions, but LeakSanitizer
cannot finish under the sandbox's ptrace restrictions; those invocations
remain failed gates. Full host qualification and Quake launch acceptance
remain with the lead after restoring disk headroom.

Commands, results, limitations and integration decisions are recorded in
`build/codex/fx-dosquakeL-report.md`. No QEMU or canonical image is run here.
