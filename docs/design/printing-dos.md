# DOS printer capture (G31)

## fx-bc update — round 2

[Validation](../validation/fx-bc-pr.md) supersedes the original LPT1/SPP-only
capture description below. LPT1/2/3 have independent 512-byte forward capture
buffers, port-to-printer routing and default fallback. BIOS, SPP, EPP and ECP
PIO feed the same RAW queue. Existing game None/File/Raw policy gates capture.
The 3BCh low range remains three registers to protect VGA coexistence.

The virtual ECP printer now separates address/RLE commands from data. Channel
zero is the print channel; an unsupported logical channel reports a peripheral
fault. Counts expand the next byte 1..128 times with bounded backpressure.
Reverse ECP/EPP/PS2 data uses a separate bounded FIFO; an empty EPP read times
out rather than inventing a byte. The virtual peripheral supplies its IEEE1284
Device ID through negotiated nibble, byte and ECP modes. Nibble/byte data stays stable until the AutoFd acknowledgement edge; exhausted replies report no data and termination restores compatibility mode. Trusted reverse RLE input expands before delivery.
PIO service interrupts latch at the threshold and re-arm only when serviceIntr
is cleared; SPP ACK interrupt enable is respected. LPT1/3 use IRQ7. LPT2 has no
interrupt line since fx-sbirq5 (IRQ 5 is the Sound Blaster's, docs/design/sb16-irq5.md):
its service flag is readable by a polling driver and Config B reads 00h.

The configured virtual LPT1 DMA route remains channel 3/IRQ7. Forward, reverse
and isolated test-FIFO DMA use the checked virtual 8237 with terminal-count,
masking and auto-initialization semantics. Reverse writes use the production
resident-only VM writer, preserve dirty versions and defer page-ins to the
existing DMA settling path. No physical DMA is programmed, no memory/spool
allocation limit is raised, and a stopping VM consumes no new transfer bytes.
LPT2/3 are programmed-I/O ports; shared ISA DMA channels are not invented.

DOS reservations record creator PID, boot epoch and printer route. A complete
unpublished job is promoted after a crash; captured RAW data without completed
metadata can also be recovered. Legacy owner-less reservations are aged and
checked for a live DENY_WRITE handle before migration. Normal teardown retains
the existing explicit retry/error path, so data is not freed beneath failed
publication. The physical SPP/PS2/EPP/ECP driver remains the existing independently
host-tested implementation; physical cable/printer qualification is with the lead.

The following original G31 notes are historical; the round-2 section above
supersedes their capture-mode restrictions.

The register decisions follow the [SMSC FDC37C665GT/FDC37C666GT data sheet](https://media.digikey.com/pdf/Data%20Sheets/SMSC/FDC37C66xGT.pdf),
printed pages 103–112 (command/data tagging, RLE count+1, direction, FIFO,
serviceIntr, ACK, DMA terminal count and Device ID negotiation). The Resource
Kit chapter 11 specifies RAW capture into the Windows 98 shared spooler; this
is not the Windows NT NTVDM architecture.

The Windows 98 Resource Kit, chapter 11, “Printing Support for MS-DOS-based
Applications” (`wrkc11_1.htm`, supplied read-only Resource Kit extraction),
specifies that DOS printer-port output joins the same background spooler as
Windows output. DOS output is raw printer data; it does not use EMF spooling.
The [Microsoft Print Spooler API](https://learn.microsoft.com/en-us/windows/win32/printdocs/print-spooler-api)
provides the shared queue model. This is the Windows 95/98 V86 model.

The [SMSC FDC37C665GT/FDC37C666GT data sheet](https://media.digikey.com/pdf/Data%20Sheets/SMSC/FDC37C66xGT.pdf),
pages 92–95, defines SPP data at base+0, status at base+1, control at base+2,
and control bit 0 inverted onto nSTROBE. Therefore captured direct-port data
is accepted on a 0-to-1 transition of control bit 0, once per pulse; merely
writing the data register does not print a byte. SPP word/dword cycles are
not split. The fx-bc round-2 extension below adds forward EPP/ECP capture.

## CiukiOS policy

LPT1, LPT2 and LPT3 default to the native spooler. Explicit per-game Printer mode uses the
same capture; None disables it, Raw preserves the physical exclusive lease,
and File preserves the existing append-to-document route. INT 17h and trapped
SPP writes on each port share that port's byte stream. BIOS status preserves AL and FLAGS and
reports a timeout when capture cannot accept another byte. No guest can
select a physical lease through registers.

Capture holds at most 512 bytes per port (1536 bytes per VM) and streams to the native spool
directory through the VM's host VFS table, not its private DOS disk image.
A form feed, five seconds without a new byte, the shared 16 MiB job limit,
or VM teardown ends a job. Form feeds remain in the raw payload. File I/O
runs at preemptible monitor boundaries or after the VM worker is quiescent,
never from the timer interrupt. Buffer saturation advertises busy/error.

The producer shares the private `apps/libprint/print.h` records with native
and Win32 producers: reserve `C:\WINDOWS\SPOOL\j001` through `j128` with
exclusive mkdir, write `data`, commit it, then write and commit `job.tmp` and
rename it to `job`. The worker ignores unpublished jobs. Capture selects the
configured default printer when publishing. If `printers` is temporarily
absent during replacement, it uses a complete `printers.bak`; a complete
`printers.tmp` supersedes that backup only when the backup proves an existing
configuration is being replaced. A partial temporary record is ignored.
An absent config and backup select printer 0, the native default. Header
selection requires reading the complete fixed config record, streamed in
64-byte chunks, so an unfinished body cannot change the selected printer.
Data is never rendered or text-converted again.
On short writes or I/O errors, remaining buffered bytes and the reserved
slot stay owned by the VM for retry. Automatic failed-I/O retries are limited
to once per second so a guest busy-poll cannot flood the disk. A failed final publication retains the
VM at teardown; the disk table is not closed underneath retained output.
Each successful data-buffer flush also commits its prefix and atomically
publishes a private `capture` record (with `capture.bak` during replacement).
The producer holds `data` with `VFS_DENY_ALL` until final `job` publication.
The common worker recovers a checkpoint only when the job is absent and it
can open the data for reading; the live mandatory share denies that open.
Recovery validates the record and actual data extent, retains only the
checkpoint's committed prefix, rechecks final publication while holding the
read handle, then publishes into the ordinary queue. Uncommitted RAM/FIFO
bytes at power loss are not recoverable. Half-written first checkpoints and
short data never become jobs. Physical printer qualification remains with
the lead.

The fx-bc extension gives each of the three ports its own latch, ACK, buffer,
reserved queue slot, idle deadline and retry state. A form feed or failed
publication on LPT2 cannot append, finish or block LPT1/LPT3's jobs. Teardown
attempts every capture and preserves the first failure for retry. Job titles
identify the source port. The BIOS data area advertises all three captured
ports; explicit per-game None/File/Raw disables capture on all three before
rebuilding that advertisement. No new physical lease or public ABI is added.
See [fx-bc-dos validation](../validation/fx-bc-dos.md).

LPT1/2 also capture EPP address/data and ECP parallel-FIFO/ECP-FIFO modes.
Each port has a bounded 16-entry FIFO; ECP RLE counts retain up to 128 copies
per entry without a guest-sized allocation. ECR exposes empty/full and a
16-byte loopback test mode, and configuration reports the byte-wide FIFO
and LPT1's DMA3 plus IRQ7 (LPT2 not routed to an IRQ since fx-sbirq5, no DMA). EPP/ECP data word/dword cycles preserve little-endian byte
order. Spool backpressure retains queued bytes and sets EPP timeout on a
full-FIFO write; a status write clears timeout. ECP forward DMA uses the
production virtual 8237, checked resident guest memory and terminal count,
without physical DMA. No DMA is advertised for LPT2 or legacy 3BCh LPT3.
Guest input closes at stop; a separate trusted drain publishes bytes already
accepted before stop, without starting another DMA transfer. A failed final
drain retains the VM for retry. ECR serviceIntr arms on a zero write, latches
at the forward FIFO threshold or DMA terminal count and posts one IRQ until
rearmed; repeated reads/service turns do not generate an interrupt storm.
SPP ACK generates an edge only when enabled by control bit 4. A generic RAW
sink has no reverse byte stream: reverse reads return FFh and reverse FIFO
writes cannot print or echo stale forward data. Physical reverse-capable
printers remain on the existing exclusively leased physical-port path;
their hardware qualification is still pending.
