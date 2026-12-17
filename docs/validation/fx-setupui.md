# Setup and first-logon text corrections

## Sources and implementation decisions

- Linux [`ata_id_string()` / `ata_id_c_string()`](https://github.com/torvalds/linux/blob/master/drivers/ata/libata-core.c): IDENTIFY strings consist of high-byte-first words; remove only trailing spaces and terminate at the first NUL. The existing ATA model decoder replaced spaces with underscores, including ATAPI padding. Decode the model once in the driver, including its error-handler identity comparison; retain internal spaces and literal underscores.
- Microsoft [`NDIS_STATUS_MEDIA_CONNECT`](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/ndis-status-media-connect) and [`OID_GEN_MEDIA_CONNECT_STATUS`](https://learn.microsoft.com/en-us/windows-hardware/drivers/network/oid-gen-media-connect-status): media status is live, not a startup-only property. Setup can query its existing network-status API periodically while the page is open. Refresh the sentence without rebuilding editable controls. Resolve the bound adapter through the same PCI identity database and subsystem-first ordering as Device Manager, falling back to the bound driver name.
- Microsoft [dialog box conventions](https://learn.microsoft.com/en-us/windows/win32/dlgbox/about-dialog-boxes#dialog-box-controls) and [Escape processing](https://devblogs.microsoft.com/oldnewthing/20260225-00/?p=112087): Close is the cancel action. Route Welcome's Escape key through its existing Close action; nested toolkit dialogs keep their normal Escape handling.
- Windows 98 Resource Kit, local read-only `build/rskt/wrkc02_5.htm`, describes Setup ending with Welcome to Windows 98. No Resource Kit text or media is redistributed.

The component estimate remains the sum of unique destination files selected by the existing copy plan, rounded per file to FAT32 clusters. Small nonzero components must use KB or bytes rather than truncate to zero MB. The shared unified DOS image remains attributed to DOS, as the copy plan already does; it must not be counted twice under Games.

The successful transition from COPY to CONFIGURE follows the transaction's complete destination read-back walk. Capture the copied-file count at that boundary in Setup-private state, preserving it across later progress resets. No public SDK or syscall layout change is needed. Restart describes the installed system's C: namespace.

Firstboot keeps its machine-readable state keys and result records stable. Display separate localized labels/results. Complete and repaint the summary check before waiting for Finish, and persist `firstboot=done` only after Finish.

The audit also checked error-handler revalidation, SATA's model decoding and the unattended self-test. The error handler shares the ATA decoder; SATA's local quirk lookup already retains spaces. Self-test records already use `selftest_token()`. The ATA probe's `model=%s` field must instead sanitize its own local copy: `scripts/test/evidence.py` requires nonempty ASCII tokens matching `[A-Za-z0-9_:.,/+\\-]+`. Keep that conversion at the logging boundary, including replacement of punctuation outside the record grammar; never change the published model to satisfy a log parser.

The host ATA/ATAPI defaults now supply printable, space-padded model words. Previously the disk default included control bytes and the packet default supplied no model at all, relying on the old underscore substitution. Explicit decoder tests retain the control-byte, embedded-NUL, empty, full-width and literal-underscore cases; the media-info test still requires a genuine nonempty model to propagate.

Host evidence, exact commands, sandbox exclusions and lead reruns are recorded in `build/codex/setupui-report.md`. Guest installation validation belongs to the lead.
