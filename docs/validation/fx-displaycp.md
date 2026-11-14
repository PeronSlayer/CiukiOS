# Display Properties Settings and Advanced

## Research and implementation decisions

Microsoft's Windows 98 Resource Kit, local read-only extraction
`/home/peronslayer/Desktop/CiukiOS/build/rskt/wrkc24_3.htm`, sections
Configuring Plug and Play Monitors and Changing Display Type and Driver,
describes Settings > Advanced > Monitor and the monitor/adapter inventory.
`wrkc26_5.htm`, Setting Graphics Compatibility Options, describes the four
hardware acceleration positions and their restart semantics.

Microsoft's original Windows 98 Display.txt, reproduced in
[KB Q188481](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/188/481.HTM),
explains controller-based adapter naming, the intersection of monitor and
adapter refresh capabilities, and Settings > Advanced > Performance.
The vendor's Windows 98 screenshots in the
[Advantech PPC-153 manual, printed page 70](https://advdownload.advantech.com/productfile/Downloadfile2/1%2BGC%2B3883/PPC153_Manual.pdf)
show the monitor preview, Display identity, Colors combo, Screen area slider
and Advanced button. The original Microsoft
[KB Q131806](https://jeffpar.github.io/kbarchive/kb/131/Q131806/)
confirms Settings > Advanced > Adapter for driver management. The
[Pine SiS 305 manual, printed pages 10–11](https://www.dosdays.co.uk/media/pine/PVS03A/s03v12_en.pdf)
(section 5, Windows 98) documents General/font size, Adapter/driver and
refresh, Monitor, and Performance/acceleration. These are original vendor
manuals; the latter is hosted by an archive.

The previous implementation uses two list views, resolves adapter identity
independently from the bound accelerator, and puts font, acceleration and
refresh controls together on General. The replacement follows the Windows 98
Settings arrangement with General, Adapter, Monitor and Performance pages.
CiukiOS retains its existing safe mode-preview transaction, refresh capability
filter and persisted four-level acceleration policy. Monitor detection remains
read-only: no nonfunctional detection checkbox is offered. Version/current-file
metadata that the inventory does not expose is reported as unavailable rather
than invented. The bound driver's display name supplies the chip identity;
resolved PCI identity may further identify the adapter. No vendor policy is
added to generic UI code.

3D hardware availability is queried through the existing personality-neutral
W32_RENDER3D capability wire, for the current screen size and color format.
The existing query can invoke deferred driver preparation through
`render3d_native_prepare`; the kernel owns that bounded work. Inspection of
`src/kernel/drivers/video/s3savage/savage3d_owner.c` and `savage3d.h` found a
five-second client wait budget. Consequently Control Panel invokes the query
through its existing `cp_job` worker/completion mechanism, never on the UI
thread. A private cache matches dimensions, pixel format and display generation;
completion joins before adopting the result and updates an open Advanced sheet.
Status refresh retains a matching answer while the next query runs. The host
async-display suite includes a query deliberately held on a condition variable
to verify nonblocking reads, stale-mode rejection, cache expiry and errors. It creates no
application context and submits no draw. This reports qualification for the
current mode, not whether an application is currently drawing.
OpenGL can use software rendering when hardware qualification is unavailable.
No capabilities are inferred from 2D readiness. Refresh displays only the
reported active rate; a supported rate is never substituted for an unknown
active rate. Firmware timing is explicitly identified when no active rate is
reported. Driver diagnostic reasons are translated into user-facing categories;
unrecognized failures retain their detailed diagnostic token in existing logs.

Host verification and before/after PNG evidence are recorded in
`build/codex/fx-displaycp-report.md`. Runtime validation belongs to the lead.
