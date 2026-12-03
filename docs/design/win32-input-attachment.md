# Win32 input attachment across processes

Round 2, researched 2026-11-27 (local `date -Iseconds` checked before writing).

Microsoft's [AttachThreadInput contract](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-attachthreadinput)
permits threads in different processes on the same desktop to share input
state. Both queues must exist; self-attachment fails; changing attachment
resets keyboard state. [SetFocus](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setfocus)
permits a window belonging to an attached input queue. The current USER
implementation keeps a process-private graph, so it cannot satisfy this
contract. Wine's [queue implementation](https://github.com/wine-mirror/wine/blob/wine-10.0/server/queue.c)
is an implementation cross-check, not evidence of Windows version limits.

The desktop server owns the graph and a state record per registered queue.
Each connected component shares focus, active window, pending background
activation, capture and 256 key states (down/toggle bits packed four keys per wire byte, within the
256-byte channel limit). A component's identity is a live
member TID. USER retains snapshots for dispatch; explicit reads query the
server, and mutations publish only changed fields. The desktop publishes the
changed component's snapshots to every member before later hardware input;
these notifications have no request token and cannot complete an outstanding
API request. This prevents an old
keyboard snapshot from overwriting a newer focus change. Private pointers
never cross a process boundary.

The new connection-scoped DESK_V3_THREAD_INPUT packet carries the fixed-width
`ciuki_user_input` ABI record. REGISTER is authenticated against the kernel's
channel sender PID and TID. Subsequent operations may address only queues of
the sender's process, except ATTACH/DETACH/CHECK, which name two existing
queues on this desktop. SET validates that each window's owner TID belongs
to the component. Replies precede the ordinary RESULT packet. Record version,
size, operation, mask, empty connection tuple and absence of descriptors are
validated. All new constants, sizes, alignments and offsets enter the ABI
oracle. There is no new syscall or shared writable mapping.

Joining components preserves the target's nonempty focus/activation/capture,
then the source's, and clears keys. Removing an edge rebuilds connected
components, including alternative paths; each keeps only window state owned
by one of its remaining members and clears keys. Thread teardown unregisters
its queue. Channel teardown removes every queue registered to that connection,
including abrupt process exit. Destroying a window clears its published
identity. The graph is bounded by CIUKI_THREAD_MAX and is allocated on first
registration, with allocation failure reported to the caller. No panic path
is added. Existing unconnected host adapters retain the local graph.

Native USER queues register even when their thread has no window. A caller
can name two registered queues without owning either of them; the request is
matched by both its token and addressed TID. The desktop routes a hardware
key/text/resync event to the focused member's connection with
DESK_V3_THREAD_EVENT (`ciuki_user_input_event`). State notifications and these
events use the same ordered channel. USER defers them to the owning thread
with its existing desktop-event queue, verifies the cached focus and uses its
normal key/text pairing and TranslateMessage path. A stale event is dropped
rather than sent to a new focus. Capture still uses the
desktop's native pointer owner; attachment changes its visibility to members.

Host fixtures must use distinct authenticated process identities, test all
four shared state kinds, detach and alternate graph paths, and remove one
process without cooperation from its USER library. Production USER tests
remain the regression gate; guest and original-application evidence belongs
to the lead.

## Other Round 2 protocols

MIDI input follows Linux v6.12's [MPU-401 UART reader](https://github.com/torvalds/linux/blob/v6.12/sound/drivers/mpu401/mpu401_uart.c)
and [AudioPCI UART](https://github.com/torvalds/linux/blob/v6.12/sound/pci/ens1370.c),
checked against this repository's pinned upstream copies:
read only while RX_EMPTY is clear and bound each drain. WinMM assembles the
byte stream, preserving realtime bytes interleaved in running-status messages
and SysEx. Microsoft's [MIM_DATA](https://learn.microsoft.com/en-us/windows/win32/multimedia/mim-data),
[midiInStart](https://learn.microsoft.com/en-us/windows/win32/api/mmeapi/nf-mmeapi-midiinstart)
and [MIDI thru](https://learn.microsoft.com/en-us/windows/win32/multimedia/managing-midi-thru)
define callbacks, timestamps, buffer ownership and the single output connection
of an input. Enumeration must reflect real admitted UARTs, never the synth as
an input. Input/output directions have independent ownership.
The backend closes the physical input substream before rebuilding its context
for suspend/resume, retaining the logical fd owner and started state. Closing
the fd while asleep cancels that ownership without touching the old context.
Resume reopens a retained stream; shutdown closes both directions. Start/stop
drain the RX ring with a fixed work limit, including more than one copied batch.
AudioPCI's upstream RX interrupt loop runs until RX-ready clears. The private
I/O adapter limits a service turn to 128 RX bytes and masks RX-ready for the
rest of that turn, so a stuck UART cannot monopolize an IRQ. The next turn
resets the budget. An absent port is rejected before open/read; pinned
upstream files stay unchanged.
Only data/error callbacks carry elapsed input timestamps. The reserved
parameters of [MIM_OPEN](https://learn.microsoft.com/en-us/windows/win32/multimedia/mim-open)
and [MIM_CLOSE](https://learn.microsoft.com/en-us/windows/win32/multimedia/mim-close)
are initialized to zero; [MIM_LONGDATA](https://learn.microsoft.com/en-us/windows/win32/multimedia/mim-longdata)
returns the prepared header and its timestamp since Start, including a
partially filled buffer returned by Stop.

Raw DDE must marshal global-memory contents rather than numeric HGLOBALs.
Microsoft's [REQUEST](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-request),
[ADVISE](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-advise),
[UNADVISE](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-unadvise),
[DATA](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-data)
and [ACK](https://learn.microsoft.com/en-us/windows/win32/dataxchg/wm-dde-ack)
define item atoms, hot/warm links, acknowledgement pacing, busy and negative
responses, and which side frees each block. DDEML callback disabling must keep
these messages pending rather than acknowledge work that has not run.
Western Windows 98 bidirectional shaping remains outside this directive.
