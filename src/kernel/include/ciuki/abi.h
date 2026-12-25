/* CiukiOS native ABI v1; authority: docs/design/execution-abi.md (F2),
 * docs/design/posix-subset.md. Wire addresses are uint32_t, never C pointers.
 * Research (2026-10-10):
 * https://raw.githubusercontent.com/torvalds/linux/v6.12/include/uapi/asm-generic/errno-base.h
 * https://raw.githubusercontent.com/torvalds/linux/v6.12/include/uapi/asm-generic/errno.h
 * https://raw.githubusercontent.com/coreboot/seabios/rel-1.16.3/src/kbd.c
 * https://gcc.gnu.org/onlinedocs/gcc/Structure-Layout-Pragmas.html
 * Decision: scoped pack(4) preserves the contracted i386 alignment even in
 * host checks; no packed(1), host POSIX types or host pointer widths.
 * SPDX-License-Identifier: MIT
 * This public ABI header is MIT-licensed so that programs of any licence can
 * include it and link the SDK runtime; the kernel itself stays GPL-2.0-only.
 */
#ifndef CIUKI_ABI_H
#define CIUKI_ABI_H

#include <stdint.h>
#include <ciuki/input_abi.h>

/* Device-managed USB PID effects. Times are microseconds, forces -10000..10000,
 * angles hundredths of a degree, axes bit 0=X bit 1=Y. Handles are opaque.
 * Parameters: constant {magnitude}; ramp {start,end}; periodic
 * {magnitude,offset,phase,period}; condition per axis
 * {offset,positive coefficient,negative coefficient,positive saturation,
 * negative saturation,dead band}. No raw USB/user pointers cross this ABI. */
#define CIUKI_FORCE_VERSION 1u
#define INPUT_FORCE_CONTROL 0x490au
#define CIUKI_FORCE_QUERY 0u
#define CIUKI_FORCE_ACQUIRE 1u
#define CIUKI_FORCE_RELEASE 2u
#define CIUKI_FORCE_DOWNLOAD 3u
#define CIUKI_FORCE_START 4u
#define CIUKI_FORCE_STOP 5u
#define CIUKI_FORCE_UNLOAD 6u
#define CIUKI_FORCE_STATUS 7u
#define CIUKI_FORCE_COMMAND 8u
#define CIUKI_FORCE_STATE 9u
#define CIUKI_FORCE_GAIN 10u
#pragma pack(push, 4)
struct ciuki_force_control {
    uint32_t version;
    uint32_t size;
    uint32_t device;
    uint32_t generation;
    uint32_t operation;
    uint32_t effect;
    uint32_t type;
    uint32_t flags;
    uint32_t types;
    uint32_t axes;
    uint32_t duration;
    uint32_t sample_period;
    uint32_t gain;
    uint32_t trigger;
    uint32_t trigger_repeat;
    uint32_t start_delay;
    uint32_t direction[2];
    uint32_t attack_level;
    uint32_t attack_time;
    uint32_t fade_level;
    uint32_t fade_time;
    int32_t parameters[2][6];
    uint32_t iterations;
    uint32_t state;
    uint32_t token;
    uint32_t reserved;
};
#pragma pack(pop)

/* f1-113: common USB/analog joystick controls on the input grant. */
#define CIUKI_JOYSTICK_VERSION 1u
#define CIUKI_GAMEPORT_FIRST 257u
#define CIUKI_JOYSTICK_LAST 264u
#define INPUT_JOY_CONTROL 0x4904u
#define CIUKI_JOY_QUERY 0u
#define CIUKI_JOY_CALIBRATE 1u
#define CIUKI_JOY_ROUTE 2u
#define CIUKI_JOY_CONFIGURE 3u

/* Desktop v2.2 placement: outer screen coordinates, normal position and
 * independent minimized/maximized bits. No renderer pointers cross IPC. */
#define CIUKI_DESKTOP_PLACEMENT_VERSION 1u
#define CIUKI_DESKTOP_MINIMIZED 1u
#define CIUKI_DESKTOP_MAXIMIZED 2u
#define CIUKI_DESKTOP_SHOW_FLAGS 3u
struct ciuki_desktop_placement {
    int32_t x;
    int32_t y;
    int32_t normal_x;
    int32_t normal_y;
    uint32_t show;
};
#define CIUKI_JOY_GET_ROUTE 4u
#define CIUKI_JOY_NEXT 5u
#define CIUKI_JOY_SAVE_GAME 6u /* axis=catalog game; route saved by hardware identity */
#define CIUKI_JOY_GET_GAME 8u /* axis=game; attached=0 default, 1 disabled, 2 identity, 3 missing; resolved tuple output */
#define CIUKI_DOSVM_PORT_FALLBACK 2u /* CREATE.changed; missing port or printer file; safe null/none */
#define CIUKI_DOSVM_PORT_SETTINGS_INVALID 4u /* CREATE.changed; corrupt settings used previous/default record */
#define CIUKI_JOY_SAVE_STATUS 7u /* zero request; buttons=pending, minimum=negative save error */
#define CIUKI_DOSVM_JOYSTICK_FALLBACK 1u /* CREATE.changed output only; selected source absent */
#define CIUKI_JOY_FOUR_AXIS 0u
#define CIUKI_JOY_TWO_STICKS 1u
#define CIUKI_JOY_DISABLED 0xffffffffu
#pragma pack(push, 4)
struct ciuki_joystick_control {
    uint32_t version;
    uint32_t size;
    uint32_t device;
    uint32_t generation;
    uint32_t operation;
    uint32_t axis;
    int32_t minimum;
    int32_t centre;
    int32_t maximum;
    uint32_t axes;
    uint32_t buttons;
    uint32_t attached;
    uint32_t mode;
    uint32_t second_device;
    uint32_t second_generation;
    uint32_t reserved;
    int32_t position[4];
    int32_t raw[4];
    uint32_t session; /* nonzero boot discriminator for saved explicit selections */
};
#pragma pack(pop)
_Static_assert(sizeof(struct ciuki_joystick_control)==100, "joystick control ABI");
/* fx-beta-dinput: W32_S_JOYSTICK value=3, retained read-only identity.
 * Request: version/size/device/nonzero generation; all other bytes zero.
 * Identity is exactly the calibration key. Ambiguous keys are not durable
 * selections; clients must use session/generation locators instead. */
#define CIUKI_JOY_IDENTITY_QUERY 3u
#define CIUKI_JOY_IDENTITY_VERSION 1u
#define CIUKI_JOY_IDENTITY_UNIQUE 1u
#define CIUKI_JOY_IDENTITY_AMBIGUOUS 2u
#pragma pack(push, 4)
struct ciuki_joystick_identity {
    uint32_t version;
    uint32_t size;
    uint32_t device;
    uint32_t generation;
    uint32_t session;
    uint32_t flags;
    uint8_t identity[32];
};
#pragma pack(pop)
_Static_assert(sizeof(struct ciuki_joystick_identity)==56, "joystick identity ABI");
/* CREATE reserved[1..6] are joystick device/generation/second device/
 * second generation/mode/session. Explicit selections require the current
 * nonzero boot session; stale saved locators never select a replacement.
 * Zero tuple uses the desktop default; CIUKI_JOY_DISABLED explicitly disables. */

/* Dial-Up PPP over an existing exclusive read/write COM description.
 * INPUT/OUTPUT carry framed serial bytes; IPv4 belongs to the native stack.
 * START returns a nonzero generation token. Every later request must supply
 * that token and the same retained COM description. No password in STATUS. */
#define CIUKI_PPP_VERSION 1u
#define CIUKI_PPP_CHUNK 1024u
#define COM_PPP_START  0x434f0201u
#define COM_PPP_INPUT  0x434f0202u
#define COM_PPP_OUTPUT 0x434f0203u
#define COM_PPP_STATUS 0x434f0204u
#define COM_PPP_STOP   0x434f0205u
#define CIUKI_PPP_DEFAULT_ROUTE 1u
#define CIUKI_PPP_PEER_DNS 2u
#define CIUKI_PPP_VJ 4u
/* fx-gap61 NW-11: offer and accept MPPC software compression (RFC 2118) in CCP. */
#define CIUKI_PPP_COMPRESS 8u
#define CIUKI_PPP_AUTH_PAP 1u
#define CIUKI_PPP_AUTH_CHAP 2u
#define CIUKI_PPP_AUTH_MSCHAP 4u
#define CIUKI_PPP_AUTH_MSCHAP2 8u
#define CIUKI_PPP_IDLE 0u
#define CIUKI_PPP_CONNECTING 1u
#define CIUKI_PPP_CONNECTED 2u
#define CIUKI_PPP_CLOSING 3u
#define CIUKI_PPP_FAILED 4u
#pragma pack(push, 4)
struct ciuki_ppp_config {
    uint32_t version;
    uint32_t size;
    uint32_t token;
    uint32_t flags;
    uint32_t authentication;
    uint32_t address;
    uint32_t dns[2];
    char username[64];
    char password[64];
    uint32_t reserved[2];
};
struct ciuki_ppp_status {
    uint32_t version;
    uint32_t size;
    uint32_t token;
    uint32_t state;
    uint32_t phase;
    int32_t error;
    uint32_t address;
    uint32_t peer;
    uint32_t dns[2];
    uint64_t received;
    uint64_t transmitted;
    uint32_t dropped;
    uint32_t reserved;
};
struct ciuki_ppp_data {
    uint32_t version;
    uint32_t size;
    uint32_t token;
    uint32_t length;
    uint8_t data[CIUKI_PPP_CHUNK];
};
#pragma pack(pop)
_Static_assert(sizeof(struct ciuki_ppp_config)==168, "PPP configuration ABI");
_Static_assert(sizeof(struct ciuki_ppp_status)==64, "PPP status ABI");
_Static_assert(sizeof(struct ciuki_ppp_data)==1040, "PPP serial data ABI");

/* f1-111: independent COM v1 records, all fields fixed-width. */
#define CIUKI_COM_VERSION 1u
#define CIUKI_COM_MAX 8u
#define CIUKI_COM_QUEUE 1024u
#define COM_GET_LINE   0x434f0101u
#define COM_SET_LINE   0x434f0102u
#define COM_GET_STATUS 0x434f0103u
#define COM_SET_MODEM  0x434f0104u
#define COM_GET_OWNER  0x434f0105u
#define COM_SET_MOUSE  0x434f0106u
#define COM_CLEAR_ERRORS 0x434f0107u /* returns COM status, acknowledges sticky errors */
/* fx-gap61 w32r2: the communications operations of Windows PurgeComm,
 * TransmitCommChar, SetCommMask and WaitCommEvent (Microsoft serial.sys
 * IOCTL_SERIAL_PURGE, _IMMEDIATE_CHAR, _SET_WAIT_MASK, _WAIT_ON_MASK). */
#define COM_PURGE      0x434f0108u /* struct ciuki_com_purge */
#define COM_IMMEDIATE  0x434f0109u /* struct ciuki_com_immediate: one byte ahead of the output queue */
#define COM_SET_EVENTS 0x434f010au /* struct ciuki_com_event: mask; clears history, ends a wait with 0 */
#define COM_WAIT_EVENT 0x434f010bu /* struct ciuki_com_event: waits for a masked event, returns events and epoch */
/* fx-gap61 w32r3: the special characters of the Win32 DCB (serial.sys
 * IOCTL_SERIAL_SET_CHARS / _GET_CHARS). The event character raises EV_RXFLAG
 * when received; XON/XOFF are stored and returned (no software flow control). */
#define COM_SET_CHARS  0x434f010cu /* struct ciuki_com_chars; writers only */
#define COM_GET_CHARS  0x434f010du /* struct ciuki_com_chars */
/* fx-gap61 w32r4: overlapped COM ReadFile/WriteFile (Win32 file service only).
 * COM_TRANSFER moves at most CIUKI_COM_QUEUE bytes and waits at most
 * timeout_ms (<= 60000) while nothing can move; KERNEL32 keeps the COMMTIMEOUTS
 * clock. With CIUKI_COM_TRANSFER_EPOCHS a PurgeComm abort of this direction
 * since `abort` fails it (ERROR_OPERATION_ABORTED) and a COM_CANCEL since
 * `cancel` ends it (ERROR_CANCELLED) before or during the wait, with nothing
 * moved; both epochs are returned. bytes 0 only returns the epochs.
 * COM_CANCEL (struct ciuki_com_purge, flags 0) ends every COM_TRANSFER and
 * COM_WAIT_EVENT wait of the lease once (CancelIo, CloseHandle). */
#define COM_TRANSFER   0x434f010eu /* struct ciuki_com_transfer; read or write access by direction */
#define COM_CANCEL     0x434f010fu /* struct ciuki_com_purge with flags 0 */
#define CIUKI_COM_TRANSFER_WRITE 1u
#define CIUKI_COM_TRANSFER_EPOCHS 2u
#define CIUKI_COM_PURGE_TXABORT 1u
#define CIUKI_COM_PURGE_RXABORT 2u
#define CIUKI_COM_PURGE_TXCLEAR 4u
#define CIUKI_COM_PURGE_RXCLEAR 8u
/* Event bits are the Win32 EV_* values. */
#define CIUKI_COM_EV_RXCHAR 0x1u
#define CIUKI_COM_EV_RXFLAG 0x2u
#define CIUKI_COM_EV_TXEMPTY 0x4u
#define CIUKI_COM_EV_CTS 0x8u
#define CIUKI_COM_EV_DSR 0x10u
#define CIUKI_COM_EV_RLSD 0x20u
#define CIUKI_COM_EV_BREAK 0x40u
#define CIUKI_COM_EV_ERR 0x80u
#define CIUKI_COM_EV_RING 0x100u
#define CIUKI_COM_EV_RX80FULL 0x400u
#define CIUKI_COM_EV_ALL 0x1fffu
#define CIUKI_COM_WAIT_FOREVER 0xffffffffu
#define CIUKI_COM_OWNER_NONE 0u
#define CIUKI_COM_OWNER_NATIVE 1u
#define CIUKI_COM_OWNER_VM 2u
#define CIUKI_COM_OWNER_MOUSE 3u
#define CIUKI_COM_OWNER_ENUMERATOR 4u
#define CIUKI_COM_OWNER_LOGGER 5u
#define CIUKI_SERIAL_MOUSE_OFF 0u
#define CIUKI_SERIAL_MOUSE_MICROSOFT 1u
#define CIUKI_SERIAL_MOUSE_LOGITECH 2u
#define CIUKI_SERIAL_MOUSE_SYSTEMS 3u
#define CIUKI_SERIAL_MOUSE_WHEEL 4u
struct ciuki_com_owner {
    uint32_t version;
    uint32_t size;
    uint32_t kind;
    uint32_t id;
    uint32_t generation;
    uint32_t reserved;
};
struct ciuki_com_mouse {
    uint32_t version;
    uint32_t size;
    uint32_t protocol;
    uint32_t reserved;
};
enum ciuki_com_chip { CIUKI_COM_UNKNOWN, CIUKI_COM_8250, CIUKI_COM_16450,
    CIUKI_COM_16550, CIUKI_COM_16550A, CIUKI_COM_16650, CIUKI_COM_16750 };
enum ciuki_com_origin { CIUKI_COM_BDA = 1, CIUKI_COM_PNP, CIUKI_COM_PCI,
    CIUKI_COM_PCCARD /* fx-cardbus round 2: a 16-bit PC Card UART (serial_cs) */ };
enum ciuki_com_parity { CIUKI_COM_PARITY_NONE, CIUKI_COM_PARITY_ODD,
    CIUKI_COM_PARITY_EVEN, CIUKI_COM_PARITY_MARK, CIUKI_COM_PARITY_SPACE };
#define CIUKI_COM_DTR 1u
#define CIUKI_COM_RTS 2u
#define CIUKI_COM_BREAK 4u
/* COM_SET_MODEM: driver owns RTS; CTS gates queued output. */
#define CIUKI_COM_RTS_CTS 8u
#define CIUKI_COM_LOGGER 1u
#define CIUKI_COM_OPEN 2u
#define CIUKI_COM_READY 4u
#define CIUKI_COM_QUARANTINED 8u
/* errors use LSR bits 1..4, modem uses MSR bits 0..7 */
struct ciuki_com_line {
    uint32_t version;
    uint32_t size;
    uint32_t baud;
    uint32_t data_bits;
    uint32_t stop_bits;
    uint32_t parity;
    uint32_t rx_trigger;
    uint32_t read_timeout_ms;
    uint32_t write_timeout_ms;
    uint32_t reserved;
};
struct ciuki_com_modem {
    uint32_t version;
    uint32_t size;
    uint32_t outputs;
    uint32_t reserved;
};
struct ciuki_com_status {
    uint32_t version;
    uint32_t size;
    uint32_t generation;
    uint32_t number;
    uint32_t base;
    uint32_t irq;
    uint32_t origin;
    uint32_t chip;
    uint32_t fifo_depth;
    uint32_t flags;
    uint32_t modem;
    uint32_t errors;
    uint32_t rx_queued;
    uint32_t tx_queued;
    uint32_t rx_capacity;
    uint32_t tx_capacity;
    uint32_t received;
    uint32_t transmitted;
    uint32_t dropped;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_com_line) == 40, "COM line v1");
_Static_assert(sizeof(struct ciuki_com_modem) == 16, "COM modem v1");
_Static_assert(sizeof(struct ciuki_com_status) == 80, "COM status v1");
struct ciuki_com_purge {
    uint32_t version;
    uint32_t size;
    uint32_t flags;
    uint32_t reserved;
};
struct ciuki_com_immediate {
    uint32_t version;
    uint32_t size;
    uint32_t character;
    uint32_t reserved;
};
/* COM_WAIT_EVENT: epoch 0 waits from the current mask; a nonzero epoch (the
 * one a previous bounded wait returned) ends at once with events 0 when
 * SetCommMask changed the mask since. COM_SET_EVENTS: epoch must be 0. */
struct ciuki_com_event {
    uint32_t version;
    uint32_t size;
    uint32_t mask;
    uint32_t events;
    uint32_t timeout_ms;
    uint32_t epoch;
};
struct ciuki_com_chars {
    uint32_t version;
    uint32_t size;
    uint32_t event_char;
    uint32_t xon_char;
    uint32_t xoff_char;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_com_chars) == 24, "COM chars v1");
_Static_assert(sizeof(struct ciuki_com_purge) == 16, "COM purge v1");
_Static_assert(sizeof(struct ciuki_com_immediate) == 16, "COM immediate v1");
_Static_assert(sizeof(struct ciuki_com_event) == 24, "COM event v1");
struct ciuki_com_transfer {
    uint32_t version;
    uint32_t size;
    uint32_t flags;
    uint32_t buffer;
    uint32_t bytes;
    uint32_t timeout_ms;
    uint32_t abort;
    uint32_t cancel;
    uint32_t result;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_com_transfer) == 40, "COM transfer v1");

/* f1-114: exclusive parallel-port ABI; peripheral-driver-coverage.md. */
#define CIUKI_LPT_VERSION 1u
#define CIUKI_LPT_MAX 8u
#define CIUKI_LPT_CHUNK 256u
#define LPT_GET_CONFIG 0x4c500101u
#define LPT_SET_CONFIG 0x4c500102u
#define LPT_GET_STATUS 0x4c500103u
#define LPT_INIT 0x4c500104u
#define CIUKI_LPT_SPP 0u
#define CIUKI_LPT_PS2 1u
#define CIUKI_LPT_EPP 2u
#define CIUKI_LPT_ECP 3u
#define CIUKI_LPT_BDA 1u
#define CIUKI_LPT_PNP 2u
#define CIUKI_LPT_PCI 3u
#define CIUKI_LPT_CAP_SPP 1u
#define CIUKI_LPT_CAP_PS2 2u
#define CIUKI_LPT_CAP_EPP 4u
#define CIUKI_LPT_CAP_ECP 8u
#define CIUKI_LPT_CAP_DMA 16u
#define CIUKI_LPT_READY 1u
#define CIUKI_LPT_OPEN 2u
#define CIUKI_LPT_VM 4u
#define CIUKI_LPT_RAW 8u
#define CIUKI_LPT_QUARANTINED 16u
#define CIUKI_LPT_NO_DMA 0xffffffffu
struct ciuki_lpt_config {
    uint32_t version;
    uint32_t size;
    uint32_t mode;
    uint32_t reverse;
    uint32_t timeout_ms;
    uint32_t dma;
    uint32_t address;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_lpt_config) == 32, "LPT v1 ciuki_lpt_config");
struct ciuki_lpt_init {
    uint32_t version;
    uint32_t size;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_lpt_init) == 12, "LPT v1 ciuki_lpt_init");
struct ciuki_lpt_status {
    uint32_t version;
    uint32_t size;
    uint32_t generation;
    uint32_t number;
    uint32_t base;
    uint32_t base_hi;
    uint32_t origin;
    uint32_t capabilities;
    uint32_t flags;
    uint32_t status;
    uint32_t transferred;
    uint32_t fifo_depth;
    uint32_t dma_channel;
    uint32_t owner_id;
    uint32_t owner_generation;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_lpt_status) == 64, "LPT v1 ciuki_lpt_status");

#define CIUKI_ABI_VERSION 1
#define __CIUKI_ABI_VERSION__ CIUKI_ABI_VERSION
#define __CIUKIOS__ 1

/* Public scalar types; the SDK maps POSIX names onto these. */
typedef uint32_t ciuki_size_t;
typedef uint32_t ciuki_uintptr_t;
typedef int32_t ciuki_ssize_t;
typedef int32_t ciuki_ptrdiff_t;
typedef int32_t ciuki_pid_t;
typedef int64_t ciuki_off_t;
typedef int64_t ciuki_time_t;
typedef int64_t ciuki_clock_t;
typedef uint64_t ciuki_ino_t;
typedef uint32_t ciuki_mode_t;
typedef uint32_t ciuki_nlink_t;
typedef uint32_t ciuki_uid_t;
typedef uint32_t ciuki_gid_t;
typedef uint32_t ciuki_dev_t;
typedef int32_t ciuki_blksize_t;
typedef int64_t ciuki_blkcnt_t;
typedef uint32_t ciuki_pthread_t;
typedef uint64_t ciuki_sigset_t;

/* Contract constants use their published names. No host headers required. */
#define EPERM 1
#define ENOENT 2
#define ESRCH 3
#define EINTR 4
#define EIO 5
#define ENXIO 6
#define E2BIG 7
#define ENOEXEC 8
#define EBADF 9
#define ECHILD 10
#define EAGAIN 11
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define EXDEV 18
#define ENODEV 19
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define ENFILE 23
#define EMFILE 24
#define ENOTTY 25
#define ETXTBSY 26
#define EFBIG 27
#define ENOSPC 28
#define ESPIPE 29
#define EROFS 30
#define EPIPE 32
#define EDOM 33
#define ERANGE 34
#define EDEADLK 35
#define ENAMETOOLONG 36
#define ENOSYS 38
#define ENOTEMPTY 39
/* fx-ntfsreparse: a path crossed more than 63 junctions or symbolic links,
 * or a loop of them (Win32 ERROR_CANT_RESOLVE_FILENAME, 1921). */
#define ELOOP 40
#define EPROTO 71
#define CIUKI_EPROTO EPROTO
#define EOVERFLOW 75
#define EILSEQ 84
#define ESTALE 116 /* fx-ota: an update built for another installed version */
#define ENOTSOCK 88
#define CIUKI_ENOTSOCK ENOTSOCK
#define EDESTADDRREQ 89
#define CIUKI_EDESTADDRREQ EDESTADDRREQ
#define EPROTOTYPE 91
#define CIUKI_EPROTOTYPE EPROTOTYPE
#define ENOPROTOOPT 92
#define CIUKI_ENOPROTOOPT ENOPROTOOPT
#define EPROTONOSUPPORT 93
#define CIUKI_EPROTONOSUPPORT EPROTONOSUPPORT
#define ESOCKTNOSUPPORT 94
#define CIUKI_ESOCKTNOSUPPORT ESOCKTNOSUPPORT
#define EAFNOSUPPORT 97
#define CIUKI_EAFNOSUPPORT EAFNOSUPPORT
#define EADDRINUSE 98
#define CIUKI_EADDRINUSE EADDRINUSE
#define EADDRNOTAVAIL 99
#define CIUKI_EADDRNOTAVAIL EADDRNOTAVAIL
#define ENETDOWN 100
#define CIUKI_ENETDOWN ENETDOWN
#define ENETUNREACH 101
#define CIUKI_ENETUNREACH ENETUNREACH
#define ECONNABORTED 103
#define CIUKI_ECONNABORTED ECONNABORTED
#define ECONNRESET 104
#define CIUKI_ECONNRESET ECONNRESET
#define ENOBUFS 105
#define CIUKI_ENOBUFS ENOBUFS
#define EISCONN 106
#define CIUKI_EISCONN EISCONN
#define ENOTCONN 107
#define CIUKI_ENOTCONN ENOTCONN
#define ECONNREFUSED 111
#define CIUKI_ECONNREFUSED ECONNREFUSED
#define EHOSTUNREACH 113
#define CIUKI_EHOSTUNREACH EHOSTUNREACH
#define EALREADY 114
#define CIUKI_EALREADY EALREADY
#define EINPROGRESS 115
#define CIUKI_EINPROGRESS EINPROGRESS
#define EMSGSIZE 90
#define EOPNOTSUPP 95
#define ETIMEDOUT 110
#define ECANCELED 125
#define EWOULDBLOCK EAGAIN
#define ENOTSUP EOPNOTSUPP
#define CIUKI_EPERM EPERM
#define CIUKI_ENOENT ENOENT
#define CIUKI_ESRCH ESRCH
#define CIUKI_EINTR EINTR
#define CIUKI_EIO EIO
#define CIUKI_ENXIO ENXIO
#define CIUKI_E2BIG E2BIG
#define CIUKI_ENOEXEC ENOEXEC
#define CIUKI_EBADF EBADF
#define CIUKI_ECHILD ECHILD
#define CIUKI_EAGAIN EAGAIN
#define CIUKI_ENOMEM ENOMEM
#define CIUKI_EACCES EACCES
#define CIUKI_EFAULT EFAULT
#define CIUKI_EBUSY EBUSY
#define CIUKI_EEXIST EEXIST
#define CIUKI_EXDEV EXDEV
#define CIUKI_ENODEV ENODEV
#define CIUKI_ENOTDIR ENOTDIR
#define CIUKI_EISDIR EISDIR
#define CIUKI_EINVAL EINVAL
#define CIUKI_ENFILE ENFILE
#define CIUKI_EMFILE EMFILE
#define CIUKI_ENOTTY ENOTTY
#define CIUKI_ETXTBSY ETXTBSY
#define CIUKI_EFBIG EFBIG
#define CIUKI_ENOSPC ENOSPC
#define CIUKI_ESPIPE ESPIPE
#define CIUKI_EROFS EROFS
#define CIUKI_EPIPE EPIPE
#define CIUKI_EDOM EDOM
#define CIUKI_ERANGE ERANGE
#define CIUKI_EDEADLK EDEADLK
#define CIUKI_ENAMETOOLONG ENAMETOOLONG
#define CIUKI_ENOSYS ENOSYS
#define CIUKI_ENOTEMPTY ENOTEMPTY
#define CIUKI_ELOOP ELOOP
#define CIUKI_EOVERFLOW EOVERFLOW
#define CIUKI_EILSEQ EILSEQ
#define CIUKI_EMSGSIZE EMSGSIZE
#define CIUKI_EOPNOTSUPP EOPNOTSUPP
#define CIUKI_ETIMEDOUT ETIMEDOUT
#define CIUKI_ECANCELED ECANCELED
#define CIUKI_EWOULDBLOCK EWOULDBLOCK
#define CIUKI_ENOTSUP ENOTSUP
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_ACCMODE 3
#define O_CREAT 0x40
#define O_EXCL 0x80
#define O_TRUNC 0x200
#define O_APPEND 0x400
#define O_NONBLOCK 0x800
#define O_DIRECTORY 0x10000
#define O_CLOEXEC 0x80000
#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_DUPFD_CLOEXEC 1030
#define FD_CLOEXEC 1
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define S_IFMT 0170000
#define S_IFREG 0100000
#define S_IFDIR 0040000
#define S_IFCHR 0020000
#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_SHARED 1
#define MAP_PRIVATE 2
#define MAP_FIXED 0x10
#define MAP_ANONYMOUS 0x20
#define MAP_FAILED 0xffffffff
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define CLOCK_PROCESS_CPUTIME_ID 2
#define WNOHANG 1
#define CIUKI_SPAWN_NEW_GROUP 1
#define CIUKI_THREAD_DETACHED 1
#define _SC_PAGESIZE 1
#define _SC_OPEN_MAX 2
#define _SC_ARG_MAX 3
#define _SC_THREAD_KEYS_MAX 4
#define _SC_THREAD_STACK_MIN 5
#define CLOCKS_PER_SEC 1000000
#define CIUKI_SC_PAGESIZE_VALUE 4096
#define CIUKI_SC_OPEN_MAX_VALUE 128
#define CIUKI_SC_ARG_MAX_VALUE 65536
#define CIUKI_SC_THREAD_KEYS_MAX_VALUE 64
#define CIUKI_SC_THREAD_STACK_MIN_VALUE 65536
#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2
#define SIG_DFL 0
#define SIG_IGN 1
#define SA_SIGINFO 4
#define SIGINT 2
#define SIGILL 4
#define SIGABRT 6
#define SIGBUS 7
#define SIGFPE 8
#define SIGKILL 9
#define SIGUSR1 10
#define SIGSEGV 11
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGTERM 15
#define SIGCHLD 17
#define DT_DIR 4
#define DT_REG 8
#define DT_CHR 2
#define DT_UNKNOWN 0
#define AT_PAGESZ 6
#define AT_ENTRY 9
#define AT_CIUKI_TLS 0x60000001
#define AT_CIUKI_TLS_SIZE 0x60000002
#define AT_CIUKI_ABI 0x60000003
#define AT_NULL 0
#define CIUKI_PATH_MAX 1040
#define CIUKI_NAME_MAX 765
#define CIUKI_ARG_MAX 65536
#define CIUKI_OPEN_MAX 128
#define CIUKI_PROCESS_MAX 64
#define CIUKI_THREAD_MAX 256
#define CIUKI_PROCESS_THREAD_MAX 64
#define CIUKI_OPEN_DESCRIPTION_MAX 1024
#define CIUKI_MAPPING_MAX 256
#define CIUKI_IO_MAX 1048576
#define CIUKI_SURFACE_MAX 16777216
#define CIUKI_MESSAGE_PAYLOAD_MAX 256
#define CIUKI_MESSAGE_FD_MAX 4
#define CIUKI_CHANNEL_QUEUE_MAX 64
/* CHANNEL_PAIR ecx: a one-way byte pipe; zero retains message channels. */
#define CIUKI_CHANNEL_PIPE 1u
/* fx-bc-ax8 round 4: named pipes (\\.\pipe\NAME) over channel pipes,
 * call 102 (docs/design/execution-abi.md "Named pipes"). Version 1, 72
 * bytes; `name` is the UTF-8 name after the \\.\pipe\ prefix, compared
 * without ASCII case. The server end is side 0 of a channel, a client end
 * side 1; both are ordinary descriptors (dup, inherit, close, read, write,
 * poll). Errors are -errno; the Win32 mapping is kernel32's. */
#define CIUKI_NPIPE_VERSION 1u
#define CIUKI_NPIPE_NAME_MAX 256u
#define CIUKI_NPIPE_INSTANCES_MAX 255u /* PIPE_UNLIMITED_INSTANCES */
#define CIUKI_NPIPE_RING_MAX 65536u    /* per direction; larger messages stream */
#define CIUKI_NPIPE_MESSAGES_MAX 64u   /* queued messages per direction */
enum ciuki_npipe_action {
    CIUKI_NPIPE_CREATE = 1,  /* server instance: name, mode, instances, quotas, timeout -> fd */
    CIUKI_NPIPE_OPEN = 2,    /* client end: name, mode (access bits) -> fd */
    CIUKI_NPIPE_LISTEN = 3,  /* ConnectNamedPipe on fd */
    CIUKI_NPIPE_DISCONNECT = 4,
    CIUKI_NPIPE_WAIT = 5,    /* WaitNamedPipe: name, timeout (0 default, ~0 forever) */
    CIUKI_NPIPE_PEEK = 6,    /* buffer/bytes -> result, available, message */
    CIUKI_NPIPE_INFO = 7,    /* -> mode, instances (maximum), quotas, timeout, state, result (current instances), cancel */
    CIUKI_NPIPE_SET_STATE = 8, /* mode: READ_MESSAGE and NOWAIT of this end */
    CIUKI_NPIPE_READ = 9,    /* buffer/bytes -> result, message (left in this message) */
    CIUKI_NPIPE_WRITE = 10,  /* buffer/bytes -> result */
    CIUKI_NPIPE_CANCEL = 11  /* aborts blocked calls on this end -> cancel */
};
#define CIUKI_NPIPE_INBOUND 0x1u      /* data flows client to server */
#define CIUKI_NPIPE_OUTBOUND 0x2u     /* data flows server to client */
#define CIUKI_NPIPE_MESSAGE 0x4u      /* message-type pipe */
#define CIUKI_NPIPE_READ_MESSAGE 0x8u /* this end reads whole messages */
#define CIUKI_NPIPE_NOWAIT 0x10u      /* this end (SET_STATE) or this call never blocks */
#define CIUKI_NPIPE_FIRST 0x20u       /* CREATE: fail if the name exists */
#define CIUKI_NPIPE_SERVER 0x40u      /* INFO: the server end */
#define CIUKI_NPIPE_CLOEXEC 0x80u     /* CREATE/OPEN: the descriptor is not inherited */
enum ciuki_npipe_state {
    CIUKI_NPIPE_LISTENING = 1,
    CIUKI_NPIPE_CONNECTED = 2,
    CIUKI_NPIPE_CLOSING = 3,      /* the other end closed; buffered data stays readable */
    CIUKI_NPIPE_DISCONNECTED = 4  /* DisconnectNamedPipe, or a client end after it */
};
#define CIUKI_NPIPE_MORE 0x100u       /* state flag: READ/PEEK stopped inside a message */
struct ciuki_npipe_args {
    uint32_t version;
    uint32_t size;
    uint32_t action;
    int32_t fd;
    uint32_t name;
    uint32_t name_bytes;
    uint32_t mode;
    uint32_t instances;
    uint32_t out_quota;
    uint32_t in_quota;
    uint32_t timeout;
    uint32_t buffer;
    uint32_t bytes;
    uint32_t result;
    uint32_t available;
    uint32_t message;
    uint32_t state;
    uint32_t cancel; /* READ/WRITE/LISTEN: nonzero = generation to abort on; out: current */
};
/* fx-gap61 w32r3: Win32 mailslots (\\.\mailslot\NAME), call 105
 * (docs/validation/fx-gap61-w32r3-kobj.md). Version 1, 60 bytes; `name` is the
 * UTF-8 name after the \\.\mailslot\ prefix (backslash separators), compared
 * without ASCII case. The server (reading) end and every client (writing) end
 * are ordinary descriptors (dup, inherit, close, read, write, poll); a client
 * write is one message, a server read returns exactly one message. Errors are
 * -errno; the Win32 mapping is kernel32's. */
#define CIUKI_MAILSLOT_VERSION 1u
#define CIUKI_MAILSLOT_NAME_MAX 256u
#define CIUKI_MAILSLOT_MESSAGE_MAX 65536u /* larger messages are refused (EINVAL) */
#define CIUKI_MAILSLOT_QUEUE_MAX 256u     /* queued messages of one mailslot (ENOSPC beyond) */
#define CIUKI_MAILSLOT_PAGES_MAX 64u      /* queued bytes of one mailslot, in 4 KiB pages */
#define CIUKI_MAILSLOTS_MAX 64u           /* mailslot names in the system */
#define CIUKI_MAILSLOT_NO_MESSAGE 0xffffffffu   /* MAILSLOT_NO_MESSAGE: next_size of an empty queue */
#define CIUKI_MAILSLOT_WAIT_FOREVER 0xffffffffu /* MAILSLOT_WAIT_FOREVER: timeout never expires */
enum ciuki_mailslot_action {
    CIUKI_MAILSLOT_CREATE = 1,      /* name, max_message, timeout -> fd (server end) */
    CIUKI_MAILSLOT_OPEN = 2,        /* name -> fd (client end, write only) */
    CIUKI_MAILSLOT_READ = 3,        /* server fd: buffer/bytes -> result (one message; EMSGSIZE: stays queued) */
    CIUKI_MAILSLOT_WRITE = 4,       /* client fd: buffer/bytes -> result (one message) */
    CIUKI_MAILSLOT_INFO = 5,        /* server fd -> max_message, timeout, next_size, count */
    CIUKI_MAILSLOT_SET_TIMEOUT = 6, /* server fd: timeout */
    CIUKI_MAILSLOT_CANCEL = 7       /* server fd: ends blocked reads (ECANCELED) */
};
#define CIUKI_MAILSLOT_CLOEXEC 1u  /* CREATE/OPEN: the descriptor is not inherited */
#define CIUKI_MAILSLOT_NOWAIT 2u   /* READ: do not wait (EAGAIN when empty) */
struct ciuki_mailslot_args {
    uint32_t version;
    uint32_t size;
    uint32_t action;
    int32_t fd;
    uint32_t name;
    uint32_t name_bytes;
    uint32_t mode;
    uint32_t max_message; /* CREATE in, INFO out; 0 = no limit (up to CIUKI_MAILSLOT_MESSAGE_MAX) */
    uint32_t timeout;     /* CREATE/SET_TIMEOUT in, INFO out: read timeout in ms */
    uint32_t buffer;
    uint32_t bytes;
    uint32_t result;      /* READ/WRITE: bytes moved */
    uint32_t next_size;   /* INFO out: size of the next message, or NO_MESSAGE */
    uint32_t count;       /* INFO out: messages waiting */
    uint32_t cancel;      /* READ in: generation to abort on (0 = none); out: current */
};
#define CIUKI_INPUT_QUEUE_MAX 256
#define CIUKI_INPUT_READ_MAX 64
#define CIUKI_ARGV_MAX 256
#define CIUKI_ENVP_MAX 256
#define CIUKI_GETDENTS_MIN 792
#define CIUKI_GETDENTS_MAX 65536
#define CIUKI_PAGE_SIZE 4096
#define CIUKI_TLS_SIZE 4096
#define CIUKI_TLS_SELECTOR 0x3b
#define CIUKI_TLS_GDT_INDEX 7
#define CIUKI_THREAD_STACK_MIN 65536
#define CIUKI_THREAD_STACK_DEFAULT 1048576
#define CIUKI_THREAD_STACK_MAX 4194304
#define CIUKI_THREAD_KEYS_MAX 64
#define CIUKI_THREAD_DESTRUCTOR_ITERATIONS 4
#define CIUKI_ELF_PHDR_MAX 16
#define CIUKI_ELF_BYTES_MAX 33554432
#define CIUKI_IMAGE_BASE 0x00400000
#define CIUKI_IMAGE_LIMIT 0x10000000
#define CIUKI_HEAP_LIMIT 0x20000000
#define CIUKI_MMAP_BASE 0x20000000
#define CIUKI_MMAP_LIMIT 0xbfc00000
#define CIUKI_MAIN_STACK_BASE 0xbff00000
#define CIUKI_MAIN_STACK_LIMIT 0xc0000000
#define CIUKI_MAIN_STACK_RESERVATION_BASE 0xbfc00000
#define CIUKI_MAIN_STACK_GUARD_BASE 0xbfeff000
#define CIUKI_INITIAL_EFLAGS 0x202
#define CIUKI_SYSCALL_ERROR_MAX 4095
#define CIUKI_ID_MAX 0x7fffffff
#define CIUKI_DEBUG_WRITE_MAX 240
#define CIUKI_PROBE_REPORT_MAX 240
#define CIUKI_SLEEP_MS_MAX 60000
#define CIUKI_PROBE_QUERY_MAX 4096
#define CIUKI_SURFACE_XRGB8888 1
#define CIUKI_SURFACE_DIMENSION_MAX 2048
#define CIUKI_SURFACE_PIXEL_BYTES 4
#define DONTWAIT 1
/* channel_send delivery hints. Only the owner of an input grant may use
 * these. No priority elevation is exposed to ordinary clients. */
#define CIUKI_CHANNEL_FOCUS 2u
#define CIUKI_CHANNEL_UNFOCUS 4u
#define CIUKI_CHANNEL_INPUT 8u
/* Ordinary RPC response: consume one peer request credit on delivery and
 * create no reverse dependency. Unprivileged; does not alter the payload.
 * Framed services/readiness channels reject it (their boundary is explicit). */
#define CIUKI_CHANNEL_REPLY 16u
/* fx-nsresponsive round 4: one-way notification (input, configure, frame
 * and present acknowledgements of the desktop): delivery creates no request
 * credit, so the sender's later read or poll wait lends its priority to the
 * receiver only for requests that expect a reply. Received like an unmarked
 * message. Unprivileged (it can only decline a donation); not with
 * CIUKI_CHANNEL_REPLY; framed services/readiness channels reject it. */
#define CIUKI_CHANNEL_NOTIFY 32u
/* KEY: code = set-1 position, value 0 up, 1 down, 2 autorepeat. fx-gamekeys:
 * an autorepeat's value2 counts the further autorepeats of the same key that
 * were folded into it while it waited unread (Windows repeat count minus
 * one); 0 everywhere else. */
#define CIUKI_INPUT_KEY 1
#define CIUKI_INPUT_TEXT 2
#define CIUKI_INPUT_MOTION 3
#define CIUKI_INPUT_BUTTON 4
#define CIUKI_INPUT_RESYNC 5
#define CIUKI_INPUT_WHEEL 6
/* Kernel secure attention (physical Ctrl+Alt+Delete), delivered only on the
 * trusted logon UI's input grant; code = CIUKI_SECURITY_SECURE_ATTENTION. */
#define CIUKI_INPUT_ATTENTION 13
/* fx-usbhid: horizontal wheel (USB HID AC Pan, Linux REL_HWHEEL): value =
 * signed detents, positive to the right (Windows WM_MOUSEHWHEEL sign). */
#define CIUKI_INPUT_HWHEEL 14
/* fx-usbhid: absolute pointer position (USB tablet, digitizer, touch screen):
 * value = x, value2 = y, each 0..65535 across the screen (Windows
 * MOUSEEVENTF_ABSOLUTE normalized coordinates). The desktop moves the
 * pointer there and gives programs ordinary motion. */
#define CIUKI_INPUT_ABSOLUTE 15
#define CIUKI_KEY_VALUE_UP 0
#define CIUKI_KEY_VALUE_DOWN 1
#define CIUKI_KEY_VALUE_REPEAT 2
#define CIUKI_BUTTON_LEFT 1
#define CIUKI_BUTTON_RIGHT 2
#define CIUKI_BUTTON_MIDDLE 3
#define CIUKI_FP_FNSAVE 1
#define SEGV_MAPERR 1
#define ILL_ILLOPC 1
#define BUS_ADRALN 1
#define FPE_INTDIV 1
#define SEGV_ACCERR 2
#define CIUKI_SI_X87 7
#define CIUKI_PTHREAD_MUTEX_NORMAL 0
#define CIUKI_PTHREAD_MUTEX_RECURSIVE 1
#define CIUKI_KEY_ESCAPE 0x1
#define CIUKI_KEY_1 0x2
#define CIUKI_KEY_2 0x3
#define CIUKI_KEY_3 0x4
#define CIUKI_KEY_4 0x5
#define CIUKI_KEY_5 0x6
#define CIUKI_KEY_6 0x7
#define CIUKI_KEY_7 0x8
#define CIUKI_KEY_8 0x9
#define CIUKI_KEY_9 0xa
#define CIUKI_KEY_0 0xb
#define CIUKI_KEY_MINUS 0xc
#define CIUKI_KEY_EQUAL 0xd
#define CIUKI_KEY_BACKSPACE 0xe
#define CIUKI_KEY_TAB 0xf
#define CIUKI_KEY_Q 0x10
#define CIUKI_KEY_W 0x11
#define CIUKI_KEY_E 0x12
#define CIUKI_KEY_R 0x13
#define CIUKI_KEY_T 0x14
#define CIUKI_KEY_Y 0x15
#define CIUKI_KEY_U 0x16
#define CIUKI_KEY_I 0x17
#define CIUKI_KEY_O 0x18
#define CIUKI_KEY_P 0x19
#define CIUKI_KEY_LEFTBRACKET 0x1a
#define CIUKI_KEY_RIGHTBRACKET 0x1b
#define CIUKI_KEY_ENTER 0x1c
#define CIUKI_KEY_LEFTCTRL 0x1d
#define CIUKI_KEY_A 0x1e
#define CIUKI_KEY_S 0x1f
#define CIUKI_KEY_D 0x20
#define CIUKI_KEY_F 0x21
#define CIUKI_KEY_G 0x22
#define CIUKI_KEY_H 0x23
#define CIUKI_KEY_J 0x24
#define CIUKI_KEY_K 0x25
#define CIUKI_KEY_L 0x26
#define CIUKI_KEY_SEMICOLON 0x27
#define CIUKI_KEY_APOSTROPHE 0x28
#define CIUKI_KEY_GRAVE 0x29
#define CIUKI_KEY_LEFTSHIFT 0x2a
#define CIUKI_KEY_BACKSLASH 0x2b
#define CIUKI_KEY_Z 0x2c
#define CIUKI_KEY_X 0x2d
#define CIUKI_KEY_C 0x2e
#define CIUKI_KEY_V 0x2f
#define CIUKI_KEY_B 0x30
#define CIUKI_KEY_N 0x31
#define CIUKI_KEY_M 0x32
#define CIUKI_KEY_COMMA 0x33
#define CIUKI_KEY_PERIOD 0x34
#define CIUKI_KEY_SLASH 0x35
#define CIUKI_KEY_RIGHTSHIFT 0x36
#define CIUKI_KEY_KP_MULTIPLY 0x37
#define CIUKI_KEY_LEFTALT 0x38
#define CIUKI_KEY_SPACE 0x39
#define CIUKI_KEY_CAPSLOCK 0x3a
#define CIUKI_KEY_F1 0x3b
#define CIUKI_KEY_F2 0x3c
#define CIUKI_KEY_F3 0x3d
#define CIUKI_KEY_F4 0x3e
#define CIUKI_KEY_F5 0x3f
#define CIUKI_KEY_F6 0x40
#define CIUKI_KEY_F7 0x41
#define CIUKI_KEY_F8 0x42
#define CIUKI_KEY_F9 0x43
#define CIUKI_KEY_F10 0x44
#define CIUKI_KEY_NUMLOCK 0x45
#define CIUKI_KEY_SCROLLLOCK 0x46
#define CIUKI_KEY_KP_7 0x47
#define CIUKI_KEY_KP_8 0x48
#define CIUKI_KEY_KP_9 0x49
#define CIUKI_KEY_KP_MINUS 0x4a
#define CIUKI_KEY_KP_4 0x4b
#define CIUKI_KEY_KP_5 0x4c
#define CIUKI_KEY_KP_6 0x4d
#define CIUKI_KEY_KP_PLUS 0x4e
#define CIUKI_KEY_KP_1 0x4f
#define CIUKI_KEY_KP_2 0x50
#define CIUKI_KEY_KP_3 0x51
#define CIUKI_KEY_KP_0 0x52
#define CIUKI_KEY_KP_PERIOD 0x53
#define CIUKI_KEY_102ND 0x56
#define CIUKI_KEY_F11 0x57
#define CIUKI_KEY_F12 0x58
#define CIUKI_KEY_KP_ENTER 0x11c
#define CIUKI_KEY_RIGHTCTRL 0x11d
#define CIUKI_KEY_KP_DIVIDE 0x135
#define CIUKI_KEY_PRINTSCREEN 0x137
#define CIUKI_KEY_RIGHTALT 0x138
#define CIUKI_KEY_HOME 0x147
#define CIUKI_KEY_UP 0x148
#define CIUKI_KEY_PAGEUP 0x149
#define CIUKI_KEY_LEFT 0x14b
#define CIUKI_KEY_RIGHT 0x14d
#define CIUKI_KEY_END 0x14f
#define CIUKI_KEY_DOWN 0x150
#define CIUKI_KEY_PAGEDOWN 0x151
#define CIUKI_KEY_INSERT 0x152
#define CIUKI_KEY_DELETE 0x153
#define CIUKI_KEY_LEFTMETA 0x15b
#define CIUKI_KEY_RIGHTMETA 0x15c
#define CIUKI_KEY_MENU 0x15d
#define CIUKI_KEY_PAUSE 0x200
#define CIUKI_KEY_E0 0x100
#define CIUKI_REG_GS 0
#define CIUKI_REG_FS 1
#define CIUKI_REG_ES 2
#define CIUKI_REG_DS 3
#define CIUKI_REG_EDI 4
#define CIUKI_REG_ESI 5
#define CIUKI_REG_EBP 6
#define CIUKI_REG_ESP 7
#define CIUKI_REG_EBX 8
#define CIUKI_REG_EDX 9
#define CIUKI_REG_ECX 10
#define CIUKI_REG_EAX 11
#define CIUKI_REG_VECTOR 12
#define CIUKI_REG_ERROR 13
#define CIUKI_REG_EIP 14
#define CIUKI_REG_CS 15
#define CIUKI_REG_EFLAGS 16
#define CIUKI_REG_USER_ESP 17
#define CIUKI_REG_SS 18

#define CIUKI_SIGBIT(signo) (UINT64_C(1) << ((signo) - 1))
/* Host builds that also include the host <sys/wait.h> (fx-l10n: the intl
 * runtime pulls libc headers into desktop host tests) keep the host's. */
#ifndef WIFEXITED
#define WIFEXITED(status) (((uint32_t)(status) & 0x7fu) == 0)
#define WEXITSTATUS(status) (((uint32_t)(status) >> 8) & 0xffu)
#define WIFSIGNALED(status) (((uint32_t)(status) & 0x7fu) != 0)
#define WTERMSIG(status) ((uint32_t)(status) & 0x7fu)
#endif
#define CIUKI_PTHREAD_MUTEX_INITIALIZER {{0}}
#define CIUKI_PTHREAD_COND_INITIALIZER {{0}}
#define CIUKI_PTHREAD_ONCE_INIT 0

enum ciuki_syscall {
    CIUKI_SYS_EXIT = 0,
    CIUKI_SYS_YIELD = 1,
    CIUKI_SYS_DEBUG_WRITE = 2,
    CIUKI_SYS_PROBE_REPORT = 3,
    CIUKI_SYS_SLEEP_MS = 4,
    CIUKI_SYS_PROBE_QUERY = 5,
    CIUKI_SYS_RESERVED_6 = 6,
    CIUKI_SYS_RESERVED_7 = 7,
    CIUKI_SYS_RESERVED_8 = 8,
    CIUKI_SYS_RESERVED_9 = 9,
    CIUKI_SYS_RESERVED_10 = 10,
    CIUKI_SYS_RESERVED_11 = 11,
    CIUKI_SYS_RESERVED_12 = 12,
    CIUKI_SYS_RESERVED_13 = 13,
    CIUKI_SYS_RESERVED_14 = 14,
    CIUKI_SYS_RESERVED_15 = 15,
    CIUKI_SYS_SPAWN = 16,
    CIUKI_SYS_WAITPID = 17,
    CIUKI_SYS_GETPID = 18,
    CIUKI_SYS_GETPPID = 19,
    CIUKI_SYS_THREAD_CREATE = 20,
    CIUKI_SYS_THREAD_EXIT = 21,
    CIUKI_SYS_TLS_SET = 22,
    CIUKI_SYS_WAIT_WORD = 23,
    CIUKI_SYS_WAKE_WORD = 24,
    CIUKI_SYS_MMAP = 25,
    CIUKI_SYS_MUNMAP = 26,
    CIUKI_SYS_MPROTECT = 27,
    CIUKI_SYS_BRK = 28,
    CIUKI_SYS_OPEN = 29,
    CIUKI_SYS_READ = 30,
    CIUKI_SYS_WRITE = 31,
    CIUKI_SYS_PREAD = 32,
    CIUKI_SYS_PWRITE = 33,
    CIUKI_SYS_LSEEK64 = 34,
    CIUKI_SYS_CLOSE = 35,
    CIUKI_SYS_FSTAT = 36,
    CIUKI_SYS_STAT = 37,
    CIUKI_SYS_GETDENTS = 38,
    CIUKI_SYS_MKDIR = 39,
    CIUKI_SYS_RMDIR = 40,
    CIUKI_SYS_RENAME = 41,
    CIUKI_SYS_UNLINK = 42,
    CIUKI_SYS_DUP = 43,
    CIUKI_SYS_DUP2 = 44,
    CIUKI_SYS_FCNTL = 45,
    CIUKI_SYS_FSYNC = 46,
    CIUKI_SYS_FTRUNCATE = 47,
    CIUKI_SYS_GETCWD = 48,
    CIUKI_SYS_CHDIR = 49,
    CIUKI_SYS_CLOCK_GETTIME = 50,
    CIUKI_SYS_NANOSLEEP = 51,
    CIUKI_SYS_SIGACTION = 52,
    CIUKI_SYS_SIGPROCMASK = 53,
    CIUKI_SYS_KILL = 54,
    CIUKI_SYS_SIGRETURN = 55,
    CIUKI_SYS_UNAME = 56,
    CIUKI_SYS_SURFACE_CREATE = 57,
    CIUKI_SYS_SURFACE_MAP = 58,
    CIUKI_SYS_SURFACE_INFO = 59,
    CIUKI_SYS_PRESENT = 60,
    CIUKI_SYS_INPUT_READ = 61,
    CIUKI_SYS_CHANNEL_PAIR = 62,
    CIUKI_SYS_CHANNEL_SEND = 63,
    CIUKI_SYS_CHANNEL_RECV = 64,
    CIUKI_SYS_THREAD_JOIN = 65,
    CIUKI_SYS_THREAD_DETACH = 66,
    CIUKI_SYS_DISPLAY_INFO = 67,
    CIUKI_SYS_THREAD_KILL = 68,
    CIUKI_SYS_DEVCTL = 69,
    CIUKI_SYS_PROC_LIST = 70,
    CIUKI_SYS_PROC_TERMINATE = 71,
    CIUKI_SYS_DOSVM = 72,
    CIUKI_SYS_POWER = 73,
    CIUKI_SYS_DISPLAY = 74,
    CIUKI_SYS_LAUNCH_MARK = 75,
    CIUKI_SYS_DEVICES = 76,
    CIUKI_SYS_DISPLAY_ACCEL = 77,
    CIUKI_SYS_SOCKET = 78,
    CIUKI_SYS_BIND = 79,
    CIUKI_SYS_CONNECT = 80,
    CIUKI_SYS_LISTEN = 81,
    CIUKI_SYS_ACCEPT = 82,
    CIUKI_SYS_SENDTO = 83,
    CIUKI_SYS_RECVFROM = 84,
    CIUKI_SYS_SHUTDOWN = 85,
    CIUKI_SYS_SOCKNAME = 86,
    CIUKI_SYS_SOCKOPT = 87,
    CIUKI_SYS_POLL = 88,
    CIUKI_SYS_RESOLVE4 = 89,
    CIUKI_SYS_NETCTL = 90,
    CIUKI_SYS_GETENTROPY = 91,
    /* G1 TIME=97 is preserved; G6 follows the highest allocated syscall. */
    CIUKI_SYS_TIME = 97,
    CIUKI_SYS_FILE_INFO = 98,
    CIUKI_SYS_RECOVERY = 99,
    CIUKI_SYS_NET_INFO = 100,
    CIUKI_SYS_SECURITY = 101,
    /* fx-bc-ax8 round 4: Win32 named pipes; ebx = struct ciuki_npipe_args *. */
    CIUKI_SYS_NPIPE = 102,
    /* Reopen the caller's complete writable surface mapping, ebx=base;
     * ecx/edx=0. Returns a close-on-exec descriptor of that same backing. */
    CIUKI_SYS_SURFACE_REOPEN = 103,
    /* fx-threadprio: native process/thread priority; see CIUKI_PRIORITY_*. */
    CIUKI_SYS_PRIORITY = 104,
    /* fx-gap61 w32r3: Win32 mailslots; ebx = struct ciuki_mailslot_args *.
     * Directory change notifications need no syscall: they are W32_F_WATCH
     * of the Win32 file service over the VFS watch registry (vfs.h). */
    CIUKI_SYS_MAILSLOT = 105,
    /* fx-kmod K1 (docs/design/kernel-modules.md KM13): the driver control
     * request. ebx = struct ciuki_driver_control *, ecx = its size. The call
     * number was free on `main` (ends at 101) and on every local branch
     * (the integration head ends at 105) when K1 landed. */
    CIUKI_SYS_DRIVER_CONTROL = 106,
    /* fx-cardbus (docs/design/pccard-cardbus.md 8): PC Card (PCMCIA)
     * status and Stop. ebx = struct ciuki_pccard_control *, ecx = its size.
     * The call number was free on `main` and on this line (both end at 106)
     * when fx-cardbus round 1 was written. */
    CIUKI_SYS_PCCARD = 107,
    /* Exclusive block transaction worker, ebx=record, ecx=sizeof(record).
     * Only the process granted the current operation may use this call. */
    CIUKI_SYS_BLOCK_JOB = 108,
    /* fx-ndis round 34: the non-PCI Configuration Manager inventory (ISA,
     * PnP BIOS, ACPI nodes); ebx = struct ciuki_isa_device *, ecx = its
     * size. 109 was the next free number after main's 108. */
    CIUKI_SYS_ISA_DEVICE = 109,
    /* fx-ndis round 31 (lead decision 4): an NDIS driver's control device
     * (NdisMRegisterDevice). ebx = struct ciuki_ndis_device *, ecx = its
     * size. Final-round merge (2026-12-19): 108 became CIUKI_SYS_BLOCK_JOB
     * on `main` and 109 is CIUKI_SYS_ISA_DEVICE, so this call takes 110. */
    CIUKI_SYS_NDIS_DEVICE = 110,
};

/* Independent disk utility interface. No filesystem engine data crosses it.
 * READ/WRITE use absolute 512-byte disk sectors, at most 128 per request.
 * WRITE is staged by the kernel transaction; SYNC never commits it. DONE
 * reports the utility result. Process exit revokes the grant. */
#define CIUKI_BLOCK_JOB_VERSION 1u
#define CIUKI_BLOCK_JOB_START 0u
#define CIUKI_BLOCK_JOB_READ 1u
#define CIUKI_BLOCK_JOB_WRITE 2u
#define CIUKI_BLOCK_JOB_SYNC 3u
#define CIUKI_BLOCK_JOB_PROGRESS 4u
#define CIUKI_BLOCK_JOB_DONE 5u
#define CIUKI_BLOCK_JOB_QUERY 0u
#define CIUKI_BLOCK_JOB_APPLY 1u
#define CIUKI_BLOCK_JOB_SECTORS 128u
#pragma pack(push, 4)
struct ciuki_block_job {
    uint32_t version;
    uint32_t size;
    uint32_t operation;
    uint32_t mode;
    uint64_t disk_sectors;
    uint64_t old_start;
    uint64_t old_count;
    uint64_t new_start;
    uint64_t new_count;
    uint64_t min_sectors;
    uint64_t used_sectors;
    uint64_t sector;
    uint32_t count;
    uint32_t buffer;
    uint32_t percent;
    uint32_t peak_kib;
    int32_t result;
    char phase[16];
    char reason[96];
    uint32_t reserved;
};
#pragma pack(pop)
/* fx-threadprio: native priorities, syscall 104 (CIUKI_SYS_PRIORITY):
 * ebx=operation (GET/SET), ecx=scope, edx=id, esi=encoding, edi=SET value;
 * ebp=0. Scope PROCESS: id is a PID (0 = the caller's process); SET applies
 * the value to every native thread of the process and to the threads it
 * creates later. Scope THREAD: id is a thread ID of the caller's own process
 * (0 = the calling thread). Encoding NICE: values CIUKI_NICE_MIN..MAX.
 * Encoding STEP: the Win32 THREAD_PRIORITY_* step (the SCHED_OTHER
 * sched_priority); values between IDLE and LOWEST or HIGHEST and
 * TIME_CRITICAL are rounded toward NORMAL as pthreads-win32 does. Both
 * encodings use one kernel table; a thread reports the nice value it was
 * given, or the table's nice value for a step. GET returns the value plus
 * CIUKI_PRIORITY_GET_BIAS (never in the error interval). Any nonnegative
 * nice (NORMAL or lower) is unprivileged; a negative nice (ABOVE_NORMAL and
 * higher) needs an administrator or SYSTEM caller (EACCES). Win32 processes
 * use SetThreadPriority/SetPriorityClass instead (EPERM). Threads of a
 * system class (the session compositor, device workers) keep their class:
 * scope THREAD refuses them (EPERM), scope PROCESS leaves them unchanged. */
#define CIUKI_PRIORITY_GET 0u
#define CIUKI_PRIORITY_SET 1u
#define CIUKI_PRIORITY_PROCESS 0u
#define CIUKI_PRIORITY_THREAD 1u
#define CIUKI_PRIORITY_NICE 0u
#define CIUKI_PRIORITY_STEP 1u
#define CIUKI_PRIORITY_GET_BIAS 32
/* fx-animsmooth: operation FRAME (scope THREAD, id 0 = the calling thread,
 * encoding 0): the session compositor's own thread (the system compositor
 * class, P_INTERACTIVE without a configured level) runs at the high level
 * (13, above every focused application's 9 and its input boost's 11) for
 * the next `value` milliseconds, 1..CIUKI_PRIORITY_FRAME_MAX_MS; 0 ends it
 * now. A window animation asks for it frame by frame, so it ends at most
 * that long after the last frame. Any other thread: EPERM; other scopes,
 * ids, encodings or values: EINVAL. Returns 0. */
#define CIUKI_PRIORITY_FRAME 2u
#define CIUKI_PRIORITY_FRAME_MAX_MS 100u
#define CIUKI_NICE_MIN (-20)
#define CIUKI_NICE_MAX 19
#define CIUKI_THREAD_PRIORITY_IDLE (-15)
#define CIUKI_THREAD_PRIORITY_LOWEST (-2)
#define CIUKI_THREAD_PRIORITY_BELOW_NORMAL (-1)
#define CIUKI_THREAD_PRIORITY_NORMAL 0
#define CIUKI_THREAD_PRIORITY_ABOVE_NORMAL 1
#define CIUKI_THREAD_PRIORITY_HIGHEST 2
#define CIUKI_THREAD_PRIORITY_TIME_CRITICAL 15
/* GETENTROPY edx=1: sealed ACCOUNT only, ecx=28, esi/edi=volume low/high,
 * ebp=0. Non-secret first-boot SID (12 bytes) and empty-password salt (16).
 * EAGAIN for at most five seconds of entropy waiting, then labelled diversity
 * fallback. edx=0 remains the strong, nonblocking random API. */
#define CIUKI_ENTROPY_BOOTSTRAP 1u
#define CIUKI_ENTROPY_BOOTSTRAP_BYTES 28u
/* f5-03a: additive Win32 family, outside the native numbering (78-95 stay
 * free for F6). Only Win32-personality processes may use it. */
enum ciuki_w32_syscall { CIUKI_SYS_W32 = 96 };

/* sec-k01: frozen credential/session transport; user-security-kernel.md. */
#define CIUKI_SECURITY_VERSION 1u
#define CIUKI_UID_SYSTEM 0u
#define CIUKI_UID_ADMINISTRATOR 500u
#define CIUKI_UID_GUEST 501u
#define CIUKI_UID_FIRST_USER 1000u
#define CIUKI_UID_LAST_USER 0xfffffffeu
#define CIUKI_UID_INVALID 0xffffffffu
#define CIUKI_GID_SYSTEM 0u
#define CIUKI_GID_ADMINISTRATORS 544u
#define CIUKI_GID_USERS 545u
#define CIUKI_GID_GUESTS 546u
#define CIUKI_GID_INVALID 0xffffffffu
#define CIUKI_SECURITY_GROUP_MAX 8u
#define CIUKI_SECURITY_PROFILE_PATH_MAX 64u
#define CIUKI_SECURITY_SESSION_MAX 4u
#define CIUKI_CRED_INTERACTIVE 0x00000001u
#define CIUKI_CRED_SAFE_RECOVERY 0x00000002u
#define CIUKI_SECURITY_QUERY_SELF 1u
#define CIUKI_SECURITY_QUERY_PROCESS 2u
#define CIUKI_SECURITY_QUERY_PEER 3u
#define CIUKI_SECURITY_SESSION_CREATE 4u
#define CIUKI_SECURITY_SPAWN_CREDENTIAL 5u
#define CIUKI_SECURITY_SESSION_END 6u
#define CIUKI_SECURITY_SESSION_QUERY 7u
#define CIUKI_SECURITY_SESSION_LAUNCH 8u
#define CIUKI_SECURITY_LAUNCH_POLL 9u
#define CIUKI_SECURITY_SECURE_ENTER 10u
#define CIUKI_SECURITY_SECURE_LEAVE 11u
#define CIUKI_SECURITY_SERVICE_CONNECT 12u
#define CIUKI_SECURITY_SERVICE_ACCEPT 13u
#define CIUKI_SECURITY_SERVICE_CANCEL 14u
/* fx-acceptwake: a listening descriptor; poll reports POLLIN while a
 * connection to the caller's registered service waits for ACCEPT. */
#define CIUKI_SECURITY_SERVICE_LISTEN 15u
/* fx-ota ssh (review): a SYSTEM process of the SSH service lineage starts a
 * program under an authenticated administrator's own credential, with pipe
 * descriptors handed to the child (credential_address: the ciuki_credential
 * of the account, session 0; spawn_address: ciuki_spawn_args with a pipe-only
 * descriptor map). The kernel audits every such start. */
#define CIUKI_SECURITY_SPAWN_REMOTE 16u
/* fx-hlmode: coherence for process-local registry reads. CACHE_QUERY takes
 * a live REGISTRY client endpoint_fd, returns stamp in result (0 disables
 * caching) and endpoint generation in state. CACHE_PUBLISH is SYSTEM
 * REGISTRY/ACCOUNT only: flags 1 begins
 * publication, 0 completes it. A pending writer disables caching. No data,
 * credential or authority is supplied by a client. Service teardown fences
 * old stamps; wrap permanently disables caching for this boot. */
#define CIUKI_SECURITY_REGISTRY_CACHE_QUERY 17u
#define CIUKI_SECURITY_REGISTRY_CACHE_PUBLISH 18u
/* fx-sshcmd (docs/design/ssh-admin.md 5.7): the remote logon session. CREATE:
 * a SYSTEM process of the SSH service lineage, credential_address the
 * sessionless remote template, spawn_address an input ciuki_security_remote
 * (peer text), result the new session id; one per connection. END: the
 * creating connection, LOGON or PID 1 begins the end of session_id (SIGTERM,
 * then SIGKILL after the grace); state returns ACTIVE/CLOSING/DEAD. QUERY:
 * output_address/output_bytes a ciuki_security_remote; session_id 0 is the
 * caller's own session (kind 0 when sessionless), another id needs an
 * administrator, SYSTEM or a member; the record also names the ACTIVE console
 * session and its user. SPAWN_REMOTE with session_id set starts the child as
 * a member of that REMOTE session of the calling connection. The session
 * also ends when its connection or its last process exits. */
/* fx-sshfix L5 (ssh-admin.md 5.8): QUERY's console_state is the ACTIVE
 * console session's console: 0 nobody logged on, CIUKI_SECURITY_CONSOLE_TRUSTED
 * (1) while the trusted gate is up (locked, the logon, unlock or
 * Ctrl+Alt+Del screen, not yet activated), CIUKI_SECURITY_CONSOLE_USER (2)
 * while the user's desktop shows. It was reserved[0]: zero in a CREATE
 * input record. Service 7 admits a client only while it is USER. */
#define CIUKI_SECURITY_REMOTE_SESSION_CREATE 19u
#define CIUKI_SECURITY_REMOTE_SESSION_END 20u
#define CIUKI_SECURITY_REMOTE_SESSION_QUERY 21u
#define CIUKI_SECURITY_SESSION_KIND_CONSOLE 1u
#define CIUKI_SECURITY_SESSION_KIND_REMOTE 2u
#define CIUKI_SECURITY_REMOTE_PEER_MAX 48u
#define CIUKI_SECURITY_REMOTE_END_GRACE_MS 5000u
/* At most this many REMOTE sessions at a time: the SSH service's own cap of
 * authenticated session processes (apps/sshd/port/ciuki_port.h
 * CIUKI_SSH_SESSIONS_MAX). */
#define CIUKI_SECURITY_REMOTE_SESSION_MAX 4u
/* fx-xf5 round 3: an open file handed over a service link (Windows NT's
 * configuration manager opens a RegLoadKey hive and its .LOG in the
 * caller's security context and keeps those handles). spawn_address: a
 * struct ciuki_security_file; output_address/output_bytes: the same record
 * back (32 bytes); every other argument field 0. GIVE: the client end of
 * the link (endpoint_fd, its bound subject) puts its descriptor `file`, or
 * with CIUKI_SECURITY_FILE_WIN32 its Win32 file handle, in `slot` (a slot's
 * earlier file is released); CIUKI_SECURITY_FILE_NONE empties the slot.
 * Only a local regular file (a FAT file node) is accepted: EINVAL
 * otherwise, EBADF for no such descriptor or handle. TAKE: the server end
 * of the accepted link moves the slot's file into its descriptor table
 * (close-on-exec); `file` and result are the new descriptor, `access` the
 * description's O_ACCMODE; ENOENT when the slot is empty, EMFILE when no
 * descriptor is free (the file stays). The description is unchanged: its
 * access mode, its opener's subject and the rights granted at open bound
 * every later operation (sec-k03). Pending files are released when either
 * end of the link closes. EACCES for any other caller or a revoked link. */
#define CIUKI_SECURITY_SERVICE_FILE 22u
#define CIUKI_SECURITY_FILE_VERSION 1u
#define CIUKI_SECURITY_FILE_GIVE 1u
#define CIUKI_SECURITY_FILE_TAKE 2u
#define CIUKI_SECURITY_FILE_WIN32 1u
#define CIUKI_SECURITY_FILE_NONE 0xffffffffu
#define CIUKI_SECURITY_FILE_SLOTS 2u
/* fx-instacc round 4: the kernel's resolved access decision for a path as
 * an account (docs/validation/fx-instacc.md "Finding 1"). Only a live SYSTEM
 * process with the role REGISTRY may ask (EPERM otherwise): the registry
 * broker changes files as SYSTEM on an administrator's behalf (WININIT.INI)
 * and must apply that administrator's rights to the very objects the kernel
 * resolves (8.3 aliases, case, layout views). spawn_address: a struct
 * ciuki_security_path_check; output_address/output_bytes: the same record
 * back (672 bytes); every other argument field 0. The path is walked as a
 * transient subject holding uid/groups and, since round 5 (D1), the
 * account's committed profile (no session, no process), so session views
 * (C:\WINDOWS\TEMP -> the profile's Temp) resolve as in the account's own
 * session; then `access` is checked on the object and `parent_access` on
 * its parent directory with the production policy (px_policy_check_locked).
 * The call returns 0 for a valid record and puts the decision in `result`
 * (0 or a negative errno: EACCES, EROFS, ENOENT, ENOTDIR, ESTALE, EIO ...).
 * With CIUKI_SECURITY_PATH_CHECK_MISSING a missing leaf answers kind 0 and
 * only parent_access is checked. fx-instacc round 5 (D4): kind, profile_uid,
 * object/parent, state and physical are reported only when result is 0
 * (decision only otherwise). object/parent are identities: the OWNER object
 * proof (volume serial, partition, a directory's first cluster or a file's
 * namespace slot) with the first cluster, creation stamp, directory bit and
 * volume serial folded in; EIO when the proof cannot be made (D2: fail
 * closed); compared for equality only, never a credential. physical (D1):
 * the path the kernel walked from the volume root, verified to resolve to
 * the same object as the account and as the caller (else ESTALE). PIN /
 * PIN_PARENT (D2): a granted object (its parent directory) is pinned: no
 * caller but the REGISTRY service may then remove, rename or replace that
 * object (EBUSY) until CIUKI_SECURITY_PATH_PINS COMMIT releases it
 * unmarked or REGISTRY itself removes or renames it. fx-inuse round 2: the
 * pin is keyed on the object: its namespace slot while that slot still
 * names the object the pin recorded (first cluster, creation stamp and
 * directory bit, as folded into the identity); a slot that now holds
 * another entry is not fenced, and any allowed change of it drops the stale
 * pin. fx-inuse round 3: defragmentation leaves a pinned object, and every
 * directory tree holding it or its folder, in place; the native layout
 * migration carries the pin to the slot it relocates the object to.
 * state tells whether the object was pinned before the call (OBJECT_PINNED:
 * that object, not just its slot) and whether its slot was removed or
 * renamed since the volume was mounted (TOUCHED). fx-instacc round 6: with MISSING
 * an absent object has nothing to pin (PIN pins nothing, PIN_PARENT still
 * pins its directory); the pins of one check are installed together or not
 * at all (result ENOSPC or EINVAL leaves every pin and marking as it was).
 * uid 0 and CIUKI_UID_INVALID are
 * refused. EINVAL for a malformed record, a relative path or a path without
 * its NUL within 260 bytes; EOPNOTSUPP for record version 1. */
#define CIUKI_SECURITY_PATH_CHECK 23u
#define CIUKI_SECURITY_PATH_CHECK_VERSION 2u
#define CIUKI_SECURITY_PATH_CHECK_MISSING 1u
#define CIUKI_SECURITY_PATH_CHECK_PIN 2u
#define CIUKI_SECURITY_PATH_CHECK_PIN_PARENT 4u
#define CIUKI_PATH_STATE_OBJECT_PINNED 1u
#define CIUKI_PATH_STATE_PARENT_PINNED 2u
#define CIUKI_PATH_STATE_OBJECT_TOUCHED 4u
#define CIUKI_PATH_STATE_PARENT_TOUCHED 8u
#define CIUKI_PATH_PINS_MAX 256u
/* fx-instacc round 5 (D2): the restart pins' marking generation. The
 * REGISTRY service (a live SYSTEM process with that role) only; EPERM
 * otherwise. spawn_address: a struct ciuki_security_path_pins;
 * output_address/output_bytes: the same record back (16 bytes); every other
 * argument field 0. BEGIN starts a new marking generation; COMMIT releases
 * every pin not marked by CIUKI_SECURITY_PATH_CHECK_PIN/_PIN_PARENT since
 * the last BEGIN. count: the pins held afterwards. */
#define CIUKI_SECURITY_PATH_PINS 24u
#define CIUKI_SECURITY_PATH_PINS_VERSION 1u
#define CIUKI_SECURITY_PATH_PINS_BEGIN 1u
#define CIUKI_SECURITY_PATH_PINS_COMMIT 2u
/* fx-pointprint continuation 17: the Point and Print consent record (docs/design/printing-point-and-print.md,
 * "Continuation 17"). One operation, three actions, one record in and back (256 bytes); every other argument
 * field 0. GRANT: a live interactive Standard or Administrator session process (never SYSTEM, never Guest, EACCES)
 * records its consent for one queue (target \\server\queue) and one manifest digest; the ticket returns in the
 * record. The record is bound by the kernel to the caller's uid, session and session generation, expires
 * after CIUKI_PRINT_CONSENT_TTL_MS and at the session's end, and is replaced by a later GRANT of the same target.
 * REVOKE: the grantor withdraws the ticket (ENOENT when none, EACCES for another subject). CHECK: only the live SYSTEM
 * process with role CIUKI_SECURITY_ROLE_PRINT (EPERM otherwise); endpoint_fd is its accepted link, whose
 * kernel-retained peer is the subject the record must belong to. ENOENT: no such ticket; EACCES: another subject,
 * target or digest; ESTALE: expired or the session ended. With CIUKI_PRINT_CONSENT_CONSUME the record is spent by a
 * successful CHECK. A successful CHECK also returns the peer's committed profile path (profile, profile_bytes with the
 * NUL): the only location the broker accepts a staged package from. The service itself is service CIUKI_SECURITY_SERVICE_PRINT (8), served by the role image
 * /System/Services/printbroker. */
#define CIUKI_SECURITY_PRINT_CONSENT 25u
#define CIUKI_SECURITY_PRINT_CONSENT_VERSION 1u
#define CIUKI_PRINT_CONSENT_GRANT 1u
#define CIUKI_PRINT_CONSENT_REVOKE 2u
#define CIUKI_PRINT_CONSENT_CHECK 3u
#define CIUKI_PRINT_CONSENT_CONSUME 1u
#define CIUKI_PRINT_CONSENT_TTL_MS 600000u
#define CIUKI_PRINT_CONSENT_MAX 16u
#define CIUKI_PRINT_TARGET_MAX 128u
#define CIUKI_PATH_ACCESS_READ 1u
#define CIUKI_PATH_ACCESS_EXEC 2u
#define CIUKI_PATH_ACCESS_TRAVERSE 4u
#define CIUKI_PATH_ACCESS_WRITE 8u
#define CIUKI_PATH_ACCESS_ADD 16u
#define CIUKI_PATH_ACCESS_REMOVE 32u
#define CIUKI_PATH_ACCESS_RENAME 64u
#define CIUKI_PATH_ACCESS_META 128u
#define CIUKI_PATH_KIND_ABSENT 0u
#define CIUKI_PATH_KIND_FILE 1u
#define CIUKI_PATH_KIND_DIRECTORY 2u
#define CIUKI_SECURITY_LAUNCH_DESKTOP 1u
#define CIUKI_SECURITY_LAUNCH_W32SRV 2u
#define CIUKI_SECURITY_LAUNCH_PREPARING 1u
#define CIUKI_SECURITY_LAUNCH_READY 2u
#define CIUKI_SECURITY_LAUNCH_RUNNING 3u
#define CIUKI_SECURITY_LAUNCH_FAILED 4u
#define CIUKI_SECURITY_SECURE_LOCK 1u
#define CIUKI_SECURITY_SECURE_SAVER 2u
#define CIUKI_SECURITY_SECURE_RESUME 3u
#define CIUKI_SECURITY_SECURE_ATTENTION 4u
#define CIUKI_SECURITY_CONSOLE_TRUSTED 1u
#define CIUKI_SECURITY_CONSOLE_USER 2u
#define CIUKI_SECURITY_ROLE_NONE 0u
#define CIUKI_SECURITY_ROLE_LOGON 1u
#define CIUKI_SECURITY_ROLE_LOGON_UI 2u
#define CIUKI_SECURITY_ROLE_ACCOUNT 3u
#define CIUKI_SECURITY_ROLE_OWNER 4u
#define CIUKI_SECURITY_ROLE_REGISTRY 5u
#define CIUKI_SECURITY_ROLE_DESKTOP 6u
#define CIUKI_SECURITY_ROLE_W32SRV 7u
#define CIUKI_SECURITY_ROLE_SETUP 8u
/* fx-ota ssh: the SSH service (/System/Services/sshd), a SYSTEM role started
 * by PID 1 only when the trial configuration or the boot option enables it. */
#define CIUKI_SECURITY_ROLE_SSHD 9u
/* fx-pointprint continuation 17: the Point and Print installer broker (/System/Services/printbroker), a SYSTEM role
 * started by PID 1 beside the registry broker. */
#define CIUKI_SECURITY_ROLE_PRINT 10u
#define CIUKI_SECURITY_SERVICE_AUTH 1u
#define CIUKI_SECURITY_SERVICE_ACCOUNTS 2u
#define CIUKI_SECURITY_SERVICE_OWNER 3u
#define CIUKI_SECURITY_SERVICE_REGISTRY 4u
#define CIUKI_SECURITY_SERVICE_LOGON 5u
#define CIUKI_SECURITY_SERVICE_W32SRV 6u
/* fx-sshcmd: the console bridge, served by the DESKTOP role of a console
 * session; admitted: a member of a REMOTE session with that session's uid. */
#define CIUKI_SECURITY_SERVICE_DESKTOP 7u
/* fx-pointprint continuation 17: the Point and Print installer broker; admitted: any live process of a session. */
#define CIUKI_SECURITY_SERVICE_PRINT 8u
#define CIUKI_SECURITY_SERVICE_BODY_MAX 8192u
#define CIUKI_SECURITY_SERVICE_PENDING_MAX 8u
#define CIUKI_SECURITY_SERVICE_FRAGMENT_MAX 192u
#define CIUKI_SECURITY_LAUNCH_TIMEOUT_MS 30000u
#define CIUKI_SECURITY_SERVICE_TIMEOUT_MS 5000u
#define CIUKI_SECURITY_END_BEGIN 0x00000001u
#define CIUKI_SECURITY_END_COLLECT 0x00000002u
#define CIUKI_SECURITY_SESSION_ACTIVE 1u
#define CIUKI_SECURITY_SESSION_CLOSING 2u
#define CIUKI_SECURITY_SESSION_DEAD 3u
#pragma pack(push, 4)
struct ciuki_credential {
    uint32_t version;
    uint32_t size;
    uint32_t uid;
    uint32_t primary_gid;
    uint32_t group_count;
    uint32_t groups[8];
    uint32_t session_id;
    uint32_t flags;
    uint32_t reserved;
};
struct ciuki_security_profile {
    uint32_t version;
    uint32_t size;
    uint32_t uid;
    uint32_t flags;
    uint32_t volume_id_lo;
    uint32_t volume_id_hi;
    uint32_t owner_generation_lo;
    uint32_t owner_generation_hi;
    uint32_t owner_key_lo;
    uint32_t owner_key_hi;
    uint32_t path_bytes;
    uint32_t reserved;
    char path[64];
};
struct ciuki_security_args {
    uint32_t version;
    uint32_t size;
    uint32_t operation;
    uint32_t flags;
    uint32_t credential_address;
    uint32_t spawn_address;
    uint32_t session_id;
    uint32_t target_pid;
    int32_t endpoint_fd;
    uint32_t profile_address;
    uint32_t output_address;
    uint32_t output_bytes;
    uint32_t result;
    uint32_t state;
    uint32_t reserved[2];
};
struct ciuki_security_launch {
    uint32_t version;
    uint32_t size;
    uint32_t purpose;
    uint32_t flags;
    uint32_t session_id;
    uint32_t session_generation;
    uint32_t launch_id;
    uint32_t launch_generation;
    uint32_t pid;
    uint32_t process_generation;
    int32_t control_fd;
    int32_t child_ready_fd;
    int32_t child_console_fd;
    int32_t child_display_fd;
    int32_t child_input_fd;
    int32_t child_service_fd;
    uint32_t service_generation;
    uint32_t grant_generation;
    uint32_t state;
    int32_t error;
    uint32_t activation_console_epoch;
    uint32_t activation_authentication_epoch;
    uint32_t reserved[2];
};
struct ciuki_security_console {
    uint32_t version;
    uint32_t size;
    uint32_t session_id;
    uint32_t session_generation;
    uint32_t console_generation;
    uint32_t reason;
    uint32_t grant_generation;
    uint32_t restore_cookie_lo;
    uint32_t restore_cookie_hi;
    uint32_t state;
    uint32_t authentication_required;
    uint32_t console_epoch;
    uint32_t authentication_epoch;
    uint32_t reserved[3];
};
/* Output-only on ACCOUNT's accepted endpoint: the peer is a live SYSTEM
 * member of the SSH service lineage. Allows only eligible PROFILE reads. */
#define CIUKI_SECURITY_LINK_SSH_PROFILE 1u
struct ciuki_security_remote {
    uint32_t version;
    uint32_t size;
    uint32_t session_id;
    uint32_t kind;
    uint32_t uid;
    uint32_t state;
    uint32_t creator_pid;
    uint32_t members;
    uint32_t console_session_id;
    uint32_t console_uid;
    uint32_t started_ms_lo;
    uint32_t started_ms_hi;
    char peer[48];
    uint32_t console_state; /* fx-sshfix: 0 nobody, CONSOLE_TRUSTED locked or logon screen, CONSOLE_USER; 0 in CREATE */
    uint32_t reserved[7];
};
struct ciuki_security_link {
    uint32_t version;
    uint32_t size;
    uint32_t service;
    uint32_t flags;
    int32_t endpoint_fd;
    uint32_t endpoint_generation;
    uint32_t server_role;
    uint32_t peer_pid;
    uint32_t peer_process_generation;
    uint32_t peer_role;
    uint32_t session_id;
    uint32_t service_generation;
    uint32_t request_id_lo;
    uint32_t request_id_hi;
    uint32_t reserved[2];
};
/* fx-xf5 round 3: CIUKI_SECURITY_SERVICE_FILE (call 101 operation 22). */
struct ciuki_security_file {
    uint32_t version; /* 0: CIUKI_SECURITY_FILE_VERSION */
    uint32_t size; /* 4: 32 */
    uint32_t action; /* 8: CIUKI_SECURITY_FILE_GIVE or _TAKE */
    uint32_t flags; /* 12: GIVE: CIUKI_SECURITY_FILE_WIN32; TAKE: 0 */
    int32_t endpoint_fd; /* 16: the caller's end of the service link */
    uint32_t slot; /* 20: 0 .. CIUKI_SECURITY_FILE_SLOTS - 1 */
    uint32_t file; /* 24: GIVE: descriptor, Win32 handle or _NONE; TAKE: 0 in, descriptor out */
    uint32_t access; /* 28: 0 in; TAKE out: O_ACCMODE of the description */
};
/* fx-instacc round 4: CIUKI_SECURITY_PATH_CHECK (call 101 operation 23);
 * record version 2 since round 5 (state, physical). */
struct ciuki_security_path_check {
    uint32_t version; /* 0: CIUKI_SECURITY_PATH_CHECK_VERSION */
    uint32_t size; /* 4: 672 */
    uint32_t access; /* 8: CIUKI_PATH_ACCESS_* on the object */
    uint32_t parent_access; /* 12: CIUKI_PATH_ACCESS_* on its parent directory, 0 none */
    uint32_t uid; /* 16: the account evaluated */
    uint32_t group_count; /* 20: 1 .. CIUKI_SECURITY_GROUP_MAX */
    uint32_t groups[8]; /* 24: unused entries 0 */
    uint32_t flags; /* 56: CIUKI_SECURITY_PATH_CHECK_MISSING, _PIN, _PIN_PARENT */
    uint32_t kind; /* 60: out: CIUKI_PATH_KIND_* */
    int32_t result; /* 64: out: 0 granted or a negative errno */
    uint32_t profile_uid; /* 68: out: owner of the private profile holding it, CIUKI_UID_INVALID none */
    uint8_t object[32]; /* 72: out: identity of the object, zero when absent */
    uint8_t parent[32]; /* 104: out: identity of its parent directory */
    char path[260]; /* 136: in: absolute native path, NUL-terminated */
    uint32_t state; /* 396: out: CIUKI_PATH_STATE_* */
    uint32_t reserved; /* 400: 0 */
    char physical[268]; /* 404: out: the physical path walked, NUL-terminated; empty unless result is 0 */
};
/* fx-instacc round 5 (D2): CIUKI_SECURITY_PATH_PINS (call 101 operation 24). */
struct ciuki_security_path_pins {
    uint32_t version; /* 0: CIUKI_SECURITY_PATH_PINS_VERSION */
    uint32_t size; /* 4: 16 */
    uint32_t action; /* 8: CIUKI_SECURITY_PATH_PINS_BEGIN or _COMMIT */
    uint32_t count; /* 12: 0 in; out: the pins held */
};
/* fx-pointprint continuation 17: CIUKI_SECURITY_PRINT_CONSENT (call 101 operation 25). */
struct ciuki_security_print_consent {
    uint32_t version; /* 0: CIUKI_SECURITY_PRINT_CONSENT_VERSION */
    uint32_t size; /* 4: 192 */
    uint32_t action; /* 8: CIUKI_PRINT_CONSENT_GRANT, _REVOKE or _CHECK */
    uint32_t flags; /* 12: CHECK: CIUKI_PRINT_CONSENT_CONSUME; otherwise 0 */
    uint32_t ticket_lo; /* 16: REVOKE and CHECK in; GRANT out */
    uint32_t ticket_hi; /* 20: as ticket_lo */
    int32_t endpoint_fd; /* 24: CHECK: the broker's accepted link; otherwise 0 */
    uint32_t profile_bytes; /* 28: 0 in; CHECK out: the length of profile with its NUL */
    uint8_t manifest[32]; /* 32: the package manifest digest the consent covers */
    char target[128]; /* 64: the canonical \\server\queue, NUL-terminated */
    char profile[64]; /* 192: 0 in; CHECK out: the peer's committed profile path, NUL-terminated */
};
#pragma pack(pop)
_Static_assert(sizeof(struct ciuki_security_path_check) == 672, "path check ABI");
_Static_assert(sizeof(struct ciuki_security_path_pins) == 16, "path pins ABI");
_Static_assert(sizeof(struct ciuki_security_print_consent) == 256, "print consent ABI");

/* f2-39: diagnostic markers, no copied wire record. See execution-abi.md. */
#define CIUKI_LAUNCH_STATUS 0u
#define CIUKI_LAUNCH_BEGIN 1u
#define CIUKI_LAUNCH_CONFIGURE 2u
#define CIUKI_LAUNCH_DAMAGE 3u
#define CIUKI_LAUNCH_FRAME 4u

/* pack(4) is scoped and restores the includer's previous setting. */
#pragma pack(push, 4)

/* F2-41: read-only, fixed copied device inventory (device-manager.md). */
/* fx-aboutui: version 3 appends the processor's CPUID identity (signature, brand index, cache sizes) and the
 * build number (the commit count of the built source, 0 when unknown) after leases[]; every earlier offset is
 * unchanged. */
#define CIUKI_DEVICES_VERSION 3u
#define CIUKI_CPU_CACHE_NONE 0u      /* cpu_cache_source: the processor reported no cache size */
#define CIUKI_CPU_CACHE_LEAF2 1u     /* Intel CPUID function 2 descriptors (AP-485 table 3-7) */
#define CIUKI_CPU_CACHE_EXT 2u       /* extended functions 8000_0005h/8000_0006h (AMD pub. 20734) */
#define CIUKI_DEVICE_ACCELERATOR_ID 0x30010u
#define CIUKI_DEVICES_MAX 64u
#define CIUKI_DEVICE_RESOURCES 8u
#define CIUKI_DRIVERS_MAX 16u
#define CIUKI_LEASES_MAX 64u
#define CIUKI_DEVICES_TRUNCATED 1u
#define CIUKI_RESOURCE_UNKNOWN_SIZE 1u
#define CIUKI_DEVICE_SYSTEM 0u
#define CIUKI_DEVICE_DISPLAY 1u
#define CIUKI_DEVICE_KEYBOARD 2u
#define CIUKI_DEVICE_MOUSE 3u
#define CIUKI_DEVICE_DISK 4u
#define CIUKI_DEVICE_CDROM 5u
#define CIUKI_DEVICE_SOUND 6u
#define CIUKI_DEVICE_NETWORK 7u
#define CIUKI_DEVICE_PORT 8u
#define CIUKI_DEVICE_PCMCIA 9u      /* fx-cardbus: Windows 98's "PCMCIA socket" class (CardBus/PC Card controllers) */
#define CIUKI_DEVICE_CLASSES 10u
#define CIUKI_DEVICE_READY 0u
#define CIUKI_DEVICE_ABSENT 1u
#define CIUKI_DEVICE_QUARANTINED 2u
#define CIUKI_DEVICE_FIRMWARE_FIRST 3u
#define CIUKI_BUS_LEGACY 0u
#define CIUKI_BUS_PCI 1u
#define CIUKI_BUS_LOADER 2u
#define CIUKI_BUS_USB 3u
#define CIUKI_BUS_PCMCIA 4u         /* 16-bit PC Card: native bus=socket/function=CIS; NDIS rows carry the call-109 package key */
#define CIUKI_RESOURCE_IO 0u
#define CIUKI_RESOURCE_IRQ 1u
#define CIUKI_RESOURCE_DMA 2u
#define CIUKI_RESOURCE_MEMORY 3u
struct ciuki_device_resource {
    uint32_t type;
    uint32_t flags;
    uint64_t start;
    uint64_t end;
};
struct ciuki_device_record {
    uint32_t id;
    uint32_t class_id;
    uint32_t bus_type;
    uint32_t bus;
    uint32_t slot;
    uint32_t function;
    uint32_t vendor;
    uint32_t device;
    uint32_t sub_vendor;
    uint32_t sub_device;
    uint32_t pci_class;
    uint32_t subclass;
    uint32_t prog_if;
    uint32_t revision;
    uint32_t state;
    uint32_t activation_seq;
    uint32_t generation;
    uint32_t resource_count;
    uint32_t flags;
    char name[64];
    char driver[32];
    char reason[80];
    struct ciuki_device_resource resources[8];
    char driver_display_name[48];
    uint32_t accel_ready;
    uint32_t native_used;
    uint32_t cpu_ready;
};
struct ciuki_driver_record {
    char name[32];
    char build[32];
    char policy[64];
    uint32_t bound_devices;
    uint32_t state;
};
struct ciuki_device_lease {
    char owner[32];
    uint32_t type;
    uint32_t state;
    uint32_t generation;
    uint64_t start;
    uint64_t end;
};
struct ciuki_devices_info {
    uint32_t version;
    uint32_t size;
    uint32_t count;
    uint32_t flags;
    uint32_t generation;
    uint32_t driver_count;
    uint32_t lease_count;
    uint32_t boot_flags;
    uint32_t input_policy;
    uint32_t cpu_family;
    uint32_t cpu_model;
    uint32_t cpu_stepping;
    uint64_t uptime_ms;
    char cpu_vendor[16];
    char cpu_brand[64];
    char boot_options[128];
    struct ciuki_device_record devices[64];
    struct ciuki_driver_record drivers[16];
    struct ciuki_device_lease leases[64];
    uint32_t cpu_signature;
    uint32_t cpu_brand_index;
    uint32_t cpu_extended_max;
    uint32_t cpu_cache_source;
    uint32_t cpu_cache_l1d_kb;
    uint32_t cpu_cache_l1i_kb;
    uint32_t cpu_cache_l2_kb;
    uint32_t cpu_cache_l3_kb;
    uint32_t build_number;
};

/* fx-kmod K1 (KM13): the driver catalogue, a size-dispatched query of call
 * 76 beside ciuki_devices_info (which stays at version 3, offsets
 * unchanged). The caller sets version and size in the header of a
 * sizeof(struct ciuki_driver_catalog) buffer; the kernel fills it whole.
 * One row per built-in driver and one per provider of every module in the
 * kernel's manifest, in that order; more than CIUKI_DRIVER_CATALOG_MAX rows
 * set CIUKI_DRIVER_CATALOG_TRUNCATED. generation advances on every module
 * load, unload, refusal and control request completion. A later version
 * appends fields only. */
#define CIUKI_DRIVER_CATALOG_VERSION 1u
#define CIUKI_DRIVER_CATALOG_MAX 96u
#define CIUKI_DRIVER_KIND_BUILTIN 0u
#define CIUKI_DRIVER_KIND_MODULE 1u
#define CIUKI_DRIVER_LIVE 0u        /* built in, or a module loaded and bound */
#define CIUKI_DRIVER_AVAILABLE 1u   /* a module in the manifest, not loaded */
#define CIUKI_DRIVER_LOADED 2u      /* a module loaded with no binding (transient) */
#define CIUKI_DRIVER_FAILED 3u      /* the last load or unload was refused: see reason */
#define CIUKI_DRIVER_SKIPPED 4u     /* its device-keyed ASD record holds it off */
#define CIUKI_DRIVER_DEFUNCT 5u     /* KM10.8: memory kept until restart */
#define CIUKI_DRIVER_CATALOG_TRUNCATED 1u
struct ciuki_driver_entry {
    char name[32];        /* provider ID or built-in name */
    char build[32];       /* kernel build ID; a module adds "+" and its SHA-256 prefix */
    char policy[64];
    char file[16];        /* "SAVAGE.CKM"; empty for a built-in driver */
    char reason[48];      /* last refusal, e.g. "hash" or "busy_stream" */
    uint32_t kind;        /* CIUKI_DRIVER_KIND_* */
    uint32_t class_id;    /* CIUKI_DEVICE_* */
    uint32_t state;       /* CIUKI_DRIVER_* */
    uint32_t bound_devices;
    uint32_t loads;       /* this boot */
    uint32_t unloads;     /* this boot */
    uint32_t ro_bytes;
    uint32_t rw_bytes;
};
struct ciuki_driver_catalog {
    uint32_t version;
    uint32_t size;
    uint32_t count;
    uint32_t flags;       /* CIUKI_DRIVER_CATALOG_TRUNCATED */
    uint32_t generation;
    uint32_t reserved[3];
    struct ciuki_driver_entry entries[96];
};
_Static_assert(sizeof(struct ciuki_driver_entry) == 224, "driver entry ABI");
_Static_assert(sizeof(struct ciuki_driver_catalog) == 21536, "driver catalogue ABI");

/* fx-kmod K1 (KM13): the privileged driver control request, system call 106.
 * Administrators and SYSTEM only (as call 99 SETTING). The kernel owns a
 * request from submission to completion: it keeps no pointer into the
 * caller, a caller that exits leaves it to run, and the call returns
 * -EINPROGRESS (status QUEUED or RUNNING, request_id set) when wait_ms ends
 * first. Return values: 0 with status DONE (result, step and reason final),
 * or CANCELLED / EXPIRED for the QUERY and CANCEL actions; -EINPROGRESS;
 * -EBUSY (a conflicting request on the same target; request_id is the
 * running one); -EAGAIN (all eight request slots busy, nothing persisted);
 * -EPERM, -EINVAL, -ENOENT (unknown module or id), -ENODEV (device not
 * found), -EACCES (a listed device that stays with a boot-critical built-in
 * driver: system and disk-class records, the firmware display, keyboard and
 * mouse), -EALREADY (CANCEL_REQUEST once RUNNING). The record is copied out
 * on every return that carries a request. UNBIND_DEVICE persists
 * `disabled=1` for device_id before it queues, BIND_DEVICE persists
 * `disabled=0` and, when name holds a provider ID ("-" for none), the driver
 * override (KM10.2, "persist first"). fx-kmod K2: device_id is any device
 * the Device Manager query lists, on any bus. A device a module holds is
 * unbound (and, for BIND, selected again) at once; CIUKI_DEVICE_ACCELERATOR_ID
 * stands for every display binding; a device with a built-in driver
 * completes DONE with result -ENODEV and reason "not_bound": the setting
 * applies at the next start (Device Manager asks for a restart). */
#define CIUKI_DRIVER_CONTROL_VERSION 1u
#define CIUKI_DRIVER_UNLOAD_MODULE   1u
#define CIUKI_DRIVER_LOAD_MODULE     2u
#define CIUKI_DRIVER_UNBIND_DEVICE   3u
#define CIUKI_DRIVER_BIND_DEVICE     4u
#define CIUKI_DRIVER_QUERY_REQUEST   5u   /* read a request by request_id */
#define CIUKI_DRIVER_CANCEL_REQUEST  6u   /* only while QUEUED */
#define CIUKI_DRIVER_REQ_QUEUED      1u
#define CIUKI_DRIVER_REQ_RUNNING     2u
#define CIUKI_DRIVER_REQ_DONE        3u   /* result, step and reason are final */
#define CIUKI_DRIVER_REQ_CANCELLED   4u
#define CIUKI_DRIVER_REQ_EXPIRED     5u   /* the id is no longer held */
#define CIUKI_DRIVER_WAIT_MAX_MS 10000u
struct ciuki_driver_control {
    uint32_t version;
    uint32_t size;
    uint32_t action;       /* CIUKI_DRIVER_*_MODULE .. CIUKI_DRIVER_CANCEL_REQUEST */
    uint32_t device_id;    /* the Device Manager id, for the device actions */
    char name[16];         /* NAME.CKM for the module actions; provider ID for BIND_DEVICE */
    uint32_t wait_ms;      /* in: 0..CIUKI_DRIVER_WAIT_MAX_MS */
    uint32_t request_id;   /* in: QUERY and CANCEL; out: the request's id */
    uint32_t status;       /* out: CIUKI_DRIVER_REQ_* */
    int32_t result;        /* out: final when status is DONE */
    uint32_t step;         /* out: the KM10 step reached */
    char reason[48];       /* out: the KM10.8 reason */
};
_Static_assert(sizeof(struct ciuki_driver_control) == 100, "driver control ABI");

/* fx-ndis round 34: call 109, read-only non-PCI device and resource query.
 * Initialize version, size and index; total is the candidate count, index
 * >= total returns an empty row. Identity includes the enumerator instance;
 * resource ends are exclusive. Device Manager's compact row is in device,
 * and resources[] preserves the complete CM assignment beyond its eight
 * summary slots. No firmware access or device activation during a query. */
#define CIUKI_ISA_DEVICE_VERSION 1u
#define CIUKI_ISA_DEVICE_RESOURCES 24u
#define CIUKI_ISA_DEVICE_ALLOCATED 1u
#define CIUKI_ISA_DEVICE_RUNNING 2u
#define CIUKI_ISA_DEVICE_BASE 0x80000u
#define CIUKI_ISA_ORIGIN_PNP 1u
#define CIUKI_ISA_ORIGIN_ACPI 2u
#define CIUKI_ISA_ORIGIN_BIOS 3u
#define CIUKI_ISA_ORIGIN_ROOT 4u
#define CIUKI_ISA_ORIGIN_PCCARD 5u /* call 109 also enumerates installed NDIS PC Card functions */
struct ciuki_isa_device {
    uint32_t version;
    uint32_t size;
    uint32_t index;
    uint32_t total;
    uint32_t origin;
    uint32_t problem;
    uint32_t resource_count;
    uint32_t flags;
    char device_id[64];
    char instance[24];
    char hardware_ids[200];
    char compatible_ids[200];
    struct ciuki_device_record device;
    struct ciuki_device_resource resources[CIUKI_ISA_DEVICE_RESOURCES];
};
_Static_assert(sizeof(struct ciuki_isa_device)==1600,"ISA device query ABI");

/* Call 109 Resources interface. The old inventory record remains valid.
 * Supply the full eight-field package key from ciuki_isa_device.device.
 * STATE reads the editable current or saved assignment; CURRENT reads the live
 * hardware tuple; CONFIG selects a basic configuration;
 * VALUE enumerates one entry from cursor (next==0: end); SAVE records the
 * edited assignment, AUTOMATIC clears ForcedConfig. Writes require admin
 * rights, return RESTART, and take effect on the next boot. Resource types
 * follow Windows 98 CONFIGMG; flags are opaque attributes to copy unchanged
 * from CONFIG/VALUE when editing the tuple. */
#define CIUKI_ISA_RESOURCES_VERSION 1u
#define CIUKI_ISA_RES_STATE 1u
#define CIUKI_ISA_RES_CONFIG 2u
#define CIUKI_ISA_RES_VALUE 3u
#define CIUKI_ISA_RES_SAVE 4u
#define CIUKI_ISA_RES_AUTOMATIC 5u
/* Live hardware tuple, independent of a saved pending restart setting. */
#define CIUKI_ISA_RES_CURRENT 6u
#define CIUKI_ISA_RES_FORCED 1u
#define CIUKI_ISA_RES_RESTART 2u
#define CIUKI_ISA_RES_MEM 1u
#define CIUKI_ISA_RES_IO 2u
#define CIUKI_ISA_RES_DMA 3u
#define CIUKI_ISA_RES_IRQ 4u
struct ciuki_isa_resource_item {
    uint32_t type;
    uint32_t flags;
    uint32_t start;
    uint32_t length;
};
struct ciuki_isa_resources {
    uint32_t version;
    uint32_t size;
    uint32_t action;
    uint32_t index;
    uint32_t key[8];
    uint32_t config;
    uint32_t configs;
    uint32_t entry;
    uint32_t entries;
    uint32_t priority;
    uint32_t cursor;
    uint32_t next;
    uint32_t start;
    uint32_t length;
    uint32_t conflict;
    uint32_t flags;
    uint32_t count;
    uint32_t problem;
    struct ciuki_isa_resource_item item[CIUKI_ISA_DEVICE_RESOURCES];
};
_Static_assert(sizeof(struct ciuki_isa_resources)==484,"ISA resources ABI");

/* fx-ndis round 31 (lead decision 4; docs/design/ndis-user-host.md "Round
 * 31: NdisMRegisterDevice"): call 110, the stand-alone control device an
 * NDIS miniport or intermediate driver creates with NdisMRegisterDevice
 * (\DosDevices\X, reached as \\.\X), as the Windows I/O manager serves
 * CreateFile, DeviceIoControl and CloseHandle on it. Administrators and
 * SYSTEM only (EPERM). The caller sets version, size, operation and:
 *   OPEN: name (X, NUL-terminated, case-insensitive), access (the
 *     DesiredAccess, e.g. GENERIC_READ|GENERIC_WRITE) and share
 *     (FILE_SHARE_*); out: handle (process-local, nonzero) on success;
 *   IOCTL: handle, code (the CTL_CODE; its TransferType selects METHOD_
 *     BUFFERED, METHOD_IN_DIRECT, METHOD_OUT_DIRECT or METHOD_NEITHER, all
 *     four as Windows defines them), input/input_bytes and output/
 *     output_bytes (user addresses, each at most CIUKI_NDIS_DEVICE_BUFFER_MAX
 *     bytes); out: output_written (the bytes written to output);
 *   CLOSE: handle (IRP_MJ_CLEANUP then IRP_MJ_CLOSE; the handle goes even
 *     when the driver fails them).
 * Out for every operation: status (the NTSTATUS the driver returned, or the
 * IoStatusBlock's after a pending request) and information (IoStatus.
 * Information). Returns 0 when the request reached the driver (check
 * status), or -1 with errno: ENOENT no such name, EBADF a handle that is not
 * the caller's, EINVAL a malformed record, E2BIG a buffer over the maximum,
 * EFAULT, EBUSY, EIO (the driver's host failed or was quarantined; a
 * dispatch routine that does not return within CIUKI_NDIS_DEVICE_WAIT_MS
 * stops the host as a fault). A process's handles are closed when it exits.
 *
 * Version 2 (fx-ndis round 32; docs/design/ndis-user-host.md "Round 32:
 * pended control IRPs, cancellation, overlapped I/O"; version 1 records of
 * 120 bytes are still served, synchronously): a request the driver pended
 * (STATUS_PENDING) has no time bound; it completes when the driver completes
 * it. Each IRP the I/O manager sends is cancelled as Windows cancels it:
 * CLOSE sends IRP_MJ_CLEANUP (the driver completes the file object's queued
 * IRPs) and IRP_MJ_CLOSE once the file object's last IRP completed; when the
 * issuing thread or process ends its IRPs get IoCancelIrp (an IRP not
 * completed 5 minutes later is disassociated and logged), then its handles
 * close. New fields and operations:
 *   OPEN: flags CIUKI_NDIS_DEVICE_OVERLAPPED (FILE_FLAG_OVERLAPPED: the file
 *     object without FO_SYNCHRONOUS_IO);
 *   IOCTL on an overlapped handle: a request the driver pended returns
 *     status STATUS_PENDING (0x103) and request (nonzero); the caller
 *     collects it with WAIT. On a synchronous handle IOCTL waits (one
 *     request at a time per handle, as the file object lock serializes it);
 *   WAIT: request; blocks until it completes, then writes the output to the
 *     output buffer the IOCTL named (output/output_bytes are ignored) and
 *     returns status, information and output_written. ENOENT: no such
 *     request of the caller; EBUSY: another thread waits for it;
 *   CANCEL: IoCancelIrp of a request (request nonzero: CancelIoEx with its
 *     OVERLAPPED), of every request on handle (request 0: CancelIoEx(h, NULL)),
 *     or with flags CIUKI_NDIS_DEVICE_CANCEL_THREAD of the calling thread's
 *     requests on handle, waiting until they completed (CancelIo,
 *     NtCancelIoFile); status STATUS_NOT_FOUND (0xc0000225) when there was
 *     nothing to cancel;
 *   CANCEL_SYNC: IoCancelIrp of the synchronous request thread (a thread id
 *     of the caller's process) waits for (CancelSynchronousIo); status
 *     STATUS_NOT_FOUND when it waits for none.
 * EINTR: the calling thread is being torn down (its request continues as
 * the thread's exit cancels it). */
#define CIUKI_NDIS_DEVICE_VERSION 2u
#define CIUKI_NDIS_DEVICE_VERSION1 1u
#define CIUKI_NDIS_DEVICE_SIZE1 120u
#define CIUKI_NDIS_DEVICE_OPEN 1u
#define CIUKI_NDIS_DEVICE_IOCTL 2u
#define CIUKI_NDIS_DEVICE_CLOSE 3u
#define CIUKI_NDIS_DEVICE_WAIT 4u
#define CIUKI_NDIS_DEVICE_CANCEL 5u
#define CIUKI_NDIS_DEVICE_CANCEL_SYNC 6u
#define CIUKI_NDIS_DEVICE_OVERLAPPED 0x1u
#define CIUKI_NDIS_DEVICE_CANCEL_THREAD 0x2u
#define CIUKI_NDIS_DEVICE_NAME 64u
#define CIUKI_NDIS_DEVICE_BUFFER_MAX 65536u
#define CIUKI_NDIS_DEVICE_WAIT_MS 2000u
struct ciuki_ndis_device {
    uint32_t version;
    uint32_t size;
    uint32_t operation;          /* CIUKI_NDIS_DEVICE_OPEN / IOCTL / CLOSE / WAIT / CANCEL / CANCEL_SYNC */
    uint32_t handle;             /* out of OPEN; in for IOCTL and CLOSE */
    char name[64];               /* OPEN: the \\.\ name, NUL-terminated */
    uint32_t access;             /* OPEN: DesiredAccess */
    uint32_t share;              /* OPEN: ShareAccess (FILE_SHARE_*) */
    uint32_t code;               /* IOCTL: the I/O control code */
    uint32_t input;              /* IOCTL: user address of the input buffer */
    uint32_t input_bytes;
    uint32_t output;             /* IOCTL: user address of the output buffer */
    uint32_t output_bytes;
    uint32_t status;             /* out: NTSTATUS */
    uint32_t information;        /* out: IoStatus.Information */
    uint32_t output_written;     /* out: bytes written to output */
    uint32_t flags;              /* version 2: OPEN, CANCEL flags */
    uint32_t request;            /* version 2: out of a pended overlapped IOCTL; in for WAIT, CANCEL */
    uint32_t thread;             /* version 2: CANCEL_SYNC: the thread id whose request is cancelled */
    uint32_t reserved;           /* version 2: zero */
};
_Static_assert(sizeof(struct ciuki_ndis_device) == 136, "NDIS control device ABI");

/* fx-ndis round 27 (docs/design/ndis-user-host.md "Round 27"): the child
 * devices a WDM bus driver (an NDIS bus package, nvnetbus.sys) enumerated on
 * a PCI function, a size-dispatched read-only query of call 76 beside the
 * driver catalogue (no new call number; the highest call on main and on the
 * package line wt/beta-img53L is 106). The caller sets version, size and
 * the parent function (bus, slot, function); the kernel fills the rest.
 * flags: CIUKI_DEVICE_CHILDREN_BUS when a bus package's host exists for
 * the function, CIUKI_DEVICE_CHILDREN_RUNNING while its bus driver is
 * started and enumerated (children valid), problem the bus device's own
 * CM_PROB_* code (0 none). Each child: its IDs as IRP_MN_QUERY_ID returned
 * them (ASCII; hardware_ids/compatible_ids multi-sz, double NUL), the
 * device text (UTF-8 of DeviceTextDescription/LocationInformation), the
 * CM_PROB_* problem Windows would show (28 CM_PROB_FAILED_INSTALL while no
 * driver is installed for it), started, the PnP flags below, the
 * capabilities flags word and PNP_DEVICE_STATE, and the installed child
 * package bound to it (its INF name in UTF-8 and service; empty when
 * none). Returns 0 (count 0 when no bus host serves the function), or -1
 * with errno (EINVAL for a bad header). A later version appends fields. */
#define CIUKI_DEVICE_CHILDREN_VERSION 1u
#define CIUKI_DEVICE_CHILDREN_MAX 4u
#define CIUKI_DEVICE_CHILDREN_BUS 1u
#define CIUKI_DEVICE_CHILDREN_RUNNING 2u
#define CIUKI_BUS_CHILD_DRIVER 1u          /* a child package is installed and bound to it */
#define CIUKI_BUS_CHILD_HIDDEN 2u          /* PNP_DEVICE_DONT_DISPLAY_IN_UI */
#define CIUKI_BUS_CHILD_NOT_DISABLEABLE 4u /* PNP_DEVICE_NOT_DISABLEABLE */
#define CIUKI_BUS_CHILD_REMOVED 8u         /* the bus reported it gone */
/* fx-ndis round 32: a bus package's driver drives the devnode (a child bus,
 * set with CIUKI_BUS_CHILD_DRIVER): Device Manager lists it under System
 * devices, as its INF's System class, and its children below it. */
#define CIUKI_BUS_CHILD_BUS 16u
struct ciuki_bus_child {
    uint32_t index;
    uint32_t problem;
    uint32_t started;
    uint32_t flags;
    uint32_t capabilities;
    uint32_t device_state;
    char device_id[200];
    char instance_id[200];
    char hardware_ids[512];
    char compatible_ids[512];
    char description[128];
    char location[128];
    char driver_name[128];
    char service[32];
    char reason[48];
};
struct ciuki_device_children {
    uint32_t version;
    uint32_t size;
    uint32_t bus;
    uint32_t slot;
    uint32_t function;
    uint32_t count;
    uint32_t flags;
    uint32_t problem;
    char bus_name[128];
    char bus_service[32];
    char reason[80];
    struct ciuki_bus_child children[4];
};
_Static_assert(sizeof(struct ciuki_bus_child) == 1912, "bus child ABI");
_Static_assert(sizeof(struct ciuki_device_children) == 7920, "device children ABI");

/* fx-ndis round 30 (lead decision 5): the children interface v2, without
 * the four-child limit. The same size-dispatched query of call 76 (no new
 * call number; the highest call on main and on the package line remains
 * 106) returns the devnodes below a PCI function's bus driver a page at a
 * time: the caller sets version CIUKI_DEVICE_CHILDREN_PAGE_VERSION, size,
 * the function and first (the index of the first devnode wanted, in the
 * PnP manager's enumeration order, depth first); the kernel fills the
 * header as version 1 does, total (every devnode below the function),
 * count (at most CIUKI_DEVICE_CHILDREN_PAGE, from first) and for each
 * returned devnode its parent (the devnode index of the bus device that
 * reported it, CIUKI_BUS_CHILD_ROOT for the function's own bus driver) and
 * reported (how many children it reported itself in BusRelations: a child
 * that is a bus). Callers page with first += count until first >= total.
 * Version 1 stays answered (its first four devnodes). */
#define CIUKI_DEVICE_CHILDREN_PAGE_VERSION 2u
#define CIUKI_DEVICE_CHILDREN_PAGE 4u
#define CIUKI_BUS_CHILD_ROOT 0xffffffffu
struct ciuki_device_children_page {
    uint32_t version;
    uint32_t size;
    uint32_t bus;
    uint32_t slot;
    uint32_t function;
    uint32_t first;
    uint32_t total;
    uint32_t count;
    uint32_t flags;
    uint32_t problem;
    char bus_name[128];
    char bus_service[32];
    char reason[80];
    struct ciuki_bus_child children[4];
    uint32_t parent[4];
    uint32_t reported[4];
};
_Static_assert(sizeof(struct ciuki_device_children_page) == 7960, "device children page ABI");
/* fx-cardbus (docs/design/pccard-cardbus.md 8): call 107. QUERY fills
 * `info` (any caller); STOP asks the socket's card to stop as Windows 98's
 * PC Card "Stop" does (Linux pccardctl eject: the drivers are told to stop,
 * the socket is powered off and the card may then be removed); the caller
 * must be an administrator or the interactive user (EACCES otherwise).
 * STOP returns once the card is stopped (0), -ENODEV for an empty socket,
 * -EALREADY for a stopped one, -ETIMEDOUT after CIUKI_PCCARD_STOP_MS. */
#define CIUKI_PCCARD_VERSION 1u
#define CIUKI_PCCARD_QUERY 0u
#define CIUKI_PCCARD_STOP 1u
#define CIUKI_PCCARD_STOP_MS 5000u
#define CIUKI_PCCARD_SOCKETS 4u
#define CIUKI_PCCARD_FUNCTIONS 4u
/* socket flags */
#define CIUKI_PCCARD_PRESENT 0x0001u      /* a card is in the socket */
#define CIUKI_PCCARD_CARDBUS 0x0002u      /* it is a 32-bit CardBus card */
#define CIUKI_PCCARD_POWERED 0x0004u      /* the socket supplies Vcc */
#define CIUKI_PCCARD_STOPPED 0x0008u      /* stopped by the user; remove the card */
#define CIUKI_PCCARD_SUSPENDED 0x0010u
#define CIUKI_PCCARD_POLLED 0x0020u       /* no PCI interrupt: status polled once a second */
#define CIUKI_PCCARD_SURPRISE 0x0040u     /* the last card left without Stop */
#define CIUKI_PCCARD_UNSUPPORTED 0x0080u  /* the card could not be set up (voltage, resources) */
/* function flags */
#define CIUKI_PCCARD_FN_CONFIGURED 0x0001u /* its driver enabled the function */
#define CIUKI_PCCARD_FN_BOUND 0x0002u      /* a driver claimed it */
#define CIUKI_PCCARD_FN_CARDBUS 0x0004u    /* a PCI function behind the bridge */
#define CIUKI_PCCARD_FN_RESOURCE_FAILED 0x0008u /* discovered; resource assignment refused */
/* info flags (round 2) */
#define CIUKI_PCCARD_INFO_MEMORY_MANUAL 0x0001u /* Global Settings: Automatic selection off (pccard.cfg memory=) */
struct ciuki_pccard_function {
    uint32_t number;       /* 16-bit: the CIS function; CardBus: devfn (behind a bridge on the card: bus << 8 | devfn) */
    uint32_t flags;        /* CIUKI_PCCARD_FN_* */
    uint32_t manf_id;      /* 16-bit: CISTPL_MANFID manufacturer; CardBus: PCI vendor */
    uint32_t card_id;      /* 16-bit: CISTPL_MANFID card; CardBus: PCI device */
    uint32_t func_id;      /* 16-bit: CISTPL_FUNCID; CardBus: PCI class code (24 bits) */
    uint32_t irq;
    uint32_t io_start[2];
    uint32_t io_end[2];    /* inclusive; 0 with io_start 0: none */
    uint32_t mem_start[4];
    uint32_t mem_end[4];
    char product[64];      /* CISTPL_VERS_1 strings joined by a space */
    char driver[32];
};
struct ciuki_pccard_socket {
    uint32_t number;       /* Linux socket number (pcmcia_socket%u) */
    uint32_t flags;        /* CIUKI_PCCARD_* */
    uint32_t bus;          /* the controller's PCI address */
    uint32_t devfn;
    uint32_t vendor;
    uint32_t device;
    uint32_t sub_vendor;
    uint32_t sub_device;
    uint32_t irq;          /* the controller's PCI line, 0: polled */
    uint32_t vcc;          /* tenths of a volt */
    uint32_t vpp;
    uint32_t card_bus;     /* the CardBus bus number */
    uint32_t function_count;
    uint32_t insertions;   /* cards set up since boot */
    uint32_t surprises;    /* round 2: cards removed without Stop since boot (the tray's warning) */
    char controller[32];   /* Linux's bridge family: "TI12XX", "Ricoh", ... */
    struct ciuki_pccard_function functions[4];
};
struct ciuki_pccard_info {
    uint32_t version;
    uint32_t size;
    uint32_t generation;   /* changes with every insertion, removal and Stop */
    uint32_t socket_count;
    uint32_t flags;        /* CIUKI_PCCARD_INFO_* */
    struct ciuki_pccard_socket sockets[4];
    /* round 2: Windows 98's Global Settings "Card services shared memory":
     * with CIUKI_PCCARD_INFO_MEMORY_MANUAL the window pccard.cfg names (in
     * effect since boot), otherwise the window the sockets read the CIS
     * through (rsrc_nonstatic's choice), 0 and 0 before any card was read. */
    uint32_t memory_start;
    uint32_t memory_end;   /* inclusive */
};
struct ciuki_pccard_control {
    uint32_t version;
    uint32_t size;
    uint32_t operation;    /* CIUKI_PCCARD_QUERY or CIUKI_PCCARD_STOP */
    uint32_t socket;       /* STOP: the socket number */
    int32_t result;        /* out: 0 or -errno */
    uint32_t reserved;
    struct ciuki_pccard_info info;
};
_Static_assert(sizeof(struct ciuki_pccard_function) == 168, "PC Card function ABI");
_Static_assert(sizeof(struct ciuki_pccard_socket) == 764, "PC Card socket ABI");
_Static_assert(sizeof(struct ciuki_pccard_info) == 3084, "PC Card info ABI");
_Static_assert(sizeof(struct ciuki_pccard_control) == 3108, "PC Card control ABI");

/* fx-lowres: read-only call 76, exact size; header version/size on input.
 * Normal-zone watermarks and reclaim counters come from the memory ledger.
 * commit_available_pages is the commit headroom (RAM + published swap) plus
 * the swap pages the pagefile can still grow by on its disk (fx-commitwait).
 * interactive is true only for the caller owning the visible user console. */
#define CIUKI_RESOURCE_STATUS_VERSION 4u
struct ciuki_resource_status {
    uint32_t version;
    uint32_t size;
    int64_t commit_available_pages;
    uint32_t free_pages;
    uint32_t low_pages;
    uint32_t high_pages;
    uint32_t pressure;
    uint32_t reclaim_episodes;
    uint32_t reclaim_stalls;
    uint32_t fullscreen;
    uint32_t interactive;
};
_Static_assert(sizeof(struct ciuki_resource_status)==48, "resource status ABI");

/* f9-07: retained hardware identity, additive call 76 version 3. */
#define CIUKI_HARDWARE_VERSION 3u
struct ciuki_hardware_info {
    uint32_t version;
    uint32_t size;
    uint32_t memmap_source;
    uint32_t memmap_count;
    uint32_t cpuid_ecx;
    uint32_t cpuid_edx;
    uint32_t smbios_valid;
    uint64_t memory_bytes[6]; /* index 0 unknown, 1 usable, 2 reserved, 3 reclaim, 4 NVS, 5 bad */
    char vendor[48];
    char product[48];
    char bios_vendor[48];
    char bios_version[48];
    char bios_date[48];
    char build_id[64];
    uint32_t log_active;
    uint32_t log_position;
    uint32_t log_pending_bytes;
    uint32_t log_dropped;
    uint32_t log_ring_start;
    uint32_t log_limit;
    char log_pending[4096];
};

/* Read-only /dev/net carrier snapshot. IP configuration is reserved for lwIP.
 * Initialize version/size and zero reserved fields before NET_GET_STATE.
 * fx-idlework2: poll() on a /dev/net description reports POLLIN while it has
 * not read (NET_GET_STATE) the current adapter state: presence, driver, MAC,
 * link, running/quarantined/disabled state, reason or IPv4 address (the frame
 * counters are not a change). Windows 98: the NDIS status indication
 * (NdisMIndicateStatus media connect/disconnect) and the RNA connection
 * events behind the tray's network icon; before, the tray re-read every 2 s. */
#define CIUKI_NET_VERSION 1u
#define NET_GET_STATE 0x4301u
#define NET_QUERY_DRIVER_PACK 0x4302u
#define NET_PROVIDER_CONTROL 0x4303u
#define NET_GET_COUNTERS 0x4304u
/* RFC 2233/2863 interface counters; one adapter snapshot under its mutex.
 * Transmit backpressure is retriable and does not count as a discard. */
struct ciuki_net_counters {
    uint32_t version;
    uint32_t size;
    uint32_t index;
    uint32_t count;
    uint64_t rx_bytes;
    uint64_t tx_bytes;
    uint64_t rx_unicast;
    uint64_t tx_unicast;
    uint64_t rx_nonunicast;
    uint64_t tx_nonunicast;
    uint64_t rx_discards;
    uint64_t tx_discards;
    uint64_t rx_errors;
    uint64_t tx_errors;
    uint64_t rx_unknown;
};
/* fx-bc-nw3: one NetBIOS NCB (IBM NetBIOS 3.0 / nb30.h) on LANA 0, run by
 * the kernel's NetBIOS-over-TCP engine (RFC 1001/1002) as Windows 98
 * VNETBIOS over VNBT. The control blocks until the command completes;
 * netapi32 runs ASYNCH commands on a worker thread. The calling description
 * is the NetBIOS environment: its names, sessions and outstanding commands
 * end when it closes. buffer/length are the NCB buffer (receive commands
 * return the byte count in length); a chain send's second buffer is
 * buffer2/length2. tag is the caller's NCB address, the identity NCBCANCEL
 * names in cancel. Results: retcode, lsn, num, callname. */
#define NET_NETBIOS 0x4306u
#define CIUKI_NETBIOS_VERSION 1u
#define CIUKI_NETBIOS_RESOLVE 0x7eu /* private: H-node name to IPv4 list */
/* fx-bc-net7 (NW-6): LMHOSTS #PRE entries preloaded into the engine's shared
 * remote name cache, as Windows VNBT does at start and NBTSTAT -R repeats
 * ("purge and preload of the NBT Remote Cache Name Table"). buffer holds
 * length / sizeof(struct ciuki_netbios_preload) records (at most
 * CIUKI_NETBIOS_PRELOAD_MAX); the dynamic entries and the previous preload
 * are purged first, preloaded names never expire, num returns the count
 * loaded. Administrators and SYSTEM only (-EACCES otherwise). */
#define CIUKI_NETBIOS_PRELOAD 0x7du
#define CIUKI_NETBIOS_PRELOAD_MAX 32u
struct ciuki_netbios_preload {
    uint8_t name[16];
    uint32_t address;
    uint32_t group;
};
_Static_assert(sizeof(struct ciuki_netbios_preload) == 24, "NetBIOS preload record ABI");
#define CIUKI_NETBIOS_SESSION_PORT 139u
#define CIUKI_NETBIOS_RETARGET_PORT 7139u
struct ciuki_netbios_ncb {
    uint32_t version;
    uint32_t size;
    uint32_t buffer;
    uint32_t length;
    uint32_t buffer2;
    uint32_t length2;
    uint32_t tag;
    uint32_t cancel;
    uint8_t command;
    uint8_t retcode;
    uint8_t lsn;
    uint8_t num;
    uint8_t lana;
    uint8_t rto;
    uint8_t sto;
    uint8_t reserved;
    uint8_t callname[16];
    uint8_t name[16];
};
_Static_assert(sizeof(struct ciuki_netbios_ncb) == 72, "NetBIOS NCB control ABI");
/* Native MPR management: GET/SET bindings and provider password callbacks.
 * GET/SET is machine policy, password is a session operation. All strings
 * are bounded copied records. Old/new password fields are always erased. */
#define NET_PROVIDER_ADMIN 0x4305u
#define CIUKI_NETWORK_ADMIN_GET 0u
#define CIUKI_NETWORK_ADMIN_SET 1u
#define CIUKI_NETWORK_ADMIN_PASSWORD 2u
#define CIUKI_NETWORK_CLIENT 1u
#define CIUKI_NETWORK_TCPIP 2u
struct ciuki_network_admin {
    uint32_t version;
    uint32_t size;
    uint32_t operation;
    uint32_t generation;
    uint32_t installed;
    uint32_t bindings;
    char server[256];
    char user[128];
    char old_password[16];
    char password[16];
    uint32_t wins_mode; /* 0 DHCP, 1 explicit, 2 disabled */
    uint32_t wins[2];
    char scope[64];
};
/* fx-bc-nw6, Windows 98 Network > Configuration: version 2 (size of
 * ciuki_network_admin2) adds File and printer sharing bindings (bit i:
 * sharing over TCP/IP on adapter i), the Primary Network Logon, the Client
 * for Microsoft Networks logon options and domain (1-15 NetBIOS characters,
 * used as the account domain of connections naming a user but no domain
 * while LOGON_DOMAIN is set), and reports the NetBIOS node type in use
 * (1 b, 2 p, 4 m, 8 h). LOGON_RESTORE verifies every remembered connection
 * at logon; without it Quick logon connects on first use. Version 1
 * records keep the version 2 fields unchanged. */
#define CIUKI_NETWORK_ADMIN_VERSION2 2u
#define CIUKI_NETWORK_LOGON_WINDOWS 0u
#define CIUKI_NETWORK_LOGON_CLIENT 1u
#define CIUKI_NETWORK_LOGON_DOMAIN 1u
#define CIUKI_NETWORK_LOGON_RESTORE 2u
/* fx-netgaps: opt-in system policies; absent bits preserve local fallback
 * and asynchronous NETLOGON scripts. Persisted with the v2 client options. */
#define CIUKI_NETWORK_LOGON_REQUIRE 4u
#define CIUKI_NETWORK_LOGON_SYNC 8u
struct ciuki_network_admin2 {
    struct ciuki_network_admin head;
    uint32_t sharing_bindings;
    uint32_t primary_logon;
    uint32_t logon_flags;
    char logon_domain[16];
    uint32_t node_type;
};
_Static_assert(sizeof(struct ciuki_network_admin2) == 548, "network admin v2 ABI");
#define CIUKI_NETWORK_VERSION 1u
#define CIUKI_NETWORK_MAP 1u
#define CIUKI_NETWORK_DISCONNECT 2u
#define CIUKI_NETWORK_QUERY 3u
#define CIUKI_NETWORK_RECONNECT 4u
#define CIUKI_NETWORK_ENUM 5u
#define CIUKI_NETWORK_BROWSE 6u
#define CIUKI_NETWORK_PRINT 8u
/* fx-bc-nw3 Windows 98 password list (.PWL behaviour). MAP with
 * SAVE_PASSWORD keeps an accepted share password for the user; later
 * connections without a password use it. CACHE_* manage the list like MPR
 * WNetCachePassword/WNetGetCachedPassword/WNetRemoveCachedPassword/
 * WNetEnumCachedPasswords: target = resource, index = type byte (CACHE_ENUM:
 * the entry index, letter = type filter or 256 for any, reply type in
 * index). Type 6 entries are the redirector's: GET refuses them and ENUM
 * returns them without password. REMOVE with an empty target and type 256
 * clears the whole list. The list is unlocked at logon, wiped at logoff. */
#define CIUKI_NETWORK_SAVE_PASSWORD 16u
#define CIUKI_NETWORK_CACHE_SET 9u
#define CIUKI_NETWORK_CACHE_GET 10u
#define CIUKI_NETWORK_CACHE_REMOVE 11u
#define CIUKI_NETWORK_CACHE_ENUM 12u
/* fx-pointprint c22: flags bit of CACHE_SET. The entry is kept for this logon session only (never written to the stored password list, gone at logoff):
 * "Save this password in your password list" unchecked. Only valid with CACHE_SET. */
#define CIUKI_NETWORK_CACHE_SESSION 32u
/* fx-gap61 round 3 (NW-12): Windows 9x domain logon record. target holds "\\controller", a NUL, then this
 * computer's name (1-15 characters); user/domain/password are the caller's own credentials (as for MAP). The
 * kernel sets up a user session on \\controller\IPC$, makes RAP NetWkstaUserLogon (level 1) and disconnects;
 * nothing is kept. On success target is \\controller\NETLOGON\<script> (empty without a logon script) and index
 * the account privilege (0 guest, 1 user, 2 administrator, 0xFFFFFFFF when the controller validated the session
 * but does not answer NetWkstaUserLogon); a refused password or account is EACCES. */
#define CIUKI_NETWORK_DOMAIN_LOGON 13u
/* fx-pointprint continuation 16: server security level for the Windows 98 "Enter Network Password" prompt. target
 * holds an exact \\server\share, letter/flags/index/user/domain/password are zero; the kernel only negotiates with the
 * server (no credential is sent, nothing is kept) and returns index 1 for a user-level server (user name and password)
 * or 0 for a share-level server (password only). EOPNOTSUPP when no provider answers. */
#define CIUKI_NETWORK_SECURITY 14u
#define CIUKI_NETWORK_CACHE_SHARE 6u
#define CIUKI_NETWORK_CACHE_ANY 256u
#define CIUKI_NETWORK_REMEMBER 1u
#define CIUKI_NETWORK_FORCE 4u
/* Session is derived from the retained caller, never supplied by userspace.
 * Query returns target/user/domain and clears password. No password is saved.
 * MAP with CIUKI_NETWORK_PRINT and letter 0 connects \\server\printer as a
 * device-less printer (Windows 98 RESOURCETYPE_PRINT); writing to that UNC
 * root then prints, and QUERY/ENUM report the flag. */
struct ciuki_network_mapping {
    uint32_t version;
    uint32_t size;
    uint32_t operation;
    uint32_t flags;
    uint32_t letter;
    uint32_t index;
    uint32_t connected;
    char target[1040];
    char user[128];
    char domain[128];
    char password[128];
};
/* Fixed inert Point and Print discovery. Caller supplies version/size, kind
 * and an exact \\server\queue; all output fields must be zero. The kernel
 * uses only this live subject's server credentials, on a private IPC$ lease.
 * No token, password, arbitrary RPC, installation or executable is returned.
 * MODEL_ONLY has only model/environment; FILES has a bounded Win9x file set.
 * Download source authorization and installation consent remain separate. */
#define NET_PRINT_DISCOVER 0x4309u
#define CIUKI_PRINT_DISCOVERY_VERSION 1u
#define CIUKI_PRINT_DISCOVERY_NT 1u
#define CIUKI_PRINT_DISCOVERY_WIN98 2u
#define CIUKI_PRINT_DISCOVERY_FILES 1u
#define CIUKI_PRINT_DISCOVERY_MODEL_ONLY 2u
struct ciuki_print_discovery {
    uint32_t version;
    uint32_t size;
    uint32_t kind;
    uint32_t result;
    char target[512];
    uint32_t timeout_ms; /* 0: default 20000, otherwise 1..20000 */
    uint32_t revision;
    char model[128];
    char environment[32];
    char source[512];
    char driver[64];
    char data[64];
    char config[64];
    char help[64];
    char monitor[64];
    char datatype[32];
    uint32_t count;
    char files[128][64];
};
/* Read-only driver-source operations through /dev/net. OPEN returns an
 * ordinary O_RDONLY/CLOEXEC file descriptor, owned by this process; close(2)
 * releases only its private connection. SNAPSHOT queries its held FID, never
 * a path stat. READ is a positioned read under timeout_ms (1..20000 ms).
 * fd/path/offset/bytes are input only for the corresponding operation:
 * OPEN: path only; SNAPSHOT: fd only; READ: fd, offset and bytes (1..32768).
 * Every other field must be zero. Outputs are fd (OPEN), file_bytes,
 * last_write (opaque consistency token), attributes (OPEN/SNAPSHOT), or bytes
 * and data (READ). No installation authority or signature status is returned.
 * The source path is an exact print$/win40/0 or PRINTER$ root and basename.
 * Descriptor and current request must retain the same live uid/session. */
#define NET_PRINT_SOURCE 0x430au
#define CIUKI_PRINT_SOURCE_VERSION 1u
#define CIUKI_PRINT_SOURCE_OPEN 1u
#define CIUKI_PRINT_SOURCE_SNAPSHOT 2u
#define CIUKI_PRINT_SOURCE_READ 3u
struct ciuki_print_source {
    uint32_t version;
    uint32_t size;
    uint32_t operation;
    int32_t fd;
    uint32_t timeout_ms;
    uint32_t bytes;
    uint64_t offset;
    uint64_t file_bytes;
    uint64_t last_write;
    uint32_t attributes;
    uint32_t reserved;
    char path[576];
    uint8_t data[32768];
};
/* ACCOUNT prepares only after local authentication, on its worker. LOGON
 * binds that attempt to the verified new session before launching programs.
 * Queries/reads/finish/prompt are confined to the caller's own live session.
 * Secrets are input-only, never returned, persisted or placed in diagnostics.
 * PREPARE returns validation state even on network failure; REQUIRE refuses
 * the local outcome in ACCOUNT. BIND consumes one pending attempt. READ is
 * bounded script data from the validating controller, never a client path.
 * FINISH releases script bytes and the synchronous activation fence. */
#define NET_LOGON_CONTROL 0x4308u
#define CIUKI_NETWORK_LOGON_PREPARE 1u
#define CIUKI_NETWORK_LOGON_BIND 2u
#define CIUKI_NETWORK_LOGON_QUERY 3u
#define CIUKI_NETWORK_LOGON_READ 4u
#define CIUKI_NETWORK_LOGON_FINISH 5u
#define CIUKI_NETWORK_LOGON_CANCEL 6u
#define CIUKI_NETWORK_LOGON_PROMPT 7u
/* fx-pointprint c23: the per-session key store. ACCOUNT (the only caller, before the session exists, like PREPARE: uid, attempt_lo/hi, session 0) hands
 * the kernel the 32-byte key it derived from the logon password in data[0..31] with length 32. The key lives in the logon record, is bound to the session
 * by BIND and wiped with the record at logoff or CANCEL; the kernel encrypts and authenticates the user's stored password list (PWL<uid>.PWL) with it and
 * never returns it. */
#define CIUKI_NETWORK_LOGON_KEY 8u
#define CIUKI_NETWORK_LOGON_KEY_BYTES 32u
/* fx-pointprint c24/c25: re-key the stored password list when the user changes their own account password (Windows 98 "Change Windows Password": the old
 * password opens the list, the new one seals it). ACCOUNT only; uid names the user (session 0); data[0..31] is the key of the old password and data[32..63] the
 * key of the new one, length 64. The re-key is journalled in three phases chosen by `flags`, so that a crash between the password commit and the re-seal never
 * leaves the list unreadable: PREPARE (before the new verifier is written) seals a copy of the list under the new key into a journal file and changes nothing
 * else; COMMIT (after the verifier is committed) moves the live sessions of the user and the list to the new key and retires the journal; ABANDON (the change
 * failed) removes the journal. At the next logon the key of the current password selects the list or, after a crash between the two, the journal. An
 * administrator's reset has no old password and sends none (the list becomes unreadable, as after a reset in Windows 98). `flags` 0 or any other value is EINVAL. */
#define CIUKI_NETWORK_LOGON_REKEY 9u
#define CIUKI_NETWORK_REKEY_PREPARE 1u
#define CIUKI_NETWORK_REKEY_COMMIT 2u
#define CIUKI_NETWORK_REKEY_ABANDON 3u
#define CIUKI_NETWORK_LOGON_NONE 0u
#define CIUKI_NETWORK_LOGON_VALIDATED 1u
#define CIUKI_NETWORK_LOGON_PASSWORD 2u
#define CIUKI_NETWORK_LOGON_UNAVAILABLE 3u
#define CIUKI_NETWORK_LOGON_SCRIPT_MAX 65536u
struct ciuki_network_logon {
    uint32_t version;
    uint32_t size;
    uint32_t operation;
    uint32_t uid;
    uint32_t session;
    uint32_t attempt_lo;
    uint32_t attempt_hi;
    uint32_t flags;
    uint32_t state;
    int32_t error;
    uint32_t offset;
    uint32_t length;
    uint32_t total;
    char controller[256];
    char user[128];
    char password[512];
    char script[260];
    uint8_t data[1024];
};
#define CIUKI_DRIVER_PACK_VERSION 1u
/* Read-only compiled qualification and retained-host observation. No enable
 * authority: boot admission always rechecks the exact installed manifest. */
struct ciuki_driver_pack_query {
    uint32_t version;
    uint32_t size;
    uint32_t bus;
    uint32_t slot;
    uint32_t function;
    uint32_t vendor;
    uint32_t device;
    uint32_t sub_vendor;
    uint32_t sub_device;
    uint32_t revision;
    uint8_t binary_hash[32];
    uint8_t package_seal[32];
    uint32_t qualified;
    uint32_t busy;
    uint32_t reserved[2];
};
/* fx-ndis round 33 (lead decision 7): a query naming the all-zero device asks
 * about a network component package by its driver image (binary_hash):
 * qualified 1, busy 1 while a component is loading or leaving an NDIS host,
 * or CIUKI_DRIVER_PACK_BUSY_RESTART when that package waits for the restart
 * Windows asks for (its image could not load because an earlier image of the
 * same name is still held by device objects, or it was removed while its
 * image stays held): Device Manager's code 14, CM_PROB_NEED_RESTART. */
#define CIUKI_DRIVER_PACK_BUSY_RESTART 2u
#define CIUKI_NET_LINK_UNKNOWN 0u
#define CIUKI_NET_LINK_DOWN 1u
#define CIUKI_NET_LINK_UP 2u
#define CIUKI_NET_STOPPED 0u
#define CIUKI_NET_RUNNING 1u
#define CIUKI_NET_QUARANTINED 2u
struct ciuki_net_state {
    uint32_t version;
    uint32_t size;
    uint32_t present;
    char driver[16];
    uint8_t mac[6];
    uint8_t reserved0[2];
    uint32_t link;
    uint32_t state;
    char reason[24];
    uint32_t reserved1;
    uint64_t rx_frames;
    uint64_t tx_frames;
    uint32_t address_configured;
    uint8_t ipv4[4];
};
_Static_assert(sizeof(struct ciuki_net_state) == 96, "network state ABI");

/* Syscall 90: ebx=operation, ecx=pointer, edx=sizeof(record), others zero.
 * All operations require the supervisor-delegated network capability. IPv4
 * words are in network byte order. Speed 0 / duplex 0 select auto negotiation;
 * forced modes require speed 10 or 100 and duplex 1 (half) or 2 (full).
 * GET enumerates index [0,count); mutations require the returned generation.
 * SET persists the complete validated config.
 * DHCP renew/release are transient. No user pointers occur in these records. */
#define CIUKI_NETCTL_VERSION 1u
#define CIUKI_NETCTL_GET 0u
#define CIUKI_NETCTL_SET 1u
#define CIUKI_NETCTL_RENEW 2u
#define CIUKI_NETCTL_RELEASE 3u
/* Call 90, distinct copied record. CONNECT queues work; GET never dials.
 * A link belongs to its verified interactive UID/session, not its caller PID.
 * Secrets are input-only and cleared in every returned record.
 * Two independent slots: the serial slot (modem, null-modem cable, Direct
 * Cable Connection) and the tunnel slot, selected on every operation by
 * CIUKI_DUN_VPN (Microsoft VPN Adapter, PPTP; phone holds the server host
 * name or dotted IPv4 address, port/baud are ignored). CABLE_GUEST and
 * CABLE_HOST are the Direct Cable Connection roles on a null-modem COM
 * cable: the Windows "CLIENT"/"CLIENTSERVER" exchange, then PPP with the
 * host assigning 169.254.55.2 to the guest (host 169.254.55.1); the host
 * password is optional (password field), no default route or DNS change. */
#define CIUKI_DUN_VERSION 1u
#define CIUKI_DUN_GET 16u
#define CIUKI_DUN_CONNECT 17u
#define CIUKI_DUN_DISCONNECT 18u
#define CIUKI_DUN_OFFLINE 0u
#define CIUKI_DUN_DIALING 1u
#define CIUKI_DUN_NEGOTIATING 2u
#define CIUKI_DUN_CONNECTED 3u
#define CIUKI_DUN_FAILED 4u
#define CIUKI_DUN_ENCRYPTED_PASSWORD 1u
#define CIUKI_DUN_ENCRYPT_DATA 2u
#define CIUKI_DUN_DEFAULT_ROUTE 4u
#define CIUKI_DUN_DIRECT 8u
#define CIUKI_DUN_VPN 16u
#define CIUKI_DUN_CABLE_GUEST 32u
#define CIUKI_DUN_CABLE_HOST 64u
/* fx-bc-nw5: Dial-Up Server on the serial slot (Windows 98 Dial-Up
 * Networking > Connections > Dial-Up Server, "Allow caller access"). The
 * kernel initialises the modem for manual answer, answers a RING with ATA,
 * runs the PPP server (169.254.55.1, the caller gets 169.254.55.2) with the
 * optional share-level password (any caller user name; ENCRYPTED_PASSWORD
 * refuses PAP, "Require encrypted password"), and after each call hangs up
 * (DTR drop) and monitors the line again until DISCONNECT. While no caller
 * is connected the state stays DIALING ("Monitoring"). Administrators only.
 * DISCONNECT with CIUKI_DUN_CALLER ends the current call only ("Disconnect
 * User") and keeps the server answering.
 * fx-pppqual round 2: for the two PPP server roles (ANSWER, CABLE_HOST) the
 * user field is the computer name (0-15 characters 0x21-0x7e, empty: the
 * default CIUKIOS) sent as the Name of the CHAP/MS-CHAP Challenge; the
 * Dial-Up Server reports DIALING (monitoring) as soon as a call leaves the
 * PPP Network phase (Terminate-Request, Disconnect User). */
#define CIUKI_DUN_ANSWER 128u
#define CIUKI_DUN_CALLER 256u
/* fx-gap61 NW-11: "Enable software compression" of the Windows 98 Server Types
 * dialog and of the Dial-Up Server: MPPC (RFC 2118) is offered and accepted in
 * CCP option 18 (C bit) alone or together with MPPE; one 8192-byte history per
 * direction, CCP Reset-Request/Ack resynchronisation. Valid on dial-up, the
 * Dial-Up Server and the VPN adapter; refused on a null-modem cable (CABLE_*). */
#define CIUKI_DUN_COMPRESS 512u
/* fx-gap61 NW-11: "Enable software compression" of the Windows 98 Server Types
 * dialog and of the Dial-Up Server: MPPC (RFC 2118) is offered and accepted in
 * CCP option 18 (C bit) alone or together with MPPE; one 8192-byte history per
 * direction, CCP Reset-Request/Ack resynchronisation. Valid on dial-up, the
 * Dial-Up Server and the VPN adapter; refused on a null-modem cable (CABLE_*). */
#define CIUKI_DUN_COMPRESS 512u
struct ciuki_dialup {
    uint32_t version;
    uint32_t size;
    uint32_t generation;
    uint32_t state;
    uint32_t port;
    uint32_t baud;
    uint32_t flags;
    uint32_t idle_seconds;
    uint32_t address;
    uint32_t peer;
    uint32_t dns[2];
    int32_t error;
    uint32_t received;
    uint32_t transmitted;
    char phone[64];
    char user[128];
    char password[128];
};
#define CIUKI_NET_MEDIA_AUTO 1u
#define CIUKI_NET_MEDIA_10 2u
#define CIUKI_NET_MEDIA_100 4u
/* Windows 9x Frame_Type values; SNAP extends its Ethernet-only table. */
#define CIUKI_IPX_FRAME_RAW 0u
#define CIUKI_IPX_FRAME_LLC 1u
#define CIUKI_IPX_FRAME_II 2u
#define CIUKI_IPX_FRAME_SNAP 3u
#define CIUKI_IPX_FRAME_AUTO 4u
struct ciuki_net_config {
    uint32_t enabled;
    uint32_t dhcp;
    uint32_t speed;
    uint32_t duplex;
    uint32_t address;
    uint32_t mask;
    uint32_t gateway;
    uint32_t dns[3];
    char hostname[64];
    char domain[128];
};
struct ciuki_net_control {
    uint32_t version;
    uint32_t size;
    uint32_t index;
    uint32_t count;
    struct ciuki_net_config config;
    char name[8];
    char driver[16];
    uint8_t mac[6];
    uint8_t reserved0[2];
    uint32_t pci_vendor;
    uint32_t pci_device;
    uint32_t irq;
    uint32_t io_base;
    uint32_t mmio_base;
    uint32_t link;
    uint32_t state;
    uint32_t media_caps;
    uint32_t speed;
    uint32_t duplex;
    uint32_t address;
    uint32_t mask;
    uint32_t gateway;
    uint32_t dns[3];
    uint32_t lease_seconds;
    uint32_t lease_remaining;
    uint64_t rx_packets;
    uint64_t tx_packets;
    uint64_t rx_errors;
    uint64_t tx_errors;
    uint32_t generation;
    uint32_t ipx_frame_type; /* observation; writes use SYSTEM SETTING */
    uint32_t reserved[2];
};
_Static_assert(sizeof(struct ciuki_net_config) == 232, "network configuration ABI");
_Static_assert(sizeof(struct ciuki_net_control) == 400, "network control ABI");

/* f9-04b: DEVCTL on a retained FAT file/directory description. Setup mode
 * and setup_capability are mandatory. INDEX_NONE queries metadata only.
 * Continuations must echo mount_generation and chain_generation. A changed
 * mount/chain returns EAGAIN; EOF is ENOENT. cluster_index is zero-based
 * within the file. lba is the absolute backing-disk LBA in 512-byte sectors,
 * including the partition offset, suitable for whole-disk raw reads;
 * cluster_sectors counts 512-byte sectors. Metadata-only queries set lba=0.
 * ATTRIB preserves the directory/volume bits and never changes file data. */
#define CIUKI_SETUP_FAT_VERSION 1u
#define CIUKI_SETUP_FAT_QUERY 0x53540001u
#define CIUKI_SETUP_FAT_ATTRIB 0x53540002u
#define CIUKI_SETUP_CLOCK_SET 0x53540003u
#define CIUKI_SETUP_NET_QUERY 0x53540004u
/* fx-isoalias: same record/version. CREATE on a FAT parent: name is one
 * child component, alias an optional basis-compatible source hint, attributes
 * ARCHIVE or DIR. EEXIST never changes the existing entry. VERIFY_ALIAS on
 * the installed object: legal basis, directory uniqueness and same identity.
 * Both require the boot-only SYSTEM Setup authority, like QUERY/ATTRIB. */
#define CIUKI_SETUP_FAT_CREATE 0x53540008u
#define CIUKI_SETUP_FAT_VERIFY_ALIAS 0x53540009u
#define CIUKI_SETUP_INDEX_NONE 0xffffffffu
struct ciuki_setup_fat {
    uint32_t version;
    uint32_t size;
    uint32_t mount_generation;
    uint32_t attributes;
    uint32_t cluster_index;
    uint32_t cluster_sectors;
    uint64_t file_size;
    uint64_t chain_generation;
    uint64_t lba;
    char name[260];
    char alias[40];
};
/* SET is authorized by the same capability; seconds is UTC, offset is east
 * of UTC. rtc_local is 0/1. The persistent convention is written by the
 * shared configuration writer before this call. */
struct ciuki_setup_clock {
    uint32_t version;
    uint32_t size;
    int64_t seconds;
    int32_t offset_minutes;
    uint32_t rtc_local;
};
/* Read-only physical identities for f2-100 NETWORK.INI, at most two NICs. */
struct ciuki_setup_net_identity {
    uint32_t vendor;
    uint32_t device;
    uint8_t mac[6];
    uint8_t reserved[2];
};
struct ciuki_setup_net {
    uint32_t version;
    uint32_t size;
    uint32_t count;
    uint32_t reserved;
    struct ciuki_setup_net_identity identity[2];
};

/* G1: system time zone and clock, syscall 97 (CIUKI_SYS_TIME): EBX=record,
 * ECX=exact size; 0 or -errno. GET is open to every process and returns the
 * live state. SET_ZONE, SET_LOCAL, SET_UTC and ACKNOWLEDGE need the time
 * authority (desktop and Control Panel, delegated like the network one):
 * EPERM otherwise. The kernel keeps UTC; the RTC holds local time when
 * RTC_LOCAL (the Windows convention) and is rewritten at every change of
 * zone, clock or daylight-saving period. offset_minutes are east of UTC.
 * rule is a POSIX TZ string (ciuki/tzrule.h); zone an IANA identifier. */
#define CIUKI_TIME_VERSION 1u
#define CIUKI_TIME_GET 0u
#define CIUKI_TIME_SET_ZONE 1u
#define CIUKI_TIME_SET_LOCAL 2u
#define CIUKI_TIME_SET_UTC 3u
#define CIUKI_TIME_ACKNOWLEDGE 4u
#define CIUKI_TIME_AUTO_DST 1u
#define CIUKI_TIME_RTC_LOCAL 2u
#define CIUKI_TIME_DAYLIGHT 4u
#define CIUKI_TIME_ADJUSTED 8u
#define CIUKI_TIME_AUTHORITY 16u
/* Query only: no configured RTC convention; Setup may interpret the source
 * wall calendar in its selected local zone. Explicit UTC never sets this. */
#define CIUKI_TIME_RTC_UNSET 32u
#define CIUKI_TIME_ZONE_MAX 48u
#define CIUKI_TIME_RULE_MAX 64u
#define CIUKI_TIME_NAME_MAX 16u
struct ciuki_time_zone {
    uint32_t version;
    uint32_t size;
    uint32_t operation;
    uint32_t flags;
    int64_t utc_seconds;
    int64_t local_seconds;
    uint32_t milliseconds;
    int32_t offset_minutes;
    int32_t standard_minutes;
    int32_t daylight_minutes;
    int32_t rtc_bias_minutes;
    uint32_t generation;
    int64_t next_change;
    char zone[48];
    char rule[64];
    char standard_name[16];
    char daylight_name[16];
};
_Static_assert(sizeof(struct ciuki_time_zone) == 208, "time zone ABI");


/* fx-sntp: syscall 97 also accepts this size, version 1. GET is public;
 * SET and UPDATE require an administrator. SET queues persistence; PENDING
 * clears when it completes. next_poll_ms is a monotonic deadline. */
#define CIUKI_SNTP_VERSION 1u
#define CIUKI_SNTP_GET 0u
#define CIUKI_SNTP_SET 1u
#define CIUKI_SNTP_UPDATE 2u
#define CIUKI_SNTP_ENABLED 1u
#define CIUKI_SNTP_AUTHORITY 2u
#define CIUKI_SNTP_NETWORK 4u
#define CIUKI_SNTP_PENDING 8u
#define CIUKI_SNTP_IDLE 0u
#define CIUKI_SNTP_WAITING 1u
#define CIUKI_SNTP_SLEW 2u
#define CIUKI_SNTP_STEP 3u
#define CIUKI_SNTP_KOD 4u
#define CIUKI_SNTP_TIMEOUT 5u
#define CIUKI_SNTP_INVALID 6u
#define CIUKI_SNTP_DNS 7u
#define CIUKI_SNTP_IO 8u
#define CIUKI_SNTP_SERVER_MAX 128u
struct ciuki_sntp {
    uint32_t version;
    uint32_t size;
    uint32_t operation;
    uint32_t flags;
    uint32_t result;
    int32_t error;
    int64_t offset_ms;
    int64_t last_utc;
    uint64_t next_poll_ms;
    char server[128];
};
_Static_assert(sizeof(struct ciuki_sntp) == 176, "SNTP ABI");


/* /dev/media: v2 adds per-drive types; v1 remains accepted at its old size.
 * removable_mask includes ejectable USB and optical media; type[] distinguishes them.
 * fx-emptydrive: a CD-ROM drive owns its letter from boot; type[] reports
 * CIUKI_MEDIA_OPTICAL there with or without a disc, removable_mask has the
 * bit (and generation[] the medium) only while a disc is mounted.
 * fx-usbstick round 2: a USB card reader without a card reports
 * CIUKI_MEDIA_USB at its letter without its removable_mask bit, generation[]
 * the reader's; MEDIA_SAFE_REMOVE of that generation ejects the reader.
 * A removal names a generation and ejects the physical USB device or CD. */
#define CIUKI_MEDIA_VERSION 2u
#define CIUKI_MEDIA_VERSION_1 1u
#define CIUKI_MEDIA_NONE 0u
#define CIUKI_MEDIA_USB 1u
#define CIUKI_MEDIA_OPTICAL 2u
/* Retained successful USB removal: absent from removable_mask, same generation. */
#define CIUKI_MEDIA_SAFE_REMOVED 3u
/* USB transport quarantined; absent from removable_mask, retained drive letter. */
#define CIUKI_MEDIA_USB_QUARANTINED 4u
#define MEDIA_GET_STATE 0x4d01u
#define MEDIA_IMAGE_MOUNT 0x4d27u
#define MEDIA_IMAGE_LIST 0x4d28u
#define CIUKI_MEDIA_IMAGE_VERSION 1u
#define CIUKI_MEDIA_IMAGE_PATH 1024u
/* MOUNT: absolute source path; returns drive/generation/label. LIST: drive
 * is the first letter to search, returns the next visible image or ENOENT.
 * Eject uses MEDIA_SAFE_REMOVE and its generation, as a physical CD does. */
struct ciuki_media_image {
    uint32_t version;
    uint32_t size;
    uint32_t drive;
    uint32_t generation;
    uint32_t sectors;
    char label[36];
    char path[CIUKI_MEDIA_IMAGE_PATH];
};
_Static_assert(sizeof(struct ciuki_media_image)==1080, "optical image ABI");
#define MEDIA_SAFE_REMOVE 0x4d02u
#define MEDIA_GET_BLOCKERS 0x4d04u
struct ciuki_media_program {
    uint32_t pid;
    char name[32];
};
struct ciuki_media_blockers {
    uint32_t version;
    uint32_t size;
    uint32_t drive;
    uint32_t generation;
    uint32_t count;
    struct ciuki_media_program programs[64];
};
_Static_assert(sizeof(struct ciuki_media_blockers)==2324, "media blockers ABI");
struct ciuki_media_state_v1 {
    uint32_t version;
    uint32_t size;
    uint32_t removable_mask;
    uint32_t reserved;
    uint32_t generation[26];
};
/* Mounted filesystem identity: input version/size/drive; other fields zero.
 * Returns ENOENT for an absent/stale mount. Does no device I/O. */
#define MEDIA_GET_FILESYSTEM 0x4d26u
struct ciuki_media_filesystem {
    uint32_t version;
    uint32_t size;
    uint32_t drive;
    uint32_t generation;
    char name[16];
};
_Static_assert(sizeof(struct ciuki_media_filesystem) == 32, "media filesystem ABI");
/* F2-51: independent per-letter arrival metadata; safe-removal ABI is unchanged.
 * fx-ntfsbeta round 2: the record is 224 bytes; size 96
 * (CIUKI_MEDIA_VOLUME_V1_SIZE, the record up to reserved) is still accepted
 * and answered in its first 96 bytes, devctl bytes equal to size. With size
 * 224, long_label is the whole label (UTF-8 with its NUL, up to 96 bytes
 * for an NTFS label of 32 UTF-16 units); label[] keeps the whole characters
 * that fit in 32 bytes. long_label must be zero on input. */
#define MEDIA_GET_VOLUME 0x4d03u
#define CIUKI_MEDIA_REMOVABLE 1u /* ciuki_media_volume.flags: removable FAT volume */
#define CIUKI_MEDIA_VOLUME_V1_SIZE 96u
#define CIUKI_MEDIA_LABEL_TEXT 128u /* bytes of a long_label field: any whole label and its NUL */
struct ciuki_media_volume {
    uint32_t version;
    uint32_t size;
    uint32_t drive;
    uint32_t flags;
    uint32_t generation;
    char id[40];                 /* stable filesystem identity; empty if unavailable */
    char label[33];
    uint8_t reserved[3];
    char long_label[128];        /* fx-ntfsbeta round 2 (size 224): the whole label, UTF-8 with NUL */
};
_Static_assert(sizeof(struct ciuki_media_volume) == 224, "media volume ABI");
_Static_assert(__builtin_offsetof(struct ciuki_media_volume, long_label) == CIUKI_MEDIA_VOLUME_V1_SIZE, "media volume v1 prefix");
/* fx-21b: usb_unrecognized (formerly reserved; zero on input) counts the USB
 * devices quarantined at enumeration since boot. The desktop shows "USB
 * Device Not Recognized" once for every increase. */
struct ciuki_media_state {
    uint32_t version;
    uint32_t size;
    uint32_t removable_mask;
    uint32_t usb_unrecognized;
    uint32_t generation[26];
    uint32_t type[26];
};
struct ciuki_media_remove {
    uint32_t version;
    uint32_t size;
    uint32_t drive;
    uint32_t generation;
};

/* fx-17b: floppy drives A:/B: report type CIUKI_MEDIA_FLOPPY whenever the
 * controller found the drive; removable_mask has the bit only while a
 * diskette is mounted. MEDIA_FLOPPY_LOAD (request: ciuki_media_remove with
 * generation 0) reads the diskette in the drive (Retry); ENXIO: no disk.
 * fx-usbstick round 2: also on a USB card reader's empty letter (drive
 * 3..25): the kernel polls the reader for a card; ENXIO: no card, ENODEV:
 * not a floppy or card-reader letter. */
#define CIUKI_MEDIA_FLOPPY 4u
#define MEDIA_FLOPPY_LOAD 0x4d05u
/* fx-17b: volume space for Properties. free_clusters is exact unless
 * CIUKI_MEDIA_SPACE_COUNTING: the free count is still being computed in the
 * background (FAT32 FSInfo unknown) and free_clusters is its upper bound. */
#define MEDIA_GET_SPACE 0x4d06u
/* Read-only mount diagnostics; slot enumeration also includes refused volumes.
 * Unused slots return ENOENT. Input: version, size, slot; other fields zero. */
/* Copied live pager state; does no file I/O. No pagefile contents exposed. */
#define MEDIA_GET_PAGER 0x4d25u
#define CIUKI_PAGER_STATUS_VERSION 1u
#define CIUKI_PAGER_OFF 0u
#define CIUKI_PAGER_ACTIVE 1u
#define CIUKI_PAGER_QUIESCED 2u
#define CIUKI_PAGER_FAILED 3u
struct ciuki_pager_status {
    uint32_t version;
    uint32_t size;
    uint32_t state;
    uint32_t drive; /* 0..25 or 26 when no backing file is bound */
    uint32_t capacity_pages;
    uint32_t used_pages;
    uint32_t free_pages;
    uint32_t reserved_pages;
    uint32_t min_kib;
    uint32_t max_kib;
    int32_t error;
};
/* NTFS mount status per slot (see the read-only mount diagnostics note
 * above). error is the mount's: 0 mounted, negative refused; reason is
 * English text for a refusal. fx-ntfsbeta: the record is 192 bytes; size
 * 152 (CIUKI_NTFS_STATUS_V1_SIZE, the record up to reason) is still
 * accepted and answered as before, devctl bytes equal to size. With size
 * 192 the answer adds drive (0..25 while mounted, 26 otherwise), flags
 * (CIUKI_NTFS_STATUS_*) and code, the stable reason identifier
 * ("ntfs_dirty", "ntfs_hibernated", ...) of a refusal or of a volume
 * mounted read-only, with reason then also set for a read-only mount
 * (empty for a read-write one, and in Setup, where every volume is
 * read-only by design). A removable volume has disk 0xffffffff. */
#define MEDIA_GET_NTFS_STATUS 0x4d22u
#define CIUKI_MEDIA_NTFS_SLOTS 8u
#define CIUKI_NTFS_STATUS_V1_SIZE 152u
#define CIUKI_NTFS_STATUS_MOUNTED 1u
#define CIUKI_NTFS_STATUS_WRITABLE 2u
#define CIUKI_NTFS_STATUS_REMOVABLE 4u
#define CIUKI_NTFS_STATUS_NOT_NTFS 8u /* the slot holds another filesystem (exFAT) */
struct ciuki_ntfs_status {
    uint32_t version;
    uint32_t size;
    uint32_t slot;
    uint32_t disk;
    uint32_t partition;
    int32_t error;
    char reason[128];
    uint32_t drive;             /* fx-ntfsbeta (size 192) */
    uint32_t flags;             /* fx-ntfsbeta (size 192) */
    char code[32];              /* fx-ntfsbeta (size 192): reason identifier with NUL */
};
_Static_assert(sizeof(struct ciuki_ntfs_status)==192, "NTFS status ABI");
_Static_assert(__builtin_offsetof(struct ciuki_ntfs_status, drive) == CIUKI_NTFS_STATUS_V1_SIZE, "NTFS status v1 prefix");
#define CIUKI_MEDIA_SPACE_COUNTING 1u
struct ciuki_media_space {
    uint32_t version;
    uint32_t size;
    uint32_t drive;
    uint32_t flags;
    uint32_t cluster_bytes;
    uint32_t total_clusters;
    uint32_t free_clusters;
    uint32_t reserved;
};
/* G6: volume label of a mounted FAT drive (C: included). GET fills label
 * (no padding, "" when none) and flags; SET writes the root-directory
 * volume-ID entry and the boot sector BS_VolLab (FAT spec 1.03, pp. 9-12, 25;
 * Win32 SetVolumeLabel). Label: at most 11 bytes of printable ASCII, stored
 * upper case; * ? . , ; : / \ | + = < > [ ] " refused with EINVAL; "" removes
 * the label. EROFS on a read-only, write-protected or optical medium;
 * ENOENT without a mounted FAT volume. serial must be zero on input. */
/* Appended after MEDIA_CD_POSITION=0x4d17; existing values stay fixed. */
/* fx-ntfsbeta round 2: NTFS volumes too. The record is 160 bytes; size 32
 * (CIUKI_MEDIA_LABEL_V1_SIZE, the record up to serial) is still accepted and
 * answered in its first 32 bytes, devctl bytes equal to size. With size 160,
 * GET also returns long_label (the whole label, UTF-8 with its NUL); label[]
 * keeps the whole characters that fit in 11 bytes. SET takes its label from
 * long_label when flags has CIUKI_MEDIA_LABEL_LONG (size 160 only; a NUL
 * within long_label), from label[] otherwise; the other input flags must be
 * zero. An NTFS label ($VOLUME_NAME of $Volume) is UTF-8, case kept, at
 * most CIUKI_MEDIA_LABEL_NTFS_MAX UTF-16 units (a character above U+FFFF
 * counts two: Microsoft's LABEL reference and SetVolumeLabel, "up to 32
 * characters"), without control characters; "" leaves no label; EINVAL
 * otherwise. A FAT volume keeps the FAT rules above whichever field
 * carries the label. GET answers for every mounted volume; SET answers
 * EROFS on a read-only mount and on a filesystem whose label CiukiOS does
 * not write (exFAT, CDFS), flags then has CIUKI_MEDIA_LABEL_READ_ONLY. */
#define MEDIA_GET_LABEL 0x4d18u
#define MEDIA_SET_LABEL 0x4d19u
#define CIUKI_MEDIA_LABEL_READ_ONLY 1u
#define CIUKI_MEDIA_LABEL_LONG 2u       /* SET flags: the label is long_label (record size 160) */
#define CIUKI_MEDIA_LABEL_MAX 11u
#define CIUKI_MEDIA_LABEL_NTFS_MAX 32u  /* UTF-16 units of an NTFS label */
#define CIUKI_MEDIA_LABEL_V1_SIZE 32u
struct ciuki_media_label {
    uint32_t version;
    uint32_t size;
    uint32_t drive;
    uint32_t flags;
    char label[12];
    uint32_t serial; /* fx-sshdisk (was reserved): zero on input; GET returns BS_VolID (VOL's serial number, 0 none) */
    char long_label[128]; /* fx-ntfsbeta round 2 (size 160): UTF-8 label with NUL */
};
_Static_assert(sizeof(struct ciuki_media_label) == 160, "media label ABI");
_Static_assert(__builtin_offsetof(struct ciuki_media_label, long_label) == CIUKI_MEDIA_LABEL_V1_SIZE, "media label v1 prefix");
/* G29/G29c: mounted FAT or retained unformatted removable media; generation is the physical medium's
 * MEDIA_GET_STATE generation. GET fills filesystem (12/16/32), sectors,
 * cluster_bytes, supported_filesystems and label. FORMAT accepts family,
 * flags and label; the other output fields are ignored and recomputed.
 * Full (flags=0) scans sectors, Quick recreates metadata without a scan.
 * Both destroy files. reserved must be zero; fixed/busy/stale media refuse.
 * Partitioned volumes retain their FAT family; no system files are copied.
 * fx-usbstick round 4: exFAT. GET also answers for a mounted exFAT or NTFS
 * USB volume. filesystem is a FAT width (12/16/32) or CIUKI_FORMAT_FS_EXFAT;
 * supported_filesystems has the bit CIUKI_FORMAT_EXFAT for USB media (never
 * A:/B:), and GET proposes exFAT for blank media over 32 GiB (Windows'
 * default). An exFAT label is UTF-8, case kept, without control
 * characters or " * / : < > ? \ |; a FAT label keeps the FAT rules. A
 * partitioned volume also keeps the FAT family of its partition's MBR type,
 * and is offered exFAT; the partition table is never changed.
 * fx-usbstick round 5: the record is 104 bytes; size 52
 * (CIUKI_MEDIA_FORMAT_V1_SIZE, the record up to reserved) is still accepted
 * and answered in its first 52 bytes, devctl bytes equal to size. With size
 * 104, GET and FORMAT also return total_sectors (the capacity in 512-byte
 * units; sectors then saturates at 0xffffffff) and long_label (the whole
 * label, UTF-8 with its NUL); label[] keeps the whole characters that fit
 * in 11 bytes. FORMAT takes its label from long_label when flags has
 * CIUKI_FORMAT_LONG_LABEL (size 104 only; a NUL within long_label), from
 * label[] otherwise. An exFAT label is at most 11 UTF-16 units (Microsoft
 * exFAT specification 7.3.3: a character above U+FFFF counts two), so up
 * to 33 UTF-8 bytes in long_label and 11 in label[]. exFAT is offered for
 * USB volumes of 7 MB to 256 TiB (Microsoft's exFAT cluster-size table);
 * a volume over 0xffffffff units answers only the size-104 record
 * (EOPNOTSUPP with size 52), and FAT is never offered there. */
#define MEDIA_GET_FORMAT 0x4d1au
#define MEDIA_FORMAT 0x4d1bu
#define CIUKI_FORMAT_QUICK 1u
#define CIUKI_FORMAT_FAT12 1u
#define CIUKI_FORMAT_FAT16 2u
#define CIUKI_FORMAT_FAT32 4u
#define CIUKI_FORMAT_EXFAT 8u       /* supported_filesystems bit */
#define CIUKI_FORMAT_FS_EXFAT 64u   /* filesystem value (not a FAT width) */
/* G29c: query-only flag for a retained medium without a mounted FAT. */
#define CIUKI_FORMAT_UNFORMATTED 2u
#define CIUKI_FORMAT_LOW_LEVEL 4u /* floppy only; FORMAT TRACK, then FAT surface check */
#define CIUKI_FORMAT_LONG_LABEL 8u /* FORMAT flags: the label is long_label (record size 104) */
#define CIUKI_MEDIA_FORMAT_V1_SIZE 52u
#define MEDIA_FLOPPY_READ 0x4d1cu
#define MEDIA_FLOPPY_WRITE 0x4d1du
#define CIUKI_FLOPPY_COMPARE 1u
/* Entire diskette snapshot; bytes=sectors*512, <=2880 KiB. Kernel takes
 * exclusive ownership for each call. WRITE requires an exact capacity match,
 * and flushes and reads back every sector. buffer is a copied user address.
 * WRITE with CIUKI_FLOPPY_COMPARE places an equally sized original snapshot
 * after the replacement image. Under exclusive ownership the kernel compares
 * every original byte before writing; a mismatch returns EAGAIN unchanged. */
struct ciuki_floppy_image {
    uint32_t version;
    uint32_t size;
    uint32_t drive;
    uint32_t generation;
    uint32_t sectors;
    uint32_t buffer;
    uint32_t flags;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_floppy_image) == 32, "floppy image ABI");
struct ciuki_media_format {
    uint32_t version;
    uint32_t size;
    uint32_t drive;
    uint32_t generation;
    uint32_t filesystem;
    uint32_t flags;
    uint32_t sectors;
    uint32_t cluster_bytes;
    uint32_t supported_filesystems;
    char label[12];
    uint32_t reserved;
    char long_label[44];        /* fx-usbstick round 5 (size 104): UTF-8 label with NUL */
    uint64_t total_sectors;     /* fx-usbstick round 5 (size 104): capacity, 512-byte units */
};
_Static_assert(sizeof(struct ciuki_media_format) == 104, "media format ABI");
_Static_assert(__builtin_offsetof(struct ciuki_media_format, long_label) == CIUKI_MEDIA_FORMAT_V1_SIZE, "media format v1 prefix");
/* fx-bc fm2: copied status and cooperative cancel for removable formatting.
 * CANCEL needs Format's authority. Generation identifies the physical medium.
 * Progress is per phase; error is a positive errno. COMMITTING cannot cancel. */
#define MEDIA_GET_FORMAT_STATUS 0x4d23u
#define MEDIA_CANCEL_FORMAT 0x4d24u
#define CIUKI_FORMAT_IDLE 0u
#define CIUKI_FORMAT_RUNNING 1u
#define CIUKI_FORMAT_COMMITTING 2u
#define CIUKI_FORMAT_DONE 3u
#define CIUKI_FORMAT_CANCELLED 4u
#define CIUKI_FORMAT_FAILED 5u
#define CIUKI_FORMAT_CANCEL_REQUESTED 6u
#define CIUKI_FORMAT_PHASE_NONE 0u
#define CIUKI_FORMAT_PHASE_TRACKS 1u
#define CIUKI_FORMAT_PHASE_SCAN 2u
#define CIUKI_FORMAT_PHASE_METADATA 3u
#define CIUKI_FORMAT_PHASE_COMMIT 4u
struct ciuki_media_format_status {
    uint32_t version;
    uint32_t size;
    uint32_t drive;
    uint32_t generation;
    uint32_t state;
    uint32_t phase;
    uint64_t completed;
    uint64_t total;
    uint32_t error;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_media_format_status) == 48, "media format status ABI");
/* G29b: bounded defragmentation, one whole-file publication per STEP.
 * Sequence changes by another writer return EAGAIN; analyze and restart.
 * Map cells aggregate bits over ceil(clusters/128) ranges, never exact
 * per-cluster squares. Pause/Stop simply stop issuing STEP requests. */
#define MEDIA_DEFRAG_ANALYZE 0x4d20u
#define MEDIA_DEFRAG_STEP 0x4d21u
#define CIUKI_DEFRAG_CHECK 1u
#define CIUKI_DEFRAG_STARTUP 2u
#define CIUKI_DEFRAG_CELLS 128u
#define CIUKI_DEFRAG_FREE 1u
#define CIUKI_DEFRAG_USED 2u
#define CIUKI_DEFRAG_FRAGMENTED 4u
#define CIUKI_DEFRAG_DIRECTORY 8u
#define CIUKI_DEFRAG_BAD 16u
struct ciuki_media_defrag {
    uint32_t version;
    uint32_t size;
    uint32_t drive;
    uint32_t generation;
    uint64_t sequence;
    uint32_t flags;
    uint32_t ordinal;
    uint32_t files;
    uint32_t fragmented;
    uint32_t clusters;
    uint32_t free_clusters;
    uint32_t moved;
    uint32_t finished;
    uint32_t placement; /* next physical cluster in the startup pass; initially 2 */
    uint32_t profiled; /* files placed from observed image-read patterns */
    uint8_t map[CIUKI_DEFRAG_CELLS];
};
_Static_assert(sizeof(struct ciuki_media_defrag) == 192, "media defrag ABI");
#define MEDIA_GET_CONVERT 0x4d1eu
#define MEDIA_CONVERT 0x4d1fu
#define CIUKI_CONVERT_NEXT_BOOT 1u
struct ciuki_media_convert {
    uint32_t version;
    uint32_t size;
    uint32_t drive;
    uint32_t generation;
    uint32_t cluster_bytes;
    uint32_t filesystem;
    uint32_t sectors;
    uint32_t reserved; /* CIUKI_CONVERT_NEXT_BOOT: explicit deferred consent/status */
};
_Static_assert(sizeof(struct ciuki_media_convert) == 32, "media convert ABI");
_Static_assert(sizeof(struct ciuki_media_space) == 32, "media space ABI");
_Static_assert(sizeof(struct ciuki_media_state_v1) == 120, "media state v1 ABI");
_Static_assert(sizeof(struct ciuki_media_state) == 224, "media state ABI");
_Static_assert(sizeof(struct ciuki_media_remove) == 16, "media removal ABI");

/* f5-12B2: CD audio on /dev/media, addressed by optical slot (an audio-only
 * disc has no drive letter). Every request carries version 1 and its own
 * size; a request that names a generation is refused with EAGAIN when the
 * drive's media_generation differs (re-read MEDIA_CD_STATE/TOC first).
 * Errors: ENODEV no optical drive in the slot; ENXIO no medium (sense 2/3A);
 * EINVAL range or data track (never sent to the drive); EIO one failed
 * packet (never retried by the kernel); EBUSY door open refused while the
 * disc is playing or has open mounted handles; EOPNOTSUPP missing capability. */
#define CIUKI_MEDIA_CD_VERSION 1u
#define MEDIA_CD_STATE 0x4d10u
#define MEDIA_CD_INFO 0x4d11u
#define MEDIA_CD_TOC 0x4d12u
#define MEDIA_CD_READ_AUDIO 0x4d13u
#define MEDIA_CD_TRAY 0x4d14u
#define MEDIA_CD_PLAY 0x4d15u
#define MEDIA_CD_PAUSE 0x4d16u
#define MEDIA_CD_POSITION 0x4d17u
#define CIUKI_CD_SECTOR_BYTES 2352u     /* IEC 60908 CD-DA sector: 588 stereo S16LE frames */
#define CIUKI_CD_FRAMES_PER_SECOND 75u
#define CIUKI_CD_READ_MAX_SECTORS 27u   /* 63,504 bytes, inside the 64 KiB ATAPI packet limit */
#define CIUKI_CD_TRACKS_MAX 99u
/* MEDIA_CD_STATE.state */
#define CIUKI_CD_NO_MEDIUM 0u
#define CIUKI_CD_NOT_READY 1u
#define CIUKI_CD_READY 2u
/* MEDIA_CD_INFO.capabilities (MODE SENSE(10) page 2Ah, MMC-3 6.3.11 / SFF-8020i 10.8.6.4) */
#define CIUKI_CD_CAP_AUDIO_PLAY 1u      /* byte 4 bit 0: analog Audio Play */
#define CIUKI_CD_CAP_CDDA_READ 2u       /* byte 5 bit 0: CD-DA Commands Supported (READ CD) */
#define CIUKI_CD_CAP_CDDA_ACCURATE 4u   /* byte 5 bit 1: CD-DA Stream is Accurate */
#define CIUKI_CD_CAP_EJECT 8u           /* byte 6 bit 3: eject through START STOP UNIT LoEj */
#define CIUKI_CD_CAP_SEPARATE_VOLUME 16u /* byte 7 bit 0 */
#define CIUKI_CD_CAP_REPORTED 32u       /* page 2Ah was read; without it the bits are unknown */
#define CIUKI_CD_CAP_PACKET_DMA 64u     /* live driver: block READ(10)/READ CD can use DMA, independent of page 2Ah */
/* MEDIA_CD_POSITION.audio_status (READ SUB-CHANNEL header, MMC-3 Table 219) */
#define CIUKI_CD_AUDIO_INVALID 0x00u
#define CIUKI_CD_AUDIO_PLAYING 0x11u
#define CIUKI_CD_AUDIO_PAUSED 0x12u
#define CIUKI_CD_AUDIO_COMPLETED 0x13u
#define CIUKI_CD_AUDIO_ERROR 0x14u
#define CIUKI_CD_AUDIO_NONE 0x15u
/* MEDIA_CD_TRAY.action */
#define CIUKI_CD_TRAY_OPEN 1u
#define CIUKI_CD_TRAY_CLOSE 2u
/* MEDIA_CD_PAUSE.action (analog path): PAUSE/RESUME 4Bh with Resume = 0 or 1,
 * and STOP PLAY/SCAN 4Eh (MMC-3 5.10, 5.37). */
#define CIUKI_CD_ACTION_PAUSE 0u
#define CIUKI_CD_ACTION_RESUME 1u
#define CIUKI_CD_ACTION_STOP 2u
struct ciuki_media_cd_state {
    uint32_t version;
    uint32_t size;
    uint32_t slot;
    uint32_t present;        /* 1: an ATAPI drive is bound to this slot */
    uint32_t state;          /* CIUKI_CD_* readiness of the medium */
    uint32_t generation;     /* drive media_generation */
    uint32_t audio_ready;    /* 1: first track audio: ready for CD audio, never mounted */
    uint32_t mounted;        /* 1: a data session is mounted as a drive letter */
    uint32_t drive;          /* letter index when mounted, else 26 */
    /* fx-endsave (formerly reserved[0..1]): fault is 1 while the drive is
     * quarantined after a device or transport error (a timed-out or failed
     * packet stops its ATA channel); the disc is then unreadable but was not
     * ejected. letter is the drive letter the drive owns from its first
     * service pass (fx-emptydrive), mounted or not; 26 before it has one. */
    uint32_t fault;
    uint32_t letter;
    uint32_t reserved[1];
};
struct ciuki_media_cd_info {
    uint32_t version;
    uint32_t size;
    uint32_t slot;
    uint32_t generation;
    uint32_t capabilities;   /* CIUKI_CD_CAP_* */
    uint32_t volume_levels;  /* page 2Ah bytes 10-11 */
    uint32_t packet_bytes;   /* 12 or 16 */
    uint32_t max_read_sectors; /* CIUKI_CD_READ_MAX_SECTORS */
    char model[41];
    uint8_t reserved[3];
};
struct ciuki_media_cd_track {
    uint8_t number;
    uint8_t control;
    uint8_t adr;
    uint8_t reserved;
    uint32_t start_lba;
};
struct ciuki_media_cd_toc {
    uint32_t version;
    uint32_t size;
    uint32_t slot;
    uint32_t generation;
    uint32_t first;
    uint32_t last;    /* track numbers, 1..99 */
    uint32_t count;          /* descriptors filled, excluding the lead-out */
    uint32_t leadout_lba;
    struct ciuki_media_cd_track tracks[CIUKI_CD_TRACKS_MAX];
};
struct ciuki_media_cd_read {
    uint32_t version;
    uint32_t size;
    uint32_t slot;
    uint32_t generation;
    uint32_t lba;
    uint32_t sectors;   /* 1..CIUKI_CD_READ_MAX_SECTORS, inside one audio track */
    uint32_t buffer;         /* user address of sectors * 2352 bytes */
    uint32_t done;           /* bytes copied out */
};
struct ciuki_media_cd_tray {
    uint32_t version;
    uint32_t size;
    uint32_t slot;
    uint32_t generation;
    uint32_t action;
};
struct ciuki_media_cd_play {
    uint32_t version;
    uint32_t size;
    uint32_t slot;
    uint32_t generation;
    uint32_t start_lba;
    uint32_t end_lba; /* analog PLAY AUDIO MSF 47h; [start, end) inside audio tracks */
};
struct ciuki_media_cd_pause {
    uint32_t version;
    uint32_t size;
    uint32_t slot;
    uint32_t generation;
    uint32_t action;         /* CIUKI_CD_ACTION_* */
    uint32_t reserved;
};
struct ciuki_media_cd_position {
    uint32_t version;
    uint32_t size;
    uint32_t slot;
    uint32_t generation;
    uint32_t audio_status;   /* CIUKI_CD_AUDIO_* */
    uint32_t track;
    uint32_t index;
    uint32_t absolute_lba;
    uint32_t relative_lba;
    uint32_t reserved[3];
};
_Static_assert(sizeof(struct ciuki_media_cd_state) == 48, "media cd state ABI");
_Static_assert(sizeof(struct ciuki_media_cd_info) == 76, "media cd info ABI");
_Static_assert(sizeof(struct ciuki_media_cd_toc) == 32 + 8 * 99, "media cd toc ABI");
_Static_assert(sizeof(struct ciuki_media_cd_read) == 32, "media cd read ABI");
_Static_assert(sizeof(struct ciuki_media_cd_tray) == 20, "media cd tray ABI");
_Static_assert(sizeof(struct ciuki_media_cd_play) == 24, "media cd play ABI");
_Static_assert(sizeof(struct ciuki_media_cd_pause) == 24, "media cd pause ABI");
_Static_assert(sizeof(struct ciuki_media_cd_position) == 48, "media cd position ABI");
/* fx-safedisc: SCSI/MMC pass-through to the optical drive of a slot, for the
 * Win32 ASPI layer (WNASPI32.DLL; Windows 98 Resource Kit chapter 10: "32-bit
 * drivers to support Windows-based ASPI clients"). One packet per call,
 * never retried, always by PIO, sent to the drive whatever its medium state
 * (TEST UNIT READY must report "no medium" itself). Only the read-only
 * commands of atapi_passthrough_allowed reach the drive: device-to-host data
 * or none; START STOP UNIT only as a plain spin-up (byte 4 = 01h); no eject,
 * tray lock or analog audio transport (MEDIA_CD_TRAY, MEDIA_CD_PLAY and
 * MEDIA_CD_PAUSE own those). A command is sent while the drive plays CD
 * audio, as Windows 98 sends it: if the drive ends the play for it, the play
 * ends (MMC-3 5.11 leaves that to the drive). Same caller rule as
 * MEDIA_CD_READ_AUDIO (session or system process). No per-process channel
 * budget: one command holds the channel for as long as the drive takes (up
 * to its medium deadline), and requests other tasks queued for the channel
 * meanwhile run before the caller's next command.
 * In: version, size, slot, cdb_length 1..16 (bytes after the drive's packet
 * length, 12 or 16, must be zero), cdb, buffer and buffer_bytes (at most
 * CIUKI_CD_SCSI_MAX_BYTES; 0 for a command without data), reserved zero.
 * Out (the call returns 0): status CIUKI_CD_SCSI_GOOD with done bytes
 * placed in the buffer and overrun bytes the drive sent beyond buffer_bytes
 * (read and discarded: a data overrun, not an error), or
 * CIUKI_CD_SCSI_CHECK_CONDITION with the drive's fixed-format sense in
 * sense[0..sense_bytes) and done and overrun 0; generation is the drive's
 * media generation after the command.
 * Errors: ENODEV no drive in the slot; EPERM a command outside the list;
 * E2BIG a command whose own transfer exceeds CIUKI_CD_SCSI_MAX_BYTES (the
 * Maximum Transfer Length WNASPI32's host adapter inquiry declares); EINVAL a
 * malformed record; EFAULT a bad buffer; ENOMEM no bounce memory; EIO a
 * transport failure (timeout, quarantined channel, a drive that sends more
 * than the command's own transfer length).
 * fx-safedisc round 4 (lead decision, Windows XP SPTI): a caller that
 * security_storage_admin admits (the Administrators group, or SYSTEM without
 * a session) sends any command, as Windows XP lets administrators send any
 * command through IOCTL_SCSI_PASS_THROUGH: eject and load, stop, tray lock,
 * the analog audio transport (the kernel's play record follows PLAY AUDIO and
 * STOP PLAY/SCAN), writes, MODE SELECT, vendor commands. direction says the
 * data phase; for a command outside the read-only list the bound is the
 * caller's buffer (data-in beyond it is drained up to CIUKI_CD_SCSI_MAX_BYTES
 * and reported as overrun; a drive that wants more data-out than buffer_bytes,
 * or moves data the other way, is EIO) and the deadline is the drive's
 * medium deadline. Every other caller keeps the read-only list and
 * DATA_IN; a DATA_OUT record from it fails EPERM.
 * fx-safedisc round 5: an administrator's DATA_OUT record with buffer_bytes
 * 0 is a command without data, as Windows XP SPTI sends a pass-through
 * request whose DataTransferLength is 0 with no data-transfer flag whatever
 * its DataIn. timeout_seconds is SPTI's TimeOutValue (seconds the command
 * may run; Microsoft: "Do not set this value to 0"): for an administrator
 * the command's deadline is timeout_seconds when that is longer than the
 * kernel's own deadline for the command (the medium deadline outside the
 * read-only list), never shorter; 0 keeps the kernel's deadline. Every other
 * caller keeps the kernel's deadline. Above CIUKI_CD_SCSI_TIMEOUT_MAX (30
 * hours, the pass-through limit of ReactOS's SPTI library) the record is
 * EINVAL. While the command runs it owns the drive's IDE channel. */
/* XP class-driver PREVENT/ALLOW count per physical optical device.
 * Record: ciuki_media_cd_tray, generation 0 or the current generation,
 * action 0 = unlock (zero count is ignored), 1 = lock.
 * Session/system caller, no administrator requirement for class requests.
 * A failed drive command leaves the count unchanged. Not an SPTI request. */
#define MEDIA_CD_REMOVAL 0x4d2au
/* XP optical class commands, independent of arbitrary ASPI/SPTI policy.
 * Same ciuki_media_cd_scsi layout. Kernel validates a closed CDB/payload
 * set (DVD keys, audio volume, reservation and streaming); no vendor,
 * firmware, sector-write or unrestricted MODE SELECT. Session or SYSTEM.
 * SEND KEY formats other than challenge, bus-key-2 and invalidate require
 * a writable native description; the packet cannot grant itself that right.
 * MEDIA_CD_EJECTION and MEDIA_CD_MCN use ciuki_media_cd_tray, action 0/1;
 * counts belong to the native file description, shared by dup/inheritance,
 * released on its final close, independent of medium generation. */
#define MEDIA_CD_CLASS_PACKET 0x4d2bu
#define MEDIA_CD_EJECTION 0x4d2cu
#define MEDIA_CD_MCN 0x4d2du
/* CLASS_PACKET SET STREAMING only: reserved byte bit 0 retains speed across
 * media changes; zero restores defaults after a change, as XP's class driver. */
#define CIUKI_CD_CLASS_SPEED_PERSIST 1u
/* Persistent optical class removal policy. No caller-supplied path. GET (0)
 * returns flags; SET (1) requires a writable /dev/media description. Bit 0
 * is DeviceHotplug (surprise removal), zero is orderly removal. The kernel
 * stores only this validated setting in the machine Settings folder. */
#define MEDIA_CD_POLICY 0x4d2eu
struct ciuki_media_cd_policy {
    uint32_t version;
    uint32_t size;
    uint32_t slot;
    uint32_t operation;
    uint32_t flags;
};
_Static_assert(sizeof(struct ciuki_media_cd_policy)==20,"optical class policy ABI");
#define MEDIA_CD_SCSI 0x4d29u
#define CIUKI_CD_SCSI_CDB_MAX 16u
#define CIUKI_CD_SCSI_SENSE_MAX 18u
#define CIUKI_CD_SCSI_MAX_BYTES 65536u
#define CIUKI_CD_SCSI_GOOD 0u
#define CIUKI_CD_SCSI_CHECK_CONDITION 2u
/* fx-safedisc round 4: direction, the data phase the caller expects.
 * DATA_IN (0, the earlier reserved byte) is device-to-host or no data;
 * DATA_OUT is host-to-device: the kernel copies buffer_bytes from the buffer
 * before the command and the drive may take at most that many. Only an
 * administrator's command can be data-out (below). */
#define CIUKI_CD_SCSI_DATA_IN 0u
#define CIUKI_CD_SCSI_DATA_OUT 1u
#define CIUKI_CD_SCSI_TIMEOUT_MAX 108000u
struct ciuki_media_cd_scsi {
    uint32_t version;
    uint32_t size;
    uint32_t slot;
    uint32_t generation;
    uint32_t cdb_length;
    uint8_t cdb[CIUKI_CD_SCSI_CDB_MAX];
    uint32_t buffer;
    uint32_t buffer_bytes;
    uint32_t done;
    uint32_t overrun;
    uint32_t status;
    uint32_t sense_bytes;
    uint8_t sense[CIUKI_CD_SCSI_SENSE_MAX];
    uint8_t direction;
    uint8_t reserved;
    uint32_t timeout_seconds;
};
_Static_assert(sizeof(struct ciuki_media_cd_scsi) == 84, "media cd scsi ABI");

/* f9-02: raw whole-disk nodes /dev/ata0../dev/ata3 (slot = channel * 2 +
 * unit) and the destination-disk lease group 0x4401..0x440F (lead reservation,
 * cd-setup-plan.md "Lead decisions"; 0x4409..0x440F stay reserved). An absent
 * or ATAPI slot fails open with ENXIO. Only pread/pwrite move data: offset
 * and length are multiples of 512, one call transfers at most 65536 bytes
 * (128 sectors) and may return short at that bound. Reads, DISK_GET_INFO and
 * DISK_LEASE_STATE are open to every process. pwrite, fsync and every other
 * DISK_* request need the Setup capability of the CALLING process (EPERM),
 * checked on each call (a descriptor inherited or duplicated into another
 * process is read-only there), and the lease held by that process (EACCES;
 * DISK_LEASE_ACQUIRE itself refuses EBUSY while the disk is in use). While a
 * volume is published, raw writes inside its partition are refused (EBUSY).
 * Each record starts with version 1 and its own size; reserved fields are 0. */
#define CIUKI_DISK_VERSION 1u
#define DISK_GET_INFO 0x4401u       /* struct ciuki_disk_info (out) */
#define DISK_LEASE_ACQUIRE 0x4402u  /* struct ciuki_disk_info (identity out) */
#define DISK_LEASE_RELEASE 0x4403u  /* struct ciuki_disk_request */
#define DISK_FLUSH 0x4404u          /* struct ciuki_disk_request; fsync is the same */
#define DISK_PUBLISH 0x4405u        /* struct ciuki_disk_lease (drive, reasons out) */
#define DISK_LEASE_STATE 0x4406u    /* struct ciuki_disk_lease (out) */
#define DISK_SET_PHASE 0x4407u      /* struct ciuki_disk_lease (phase in) */
#define DISK_PARTITION_ACQUIRE 0x4409u /* ciuki_disk_info; constrained partition editor */
#define DISK_PARTITION_FORMAT 0x440au /* ciuki_disk_format; leased unmounted FAT partition */
#define DISK_PARTITION_RESCAN 0x440bu /* ciuki_disk_rescan; exact target only; system disk requires restart */
#define DISK_PARTITION_INFO 0x440cu /* ciuki_disk_format; exact extent in, FAT family/label out */
#define DISK_PARTITION_RESIZE 0x440du /* ciuki_disk_resize; fx-diskresize FAT resize/move */
#define DISK_RECHECK 0x4408u        /* struct ciuki_disk_recheck */
#define CIUKI_DISK_SLOTS 16u
/* fx-isosata: additive topology query; existing disk-info v1 stays intact. */
#define DISK_GET_PATH 0x440eu
struct ciuki_disk_path {
    uint32_t version;
    uint32_t size;
    uint32_t controller; /* PCI BDF + 1; zero for a legacy task file */
    uint32_t hardware; /* PCI vendor | device << 16 */
    uint32_t channel; /* controller-local port/channel */
    uint32_t unit;
    uint32_t taskfile;
    uint32_t control;
    uint32_t generation;
    uint32_t install_refused; /* unsafe controller/RAID membership */
};
#define CIUKI_DISK_SECTOR 512u
#define CIUKI_DISK_IO_MAX 65536u
#define CIUKI_DISK_LBA28 (1ull << 28)
/* ciuki_disk_info.flags */
#define CIUKI_DISK_PRESENT 1u
#define CIUKI_DISK_LBA48 2u
#define CIUKI_DISK_FLUSH_CACHE 4u   /* qualified FLUSH CACHE durability path */
#define CIUKI_DISK_LEASED 8u
#define CIUKI_DISK_PUBLISHED 16u
/* ciuki_disk_info.write_cache (blkdev write_cache_state) */
#define CIUKI_DISK_CACHE_UNKNOWN 0u
#define CIUKI_DISK_CACHE_DISABLED 1u
#define CIUKI_DISK_CACHE_ENABLED 2u
/* ciuki_disk_volume.fs and .flags */
#define CIUKI_DISK_FS_FAT12 12u
#define CIUKI_DISK_FS_FAT16 16u
#define CIUKI_DISK_FS_FAT32 32u
#define CIUKI_DISK_FS_NTFS 7u
#define CIUKI_DISK_VOLUME_READONLY 1u
#define CIUKI_DISK_VOLUME_UNMOUNTED 2u
#define CIUKI_DISK_VOLUMES_MAX 8u
/* FAT read-only reasons (fat.h enum fat_ro_reason, same values). */
#define CIUKI_FAT_RO_REQUEST 1u
#define CIUKI_FAT_RO_DURABILITY 2u
#define CIUKI_FAT_RO_DIRTY 4u
#define CIUKI_FAT_RO_IO_FLAG 8u
#define CIUKI_FAT_RO_COPIES 16u
#define CIUKI_FAT_RO_CORRUPT 32u
#define CIUKI_FAT_RO_LOST 64u
#define CIUKI_FAT_RO_WRITE_ERROR 128u
#define CIUKI_FAT_RO_ACTIVE_ONLY 256u
struct ciuki_disk_volume {
    uint32_t drive;      /* letter index, 3 = D: */
    uint32_t partition;  /* 1-based table order (primary, then logical) */
    uint32_t fs;         /* CIUKI_DISK_FS_* */
    uint32_t flags;      /* CIUKI_DISK_VOLUME_* */
    char label[12];
};
struct ciuki_disk_info {
    uint32_t version;
    uint32_t size;
    uint32_t disk;
    uint32_t flags;
    uint64_t sectors;            /* capacity in sector_size units */
    uint32_t sector_size;
    uint32_t write_cache;
    uint64_t lba_limit;          /* partitions must end at or below this LBA */
    char model[41];              /* ATA IDENTIFY words 27-46 */
    char serial[21];             /* ATA IDENTIFY words 10-19 */
    char firmware[9];            /* ATA IDENTIFY words 23-26 */
    uint8_t reserved0;
    uint32_t volume_count;
    uint32_t reserved1;
    struct ciuki_disk_volume volumes[CIUKI_DISK_VOLUMES_MAX]; /* mounted or retained unmounted identity */
};
struct ciuki_disk_format {
    uint32_t version;
    uint32_t size;
    uint32_t start;
    uint32_t sectors;
    uint32_t flags; /* FORMAT: CIUKI_FORMAT_QUICK or zero (surface read) */
    uint32_t filesystem; /* FORMAT: same FAT family or 32; INFO: parsed family, 0 for unformatted */
    char label[12];
};
_Static_assert(sizeof(struct ciuki_disk_format) == 36, "disk format ABI");
struct ciuki_disk_rescan {
    uint32_t version;
    uint32_t size;
    uint32_t start;              /* exact selected partition extent */
    uint32_t sectors;
    uint32_t drive;              /* published letter index out, 0 when none */
};
_Static_assert(sizeof(struct ciuki_disk_rescan) == 20, "disk rescan ABI");
struct ciuki_disk_request {
    uint32_t version;
    uint32_t size;
    uint32_t flags;
    uint32_t reserved;
};
/* fx-diskresize: Disk Management's Extend / Shrink / Resize-Move of a FAT
 * partition (GNU parted's FAT resizer, fs/fatresize.h). QUERY, APPLY,
 * SCHEDULE and CANCEL need the partition-editor lease; STATUS and ABORT only
 * an administrator. The current extent must equal a table entry. APPLY
 * resizes a data volume now (it is taken offline for the duration and
 * published again under its letter); a system or busy volume answers EBUSY
 * with CIUKI_RESIZE_RESTART, and SCHEDULE stores the request for the next
 * start, which runs it before any volume is mounted. The start may only
 * move right; the file system type never changes. */
#define CIUKI_RESIZE_QUERY 0u
#define CIUKI_RESIZE_APPLY 1u
#define CIUKI_RESIZE_SCHEDULE 2u
#define CIUKI_RESIZE_CANCEL 3u
#define CIUKI_RESIZE_STATUS 4u
#define CIUKI_RESIZE_ABORT 5u
#define CIUKI_RESIZE_RESTART 1u      /* the volume needs SCHEDULE (system volume or in use) */
#define CIUKI_RESIZE_CLEAN 2u        /* the FAT clean-shutdown and no-error bits are set */
#define CIUKI_RESIZE_RUNNING 4u      /* STATUS: a resize is running now */
#define CIUKI_RESIZE_SCHEDULED 1u    /* state: a request waits for the next start */
#define CIUKI_RESIZE_COMMITTED 2u    /* state: an interrupted resize will complete at the next start */
#define CIUKI_RESIZE_FAILED 3u       /* state: the request at the last start was refused (result) */
struct ciuki_disk_resize {
    uint32_t version;
    uint32_t size;
    uint32_t action;             /* CIUKI_RESIZE_* */
    uint32_t start;              /* current extent: an exact table entry */
    uint32_t sectors;
    uint32_t new_start;          /* APPLY/SCHEDULE in; STATUS out: the pending request */
    uint32_t new_sectors;
    uint32_t flags;              /* out: CIUKI_RESIZE_RESTART/CLEAN/RUNNING */
    uint32_t min_sectors;        /* QUERY out: the smallest size the resizer accepts */
    uint32_t max_sectors;        /* QUERY out: the size reaching the next partition or the disk end */
    uint32_t cluster_bytes;      /* QUERY out */
    uint32_t fat_type;           /* QUERY out: 16 or 32 */
    uint32_t state;              /* STATUS out: CIUKI_RESIZE_SCHEDULED/COMMITTED/FAILED, 0 none */
    uint32_t percent;            /* STATUS out: progress of the running resize */
    int32_t result;              /* out: 0 or -errno; STATUS: the error of a FAILED request */
    uint32_t drive;              /* APPLY out: letter index published again, 0 when none */
    char reason[64];             /* out: English diagnostic of a refusal */
};
_Static_assert(sizeof(struct ciuki_disk_resize) == 128, "disk resize ABI");
/* ciuki_disk_lease.state */
#define CIUKI_DISK_LEASE_NONE 0u
#define CIUKI_DISK_LEASE_HELD 1u
#define CIUKI_DISK_LEASE_PUBLISHED 2u
#define CIUKI_DISK_LEASE_RELEASED 3u
#define CIUKI_DISK_LEASE_REVOKED 4u
struct ciuki_disk_lease {
    uint32_t version;
    uint32_t size;
    uint32_t disk;
    uint32_t state;
    uint32_t holder;
    uint32_t generation;
    uint32_t drive;              /* published letter index, 0 when none */
    uint32_t reasons;            /* CIUKI_FAT_RO_* seen by the publication mount */
    uint64_t reads;              /* raw node sectors since boot */
    uint64_t writes;             /* raw node sectors since boot */
    uint64_t flushes;            /* raw node flushes since boot */
    char phase[32];              /* free text set by DISK_SET_PHASE */
    char reason[24];             /* last refusal or release reason */
};
#define CIUKI_DISK_RECHECK_SEAL 1u  /* leave the volume clean and read-only */
struct ciuki_disk_recheck {
    uint32_t version;
    uint32_t size;
    uint32_t flags;
    uint32_t drive;              /* out */
    uint32_t reasons;
    uint32_t fat_type;
    uint32_t clusters;
    uint32_t free_clusters;
    uint32_t lost_clusters;
    uint32_t scan_passes;
    uint32_t scan_ms;
    uint32_t lfn_orphans;
    uint32_t lfn_invalid;
    uint32_t lfn_bad_checksum;
    uint32_t reserved[2];
};
_Static_assert(sizeof(struct ciuki_disk_volume) == 28, "disk volume ABI");
_Static_assert(sizeof(struct ciuki_disk_info) == 344, "disk info ABI");
_Static_assert(sizeof(struct ciuki_disk_request) == 16, "disk request ABI");
_Static_assert(sizeof(struct ciuki_disk_lease) == 112, "disk lease ABI");
_Static_assert(sizeof(struct ciuki_disk_recheck) == 64, "disk recheck ABI");

/* F4-01: fixed copied device-control extension. */
#define CIUKI_AUDIO_VERSION 1u
#define CIUKI_AUDIO_U8 1u
#define CIUKI_AUDIO_S16LE 2u
#define AUDIO_GET_CAPS 0x4101u
#define AUDIO_SET_FORMAT 0x4102u
#define AUDIO_GET_STATUS 0x4103u
#define AUDIO_SET_GAIN 0x4104u
#define AUDIO_DRAIN 0x4105u
#define AUDIO_RESET 0x4106u
#define AUDIO_REFILL_READ 0x4107u /* command: this thread's next bounded source reads */
#define AUDIO_GET_PRODUCER 0x4108u /* f1-101: the kernel's producer boost state of this stream */
#define AUDIO_CAPTURE_CAPS 0x4109u
#define AUDIO_CAPTURE_START 0x410au
#define AUDIO_CAPTURE_READ 0x410bu
#define AUDIO_CAPTURE_STOP 0x410cu
#define CIUKI_CAPTURE_MIC 0u
#define CIUKI_CAPTURE_LINE 1u
#define CIUKI_CAPTURE_CD 2u
#define CIUKI_CAPTURE_MIX 3u
#define CIUKI_CAPTURE_FRAMES 128u
/* Open /dev/audio O_RDONLY. START is explicit and exclusive; close stops it.
 * Fixed S16LE stereo 48000 Hz, copied buffers only. Unsupported hardware
 * reports available=0, START returns EOPNOTSUPP. READ returns EAGAIN while
 * waiting for data, EIO on an overrun. Gain is software attenuation 0..100. */
struct ciuki_audio_capture {
    uint32_t version;
    uint32_t size;
    uint32_t source;
    uint32_t gain;
    uint32_t rate;
    uint32_t channels;
    uint32_t format;
    uint32_t available;
    uint32_t reserved[2];
};
struct ciuki_audio_capture_data {
    uint32_t version;
    uint32_t size;
    uint32_t frames;
    uint32_t captured;
    int16_t pcm[256]; /* CIUKI_CAPTURE_FRAMES stereo frames */
    uint32_t reserved[2];
};
_Static_assert(sizeof(struct ciuki_audio_capture)==40,"audio capture control");
_Static_assert(sizeof(struct ciuki_audio_capture_data)==536,"audio capture data");
#define MIXER_GET_MASTER 0x4201u
#define MIXER_SET_MASTER 0x4202u
#define MIXER_GET_DIAGNOSTICS 0x4203u
#define MIXER_REFRESH_MASTER 0x4204u /* f1-100: control handle; master record, one requested hardware read */
/* G22B: appended after the highest audio/mixer operations in visible refs. */
#define AUDIO_SET_SOURCE 0x410du
/* Exclusive input reservation without starting DMA. A reserved description
 * retains its ownership across START/STOP until RELEASE or last close. */
#define AUDIO_CAPTURE_ACQUIRE 0x410eu
#define AUDIO_CAPTURE_RELEASE 0x410fu
/* Desktop-owned Win32 input queues; connection-scoped v3 payload. */
#define CIUKI_USER_INPUT_VERSION 1u
#define CIUKI_USER_INPUT_REGISTER 1u
#define CIUKI_USER_INPUT_GET 2u
#define CIUKI_USER_INPUT_SET 3u
#define CIUKI_USER_INPUT_ATTACH 4u
#define CIUKI_USER_INPUT_DETACH 5u
#define CIUKI_USER_INPUT_REMOVE 6u
#define CIUKI_USER_INPUT_CHECK 7u
#define CIUKI_USER_INPUT_FOCUS 1u
#define CIUKI_USER_INPUT_ACTIVE 2u
#define CIUKI_USER_INPUT_CAPTURE 4u
#define CIUKI_USER_INPUT_KEYS 8u
/* fx-q3fps30: set by the desktop in the mask of an answer or notification
 * (never CHECK, whose mask is its result; never accepted in a request): the
 * thread is the only member of its input group. Its own record then changes
 * only by its own requests, so USER reads it without a round trip, as
 * Windows reads the calling thread's input queue. */
#define CIUKI_USER_INPUT_PRIVATE 16u
struct ciuki_user_input {
    uint32_t version;
    uint32_t size;
    uint32_t action;
    uint32_t tid;
    uint32_t peer_tid;
    uint32_t mask;
    uint32_t group;
    uint32_t focus;
    uint32_t focus_tid;
    uint32_t active;
    uint32_t active_tid;
    uint32_t capture;
    uint32_t capture_tid;
    uint32_t background;
    uint8_t keys[64]; /* four keys/byte: toggle, down, then next key */
};
_Static_assert(sizeof(struct ciuki_user_input)==120,"USER input record");
#define AUDIO_MIDI_WRITE 0x4110u
#define MIXER_MIDI_INPUT 0x4211u /* /dev/mixer, ciuki_midi_input; independent RX ownership */
#define CIUKI_MIDI_INPUT_ENUM 1u
#define CIUKI_MIDI_INPUT_OPEN 2u
#define CIUKI_MIDI_INPUT_READ 3u
#define CIUKI_MIDI_INPUT_CLOSE 4u
#define CIUKI_MIDI_INPUT_START 5u
#define CIUKI_MIDI_INPUT_STOP 6u
struct ciuki_midi_input {
    uint32_t version;
    uint32_t size;
    uint32_t action;
    uint32_t device; /* ENUM: zero-based ordinal in; physical slot+1 out */
    uint32_t count; /* READ: bytes returned, at most 128 */
    uint8_t data[128];
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_midi_input)==152,"MIDI input record");
/* fx-midisf: one system MIDI synthesizer ("CiukiOS Wavetable Synth").
 * The desktop's MIDI worker (desktop/system identity only) claims it on its
 * /dev/mixer handle; native MIDI streams (Win32 midiOut/midiStream/MCI and
 * native apps) and the DOS VMs' MPU-401/SB MIDI UARTs then reach it as copied,
 * bounded byte events. Closing the handle or RELEASE restores the FM renderer.
 * CLAIM enabled=0 pauses routing (FM) during a reload, enabled=1 publishes
 * readiness. POLL returns up to 64 events; wait_ms (POLL only, at most 1000)
 * blocks until an event is pending or the time passes. Event byte 0..255 is a
 * MIDI byte, RESET (256) resets one source, CLOSE (257) retires it, and
 * GAIN | (left percent << 8) | right percent (each 0..100) is the source's
 * stream/VM volume. Source numbers are private to one generation. */
#define MIXER_SYNTH_CONTROL 0x420eu
#define CIUKI_SYNTH_CLAIM 1u
#define CIUKI_SYNTH_POLL 2u
#define CIUKI_SYNTH_RELEASE 3u
#define CIUKI_SYNTH_RESET 256u
#define CIUKI_SYNTH_CLOSE 257u
#define CIUKI_SYNTH_GAIN 65536u
#define CIUKI_SYNTH_EVENTS 64u
#define CIUKI_SYNTH_SOURCES 64u
#define CIUKI_SYNTH_WAIT_MAX 1000u
struct ciuki_synth_event {
    uint32_t source;
    uint32_t byte;
};
struct ciuki_synth_batch {
    uint32_t version;
    uint32_t size;
    uint32_t action;
    uint32_t enabled;
    uint32_t wait_ms;
    uint32_t count;
    uint32_t generation;
    struct ciuki_synth_event events[64];
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_synth_batch)==544,"synth batch");
/* Control Panel publishes the current MIDI Mapper setup. Only default opens
 * use it; a source freezes its map until close/reset. 0 is the wavetable
 * synth (FM fallback), 1 forces FM, other values are admitted MIDI endpoint
 * identities. System bytes fan out to each distinct destination. */
#define MIXER_SET_MIDI_MAP 0x420fu
#define MIXER_GET_MIDI_MAP 0x4210u
#define CIUKI_MIDI_SYNTH 0u
#define CIUKI_MIDI_FM 1u
#define CIUKI_MIDI_CHANNELS 16u
struct ciuki_midi_map {
    uint32_t version;
    uint32_t size;
    uint32_t enabled;
    uint32_t channel[16];
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_midi_map)==80,"MIDI map");
#define AUDIO_SET_PRODUCER_TARGET 0x4112u /* declare this stream's refill target before producing */
#define AUDIO_CAPTURE_SELECT 0x4115u /* ciuki_audio_endpoint: capture identity before reservation/start */
#define AUDIO_PLAYBACK_SELECT 0x4114u /* ciuki_audio_endpoint: playback identity before first write; zero resolves preference */
#define AUDIO_MIDI_SELECT 0x4113u /* ciuki_audio_endpoint: MIDI identity, before first byte; 0 resolves default */
/* Output frames after resampling, not source frames. A target must be more
 * than one output period and fit the source ring at its configured rate.
 * Omitted declarations retain the native 1792-frame target. The mixer enters
 * behind below target - 256 and recovers at target. RESET retains the target;
 * changing format restores the default and requires a new declaration. */
struct ciuki_audio_producer_target {
    uint32_t version;
    uint32_t size;
    uint32_t output_frames;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_audio_producer_target) == 16, "audio producer target");
#define CIUKI_MIDI_BYTES 128u
/* Open /dev/audio O_WRONLY. The first MIDI batch selects the per-fd MIDI
 * output port; PCM writes then fail with EBUSY until AUDIO_RESET. Partial
 * batches report accepted bytes; EAGAIN accepts none. Close ends all notes.
 * AUDIO_MIDI_SELECT can choose an enumerated MIDI endpoint before writing.
 * The default is resolved on the first write and remains fixed until RESET. */
struct ciuki_midi_data {
    uint32_t version;
    uint32_t size;
    uint32_t bytes;
    uint32_t accepted;
    uint8_t data[128];
    uint32_t reserved[2];
};
/* fx-os-devices: stable identities of admitted endpoints, not PCI inventory.
 * ENUM takes role/index; ENOENT ends the list. selected is the resolved
 * default. SET_DEFAULTS retains absent identities and falls back at open.
 * Only the trusted desktop/system may set defaults. No stream migration. */
#define MIXER_ENUM_ENDPOINT 0x420bu
#define MIXER_GET_DEFAULTS 0x420cu
#define MIXER_SET_DEFAULTS 0x420du
#define CIUKI_ENDPOINT_PLAYBACK 0u
#define CIUKI_ENDPOINT_CAPTURE 1u
#define CIUKI_ENDPOINT_MIDI 2u
#define CIUKI_ENDPOINT_GAIN 1u
struct ciuki_audio_endpoint {
    uint32_t version;
    uint32_t size;
    uint32_t role;
    uint32_t index;
    uint32_t identity;
    uint32_t source;
    uint32_t flags;
    uint32_t selected;
    char name[64];
};
struct ciuki_audio_defaults {
    uint32_t version;
    uint32_t size;
    uint32_t playback;
    uint32_t capture;
    uint32_t midi;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_audio_endpoint)==96,"audio endpoint size");
_Static_assert(sizeof(struct ciuki_audio_defaults)==24,"audio defaults size");
#define MIXER_GET_LINE 0x4205u
#define MIXER_SET_LINE 0x4206u
#define CIUKI_MIXER_WAVE 1u
#define CIUKI_MIXER_MIDI 2u
#define CIUKI_MIXER_CD 3u
#define CIUKI_MIXER_LINE 4u
#define CIUKI_MIXER_MIC 5u
#define CIUKI_AUDIO_MIXED 6u
/* Boolean hardware microphone boost, left/right are 0 or 100. */
#define CIUKI_MIXER_MIC_BOOST 6u
/* Optional hardware tone faders, uniform left/right 0..100. */
#define CIUKI_MIXER_BASS 7u
#define CIUKI_MIXER_TREBLE 8u
/* source is Wave/MIDI/CD or MIXED (the caller applies the line gains). */
struct ciuki_audio_route {
    uint32_t version;
    uint32_t size;
    uint32_t source;
    uint32_t reserved;
};
/* recording=0 playback, 1 recording; selected is the recording input mux.
 * Get reports unavailable lines, Set rejects them. Only the delegated mixer
 * descriptor may Set. Analog controls preserve unrelated codec bits. */
struct ciuki_mixer_line {
    uint32_t version;
    uint32_t size;
    uint32_t line;
    uint32_t recording;
    uint32_t left;
    uint32_t right;
    uint32_t mute;
    uint32_t selected;
    uint32_t available;
    uint32_t reserved;
};
/* fx-shell-gaps5: bounded SoundSentry observation, not audio completion.
 * AUDIO_NOTIFY_SOUND uses pid=0 (kernel fills it), optional window and HWND
 * flag. MIXER_REPORT_SOUND is a desktop-only authenticated window relay.
 * MIXER_GET_SOUND returns kind=0 when empty. All records use version=1;
 * reserved must be zero. Only the desktop may read events or set DOS policy. */
#define AUDIO_NOTIFY_SOUND 0x4111u
#define MIXER_GET_SOUND 0x4207u
#define MIXER_REPORT_SOUND 0x4208u
#define MIXER_SET_SENTRY 0x4209u
#define CIUKI_SOUND_NATIVE 1u
#define CIUKI_SOUND_PLAYSOUND 2u
#define CIUKI_SOUND_WAVEOUT 4u
#define CIUKI_SOUND_DSOUND 8u
#define CIUKI_SOUND_BEEP 16u
#define CIUKI_SOUND_DOS 32u
#define CIUKI_SOUND_HWND 1u
#define CIUKI_SOUND_FULLSCREEN 2u
#define CIUKI_SENTRY_NONE 0u
#define CIUKI_SENTRY_BORDER 2u
#define CIUKI_SENTRY_DISPLAY 3u
struct ciuki_sound_event {
    uint32_t version;
    uint32_t size;
    uint32_t pid;
    uint32_t window;
    uint32_t kind;
    uint32_t flags;
    uint32_t count;
    uint32_t reserved;
};
struct ciuki_sentry_policy {
    uint32_t version;
    uint32_t size;
    uint32_t effect;
    uint32_t reserved;
};
#define CIUKI_AUDIO_DIAG_READY 1u
#define CIUKI_AUDIO_DIAG_RUNNING 2u
#define CIUKI_AUDIO_DIAG_QUARANTINE 4u
#define CIUKI_AUDIO_DIAG_VM_ACTIVE 8u /* VM source busy or holding queued audio */
/* Read-only kernel observations, also available on an absent/failed backend. */
struct ciuki_audio_diagnostics {
    uint32_t version;
    uint32_t size;
    uint32_t codec_id;
    uint32_t controller;
    uint32_t flags;
    uint32_t irq_line;
    uint32_t civ;
    uint32_t picb;
    uint64_t fetched_frames;
    uint64_t irqs;
    int32_t last_error;
    uint16_t power;
    uint16_t master;
    uint16_t pcm;
    uint16_t rate;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_audio_diagnostics) == 64, "audio diagnostics ABI");
#define CIUKI_MIXER_DEFAULTS 0u
#define CIUKI_MIXER_SAVED 1u
#define CIUKI_MIXER_UNSAVED 2u
struct ciuki_audio_caps {
    uint32_t version;
    uint32_t size;
    uint32_t formats;
    uint32_t min_rate;
    uint32_t max_rate;
    uint32_t output_rate;
    uint32_t max_streams;
    uint32_t ring_frames;
    uint32_t period_frames;
    uint32_t published_periods;
    uint32_t backend;
    uint32_t generation;
    uint32_t vendor;
    uint32_t device;
    uint32_t subsystem;
    uint32_t revision;
    uint32_t codec_id;
    uint32_t drain_ms;
    uint32_t reserved[2];
};
struct ciuki_audio_format {
    uint32_t version;
    uint32_t size;
    uint32_t rate;
    uint32_t format;
    uint32_t channels;
    uint32_t output_rate;
    uint32_t reserved[2];
};
struct ciuki_audio_gain {
    uint32_t version;
    uint32_t size;
    uint32_t left;
    uint32_t right;
    uint32_t reserved[2];
};
struct ciuki_audio_command {
    uint32_t version;
    uint32_t size;
    uint32_t reserved[2];
};
/* f1-101: the mixer reports a native stream behind its declared target lead
 * (default ring_frames - period_frames), more than one output period below it,
 * and the scheduler raises the stream's writer and its refill-read
 * thread above every ordinary level until the lead is refilled, within one
 * CPU budget shared by all producers (20 % over any 100 ms). The record is a
 * read-only observation; no flag of it can be set by the application. */
#define CIUKI_AUDIO_PRODUCER_BEHIND 1u      /* lead below the producer mark now */
#define CIUKI_AUDIO_PRODUCER_BOOSTED 2u     /* behind, producers boosted now */
#define CIUKI_AUDIO_PRODUCER_OVER_BUDGET 4u /* behind, boost withheld by the budget */
struct ciuki_audio_producer {
    uint32_t version;
    uint32_t size;
    uint32_t flags;
    uint32_t boosts;      /* boost episodes since open/reset */
    uint32_t over_budget; /* episodes withheld by the budget */
    uint32_t producers;   /* registered producer threads, 0..2 */
    uint64_t boost_us;    /* producer CPU used at the boost level */
};
struct ciuki_audio_status {
    uint32_t version;
    uint32_t size;
    uint32_t queued_frames;
    uint32_t state;
    uint32_t output_rate;
    uint32_t generation;
    uint64_t accepted_frames;
    uint64_t consumed_frames;
    uint64_t output_frames;
    uint64_t fetched_frames;
    uint64_t source_starvation;
    uint64_t fifo_errors;
    uint64_t dma_halts;
    uint64_t deadline_misses;
    int32_t last_error;
    uint32_t stream_generation;
    uint32_t max_service_us;
    uint32_t max_irq_us;
    uint32_t transport_frames;
    uint32_t latency_frames; /* output frames: source queue + DMA + drain allowance */
};
struct ciuki_mixer_master {
    uint32_t version;
    uint32_t size;
    uint32_t left;
    uint32_t right;
    uint32_t mute;
    uint32_t save_state;
    int32_t save_error;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_audio_caps) == 80, "audio caps");
_Static_assert(sizeof(struct ciuki_audio_format) == 32, "audio format");
_Static_assert(sizeof(struct ciuki_audio_status) == 112, "audio status");
_Static_assert(sizeof(struct ciuki_audio_producer) == 32, "audio producer");
_Static_assert(__builtin_offsetof(struct ciuki_audio_status, accepted_frames) == 24, "audio counters");
_Static_assert(sizeof(struct ciuki_audio_gain) == 24, "audio gain");
_Static_assert(sizeof(struct ciuki_audio_command) == 16, "audio command");
_Static_assert(sizeof(struct ciuki_mixer_master) == 32, "mixer master");

/* Power control (call 73, execution-abi.md amendment 2026-10-12): B=action.
 * Only the supervisor-spawned desktop may call it. REBOOT and OFF flush
 * storage first; OFF returns ENOTSUP or EIO when the machine stays on, with
 * storage already stopped. QUERY returns capability and irreversible
 * shutdown progress bits; UNCERTAIN forbids resuming the session. */
#define CIUKI_POWER_REBOOT 1u
#define CIUKI_POWER_OFF 2u
#define CIUKI_POWER_QUERY 3u
/* fx-reboot-busy: LOGON carries a logged-off session's REBOOT/OFF with that
 * session's id in B bits 16-31 (the kernel checks its user's shutdown
 * right); 0 there for every other caller and action. */
#define CIUKI_POWER_SESSION_SHIFT 16u
#define CIUKI_POWER_ACTION_MASK 0xffffu
#define CIUKI_POWER_CAN_REBOOT 1u
#define CIUKI_POWER_CAN_OFF 2u
/* QUERY progress: after either bit is set, the session cannot resume. */
#define CIUKI_POWER_STOPPED 4u
#define CIUKI_POWER_UNCERTAIN 8u
/* fx-hlautorun: QUERY bits 8-15 name the component that refused the last
 * orderly REBOOT/OFF (NONE when nothing refused), bits 16-23 its instance
 * (the ATA channel of DISK). The kernel logs the same refusal with its
 * errno before it returns. */
#define CIUKI_POWER_REFUSED_SHIFT 8u
#define CIUKI_POWER_REFUSED_MASK 0xff00u
#define CIUKI_POWER_INSTANCE_SHIFT 16u
#define CIUKI_POWER_INSTANCE_MASK 0xff0000u
#define CIUKI_POWER_COMPONENT_NONE 0u
#define CIUKI_POWER_COMPONENT_STORAGE 1u
#define CIUKI_POWER_COMPONENT_NETWORK 2u
#define CIUKI_POWER_COMPONENT_AUDIO 3u
#define CIUKI_POWER_COMPONENT_USB 4u
#define CIUKI_POWER_COMPONENT_DISK 5u
#define CIUKI_POWER_COMPONENT_PROVIDER 6u
/* Call 73 B=STATUS, C=record, D=sizeof(record). Cached read-only facts of
 * the one active provider (ACPI or APM), available to native clients; never
 * evaluates AML or calls firmware in the caller. */
#define CIUKI_POWER_STATUS 4u
#define CIUKI_POWER_VERSION 1u
#define CIUKI_POWER_UNKNOWN 0xffffffffu
#define CIUKI_POWER_FIRMWARE 0u
#define CIUKI_POWER_OWNED 1u
#define CIUKI_POWER_QUARANTINED 2u
#define CIUKI_POWER_PENDING 3u
#define CIUKI_POWER_BATTERIES 4u
#define CIUKI_POWER_ZONES 8u
/* provider: the one exclusive firmware power interface behind the record.
 * NONE while firmware keeps power management (ACPI description only). */
#define CIUKI_POWER_PROVIDER_NONE 0u
#define CIUKI_POWER_PROVIDER_ACPI 1u
#define CIUKI_POWER_PROVIDER_APM 2u
/* ac_online: APM 1.2 "on backup power" (ACPI reports only 0/1). */
#define CIUKI_POWER_AC_BACKUP 2u
/* battery unit: APM 1.2 charge percentage; full is 100, remaining 0..100. */
#define CIUKI_POWER_UNIT_PERCENT 2u
struct ciuki_power_battery {
    uint32_t id;
    uint32_t present;
    uint32_t unit; /* 0: mWh/mW; 1: mAh/mA; 2: percent (APM) */
    uint32_t state; /* _BST bits (APM: derived); UNKNOWN when unavailable */
    uint32_t design;
    uint32_t full;
    uint32_t remaining;
    uint32_t rate;
    uint32_t voltage; /* mV */
    uint32_t seconds; /* firmware-reported remaining life (APM); else UNKNOWN */
};
struct ciuki_power_zone {
    uint32_t id;
    uint32_t temperature; /* absolute tenths Kelvin */
    uint32_t critical;
    uint32_t hot;
    uint32_t passive;
    uint32_t active[10];
    uint32_t cooling; /* active trip bitmask */
    int32_t passive_delta; /* thermal trend; UNKNOWN as INT32_MIN */
};
struct ciuki_power_status {
    uint32_t version;
    uint32_t size;
    uint32_t ownership;
    uint32_t error; /* ACPICA status (APM: positive errno), zero on success */
    uint32_t sequence;
    uint32_t shutdown_requests; /* monotonic/coalesced; desktop handles changes */
    uint32_t ac_online;
    uint32_t lid_open;
    uint32_t battery_count;
    uint32_t zone_count;
    uint32_t event_overflows;
    uint32_t provider; /* CIUKI_POWER_PROVIDER_* */
    uint32_t reserved;
    struct ciuki_power_battery batteries[CIUKI_POWER_BATTERIES];
    struct ciuki_power_zone zones[CIUKI_POWER_ZONES];
};
/* G11 power policy (call 73, docs/design/power-policy.md). STANDBY (desktop
 * only) enters a qualified sleep state; ENOTSUP while QUERY lacks
 * CAN_STANDBY. POLICY (desktop only): C=record, D=sizeof; queues the ATA
 * standby timer of every fixed disk for a kernel task and returns at once;
 * the out fields report the last completed application. EVENTS (any native
 * client): C=record, D=sizeof; cached boot-monotonic counters, no firmware
 * call. */
#define CIUKI_POWER_STANDBY 5u
#define CIUKI_POWER_POLICY 6u
#define CIUKI_POWER_EVENTS 7u
#define CIUKI_POWER_CANCEL_STANDBY 8u
/* T23 c42f556e: the forced end of a shutdown that cannot finish (desktop
 * only, after the user's explicit choice). Never waits for the orderly
 * sequence, a lock or a program: at most 3 s of best-effort flush through
 * the bounded suspend-flush worker, then UNCERTAIN, then reset or the
 * provider's soft-off. FORCE_REBOOT does not return when the reset takes;
 * it returns EBUSY, with UNCERTAIN latched and every resource kept, when
 * device DMA could not be stopped and no qualified hard PCI reset exists or
 * it did not take (the user must press the reset button). FORCE_OFF returns
 * ENOTSUP without a soft-off provider, EBUSY when the device fence did not
 * prove every device stopped, EIO if the machine stayed on. Allowed while
 * an orderly REBOOT/OFF is still running. */
#define CIUKI_POWER_FORCE_REBOOT 9u
#define CIUKI_POWER_FORCE_OFF 10u
#define CIUKI_POWER_HIBERNATE 11u
#define CIUKI_POWER_CAN_HIBERNATE 32u
/* Nonblocking optional-maintenance fence after end-session commits. The
 * desktop cancels it only before an irreversible power stage. No I/O here;
 * the ordinary storage preflight still waits for readers and flushes. */
#define CIUKI_POWER_END_SESSION 12u
#define CIUKI_POWER_CANCEL_END_SESSION 13u
#define CIUKI_POWER_CAN_STANDBY 16u
#define CIUKI_POWER_POLICY_VERSION 1u
#define CIUKI_POWER_EVENTS_VERSION 1u
/* standby_reason: the first unmet standby qualification. */
#define CIUKI_POWER_STANDBY_AVAILABLE 0u
#define CIUKI_POWER_STANDBY_NO_PROVIDER 1u
#define CIUKI_POWER_STANDBY_NO_FIRMWARE 2u
#define CIUKI_POWER_STANDBY_NO_RESUME 3u
struct ciuki_power_policy {
    uint32_t version;
    uint32_t size;
    uint32_t disk_seconds; /* in: idle time before the drives spin down; 0 never */
    uint32_t disks; /* out: fixed disks that accepted the timer */
    uint32_t refused; /* out: disks without the feature or that aborted */
    uint32_t applied_seconds; /* out: programmed time (rounded up) */
    int32_t error; /* out: negative errno of the first failure */
    uint32_t reserved;
};
/* fx-ndis round 11: POLICY version 2 also reports the power settings the
 * console desktop applies (its active scheme for both power sources, the
 * battery alarms, the machine's power button, lid and hibernation), so the
 * kernel can describe them as Windows' SYSTEM_POWER_POLICY (NDIS miniports'
 * ZwPowerInformation levels 0, 1 and 8). `policy` keeps version-1 meaning
 * (disk_seconds of the current source; out fields); version 1 records stay
 * accepted and leave the reported settings unchanged. */
#define CIUKI_POWER_POLICY_VERSION2 2u
#define CIUKI_POWER_ACTION_NONE 0u
#define CIUKI_POWER_ACTION_STANDBY 1u
#define CIUKI_POWER_ACTION_SHUTDOWN 2u
#define CIUKI_POWER_ACTION_HIBERNATE 3u
#define CIUKI_POWER_ALARM_SOUND 1u
#define CIUKI_POWER_ALARM_MESSAGE 2u
#define CIUKI_POWER_ALARM_FORCE 4u
#define CIUKI_POWER_SETTINGS_PASSWORD 1u /* prompt for a password after standby */
#define CIUKI_POWER_SETTINGS_HIBERNATE 2u /* hibernation enabled (power.cfg) */
struct ciuki_power_alarm_policy {
    uint32_t enabled; /* 0: 0 or 1 */
    uint32_t level; /* 4: percent, 0..100 */
    uint32_t action; /* 8: CIUKI_POWER_ACTION_* */
    uint32_t flags; /* 12: CIUKI_POWER_ALARM_* */
};
struct ciuki_power_policy2 {
    struct ciuki_power_policy policy; /* 0: version CIUKI_POWER_POLICY_VERSION2, size sizeof(*this) */
    uint32_t standby_seconds[2]; /* 32: idle time before Stand by, [0] AC, [1] battery; 0 never */
    uint32_t monitor_seconds[2]; /* 40: before the monitor turns off */
    uint32_t disk_timeout[2]; /* 48: before the hard disks turn off */
    uint32_t power_button; /* 56: CIUKI_POWER_ACTION_* (not NONE) */
    uint32_t lid; /* 60: CIUKI_POWER_ACTION_* */
    uint32_t settings; /* 64: CIUKI_POWER_SETTINGS_* */
    uint32_t reserved; /* 68: zero */
    struct ciuki_power_alarm_policy low; /* 72 */
    struct ciuki_power_alarm_policy critical; /* 88 */
};
struct ciuki_power_events {
    uint32_t version;
    uint32_t size;
    uint32_t sleep_requests; /* APM 0001h, 0002h, 0009h, 000Ah */
    uint32_t battery_low; /* APM 0005h */
    uint32_t critical; /* APM 0008h */
    uint32_t resumes; /* APM 0003h, 0004h, 000Bh */
    uint32_t status_changes; /* APM 0006h, 000Ch */
    uint32_t standby_reason; /* CIUKI_POWER_STANDBY_* */
    uint32_t disk_seconds; /* last programmed drive timer, UNKNOWN before */
    uint32_t settings; /* fx-sshfix round 3: machine power.cfg saves (call 99 SETTING POWER) since boot */
};
/* fx-powerdisp: panel backlight (call 73, docs/design/power-display.md).
 * BRIGHTNESS (any native client): C=record, D=sizeof; the cached state of
 * the one backlight method, no firmware call. BRIGHTNESS_SET (any native
 * client: every user may change the brightness, as with the Fn keys):
 * C=record with `requested` = level index 0..levels-1; queued for the
 * method's worker, returns at once with the record refreshed (PENDING set
 * until the method answered); ENOTSUP without CAN_SET, ERANGE outside the
 * levels. Methods: ACPI video _BCL/_BCM/_BQC on an ACPI-owned machine
 * (ACPI Appendix B; Linux acpi_video.c), else the IBM ThinkPad CMOS NVRAM
 * level (byte 5Eh, read only; Linux thinkpad_acpi.c), else NONE.
 * fx-intelops round 2: else NATIVE, the display driver's own panel
 * backlight (the Linux backlight class device a display module registers,
 * such as i915's intel_backlight, when drivers/acpi/video_detect.c chooses
 * native: no ACPI backlight output), in evenly spaced steps of 1..its
 * max_brightness (at most 16); `percent` is of that maximum; the brightness
 * notifications of the ACPI video bus step it. An ACPI or ThinkPad method
 * registered later replaces it. */
#define CIUKI_POWER_BRIGHTNESS 14u
#define CIUKI_POWER_BRIGHTNESS_SET 15u
#define CIUKI_BACKLIGHT_VERSION 1u
#define CIUKI_BACKLIGHT_NONE 0u
#define CIUKI_BACKLIGHT_ACPI 1u
#define CIUKI_BACKLIGHT_THINKPAD 2u
#define CIUKI_BACKLIGHT_NATIVE 3u
#define CIUKI_BACKLIGHT_CAN_SET 1u   /* BRIGHTNESS_SET is honoured */
#define CIUKI_BACKLIGHT_HOTKEYS 2u   /* firmware brightness keys are reported in `changes` */
#define CIUKI_BACKLIGHT_PENDING 4u   /* a SET request is queued */
struct ciuki_backlight {
    uint32_t version;
    uint32_t size;
    uint32_t method; /* CIUKI_BACKLIGHT_* */
    uint32_t flags; /* CIUKI_BACKLIGHT_CAN_SET/HOTKEYS/PENDING */
    uint32_t levels; /* number of steps (2..32), 0 when absent */
    uint32_t current; /* 0..levels-1, CIUKI_POWER_UNKNOWN when unknown */
    uint32_t requested; /* SET in: level index; out: last requested index or UNKNOWN */
    uint32_t ac_level; /* firmware's suggested index on AC (_BCL[0]), UNKNOWN */
    uint32_t battery_level; /* ... on battery (_BCL[1]), UNKNOWN */
    uint32_t percent; /* current level on the firmware's own scale, 0..100, UNKNOWN */
    uint32_t changes; /* monotonic: changes the firmware or its keys made (not SET) */
    uint32_t sequence; /* monotonic: any published change */
    int32_t error; /* negative errno of the last SET, 0 */
    uint32_t reserved;
};
/* fx-sshfix round 2 (docs/design/ssh-admin.md 5.9): the system power
 * manager's sleep request. Call 73 B=SYSTEM, C=record, D=sizeof. As on
 * Windows, a power transition belongs to the system, which broadcasts
 * WM_POWERBROADCAST PBT_APMQUERYSUSPEND/PBT_APMSUSPEND to the interactive
 * session whatever its user and lock state (proc/power_system.c):
 *   REQUEST  an administrator of the SSH service's lineage asks for
 *            `action` STANDBY or HIBERNATE. With a console session whose
 *            desktop runs (any user, locked or not) the request is posted
 *            to that desktop (route DESKTOP, state POSTED) and the call
 *            returns at once; with nobody logged on the kernel sleeps
 *            itself (route DIRECT) and returns after the resume (ENDED,
 *            `result`). EPERM for any other caller; ENOTSUP when QUERY lacks
 *            the capability; EBUSY while a request or a power sequence runs
 *            or the console session is starting or ending.
 *   STATUS   the requester's uid: request `serial`. A POSTED request not
 *            claimed within CIUKI_POWER_SYSTEM_CLAIM_MS ends ETIMEDOUT; a
 *            RUNNING one whose desktop is gone ends EPIPE.
 *   CANCEL   the requester's uid: a POSTED request ends ECANCELED; EBUSY
 *            once the desktop runs it; EALREADY once it has ended.
 *   CLAIM    the console session's desktop: takes the POSTED request
 *            (RUNNING; out `action`, `flags`, `serial`, `requester_uid`);
 *            ENOENT when none is posted for it.
 *   DONE     the desktop that claimed `serial`: its Stand by sequence
 *            ended with `result` (0 slept and resumed; ECANCELED a program
 *            refused; EBUSY; ENOTSUP; the STANDBY/HIBERNATE error).
 * `flags` (fx-sshfix round 3): REQUEST in, CLAIM/STATUS out.
 *   CIUKI_POWER_SYSTEM_FORCE  SHUTDOWN /H /F, /STANDBY /F: programs are not
 *            asked (no PBT_APMQUERYSUSPEND, so none can refuse); they get
 *            PBT_APMSUSPEND only, as with Windows' forced suspend
 *            (SetSystemPowerState ForceFlag: "suspends operation
 *            immediately" instead of requesting permission). Any other bit:
 *            EINVAL.
 * `reserved` must be zero; every other field is ignored on input except
 * those named above. */
#define CIUKI_POWER_SYSTEM 16u
#define CIUKI_POWER_SYSTEM_VERSION 1u
#define CIUKI_POWER_SYSTEM_REQUEST 1u
#define CIUKI_POWER_SYSTEM_STATUS 2u
#define CIUKI_POWER_SYSTEM_CANCEL 3u
#define CIUKI_POWER_SYSTEM_CLAIM 4u
#define CIUKI_POWER_SYSTEM_DONE 5u
#define CIUKI_POWER_SYSTEM_IDLE 0u
#define CIUKI_POWER_SYSTEM_POSTED 1u
#define CIUKI_POWER_SYSTEM_RUNNING 2u
#define CIUKI_POWER_SYSTEM_ENDED 3u
#define CIUKI_POWER_SYSTEM_DIRECT 1u
#define CIUKI_POWER_SYSTEM_DESKTOP 2u
#define CIUKI_POWER_SYSTEM_CLAIM_MS 10000u
#define CIUKI_POWER_SYSTEM_FORCE 1u
struct ciuki_power_system {
    uint32_t version;
    uint32_t size;
    uint32_t op; /* CIUKI_POWER_SYSTEM_REQUEST..DONE */
    uint32_t action; /* REQUEST in, CLAIM/STATUS out: CIUKI_POWER_STANDBY or CIUKI_POWER_HIBERNATE */
    uint32_t serial; /* REQUEST/CLAIM out; STATUS/CANCEL/DONE in */
    uint32_t state; /* out: CIUKI_POWER_SYSTEM_IDLE..ENDED */
    uint32_t route; /* out: CIUKI_POWER_SYSTEM_DIRECT or DESKTOP */
    int32_t result; /* DONE in; out once ENDED: 0 or a negative errno */
    uint32_t console_session; /* out: the console session id, 0 nobody logged on */
    uint32_t console_uid; /* out: its user, CIUKI_UID_INVALID when none */
    uint32_t console_state; /* out: 0, CIUKI_SECURITY_CONSOLE_TRUSTED or CIUKI_SECURITY_CONSOLE_USER */
    uint32_t requester_uid; /* out */
    uint32_t requester_pid; /* out */
    uint32_t flags; /* REQUEST in, CLAIM/STATUS out: CIUKI_POWER_SYSTEM_FORCE */
    uint32_t reserved[2];
};
_Static_assert(sizeof(struct ciuki_power_system) == 64, "power system request");
/* fx-idlework2: session state change readiness, /dev/session (read-only,
 * any native client). poll() reports POLLIN while the description has not
 * read the current serials (the fx-26 model of /dev/mixer and /dev/media).
 * SESSION_GET_EVENTS: record = struct ciuki_session_events, size = sizeof;
 * returns the per-source serials and marks them read. A serial moves only
 * when its content changed, never on an unchanged provider poll:
 * screen = a CIUKI_DISPLAY_SCREEN policy revision (configuration, SPI and
 * SC_SCREENSAVE/SC_MONITORPOWER commands, external saver status) or its
 * display inhibition (`inhibited`); power = the call-73 STATUS facts the
 * desktop acts on (provider, ownership, error, AC, lid, shutdown requests,
 * per battery presence, state, charge percent and the 5-minute remaining-
 * time threshold) or an EVENTS counter; backlight = the BRIGHTNESS record
 * apart from its own sequence (method, flags, level, percent, firmware key
 * changes, the last SET's result). The reader then takes the facts from the
 * existing calls. Windows 98: WM_POWERBROADCAST PBT_APMPOWERSTATUSCHANGE
 * (sent on AC/battery-flag changes and percentage steps), the screen saver
 * started by USER's own idle timer through WM_SYSCOMMAND SC_SCREENSAVE. */
#define CIUKI_SESSION_VERSION 1u
#define SESSION_GET_EVENTS 0x5301u
struct ciuki_session_events {
    uint32_t version;
    uint32_t size;
    uint32_t serial; /* out: moves with any source below */
    uint32_t screen; /* out: screen-saver policy and display inhibition */
    uint32_t power; /* out: power status and events */
    uint32_t backlight; /* out: panel backlight record */
    uint32_t reserved[2];
};
/* fx-idlework2: native directory change notification on an open directory
 * descriptor, the twin of the Win32 W32_F_WATCH (FindFirstChangeNotification
 * / FindNextChangeNotification) over the same VFS watch service (FAT, NTFS,
 * CD-ROM media, network shares). ciuki_devctl(dirfd, CIUKI_DIR_WATCH, record,
 * sizeof): the first call arms a watch of the directory for `filter`
 * (CIUKI_DIR_NOTIFY_* = FILE_NOTIFY_CHANGE_* classes; `subtree` 0, 1 or,
 * fx-q3cpu2 round 2, a number of levels up to CIUKI_DIR_WATCH_LEVELS: the
 * directory and that many levels of directories counted from it as level 1,
 * for a caller that shows a tree to a fixed depth; a kernel without it
 * answers EINVAL and the caller asks for 1);
 * every later call re-arms it (FindNextChangeNotification; filter and
 * subtree of the first call stay). Once armed, poll() on the descriptor
 * reports POLLIN after a matching change until the next re-arm (an unarmed
 * directory stays always readable). The watch ends at the description's
 * last close. Errors: ENOTDIR, EINVAL (filter/subtree/reserved), EOPNOTSUPP
 * (a device-provider directory that has no watchable volume), ENOSPC (no
 * watch left: VFS_WATCHES in all, 16 per process). out flags: WIDE when the
 * subtree is too large to follow exactly and the watch signals any change
 * of its volume (spurious, never lost). */
#define CIUKI_DIR_WATCH_VERSION 1u
#define CIUKI_DIR_WATCH 0x4601u
#define CIUKI_DIR_NOTIFY_FILE_NAME 0x001u
#define CIUKI_DIR_NOTIFY_DIR_NAME 0x002u
#define CIUKI_DIR_NOTIFY_ATTRIBUTES 0x004u
#define CIUKI_DIR_NOTIFY_SIZE 0x008u
#define CIUKI_DIR_NOTIFY_LAST_WRITE 0x010u
#define CIUKI_DIR_NOTIFY_LAST_ACCESS 0x020u
#define CIUKI_DIR_NOTIFY_CREATION 0x040u
#define CIUKI_DIR_NOTIFY_SECURITY 0x100u
#define CIUKI_DIR_NOTIFY_ALL 0x17fu
#define CIUKI_DIR_WATCH_WIDE 1u
#define CIUKI_DIR_WATCH_LEVELS 8u
struct ciuki_dir_watch {
    uint32_t version;
    uint32_t size;
    uint32_t filter; /* CIUKI_DIR_NOTIFY_* */
    uint32_t subtree; /* 0, 1 (the whole subtree) or 2..CIUKI_DIR_WATCH_LEVELS levels */
    uint32_t flags; /* out: CIUKI_DIR_WATCH_* */
    uint32_t reserved;
};

/* f2-33: process enumeration (call 70) and termination request (call 71).
 * One system record, then process records in ascending PID order. */
#define CIUKI_PROC_VERSION 1u
#define CIUKI_PROC_NAME_MAX 32u
#define CIUKI_PROC_LIVE 1u
#define CIUKI_PROC_STOPPING 2u
#define CIUKI_PROC_ZOMBIE 3u
#define CIUKI_PROC_LIST_MIN 64u
#define CIUKI_PROC_LIST_MAX 65536u
#define CIUKI_PROC_NO_AUTHORITY 0xffffffffu
struct ciuki_proc_system {
    uint32_t version;
    uint32_t size;
    uint32_t tick_hz;
    uint32_t records;
    uint64_t total_ticks;
    uint64_t idle_ticks;
    uint32_t usable_pages;
    uint32_t free_pages;
    uint32_t kheap_pages;
    uint32_t kheap_bytes;
    uint32_t kheap_high_water;
    uint32_t processes;
    uint32_t disk_read_kib;   /* G30: device bytes read, KiB, wraps at 4 TiB; 0 when not counted */
    uint32_t disk_write_kib;  /* G30: device bytes written, KiB */
};
struct ciuki_proc_record {
    uint32_t version;
    uint32_t size;
    uint32_t pid;
    uint32_t ppid;
    uint32_t pgid;
    uint32_t state;
    uint32_t threads;
    uint32_t resident_pages;
    uint64_t cpu_ticks;
    uint64_t start_tick;
    char name[32];
};
_Static_assert(sizeof(struct ciuki_proc_system) == 64, "proc system record");
_Static_assert(__builtin_offsetof(struct ciuki_proc_system, total_ticks) == 16, "proc system ticks");
/* fx-sshfix M2 (docs/design/ssh-admin.md 5.8): call 70 with edx =
 * CIUKI_PROC_LIST_SESSIONS answers records of this second layout, the first
 * 80 bytes unchanged plus the logon session each process belongs to
 * (Windows' Session Name/Session# of tasklist and Task Manager). edx 0 keeps
 * the 80-byte records; any other edx bit is EINVAL. A kernel before
 * fx-sshfix ignores edx and answers version-1 records: callers check
 * version and size. session_kind: 0 none (SYSTEM services and sessionless
 * programs), CIUKI_SECURITY_SESSION_KIND_CONSOLE or _REMOTE. A REMOTE
 * member keeps its kind after its session ended (a leftover being ended). */
#define CIUKI_PROC_LIST_SESSIONS 1u
#define CIUKI_PROC_SESSION_VERSION 2u
struct ciuki_proc_session_record {
    uint32_t version;
    uint32_t size;
    uint32_t pid;
    uint32_t ppid;
    uint32_t pgid;
    uint32_t state;
    uint32_t threads;
    uint32_t resident_pages;
    uint64_t cpu_ticks;
    uint64_t start_tick;
    char name[32];
    uint32_t session_id;
    uint32_t session_kind;
    uint32_t reserved[2];
};
_Static_assert(sizeof(struct ciuki_proc_record) == 80, "proc record");
_Static_assert(sizeof(struct ciuki_proc_session_record) == 96, "proc session record");
_Static_assert(__builtin_offsetof(struct ciuki_proc_session_record, session_id) == 80, "proc session record session");
_Static_assert(__builtin_offsetof(struct ciuki_proc_record, cpu_ticks) == 32, "proc record ticks");
_Static_assert(__builtin_offsetof(struct ciuki_proc_record, name) == 48, "proc record name");
/* fx-b2acc: call 70 with edx = CIUKI_PROC_LIST_CREATORS answers records of
 * this third layout: the session record's 96 bytes (version 3, size 112),
 * then the processes that created this one as they were when it was created,
 * nearest first: creators[0] started it, creators[1] started creators[0],
 * and so on; 0 ends the list and the supervisor is 1. Unlike ppid, which
 * names the supervisor once the creator has ended, they never change:
 * Windows decides what a process inherits from the one that started it when
 * it is created (SetForegroundWindow: "The calling process was started by
 * the foreground process"), and a setup program that starts its own copy and
 * ends is the usual case. A PID is used once in a boot, so an ended creator
 * is never mistaken for a later process. CIUKI_PROC_LIST_SESSIONS may be set
 * with it and changes nothing; a kernel before fx-b2acc answers EINVAL. */
#define CIUKI_PROC_LIST_CREATORS 2u
#define CIUKI_PROC_CREATOR_VERSION 3u
#define CIUKI_PROC_CREATORS 4u
struct ciuki_proc_creator_record {
    uint32_t version;
    uint32_t size;
    uint32_t pid;
    uint32_t ppid;
    uint32_t pgid;
    uint32_t state;
    uint32_t threads;
    uint32_t resident_pages;
    uint64_t cpu_ticks;
    uint64_t start_tick;
    char name[32];
    uint32_t session_id;
    uint32_t session_kind;
    uint32_t reserved[2];
    uint32_t creators[CIUKI_PROC_CREATORS];
};
_Static_assert(sizeof(struct ciuki_proc_creator_record) == 112, "proc creator record");
_Static_assert(__builtin_offsetof(struct ciuki_proc_creator_record, session_id) == 80, "proc creator record session");
_Static_assert(__builtin_offsetof(struct ciuki_proc_creator_record, creators) == 96, "proc creator record creators");

struct ciuki_timespec {
    int64_t tv_sec; /* 0 */
    int32_t tv_nsec; /* 8 */
    uint32_t reserved; /* 12 */
};

struct ciuki_timeval {
    int64_t tv_sec; /* 0 */
    int32_t tv_usec; /* 8 */
    uint32_t reserved; /* 12 */
};

struct ciuki_stat {
    uint32_t st_dev; /* 0 */
    uint32_t st_mode; /* 4 */
    uint64_t st_ino; /* 8 */
    uint32_t st_nlink; /* 16 */
    uint32_t st_uid; /* 20 */
    uint32_t st_gid; /* 24 */
    uint32_t st_rdev; /* 28 */
    int64_t st_size; /* 32 */
    int32_t st_blksize; /* 40 */
    uint32_t reserved; /* 44 */
    int64_t st_blocks; /* 48 */
    struct ciuki_timespec st_atim; /* 56 */
    struct ciuki_timespec st_mtim; /* 72 */
    struct ciuki_timespec st_ctim; /* 88 */
};

/* Namespace aliases retain their folder/file type. Recursive walkers skip
 * these entries; this flag is never an on-disk FAT attribute. */
#define CIUKI_DIRENT_VIEW 1u
/* fx-ntfswrite round 4: the entry is an NTFS file or folder with
 * FILE_ATTRIBUTE_COMPRESSED or FILE_ATTRIBUTE_ENCRYPTED (Windows XP shows
 * them in colour); never set on FAT. */
#define CIUKI_DIRENT_COMPRESSED 2u
#define CIUKI_DIRENT_ENCRYPTED 4u
/* fx-ntfsbeta: an NTFS reparse point (a junction, a symbolic link). Its
 * content is never opened: it is renamed, deleted (a folder with rmdir, as
 * a leaf) and reported, never entered; recursive walkers treat it as one
 * item. file_info GET reports CIUKI_FILE_ATTRIBUTE_REPARSE_POINT for it. */
#define CIUKI_DIRENT_REPARSE 8u
struct ciuki_dirent {
    uint64_t d_ino; /* 0 */
    int64_t d_off; /* 8 */
    uint16_t d_reclen; /* 16 */
    uint16_t d_namlen; /* 18 */
    uint8_t d_type; /* 20 */
    uint8_t d_attributes; /* 21: G6 CIUKI_ATTR_* of the entry, 0 when none */
    uint8_t d_flags; /* 22: CIUKI_DIRENT_* */
    uint8_t reserved[1]; /* 23 */
    char d_name[768]; /* 24 */
    uint64_t d_size; /* 792: enumeration metadata, no allocation-chain walk */
    int64_t d_mtime; /* 800: Unix seconds, zero when unavailable */
};

/* G6: FAT attributes, times and MS-DOS name through the native file API,
 * call 98 file_info(B=path, C=record, D=sizeof(record)); 0 or -errno.
 * GET fills every field the object has and reports them in mask; SET
 * changes only the mask fields (ATTRIBUTES, CREATED, ACCESSED, MODIFIED) in
 * one directory-entry publication. Times are Unix seconds through the same
 * FAT conversion as stat; FAT keeps created to 10 ms, modified to 2 s and
 * accessed to the day (Microsoft "File Times"). attributes are the FAT
 * byte (Microsoft FAT 1.03 p. 23): SET accepts READONLY|HIDDEN|SYSTEM|
 * ARCHIVE plus the object's own DIRECTORY bit. Errors: EINVAL (version,
 * size, operation, mask, attribute bits, a time outside 1980-2107, a
 * volume root), ENOENT/ENOTDIR/ENAMETOOLONG (path), EFAULT, EROFS (CD,
 * NTFS, write-protected or read-only FAT volume), EOPNOTSUPP (device and
 * synthetic nodes), EIO (medium gone). Win32 GetFileAttributes/SetFile-
 * Attributes/GetFileTime/SetFileTime and DOS INT 21h AX=4300h/4301h and
 * AX=5700h/5701h read and write the same directory entry. */
#define CIUKI_FILE_INFO_VERSION 1u
#define CIUKI_FILE_INFO_GET 0u
#define CIUKI_FILE_INFO_SET 1u
/* Read-only unlink preflight: zero payload, same subject/lease/sharing and
 * file restrictions as unlink. No reservation; unlink checks again. */
#define CIUKI_FILE_INFO_CHECK_REMOVE 2u
/* Atomic cleanup deletion, call 98 with ciuki_file_remove. Compare the
 * snapshot and refuse all open/mapped/legacy identities under the same
 * writer reservation as removal. EAGAIN = changed; EBUSY = in use. */
#define CIUKI_FILE_INFO_REMOVE_MATCH 3u
struct ciuki_file_remove {
    uint32_t version;
    uint32_t size;
    uint32_t operation;
    uint32_t attributes;
    uint32_t device;
    uint32_t mode;
    uint64_t inode;
    uint64_t file_size;
    int64_t modified;
};
#define CIUKI_ATTR_READONLY 0x01u
#define CIUKI_ATTR_HIDDEN 0x02u
#define CIUKI_ATTR_SYSTEM 0x04u
#define CIUKI_ATTR_DIRECTORY 0x10u
#define CIUKI_ATTR_ARCHIVE 0x20u
#define CIUKI_ATTR_SETTABLE 0x27u
/* fx-ntfswrite round 3: FILE_ATTRIBUTE_COMPRESSED. GET reports it on NTFS;
 * SET changes it only through CIUKI_FILE_INFO_COMPRESSION (the ATTRIBUTES
 * mask ignores it, as SetFileAttributes does). */
#define CIUKI_ATTR_COMPRESSED 0x800u
/* fx-ntfswrite round 4: FILE_ATTRIBUTE_ENCRYPTED, reported only by the
 * native listing (CIUKI_DIRENT_ENCRYPTED) for callers that keep Win32
 * attribute words; never accepted by SET. */
#define CIUKI_ATTR_ENCRYPTED 0x4000u
#define CIUKI_FILE_INFO_ATTRIBUTES 1u
#define CIUKI_FILE_INFO_CREATED 2u
#define CIUKI_FILE_INFO_ACCESSED 4u
#define CIUKI_FILE_INFO_MODIFIED 8u
#define CIUKI_FILE_INFO_SHORT_NAME 16u
#define CIUKI_FILE_INFO_ALLOCATED 32u
/* fx-ntfswrite round 3: SET only. COMPRESSION compresses (attributes has
 * CIUKI_ATTR_COMPRESSED) or uncompresses the object in place, as Windows'
 * FSCTL_SET_COMPRESSION: a folder only marks what new files become, a
 * file's data is converted; EOPNOTSUPP on volumes without compression.
 * COMPRESSION_FORCE (with COMPRESSION) compresses a file already marked
 * again (COMPACT /F). Neither is part of CIUKI_FILE_INFO_SETTABLE (the
 * metadata fields), so a mask built from it never converts data. */
#define CIUKI_FILE_INFO_COMPRESSION 64u
#define CIUKI_FILE_INFO_COMPRESSION_FORCE 128u
#define CIUKI_FILE_INFO_SETTABLE 15u
#define CIUKI_FILE_INFO_READ_ONLY_MEDIUM 1u
#define CIUKI_FILE_INFO_VOLUME_ROOT 2u
#define CIUKI_FILE_ATTRIBUTE_REPARSE_POINT 0x400u /* Win32 namespace annotation, never a FAT bit; fx-ntfsbeta: also GET of an NTFS reparse point */
#define CIUKI_FILE_INFO_NAMESPACE_VIEW 4u /* GET: final component is an alias */
#define CIUKI_FILE_INFO_COMPRESSIBLE 8u /* GET, fx-ntfswrite round 3: COMPRESSION works here (writable NTFS, clusters <= 4 KB) */
#define CIUKI_SHORT_NAME_MAX 16u
struct ciuki_file_info {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t operation; /* 8 */
    uint32_t mask; /* 12 */
    uint32_t attributes; /* 16 */
    uint32_t flags; /* 20: GET output */
    uint64_t file_size; /* 24 */
    uint64_t allocated; /* 32: bytes in whole clusters ("size on disk") */
    int64_t created; /* 40 */
    int64_t accessed; /* 48 */
    int64_t modified; /* 56 */
    uint32_t created_ms; /* 64: 0-999 past created */
    uint32_t reserved; /* 68 */
    char short_name[16]; /* 72: 8.3 alias, NUL terminated */
};
/* fx-ntfswrite round 4: compression changes in bounded steps, call 98 with
 * struct ciuki_compression_step (operation COMPRESSION_STEP), so a caller
 * shows progress and can stop (Windows XP "Applying attributes..." with
 * Cancel) and the namespace lock is never held for a whole large file. One
 * call converts at most `units` compression units (0: STEP_UNITS, capped at
 * STEP_UNITS_MAX) from byte `position` (0 on the first call; then the
 * position the previous call returned) and returns the next position, the
 * bytes the conversion covers (`total`) and STEP_DONE in `state` once the
 * object is in the requested state. Stopping between calls leaves a
 * consistent object: units already converted stay so and
 * CIUKI_ATTR_COMPRESSED tells the real state (a compression marks the file
 * compressed in its first call, an uncompression clears it in its last). A
 * folder, a resident or empty file is done in one call. flags: COMPRESS
 * (else uncompress) and FORCE (COMPACT /F, with COMPRESS). Same rights and
 * errors as SET with CIUKI_FILE_INFO_COMPRESSION (EOPNOTSUPP on FAT, exFAT,
 * CD and network volumes; EROFS on read-only media). */
#define CIUKI_FILE_INFO_COMPRESSION_STEP 4u
#define CIUKI_COMPRESSION_STEP_COMPRESS 1u
#define CIUKI_COMPRESSION_STEP_FORCE 2u
#define CIUKI_COMPRESSION_STEP_DONE 1u
#define CIUKI_COMPRESSION_STEP_UNITS 32u
#define CIUKI_COMPRESSION_STEP_UNITS_MAX 256u
struct ciuki_compression_step {
    uint32_t version; /* 0: CIUKI_FILE_INFO_VERSION */
    uint32_t size; /* 4: sizeof(struct ciuki_compression_step) */
    uint32_t operation; /* 8: CIUKI_FILE_INFO_COMPRESSION_STEP */
    uint32_t flags; /* 12: CIUKI_COMPRESSION_STEP_COMPRESS, _FORCE */
    uint64_t position; /* 16: in/out, byte offset of the next step */
    uint64_t total; /* 24: out, bytes the conversion covers */
    uint32_t units; /* 32: in, compression units at most */
    uint32_t state; /* 36: out, CIUKI_COMPRESSION_STEP_DONE */
};
/* fx-inuse: what keeps a file or folder "in use", call 98 with struct
 * ciuki_file_holder (operation HOLDER), so a refused move or delete can name
 * it (Windows 98 Explorer: "Cannot move: the folder is in use"). The kernel
 * reports the first live reference at or below the object that a policy-
 * boundary rename refuses with EBUSY: an open description that is not only a
 * change notification (OPEN), a process's current directory (CWD), an open
 * DOS/Win32/kernel legacy-table file (LEGACY) or a legacy table's current
 * directory (LEGACY_CWD), a delete-pending object (DELETE), a reference of an
 * operation in flight (REFERENCE), a restart pin (PIN), or ERROR when the
 * on-disk walk failed (the rename then refuses too). NONE: nothing holds it.
 * owner is the opener class; pid and process name the holder only for the
 * same user, an administrator or SYSTEM (0 and empty otherwise, and for
 * kernel and DOS VM holders); object is the held entry's name. Read-only:
 * READ through the subject's resolver; ENOENT/ENOTDIR/EACCES as stat. */
#define CIUKI_FILE_INFO_HOLDER 5u
#define CIUKI_HOLDER_NONE 0u
#define CIUKI_HOLDER_OPEN 1u
#define CIUKI_HOLDER_CWD 2u
#define CIUKI_HOLDER_LEGACY 3u
#define CIUKI_HOLDER_LEGACY_CWD 4u
#define CIUKI_HOLDER_DELETE 5u
#define CIUKI_HOLDER_REFERENCE 6u
#define CIUKI_HOLDER_PIN 7u
#define CIUKI_HOLDER_ERROR 8u
#define CIUKI_HOLDER_OWNER_UNKNOWN 0u
#define CIUKI_HOLDER_OWNER_NATIVE 1u
#define CIUKI_HOLDER_OWNER_WIN32 2u
#define CIUKI_HOLDER_OWNER_DOS 3u
#define CIUKI_HOLDER_OWNER_KERNEL 4u
struct ciuki_file_holder {
    uint32_t version; /* 0: CIUKI_FILE_INFO_VERSION */
    uint32_t size; /* 4: sizeof(struct ciuki_file_holder) */
    uint32_t operation; /* 8: CIUKI_FILE_INFO_HOLDER */
    uint32_t kind; /* 12: out, CIUKI_HOLDER_* */
    uint32_t pid; /* 16: out, 0 when not reported */
    uint32_t owner; /* 20: out, CIUKI_HOLDER_OWNER_* */
    char process[32]; /* 24: out, NUL terminated */
    char object[48]; /* 56: out, NUL terminated */
};
/* fx-ntfsreparse: what a junction or symbolic link points to, call 98 with
 * struct ciuki_file_link (operation LINK), for the Files Properties sheet.
 * The path names the link itself (it is not followed, as stat). tag is the
 * reparse tag (IO_REPARSE_TAG_MOUNT_POINT A0000003h, IO_REPARSE_TAG_SYMLINK
 * A000000Ch, or another tag, kind OTHER, whose data is not interpreted);
 * target is the link's print name as Windows stores it ("E:\Games",
 * "..\Save", "Volume{GUID}\Data"); path is the native path the link leads
 * to ("/mnt/e/Games") when flags has REACHABLE (the target exists and the
 * caller may reach it), empty otherwise. Errors: EINVAL (record, or the
 * object is no reparse point), ENOENT/ENOTDIR/EACCES as stat, EIO. */
#define CIUKI_FILE_INFO_LINK 6u
#define CIUKI_LINK_OTHER 0u
#define CIUKI_LINK_JUNCTION 1u
#define CIUKI_LINK_SYMBOLIC 2u
#define CIUKI_LINK_RELATIVE 1u   /* flags: a relative symbolic link */
#define CIUKI_LINK_REACHABLE 2u  /* flags: path names the target */
#define CIUKI_LINK_TEXT 780u
struct ciuki_file_link {
    uint32_t version; /* 0: CIUKI_FILE_INFO_VERSION */
    uint32_t size; /* 4: sizeof(struct ciuki_file_link) */
    uint32_t operation; /* 8: CIUKI_FILE_INFO_LINK */
    uint32_t tag; /* 12: out, reparse tag */
    uint32_t kind; /* 16: out, CIUKI_LINK_OTHER, _JUNCTION, _SYMBOLIC */
    uint32_t flags; /* 20: out, CIUKI_LINK_RELATIVE, _REACHABLE */
    char target[780]; /* 24: out, UTF-8, NUL terminated */
    char path[780]; /* 804: out, UTF-8, NUL terminated */
};

/* G14: startup recovery (docs/design/startup-recovery.md), syscall 99
 * (CIUKI_SYS_RECOVERY): EBX=operation, ECX=record, EDX=exact record size;
 * 0 or -errno. STATUS and REPORT are open to every process; SET, ENABLE and
 * SCANDISK need the recovery authority (desktop, Control Panel, Terminal,
 * ScanDisk and System Configuration started by the desktop): EPERM
 * otherwise. Class bits name driver classes the start can skip; SET
 * replaces `disabled` (selective startup) and `request` from the record;
 * ENABLE lets the Automatic Skip Driver agent load the classes in
 * `skipped` again. Changes apply at the next start (ENODEV: no boot-status
 * sector on this system volume). SCANDISK checks a mounted FAT drive
 * (EINVAL drive, ENODEV not FAT, EBUSY in use by another check); with FIX
 * and errors on a fixed volume the repair is scheduled for the next start
 * (SCHEDULED). REPORT returns the check that ran at this start (RAN clear:
 * none). boot_flags are this start's CIUKI_BOOT_* bits. */
#define CIUKI_RECOVERY_VERSION 1u
#define CIUKI_RECOVERY_STATUS 0u
#define CIUKI_RECOVERY_SET 1u
#define CIUKI_RECOVERY_ENABLE 2u
#define CIUKI_RECOVERY_SCANDISK 3u
#define CIUKI_RECOVERY_REPORT 4u
#define CIUKI_RECOVERY_SCAN_PROGRESS 14u
/* Live fixed-volume integrity gate. QUERY is unprivileged. SKIP and START
 * require administrator/SYSTEM and storage broker permission. SKIP omits the
 * repair, not the read-only consistency proof: SKIPPED with percent 100 is a
 * writable volume whose dirty indication is kept for the next start (Windows
 * 98 AutoScan); a failed proof is FAILED. START repairs a skipped, running,
 * failed or never-started check of a read-only volume; it never overrides a
 * hard read-only cause. No disk I/O is performed by these controls; the
 * storage worker owns bounded steps. */
#define CIUKI_SCAN_PROGRESS_VERSION 1u
#define CIUKI_SCAN_QUERY 0u
#define CIUKI_SCAN_SKIP 1u
#define CIUKI_SCAN_START 2u
#define CIUKI_SCAN_IDLE 0u
#define CIUKI_SCAN_CHECKING 1u
#define CIUKI_SCAN_SKIPPED 2u
#define CIUKI_SCAN_READY 3u
#define CIUKI_SCAN_FAILED 4u
struct ciuki_scan_progress {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t drive; /* 8: 0 = A: */
    uint32_t action; /* 12: QUERY, SKIP, START */
    uint32_t state; /* 16: IDLE, CHECKING, SKIPPED, READY, FAILED */
    uint32_t percent; /* 20: monotonic per check, 100 only after write admission */
    uint32_t elapsed_ms; /* 24: wall time since this check started */
    int32_t result; /* 28: 0 or negative filesystem error */
};
_Static_assert(sizeof(struct ciuki_scan_progress)==32,"ScanDisk progress ABI");
#define CIUKI_RECOVERY_VALID 1u
#define CIUKI_RECOVERY_AUTHORITY 2u
#define CIUKI_RECOVERY_COMPLETE 4u
#define CIUKI_RECOVERY_CLASSES 8u
#define CIUKI_RECOVERY_DISPLAY 0x01u
#define CIUKI_RECOVERY_SOUND 0x02u
#define CIUKI_RECOVERY_NETWORK 0x04u
#define CIUKI_RECOVERY_USB 0x08u
#define CIUKI_RECOVERY_PORTS 0x10u
#define CIUKI_RECOVERY_POWER 0x20u
#define CIUKI_RECOVERY_STARTUP 0x40u
#define CIUKI_RECOVERY_CLASS_MASK 0x7Fu
#define CIUKI_RECOVERY_REQ_SCANDISK 1u
#define CIUKI_RECOVERY_REQ_THOROUGH 2u
#define CIUKI_RECOVERY_REQ_MENU 4u
#define CIUKI_BOOT_SAFE_MODE 0x00000001u
#define CIUKI_BOOT_VERBOSE 0x00000800u
#define CIUKI_BOOT_HW_CHECK 0x00002000u
#define CIUKI_BOOT_FAILED 0x00008000u
#define CIUKI_BOOT_STEP 0x00010000u
#define CIUKI_BOOT_CMD_ONLY 0x00020000u
#define CIUKI_BOOT_SAFE_STORAGE 0x00040000u
#define CIUKI_BOOT_SCANDISK 0x00080000u
#define CIUKI_BOOT_SCANDISK_SKIP 0x00100000u
#define CIUKI_BOOT_MENU_SHOWN 0x00400000u
#define CIUKI_BOOT_SKIP_SHIFT 24u
struct ciuki_recovery_status {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t flags; /* 8: CIUKI_RECOVERY_VALID/AUTHORITY/COMPLETE */
    uint32_t boot_flags; /* 12: this start's CIUKI_BOOT_* */
    uint8_t disabled; /* 16: classes off by selective startup */
    uint8_t skipped; /* 17: classes skipped by the ASD agent */
    uint8_t newly_skipped; /* 18: skipped at this start */
    uint8_t request; /* 19: CIUKI_RECOVERY_REQ_* for the next start */
    uint8_t failures; /* 20: consecutive failed starts before this one */
    uint8_t blamed; /* 21: classes active when the last start failed */
    uint8_t active; /* 22: activations in progress */
    uint8_t reserved; /* 23 */
    uint8_t fail_count[8]; /* 24: per class */
    uint32_t boots; /* 32 */
    uint32_t completed; /* 36 */
    uint32_t skipped_at[8]; /* 40: boot number of each ASD skip */
};
_Static_assert(sizeof(struct ciuki_recovery_status) == 72, "recovery status ABI");
/* fx-hangdiag: how the previous boot ended and what the lockup detectors
 * saw in this one (call 99, op HANG, open to every process; EDX = exact
 * size, version/size filled by the caller). end: CIUKI_HANG_END_*; phase:
 * 0 kernel start, 1 driver startup, 2 desktop, 3 3D, 4 full-screen DOS,
 * 5 sleep/resume, 6 shutdown, 7 restart; event: 0 none, 1 scheduler stall,
 * 2 hard lockup, 3 graphics engine hang, 4 fatal error. text is the
 * English summary ("hardware watchdog reset after 3D (quake3.e), hard
 * lockup (interrupts off)"). docs/validation/fx-hangdiag.md. */
#define CIUKI_RECOVERY_HANG 15u
#define CIUKI_HANG_VERSION 1u
#define CIUKI_HANG_VALID 0x0001u
#define CIUKI_HANG_TCO 0x0002u
#define CIUKI_HANG_NMI 0x0004u
#define CIUKI_HANG_BOOT_STS 0x0008u
#define CIUKI_HANG_END_UNKNOWN 0u
#define CIUKI_HANG_END_CLEAN 1u
#define CIUKI_HANG_END_WATCHDOG 2u
#define CIUKI_HANG_END_UNCLEAN 3u
#define CIUKI_HANG_TEXT_MAX 128u
struct ciuki_hang_report {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t flags; /* 8: CIUKI_HANG_VALID/TCO/NMI/BOOT_STS */
    uint32_t end; /* 12: CIUKI_HANG_END_* of the previous boot */
    uint32_t phase; /* 16: what the previous boot was doing */
    uint32_t event; /* 20: what the previous boot detected */
    uint32_t lockups; /* 24: hard-lockup episodes of this boot */
    uint32_t stalls; /* 28: scheduler stall episodes of this boot */
    char text[128]; /* 32: CIUKI_HANG_TEXT_MAX, NUL terminated */
};
_Static_assert(sizeof(struct ciuki_hang_report) == 160, "hang report ABI");
/* fx-hangdiag2: a deliberate lockup that qualifies the hang detectors on the
 * hardware (call 99, op HANG_PROVOKE, EDX = kind, ECX unused; administrator,
 * EPERM otherwise). The kernel writes dirty data with the standby flush
 * (mounts kept: the next start sees an improper shutdown) and flushes the
 * network log, then never returns; ENODEV without an armed TCO reset
 * (nothing would end the hang), EBUSY, ENOTSUP, ETIMEDOUT or EIO when the
 * flush did not complete, EINVAL for an unknown kind, ENOSYS without the
 * detectors. SOFT: interrupts on and no scheduling point (stall dump at
 * 10 s, TCO kicks withheld at 30 s, reset about 60 s); HARD: interrupts off
 * (NMI report at 10 s where the detector runs, reset about 30 s after the
 * last kick). docs/validation/fx-hangdiag.md. */
#define CIUKI_RECOVERY_HANG_PROVOKE 16u
#define CIUKI_HANG_PROVOKE_SOFT 1u
#define CIUKI_HANG_PROVOKE_HARD 2u
/* fx-hungdump: the task-state dump (call 99, op TASK_DUMP; ECX = record,
 * EDX = exact record size, version/size filled by the caller;
 * administrators, EPERM otherwise). The kernel writes the dump's text, one
 * "[hungtask] ..." record per line (docs/validation/fx-hungdump.md), to
 * `buffer` (at most `bytes`; NUL-terminated when it fits) and returns its
 * length in `bytes` and the whole length in `total`. BLOCKED lists only the
 * tasks in a dependent wait, as Alt+SysRq+W (Linux show-blocked-tasks);
 * otherwise every task, as Alt+SysRq+T (show-task-states). LOG also writes
 * it to the serial line, the boot log and the network log when the log
 * gate admits it (one logged dump every 5 s; LOGGED says it was). EBUSY:
 * another dump is being written. hung and stalls count this boot's
 * hung-task and desktop-stall reports. ENOSYS: no detector. */
#define CIUKI_RECOVERY_TASK_DUMP 17u
#define CIUKI_TASK_DUMP_VERSION 1u
#define CIUKI_TASK_DUMP_BLOCKED 0x0001u
#define CIUKI_TASK_DUMP_LOG 0x0002u
#define CIUKI_TASK_DUMP_LOGGED 0x0100u
#define CIUKI_TASK_DUMP_TRUNCATED 0x0200u
#define CIUKI_TASK_DUMP_TEXT_MAX 65536u
struct ciuki_task_dump {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t flags; /* 8: BLOCKED, LOG in; LOGGED, TRUNCATED out */
    uint32_t buffer; /* 12: in, user address of the text */
    uint32_t bytes; /* 16: in capacity (at most TEXT_MAX), out bytes written */
    uint32_t total; /* 20: out, bytes of the whole dump */
    uint32_t tasks; /* 24: out, tasks in the dump */
    uint32_t blocked; /* 28: out, tasks in a dependent wait */
    uint32_t hung; /* 32: out, hung-task reports of this boot */
    uint32_t stalls; /* 36: out, desktop-stall reports of this boot */
    uint32_t reserved[2]; /* 40: zero */
};
_Static_assert(sizeof(struct ciuki_task_dump) == 48, "task dump ABI");
#define CIUKI_SCANDISK_VERSION 1u
#define CIUKI_SCANDISK_FIX 0x0001u
#define CIUKI_SCANDISK_THOROUGH 0x0002u
#define CIUKI_SCANDISK_FREE_LOST 0x0004u
#define CIUKI_SCANDISK_NO_COPY 0x0008u
#define CIUKI_SCANDISK_RAN 0x0100u
#define CIUKI_SCANDISK_AT_START 0x0200u
#define CIUKI_SCANDISK_ERRORS 0x0400u
#define CIUKI_SCANDISK_FIXED 0x0800u
#define CIUKI_SCANDISK_SCHEDULED 0x1000u
#define CIUKI_SCANDISK_DIRTY 0x2000u
#define CIUKI_SCANDISK_HARD_ERROR 0x4000u
#define CIUKI_SCANDISK_TRUNCATED 0x8000u
struct ciuki_scandisk {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t drive; /* 8: 0 = A: */
    uint32_t flags; /* 12: FIX/THOROUGH/FREE_LOST/NO_COPY in, RAN.. out */
    int32_t result; /* 16: 0 or -errno of the check */
    uint32_t fat_type; /* 20: 12, 16 or 32 */
    uint32_t cluster_bytes; /* 24 */
    uint32_t clusters; /* 28 */
    uint32_t free_clusters; /* 32 */
    uint32_t bad_clusters; /* 36 */
    uint32_t directories; /* 40 */
    uint32_t files; /* 44 */
    uint32_t directory_clusters; /* 48 */
    uint32_t file_clusters; /* 52 */
    uint32_t lost_chains; /* 56 */
    uint32_t lost_clusters; /* 60 */
    uint32_t salvaged_files; /* 64: FILEnnnn.CHK written */
    uint32_t crosslinked_files; /* 68 */
    uint32_t crosslinks_fixed; /* 72 */
    uint32_t invalid_chains; /* 76: bad links and cycles ended */
    uint32_t size_mismatches; /* 80: sizes beyond the chain adjusted */
    uint32_t invalid_entries; /* 84: reserved attribute bits cleared */
    uint32_t fat_mismatches; /* 88: sectors of the other FAT copy rewritten */
    uint32_t excess_tails; /* 92: chains longer than the size, left to the FAT repair */
    uint32_t surface_sectors; /* 96: data sectors read by THOROUGH */
    uint32_t bad_sectors; /* 100 */
    uint32_t bad_marked; /* 104: free clusters marked bad */
    uint32_t relocated; /* 108: used clusters moved off bad sectors */
    uint32_t unreadable_system; /* 112: boot/FAT/root sectors that failed */
    uint32_t elapsed_ms; /* 116 */
    char found[16]; /* 120: FOUND.nnn of the salvaged files */
    char first_problem[64]; /* 136: path of the first damaged entry */
};
_Static_assert(sizeof(struct ciuki_scandisk) == 200, "ScanDisk report ABI");
/* ---- sec-sysvc: SYSTEM services on call 99 (user-security-kernel.md
 * "SYSTEM services and logs", K-Q4). The kernel checks the caller's retained
 * subject, then acts as SYSTEM on fixed targets; a caller-chosen input is read
 * as the caller and no SYSTEM descriptor is handed out. EPERM: not an
 * administrator (or SYSTEM). EDX is the exact record size.
 * BOOT_CONFIG SET (administrators): C:\SYSTEM\BOOT.CFG becomes `length`
 * bytes of `text` (printable ASCII, tab, CR, LF; the loader's 127 at most);
 * the previous text is restored when the write fails.
 * LOG: MACHINE scope is C:\SYSTEM\LOGS. LIST and READ are for administrators
 * (Event Viewer model); its files are written by SYSTEM, except APPEND of the
 * maintenance reports SCANDISK.LOG and SFC.LOG by an administrator. USER scope
 * is the caller's own log folder, <profile>\Local Settings\Application Data\
 * CiukiOS\Logs, listed, read and written as the caller; a session without a
 * profile (the interim administrator session of a first boot) uses
 * C:\SYSTEM\LOGS\Users\u<8 hex uid>. Names are 8.3 of [A-Za-z0-9_-]; MACHINE
 * names may also be Users/u<8 hex>/NAME. LIST returns the index-th file
 * (ENOENT past the last); READ copies `bytes` (at most DATA_MAX) from
 * `offset`; APPEND starts the file over when it would pass `limit`; REPLACE
 * rewrites it. `total` returns the file size.
 * DRIVER_PACK (administrators): INSTALL copies the files named by the sealed
 * package manifest (the exact manifest.ndp image) from `root`, read as the
 * caller, into C:\SYSTEM\DRIVERS\<package>, verifying every byte; REMOVE
 * deletes the adapter's installed package once its host is stopped. The
 * result is 0 or -errno; `reason` says what happened in words.
 * SFC_RESTORE (administrators): System File Checker's "Restore file" for any
 * file of the sealed baseline C:\SYSTEM\SFC.LST: `source` + `path`, read as
 * the caller, must have the baseline's size and SHA-256 (EILSEQ otherwise;
 * ENOENT: not in the baseline); the current file is first copied to
 * C:\SYSTEM\Helpdesk\SFC, then the original replaces it in one rename. */
#define CIUKI_RECOVERY_BOOT_CONFIG 5u
#define CIUKI_RECOVERY_LOG 6u
#define CIUKI_RECOVERY_DRIVER_PACK 7u
#define CIUKI_RECOVERY_SFC_RESTORE 8u
#define CIUKI_BOOT_CONFIG_VERSION 1u
#define CIUKI_BOOT_CONFIG_SET 1u
#define CIUKI_BOOT_CONFIG_MAX 127u
struct ciuki_boot_config {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t action; /* 8: CIUKI_BOOT_CONFIG_SET */
    uint32_t length; /* 12: bytes of text */
    char text[128]; /* 16 */
};
_Static_assert(sizeof(struct ciuki_boot_config) == 144, "boot configuration ABI");
#define CIUKI_SYSTEM_LOG_VERSION 1u
#define CIUKI_SYSTEM_LOG_LIST 1u
#define CIUKI_SYSTEM_LOG_READ 2u
#define CIUKI_SYSTEM_LOG_APPEND 3u
#define CIUKI_SYSTEM_LOG_REPLACE 4u
#define CIUKI_SYSTEM_LOG_MACHINE 1u
#define CIUKI_SYSTEM_LOG_USER 2u
#define CIUKI_SYSTEM_LOG_NAME_MAX 48u
#define CIUKI_SYSTEM_LOG_DATA_MAX 65536u
#define CIUKI_SYSTEM_LOG_LIMIT 65536u
#define CIUKI_SYSTEM_LOG_LIMIT_MAX 1048576u
struct ciuki_system_log {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t action; /* 8: CIUKI_SYSTEM_LOG_* */
    uint32_t scope; /* 12: MACHINE or USER */
    uint32_t index; /* 16: LIST */
    uint32_t offset; /* 20: READ */
    uint32_t buffer; /* 24: READ, APPEND, REPLACE: data address */
    uint32_t bytes; /* 28: READ: capacity in, bytes out; APPEND, REPLACE: bytes */
    uint32_t total; /* 32: out: the file's size */
    uint32_t limit; /* 36: APPEND: 0 is CIUKI_SYSTEM_LOG_LIMIT */
    uint32_t reserved[2]; /* 40 */
    char name[48]; /* 48: NUL terminated; LIST returns it */
};
_Static_assert(sizeof(struct ciuki_system_log) == 96, "system log ABI");
#define CIUKI_DRIVER_PACK_JOB_VERSION 1u
#define CIUKI_DRIVER_PACK_INSTALL 1u
#define CIUKI_DRIVER_PACK_REMOVE 2u
#define CIUKI_DRIVER_PACK_MANIFEST_BYTES 4194304u /* the largest NDP record (v8, fx-ndis round 14: variable-length private values and effects; earlier versions are shorter) */
#define CIUKI_DRIVER_PACK_SOURCE_BYTES 192u
#define CIUKI_DRIVER_PACK_FILES 32u
struct ciuki_driver_pack_job {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t action; /* 8: INSTALL or REMOVE */
    uint32_t manifest; /* 12: INSTALL: address of the sealed manifest image */
    uint32_t manifest_bytes; /* 16: exact versioned extent, at most CIUKI_DRIVER_PACK_MANIFEST_BYTES */
    uint32_t sources; /* 20: INSTALL: one 192-byte path per manifest file, relative to root */
    uint32_t source_bytes; /* 24: file count times 192 */
    uint32_t reserved; /* 28 */
    uint32_t bus; /* 32: REMOVE: the adapter */
    uint32_t slot; /* 36 */
    uint32_t function; /* 40 */
    uint32_t vendor; /* 44 */
    uint32_t device; /* 48 */
    uint32_t sub_vendor; /* 52 */
    uint32_t sub_device; /* 56 */
    uint32_t revision; /* 60 */
    char root[256]; /* 64: INSTALL: the package folder, a native path */
    char reason[160]; /* 320: out: the outcome in words */
};
_Static_assert(sizeof(struct ciuki_driver_pack_job) == 480, "driver pack job ABI");
#define CIUKI_SFC_RESTORE_VERSION 1u
struct ciuki_sfc_restore {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t reserved[2]; /* 8 */
    char path[160]; /* 16: the baseline path, as /System/VMM.ELF */
    char source[256]; /* 176: the folder holding the originals, a native path */
};
_Static_assert(sizeof(struct ciuki_sfc_restore) == 432, "SFC restore ABI");
/* Administrator-only Windows Setup job. Only a file in the SYSTEM-sealed
 * SETUP.LST is accepted. ADD reads source as the caller and checks the sealed
 * size/hash; REMOVE preserves modified files. SYSTEM mutates the file and
 * its removed-component verification bit in sealed SFC.CMP. No descriptor
 * or general baseline-edit capability is returned. */
#define CIUKI_RECOVERY_COMPONENT 12u
/* fx-ota: CiukiOS update packages (docs/design/ciukios-update.md 7), call 99
 * op UPDATE. Mutations require administrator or SYSTEM authority; STATUS
 * is read-only for every session. STAGE
 * reads `path` (a .cup package) as the caller, verifies its signature and
 * every file hash as SYSTEM, stages it under C:\SYSTEM\UPDATE and applies
 * live when no boot component or file holder requires deferral. RETRY checks
 * holders again. Pending sets wait for a user-approved normal restart.
 * Errors: EILSEQ bad signature/hash, ESTALE built for another installed
 * version or base image, EBUSY pending/unconfirmed transaction, ENOSPC.
 * Version 2 appends progress and component fields; the 640-byte version-1
 * prefix remains accepted. New applications use the 1172-byte record.
 * CONFIRM settles an ARMED version (Last Known Good: the rollback set stays
 * selectable); CANCEL removes a staged package; ROLLBACK asks the loader for
 * the previous version at the next start (ENOENT without a rollback set).
 * `reason` receives the outcome in words. identity = SHA-256 of the installed
 * C:\SYSTEM\SFC.LST; base = SHA-256 of the base image once a package said it. */
#define CIUKI_RECOVERY_UPDATE 13u
#define CIUKI_UPDATE_VERSION 2u
#define CIUKI_UPDATE_STATUS 0u
#define CIUKI_UPDATE_STAGE 1u
#define CIUKI_UPDATE_CONFIRM 2u
#define CIUKI_UPDATE_CANCEL 3u
#define CIUKI_UPDATE_ROLLBACK 4u
#define CIUKI_UPDATE_RETRY 5u
#define CIUKI_UPDATE_PHASE_IDLE 0u
#define CIUKI_UPDATE_PHASE_VERIFY 1u
#define CIUKI_UPDATE_PHASE_COPY 2u
#define CIUKI_UPDATE_PHASE_FINALIZE 3u
#define CIUKI_UPDATE_PHASE_PENDING 4u
#define CIUKI_UPDATE_PHASE_DONE 5u
#define CIUKI_UPDATE_PHASE_FAILED 6u
#define CIUKI_UPDATE_FLAG_LIVE 16u
#define CIUKI_UPDATE_FLAG_RESTART 32u
#define CIUKI_UPDATE_FLAG_BUSY 64u
#define CIUKI_UPDATE_STATE_NONE 0u
#define CIUKI_UPDATE_STATE_ARMED 1u
#define CIUKI_UPDATE_STATE_FALLBACK 2u
#define CIUKI_UPDATE_FLAG_PENDING 1u
#define CIUKI_UPDATE_FLAG_ROLLBACK_SET 2u
#define CIUKI_UPDATE_FLAG_TRIAL 4u
#define CIUKI_UPDATE_FLAG_HELD 8u    /* update_confirm=manual: waiting for CONFIRM */
struct ciuki_update_job {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t action; /* 8 */
    uint32_t flags; /* 12: out, CIUKI_UPDATE_FLAG_* */
    char path[256]; /* 16: STAGE: the package file, a native path */
    char identity[68]; /* 272: out */
    char base[68]; /* 340: out */
    char target[68]; /* 408: out: the pending package's target identity */
    char pending_version[48]; /* 476: out */
    uint32_t state; /* 524: out, CIUKI_UPDATE_STATE_* */
    uint32_t fails; /* 528: out: failed starts of the armed version */
    uint32_t limit; /* 532: out: starts before the automatic fallback */
    uint32_t generation; /* 536: out: updates applied on this installation */
    uint32_t pending_files; /* 540: out */
    char reason[96]; /* 544: out */
    uint32_t sequence; /* 640: update attempt in this boot */
    uint32_t phase; /* 644: CIUKI_UPDATE_PHASE_* */
    uint32_t progress; /* 648: phase progress, 0..100 */
    uint32_t restart_files; /* 652: static restart class count */
    char title[64]; /* 656: signed package title */
    char components[192]; /* 720: signed component descriptions */
    char in_use[256]; /* 912: programs to close, separated by semicolons */
    int32_t error; /* 1168: last update error, 0 on success */
};
_Static_assert(sizeof(struct ciuki_update_job) == 1172, "update job ABI");
/* fx-updatedist: CiukiOS Update's download cache and accepted feeds on call 99
 * op UPDATE_CACHE (docs/design/ciukios-update.md 14.5, fs/update_cache.c).
 * The sealed C:\SYSTEM\UPDATE holds one package download and the last feed
 * per channel; only the kernel writes there. INFO (every session) reports the
 * selected download and the channel's highest accepted feed sequence. FEED,
 * BEGIN, WRITE and CLEAR need a live administrator, SYSTEM or standard user
 * (Users group) subject; Guests are refused (EPERM). They never install
 * anything. `channel` must be the channel update.cfg configures ("beta" by
 * default; EINVAL otherwise). FEED takes `length` bytes of feed text at
 * `data` and its DER signature; the kernel verifies the signature over the
 * 22-byte domain "CiukiOS-update-feed-1" NUL and the text, refuses a
 * sequence lower than the channel's accepted one, or an equal one with other
 * bytes (ESTALE), and stores the feed. BEGIN selects the package
 * `sha256`/`total`/`name` (the same three resume the partial download;
 * ENOSPC without room for it and 16 MiB) only when the channel's accepted
 * feed offers exactly that package to this computer (its installed identity
 * and DOS image): ESTALE otherwise, ENOENT without an accepted feed; a
 * refused BEGIN leaves the cache as it was. WRITE appends `length` bytes
 * from `data` at `offset`, which must be the held count (ERANGE otherwise);
 * the last write checks the SHA-256 and the package signature (EILSEQ
 * removes the download). CLEAR removes the download; only an administrator
 * removes a complete one the feed still offers (EACCES). STAGE (round 2,
 * administrators and SYSTEM only, EPERM otherwise) installs the download:
 * `sha256` is the package the caller shows (the feed record it read), and the
 * kernel stages it only when the download is complete and is that package
 * and the channel's accepted feed still offers it to this computer (ENOENT
 * not downloaded, ESTALE another or a withdrawn package); it then runs as op
 * UPDATE STAGE of the cached file (signature, hashes, base identity, live or
 * restart), whose progress and result op UPDATE STATUS reports. EBUSY while
 * an update operation runs. `reason` says the outcome in words. The download
 * is /System/Update/Cache/PACKAGE.CUP (ciuki/update_feed.h) (round 7: no
 * session opens it, see below); op UPDATE STAGE (13) refuses any path inside that folder (round 3:
 * it is staged only through this STAGE). Round 3: FEED also refuses a feed
 * whose `expires` has passed by the kernel's clock when that clock is valid
 * (EINVAL). Round 4: a damaged line of the record of accepted feeds counts
 * only for its own channel: its readable sequence is that channel's floor
 * (FEED below it ESTALE, the same sequence accepted; BEGIN ENOENT and STAGE
 * ESTALE until a feed is accepted again); when the channel's floor cannot be
 * known (its sequence field damaged, or a line naming no channel while the
 * channel has no row) FEED, BEGIN and STAGE are refused (EIO) until REPAIR
 * (administrators and SYSTEM, EPERM otherwise) for `channel` ("" the
 * configured one) writes a floor-only row at the highest of its readable
 * sequences, the sequence the kernel saw for it in this boot and the input
 * `sequence` (0: none); EINVAL when none is known. STAGE also refuses
 * (ESTALE) when the accepted feed has expired by the kernel's valid clock.
 * Round 5: a channel's floor is the highest of its record, the sequence
 * the kernel saw for it in this boot and C:\SYSTEM\UPDATE\FEED.TXT when
 * that is the channel's authentic feed (FEED.SIG verifies, or a row holds
 * its SHA-256); a damaged line names a channel only with the two spaces of
 * a row; a record with no line but its header, or a missing record next to
 * FEED.TXT, has lost its rows (every channel without another floor is
 * unknown). REPAIR uses `sequence` only when the floor is unknown (never
 * above a known floor), writes FEED.TXT's SHA-256 when FEED.TXT is the
 * feed at the floor, and removes lines naming no channel only for the
 * configured channel or while that channel's floor is known without them
 * (EINVAL otherwise). INFO sets CIUKI_UPDATE_CACHE_DAMAGED when the
 * channel's record needs REPAIR and CIUKI_UPDATE_CACHE_FLOOR_UNKNOWN when
 * its floor cannot be known (REPAIR then needs `sequence`). Errors: FEED
 * ESTALE older (or the same sequence with other bytes), EINVAL malformed,
 * expired or another channel, EILSEQ bad signature, EIO floor unknown or a
 * drive C: error; BEGIN ENOENT no accepted feed (the channel's row does not
 * hold its floor with the SHA-256 of FEED.TXT), ESTALE not offered, EIO
 * floor unknown or a drive C: error; STAGE ENOENT no complete download,
 * ESTALE another package, one no longer offered, no accepted feed or an
 * expired one, EIO floor unknown or a drive C: error; REPAIR EINVAL unknown
 * without `sequence`, not a channel name, or lines naming no channel while
 * the configured channel's floor is unknown. Round 6: the record is version
 * 2: a header with the count of its rows and rows "channel sequence sha256
 * check", the check being 8 hex digits of a SHA-256 over a domain prefix and
 * the row; any other line names no channel and its numbers are never a
 * floor; a version 1 record is read and upgraded on the next write. A row
 * holding FEED.TXT's SHA-256 under another channel or sequence is damage of
 * FEED.TXT's channel at FEED.TXT's sequence. An existing FEED.SIG or
 * download record with no record of accepted feeds means its rows were lost
 * (EIO until REPAIR). RESET (administrators and SYSTEM, EPERM otherwise)
 * sets the floor of `channel` ("" the configured one) to exactly the input
 * `sequence` (EINVAL when 0), lowering or raising it, writes a floor-only
 * row and the boot memory, removes FEED.TXT when it is that channel's feed
 * above the new floor, and may be run again. A file another program holds
 * open answers EBUSY ("try again later"); INFO waits up to two seconds for
 * the update flag, then answers EBUSY. CLEAR refuses a standard user
 * (EACCES) only when the channel's authentic FEED.TXT, at the floor, offers
 * the complete download. Round 7: every entry of C:\SYSTEM\UPDATE but
 * NATIVE.LAY is POLICY_SECRET (no session, administrators included, opens
 * it; only the kernel's own table does), so no program can hold an update
 * file open against FEED, CLEAR, RESET or an installation. Round 8: this
 * holds on both layouts and by every spelling: C:\SYSTEM\UPDATE is the
 * physical update folder on layout 0 and on layout 1 (native), where
 * /System/Update and /CiukiOS/System/Update are views onto it. READ (every
 * session) gives a session the three files it showed: `name` "" or
 * "FEED.TXT" (FEEDTXT.NEW when FEED.TXT is absent), "APPLIED.TXT" or
 * "BASE.TXT" (any case; EINVAL otherwise): up to `length` bytes (1 to
 * CIUKI_UPDATE_CACHE_FEED_MAX, EINVAL otherwise) are copied to `data`; out
 * `total` is the file's size, `held` the bytes copied and `offset` its last
 * write time in UTC seconds (0 unknown); ENOENT absent. INFO and READ take
 * a reader flag, not the update flag, so op UPDATE STATUS never reports them
 * as a busy update; an action that writes waits up to two seconds for the
 * reader. EACCES on an update file whose read-only bit is set is damage: the
 * kernel clears the bit and tries again, or answers EIO ("an update file is
 * damaged"); an entry with the directory bit where a file belongs is EIO
 * and asks for ScanDisk; RESET writes a new record when the old one cannot
 * be read (any error but EBUSY and ENOMEM) and keeps FEED.SIG. A FEED.SIG
 * that failed to verify is not verified again in the same boot while
 * FEED.TXT and FEED.SIG keep their bytes; FEEDSIG.NEW is tried when FEED.SIG
 * does not verify. */
#define CIUKI_RECOVERY_UPDATE_CACHE 18u
#define CIUKI_UPDATE_CACHE_VERSION 1u
#define CIUKI_UPDATE_CACHE_INFO 0u
#define CIUKI_UPDATE_CACHE_FEED 1u
#define CIUKI_UPDATE_CACHE_BEGIN 2u
#define CIUKI_UPDATE_CACHE_WRITE 3u
#define CIUKI_UPDATE_CACHE_CLEAR 4u
#define CIUKI_UPDATE_CACHE_STAGE 5u
#define CIUKI_UPDATE_CACHE_REPAIR 6u
#define CIUKI_UPDATE_CACHE_RESET 7u
#define CIUKI_UPDATE_CACHE_READ 8u     /* round 7: FEED.TXT, APPLIED.TXT or BASE.TXT, read by the kernel */
#define CIUKI_UPDATE_CACHE_SELECTED 1u
#define CIUKI_UPDATE_CACHE_COMPLETE 2u
#define CIUKI_UPDATE_CACHE_DAMAGED 4u
#define CIUKI_UPDATE_CACHE_FLOOR_UNKNOWN 8u
#define CIUKI_UPDATE_CACHE_DATA_MAX 32768u
#define CIUKI_UPDATE_CACHE_FEED_MAX 65536u
#define CIUKI_UPDATE_CACHE_SIGNATURE_MAX 80u
struct ciuki_update_cache {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t action; /* 8: CIUKI_UPDATE_CACHE_* */
    uint32_t flags; /* 12: out: CIUKI_UPDATE_CACHE_SELECTED, COMPLETE; round 5: DAMAGED, FLOOR_UNKNOWN */
    uint32_t data; /* 16: FEED: the feed text; WRITE: the bytes; READ: the buffer filled */
    uint32_t length; /* 20: bytes at data */
    uint32_t offset; /* 24: WRITE: where the bytes go; READ out: the file's write time, UTC seconds (0 unknown) */
    uint32_t total; /* 28: BEGIN: package bytes; out: the selected package's; READ out: the file's bytes */
    uint32_t held; /* 32: out: bytes downloaded; READ: bytes copied to data */
    uint32_t sequence; /* 36: out: the channel's accepted feed sequence (its floor); REPAIR in: the administrator's (0: none); RESET in: the exact floor */
    uint32_t signature_bytes; /* 40: FEED */
    int32_t error; /* 44: out */
    uint8_t signature[80]; /* 48: FEED: feed.sig, DER */
    char sha256[68]; /* 128: BEGIN, STAGE: 64 lowercase hex digits; out */
    char name[64]; /* 196: BEGIN: the package file name; out; READ: the file to read (kept) */
    char channel[32]; /* 260: INFO, FEED, BEGIN, STAGE */
    char reason[96]; /* 292: out */
};
_Static_assert(sizeof(struct ciuki_update_cache) == 388, "update cache ABI");
#define CIUKI_COMPONENT_VERSION 1u
#define CIUKI_COMPONENT_REMOVE 0u
#define CIUKI_COMPONENT_ADD 1u
struct ciuki_component_job {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t action; /* 8 */
    uint32_t reserved; /* 12 */
    char component[32]; /* 16: sealed catalogue group id */
    char path[260]; /* 48: sealed destination */
    char source[256]; /* 308: ADD original file, REMOVE empty */
};
_Static_assert(sizeof(struct ciuki_component_job) == 564, "component job ABI");
/* ---- end sec-sysvc ---- */
/* ---- sec-sysvc2: SYSTEM jobs and sealed boot settings on call 99
 * (user-security-kernel.md, sec-sysvc2 amendment). Same model as the
 * services above: the kernel checks the caller's retained subject, then acts
 * as SYSTEM on fixed targets.
 * JOB (every live session subject, administrators, standard users, Guest,
 * and SYSTEM): scheduled system maintenance runs as SYSTEM, never as the
 * session user (Windows XP runs it under LocalSystem). STARTUP_REPORT appends
 * every ScanDisk check this start ran (REPORT) to C:\SYSTEM\LOGS\SCANDISK.LOG,
 * once per start and drive, formatted by the kernel from its own record; no
 * caller data reaches the log. `done` returns the reports this call appended.
 * SETTING SET (administrators, or SYSTEM): a sealed boot setting, a file the
 * kernel or the loader reads at the next start, becomes `length` bytes read
 * from `buffer`: HWPROFILES C:\SYSTEM\HWPROF.CFG (printable text, tab, CR,
 * LF, at most SETTING_MAX), PERFORMANCE C:\SYSTEM\SETTINGS\performance.cfg
 * (a complete valid performance record), ACCEL_RETRY the display retry
 * request C:\SYSTEM\SETTINGS\accel-retry.cfg (exactly
 * "driver=<id>\npci=<vvvv>:<dddd>\n" of DM8: id 1..15 of [a-z0-9_-],
 * lowercase hex). EINVAL otherwise; the previous text is restored when the
 * write fails. */
#define CIUKI_RECOVERY_JOB 9u
#define CIUKI_RECOVERY_SETTING 10u
/* fx-shell-gaps3 C: administrator font file operations. INSTALL reads a frozen
 * TrueType source as the caller and exclusively creates /WINDOWS/FONTS/leaf.
 * CHECK validates without copying; REMOVE accepts only an install-store leaf.
 * NOTIFY follows a committed registry mutation. No SYSTEM fd is returned. */
#define CIUKI_RECOVERY_FONT 11u
#define CIUKI_SYSTEM_FONT_VERSION 1u
#define CIUKI_SYSTEM_FONT_INSTALL 1u
#define CIUKI_SYSTEM_FONT_CHECK 2u
#define CIUKI_SYSTEM_FONT_REMOVE 3u
#define CIUKI_SYSTEM_FONT_NOTIFY 4u
#define CIUKI_SYSTEM_FONT_AUTHORIZE 5u
#define CIUKI_SYSTEM_FONT_PATH 260u
#define CIUKI_SYSTEM_FONT_MAX 16777216u
#define CIUKI_SYSTEM_FONT_PENDING 2u
#define CIUKI_SYSTEM_SHELL_PENDING 4u /* desktop registration: USER reconnects and posts TaskbarCreated */
struct ciuki_system_font {
    uint32_t version;
    uint32_t size;
    uint32_t action;
    uint32_t reserved;
    char source[CIUKI_SYSTEM_FONT_PATH];
    char leaf[128];
};
#define CIUKI_SYSTEM_JOB_VERSION 1u
#define CIUKI_SYSTEM_JOB_STARTUP_REPORT 1u
struct ciuki_system_job {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t job; /* 8: CIUKI_SYSTEM_JOB_* */
    uint32_t done; /* 12: out: work done by this call (reports appended) */
    uint32_t reserved[4]; /* 16: zero */
};
_Static_assert(sizeof(struct ciuki_system_job) == 32, "system job ABI");
#define CIUKI_SYSTEM_SETTING_VERSION 1u
#define CIUKI_SYSTEM_SETTING_SET 1u
#define CIUKI_SYSTEM_SETTING_HWPROFILES 1u
#define CIUKI_SYSTEM_SETTING_PERFORMANCE 2u
#define CIUKI_SYSTEM_SETTING_ACCEL_RETRY 3u
#define CIUKI_SYSTEM_SETTING_IPX_FRAME 6u  /* f6-27; 4 and 5 are sec-k08 CLOCK and POWER */
#define CIUKI_SYSTEM_SETTING_DOS_CONFIG 7u
#define CIUKI_SYSTEM_SETTING_DOS_AUTOEXEC 8u
#define CIUKI_SYSTEM_SETTING_DOS_BOOT 9u
#define CIUKI_SYSTEM_SETTING_TRIAL 10u /* fx-ota: C:\SYSTEM\SETTINGS\trial.cfg, every line key=value */
#define CIUKI_SYSTEM_SETTING_DISPLAY3D 11u /* fx-agpport: C:\SYSTEM\SETTINGS\display3d.cfg, agp=0|1, present_overlap=0|1; fx-q3cpu round 6: shadow=auto|0|1 */
#define CIUKI_SYSTEM_SETTING_WATCHDOG 12u /* fx-hangdiag2: C:\SYSTEM\SETTINGS\watchdog.cfg, tco=0|1, nmi=0|1, lapic=0|1 */
#define CIUKI_SYSTEM_SETTING_PCCARD 13u /* fx-cardbus round 2: C:\SYSTEM\SETTINGS\pccard.cfg, memory=auto|0xSTART-0xEND (Global Settings) */
#define CIUKI_SYSTEM_SETTING_UPDATES 14u /* fx-updatedist: C:\SYSTEM\SETTINGS\update.cfg, automatic=download|notify|off, feed=<http(s) URL>, channel=<name> (Automatic Updates) */
#define CIUKI_SYSTEM_SETTING_MAX 24575u
struct ciuki_system_setting {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t action; /* 8: CIUKI_SYSTEM_SETTING_SET */
    uint32_t setting; /* 12: HWPROFILES, PERFORMANCE or ACCEL_RETRY */
    uint32_t buffer; /* 16: address of the text */
    uint32_t length; /* 20: bytes of text */
    uint32_t reserved[2]; /* 24: zero */
};
_Static_assert(sizeof(struct ciuki_system_setting) == 32, "system setting ABI");
/* ---- end sec-sysvc2 ---- */
/* ---- sec-k08: two more sealed machine settings behind call 99 SETTING
 * (docs/directives/sec-lead-decisions.md S2-5, U4-6; same record, same
 * rule: administrators or SYSTEM, the text validated, the file rewritten as
 * SYSTEM, its old text restored after a failed write).
 * CLOCK C:\SYSTEM\SETTINGS\clock.cfg: the time zone service's store, read
 * at boot before any process (a complete clock.cfg record of lib/tzrule.c,
 * at most 511 bytes). POWER C:\SYSTEM\SETTINGS\power.cfg: the machine's
 * power buttons, read by every session's desktop (the power_button= and
 * power_lid= lines of apps/desktop/power_policy.h, at most 127 bytes);
 * per-user power schemes, alarms and the meter stay in the user's own
 * settings. fx-sshfix round 3: also power_hibernate=0|1, the computer's
 * "Enable hibernation" (Windows 98 Power Management's Hibernate tab,
 * powercfg /hibernate); each line at most once. A saved POWER moves
 * call 73 EVENTS.settings and the /dev/session power serial, so the
 * running console desktop re-reads it. */
#define CIUKI_SYSTEM_SETTING_CLOCK 4u
#define CIUKI_SYSTEM_SETTING_POWER 5u
/* ---- end sec-k08 ---- */

struct ciuki_spawn_fd {
    int32_t source; /* 0 */
    int32_t target; /* 4 */
};

struct ciuki_spawn_args {
    uint32_t size; /* 0 */
    uint32_t path; /* 4 */
    uint32_t argv; /* 8 */
    uint32_t envp; /* 12 */
    uint32_t fd_list; /* 16 */
    uint32_t fd_count; /* 20 */
    uint32_t flags; /* 24 */
    uint32_t reserved; /* 28 */
};

/* SPAWN accepts either the original request or this sized extension.
 * cwd is a user path pointer (0 inherits); resolved as the child before
 * publication. The executable remains an independent path. */
struct ciuki_spawn_cwd_args {
    struct ciuki_spawn_args spawn;
    uint32_t cwd;
};

struct ciuki_thread_args {
    uint32_t size; /* 0 */
    uint32_t entry; /* 4 */
    uint32_t argument; /* 8 */
    uint32_t return_trampoline; /* 12 */
    uint32_t stack_bytes; /* 16 */
    uint32_t flags; /* 20 */
    uint32_t reserved[2]; /* 24 */
};

struct ciuki_mmap_args {
    uint32_t size; /* 0 */
    uint32_t hint; /* 4 */
    uint32_t length; /* 8 */
    uint32_t prot; /* 12 */
    uint32_t flags; /* 16 */
    int32_t fd; /* 20 */
    int64_t offset; /* 24 */
};

struct ciuki_sigaction {
    uint32_t handler; /* 0 */
    uint32_t flags; /* 4 */
    uint64_t mask; /* 8 */
    uint32_t restorer; /* 16 */
    uint32_t reserved; /* 20 */
};

struct ciuki_siginfo {
    int32_t signo; /* 0 */
    int32_t code; /* 4 */
    int32_t error; /* 8 */
    int32_t sender_pid; /* 12 */
    uint32_t fault_addr; /* 16 */
    uint32_t vector; /* 20 */
    uint32_t trap_error; /* 24 */
    uint32_t reserved; /* 28 */
};

struct ciuki_utsname {
    char sysname[65]; /* 0 */
    char nodename[65]; /* 65 */
    char release[65]; /* 130 */
    char version[65]; /* 195 */
    char machine[65]; /* 260 */
    uint8_t reserved[3]; /* 325 */
    uint32_t abi_version; /* 328 */
    uint32_t realtime_source; /* 332 */
};

struct ciuki_ucontext {
    uint32_t size; /* 0 */
    uint32_t flags; /* 4 */
    uint32_t link; /* 8 */
    uint32_t stack_base; /* 12 */
    uint32_t stack_bytes; /* 16 */
    uint32_t stack_flags; /* 20 */
    uint64_t mask; /* 24 */
    uint32_t gregs[19]; /* 32 */
    uint32_t cr2; /* 108 */
    uint32_t fp_format; /* 112 */
    uint8_t fp_state[108]; /* 116 */
    uint8_t reserved[32]; /* 224 */
};

struct ciuki_signal_frame {
    uint32_t restorer; /* 0 */
    int32_t signo; /* 4 */
    uint32_t siginfo_ptr; /* 8 */
    uint32_t context_ptr; /* 12 */
    uint32_t size; /* 16 */
    uint32_t version; /* 20 */
    uint64_t token; /* 24 */
    struct ciuki_siginfo info; /* 32 */
    struct ciuki_ucontext context; /* 64 */
};

struct ciuki_tcb {
    uint32_t self; /* 0 */
    uint32_t tid; /* 4 */
    uint32_t reent; /* 8 */
    uint32_t pthread_private; /* 12 */
    uint32_t stack_base; /* 16 */
    uint32_t stack_bytes; /* 20 */
    uint32_t flags; /* 24 */
    uint32_t reserved[9]; /* 28 */
};

struct ciuki_surface_info {
    uint32_t size; /* 0 */
    uint32_t width; /* 4 */
    uint32_t height; /* 8 */
    uint32_t stride; /* 12 */
    uint32_t format; /* 16 */
    uint32_t allocation_bytes; /* 20 */
};

/* f1-23: syscall 74. Query=0 (ECX pointer), set=1 (ECX mode id).
 * Syscall 67 retains its original 48-byte framebuffer wire record below. */
#define CIUKI_DISPLAY_VERSION 2
#define CIUKI_DISPLAY_MAX_MODES 128u
#define CIUKI_DISPLAY_QUERY 0u
#define CIUKI_DISPLAY_SET 1u
/* G10: shared screen policy and serialized monitor power, syscall 74. */
#define CIUKI_DISPLAY_SCREEN 2u
#define CIUKI_DISPLAY_DPMS 3u
/* G23: additive queries. Existing display records remain unchanged.
 * DEVCTL numbers follow main's highest allocated request, 0x53540004.
 * Display authority may query via syscall 74 operations 4/5 as well. */
#define CIUKI_DISPLAY_MONITOR 4u
#define CIUKI_DISPLAY_REFRESH 5u
/* Same copied record; mode_id/current_millihz are inputs. Zero selects the
 * firmware default. Only the current desktop display owner may set it. */
#define CIUKI_DISPLAY_SET_REFRESH 6u
/* Read-only query using ciuki_display_refresh: current_millihz returns the
 * validated EDID request (0: adapter default), suitable for restoration.
 * Operation 5 continues to report the actual BIOS-normalized rate. */
#define CIUKI_DISPLAY_REFRESH_REQUEST 7u
/* Exclusive return recovery; query is read-only, Retry requires desktop authority. */
#define CIUKI_DISPLAY_RECOVERY_QUERY 8u
#define CIUKI_DISPLAY_RECOVERY_RETRY 9u
/* Read-only ciuki_display_info for the desktop saved beneath a temporary
 * lease, or the current desktop after a Display Properties change. */
#define CIUKI_DISPLAY_REGISTRY_QUERY 10u
/* fx-chromerec Part 10: the desktop reports its UI language (ECX, one of
 * the values below) so the kernel's display recovery screens use it; only
 * the desktop process may call it (-EPERM otherwise, -EINVAL for another
 * value). The desktop calls it at start and whenever ciuki_intl_language()
 * changes. Until a report, a held DOS session's screen follows that
 * session's own language (CIUKI_DOSVM_BOOT_ITALIAN), every other English. */
#define CIUKI_DISPLAY_LANGUAGE 11u
#define CIUKI_DISPLAY_LANGUAGE_ENGLISH 0u
#define CIUKI_DISPLAY_LANGUAGE_ITALIAN 1u
#define CIUKI_DISPLAY_RECOVERY_VERSION 1u
#define CIUKI_DISPLAY_RECOVERY_NORMAL 0u
#define CIUKI_DISPLAY_RECOVERY_SAFE 1u
#define CIUKI_DISPLAY_RECOVERY_TEXT 2u
#define CIUKI_DISPLAY_RECOVERY_BLOCKED 3u
struct ciuki_display_recovery {
    uint32_t version;
    uint32_t size;
    uint32_t serial;
    uint32_t state;
    uint32_t desktop_mode;
    uint32_t current_mode;
    int32_t error;
};
#define DISPLAY_GET_MONITOR 0x53540005u
#define DISPLAY_GET_REFRESH 0x53540006u
/* fx-ota ssh: a snapshot of the panel (what the user sees) for the SSH
 * service lineage (ciuki-screenshot); no display grant is needed, the fd is
 * ignored. address 0 queries the geometry; otherwise capacity must hold
 * width*height*4 bytes of XRGB8888 rows (pitch = width*4). */
#define DISPLAY_GET_CAPTURE 0x53540007u
#define CIUKI_DISPLAY_CAPTURE_VERSION 1u
#define CIUKI_DISPLAY_CAPTURE_XRGB8888 1u
/* fx-areafix item 1: the capture's error while the monitor sleeps (DPMS):
 * the panel shows nothing until input or the desktop wakes it. Every other
 * missing or unusable framebuffer stays ENODEV. */
#define CIUKI_DISPLAY_CAPTURE_ASLEEP ENXIO
#define CIUKI_MONITOR_VERSION 2u
#define CIUKI_MONITOR_MAX_TIMINGS 128u
#define CIUKI_MONITOR_EDID_VALID 1u
#define CIUKI_MONITOR_DDC 2u
#define CIUKI_MONITOR_PANEL 4u
#define CIUKI_MONITOR_ACPI 8u
#define CIUKI_MONITOR_INCOMPLETE 16u
#define CIUKI_MONITOR_PANEL_ACTIVE 32u
#define CIUKI_TIMING_PREFERRED 1u
#define CIUKI_TIMING_INTERLACED 2u
struct ciuki_monitor_timing {
    uint32_t width;
    uint32_t height;
    uint32_t pixel_clock_khz;
    uint32_t horizontal_total;
    uint32_t vertical_total;
    uint32_t refresh_millihz;
    uint32_t flags;
};
struct ciuki_monitor_info {
    uint32_t version;
    uint32_t size;
    uint32_t flags;
    char manufacturer[4];
    uint32_t product;
    uint32_t serial;
    char name[32];
    uint32_t manufacture_week;
    uint32_t manufacture_year;
    uint32_t minimum_hz;
    uint32_t maximum_hz;
    uint32_t timing_count;
    struct ciuki_monitor_timing timings[CIUKI_MONITOR_MAX_TIMINGS];
    uint8_t edid[128];
    uint32_t native_width;
    uint32_t native_height;
};
struct ciuki_display_refresh {
    uint32_t version;
    uint32_t size;
    uint32_t mode_id;
    uint32_t width;
    uint32_t height;
    uint32_t current_millihz; /* 0: firmware default, actual rate unknown */
    uint32_t supported_count;
    uint32_t rates_millihz[16]; /* monitor timings, not a mode-setting promise */
};
struct ciuki_display_capture {
    uint32_t version;
    uint32_t size;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t format; /* CIUKI_DISPLAY_CAPTURE_XRGB8888 */
    uint32_t address; /* 0: query only */
    uint32_t capacity; /* bytes at address */
    uint32_t bytes; /* out: width*height*4 */
    uint32_t reserved[3];
};
#define CIUKI_SCREEN_VERSION 1u
#define CIUKI_SCREEN_CONFIG 1u
#define CIUKI_SCREEN_STATUS 2u
#define CIUKI_SCREEN_PERSIST 1u
struct ciuki_screen_control {
    uint32_t version;
    uint32_t size;
    uint32_t action;
    int32_t value;
    uint32_t flags;
    uint32_t enabled;
    uint32_t timeout;
    uint32_t saver;
    uint32_t monitor_seconds;
    uint32_t running;
    uint32_t sequence;
    uint32_t command;
    int32_t argument;
    uint32_t inhibited; /* DOS or delegated game display ownership */
};
/* fx-hlplay round 5: bits of ciuki_display_mode.linear. LINEAR keeps its
 * old value 1 (every truth test of the field is unchanged); X1R5G5B5 marks a
 * linear 16-bit mode whose layout is 1:5:5:5 (VBE GreenMaskSize 5), so a
 * program can tell it from a 5:6:5 mode before setting it. */
#define CIUKI_DISPLAY_MODE_LINEAR 1u
#define CIUKI_DISPLAY_MODE_X1R5G5B5 2u
/* fx-m64true: the display driver sets this mode itself (its DDX's mode
 * set), not the video BIOS, which does not list it (Mach64 32 bpp). */
#define CIUKI_DISPLAY_MODE_NATIVE 4u
/* fx-m64true: the display driver's default desktop mode for a user who has
 * chosen none (Windows 98 Setup's depth choice): at most one entry. */
#define CIUKI_DISPLAY_MODE_PREFERRED 8u
struct ciuki_display_mode {
    uint16_t id;
    uint16_t width;
    uint16_t height;
    uint16_t bpp;
    uint16_t pitch;
    uint8_t linear; /* CIUKI_DISPLAY_MODE_* bits */
    uint8_t current;
};
struct ciuki_display_info {
    uint32_t version;
    uint32_t size;
    uint16_t width;
    uint16_t height;
    uint16_t bpp;
    uint16_t pitch;
    uint32_t vram_bytes;
    uint32_t vbe_version;
    char oem[64];
    char vendor[64];
    char product[64];
    uint16_t pci_vendor;
    uint16_t pci_device;
    uint16_t pci_class;
    uint16_t pci_subclass;
    uint32_t mode_count;
    struct ciuki_display_mode modes[CIUKI_DISPLAY_MAX_MODES];
};
_Static_assert(sizeof(struct ciuki_display_mode) == 12, "display mode wire size");
_Static_assert(sizeof(struct ciuki_display_info) == 1764, "display info wire size");
_Static_assert(__builtin_offsetof(struct ciuki_display_info, modes) == 228, "display modes offset");

struct ciuki_framebuffer_info {
    uint32_t size; /* 0 */
    uint32_t width; /* 4 */
    uint32_t height; /* 8 */
    uint32_t pitch; /* 12 */
    uint32_t bpp; /* 16 */
    uint32_t red_size; /* 20 */
    uint32_t red_pos; /* 24 */
    uint32_t green_size; /* 28 */
    uint32_t green_pos; /* 32 */
    uint32_t blue_size; /* 36 */
    uint32_t blue_pos; /* 40 */
    uint32_t generation; /* 44 */
};

struct ciuki_rect {
    int32_t src_x; /* 0 */
    int32_t src_y; /* 4 */
    int32_t dst_x; /* 8 */
    int32_t dst_y; /* 12 */
    uint32_t width; /* 16 */
    uint32_t height; /* 20 */
};

/* fx-t31-ui review: CIUKI_ACCEL_CURSOR_SET with rect.width flag SET_SHOW
 * replaces the shape of a visible hardware cursor and shows it at
 * (rect.dst_x, rect.dst_y) in the same locked request (hide, load, move,
 * show: no frame of the desktop without a pointer between animation frames).
 * Without the flag CURSOR_SET loads the shape hidden, as before. */
#define CIUKI_CURSOR_SET_SHOW 1u
/* fx-gamecursor: while a Win32/native present lease suspends the session
 * desktop's display grant (every other request: -EBUSY), that desktop may
 * still send CURSOR_SET, CURSOR_MOVE and CURSOR_SHOW on its display grant,
 * with `generation` = the lease's framebuffer generation (the GRANT reply's
 * generation), to show the leased program's pointer. Any other generation,
 * process, trusted grant or suspension (DOS full screen, lease transaction,
 * concealed console) answers -EBUSY. fx-gamecursor2: a leased mode without a
 * hardware cursor shows the kernel's software pointer instead of answering
 * -EOPNOTSUPP (see CIUKI_ACCEL_CURSOR_ARGB). INPUT_POINTER_TRACK may be
 * armed on the same generation.
 * The kernel hides the cursor and disarms the tracker when the lease ends.
 * No record changes. */
/* Optional display-grant service. Native rectangles have software fallback;
 * cursor returns -EOPNOTSUPP when the desktop must draw its overlay.
 * Generation prevents stale operations across a firmware mode change. */
enum { CIUKI_ACCEL_QUERY, CIUKI_ACCEL_COPY, CIUKI_ACCEL_FILL,
       CIUKI_ACCEL_PATTERN, CIUKI_ACCEL_CURSOR_SET, CIUKI_ACCEL_CURSOR_MOVE,
       CIUKI_ACCEL_CURSOR_SHOW,
       /* f2-92: host-to-screen image write through the 2D engine. rect
        * selects source (src_x, src_y) pixels of `write` and the destination
        * (dst_x, dst_y), width x height; `write.clip` bounds the written
        * destination pixels (zero width or height: no extra clip). Returns
        * 0 when the engine wrote every band, 1 when the CPU wrote visible
        * rows instead; engine-only rows (below) fail when the engine cannot
        * write them. */
       CIUKI_ACCEL_WRITE,
       /* f2-92: engine-only video memory below the visible screen. Returns
        * (end << 16) | first: rows [first, end) at the screen's width are
        * valid COPY sources/destinations and WRITE destinations; 0 when
        * there are none (no engine, no lease, quarantined). */
       CIUKI_ACCEL_OFFSCREEN,
       /* EDX is the output buffer; background is its byte capacity,
        * and colour selects the requested version.
        * Version 1 requires at least sizeof(ciuki_display_engine_info).
        * Copies exactly that size, even when the caller offers more. */
       CIUKI_ACCEL_QUERY_ENGINE };
/* Synchronous command service. DISPLAY_ACCEL keeps its legacy request;
 * operations BATCH/FENCE use EDX for the negotiated envelope, QUERY_COMMANDS
 * uses EDX for ciuki_command_info (colour=version, background=capacity).
 * See docs/design/display-command-semantics.md. Managed batch surfaces are
 * created with the BATCH_* formats; they cannot be mapped into user space. */
#define CIUKI_ACCEL_BATCH 10u
#define CIUKI_ACCEL_FENCE 11u
#define CIUKI_ACCEL_QUERY_COMMANDS 12u
#define CIUKI_ACCEL_QUERY_SURFACE 13u
/* Revocable offscreen cache epoch. Offscreen COPY/WRITE background and VIDEO
 * target reserved[0] must equal this value; other reserved words stay zero. */
#define CIUKI_ACCEL_CACHE_EPOCH 14u
/* fx-deskaccel: wait for the start of the next vertical blank as the
 * display's DDX does (xf86-video-savage savage_regs.h VerticalRetraceWait),
 * so a following engine copy starts at the top of the refresh. Returns the
 * microseconds waited (>= 0); -EOPNOTSUPP when the driver has no such wait.
 * No rectangle or colour; generation as for every DISPLAY_ACCEL request. */
#define CIUKI_ACCEL_VBLANK 15u
/* fx-deskaccel round 3: page flip. rect.dst_y is the first row of the page
 * the display shows next: 0 (the visible frame) or a page wholly inside the
 * engine-only rows (CIUKI_ACCEL_OFFSCREEN), aligned as the driver requires
 * (Savage: 32 rows); rect.dst_x 0, rect.width and rect.height the screen's;
 * background the cache epoch for an engine-only page. The driver finishes
 * the engine's queued work, programs the display start address as its DDX's
 * AdjustFrame does (xf86-video-savage 2.3.9 SavageDoAdjustFrame) and waits
 * for the start of the next vertical retrace (the DGA flip order of
 * xf86-video-i810 1.7.4 I810_SetViewport): on return the page is shown and
 * the previous one is no longer scanned. Returns the microseconds waited;
 * -EOPNOTSUPP without a flip-capable driver; -EINVAL for another row. The
 * kernel shows row 0 again when the desktop's grant closes, a 3D client
 * takes the engine or the off-screen rows, and on an engine fault or stop. */
#define CIUKI_ACCEL_FLIP 16u
/* fx-deskaccel round 6: the running mode's refresh, without waiting, so a
 * caller can schedule its copies against the beam instead of waiting for
 * every vertical retrace. colour selects the answer:
 * CIUKI_REFRESH_PERIOD: the refresh period in microseconds: the rate of the
 *   CRTC timing set with the mode, or else two consecutive vertical retrace
 *   starts timed once per mode generation with the driver's own retrace wait
 *   (as CIUKI_ACCEL_VBLANK waits; at most two refreshes, at the first query);
 * CIUKI_REFRESH_LINES: (vertical total << 16) | vertical sync start, in scan
 *   lines, read from the CRTC registers (VGA CR06/CR07/CR10 and the chip's
 *   extension bits, xorg-server 1.7.7 vgaHW.c vgaHWInit; Savage CR5E,
 *   xf86-video-savage 2.3.9 SavageModeInit): the vertical retrace starts at
 *   the sync start line, scan line 0 of the frame follows (total - sync
 *   start) lines later; 0 when the driver cannot read them.
 * -EOPNOTSUPP when nothing is known; generation as for every request. */
#define CIUKI_ACCEL_REFRESH 17u
#define CIUKI_REFRESH_PERIOD 0u
#define CIUKI_REFRESH_LINES 1u
/* fx-deskmotion2: EXA's marker model (xorg-server 1.7.7 exa/exa.h MarkSync/
 * WaitMarker; exa.c exaMarkSync/exaWaitSync), so the caller's CPU work
 * overlaps the engine's copy instead of waiting for it after every request.
 * CIUKI_ACCEL_COPY_MARK is CIUKI_ACCEL_COPY (same rectangle, colour and
 * cache-epoch rules) that returns once the engine has the copy queued:
 * a marker > 0 (exaMarkSync), or 0 when the copy completed before the
 * return (no engine copy: the CPU did it). Until the marker has been waited
 * for, every CPU access to the frame buffer through the kernel waits first
 * (fbdev, batch admission), as EXA's exaWaitSync before PrepareAccess.
 * CIUKI_ACCEL_QUERY sets CIUKI_ACCEL_CAP_MARKERS (beside bit 0 rectangles
 * and bit 1 cursor) when the driver queues copies this way; otherwise, and
 * on kernels before it (-EINVAL), use CIUKI_ACCEL_COPY. */
#define CIUKI_ACCEL_COPY_MARK 18u
#define CIUKI_ACCEL_CAP_MARKERS 4u
/* fx-animfluid round 4: CIUKI_ACCEL_QUERY answer bit. A CIUKI_ACCEL_WRITE
 * into the engine-only rows (CIUKI_ACCEL_OFFSCREEN) is a CPU copy through a
 * kernel-only write-combined mapping of them, made after the engine's queued
 * work completed and drained before the return (xorg-server EXA's CPU upload
 * after exaWaitSync), not host-data words through the engine; it answers 0
 * like an engine write. Without the bit those writes are engine host data
 * (on the Savage one uncached store a pixel), much dearer a pixel. */
#define CIUKI_ACCEL_CAP_OFFSCREEN_WC 8u
/* fx-deskmotion2: wait until the engine has completed every request queued
 * before marker `colour` (EXA WaitMarker; the Savage driver waits for the
 * engine idle and its queue empty, xf86-video-savage 2.3.9 savage_exa.c
 * SavageEXASync -> WaitIdleEmpty). Returns the microseconds waited (>= 0);
 * a marker already passed returns 0 at once; -EINVAL for a marker never
 * returned. An engine that does not finish within the driver's bounded wait
 * is quarantined as for every synchronous request (-EIO). */
#define CIUKI_ACCEL_WAIT_MARKER 19u
/* fx-gamecursor2: a colour pointer over a present lease (f5-presenter-
 * display.md "Lease pointer"). The lease's desktop sends it on its display
 * grant with `generation` = the lease's framebuffer generation, under the
 * same admission as CURSOR_SET/MOVE/SHOW (proc/grants.c). rect.dst_x/dst_y:
 * the shape's top-left on the leased screen (the motion-time tracker's
 * position when it is armed); rect.width/height: 1..32 (SM_CXCURSOR);
 * rect.src_x/src_y zero; write.pixels_lo/stride: ARGB rows, straight
 * (not premultiplied) alpha as the desktop's pointer images; every other
 * write field zero. colour
 * CIUKI_CURSOR_ARGB_SHOW shows it at once, otherwise it is loaded hidden.
 * The kernel draws it in software over the leased picture (save-under,
 * restored around every write of the program's frames), as the Windows 98
 * DIB engine does for colour cursors; CURSOR_MOVE/SHOW then move and show
 * it, and a later two-colour CURSOR_SET returns to the hardware cursor
 * where the mode has one. -EOPNOTSUPP outside a present lease. A mode
 * without a hardware cursor also answers CURSOR_SET/MOVE/SHOW with the
 * software pointer during a lease (no longer -EOPNOTSUPP there). */
#define CIUKI_ACCEL_CURSOR_ARGB 20u
#define CIUKI_CURSOR_ARGB_SHOW 1u
#define CIUKI_BATCH_VERSION 1u
#define CIUKI_BATCH_MAGIC 826426435u
#define CIUKI_BATCH_MAX_BYTES 1048576u
#define CIUKI_BATCH_MAX_RECORDS 64u
#define CIUKI_BATCH_MAX_TARGETS 128u
#define CIUKI_BATCH_MAX_CLIPS 16u
#define CIUKI_BATCH_MAX_FENCES 64u
#define CIUKI_BATCH_MAX_DIMENSION 16384u
#define CIUKI_BATCH_MAX_COORDINATE 1048576u
#define CIUKI_BATCH_MAX_SAMPLES 4194304u
#define CIUKI_BATCH_MAX_EXTENT 67108864u
#define CIUKI_TARGET_SCANOUT 1u
#define CIUKI_TARGET_VIDEO 2u
#define CIUKI_TARGET_SYSTEM 3u
#define CIUKI_CMD_TRANSPARENT_BG 1u
#define CIUKI_CMD_SHOW 2u
#define CIUKI_FILTER_NEAREST 0u
#define CIUKI_FILTER_BILINEAR 1u
#define CIUKI_FILTER_NEAREST_EDGE 2u
#define CIUKI_FENCE_REFUSED 0u
#define CIUKI_FENCE_RUNNING 1u
#define CIUKI_FENCE_SUCCEEDED 2u
#define CIUKI_FENCE_STOPPED 3u
#define CIUKI_FENCE_RECOVERING 4u
#define CIUKI_FENCE_PARTIAL_DIRTY 1u
#define CIUKI_FENCE_CPU_SAFE 2u
#define CIUKI_FENCE_CANCEL_REQUESTED 4u
#define CIUKI_FENCE_STATUS 1u
#define CIUKI_FENCE_WAIT 2u
#define CIUKI_FENCE_CANCEL 3u
#define CIUKI_FENCE_RELEASE 4u
#define CIUKI_CAP_BATCH 4u
#define CIUKI_CAP_MONO 8u
#define CIUKI_CAP_INVERT 16u
#define CIUKI_CAP_KEYED 32u
#define CIUKI_CAP_SCALED 64u
#define CIUKI_CAP_BILINEAR 128u
#define CIUKI_CAP_LINE 256u
#define CIUKI_CAP_CURSOR_ARGB 512u
#define CIUKI_CAP_STRETCH 1024u
#define CIUKI_SURFACE_BATCH_RGB565 2u
#define CIUKI_SURFACE_BATCH_BGR888 3u
#define CIUKI_SURFACE_BATCH_XRGB8888 4u
#define CIUKI_CMD_FILL 1u
#define CIUKI_CMD_COPY 2u
#define CIUKI_CMD_PATTERN 3u
#define CIUKI_CMD_WRITE 4u
#define CIUKI_CMD_MONO 5u
#define CIUKI_CMD_INVERT 6u
#define CIUKI_CMD_KEYED 7u
#define CIUKI_CMD_SCALED 8u
#define CIUKI_CMD_LINE 9u
#define CIUKI_CMD_SYNC 10u
#define CIUKI_CMD_CURSOR_MONO_SET 11u
#define CIUKI_CMD_CURSOR_ARGB_SET 12u
#define CIUKI_CMD_CURSOR_MOVE 13u
#define CIUKI_CMD_CURSOR_SHOW 14u
struct ciuki_batch_submit {
    uint32_t size; /* 0 */
    uint16_t version; /* 4 */
    uint16_t flags; /* 6 */
    uint32_t input_address; /* 8 */
    uint32_t input_bytes; /* 12 */
    uint32_t reply_address; /* 16 */
    uint32_t reply_bytes; /* 20 */
    uint32_t reserved[2]; /* 24 */
};
_Static_assert(sizeof(struct ciuki_batch_submit) == 32, "ciuki_batch_submit size");
struct ciuki_batch_header {
    uint32_t magic; /* 0 */
    uint16_t version; /* 4 */
    uint16_t header_bytes; /* 6 */
    uint32_t total_bytes; /* 8 */
    uint32_t record_count; /* 12 */
    uint32_t records_offset; /* 16 */
    uint32_t targets_offset; /* 20 */
    uint32_t target_count; /* 24 */
    uint32_t payload_offset; /* 28 */
    uint32_t payload_bytes; /* 32 */
    uint32_t flags; /* 36 */
    uint32_t generation; /* 40 */
    uint32_t reserved[5]; /* 44 */
};
_Static_assert(sizeof(struct ciuki_batch_header) == 64, "ciuki_batch_header size");
struct ciuki_batch_target {
    uint32_t kind; /* 0 */
    uint32_t handle; /* 4 */
    uint32_t generation; /* 8 */
    uint32_t flags; /* 12 */
    uint32_t reserved[4]; /* 16; VIDEO: cache epoch in [0], [1..3]=0 */
};
_Static_assert(sizeof(struct ciuki_batch_target) == 32, "ciuki_batch_target size");
struct ciuki_batch_clip {
    int32_t x; /* 0 */
    int32_t y; /* 4 */
    uint32_t width; /* 8 */
    uint32_t height; /* 12 */
};
_Static_assert(sizeof(struct ciuki_batch_clip) == 16, "ciuki_batch_clip size");
struct ciuki_batch_record {
    uint16_t opcode; /* 0 */
    uint16_t flags; /* 2 */
    uint32_t record_bytes; /* 4 */
    uint32_t dst; /* 8 */
    uint32_t src; /* 12 */
    int32_t dx; /* 16 */
    int32_t dy; /* 20 */
    uint32_t dw; /* 24 */
    uint32_t dh; /* 28 */
    int32_t sx; /* 32 */
    int32_t sy; /* 36 */
    uint32_t sw; /* 40 */
    uint32_t sh; /* 44 */
    uint32_t foreground; /* 48 */
    uint32_t background; /* 52 */
    uint32_t key; /* 56 */
    uint32_t filter; /* 60 */
    uint32_t clip_offset; /* 64 */
    uint32_t clip_count; /* 68 */
    uint32_t data_offset; /* 72 */
    uint32_t data_bytes; /* 76 */
    uint32_t stride; /* 80 */
    int32_t origin_x; /* 84 */
    int32_t origin_y; /* 88 */
    uint32_t reserved0; /* 92 */
    uint8_t pattern[8]; /* 96 */
    uint32_t reserved[6]; /* 104 */
};
_Static_assert(sizeof(struct ciuki_batch_record) == 128, "ciuki_batch_record size");
struct ciuki_batch_reply {
    uint32_t size; /* 0 */
    uint16_t version; /* 4 */
    uint16_t state; /* 6 */
    uint64_t fence; /* 8 */
    uint32_t completed; /* 16 */
    uint32_t first_uncompleted; /* 20 */
    int32_t error; /* 24 */
    uint32_t flags; /* 28 */
    uint32_t admitted; /* 32 */
    uint32_t generation; /* 36 */
    uint32_t reserved[6]; /* 40 */
};
_Static_assert(sizeof(struct ciuki_batch_reply) == 64, "ciuki_batch_reply size");
struct ciuki_fence_control {
    uint32_t size; /* 0 */
    uint16_t version; /* 4 */
    uint16_t action; /* 6 */
    uint64_t fence; /* 8 */
    uint32_t timeout_ms; /* 16 */
    uint32_t reply_address; /* 20 */
    uint32_t reply_bytes; /* 24 */
    uint32_t reserved; /* 28 */
};
_Static_assert(sizeof(struct ciuki_fence_control) == 32, "ciuki_fence_control size");
/* DISPLAY_ACCEL/QUERY_SURFACE: colour=version, background=capacity,
 * rect.src_x=managed surface fd, EDX=output. SURFACE_INFO stays unchanged. */
struct ciuki_batch_surface_info {
    uint32_t size;
    uint32_t version;
    uint32_t generation;
    struct ciuki_surface_info surface;
};
_Static_assert(sizeof(struct ciuki_batch_surface_info) == 36, "batch surface info size");
#define CIUKI_COMMAND_OPERATIONS 14u
struct ciuki_command_info {
    uint32_t size; /* 0 */
    uint32_t version; /* 4 */
    uint32_t software_commands; /* 8 */
    uint32_t native_commands; /* 12 */
    uint32_t capabilities; /* 16 */
    uint32_t cursor_width; /* 20 */
    uint32_t cursor_height; /* 24 */
    uint32_t reserved; /* 28 */
    uint64_t native[CIUKI_COMMAND_OPERATIONS];
    uint64_t software[CIUKI_COMMAND_OPERATIONS];
};
_Static_assert(sizeof(struct ciuki_command_info) == 256, "ciuki_command_info size");

/* f2-92 WRITE source: 32-bit 0xXXRRGGBB rows in the caller's memory. The
 * address is split so the request keeps 4-byte alignment on 64-bit hosts. */
struct ciuki_accel_write {
    uint32_t pixels_lo; /* 0: user address of pixel (0,0) */
    uint32_t pixels_hi; /* 4: zero on i386 */
    uint32_t stride; /* 8: bytes per source row, multiple of 4 */
    uint32_t source_width; /* 12 */
    uint32_t source_height; /* 16 */
    int32_t clip_x; /* 20: destination clip rectangle */
    int32_t clip_y; /* 24 */
    uint32_t clip_width; /* 28 */
    uint32_t clip_height; /* 32 */
};
/* Lease-local DirectDraw HAL surfaces. Handles never encode VRAM addresses.
 * Coordinates are native pixels; READ/WRITE use native rows at address,
 * stride bytes apart. CREATE takes id=0 and source=PRIMARY or OFFSCREEN,
 * returning id/pitch. No user mapping. */
#define CIUKI_PRESENT2D_CREATE 1u
#define CIUKI_PRESENT2D_DESTROY 2u
#define CIUKI_PRESENT2D_FILL 3u
#define CIUKI_PRESENT2D_COPY 4u
#define CIUKI_PRESENT2D_WRITE 5u
#define CIUKI_PRESENT2D_READ 6u
#define CIUKI_PRESENT2D_SHOW 7u
#define CIUKI_PRESENT2D_PRIMARY 0u
#define CIUKI_PRESENT2D_OFFSCREEN 1u
/* SHOW only: zero retains a blocking, retrace-synchronized present. */
#define CIUKI_PRESENT2D_NOVSYNC 1u
#define CIUKI_PRESENT2D_DONOTWAIT 2u
struct ciuki_present2d {
    uint32_t size;
    uint32_t operation;
    uint32_t id;
    uint32_t source;
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
    int32_t source_x;
    int32_t source_y;
    uint32_t colour;
    uint32_t address;
    uint32_t pitch;
    uint32_t primary; /* Optional current-front ID proof; stale -> EAGAIN before pixel work. */
    uint32_t flags;
};
struct ciuki_accel_request {
    uint32_t size;
    uint32_t operation;
    uint32_t generation;
    uint32_t colour;
    uint32_t background;
    struct ciuki_rect rect;
    uint8_t pattern[8];
    union {
        struct {
            uint32_t cursor_mask[32]; /* MSB first */
            uint32_t cursor_image[32];
        };
        struct ciuki_accel_write write; /* CIUKI_ACCEL_WRITE only */
    };
};
_Static_assert(CIUKI_ACCEL_QUERY == 0 && CIUKI_ACCEL_OFFSCREEN == 8 && CIUKI_ACCEL_QUERY_ENGINE == 9, "display operations");
_Static_assert(sizeof(struct ciuki_accel_request) == 308, "ciuki_accel_request size");
_Static_assert(_Alignof(struct ciuki_accel_request) == 4, "ciuki_accel_request alignment");
_Static_assert(__builtin_offsetof(struct ciuki_accel_request, rect) == 20, "ciuki_accel_request rect");
_Static_assert(__builtin_offsetof(struct ciuki_accel_request, cursor_mask) == 52, "ciuki_accel_request cursor mask");
_Static_assert(__builtin_offsetof(struct ciuki_accel_request, cursor_image) == 180, "ciuki_accel_request cursor image");
_Static_assert(__builtin_offsetof(struct ciuki_accel_request, write) == 52, "ciuki_accel_request write");
_Static_assert(sizeof(struct ciuki_accel_write) == 36, "ciuki_accel_write size");

/* DISPLAY_ACCEL/QUERY optionally writes this snapshot to EDX (zero keeps
 * the original capability-only query). No register reads or activation. */
enum { CIUKI_ACCEL_DRIVER_NONE, CIUKI_ACCEL_DRIVER_LEGACY_NATIVE };
/* Legacy value 1 retains its binary meaning; source compatibility for the
 * frozen driver lives in its private header. */
struct ciuki_accel_info {
    uint32_t driver;
    uint32_t capabilities;
    uint32_t quarantined;
    uint32_t generation;
    uint64_t operations;
    uint64_t idle_waits;
    uint64_t fallbacks;
};
_Static_assert(sizeof(struct ciuki_accel_info) == 40, "ciuki_accel_info size");
_Static_assert(_Alignof(struct ciuki_accel_info) == 4, "ciuki_accel_info alignment");
_Static_assert(__builtin_offsetof(struct ciuki_accel_info, operations) == 16, "ciuki_accel_info operations");

#define CIUKI_DISPLAY_ENGINE_VERSION 1u
enum { CIUKI_ENGINE_NONE, CIUKI_ENGINE_SOFTWARE, CIUKI_ENGINE_NATIVE };
enum { CIUKI_ENGINE_FILL, CIUKI_ENGINE_COPY, CIUKI_ENGINE_PATTERN, CIUKI_ENGINE_WRITE, CIUKI_ENGINE_OPERATIONS };
#define CIUKI_ENGINE_SOFTWARE_OPERATIONS 15u
struct ciuki_display_engine_info {
    uint32_t version;
    uint32_t size;
    uint32_t kind;
    uint32_t capabilities;
    uint32_t software_operations;
    uint32_t quarantined;
    uint32_t generation;
    uint32_t ready;
    uint32_t native_used;
    uint32_t cpu_ready;
    uint16_t pci_vendor;
    uint16_t pci_device;
    char driver_id[16];
    char display_name[48];
    char reason[60];
    uint64_t native[CIUKI_ENGINE_OPERATIONS];
    uint64_t software[CIUKI_ENGINE_OPERATIONS];
};
_Static_assert(sizeof(struct ciuki_display_engine_info) == 232, "display engine size");
_Static_assert(_Alignof(struct ciuki_display_engine_info) == 4, "display engine alignment");
_Static_assert(__builtin_offsetof(struct ciuki_display_engine_info, native) == 168, "display engine counters");

/* G12: input-grant-only keyboard policy; no new syscall. */
#define INPUT_TOUCHPAD_GET 0x4906u
#define INPUT_TOUCHPAD_SET 0x4907u
/* Active input-grant-only pointer hand-over. GET returns the last published
 * screen hotspot (initially centred), clamped to the current mode. SET is
 * generation checked and accepts only on-screen coordinates. No input state
 * or cursor image crosses console domains. */
#define INPUT_POINTER_GET 0x4908u
#define INPUT_POINTER_SET 0x4909u
struct ciuki_pointer_position {
    uint32_t size;
    uint32_t generation;
    int32_t x;
    int32_t y;
};
_Static_assert(sizeof(struct ciuki_pointer_position)==16,"pointer position size");
/* fx-t31-ui: the desktop's pointer state for the kernel's motion-time
 * hardware cursor moves (drivers/pointer_track_core.h). Its position x/y
 * includes every input event up to `sequence`; rx/ry are its speed
 * remainders, speed the numerator over 8, hot the loaded shape's hotspot,
 * clip the pointer clip rectangle (flag 2). Flag 1 arms; a disarmed
 * publication stops the kernel's moves. Generation checked, on screen.
 * fx-gamecursor: during a present lease the desktop arms it on the lease's
 * generation for the leased program's pointer; while INPUT_LEASE_ROUTE
 * carries the mouse, the route's position moves it. */
/* fx-t31-ui review: 0x490a is INPUT_FORCE_CONTROL (above); 0x490b is free
 * (abi_layout_test.c checks every INPUT_* devctl number is distinct). */
#define INPUT_POINTER_TRACK 0x490Bu
#define CIUKI_POINTER_TRACK_ARMED 1u
#define CIUKI_POINTER_TRACK_CLIP 2u
/* fx-gamecursor2: the record's map fields are valid (size 92 or later). With
 * MAP the position, clip and absolute (tablet) scaling are in the desktop's
 * coordinate space space_width x space_height (CLIP required), and the
 * pointer's screen point on the leased mode is
 * map_x + ((x - origin_x) / divisor) * scale (C integer division), likewise
 * for y; its top-left is that point minus hot. A scaled or centred lease
 * then moves at motion time too. Size 60 is the record before these fields
 * (no map), still accepted. Size 104 adds threshold1/2 and acceleration;
 * sizes 60/92 retain linear cursor motion. */
#define CIUKI_POINTER_TRACK_MAP 4u
#define CIUKI_POINTER_TRACK_V1_SIZE 60u
#define CIUKI_POINTER_TRACK_V2_SIZE 92u
struct ciuki_pointer_track {
    uint32_t size;
    uint32_t generation;
    uint32_t flags;
    uint32_t sequence;
    int32_t x;
    int32_t y;
    int32_t rx;
    int32_t ry;
    int32_t hot_x;
    int32_t hot_y;
    uint32_t speed;
    int32_t clip_x;
    int32_t clip_y;
    int32_t clip_w;
    int32_t clip_h;
    int32_t map_x; /* 60: fx-gamecursor2, flag MAP */
    int32_t map_y;
    int32_t origin_x;
    int32_t origin_y;
    uint32_t divisor;
    uint32_t scale;
    uint32_t space_width;
    uint32_t space_height;
    uint32_t threshold1; /* fx-mouseaccel: original relative counts, strict > */
    uint32_t threshold2;
    uint32_t acceleration; /* 0, 1 (double), 2 (up to quadruple) */
};
_Static_assert(sizeof(struct ciuki_pointer_track)==104,"pointer track size");
/* fx-dinputdirect: mouse input straight to the full-screen game. While a
 * Win32 process holds the display present lease with the pointer captured,
 * the session desktop may route the merged queue's mouse events (relative
 * motion, wheel, the three buttons) to it in the kernel, as Windows 98's
 * mouse VxD feeds DirectInput and USER's raw input queue without the shell.
 * Keys stay on the desktop path (switch keys, layouts, accessibility); the
 * secure attention, a revoke and the holder's exit disarm in the kernel.
 * The desktop calls ROUTE on its input grant: flags ARM with its pointer
 * state arms (refused unless the holder owns the active lease and the
 * console is the session's; -EAGAIN while the desktop's own input queue
 * still holds a button transition or resync it has not read: read it and
 * ask again), flags 0 disarms; both return the kernel's
 * current position, remainders, buttons and counters, ARM set while armed.
 * The holder reads its records with CIUKI_SYS_INPUT_READ on
 * CIUKI_INPUT_LEASE_FD: MOTION code 1 the raw delta (DirectInput), MOTION
 * code 0 the client position, BUTTON 1..3, WHEEL/HWHEEL, source
 * CIUKI_INPUT_SOURCE_LEASE; an empty queue answers -EAGAIN.
 * fx-scperf round 3: window is the desktop's id of the route's target window
 * (the V3 window id its DESK_MOTION packets name); every routed record
 * carries it in its generation field. Flag COVER (needs a nonzero window)
 * arms the route for the holder's focused window when it covers the leased
 * screen and no window of the same program is stacked above it there,
 * whether or not it captured the pointer (Windows 98: USER's raw input
 * thread queues mouse messages to the window under the cursor; every point
 * of the leased screen is in that window). While a COVER route is armed for a
 * process its queue status page sets CIUKI_W32_QUEUE_LEASE_COVER, and
 * CIUKI_INPUT_LEASE_COVER_FD reads like CIUKI_INPUT_LEASE_FD but only while
 * the route is a COVER route (-ENODEV otherwise): USER's read without a
 * capture never takes a captured route's records. */
#define INPUT_LEASE_ROUTE 0x490Cu
#define CIUKI_INPUT_LEASE_FD (-2)
#define CIUKI_INPUT_LEASE_COVER_FD (-3)
#define CIUKI_INPUT_SOURCE_LEASE 7u
#define CIUKI_INPUT_LEASE_ARM 1u
#define CIUKI_INPUT_LEASE_RELATIVE 2u
#define CIUKI_INPUT_LEASE_CLIP 4u
#define CIUKI_INPUT_LEASE_SWAP 8u
#define CIUKI_INPUT_LEASE_COVER 16u
#define CIUKI_INPUT_LEASE_V1_SIZE 84u
/* Size 96 adds threshold1/2 and acceleration for cursor positions only.
 * Size 84 retains linear motion; raw code 1 events bypass ballistics. */
struct ciuki_input_lease {
    uint32_t size;
    uint32_t flags;
    uint32_t holder;
    uint32_t buttons;
    int32_t x;
    int32_t y;
    int32_t rx;
    int32_t ry;
    int32_t width;
    int32_t height;
    uint32_t speed;
    int32_t clip_x;
    int32_t clip_y;
    int32_t clip_w;
    int32_t clip_h;
    int32_t origin_x;
    int32_t origin_y;
    uint32_t scale;
    uint32_t delivered;
    uint32_t lost;
    uint32_t window;
    uint32_t threshold1;
    uint32_t threshold2;
    uint32_t acceleration;
};
_Static_assert(sizeof(struct ciuki_input_lease)==96,"input lease size");
/* fx-wormsmouse: the routed pointer's position for USER's GetCursorPos and
 * SetCursorPos while INPUT_LEASE_ROUTE carries the holder's mouse (Windows
 * 98 keeps one system cursor position that the mouse moves at interrupt
 * time and SetCursorPos sets; Wine 10.0 server/queue.c set_cursor_pos and
 * win32u/input.c NtUserGetCursorPos read and set that one position).
 * CIUKI_SYS_INPUT_READ on CIUKI_INPUT_LEASE_CURSOR_FD, ecx the record, edx
 * its size; only the holder of the armed route (-ENODEV otherwise). x/y are
 * the client position of the route's window, as MOTION code 0 records carry
 * it; window the route's window id (the records' generation field). Without
 * flags the call reads the position. Flag WARP sets it, clamped as motion is
 * (screen and route clip), in the same exclusion as the routed motion, so
 * every motion after the call starts from the new position; the unread
 * MOTION code 0 records after the ring's last button or wheel record take
 * the new position (Wine merge_message: the queued WM_MOUSEMOVE takes the
 * position of the cursor change); without one, a MOTION code 0 record at the
 * new position is queued (Wine set_cursor_pos queues a WM_MOUSEMOVE there).
 * Raw MOTION code 1 records are never changed. A WARP whose window is not the route's
 * window answers -EAGAIN and changes nothing. Every call returns the current
 * position, window and route sequence in the record, also with -EAGAIN. */
#define CIUKI_INPUT_LEASE_CURSOR_FD (-4)
#define CIUKI_INPUT_LEASE_CURSOR_WARP 1u
struct ciuki_input_lease_cursor {
    uint32_t size;
    uint32_t flags;
    int32_t x;
    int32_t y;
    uint32_t window;
    uint32_t sequence;
};
_Static_assert(sizeof(struct ciuki_input_lease_cursor)==24,"input lease cursor size");
struct ciuki_touchpad_settings {
    uint32_t version;
    uint32_t size;
    uint32_t tapping;
    uint32_t scrolling;
    uint32_t supported; /* GET: 1 for the admitted absolute touchpad */
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_touchpad_settings)==24,"touchpad settings size");
#define INPUT_KEYBOARD_SET 0x4905u
#pragma pack(push, 4)
struct ciuki_keyboard_settings {
    uint32_t version;
    uint32_t size;
    uint32_t delay;
    uint32_t speed;
};
#pragma pack(pop)
_Static_assert(sizeof(struct ciuki_keyboard_settings)==16,"keyboard settings size");
struct ciuki_input_event {
    uint32_t sequence; /* 0 */
    uint32_t source; /* 4 */
    uint32_t generation; /* 8 */
    uint32_t type; /* 12 */
    uint64_t monotonic_ns; /* 16 */
    int32_t code; /* 24 */
    int32_t value; /* 28 */
    int32_t value2; /* 32 */
    uint32_t lost_count; /* 36 */
};

struct ciuki_message {
    uint32_t length; /* 0 */
    uint32_t fd_count; /* 4 */
    int32_t fds[4]; /* 8 */
    uint32_t sender_pid; /* 24 */
    uint32_t sender_tid; /* 28: kernel supplied; zero on send */
    uint8_t data[256]; /* 32 */
};
/* Desktop-to-USER input for a focused member of an attachment group. */
struct ciuki_user_input_event {
    uint32_t version;
    uint32_t size;
    uint32_t tid;
    uint32_t focus;
    struct ciuki_input_event event;
};
_Static_assert(sizeof(struct ciuki_user_input_event)==56,"attached input event");

struct ciuki_pthread_mutex {
    uint32_t words[8]; /* 0 */
};

struct ciuki_pthread_cond {
    uint32_t words[4]; /* 0 */
};

struct ciuki_pthread_attr {
    uint32_t stack_bytes; /* 0 */
    uint32_t detached; /* 4 */
    uint32_t reserved[2]; /* 8 */
};

struct ciuki_pthread_mutexattr {
    uint32_t type; /* 0 */
    uint32_t reserved; /* 4 */
};

struct ciuki_pthread_condattr {
    uint32_t clock_id; /* 0 */
    uint32_t reserved; /* 4 */
};

/* F3-02: one supervisor-delegated DOS window VM per native owner.
 * dosvm(B=operation, C=record*, D=size); execution-abi.md, F3-02 amendment. */
#define CIUKI_DOSVM_VERSION 1u
#define CIUKI_DOSVM_WIDTH 640u
#define CIUKI_DOSVM_HEIGHT 480u
#define CIUKI_DOSVM_NAME_MAX 31u
#define CIUKI_DOSVM_CREATE 1u
#define CIUKI_DOSVM_PRESENT 2u
#define CIUKI_DOSVM_INPUT 3u
#define CIUKI_DOSVM_FOCUS 4u
#define CIUKI_DOSVM_CLOSE 5u
#define CIUKI_DOSVM_STATUS 6u
#define CIUKI_DOSVM_LAUNCH 7u /* arm command visibility before its final Enter */
#define CIUKI_DOSVM_PRESENT_BANDS 8u /* PRESENT plus destination 8-line damage */
#define CIUKI_DOSVM_PRESENT_SCANLINES 1u /* opt-in PRESENT_BANDS flags */
#define CIUKI_DOSVM_FULLSCREEN 9u /* focused=1 enter, 0 return to window */
#define CIUKI_DOSVM_BACKGROUND 10u /* focused=1 pause on Alt+Tab, 0 continue */
#define CIUKI_DOSVM_WAIT_PRESENT 11u /* observe frame/lifecycle events, no drawing */
#define CIUKI_DOSVM_GAME_QUERY 12u /* launch.game input; state=0 absent, 1 present, 2 pending; changed=bytes */
#define CIUKI_DOSVM_GAME_REMOVE 13u /* delegated program-management authority; no VM handle */
/* Per-title game data: launch.game input, remaining inputs zero. QUERY returns
 * changed=file bytes, reason=quota bytes. EXPORT returns files in changed and
 * destination folder in name. RESET/EXPORT require program-management authority
 * and an idle title. RESET is issued only after the UI confirms the request. */
#define CIUKI_DOSVM_SAVE_QUERY 14u
#define CIUKI_DOSVM_SAVE_RESET 15u
#define CIUKI_DOSVM_SAVE_EXPORT 16u
/* fx-4b: background verification of the DOS system image. Only version and
 * size are inputs. Returns state (below), changed = progress in per mille,
 * reason = positive errno when FAILED. No VM capability is required. */
#define CIUKI_DOSVM_IMAGE_QUERY 17u
#define CIUKI_DOSVM_TEXT 18u /* owner-only snapshot of visible BIOS text cells */
#define CIUKI_DOSVM_MARK 19u /* focused=1 pause for Mark, 0 resume */
#define CIUKI_DOSVM_CLIP_REQUEST 20u /* owner fetches transient WINOLDAP request */
#define CIUKI_DOSVM_CLIP_COMPLETE 21u /* matching serial completes it */
#define CIUKI_DOSVM_CLIP_MAX 65536u
#define CIUKI_DOSVM_CLIP_SCREEN 256u /* text-only full-screen Print Screen */
#define CIUKI_DOSVM_TEXT_MAX 16000u
/* G17 owner-bound visible OEM text and window execution policy. No pointers. */
#define CIUKI_DOSVM_TEXT_CHUNK 22u
#define CIUKI_DOSVM_POLICY 23u
/* Installed MS-DOS programs on the caller's private DOS Box C: explicit
 * C:\CIUKOWN records plus the existing C:\GAME directory discovery fallback.
 * Own-session; no VM handle. TITLE_LIST: text.buffer/text.capacity (16..4096).
 * Version 1: complete bounded "NAME\tKIB\n" list, other inputs zero;
 * ENOSPC if it does not fit. TITLE_PAGE_VERSION: "ID\tKIB\tC:\\actual\\root\n"
 * rows, name is an exclusive cursor (empty starts enumeration), focused=1
 * when another page exists. Both: changed=bytes, reason=count, state=1 when
 * the journal exists. Version negotiation: unsupported => EOPNOTSUPP.
 * TITLE_REMOVE: name is OWN:<id> for a record (id: up to eight DOS characters)
 * or an inferred 8.3 directory name. changed=KiB; exact owned files/metadata
 * or the inferred tree commit in one transaction. Record claims and base
 * paths exclude inferred tree removal. EBUSY while a DOS window holds C:,
 * ENOENT for no such program. No record is retroactively attributed. */
#define CIUKI_DOSVM_TITLE_LIST 24u
#define CIUKI_DOSVM_TITLE_REMOVE 25u
#define CIUKI_DOSVM_SESSION 26u /* owner: text buffer receives guest cwd; text.code_page is guest OEM page */
/* fx-bc-dos2: one file of the caller's own private DOS Box C: (the unified
 * base plus its journal), read without a VM, as Windows 98 reads its
 * AUTOEXEC.BAT PATH and the PIFs along it. Own-session, no VM handle,
 * read-only. Input: text.buffer holds a NUL-terminated absolute DOS path
 * ("C:\DIR\NAME.EXT", 8.3 components, at most PRIVATE_PATH_MAX bytes)
 * and text.capacity is 16..PRIVATE_FILE_MAX; all other inputs zero. Output:
 * the file's bytes in text.buffer, changed=bytes, state=1 when the journal
 * exists (0: the base alone). ENOENT absent, EFBIG larger than capacity,
 * EISDIR a directory, EINVAL a malformed path or record. */
#define CIUKI_DOSVM_PRIVATE_FILE 27u
#define CIUKI_DOSVM_PRIVATE_FILE_MAX 8192u
#define CIUKI_DOSVM_PRIVATE_PATH_MAX 128u
/* fx-props: read-only metadata/enumeration of the caller's private DOS C:.
 * No VM, same identity and deny-write journal rule as PRIVATE_FILE.
 * command.text.buffer points to this record; capacity is its exact size.
 * Input: version=1, size, path, cursor (STAT for metadata, otherwise FAT
 * directory slot, initially zero); other fields zero. Output: next cursor,
 * name (8.3), FAT attributes, bytes, cluster bytes and local FAT timestamps.
 * Empty name means end of directory. EBUSY while a DOS VM writes the view.
 * No journal is created or changed. No native C: paths are accepted. */
#define CIUKI_DOSVM_PRIVATE_ENTRY 28u
#define CIUKI_DOSVM_SAVE_MIGRATE 29u /* own idle namespace (launch.game, 0 desktop): file-level upgrade; changed=files */
/* Own-profile, idle namespace. text.buffer/capacity points to exactly one
 * save_version record; all other command inputs zero. VERSIONS input:
 * version=1, size, game (0 desktop), cursor (0 first); other fields zero.
 * Output: one checked BAK identity/date/size, updated cursor; empty archive
 * means end. RESTORE input: the returned record unchanged. Refuses stale
 * selections; verifies the complete commit chain and base before archiving
 * all displaced COWs. Explicitly overrides Reset; never deletes a journal. */
#define CIUKI_DOSVM_SAVE_VERSIONS 30u
#define CIUKI_DOSVM_SAVE_RESTORE 31u
struct ciuki_dosvm_save_version {
    uint32_t version;
    uint32_t size;
    uint32_t game;
    uint32_t cursor;
    uint32_t bytes;
    uint16_t write_date;
    uint16_t write_time;
    char base[65];
    char archive[64];
    uint8_t reserved[3];
};
/* fx-gap61 DOS-9: the caller's own private DOS drive in CiukiDOS mode.
 * Own-profile, idle namespace; text.buffer/capacity points to exactly one
 * drive_image record, all other command inputs zero. DRIVE_EXPORT input:
 * version=1, size, game (0 desktop DOS Box drive); writes the drive's
 * merged sectors to DOSM<game>.IMG in the caller's DOS store and returns the
 * first physical sector of that file (header_lba), its nonce, the drive's
 * sectors and the number of physical runs, for the real-mode CIUKIDSK.SYS
 * driver. DRIVE_ABSORB input: version, size, game, flags (DISCARD: delete
 * the image without reading it back); writes every sector the CiukiDOS
 * mode session changed into the namespace's journal as one commit, then
 * deletes the image; changed=sectors written. A namespace whose journal
 * changed after the export keeps its journal: the image is kept as
 * DOSM<game>.OLD (state=CIUKI_DOSVM_DRIVE_STALE). ENOENT: no image. */
#define CIUKI_DOSVM_DRIVE_EXPORT 32u
#define CIUKI_DOSVM_DRIVE_ABSORB 33u
#define CIUKI_DOSVM_DRIVE_DISCARD 1u /* ABSORB flags */
#define CIUKI_DOSVM_DRIVE_STALE 1u   /* ABSORB state */
struct ciuki_dosvm_drive_image {
    uint32_t version;
    uint32_t size;
    uint32_t game;
    uint32_t flags;
    uint32_t header_lba;
    uint32_t nonce[2];
    uint32_t disk_sectors;
    uint32_t runs;
    uint32_t changed;
    uint32_t state;
    uint32_t reserved[5];
};
#define CIUKI_DOSVM_PRIVATE_STAT 0xffffffffu
struct ciuki_dosvm_private_entry {
    uint32_t version;
    uint32_t size;
    uint32_t cursor;
    uint32_t attributes;
    uint32_t file_size;
    uint32_t cluster_bytes;
    uint32_t first;
    uint16_t create_date;
    uint16_t create_time;
    uint16_t access_date;
    uint16_t write_date;
    uint16_t write_time;
    uint8_t create_tenths;
    uint8_t reserved;
    char name[13];
    char padding[3];
    char path[CIUKI_DOSVM_PRIVATE_PATH_MAX];
};
#define CIUKI_DOSVM_TITLE_TEXT_MAX 4096u
/* TITLE_LIST only: explicit opt-in to paged ID/KiB/root rows, name cursor
 * and focused continuation. Version 1 keeps complete NAME/KiB rows. */
#define CIUKI_DOSVM_TITLE_PAGE_VERSION 2u
#define CIUKI_DOSVM_TEXT_BYTES 48u
struct ciuki_dosvm_text_chunk {
    uint32_t row;
    uint32_t column;
    uint32_t columns;
    uint32_t rows;
    uint8_t characters[CIUKI_DOSVM_TEXT_BYTES];
};
/* fx-pif POLICY guest_keys: the Windows shortcut keys a program receives
 * instead of the system (Windows 98 PIF Misc "Windows shortcut keys"
 * cleared). The values are the PIF "WINDOWS 386 3.0" option bits. In full
 * screen the kernel then passes Alt+Tab, Alt+Enter, Alt+PrtSc and PrtSc to
 * the guest; a windowed Alt+Enter goes on to the DOS window. Any other bit
 * returns EINVAL. */
#define CIUKI_DOSVM_KEY_ALT_TAB 0x20u
#define CIUKI_DOSVM_KEY_ALT_ESC 0x40u
#define CIUKI_DOSVM_KEY_ALT_SPACE 0x80u
#define CIUKI_DOSVM_KEY_ALT_ENTER 0x100u
#define CIUKI_DOSVM_KEY_ALT_PRTSC 0x200u
#define CIUKI_DOSVM_KEY_PRTSC 0x400u
#define CIUKI_DOSVM_KEY_CTRL_ESC 0x800u
#define CIUKI_DOSVM_KEYS 0xFE0u
#define CIUKI_DOSVM_CARET_SYSTEM 1u /* policy: windowed cursor follows desktop rate/focus */
struct ciuki_dosvm_policy {
    uint32_t marking; /* 0/1: pause at the existing guest checkpoint */
    uint32_t idle_sensitivity; /* 0..100: empty BIOS keyboard poll detection */
    uint32_t guest_keys; /* fx-pif: CIUKI_DOSVM_KEY_* bits */
    uint32_t exclusive_foreground; /* 0/1: foreground VM preference, independent of background suspension */
    uint32_t detect_windows; /* 0/1: expose the enhanced Windows compatibility version; zero preserves hiding */
    uint32_t caret_flags; /* zero preserves legacy VGA timing; CARET_SYSTEM opts in */
    uint32_t caret_blink_ms; /* 0 steady, otherwise 1..1200 ms */
    uint32_t reserved[3];
};
/* fx-pif CREATE limits (Windows 98 PIF Memory page). They overlay the damage
 * words, which CREATE takes nowhere else; zero is Auto everywhere. The
 * conventional total is the VM's INT 12h and 0040:0013 memory size, read by
 * the DOS kernel at boot. EMS, XMS and DPMI limits cap what the program gets
 * from the shared pool (handles, pages, blocks) and what the queries report;
 * NONE leaves EMS or XMS without memory. Any other value returns EINVAL. */
#define CIUKI_DOSVM_LIMIT_AUTO 0u
#define CIUKI_DOSVM_LIMIT_NONE 0xFFFFFFFFu
#define CIUKI_DOSVM_LIMIT_MAX 65535u /* KB: the PIF keeps 16-bit KB fields */
#define CIUKI_DOSVM_CONVENTIONAL_MIN 160u
#define CIUKI_DOSVM_CONVENTIONAL_MAX 640u
struct ciuki_dosvm_limits {
    uint32_t conventional_kb; /* Auto (640) or CONVENTIONAL_MIN..CONVENTIONAL_MAX */
    uint32_t ems_kb; /* Auto, NONE or 1..LIMIT_MAX */
    uint32_t xms_kb; /* Auto, NONE or 1..LIMIT_MAX */
    uint32_t dpmi_kb; /* Auto or 1..LIMIT_MAX */
};
/* CREATE-only input overlays the state/reason output words. Zero retains
 * legacy defaults: a 1024-byte initial FreeCOM environment and Uses HMA. */
#define CIUKI_DOSVM_ENVIRONMENT_MIN 256u
#define CIUKI_DOSVM_ENVIRONMENT_MAX 4096u
#define CIUKI_DOSVM_BOOT_NO_HMA 1u
#define CIUKI_DOSVM_BOOT_SLOW_VIDEO 2u /* execute the private video ROM stub before BIOS emulation */
#define CIUKI_DOSVM_BOOT_RETAIN_VIDEO 4u /* reserve VBE backing before boot, retain until VM teardown */
/* fx-l10n: the Italian national language of the guest (the CiukiOS UI
 * language, <ciuki/intl.h> ciuki_intl_dos_country): INT 21h country 039
 * information (code page 437 kept) and FreeCOM's Italian messages. */
#define CIUKI_DOSVM_BOOT_ITALIAN 8u
/* fx-bc-dos2: PIF Memory "Protected" (Windows 9x fGlobalProtect, PIF95.H
 * MEMINIT_GLOBALPROTECT). The VMM refuses application-supplied INT 21h
 * buffers that would make it write into the DOS system area (kernel data and
 * text, the CIUKIDF driver) and re-checks the DOS system structures at every
 * process event; a damaged system area stops the VM (contained fault). */
#define CIUKI_DOSVM_BOOT_PROTECT 16u
/* fx-bc-dospipe (AX-17): the creator's descriptor 0 (read end of a pipe) and
 * descriptor 1 (write end of a pipe) become the VM's redirector names
 * C:\CIUKI$\IN and C:\CIUKI$\OUT, which COMMAND.COM opens as the standard
 * input and output of a typed command ("PROG <C:\CIUKI$\IN >C:\CIUKI$\OUT"),
 * as Windows 98 IFSMgr backs a DOS handle with a ring-0 pipe handle. CREATE
 * returns EBADF when either descriptor is not such a pipe end. */
#define CIUKI_DOSVM_BOOT_STDIO 32u
#define CIUKI_DOSVM_BOOT_FLAGS 63u
struct ciuki_dosvm_boot {
    uint32_t environment_bytes; /* 0 Auto; otherwise MIN..MAX, a multiple of 16 */
    uint32_t flags; /* CIUKI_DOSVM_BOOT_FLAGS mask; all other bits must be zero */
};
#define CIUKI_DOSVM_IMAGE_UNCHECKED 0u /* not verified yet: CREATE verifies */
#define CIUKI_DOSVM_IMAGE_VERIFYING 1u
#define CIUKI_DOSVM_IMAGE_VERIFIED 2u
#define CIUKI_DOSVM_IMAGE_MISMATCH 3u /* UNIFIED.IMG differs from UNIFIED.SHA */
#define CIUKI_DOSVM_IMAGE_FAILED 4u
#define CIUKI_DOSVM_WAIT_MAX_MS 50u
#define CIUKI_DOSVM_EVENT_VIDEO 1u
#define CIUKI_DOSVM_EVENT_STATE 2u
#define CIUKI_DOSVM_EVENT_CONSOLE 4u
#define CIUKI_DOSVM_EVENT_TIMEOUT 8u
#define CIUKI_DOSVM_EVENT_CLIPBOARD 16u
/* CREATE launch.kernel: all three historical values map to unified (2).
 * Values 0/1 are retired compatibility inputs, never another kernel.
 * game is the catalog index+1, or zero for the interactive shell. */
#define CIUKI_DOSVM_CIUKIDOS 0u
#define CIUKI_DOSVM_FREEDOS13 1u
#define CIUKI_DOSVM_UNIFIED 2u /* sole CiukiDOS K2043 fork, DFV2 binding and native IFS */
#define CIUKI_DOSVM_GAME_COUNT 5u
/* f3-46 CREATE launch.memory: 0 demand-zero, pageable pool (default); 1 the
 * per-game compatibility mode, eager and resident (Windows 98 PIF "XMS/EMS
 * memory locked"). Any other value returns EINVAL. */
#define CIUKI_DOSVM_MEMORY_PAGED 0u
#define CIUKI_DOSVM_MEMORY_LOCKED 1u
/* CREATE cpu_flags: per-program Advanced compatibility setting.
 * Zero enables CPU-detected VME and guarded DPMI PVI; this bit keeps the
 * legacy software monitor for both modes. The VME name is retained for ABI compatibility.
 * Unknown bits return EINVAL. The setting applies for the session lifetime. */
#define CIUKI_DOSVM_CPU_DISABLE_VME 1u
/* CREATE port_routes: four nibbles, one per guest COM1..4. */
#define CIUKI_DOSVM_COM_DEFAULT 0u
#define CIUKI_DOSVM_COM_NULL 1u
#define CIUKI_DOSVM_COM_DISABLED 2u
#define CIUKI_DOSVM_COM_3F8 3u
#define CIUKI_DOSVM_COM_2F8 4u
#define CIUKI_DOSVM_COM_3E8 5u
#define CIUKI_DOSVM_COM_2E8 6u
#define CIUKI_DOSVM_COM_SYSTEM_BASE 7u /* 7..14: assigned system COM1..8 */
#define CIUKI_DOSVM_COM_MAX 14u
#define CIUKI_DOSVM_VIDEO_READY 1u /* STATUS.changed launch flags */
#define CIUKI_DOSVM_LAUNCH_FAILED 2u
#define CIUKI_DOSVM_FULL_SCREEN 4u /* STATUS.changed */
#define CIUKI_DOSVM_SUSPENDED 8u
#define CIUKI_DOSVM_SHELL_READY 32u /* STATUS: shell blocked for input, guest key queues empty */
#define CIUKI_DOSVM_FULLSCREEN_REFUSED 16u /* STATUS.reason is positive errno */
#define CIUKI_DOSVM_SAVE_FULL 64u /* STATUS.changed: game data quota/disk space exhausted */
#define CIUKI_DOSVM_PROGRAM_RETURNED 128u /* armed EXEC returned to its shell */
#define CIUKI_DOSVM_GRAPHICS 256u /* STATUS.changed: the guest display is in a graphics mode (VBE, BIOS or programmed VGA) */
#define CIUKI_DOSVM_FULLSCREEN_HOTKEY 512u /* STATUS.changed: the last full-screen entry or return was the user's Alt+Enter */
/* fx-bc-dospipe: STATUS exit_status. With PROGRAM_RETURNED, VALID | the
 * word INT 21h/4Dh returns for the armed program (AL exit code, AH 0 normal,
 * 1 Ctrl+C, 2 critical error, 3 TSR), read from the DOS kernel's SDA+14h
 * when its EXEC completes; zero while no value is known. */
#define CIUKI_DOSVM_EXIT_VALID 0x80000000u
#define CIUKI_DOSVM_BOOTING 0u
#define CIUKI_DOSVM_RUNNING 1u
#define CIUKI_DOSVM_STOPPED 2u
struct ciuki_dosvm_clip {
    uint32_t serial;
    uint32_t op; /* WINOLDAP AX low byte, or CLIP_SCREEN */
    uint32_t format;
    uint32_t bytes;
    uint32_t buffer;
    uint32_t capacity;
    int32_t result; /* 0 success, negative errno failure */
    uint32_t code_page; /* guest OEM page for this request */
    uint32_t reserved[2];
};
struct ciuki_dosvm_text {
    uint32_t buffer;
    uint32_t capacity;
    uint32_t columns;
    uint32_t rows;
    uint32_t cell_height;
    uint32_t code_page; /* guest OEM page; zero means not available */
    uint32_t reserved[4];
};
struct ciuki_dosvm_command {
    uint32_t version; /* 0 */
    uint32_t size; /* 4 */
    uint32_t id; /* 8 */
    uint32_t generation; /* 12 */
    int32_t surface_fd; /* 16 */
    union {
      struct {
        uint32_t state; /* 20 */
        uint32_t reason; /* 24 */
      };
      struct ciuki_dosvm_boot boot; /* 20: CREATE-only input */
    };
    uint32_t focused; /* 28 */
    uint32_t changed; /* 32 */
    uint32_t video_mode; /* 36 */
    char name[32]; /* 40 */
    union {
      struct {
       union {
        struct ciuki_input_event event; /* 72: INPUT */
        struct ciuki_dosvm_text text; /* TEXT input buffer/capacity; output OEM cells */
        struct ciuki_dosvm_clip clip; /* CLIP_REQUEST/CLIP_COMPLETE */
        struct ciuki_dosvm_policy policy;
        struct { uint32_t kernel, game, memory, reserved[7]; } launch; /* CREATE input */
        struct { uint32_t bands[2], redraw, flags, reserved[6]; } presentation; /* bands output; redraw input 0/1 */
        struct { uint32_t timeout_ms, frame_ms, events, reserved[7]; } wait; /* WAIT_PRESENT */
        uint32_t exit_status; /* 72: STATUS output, CIUKI_DOSVM_EXIT_VALID | INT 21h/4Dh AX */
       };
       union {
        struct ciuki_rect damage; /* 112 */
        struct {
         struct ciuki_dosvm_limits limits; /* 112: CREATE input (fx-pif) */
         uint32_t cpu_flags; /* 128: CREATE, CIUKI_DOSVM_CPU_* */
         uint32_t port_routes; /* 132: CREATE, four CIUKI_DOSVM_COM_* nibbles */
        };
       };
      };
      /* PRESENT_BANDS with flags=SCANLINES returns 480 exact row bits.
       * The bitmap overlays the entire event/presentation/damage tail.
       * Legacy callers (flags=0) retain the original damage rectangle.
       * An older kernel rejects flags with EINVAL; retry with flags=0. */
      struct { uint32_t bits[15], reserved; } scanlines;
      struct ciuki_dosvm_text_chunk text_chunk;
    };
};

#pragma pack(pop)

typedef struct ciuki_pthread_mutex ciuki_pthread_mutex_t;
typedef struct ciuki_pthread_cond ciuki_pthread_cond_t;
typedef struct ciuki_pthread_attr ciuki_pthread_attr_t;
typedef struct ciuki_pthread_mutexattr ciuki_pthread_mutexattr_t;
typedef struct ciuki_pthread_condattr ciuki_pthread_condattr_t;
typedef uint32_t ciuki_pthread_once_t;

/* offsetof without a second standard header (clang/GCC builtin). */
_Static_assert((char)-1 < 0, "ABI plain char is signed");
/* These describe target C objects, rather than the host's wire-record view. */
#if defined(__i386__)
_Static_assert(sizeof(char) == 1, "ABI char size");
_Static_assert(sizeof(short) == 2, "ABI short size");
_Static_assert(sizeof(int) == 4, "ABI int size");
_Static_assert(sizeof(long) == 4, "ABI long size");
_Static_assert(sizeof(void *) == 4, "ABI pointer size");
_Static_assert(sizeof(long long) == 8, "ABI long long size");
_Static_assert(sizeof(float) == 4, "ABI float size");
_Static_assert(sizeof(double) == 8, "ABI double size");
#if !defined(_WIN32)
_Static_assert(sizeof(long double) == 12, "ABI long double size");
_Static_assert(_Alignof(long double) == 4, "ABI long double alignment");
#endif
#endif
_Static_assert(sizeof(ciuki_size_t) == 4, "ciuki_size_t size");
_Static_assert(sizeof(ciuki_uintptr_t) == 4, "ciuki_uintptr_t size");
_Static_assert(sizeof(ciuki_ssize_t) == 4, "ciuki_ssize_t size");
_Static_assert(sizeof(ciuki_ptrdiff_t) == 4, "ciuki_ptrdiff_t size");
_Static_assert(sizeof(ciuki_pid_t) == 4, "ciuki_pid_t size");
_Static_assert(sizeof(ciuki_off_t) == 8, "ciuki_off_t size");
_Static_assert(sizeof(ciuki_time_t) == 8, "ciuki_time_t size");
_Static_assert(sizeof(ciuki_clock_t) == 8, "ciuki_clock_t size");
_Static_assert(sizeof(ciuki_ino_t) == 8, "ciuki_ino_t size");
_Static_assert(sizeof(ciuki_mode_t) == 4, "ciuki_mode_t size");
_Static_assert(sizeof(ciuki_nlink_t) == 4, "ciuki_nlink_t size");
_Static_assert(sizeof(ciuki_uid_t) == 4, "ciuki_uid_t size");
_Static_assert(sizeof(ciuki_gid_t) == 4, "ciuki_gid_t size");
_Static_assert(sizeof(ciuki_dev_t) == 4, "ciuki_dev_t size");
_Static_assert(sizeof(ciuki_blksize_t) == 4, "ciuki_blksize_t size");
_Static_assert(sizeof(ciuki_blkcnt_t) == 8, "ciuki_blkcnt_t size");
_Static_assert(sizeof(ciuki_pthread_t) == 4, "ciuki_pthread_t size");
_Static_assert(sizeof(ciuki_sigset_t) == 8, "ciuki_sigset_t size");
_Static_assert(sizeof(ciuki_pthread_mutex_t) == 32, "ciuki_pthread_mutex_t size");
_Static_assert(sizeof(ciuki_pthread_cond_t) == 16, "ciuki_pthread_cond_t size");
_Static_assert(sizeof(ciuki_pthread_attr_t) == 16, "ciuki_pthread_attr_t size");
_Static_assert(sizeof(ciuki_pthread_mutexattr_t) == 8, "ciuki_pthread_mutexattr_t size");
_Static_assert(sizeof(ciuki_pthread_condattr_t) == 8, "ciuki_pthread_condattr_t size");
_Static_assert(sizeof(ciuki_pthread_once_t) == 4, "ciuki_pthread_once_t size");
_Static_assert(sizeof(struct ciuki_timespec) == 16, "ciuki_timespec size");
_Static_assert(_Alignof(struct ciuki_timespec) == 4, "ciuki_timespec alignment");
_Static_assert(__builtin_offsetof(struct ciuki_timespec, tv_sec) == 0, "ciuki_timespec.tv_sec offset");
_Static_assert(__builtin_offsetof(struct ciuki_timespec, tv_nsec) == 8, "ciuki_timespec.tv_nsec offset");
_Static_assert(__builtin_offsetof(struct ciuki_timespec, reserved) == 12, "ciuki_timespec.reserved offset");
_Static_assert(sizeof(struct ciuki_timeval) == 16, "ciuki_timeval size");
_Static_assert(_Alignof(struct ciuki_timeval) == 4, "ciuki_timeval alignment");
_Static_assert(__builtin_offsetof(struct ciuki_timeval, tv_sec) == 0, "ciuki_timeval.tv_sec offset");
_Static_assert(__builtin_offsetof(struct ciuki_timeval, tv_usec) == 8, "ciuki_timeval.tv_usec offset");
_Static_assert(__builtin_offsetof(struct ciuki_timeval, reserved) == 12, "ciuki_timeval.reserved offset");
_Static_assert(sizeof(struct ciuki_stat) == 104, "ciuki_stat size");
_Static_assert(_Alignof(struct ciuki_stat) == 4, "ciuki_stat alignment");
_Static_assert(__builtin_offsetof(struct ciuki_stat, st_dev) == 0, "ciuki_stat.st_dev offset");
_Static_assert(__builtin_offsetof(struct ciuki_stat, st_mode) == 4, "ciuki_stat.st_mode offset");
_Static_assert(__builtin_offsetof(struct ciuki_stat, st_ino) == 8, "ciuki_stat.st_ino offset");
_Static_assert(__builtin_offsetof(struct ciuki_stat, st_nlink) == 16, "ciuki_stat.st_nlink offset");
_Static_assert(__builtin_offsetof(struct ciuki_stat, st_uid) == 20, "ciuki_stat.st_uid offset");
_Static_assert(__builtin_offsetof(struct ciuki_stat, st_gid) == 24, "ciuki_stat.st_gid offset");
_Static_assert(__builtin_offsetof(struct ciuki_stat, st_rdev) == 28, "ciuki_stat.st_rdev offset");
_Static_assert(__builtin_offsetof(struct ciuki_stat, st_size) == 32, "ciuki_stat.st_size offset");
_Static_assert(__builtin_offsetof(struct ciuki_stat, st_blksize) == 40, "ciuki_stat.st_blksize offset");
_Static_assert(__builtin_offsetof(struct ciuki_stat, reserved) == 44, "ciuki_stat.reserved offset");
_Static_assert(__builtin_offsetof(struct ciuki_stat, st_blocks) == 48, "ciuki_stat.st_blocks offset");
_Static_assert(__builtin_offsetof(struct ciuki_stat, st_atim) == 56, "ciuki_stat.st_atim offset");
_Static_assert(__builtin_offsetof(struct ciuki_stat, st_mtim) == 72, "ciuki_stat.st_mtim offset");
_Static_assert(__builtin_offsetof(struct ciuki_stat, st_ctim) == 88, "ciuki_stat.st_ctim offset");
_Static_assert(sizeof(struct ciuki_dirent) == 808, "ciuki_dirent size");
_Static_assert(_Alignof(struct ciuki_dirent) == 4, "ciuki_dirent alignment");
_Static_assert(__builtin_offsetof(struct ciuki_dirent, d_ino) == 0, "ciuki_dirent.d_ino offset");
_Static_assert(__builtin_offsetof(struct ciuki_dirent, d_off) == 8, "ciuki_dirent.d_off offset");
_Static_assert(__builtin_offsetof(struct ciuki_dirent, d_reclen) == 16, "ciuki_dirent.d_reclen offset");
_Static_assert(__builtin_offsetof(struct ciuki_dirent, d_namlen) == 18, "ciuki_dirent.d_namlen offset");
_Static_assert(__builtin_offsetof(struct ciuki_dirent, d_type) == 20, "ciuki_dirent.d_type offset");
_Static_assert(__builtin_offsetof(struct ciuki_dirent, d_attributes) == 21, "ciuki_dirent.d_attributes offset");
_Static_assert(__builtin_offsetof(struct ciuki_dirent, d_flags) == 22, "ciuki_dirent.d_flags offset");
_Static_assert(__builtin_offsetof(struct ciuki_dirent, reserved) == 23, "ciuki_dirent.reserved offset");
_Static_assert(__builtin_offsetof(struct ciuki_dirent, d_name) == 24, "ciuki_dirent.d_name offset");
_Static_assert(__builtin_offsetof(struct ciuki_dirent, d_size) == 792, "ciuki_dirent.d_size offset");
_Static_assert(__builtin_offsetof(struct ciuki_dirent, d_mtime) == 800, "ciuki_dirent.d_mtime offset");
_Static_assert(sizeof(struct ciuki_file_info) == 88, "ciuki_file_info size");
_Static_assert(_Alignof(struct ciuki_file_info) == 4, "ciuki_file_info alignment");
_Static_assert(__builtin_offsetof(struct ciuki_file_info, file_size) == 24, "ciuki_file_info.file_size offset");
_Static_assert(__builtin_offsetof(struct ciuki_file_info, created) == 40, "ciuki_file_info.created offset");
_Static_assert(__builtin_offsetof(struct ciuki_file_info, short_name) == 72, "ciuki_file_info.short_name offset");
_Static_assert(sizeof(struct ciuki_compression_step) == 40, "ciuki_compression_step size");
_Static_assert(__builtin_offsetof(struct ciuki_compression_step, position) == 16, "ciuki_compression_step.position offset");
_Static_assert(__builtin_offsetof(struct ciuki_compression_step, state) == 36, "ciuki_compression_step.state offset");
_Static_assert(sizeof(struct ciuki_spawn_fd) == 8, "ciuki_spawn_fd size");
_Static_assert(_Alignof(struct ciuki_spawn_fd) == 4, "ciuki_spawn_fd alignment");
_Static_assert(__builtin_offsetof(struct ciuki_spawn_fd, source) == 0, "ciuki_spawn_fd.source offset");
_Static_assert(__builtin_offsetof(struct ciuki_spawn_fd, target) == 4, "ciuki_spawn_fd.target offset");
_Static_assert(sizeof(struct ciuki_spawn_args) == 32, "ciuki_spawn_args size");
_Static_assert(_Alignof(struct ciuki_spawn_args) == 4, "ciuki_spawn_args alignment");
_Static_assert(__builtin_offsetof(struct ciuki_spawn_args, size) == 0, "ciuki_spawn_args.size offset");
_Static_assert(__builtin_offsetof(struct ciuki_spawn_args, path) == 4, "ciuki_spawn_args.path offset");
_Static_assert(__builtin_offsetof(struct ciuki_spawn_args, argv) == 8, "ciuki_spawn_args.argv offset");
_Static_assert(__builtin_offsetof(struct ciuki_spawn_args, envp) == 12, "ciuki_spawn_args.envp offset");
_Static_assert(__builtin_offsetof(struct ciuki_spawn_args, fd_list) == 16, "ciuki_spawn_args.fd_list offset");
_Static_assert(__builtin_offsetof(struct ciuki_spawn_args, fd_count) == 20, "ciuki_spawn_args.fd_count offset");
_Static_assert(__builtin_offsetof(struct ciuki_spawn_args, flags) == 24, "ciuki_spawn_args.flags offset");
_Static_assert(__builtin_offsetof(struct ciuki_spawn_args, reserved) == 28, "ciuki_spawn_args.reserved offset");
_Static_assert(sizeof(struct ciuki_thread_args) == 32, "ciuki_thread_args size");
_Static_assert(_Alignof(struct ciuki_thread_args) == 4, "ciuki_thread_args alignment");
_Static_assert(__builtin_offsetof(struct ciuki_thread_args, size) == 0, "ciuki_thread_args.size offset");
_Static_assert(__builtin_offsetof(struct ciuki_thread_args, entry) == 4, "ciuki_thread_args.entry offset");
_Static_assert(__builtin_offsetof(struct ciuki_thread_args, argument) == 8, "ciuki_thread_args.argument offset");
_Static_assert(__builtin_offsetof(struct ciuki_thread_args, return_trampoline) == 12, "ciuki_thread_args.return_trampoline offset");
_Static_assert(__builtin_offsetof(struct ciuki_thread_args, stack_bytes) == 16, "ciuki_thread_args.stack_bytes offset");
_Static_assert(__builtin_offsetof(struct ciuki_thread_args, flags) == 20, "ciuki_thread_args.flags offset");
_Static_assert(__builtin_offsetof(struct ciuki_thread_args, reserved) == 24, "ciuki_thread_args.reserved offset");
_Static_assert(sizeof(struct ciuki_mmap_args) == 32, "ciuki_mmap_args size");
_Static_assert(_Alignof(struct ciuki_mmap_args) == 4, "ciuki_mmap_args alignment");
_Static_assert(__builtin_offsetof(struct ciuki_mmap_args, size) == 0, "ciuki_mmap_args.size offset");
_Static_assert(__builtin_offsetof(struct ciuki_mmap_args, hint) == 4, "ciuki_mmap_args.hint offset");
_Static_assert(__builtin_offsetof(struct ciuki_mmap_args, length) == 8, "ciuki_mmap_args.length offset");
_Static_assert(__builtin_offsetof(struct ciuki_mmap_args, prot) == 12, "ciuki_mmap_args.prot offset");
_Static_assert(__builtin_offsetof(struct ciuki_mmap_args, flags) == 16, "ciuki_mmap_args.flags offset");
_Static_assert(__builtin_offsetof(struct ciuki_mmap_args, fd) == 20, "ciuki_mmap_args.fd offset");
_Static_assert(__builtin_offsetof(struct ciuki_mmap_args, offset) == 24, "ciuki_mmap_args.offset offset");
_Static_assert(sizeof(struct ciuki_sigaction) == 24, "ciuki_sigaction size");
_Static_assert(_Alignof(struct ciuki_sigaction) == 4, "ciuki_sigaction alignment");
_Static_assert(__builtin_offsetof(struct ciuki_sigaction, handler) == 0, "ciuki_sigaction.handler offset");
_Static_assert(__builtin_offsetof(struct ciuki_sigaction, flags) == 4, "ciuki_sigaction.flags offset");
_Static_assert(__builtin_offsetof(struct ciuki_sigaction, mask) == 8, "ciuki_sigaction.mask offset");
_Static_assert(__builtin_offsetof(struct ciuki_sigaction, restorer) == 16, "ciuki_sigaction.restorer offset");
_Static_assert(__builtin_offsetof(struct ciuki_sigaction, reserved) == 20, "ciuki_sigaction.reserved offset");
_Static_assert(sizeof(struct ciuki_siginfo) == 32, "ciuki_siginfo size");
_Static_assert(_Alignof(struct ciuki_siginfo) == 4, "ciuki_siginfo alignment");
_Static_assert(__builtin_offsetof(struct ciuki_siginfo, signo) == 0, "ciuki_siginfo.signo offset");
_Static_assert(__builtin_offsetof(struct ciuki_siginfo, code) == 4, "ciuki_siginfo.code offset");
_Static_assert(__builtin_offsetof(struct ciuki_siginfo, error) == 8, "ciuki_siginfo.error offset");
_Static_assert(__builtin_offsetof(struct ciuki_siginfo, sender_pid) == 12, "ciuki_siginfo.sender_pid offset");
_Static_assert(__builtin_offsetof(struct ciuki_siginfo, fault_addr) == 16, "ciuki_siginfo.fault_addr offset");
_Static_assert(__builtin_offsetof(struct ciuki_siginfo, vector) == 20, "ciuki_siginfo.vector offset");
_Static_assert(__builtin_offsetof(struct ciuki_siginfo, trap_error) == 24, "ciuki_siginfo.trap_error offset");
_Static_assert(__builtin_offsetof(struct ciuki_siginfo, reserved) == 28, "ciuki_siginfo.reserved offset");
_Static_assert(sizeof(struct ciuki_utsname) == 336, "ciuki_utsname size");
_Static_assert(_Alignof(struct ciuki_utsname) == 4, "ciuki_utsname alignment");
_Static_assert(__builtin_offsetof(struct ciuki_utsname, sysname) == 0, "ciuki_utsname.sysname offset");
_Static_assert(__builtin_offsetof(struct ciuki_utsname, nodename) == 65, "ciuki_utsname.nodename offset");
_Static_assert(__builtin_offsetof(struct ciuki_utsname, release) == 130, "ciuki_utsname.release offset");
_Static_assert(__builtin_offsetof(struct ciuki_utsname, version) == 195, "ciuki_utsname.version offset");
_Static_assert(__builtin_offsetof(struct ciuki_utsname, machine) == 260, "ciuki_utsname.machine offset");
_Static_assert(__builtin_offsetof(struct ciuki_utsname, reserved) == 325, "ciuki_utsname.reserved offset");
_Static_assert(__builtin_offsetof(struct ciuki_utsname, abi_version) == 328, "ciuki_utsname.abi_version offset");
_Static_assert(__builtin_offsetof(struct ciuki_utsname, realtime_source) == 332, "ciuki_utsname.realtime_source offset");
_Static_assert(sizeof(struct ciuki_ucontext) == 256, "ciuki_ucontext size");
_Static_assert(_Alignof(struct ciuki_ucontext) == 4, "ciuki_ucontext alignment");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, size) == 0, "ciuki_ucontext.size offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, flags) == 4, "ciuki_ucontext.flags offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, link) == 8, "ciuki_ucontext.link offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, stack_base) == 12, "ciuki_ucontext.stack_base offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, stack_bytes) == 16, "ciuki_ucontext.stack_bytes offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, stack_flags) == 20, "ciuki_ucontext.stack_flags offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, mask) == 24, "ciuki_ucontext.mask offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs) == 32, "ciuki_ucontext.gregs offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, cr2) == 108, "ciuki_ucontext.cr2 offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, fp_format) == 112, "ciuki_ucontext.fp_format offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, fp_state) == 116, "ciuki_ucontext.fp_state offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, reserved) == 224, "ciuki_ucontext.reserved offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[0]) == 32, "ciuki_ucontext.gs offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[1]) == 36, "ciuki_ucontext.fs offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[2]) == 40, "ciuki_ucontext.es offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[3]) == 44, "ciuki_ucontext.ds offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[4]) == 48, "ciuki_ucontext.edi offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[5]) == 52, "ciuki_ucontext.esi offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[6]) == 56, "ciuki_ucontext.ebp offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[7]) == 60, "ciuki_ucontext.esp offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[8]) == 64, "ciuki_ucontext.ebx offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[9]) == 68, "ciuki_ucontext.edx offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[10]) == 72, "ciuki_ucontext.ecx offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[11]) == 76, "ciuki_ucontext.eax offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[12]) == 80, "ciuki_ucontext.vector offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[13]) == 84, "ciuki_ucontext.error offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[14]) == 88, "ciuki_ucontext.eip offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[15]) == 92, "ciuki_ucontext.cs offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[16]) == 96, "ciuki_ucontext.eflags offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[17]) == 100, "ciuki_ucontext.user_esp offset");
_Static_assert(__builtin_offsetof(struct ciuki_ucontext, gregs[18]) == 104, "ciuki_ucontext.ss offset");
_Static_assert(sizeof(struct ciuki_signal_frame) == 320, "ciuki_signal_frame size");
_Static_assert(_Alignof(struct ciuki_signal_frame) == 4, "ciuki_signal_frame alignment");
_Static_assert(__builtin_offsetof(struct ciuki_signal_frame, restorer) == 0, "ciuki_signal_frame.restorer offset");
_Static_assert(__builtin_offsetof(struct ciuki_signal_frame, signo) == 4, "ciuki_signal_frame.signo offset");
_Static_assert(__builtin_offsetof(struct ciuki_signal_frame, siginfo_ptr) == 8, "ciuki_signal_frame.siginfo_ptr offset");
_Static_assert(__builtin_offsetof(struct ciuki_signal_frame, context_ptr) == 12, "ciuki_signal_frame.context_ptr offset");
_Static_assert(__builtin_offsetof(struct ciuki_signal_frame, size) == 16, "ciuki_signal_frame.size offset");
_Static_assert(__builtin_offsetof(struct ciuki_signal_frame, version) == 20, "ciuki_signal_frame.version offset");
_Static_assert(__builtin_offsetof(struct ciuki_signal_frame, token) == 24, "ciuki_signal_frame.token offset");
_Static_assert(__builtin_offsetof(struct ciuki_signal_frame, info) == 32, "ciuki_signal_frame.info offset");
_Static_assert(__builtin_offsetof(struct ciuki_signal_frame, context) == 64, "ciuki_signal_frame.context offset");
_Static_assert(sizeof(struct ciuki_tcb) == 64, "ciuki_tcb size");
_Static_assert(_Alignof(struct ciuki_tcb) == 4, "ciuki_tcb alignment");
_Static_assert(__builtin_offsetof(struct ciuki_tcb, self) == 0, "ciuki_tcb.self offset");
_Static_assert(__builtin_offsetof(struct ciuki_tcb, tid) == 4, "ciuki_tcb.tid offset");
_Static_assert(__builtin_offsetof(struct ciuki_tcb, reent) == 8, "ciuki_tcb.reent offset");
_Static_assert(__builtin_offsetof(struct ciuki_tcb, pthread_private) == 12, "ciuki_tcb.pthread_private offset");
_Static_assert(__builtin_offsetof(struct ciuki_tcb, stack_base) == 16, "ciuki_tcb.stack_base offset");
_Static_assert(__builtin_offsetof(struct ciuki_tcb, stack_bytes) == 20, "ciuki_tcb.stack_bytes offset");
_Static_assert(__builtin_offsetof(struct ciuki_tcb, flags) == 24, "ciuki_tcb.flags offset");
_Static_assert(__builtin_offsetof(struct ciuki_tcb, reserved) == 28, "ciuki_tcb.reserved offset");
_Static_assert(sizeof(struct ciuki_surface_info) == 24, "ciuki_surface_info size");
_Static_assert(_Alignof(struct ciuki_surface_info) == 4, "ciuki_surface_info alignment");
_Static_assert(__builtin_offsetof(struct ciuki_surface_info, size) == 0, "ciuki_surface_info.size offset");
_Static_assert(__builtin_offsetof(struct ciuki_surface_info, width) == 4, "ciuki_surface_info.width offset");
_Static_assert(__builtin_offsetof(struct ciuki_surface_info, height) == 8, "ciuki_surface_info.height offset");
_Static_assert(__builtin_offsetof(struct ciuki_surface_info, stride) == 12, "ciuki_surface_info.stride offset");
_Static_assert(__builtin_offsetof(struct ciuki_surface_info, format) == 16, "ciuki_surface_info.format offset");
_Static_assert(__builtin_offsetof(struct ciuki_surface_info, allocation_bytes) == 20, "ciuki_surface_info.allocation_bytes offset");
_Static_assert(sizeof(struct ciuki_framebuffer_info) == 48, "ciuki_framebuffer_info size");
_Static_assert(_Alignof(struct ciuki_framebuffer_info) == 4, "ciuki_framebuffer_info alignment");
_Static_assert(__builtin_offsetof(struct ciuki_framebuffer_info, size) == 0, "ciuki_framebuffer_info.size offset");
_Static_assert(__builtin_offsetof(struct ciuki_framebuffer_info, width) == 4, "ciuki_framebuffer_info.width offset");
_Static_assert(__builtin_offsetof(struct ciuki_framebuffer_info, height) == 8, "ciuki_framebuffer_info.height offset");
_Static_assert(__builtin_offsetof(struct ciuki_framebuffer_info, pitch) == 12, "ciuki_framebuffer_info.pitch offset");
_Static_assert(__builtin_offsetof(struct ciuki_framebuffer_info, bpp) == 16, "ciuki_framebuffer_info.bpp offset");
_Static_assert(__builtin_offsetof(struct ciuki_framebuffer_info, red_size) == 20, "ciuki_framebuffer_info.red_size offset");
_Static_assert(__builtin_offsetof(struct ciuki_framebuffer_info, red_pos) == 24, "ciuki_framebuffer_info.red_pos offset");
_Static_assert(__builtin_offsetof(struct ciuki_framebuffer_info, green_size) == 28, "ciuki_framebuffer_info.green_size offset");
_Static_assert(__builtin_offsetof(struct ciuki_framebuffer_info, green_pos) == 32, "ciuki_framebuffer_info.green_pos offset");
_Static_assert(__builtin_offsetof(struct ciuki_framebuffer_info, blue_size) == 36, "ciuki_framebuffer_info.blue_size offset");
_Static_assert(__builtin_offsetof(struct ciuki_framebuffer_info, blue_pos) == 40, "ciuki_framebuffer_info.blue_pos offset");
_Static_assert(__builtin_offsetof(struct ciuki_framebuffer_info, generation) == 44, "ciuki_framebuffer_info.generation offset");
_Static_assert(sizeof(struct ciuki_rect) == 24, "ciuki_rect size");
_Static_assert(_Alignof(struct ciuki_rect) == 4, "ciuki_rect alignment");
_Static_assert(__builtin_offsetof(struct ciuki_rect, src_x) == 0, "ciuki_rect.src_x offset");
_Static_assert(__builtin_offsetof(struct ciuki_rect, src_y) == 4, "ciuki_rect.src_y offset");
_Static_assert(__builtin_offsetof(struct ciuki_rect, dst_x) == 8, "ciuki_rect.dst_x offset");
_Static_assert(__builtin_offsetof(struct ciuki_rect, dst_y) == 12, "ciuki_rect.dst_y offset");
_Static_assert(__builtin_offsetof(struct ciuki_rect, width) == 16, "ciuki_rect.width offset");
_Static_assert(__builtin_offsetof(struct ciuki_rect, height) == 20, "ciuki_rect.height offset");
_Static_assert(sizeof(struct ciuki_input_event) == 40, "ciuki_input_event size");
_Static_assert(_Alignof(struct ciuki_input_event) == 4, "ciuki_input_event alignment");
_Static_assert(__builtin_offsetof(struct ciuki_input_event, sequence) == 0, "ciuki_input_event.sequence offset");
_Static_assert(__builtin_offsetof(struct ciuki_input_event, source) == 4, "ciuki_input_event.source offset");
_Static_assert(__builtin_offsetof(struct ciuki_input_event, generation) == 8, "ciuki_input_event.generation offset");
_Static_assert(__builtin_offsetof(struct ciuki_input_event, type) == 12, "ciuki_input_event.type offset");
_Static_assert(__builtin_offsetof(struct ciuki_input_event, monotonic_ns) == 16, "ciuki_input_event.monotonic_ns offset");
_Static_assert(__builtin_offsetof(struct ciuki_input_event, code) == 24, "ciuki_input_event.code offset");
_Static_assert(__builtin_offsetof(struct ciuki_input_event, value) == 28, "ciuki_input_event.value offset");
_Static_assert(__builtin_offsetof(struct ciuki_input_event, value2) == 32, "ciuki_input_event.value2 offset");
_Static_assert(__builtin_offsetof(struct ciuki_input_event, lost_count) == 36, "ciuki_input_event.lost_count offset");
_Static_assert(sizeof(struct ciuki_message) == 288, "ciuki_message size");
_Static_assert(_Alignof(struct ciuki_message) == 4, "ciuki_message alignment");
_Static_assert(__builtin_offsetof(struct ciuki_message, length) == 0, "ciuki_message.length offset");
_Static_assert(__builtin_offsetof(struct ciuki_message, fd_count) == 4, "ciuki_message.fd_count offset");
_Static_assert(__builtin_offsetof(struct ciuki_message, fds) == 8, "ciuki_message.fds offset");
_Static_assert(__builtin_offsetof(struct ciuki_message, sender_pid) == 24, "ciuki_message.sender_pid offset");
_Static_assert(__builtin_offsetof(struct ciuki_message, sender_tid) == 28, "ciuki_message.sender_tid offset");
_Static_assert(__builtin_offsetof(struct ciuki_message, data) == 32, "ciuki_message.data offset");
_Static_assert(sizeof(struct ciuki_pthread_mutex) == 32, "ciuki_pthread_mutex size");
_Static_assert(_Alignof(struct ciuki_pthread_mutex) == 4, "ciuki_pthread_mutex alignment");
_Static_assert(__builtin_offsetof(struct ciuki_pthread_mutex, words) == 0, "ciuki_pthread_mutex.words offset");
_Static_assert(sizeof(struct ciuki_pthread_cond) == 16, "ciuki_pthread_cond size");
_Static_assert(_Alignof(struct ciuki_pthread_cond) == 4, "ciuki_pthread_cond alignment");
_Static_assert(__builtin_offsetof(struct ciuki_pthread_cond, words) == 0, "ciuki_pthread_cond.words offset");
_Static_assert(sizeof(struct ciuki_pthread_attr) == 16, "ciuki_pthread_attr size");
_Static_assert(_Alignof(struct ciuki_pthread_attr) == 4, "ciuki_pthread_attr alignment");
_Static_assert(__builtin_offsetof(struct ciuki_pthread_attr, stack_bytes) == 0, "ciuki_pthread_attr.stack_bytes offset");
_Static_assert(__builtin_offsetof(struct ciuki_pthread_attr, detached) == 4, "ciuki_pthread_attr.detached offset");
_Static_assert(__builtin_offsetof(struct ciuki_pthread_attr, reserved) == 8, "ciuki_pthread_attr.reserved offset");
_Static_assert(sizeof(struct ciuki_pthread_mutexattr) == 8, "ciuki_pthread_mutexattr size");
_Static_assert(_Alignof(struct ciuki_pthread_mutexattr) == 4, "ciuki_pthread_mutexattr alignment");
_Static_assert(__builtin_offsetof(struct ciuki_pthread_mutexattr, type) == 0, "ciuki_pthread_mutexattr.type offset");
_Static_assert(__builtin_offsetof(struct ciuki_pthread_mutexattr, reserved) == 4, "ciuki_pthread_mutexattr.reserved offset");
_Static_assert(sizeof(struct ciuki_pthread_condattr) == 8, "ciuki_pthread_condattr size");
_Static_assert(_Alignof(struct ciuki_pthread_condattr) == 4, "ciuki_pthread_condattr alignment");
_Static_assert(__builtin_offsetof(struct ciuki_pthread_condattr, clock_id) == 0, "ciuki_pthread_condattr.clock_id offset");
_Static_assert(__builtin_offsetof(struct ciuki_pthread_condattr, reserved) == 4, "ciuki_pthread_condattr.reserved offset");

_Static_assert(sizeof(struct ciuki_dosvm_command) == 136, "ciuki_dosvm_command size");
_Static_assert(_Alignof(struct ciuki_dosvm_command) == 4, "ciuki_dosvm_command alignment");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, surface_fd) == 16, "ciuki_dosvm_command.surface_fd offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, name) == 40, "ciuki_dosvm_command.name offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, launch.kernel) == 72, "ciuki_dosvm_command.kernel offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, launch.game) == 76, "ciuki_dosvm_command.game offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, launch.memory) == 80, "ciuki_dosvm_command.memory offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, event) == 72, "ciuki_dosvm_command.event offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, presentation.bands[0]) == 72, "ciuki_dosvm_command.bands low offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, presentation.bands[1]) == 76, "ciuki_dosvm_command.bands high offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, presentation.redraw) == 80, "ciuki_dosvm_command.redraw offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, wait.timeout_ms) == 72, "ciuki_dosvm_command.wait timeout offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, wait.frame_ms) == 76, "ciuki_dosvm_command.wait frame offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, wait.events) == 80, "ciuki_dosvm_command.wait events offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, damage) == 112, "ciuki_dosvm_command.damage offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, limits) == 112, "ciuki_dosvm_command.limits offset");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command, policy.guest_keys) == 80, "ciuki_dosvm_command.policy.guest_keys offset");


/* F2-41 inventory layout: target and host agree at pack(4). */
_Static_assert(sizeof(struct ciuki_device_resource) == 24, "ciuki_device_resource size");
_Static_assert(_Alignof(struct ciuki_device_resource) == 4, "ciuki_device_resource alignment");
_Static_assert(__builtin_offsetof(struct ciuki_device_resource, type) == 0, "ciuki_device_resource.type offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_resource, flags) == 4, "ciuki_device_resource.flags offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_resource, start) == 8, "ciuki_device_resource.start offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_resource, end) == 16, "ciuki_device_resource.end offset");
_Static_assert(sizeof(struct ciuki_device_record) == 504, "ciuki_device_record size");
_Static_assert(_Alignof(struct ciuki_device_record) == 4, "ciuki_device_record alignment");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, id) == 0, "ciuki_device_record.id offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, class_id) == 4, "ciuki_device_record.class_id offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, bus_type) == 8, "ciuki_device_record.bus_type offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, bus) == 12, "ciuki_device_record.bus offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, slot) == 16, "ciuki_device_record.slot offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, function) == 20, "ciuki_device_record.function offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, vendor) == 24, "ciuki_device_record.vendor offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, device) == 28, "ciuki_device_record.device offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, sub_vendor) == 32, "ciuki_device_record.sub_vendor offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, sub_device) == 36, "ciuki_device_record.sub_device offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, pci_class) == 40, "ciuki_device_record.pci_class offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, subclass) == 44, "ciuki_device_record.subclass offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, prog_if) == 48, "ciuki_device_record.prog_if offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, revision) == 52, "ciuki_device_record.revision offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, state) == 56, "ciuki_device_record.state offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, activation_seq) == 60, "ciuki_device_record.activation_seq offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, generation) == 64, "ciuki_device_record.generation offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, resource_count) == 68, "ciuki_device_record.resource_count offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, flags) == 72, "ciuki_device_record.flags offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, name) == 76, "ciuki_device_record.name offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, driver) == 140, "ciuki_device_record.driver offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, reason) == 172, "ciuki_device_record.reason offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_record, resources) == 252, "ciuki_device_record.resources offset");
_Static_assert(sizeof(struct ciuki_driver_record) == 136, "ciuki_driver_record size");
_Static_assert(_Alignof(struct ciuki_driver_record) == 4, "ciuki_driver_record alignment");
_Static_assert(__builtin_offsetof(struct ciuki_driver_record, name) == 0, "ciuki_driver_record.name offset");
_Static_assert(__builtin_offsetof(struct ciuki_driver_record, build) == 32, "ciuki_driver_record.build offset");
_Static_assert(__builtin_offsetof(struct ciuki_driver_record, policy) == 64, "ciuki_driver_record.policy offset");
_Static_assert(__builtin_offsetof(struct ciuki_driver_record, bound_devices) == 128, "ciuki_driver_record.bound_devices offset");
_Static_assert(__builtin_offsetof(struct ciuki_driver_record, state) == 132, "ciuki_driver_record.state offset");
_Static_assert(sizeof(struct ciuki_device_lease) == 60, "ciuki_device_lease size");
_Static_assert(_Alignof(struct ciuki_device_lease) == 4, "ciuki_device_lease alignment");
_Static_assert(__builtin_offsetof(struct ciuki_device_lease, owner) == 0, "ciuki_device_lease.owner offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_lease, type) == 32, "ciuki_device_lease.type offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_lease, state) == 36, "ciuki_device_lease.state offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_lease, generation) == 40, "ciuki_device_lease.generation offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_lease, start) == 44, "ciuki_device_lease.start offset");
_Static_assert(__builtin_offsetof(struct ciuki_device_lease, end) == 52, "ciuki_device_lease.end offset");
_Static_assert(sizeof(struct ciuki_devices_info) == 38572, "ciuki_devices_info size");
_Static_assert(_Alignof(struct ciuki_devices_info) == 4, "ciuki_devices_info alignment");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, version) == 0, "ciuki_devices_info.version offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, size) == 4, "ciuki_devices_info.size offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, count) == 8, "ciuki_devices_info.count offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, flags) == 12, "ciuki_devices_info.flags offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, generation) == 16, "ciuki_devices_info.generation offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, driver_count) == 20, "ciuki_devices_info.driver_count offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, lease_count) == 24, "ciuki_devices_info.lease_count offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, boot_flags) == 28, "ciuki_devices_info.boot_flags offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, input_policy) == 32, "ciuki_devices_info.input_policy offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, cpu_family) == 36, "ciuki_devices_info.cpu_family offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, cpu_model) == 40, "ciuki_devices_info.cpu_model offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, cpu_stepping) == 44, "ciuki_devices_info.cpu_stepping offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, uptime_ms) == 48, "ciuki_devices_info.uptime_ms offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, cpu_vendor) == 56, "ciuki_devices_info.cpu_vendor offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, cpu_brand) == 72, "ciuki_devices_info.cpu_brand offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, boot_options) == 136, "ciuki_devices_info.boot_options offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, devices) == 264, "ciuki_devices_info.devices offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, drivers) == 32520, "ciuki_devices_info.drivers offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, leases) == 34696, "ciuki_devices_info.leases offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, cpu_signature) == 38536, "ciuki_devices_info.cpu_signature offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, cpu_brand_index) == 38540, "ciuki_devices_info.cpu_brand_index offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, cpu_extended_max) == 38544, "ciuki_devices_info.cpu_extended_max offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, cpu_cache_source) == 38548, "ciuki_devices_info.cpu_cache_source offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, cpu_cache_l1d_kb) == 38552, "ciuki_devices_info.cpu_cache_l1d_kb offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, cpu_cache_l1i_kb) == 38556, "ciuki_devices_info.cpu_cache_l1i_kb offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, cpu_cache_l2_kb) == 38560, "ciuki_devices_info.cpu_cache_l2_kb offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, cpu_cache_l3_kb) == 38564, "ciuki_devices_info.cpu_cache_l3_kb offset");
_Static_assert(__builtin_offsetof(struct ciuki_devices_info, build_number) == 38568, "ciuki_devices_info.build_number offset");

/* f5-03a: frozen i386 Win32 records (2026-10-14). */
#define CIUKI_W32_VERSION 0x1u
#define CIUKI_W32_FS_INDEX 0x9u
#define CIUKI_W32_FS_SELECTOR 0x4Bu
#define CIUKI_W32_TEB_SIZE 0x2000u
#define CIUKI_W32_LOW 0x10000u
#define CIUKI_W32_APP_LIMIT 0x70000000u
#define CIUKI_W32_BUILTIN_LIMIT 0x7FFE0000u
#define CIUKI_W32_SHARED 0x7FFE0000u
#define CIUKI_W32_GATE 0x7FFE0100u
/* Fixed ntdll entry points published at KUSER offsets 0x300 and 0x304. */
#define CIUKI_W32_NT_GATE 0x70001000u
#define CIUKI_W32_NT_RETURN 0x70001010u
#define CIUKI_W32_LIMIT 0x80000000u
#define CIUKI_W32_GRANULARITY 0x10000u
#define W32_IDENTITY 0x1u
#define W32_COUNTER 0x2u
#define W32_VM_ALLOC 0x3u
#define W32_VM_FREE 0x4u
#define W32_VM_PROTECT 0x5u
#define W32_VM_QUERY 0x6u
#define W32_DISPATCHER 0x7u
#define W32_CONTINUE 0x8u
#define W32_RAISE 0x9u
#define W32_THREAD 0xAu
#define W32_DIAGNOSTIC 0xBu
#define W32_MEM_COMMIT 0x1000u
#define W32_MEM_RESERVE 0x2000u
#define W32_MEM_DECOMMIT 0x4000u
#define W32_MEM_RELEASE 0x8000u
#define W32_MEM_FREE 0x10000u
#define W32_MEM_PRIVATE 0x20000u
#define W32_MEM_MAPPED 0x40000u
#define W32_MEM_IMAGE 0x1000000u
#define W32_MEM_TOP_DOWN 0x100000u
#define W32_PAGE_NOACCESS 0x1u
#define W32_PAGE_READONLY 0x2u
#define W32_PAGE_READWRITE 0x4u
#define W32_PAGE_WRITECOPY 0x8u
#define W32_PAGE_EXECUTE 0x10u
#define W32_PAGE_EXECUTE_READ 0x20u
#define W32_PAGE_EXECUTE_READWRITE 0x40u
#define W32_PAGE_EXECUTE_WRITECOPY 0x80u
#define W32_PAGE_GUARD 0x100u
#define W32_PAGE_NOCACHE 0x200u
#define W32_STATUS_SUCCESS 0x0u
#define W32_STATUS_UNSUCCESSFUL 0xC0000001u
#define W32_STATUS_NOT_IMPLEMENTED 0xC0000002u
#define W32_STATUS_ACCESS_VIOLATION 0xC0000005u
#define W32_STATUS_INVALID_PARAMETER 0xC000000Du
#define W32_STATUS_NO_MEMORY 0xC0000017u
#define W32_STATUS_CONFLICTING_ADDRESSES 0xC0000018u
#define W32_STATUS_ACCESS_DENIED 0xC0000022u
#define W32_STATUS_OBJECT_NAME_NOT_FOUND 0xC0000034u
#define W32_STATUS_INVALID_IMAGE_FORMAT 0xC000007Bu
#define W32_STATUS_DEVICE_BUSY 0x80000011u
#define W32_EXCEPTION_GUARD 0x80000001u
#define W32_EXCEPTION_ALIGNMENT 0x80000002u
#define W32_EXCEPTION_BREAKPOINT 0x80000003u
#define W32_EXCEPTION_SINGLE_STEP 0x80000004u
#define W32_EXCEPTION_ILLEGAL 0xC000001Du
#define W32_EXCEPTION_BOUNDS 0xC000008Cu
#define W32_EXCEPTION_DIVIDE 0xC0000094u
#define W32_EXCEPTION_OVERFLOW 0xC0000095u
#define W32_EXCEPTION_PRIVILEGED 0xC0000096u
#define W32_EXCEPTION_STACK 0xC00000FDu
#define W32_EXCEPTION_NONCONTINUABLE 0xC0000025u
#define W32_EXCEPTION_SSE 0xC00002B4u
#define W32_CONTEXT_FULL 0x10007u
#define W32_CONTEXT_FLOAT 0x10008u
#define W32_CONTEXT_EXTENDED 0x10020u
#define W32_THREAD_RESERVATION 0x10000u
#define W32_PIT_HZ 0x1234DEu
#define W32_PIT_DIVISOR 0x4A9u

struct ciuki_w32_header {
    uint32_t version;
    uint32_t size;
    uint32_t operation;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_w32_header) == 16, "ciuki_w32_header frozen size");

/* F7 copied render3d records. Addresses name bounded user RAM, never VRAM.
 * Dispatch runs on the existing display worker, except CIUKI_DRM_CONTROL_REF
 * (fx-q3cpu round 3) and CIUKI_DRM_CONTROL (round 4), which run in the
 * calling thread. State enum ordinals follow
 * the native render3d contract; unknown state is rejected before submission. */
#define W32_RENDER3D 514u
#define CIUKI_R3D_VERSION 4u
#define CIUKI_R3D_QUERY 1u
/* fx-d3d89 round 4 (lead decision 2): a QUERY whose resource is
 * CIUKI_R3D_QUERY_SYSTEM_GL asks for the formats the family's system OpenGL
 * renders (gdi32's pixel-format ranking): those of its Mesa DRM driver where
 * the render3d service has one. resource 0 asks for the native render3d
 * encoder's own formats, the ones OPEN/RESOURCE then admit. */
#define CIUKI_R3D_QUERY_SYSTEM_GL 1u
#define CIUKI_R3D_OPEN 2u
#define CIUKI_R3D_CLOSE 3u
#define CIUKI_R3D_RESOURCE 4u
#define CIUKI_R3D_FREE 5u
#define CIUKI_R3D_UPLOAD 6u
#define CIUKI_R3D_READ 7u
#define CIUKI_R3D_TEXTURE 8u
#define CIUKI_R3D_SUBMIT 9u
#define CIUKI_R3D_WAIT 10u
#define CIUKI_R3D_PRESENT 11u
/* Shared static-Mesa device control on the display worker. The token and
 * generation authenticate the existing display lease on every operation.
 * Info offsets are VRAM-relative bytes within the granted heap, never CPU
 * physical addresses/MMIO. Transfers use offsets within the selected region. */
#define CIUKI_R3D_DRM 12u
#define CIUKI_DRM_VERSION 1u
#define CIUKI_DRM_QUERY 1u
#define CIUKI_DRM_OPEN 2u
#define CIUKI_DRM_CLOSE 3u
#define CIUKI_DRM_CONTROL 4u
#define CIUKI_DRM_UPLOAD 5u
#define CIUKI_DRM_READ 6u
#define CIUKI_DRM_PRESENT 7u
/* GPU-only copy of an intact FRONT/BACK drawable allocation to scanout.
 * A separate opcode makes older kernels reject it instead of presenting the
 * wrong plane. resource selects CIUKI_DRM_FRONT or CIUKI_DRM_BACK. */
#define CIUKI_DRM_PRESENT_PLANE 8u
/* fx-glwindow: the windowed DRM client. Its token is not a lease but the
 * drawable handle the desktop gave the caller (W32_DISPLAY_DRAWABLE) with
 * the framebuffer generation; OPEN takes the drawable's size. PRESENT_WINDOW
 * copies the named intact plane (resource FRONT or BACK, bytes 0) into the
 * drawable's visible boxes at its screen position and returns levels=boxes
 * copied, ordinal_lo=the drawable stamp, width/height=its size now. */
#define CIUKI_DRM_PRESENT_WINDOW 9u
/* fx-q3cpu round 3: CONTROL with the Linux ioctl's own argument shape.
 * resource and format are CONTROL's (the family's DRM command and flags);
 * for a command buffer address/bytes name one ciuki_drm_cmdbuf_ref whose
 * ranges are the caller's own memory, which the kernel copies once (Linux
 * copy_from_user in savage_bci_cmdbuf); commands without a buffer carry
 * bytes 0. It runs in the calling thread, as a Linux DRM ioctl, not as a
 * display-worker job. Families without it answer EOPNOTSUPP; CONTROL with
 * the inline ciuki_drm_cmdbuf record stays accepted.
 * fx-q3cpu2 round 2: for a Savage command buffer, format (0 before, and
 * still valid) is the skipped vertex prefix: the number of leading bytes
 * of the vertex range, a multiple of 4 and at most vertex_bytes, that no
 * draw of this command buffer names (the bytes below its lowest vertex).
 * The kernel does not read them. A draw that names a vertex below the
 * prefix all the same is checked against whatever the client's earlier
 * command buffers left at that offset, or zeros.
 * fx-q3cpu round 5: the rage128, radeon, unichrome and nouveau ports take
 * a ciuki_drm_ioctl_ref instead (address/bytes name it, or bytes 0). The
 * kernel copies its argument once (Linux drm_ioctl's copy of the ioctl
 * argument), the port copies its data range once where upstream calls
 * copy_from_user, and the argument's reply bytes are copied back as Linux
 * copies an _IOWR argument back. CONTROL (inline) records of every family
 * get the same copy back (the family's reply bytes at the record's head). */
#define CIUKI_DRM_CONTROL_REF 10u
/* fx-anim3d: the desktop's own animation client (docs/design/window-
 * animations.md section 16). Its token is CIUKI_DRM_DESKTOP_TOKEN: live
 * while the caller is the supervisor desktop holding a presentable display
 * grant (no lease, DOS full screen or session hand-off) of this framebuffer
 * generation, as the X server owns the DRI1 front buffer. OPEN takes the
 * screen's size and gets no AGP heap. PRESENT_BOXES copies the intact plane
 * named by resource (CIUKI_DRM_FRONT or CIUKI_DRM_BACK) into the screen
 * boxes of the ciuki_present_drawable record at address (bytes its size;
 * x = y = 0, width/height the client's size, boxes in screen pixels,
 * pairwise disjoint), one BCI copy per box (Linux v6.1 savage_dispatch_swap),
 * and returns levels = boxes copied once the copies completed (round 3: or
 * queued, CIUKI_DRM_PRESENT_ASYNC below). Any other
 * process's OPEN, or a hardware render3d context, closes the desktop's
 * client first: it yields, the game's lease rules are unchanged.
 * fx-anim3d round 5: on the desktop's QUERY and OPEN, resource is the number
 * of off-screen rows (scanlines of the screen's pitch, from the first row
 * after the screen) its 2D cache keeps while the client is open, as X.Org
 * shares video memory between the DRI buffers and EXA; 0 keeps none (the
 * client takes the whole heap). The client's heap (heap_first in the reply)
 * starts after them, page aligned; QUERY answers that layout (ENOMEM when
 * its planes and the minimum texture heap do not fit), OPEN claims exactly
 * it and leaves the kept rows, and their contents, to the 2D owner (the
 * cache epoch still advances). Other tokens ignore resource on QUERY/OPEN. */
#define CIUKI_DRM_PRESENT_BOXES 11u
#define CIUKI_DRM_DESKTOP_TOKEN 0xDE5C3D01u
/* fx-anim3d round 3 (section 16.9): PRESENT_BOXES' format. With
 * CIUKI_DRM_PRESENT_ASYNC the copies may stay queued behind the frame's draw
 * (the Savage's retained ring, display3d.cfg present_overlap=1: one frame in
 * flight, the next PRESENT_BOXES waits for this one first, as Mesa 7.11.2
 * savageSwapBuffers' lastSwap); the reply's format is CIUKI_DRM_PRESENT_ASYNC
 * while they are queued, 0 once they completed. A PRESENT_BOXES with no box
 * (count 0) is the finish: everything the client queued completes and the
 * engine goes back to the 2D owner, so the desktop's CPU presents may follow.
 * Any other format bit is refused (EINVAL). */
#define CIUKI_DRM_PRESENT_ASYNC 1u
#define CIUKI_DRM_TEXTURE 1u
#define CIUKI_DRM_FRONT 2u
#define CIUKI_DRM_BACK 3u
#define CIUKI_DRM_DEPTH 4u
/* fx-agpport: the client's AGP texture heap, offsets from agp_texture. */
#define CIUKI_DRM_AGP_TEXTURE 5u
/* fx-glwindow: GPU swap of a completed owned linear copy (as PRESENT) into a
 * desktop window region instead of the leased screen. token is the drawable
 * handle the desktop gave the caller (W32_DISPLAY_DRAWABLE, owned by the
 * calling process), generation the framebuffer generation, bytes 0. The
 * kernel copies the frame's source at the drawable's screen position, one
 * BCI rectangle per visible clip box (Linux v6.1 savage_dispatch_swap), and
 * returns kind=the drawable stamp, levels=boxes copied (0: nothing visible),
 * width/height=the drawable size now (a resize asks for a new target). */
#define CIUKI_R3D_PRESENT_WINDOW 13u
struct ciuki_drm_info {
    uint32_t version;
    uint32_t driver;
    uint32_t chipset;
    uint32_t generation;
    uint32_t width;
    uint32_t height;
    uint32_t color_bits;
    uint32_t depth_bits;
    uint32_t heap_first;
    uint32_t heap_bytes;
    uint32_t front;
    uint32_t back;
    uint32_t depth;
    uint32_t color_pitch;
    uint32_t depth_pitch;
    uint32_t texture;
    uint32_t texture_bytes;
    uint32_t aperture_pitch;
    /* fx-agpport: the client's own AGP texture heap, zero bytes without
     * AGP. agp_texture is its GPU address in the AGP aperture, the value
     * Savage DRM hands Mesa as agpTextureHandle: the kernel verifier binds
     * every texture address to this extent and only the kernel copies into
     * its pages (CIUKI_DRM_AGP_TEXTURE). It grants no CPU mapping. */
    uint32_t agp_texture;
    uint32_t agp_texture_bytes;
    /* fx-legacydrm round 5 (docs/design/mesa-drm-port.md L.10):
     * CIUKI_DRM_INFO_* bits. QUERY and OPEN also take the
     * CIUKI_DRM_INFO_V1_BYTES record of earlier SDKs (the members above
     * only); such a caller gets the same layout and no flag. */
    uint32_t flags;
};
_Static_assert(sizeof(struct ciuki_drm_info) == 84, "ciuki_drm_info frozen size");
#define CIUKI_DRM_INFO_V1_BYTES 80u
/* fx-legacydrm round 5: an OPEN through the present lease (not a window
 * drawable, not the desktop's token) whose client is the leased mode's
 * size and pixel format, on a DRI1 family whose module flips: its front and
 * back planes are laid out as scanouts (the mode's pitch, the CRTC's offset
 * alignment) and the module's page flip is admitted (Linux r128_cce_flip:
 * the client's back plane becomes the CRTC scanout, the module's ring
 * programs CRTC_OFFSET). A client that flipped presents only by flipping
 * (PRESENT is refused); its close restores the console's scanout before its
 * heap is freed. */
#define CIUKI_DRM_INFO_PAGE_FLIP 1u
/* fx-d3d89 round 3: the family's DRM driver serves CIUKI_DRM_PRESENT_PLANE
 * (the GPU copy of an intact FRONT or BACK plane to the present lease's
 * scanout, a page flip without a swap). Reported on QUERY and OPEN by the
 * family's driver itself; the service clears it when the driver has no
 * present_plane, where PRESENT_PLANE answers EOPNOTSUPP (Rage 128, SiS,
 * Mach64, Radeon, tdfx, Trident, Riva 128, SiS 315 and the Linux DRM
 * module owners without one). It is a capability of the family, not of
 * the layout: CIUKI_DRM_BUFFERS keeps the OPEN's. Without it opengl32
 * selects no plane (gl_present_source) and a Direct3D 7 full-screen Flip
 * is presented by a copy into the back buffer and the ordinary swap, as
 * Wine's ddraw presents a flip without page flipping. Earlier SDKs'
 * records (CIUKI_DRM_INFO_V1_BYTES) receive no flags. */
#define CIUKI_DRM_INFO_PRESENT_PLANE 2u
/* CONTROL command streams: header, command_bytes, vertex_bytes, box_count
 * rectangles (8 bytes each), with no client pointers. Each length is checked
 * before replacing the upstream driver's native pointers with kernel RAM. */
struct ciuki_drm_cmdbuf {
    uint32_t command_bytes;
    uint32_t vertex_bytes;
    uint32_t vertex_stride;
    uint32_t box_count;
};
/* CONTROL_REF command buffer (drm_savage_cmdbuf_t without dma_idx/discard):
 * command_bytes (8-byte headers and data), vertex_bytes (the used part of
 * the client vertex buffer) and box_count 8-byte clip rectangles, each at
 * its address in the calling process. Lengths are checked before any copy. */
struct ciuki_drm_cmdbuf_ref {
    uint32_t command_address;
    uint32_t command_bytes;
    uint32_t vertex_address;
    uint32_t vertex_bytes;
    uint32_t vertex_stride;
    uint32_t box_address;
    uint32_t box_count;
};
/* fx-q3cpu round 5: CONTROL_REF of the rage128, radeon, unichrome and
 * nouveau ports. argument_address/argument_bytes: the family's CONTROL
 * record head (its ioctl argument: wire header and the Linux record), at
 * most CIUKI_DRM_IOCTL_ARGUMENT_MAX bytes; data_address/data_bytes: the
 * user memory that argument names (vertices, command words, texture rows,
 * BO contents), copied by the port itself. Both ranges are the caller's. */
struct ciuki_drm_ioctl_ref {
    uint32_t argument_address;
    uint32_t argument_bytes;
    uint32_t data_address;
    uint32_t data_bytes;
};
#define CIUKI_DRM_IOCTL_ARGUMENT_MAX 4096u
/* fx-gpuplat round 4, unified with fx-svga round 4 in round 5: the private
 * requests of a whole Linux DRM module's client
 * (docs/design/gpu-platform-complete.md 4.3, 4.8 and 13;
 * f7-family-vmware-svga3d.md S14.4). They travel as CIUKI_DRM_CONTROL_REF:
 * resource is the request below, the ciuki_drm_ioctl_ref names the record
 * as its argument (argument_bytes = the record's size, data 0). Their type
 * is 'C' (Linux DRM's own requests are type 'd', so the two never collide);
 * the encoding is Linux _IOC. They are answered by the kernel adapter and
 * never reach the module; an unknown 'C' request is ENOTTY, as Linux
 * drm_ioctl answers a foreign ioctl.
 * MAP maps the pages of the GEM object whose fake mmap offset is `offset`
 * (drm_vma_node_offset_addr, from the module's own MAP_BO/MMAP ioctl) into
 * the caller, as mmap(2) of the DRM descriptor maps it on Linux: `bytes`
 * from the object's first page, page-aligned offset, prot PROT_READ or
 * PROT_READ | PROT_WRITE (never PROT_EXEC: such a mapping is never made
 * executable), pad 0; `address` (out) is the mapping in the caller. Only
 * system/GTT pages of the object are mapped (lead decision D2); an object
 * in VRAM answers EOPNOTSUPP (the RAM shadow of 4.3 serves it). The kernel
 * revokes the mapping when the object moves, at the handle's close, at the
 * client's close and at the lease's end; an access after a revoke faults
 * the page in again from the object's new place while the client is open.
 * UNMAP removes a MAP mapping [address, address + bytes) (whole mappings).
 * PRESENT shows the caller's linear colour buffer object `handle` on its
 * lease: width x height pixels of cpp bytes (2 or 4), pitch bytes apart,
 * from byte offset. The destination is the kernel owner's (origin 0,0 of
 * the client's lease), never the caller's: the owner shows it with the
 * device (vmwgfx) or copies the rows into its scanout. Without an owner
 * implementation the answer is ENOTTY and the client presents with the
 * CPU. Nothing is copied back. */
/* 64-bit members at the i686 alignment on every compiler (the host oracles
 * compile abi.h natively): pack(4) as the other records with uint64_t. */
#pragma pack(push, 4)
struct ciuki_drm_map {
    uint64_t offset;
    uint64_t bytes;
    uint32_t prot;
    uint32_t pad;
    uint64_t address;
};
struct ciuki_drm_unmap {
    uint64_t address;
    uint64_t bytes;
};
#pragma pack(pop)
struct ciuki_drm_present {
    uint32_t handle;
    uint32_t offset;
    uint32_t pitch;
    uint32_t width;
    uint32_t height;
    uint32_t cpp;
};
#define CIUKI_DRM_IOCTL_TYPE 0x43u                /* 'C' */
#define CIUKI_DRM_IOCTL_MAP 0xC0204301u           /* _IOWR('C', 1, struct ciuki_drm_map) */
#define CIUKI_DRM_IOCTL_UNMAP 0x40104302u         /* _IOW('C', 2, struct ciuki_drm_unmap) */
#define CIUKI_DRM_IOCTL_PRESENT 0x40184303u       /* _IOW('C', 3, struct ciuki_drm_present) */

/* Authenticated VIA XvMC application transport. CONTROL_REF names this
 * record and a separate copied payload. OPEN with resource=the XVMC ioctl
 * and levels=0 opens a media-only file, without reserving Mesa's VRAM heap.
 * It serves only XVMC requests and CLOSE, and reports no Mesa buffers.
 * Object names are local to the open
 * DRM file, never DIX IDs, addresses, DRM maps or BO offsets. No payload
 * pointer survives a call. bytes must equal data_bytes; reserved is zero.
 * DECODE: mpeg control, count slice records, then their byte ranges. Slice
 * offsets are relative to that payload and exclude its record prefix.
 * MATRIX uses the original four load flags and four 64-byte tables.
 * QUERY_ATTRIBUTES returns count attribute records, bounded by bytes.
 * COPY reads/writes a logical child interval (offset=flags, direction=format).
 * PRESENT uses the authenticated file's display authority; no user clip is
 * accepted. A failed operation retains its object names and backing. */
struct ciuki_drm_xvmc {
    uint32_t version;
    uint32_t operation;
    uint32_t object;
    uint32_t context;
    uint32_t past;
    uint32_t future;
    uint32_t format;
    uint32_t width;
    uint32_t height;
    uint32_t flags;
    int32_t src_x;
    int32_t src_y;
    uint32_t src_width;
    uint32_t src_height;
    int32_t dst_x;
    int32_t dst_y;
    uint32_t dst_width;
    uint32_t dst_height;
    uint32_t bytes;
    uint32_t count;
    int32_t result;
    uint32_t reserved;
};
struct ciuki_xvmc_mpeg {
    uint32_t backward_vertical;
    uint32_t backward_horizontal;
    uint32_t forward_vertical;
    uint32_t forward_horizontal;
    uint32_t picture_structure;
    uint32_t intra_dc_precision;
    uint32_t picture_coding_type;
    uint32_t mpeg_coding;
    uint32_t flags;
};
struct ciuki_xvmc_matrix {
    int32_t load_intra;
    int32_t load_non_intra;
    int32_t load_chroma_intra;
    int32_t load_chroma_non_intra;
    uint8_t intra[64];
    uint8_t non_intra[64];
    uint8_t chroma_intra[64];
    uint8_t chroma_non_intra[64];
};
struct ciuki_xvmc_slice {
    uint32_t offset;
    uint32_t bytes;
    uint32_t code; /* 0: included start code; 1..256: PutSlice2(code-1). */
};
struct ciuki_xvmc_attribute {
    uint32_t atom;
    int32_t flags;
    int32_t minimum;
    int32_t maximum;
    char name[64];
};
#define CIUKI_DRM_IOCTL_XVMC 0xC0584304u
#define CIUKI_XVMC_VERSION 1u
#define CIUKI_XVMC_CREATE_CONTEXT 1u
#define CIUKI_XVMC_DESTROY_CONTEXT 2u
#define CIUKI_XVMC_CREATE_SURFACE 3u
#define CIUKI_XVMC_DESTROY_SURFACE 4u
#define CIUKI_XVMC_CREATE_SUBPICTURE 5u
#define CIUKI_XVMC_DESTROY_SUBPICTURE 6u
#define CIUKI_XVMC_DECODE 7u
#define CIUKI_XVMC_MATRIX 8u
#define CIUKI_XVMC_CLEAR 9u
#define CIUKI_XVMC_COMPOSITE 10u
#define CIUKI_XVMC_PALETTE 11u
#define CIUKI_XVMC_BLEND 12u
#define CIUKI_XVMC_PRESENT 13u
#define CIUKI_XVMC_HIDE 14u
#define CIUKI_XVMC_STATUS 15u
#define CIUKI_XVMC_ATTRIBUTES 16u
#define CIUKI_XVMC_SET_ATTRIBUTE 17u
#define CIUKI_XVMC_GET_ATTRIBUTE 18u
#define CIUKI_XVMC_COPY 19u
/* Discovery returns the complete, padded videoproto 2.3.2 XvMC reply in
 * payload (no private DDX creation replies). src_x/src_y select adaptor/port
 * for discovery and CREATE_CONTEXT. List replies also set count. */
#define CIUKI_XVMC_QUERY_VERSION 20u
#define CIUKI_XVMC_LIST_SURFACES 21u
#define CIUKI_XVMC_LIST_SUBPICTURES 22u

/* fx-legacydrm: DRM_IOCTL_WAIT_VBLANK of the Linux DRM core (v6.1.100
 * drm_vblank.c drm_wait_vblank_ioctl, a DRM_UNLOCKED ioctl) for a client
 * whose DRI1 family installed its module's interrupt (docs/design/
 * mesa-drm-port.md, fx-legacydrm). address/bytes name one
 * ciuki_drm_wait_vblank, copied in and copied back after the wait as an
 * _IOWR argument (also after EBUSY). Request: type is _DRM_VBLANK_ABSOLUTE
 * or _RELATIVE with NEXTONMISS, SECONDARY or high-CRTC bits (EVENT, FLIP and
 * SIGNAL are refused, EINVAL), sequence the vblank count. Reply: sequence
 * the count reached, tval_sec/tval_usec its time on the kernel's monotonic
 * clock. It runs in the calling thread without the service reservation;
 * EOPNOTSUPP when the family has no installed interrupt (Mesa's
 * VBLANK_FLAG_NO_IRQ path), EBUSY after 3 s without the vblank. */
#define CIUKI_DRM_WAIT_VBLANK 12u
struct ciuki_drm_wait_vblank {
    uint32_t type;
    uint32_t sequence;
    uint32_t tval_sec;
    uint32_t tval_usec;
};
_Static_assert(sizeof(struct ciuki_drm_wait_vblank) == 16, "ciuki_drm_wait_vblank frozen size");
/* fx-legacydrm round 5 (lead decision R4-1 (b)): the family's completion
 * ages, pointer-free. address/bytes name one ciuki_drm_ages, which the
 * kernel fills and copies back (_IOR; the caller's bytes are not read).
 * A DRI1 client reads these values from the device's registers directly in
 * Linux (Mesa 7.11.2 radeon_bo_legacy.c legacy_get_current_age: MMIO
 * GUI_SCRATCH_REG3; r128WaitForFrameCompletion: LAST_FRAME_REG); a CiukiOS
 * client has no register mapping and refreshes its copy with this control
 * while it waits. count: the ages filled, in the family's order (Radeon
 * R100/R200: 4, SCRATCH_REG0-3 = LAST_FRAME, LAST_DISPATCH, LAST_CLEAR,
 * LAST_SWI, as GET_SCRATCH reads them); unused entries 0. It never waits
 * and never enters the engine's 3D section. EOPNOTSUPP for a family without
 * ages. */
#define CIUKI_DRM_AGES 13u
#define CIUKI_DRM_AGES_MAX 7u
struct ciuki_drm_ages {
    uint32_t count;
    uint32_t age[CIUKI_DRM_AGES_MAX];
};
_Static_assert(sizeof(struct ciuki_drm_ages) == 32, "ciuki_drm_ages frozen size");
/* fx-r300 c24 (docs/design/f7-family-radeon-r300.md 21.42): the client's
 * buffers asked again after an invalidation, as a DRI2 client calls
 * DRI2GetBuffers after the X server's DRI2InvalidateBuffers event. The
 * display server invalidates a kept client's buffers when it sets another
 * mode or screen size (the client's file, handles and lease stay); the
 * client learns it from ESTALE on the request that named an invalidated
 * buffer (PRESENT of its back, PRESENT_WINDOW), the frame not shown. It then
 * sends CIUKI_DRM_BUFFERS on its open client (context, token, generation as
 * any request) with width/height its drawable's current size and format and
 * levels as at OPEN; address/bytes name one ciuki_drm_info (or the
 * CIUKI_DRM_INFO_V1_BYTES record), which the kernel fills with the new
 * layout (a new back name and pitch, GEM-opened by name as after OPEN) and
 * copies back. EOPNOTSUPP for a family that never invalidates; EAGAIN while
 * the device is away. */
#define CIUKI_DRM_BUFFERS 14u
/* fx-voodoo12 round 2: the client of a 3D-only add-in board (3dfx Voodoo
 * Graphics 121a:0001, Voodoo2 121a:0002; docs/design/f7-family-3dfx-
 * voodoo.md "fx-voodoo12"). The board is not the display: the desktop stays
 * on the primary adapter (Windows 98 Resource Kit, secondary displays) and
 * the board shows its frames through the VGA pass-through relay. Its token
 * is CIUKI_DRM_VOODOO_TOKEN, independent of any display lease or drawable
 * (generation ignored); only kind CIUKI_DRM_CONTROL is accepted, resource is
 * the board's private request and address/bytes name the request record,
 * which the kernel copies in once and copies back after the request (also
 * after an error). One session per board, owned by the opening process;
 * ENODEV without a board, EBUSY while another process owns it. */
#define CIUKI_DRM_VOODOO_TOKEN 0x3DF00012u
/* fx-drmrender (docs/directives/fx-drmrender.md): a render client, the file
 * a Linux process opens on the DRM render node (/dev/dri/renderD128:
 * drm_drv.c DRM_MINOR_RENDER, Linux v6.1.100). Its token is
 * CIUKI_DRM_RENDER_TOKEN: it holds no display lease, window drawable or
 * desktop grant, and generation is the render3d service's (the QUERY
 * reply's). OPEN with this token opens one: width, height, format and
 * levels as for QUERY, the reply the family's layout as for QUERY with
 * front, back, color_pitch and flags 0 (no lease object is named), context
 * the client's handle. Only a buffer-object (KMS-era) family serves it; a
 * DRI1 or module family answers EOPNOTSUPP. The client sends CONTROL_REF
 * (and CONTROL) and CLOSE; the kernel applies the family's own upstream
 * permission (drm_ioctl.c drm_ioctl_permit: an ioctl without
 * DRM_RENDER_ALLOW, the private CIUKI_DRM_IOCTL_PRESENT included, answers
 * EACCES). Every other kind (UPLOAD, READ, PRESENT, PRESENT_PLANE,
 * PRESENT_WINDOW, PRESENT_BOXES, BUFFERS, WAIT_VBLANK, AGES) answers
 * EACCES: present, scanout and mode set stay with the lease holder. The
 * caller must be a live process of an interactive session or a system
 * process (the render node's device permission). At most
 * CIUKI_DRM_RENDER_CLIENTS render clients per device (ENFILE beyond). A
 * render client closes at its CLOSE, at its process's exit (drm_release)
 * and with the device's render3d service; the lease holder's CLOSE, lease
 * revoke or reap leaves it open. A display mode change (a new generation)
 * keeps it only on a family whose device survives the change (the
 * backend's lease epoch, as radeon's); otherwise the family's stop closes
 * it with the service and its requests answer EACCES, as a lease
 * client's, except i915 without the KMS provider, whose stop refuses
 * (EBUSY) while a client keeps the engine handed: there a mode change
 * waits for every render client to close. */
#define CIUKI_DRM_RENDER_TOKEN 0x3D4E0D01u
#define CIUKI_DRM_RENDER_CLIENTS 8u
#define CIUKI_R3D_D16 1u
#define CIUKI_R3D_D24S8 2u
#define CIUKI_R3D_ARGB8888 1u
#define CIUKI_R3D_RGB565 4u
#define CIUKI_R3D_ARGB4444 8u
#define CIUKI_R3D_WIRE_LIMIT 6291456u
/* Per-boot sample-space qualification: shared reciprocal W ratio <=4,
 * native UV -16..16, <=256 textures, linear/qualified mip filtering and Q4
 * coverage. Sampled-alpha/blend envelopes and adapter-specific recovery/LOD
 * bounds are defined in docs/design/savage-fullsize-admission.md. */
#define CIUKI_R3D_PROJECTIVE_BILINEAR 1u
/* Earlier exact affine subset remains available after precision refusal. */
#define CIUKI_R3D_AFFINE_EXACT 2u
/* Constant nearest sampling is restricted to exact texel centers. */
#define CIUKI_R3D_NEAREST_CENTERS 4u
/* Alpha reference low two bits must be zero (no implicit rounding);
 * tested vertex alpha must be constant within each triangle. */
#define CIUKI_R3D_ALPHA_REF_6BIT 8u
/* fx-q3-savage (AGENTS.md Driver method): the device draws any vertex of the
 * wire ranges as its Mesa driver sends it; the sample-space envelopes above
 * are diagnostics only. GL_CLAMP samples as clamp-to-edge (Mesa savagetex.c
 * savage4_set_wrap_mode: GL_CLAMP and GL_CLAMP_TO_EDGE are TAM_Clamp). */
#define CIUKI_R3D_TRUSTED_SAMPLING 16u
/* Qualified sample-space policy, not a silicon precision specification. */
#define CIUKI_R3D_SAMPLE_DELTA_Q16 4096u
#define CIUKI_R3D_FILTER_FRACTION_BITS 8u
#define CIUKI_R3D_LOD_DELTA_Q8 16u
#define CIUKI_R3D_TEXTURED 1u
#define CIUKI_R3D_CLEAR_COLOR 2u
#define CIUKI_R3D_CLEAR_DEPTH 4u
#define CIUKI_R3D_DEPTH_TEST 8u
#define CIUKI_R3D_DEPTH_WRITE 16u
#define CIUKI_R3D_COPY 32u
#define CIUKI_R3D_TEXTURE1 64u
#define CIUKI_R3D_STENCIL_TEST 128u
#define CIUKI_R3D_CLEAR_STENCIL 256u
/* Wire v4: clears and triangles are clipped to ciuki_r3d_draw.scissor, a
 * non-empty rectangle inside the target in target pixels (top-left origin,
 * rows downward); Linux savage_emit_clip_rect_s4 and savage_dispatch_clear.
 * The rectangle is zero without the flag. */
#define CIUKI_R3D_SCISSOR 512u
#define CIUKI_R3D_LESS 0u
#define CIUKI_R3D_NEVER 1u
#define CIUKI_R3D_ALWAYS 2u
#define CIUKI_R3D_EQUAL 3u
#define CIUKI_R3D_LEQUAL 4u
#define CIUKI_R3D_GREATER 5u
#define CIUKI_R3D_NOTEQUAL 6u
#define CIUKI_R3D_GEQUAL 7u
#define CIUKI_R3D_ONE 0u
#define CIUKI_R3D_ZERO 1u
#define CIUKI_R3D_SRC_ALPHA 2u
#define CIUKI_R3D_INV_SRC_ALPHA 3u
/* Colour selectors are slot-specific: DST_COLOR/INV_DST_COLOR are source
 * factors; SRC_COLOR/INV_SRC_COLOR are destination factors. Alpha selectors
 * and ONE/ZERO work in either slot. Caps contain the union of selector bits. */
#define CIUKI_R3D_DST_COLOR 4u
#define CIUKI_R3D_SRC_COLOR 5u
#define CIUKI_R3D_INV_DST_COLOR 6u
#define CIUKI_R3D_INV_SRC_COLOR 7u
#define CIUKI_R3D_DST_ALPHA 8u
#define CIUKI_R3D_INV_DST_ALPHA 9u
#define CIUKI_R3D_MODULATE 0u
#define CIUKI_R3D_REPLACE 1u
#define CIUKI_R3D_ADD 2u
#define CIUKI_R3D_DECAL 3u
#define CIUKI_R3D_NEAREST 0u
#define CIUKI_R3D_BILINEAR 1u
#define CIUKI_R3D_NEAREST_MIP 2u
#define CIUKI_R3D_BILINEAR_MIP 3u
#define CIUKI_R3D_TRILINEAR 4u
#define CIUKI_R3D_TEX_ARGB8888 0u
#define CIUKI_R3D_TEX_RGBA8888 1u
#define CIUKI_R3D_TEX_RGB565 2u
#define CIUKI_R3D_TEX_ARGB4444 3u
#define CIUKI_R3D_TEX_L8 4u
#define CIUKI_R3D_TEX_A8 5u
#define CIUKI_R3D_RESOURCE_COLOR 1u
#define CIUKI_R3D_RESOURCE_D16 2u
#define CIUKI_R3D_RESOURCE_TEXTURE 3u
#define CIUKI_R3D_RESOURCE_LINEAR_COLOR 4u
#define CIUKI_R3D_RESOURCE_D24S8 5u
/* RGB565 resources keep canonical ARGB8888 shadows; no alpha attachment. */
#define CIUKI_R3D_RESOURCE_COLOR565 6u
#define CIUKI_R3D_RESOURCE_LINEAR565 7u
/* Stencil operations; zero initialized state keeps the stored value. */
#define CIUKI_R3D_STENCIL_KEEP 0u
#define CIUKI_R3D_STENCIL_ZERO 1u
#define CIUKI_R3D_STENCIL_REPLACE 2u
#define CIUKI_R3D_STENCIL_INCR 3u
#define CIUKI_R3D_STENCIL_DECR 4u
#define CIUKI_R3D_STENCIL_INVERT 5u

struct ciuki_r3d_sampler {
    uint32_t combine;
    uint32_t filter;
    uint32_t repeat_u;
    uint32_t repeat_v;
};
struct ciuki_r3d_state {
    uint32_t depth_func;
    uint32_t alpha_func;
    uint32_t alpha_ref;
    uint32_t alpha_test;
    uint32_t blend;
    uint32_t source;
    uint32_t destination;
    uint32_t flat;
    struct ciuki_r3d_sampler sampler[2];
};
struct ciuki_r3d_vertex {
    int32_t x;
    int32_t y;
    uint32_t z;
    uint32_t rhw;
    uint32_t color;
    int32_t u;
    int32_t v;
};
struct ciuki_r3d_stencil {
    uint32_t function;
    uint32_t reference;
    uint32_t read_mask;
    uint32_t write_mask;
    uint32_t fail;
    uint32_t zfail;
    uint32_t zpass;
    uint32_t clear;
};
struct ciuki_r3d_scissor {
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
};
struct ciuki_r3d_draw {
    uint32_t flags;
    uint32_t target;
    uint32_t depth;
    uint32_t texture;
    uint32_t copy_target;
    uint32_t clear_color;
    uint32_t clear_depth;
    uint32_t count;
    uint32_t texture1;
    struct ciuki_r3d_state state;
    uint32_t flat_color[256];
    int32_t uv1[768][2];
    struct ciuki_r3d_vertex vertices[768];
    struct ciuki_r3d_stencil stencil;
    struct ciuki_r3d_scissor scissor;
};
struct ciuki_r3d_caps {
    uint32_t version;
    uint32_t generation;
    uint32_t features;
    uint32_t max_size;
    uint32_t max_vertices;
    uint32_t texture_units;
    uint32_t texture_bytes;
    uint32_t max_texture_size;
    uint32_t depth_formats;
    uint32_t color_formats;
    uint32_t texture_formats;
    uint32_t depth_functions;
    uint32_t alpha_functions;
    uint32_t blend_factors;
    uint32_t combine_modes;
    uint32_t filters;
    uint32_t polygon_offset;
    uint32_t max_pixel_work;
    uint32_t max_width;
    uint32_t max_height;
    uint32_t sampling_features;
};
/* QUERY: width/height, format=color mask, kind=depth mask, levels=stencil bits;
 * address/bytes receive caps, with zero features unless the probe admits them.
 * OPEN/CLOSE: process-owned context. RESOURCE: resource kind and dimensions.
 * UPLOAD/READ: exact canonical attachment extent. TEXTURE: format is TEX_*;
 * levels tightly packed, largest first; input rows have width*texel_bytes.
 * SUBMIT: one complete ciuki_r3d_draw, copied before validation; returns fence.
 * WAIT: 64-bit sequence/ordinal split into halves; timeout capped at 100 ms.
 * Completed receipts authenticate generation/context/ordinal (sequence is then
 * informational). PRESENT: exact existing lease token, owned linear resource,
 * dimensions/pitch, completed fence; no user payload or framebuffer mapping.
 * D24S8 canonical words: increasing Z in bits 23:0, S in bits 31:24.
 * Vertex/clear Z is 0..65535 for D16, 0..16777215 for D24S8.
 * caps.polygon_offset: the polygon-offset unit of the D24S8 target in
 * 24-bit steps, the smallest depth difference the device resolves near
 * the camera (OpenGL 1.1 4.1.4 "r"); 0 or 1 means one step. The Savage
 * stores 16 significant bits of the Z it is sent and reports 256.
 * Other actions require the queried generation. result=1 means success;
 * error is positive native errno. No backend packets or VRAM addresses. */
struct ciuki_w32_render3d_args {
    struct ciuki_w32_header header;
    uint32_t action;
    uint32_t context;
    uint32_t resource;
    uint32_t kind;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t levels;
    uint32_t address;
    uint32_t bytes;
    uint32_t generation;
    uint32_t sequence_lo;
    uint32_t sequence_hi;
    uint32_t ordinal_lo;
    uint32_t ordinal_hi;
    uint32_t timeout_ms;
    uint32_t token;
    uint32_t pitch;
    uint32_t result;
    uint32_t error;
};


/* f5-05B additive loader services. OPEN returns a private read-only raw
 * snapshot; IMAGE maps that snapshot through the image-section service.
 * flags: bit 0 exact placement, bit 1 builtin region, bit 2 DATAFILE. address is in/out;
 * bytes is raw snapshot length. UNMAP releases an image view. No native fd
 * or kernel pointer crosses this boundary. WORD uses private generation-keyed
 * compare/enqueue/wake; spurious returns are allowed.
 * fx-dllcache: HEADERS (path in) resolves and authorizes the path like OPEN
 * and serves the image from the kernel image cache: address/bytes return a
 * private read-only snapshot of its SizeOfHeaders bytes only, source returns
 * the length OPEN would have returned; the file is read and hashed only when
 * its content version is not cached. W32_STATUS_NOT_IMPLEMENTED means "not
 * cacheable" (network file, invalid image, changed while read): use OPEN.
 * IMAGE with W32_LDR_CACHED maps the image whose headers HEADERS returned
 * (source/bytes: that snapshot), with the same placement flags. On success
 * the output-only W32_LDR_RELOCATED flag means fixups are already applied
 * for address. OptionalHeader.ImageBase retains the file's preferred base.
 * fx-dllcache2: for the process's own image path while the spawn's source
 * is still retained, HEADERS binds that source once: a cached EXE (the
 * bytes whose SHA-256 selected the shims) is returned as above, a retained
 * snapshot answers W32_STATUS_NOT_IMPLEMENTED (OPEN binds it as before). */
#define W32_LOADER 0x107u
#define W32_WORD 0x108u
#define W32_LDR_OPEN 1u
#define W32_LDR_IMAGE 2u
#define W32_LDR_UNMAP 3u
#define W32_LDR_HEADERS 4u
#define W32_LDR_EXACT 1u
#define W32_LDR_BUILTIN 2u
#define W32_LDR_DATAFILE 4u
#define W32_LDR_CACHED 8u
#define W32_LDR_RELOCATED 16u
struct ciuki_w32_loader_args {
    struct ciuki_w32_header header;
    uint32_t action;
    uint32_t path;
    uint32_t source;
    uint32_t bytes;
    uint32_t address;
    uint32_t flags;
};
struct ciuki_w32_word_args {
    struct ciuki_w32_header header;
    uint32_t address;
    uint32_t expected;
    uint32_t wake;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_w32_loader_args) == 40, "loader wire");
_Static_assert(sizeof(struct ciuki_w32_word_args) == 32, "word wire");

struct ciuki_w32_memory_info {
    uint32_t base;
    uint32_t allocation_base;
    uint32_t allocation_protect;
    uint32_t region_size;
    uint32_t state;
    uint32_t protect;
    uint32_t type;
};
_Static_assert(sizeof(struct ciuki_w32_memory_info) == 28, "ciuki_w32_memory_info frozen size");

struct ciuki_w32_vm {
    struct ciuki_w32_header header;
    uint32_t address;
    uint32_t bytes;
    uint32_t flags;
    uint32_t protect;
    uint32_t old_protect;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_w32_vm) == 40, "ciuki_w32_vm frozen size");

struct ciuki_w32_query {
    struct ciuki_w32_header header;
    uint32_t address;
    struct ciuki_w32_memory_info info;
};
_Static_assert(sizeof(struct ciuki_w32_query) == 48, "ciuki_w32_query frozen size");

struct ciuki_w32_identity {
    struct ciuki_w32_header header;
    uint32_t major;
    uint32_t minor;
    uint32_t build;
    uint32_t platform;
    uint32_t get_version;
    uint32_t directx;
    uint32_t cpu_features;
    char csd[16];
};
_Static_assert(sizeof(struct ciuki_w32_identity) == 60, "ciuki_w32_identity frozen size");

struct ciuki_w32_counter {
    struct ciuki_w32_header header;
    uint32_t value_lo;
    uint32_t value_hi;
    uint32_t frequency_lo;
    uint32_t frequency_hi;
};
_Static_assert(sizeof(struct ciuki_w32_counter) == 32, "ciuki_w32_counter frozen size");

struct ciuki_w32_dispatcher {
    struct ciuki_w32_header header;
    uint32_t entry;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_w32_dispatcher) == 24, "ciuki_w32_dispatcher frozen size");

struct ciuki_w32_continue {
    struct ciuki_w32_header header;
    uint32_t context;
    uint32_t reserved;
};
_Static_assert(sizeof(struct ciuki_w32_continue) == 24, "ciuki_w32_continue frozen size");

struct ciuki_w32_raise {
    struct ciuki_w32_header header;
    uint32_t exception;
    uint32_t context;
};
_Static_assert(sizeof(struct ciuki_w32_raise) == 24, "ciuki_w32_raise frozen size");

struct ciuki_w32_thread {
    struct ciuki_w32_header header;
    uint32_t entry;
    uint32_t argument;
    uint32_t trampoline;
    uint32_t stack_bytes;
    uint32_t flags;
    uint32_t tid;
};
_Static_assert(sizeof(struct ciuki_w32_thread) == 40, "ciuki_w32_thread frozen size");

/* fx-t23follow: typed UI evidence in ciuki_w32_diagnostic.payload, kind 4.
 * Strings are bounded byte arrays (not necessarily terminated). Window
 * events put the class in text; dialogs put visible static text there.
 * buttons: bit N denotes control ID N (0..30), bit 31 other button IDs.
 * result is EndDialog's signed 32-bit result when event has UI_RESULT;
 * otherwise the snapshot records show with a pending result.
 * Kernel supplies PID/TID and enforces independent process log budgets. */
#define CIUKI_W32_DIAG_UI 4u
#define CIUKI_W32_UI_MESSAGE 1u
#define CIUKI_W32_UI_DIALOG 2u
#define CIUKI_W32_UI_CREATE 3u
#define CIUKI_W32_UI_SHOW 4u
#define CIUKI_W32_UI_DESTROY 5u
#define CIUKI_W32_UI_RESULT 0x80000000u
struct ciuki_w32_ui_diagnostic {
    uint32_t event;
    uint32_t hwnd;
    uint32_t buttons;
    uint32_t result;
    char title[32];
    char text[160];
};
_Static_assert(sizeof(struct ciuki_w32_ui_diagnostic) == 208, "UI diagnostic payload size");

/* fx-safedisc round 6: protection records. A kind 1 record whose payload is
 * "protect check=SITE:DETAIL module=NAME" (tokens only, never program or
 * disc bytes) is logged as "[win32] protect" only for a process the kernel
 * traces: one whose shim set holds secdrv@1, or a process such a process
 * (or a traced one) created. The kernel answers in the record's status:
 * TRACED (logged, within the per-process budget), UNTRACED (never logged
 * for this process; the caller stops sending), or 0 before the process's
 * shim set is configured (ask again later). */
#define CIUKI_W32_DIAG_PROTECT_TRACED 1u
#define CIUKI_W32_DIAG_PROTECT_UNTRACED 2u

/* fx-safedisc R12: numeric-only observation, never an execution command.
 * Transported in ciuki_w32_diagnostic.payload; kernel owns PID, TID, window
 * and budget. A BEGIN can succeed once, only with secdrv@1. END closes the
 * window permanently. status returns ON/OFF so the observer stops sending.
 * ENTER/LEAVE: id correlates a call, value[0..3] are scalar arguments,
 * [4] their valid mask, [5..6] ECX/EDX, [7..8] result EAX/EDX,
 * [9] last error, [10] caller PC, [11] target PC, [12] signature known,
 * [13] entry-only (a void/non-returning caller-context API).
 * Exception events: [0] code, [1] exception address, [2] EIP, [3] handler,
 * [4] disposition/status, [5] changed mask; [6..21] EAX EBX ECX EDX ESI
 * EDI EBP ESP EFLAGS DR0 DR1 DR2 DR3 DR6 DR7 ContextFlags. Mask bits 0..15
 * identify changes to those fields, bit 16 EIP. No exception parameters,
 * string contents, buffer contents or arbitrary memory samples.
 * CONTEXT supplements a handler/result when segments/FPU/SIMD change:
 * [0..4] as above, [5] mask (bits 0..5 CS SS DS ES FS GS, 6 x87, 7 SIMD),
 * [6..11] new segments, [12..17] old segments, [18..21] old/new x87 and
 * old/new extended-state FNV-1a hashes. Never floating register bytes.
 * GAP: value[0] reason (1 metadata/map, 2 depth/thread slots).
 * All names are terminated tokens, not arbitrary diagnostic text. */
#define CIUKI_W32_DIAG_TRACE 5u
#define CIUKI_W32_TRACE_BEGIN 1u
#define CIUKI_W32_TRACE_END 2u
#define CIUKI_W32_TRACE_ENTER 3u
#define CIUKI_W32_TRACE_LEAVE 4u
#define CIUKI_W32_TRACE_EXCEPTION 5u
#define CIUKI_W32_TRACE_HANDLER 6u
#define CIUKI_W32_TRACE_RESULT 7u
#define CIUKI_W32_TRACE_GAP 8u
#define CIUKI_W32_TRACE_TRAP 9u
#define CIUKI_W32_TRACE_CONTEXT 10u
#define CIUKI_W32_TRACE_ON 1u
#define CIUKI_W32_TRACE_OFF 2u
#define CIUKI_W32_TRACE_LIMIT 4096u
/* Read-only process metadata, W32_S_PROCESS_INFO. Fixed-width copied data;
 * image is the NT device image name (UTF-16), times are UTC/durations in 100 ns units. */
#pragma pack(push, 4)
struct ciuki_w32_process_info {
    uint64_t creation_time;
    uint64_t exit_time;
    uint64_t kernel_time;
    uint64_t user_time;
    uint32_t handles;
    uint16_t image[288];
};
#pragma pack(pop)
_Static_assert(sizeof(struct ciuki_w32_process_info) == 612, "process info wire");

struct ciuki_w32_trace {
    uint32_t event;
    uint32_t id;
    char module[48];
    char symbol[64];
    uint32_t value[22];
};
_Static_assert(sizeof(struct ciuki_w32_trace) == 208, "trace payload size");

/* fx-hlmenu6: lease-only page telemetry, carried by the existing diagnostic
 * call. BEGIN starts one root transaction. PUBLISH freezes it once and
 * returns status 1 if this caller owes a DRAIN after leaving USER. DRAIN
 * takes only the action and reports this caller's frozen pages. CANCEL
 * discards a hidden/destroyed page. Counts and durations are inclusive per
 * message kind, so nested WM_DRAWITEM time is also inside WM_PAINT time. */
#define CIUKI_W32_DIAG_PAINT 6u
#define CIUKI_W32_PAINT_BEGIN 1u
#define CIUKI_W32_PAINT_PUBLISH 2u
#define CIUKI_W32_PAINT_CANCEL 3u
#define CIUKI_W32_PAINT_DRAIN 4u
/* Non-emitting retirement for a publisher with presentation duties.
 * Discarded snapshots contribute to the next paint summary's suppression. */
#define CIUKI_W32_PAINT_DISCARD 5u
struct ciuki_w32_paint {
    uint32_t action;
    uint32_t hwnd;
    uint32_t wall_ms;
    uint32_t erase_count;
    uint32_t erase_ms;
    uint32_t paint_count;
    uint32_t paint_ms;
    uint32_t draw_count;
    uint32_t draw_ms;
    uint32_t hold_ms;
    uint32_t vram_read_lo;
    uint32_t vram_read_hi;
    uint32_t invalidations;
    uint32_t first_caller;
    uint32_t last_caller;
    uint32_t owner_tid; /* BEGIN: GUI owner, independent of the invalidating caller */
};
_Static_assert(sizeof(struct ciuki_w32_paint) == 64, "paint payload size");

/* One-way, resident-only W32_DIAGNOSTIC observation (ESI=DIAG_PAINT).
 * Private GDI endpoints are paired by thread and nonzero sequence.
 * Brush is LOGBRUSH style + 1, zero for none. Signed device extents
 * retain mirroring. No handles, addresses, text or pixel values. */
#define CIUKI_W32_GDI_OTHER 0u
#define CIUKI_W32_GDI_CREATE 1u
#define CIUKI_W32_GDI_DELETE 2u
#define CIUKI_W32_GDI_FILL 3u
#define CIUKI_W32_GDI_BLT 4u
#define CIUKI_W32_GDI_STRETCH 5u
#define CIUKI_W32_GDI_DIB 6u
#define CIUKI_W32_GDI_SET 7u
#define CIUKI_W32_GDI_GET 8u
#define CIUKI_W32_GDI_MASK 9u
#define CIUKI_W32_GDI_KEY 10u
#define CIUKI_W32_GDI_ALPHA 11u
#define CIUKI_W32_GDI_TEXT 12u
#define CIUKI_W32_GDI_PIXEL 13u
#define CIUKI_W32_GDI_SURFACE 14u
#define CIUKI_W32_SURF_NONE 0u
#define CIUKI_W32_SURF_DIB 1u
#define CIUKI_W32_SURF_SECTION 2u
#define CIUKI_W32_SURF_DDB 3u
#define CIUKI_W32_SURF_MEMORY 4u
#define CIUKI_W32_SURF_WINDOW 5u
#define CIUKI_W32_SURF_PRIMARY 6u
#define CIUKI_W32_SURF_OFFSCREEN 7u
#define CIUKI_W32_SURF_DISPLAY 8u
#define CIUKI_W32_FMT_NONE 0u
#define CIUKI_W32_FMT_INDEXED 1u
#define CIUKI_W32_FMT_RGB555 2u
#define CIUKI_W32_FMT_RGB565 3u
#define CIUKI_W32_FMT_BGR24 4u
#define CIUKI_W32_FMT_BGRX32 5u
#define CIUKI_W32_FMT_BITFIELDS 6u
struct ciuki_w32_paint_call {
    uint32_t sequence;
    uint32_t end;
    uint32_t kind;
    uint32_t source;
    uint32_t target;
    uint32_t source_bpp;
    uint32_t target_bpp;
    int32_t source_width;
    int32_t source_height;
    int32_t width;
    int32_t height;
    uint32_t stretch;
    uint32_t rop;
    uint32_t brush;
    uint32_t clips;
    uint16_t source_format;
    uint16_t target_format;
};
_Static_assert(sizeof(struct ciuki_w32_paint_call) == 64, "resident paint marker");

/* Process-local page samples. A slow PUBLISH may append the 32-bit
 * address of one resident batch after ciuki_w32_paint in its payload.
 * BEGIN returns a one-based clock slot in status, zero if unavailable.
 * Convert cycles once at publication using the kernel calibration. When
 * use_cycles is zero the cycle fields carry millisecond deltas instead.
 * The queue page tail contains only this process's active owner counters. */
#define CIUKI_W32_PAINT_SLOW_MS 50u
#define CIUKI_W32_PAINT_TOP 8u
#define CIUKI_W32_PAINT_SLOTS 16u
#define CIUKI_W32_PAINT_CLOCKS 0x900u
struct ciuki_w32_paint_clock {
    uint32_t use_cycles;
    uint32_t user_ticks;
    uint32_t faults;
    uint32_t read;
    uint32_t written;
};
struct ciuki_w32_paint_sample {
    struct ciuki_w32_paint_call call;
    uint32_t cycles_lo;
    uint32_t cycles_hi;
    uint32_t user_ticks;
    uint32_t faults;
    uint32_t read;
    uint32_t written;
};
struct ciuki_w32_paint_total {
    uint32_t count;
    uint32_t faults;
    uint32_t cycles_lo;
    uint32_t cycles_hi;
};
struct ciuki_w32_paint_batch {
    uint32_t count;
    uint32_t dropped;
    struct ciuki_w32_paint_total totals[15];
    struct ciuki_w32_paint_sample top[CIUKI_W32_PAINT_TOP];
};
_Static_assert(sizeof(struct ciuki_w32_paint_batch) == 952, "bounded paint batch");

struct ciuki_w32_diagnostic {
    struct ciuki_w32_header header;
    uint32_t kind;
    uint32_t pid;
    uint32_t tid;
    uint32_t status;
    uint8_t payload[208];
};
_Static_assert(sizeof(struct ciuki_w32_diagnostic) == 240, "ciuki_w32_diagnostic frozen size");

struct ciuki_w32_exception {
    uint32_t code;
    uint32_t flags;
    uint32_t chain;
    uint32_t address;
    uint32_t count;
    uint32_t information[15];
};
_Static_assert(sizeof(struct ciuki_w32_exception) == 80, "ciuki_w32_exception frozen size");

struct ciuki_w32_float {
    uint32_t control;
    uint32_t status;
    uint32_t tag;
    uint32_t error_offset;
    uint32_t error_selector;
    uint32_t data_offset;
    uint32_t data_selector;
    uint8_t registers[80];
    uint32_t cr0_npx;
};
_Static_assert(sizeof(struct ciuki_w32_float) == 112, "ciuki_w32_float frozen size");

struct ciuki_w32_context {
    uint32_t flags;
    uint32_t debug[6];
    struct ciuki_w32_float floating;
    uint32_t gs;
    uint32_t fs;
    uint32_t es;
    uint32_t ds;
    uint32_t edi;
    uint32_t esi;
    uint32_t ebx;
    uint32_t edx;
    uint32_t ecx;
    uint32_t eax;
    uint32_t ebp;
    uint32_t eip;
    uint32_t cs;
    uint32_t eflags;
    uint32_t esp;
    uint32_t ss;
    uint8_t extended[512];
};
_Static_assert(sizeof(struct ciuki_w32_context) == 716, "ciuki_w32_context frozen size");

struct ciuki_w32_teb {
    uint32_t exception_list;
    uint32_t stack_base;
    uint32_t stack_limit;
    uint32_t subsystem_tib;
    uint32_t fiber;
    uint32_t arbitrary;
    uint32_t self;
    uint32_t environment;
    uint32_t pid;
    uint32_t tid;
    uint32_t rpc;
    uint32_t static_tls;
    uint32_t peb;
    uint32_t last_error;
    uint8_t private1[3544];
    uint32_t tls_slots[64];
    uint8_t private2[4336];
};
_Static_assert(sizeof(struct ciuki_w32_teb) == 8192, "ciuki_w32_teb frozen size");

struct ciuki_w32_parameters {
    uint32_t version;
    uint32_t size;
    uint32_t image_path;
    uint32_t command_line;
    uint32_t directory;
    uint32_t environment;
};
_Static_assert(sizeof(struct ciuki_w32_parameters) == 24, "ciuki_w32_parameters frozen size");

/* CiukiOS's own block of the shared page: a sequence-protected copy of the
 * kernel tick, interrupt time (tick * 10000) and system time. fx-safedisc
 * round 6 (2026-12-09): it lives at CIUKI_W32_SHARED + CIUKI_W32_SHARED_PRIVATE,
 * an offset no Windows KUSER_SHARED_DATA uses; offsets 0-0x337 carry Windows
 * XP's layout (struct ciuki_w32_kuser). Until round 5 this block sat at
 * offset 0, where XP has TickCountLow, TickCountMultiplier, InterruptTime and
 * SystemTime, so code reading XP's fields read CiukiOS values. */
#define CIUKI_W32_SHARED_PRIVATE 0xF00u
struct ciuki_w32_shared {
    uint32_t sequence;
    uint32_t tick;
    uint32_t interrupt_lo;
    uint32_t interrupt_hi;
    uint32_t system_lo;
    uint32_t system_hi;
};
_Static_assert(sizeof(struct ciuki_w32_shared) == 24, "ciuki_w32_shared frozen size");
/* fx-safedisc round 5 (lead decision 2026-12-09): Windows XP's
 * KUSER_SHARED_DATA.TickCount, a KSYSTEM_TIME at offset 0x320 of the shared
 * page (0x7FFE0320; present from Windows XP SP2, Geoff Chappell,
 * "KUSER_SHARED_DATA"), for programs that read it directly. Written in
 * KSYSTEM_TIME order: high2 first, then low, then high1; a reader retries
 * while high1 differs from high2. Round 6: the value is the millisecond
 * count GetTickCount returns (struct ciuki_w32_kuser). */
#define CIUKI_W32_SHARED_TICK_COUNT 0x320u
struct ciuki_w32_ksystem_time {
    uint32_t low;
    int32_t high1;
    int32_t high2;
};
_Static_assert(sizeof(struct ciuki_w32_ksystem_time) == 12, "ciuki_w32_ksystem_time size");
/* fx-safedisc round 6 (2026-12-09): Windows XP SP2's KUSER_SHARED_DATA at
 * CIUKI_W32_SHARED, read-only in every Win32 process (Geoff Chappell,
 * "KUSER_SHARED_DATA", offsets of version 5.1; Wine 10.0 include/ddk/wdm.h).
 * The kernel (proc/win32/counter.c) publishes, as Wine does
 * (programs/wineboot/wineboot.c, server/fd.c):
 * - TickCountLow (0) and TickCount (0x320): the millisecond count that
 *   GetTickCount returns, with TickCountMultiplier CIUKI_W32_KUSER_TICK_MULTIPLIER
 *   (1 << 24), so (TickCount * TickCountMultiplier) >> 24 is GetTickCount;
 *   the secdrv answers use the same count (kernel32 ntdevice.c);
 * - InterruptTime (100 ns since boot, TickCount * 10000), SystemTime (UTC,
 *   100 ns since 1601) and TimeZoneBias (UTC minus local time, 100 ns);
 * - the fixed fields when the page is created (sections.c), the ones Wine's
 *   wineboot fills: NtSystemRoot "C:\WINDOWS", NtProductType 1 (workstation)
 *   with ProductTypeIsValid, the NT version CIUKI_W32_KUSER_NT_MAJOR.
 *   CIUKI_W32_KUSER_NT_MINOR (5.1, suite mask 0: what the NT-route version
 *   shim reports; Windows 98 has no such page, so no Windows 98 program reads
 *   it), ProcessorFeatures as IsProcessorFeaturePresent answers and
 *   NumberOfPhysicalPages; and the highest user address (Reserved1,
 *   0x7FFEFFFF) and the system range start (Reserved3, 0x80000000), as
 *   Chappell describes them.
 * SystemCall and SystemCallReturn point into the fixed ntdll builtin.
 * Remaining fields are zero, including KdDebuggerEnabled. The private
 * call gate CIUKI_W32_GATE (0x7FFE0100) occupies three bytes in the unused
 * tail of NtSystemRoot, which XP leaves zero. */
#define CIUKI_W32_KUSER_TICK_MULTIPLIER 0x01000000u
#define CIUKI_W32_KUSER_NT_MAJOR 5u
#define CIUKI_W32_KUSER_NT_MINOR 1u
#define CIUKI_W32_KUSER_SIZE 0x338u
struct ciuki_w32_kuser {
    uint32_t tick_count_low;
    uint32_t tick_count_multiplier;
    struct ciuki_w32_ksystem_time interrupt_time;
    struct ciuki_w32_ksystem_time system_time;
    struct ciuki_w32_ksystem_time time_zone_bias;
    uint16_t image_number_low;
    uint16_t image_number_high;
    uint16_t nt_system_root[260];
    uint32_t max_stack_trace_depth;
    uint32_t crypto_exponent;
    uint32_t time_zone_id;
    uint32_t reserved2[8];
    uint32_t nt_product_type;
    uint8_t product_type_is_valid;
    uint8_t pad0[3];
    uint32_t nt_major_version;
    uint32_t nt_minor_version;
    uint8_t processor_features[64];
    uint32_t reserved1;
    uint32_t reserved3;
    uint32_t time_slip;
    uint32_t alternative_architecture;
    uint32_t pad1;
    uint32_t system_expiration_date_lo;
    uint32_t system_expiration_date_hi;
    uint32_t suite_mask;
    uint8_t kd_debugger_enabled;
    uint8_t nx_support_policy;
    uint8_t pad2[2];
    uint32_t active_console_id;
    uint32_t dismount_count;
    uint32_t com_plus_package;
    uint32_t last_system_rit_event_tick_count;
    uint32_t number_of_physical_pages;
    uint8_t safe_boot_mode;
    uint8_t pad3[3];
    uint32_t trace_logging;
    uint32_t pad4;
    uint32_t test_ret_instruction_lo;
    uint32_t test_ret_instruction_hi;
    uint32_t system_call;
    uint32_t system_call_return;
    uint32_t system_call_pad[6];
    struct ciuki_w32_ksystem_time tick_count;
    uint32_t tick_count_pad;
    uint32_t cookie;
    uint32_t pad5;
};
_Static_assert(sizeof(struct ciuki_w32_kuser) == CIUKI_W32_KUSER_SIZE, "ciuki_w32_kuser size (XP SP2)");
_Static_assert(__builtin_offsetof(struct ciuki_w32_kuser, nt_system_root) == 0x30, "KUSER NtSystemRoot");
_Static_assert(__builtin_offsetof(struct ciuki_w32_kuser, nt_product_type) == 0x264, "KUSER NtProductType");
_Static_assert(__builtin_offsetof(struct ciuki_w32_kuser, nt_major_version) == 0x26C, "KUSER NtMajorVersion");
_Static_assert(__builtin_offsetof(struct ciuki_w32_kuser, processor_features) == 0x274, "KUSER ProcessorFeatures");
_Static_assert(__builtin_offsetof(struct ciuki_w32_kuser, system_expiration_date_lo) == 0x2C8, "KUSER SystemExpirationDate");
_Static_assert(__builtin_offsetof(struct ciuki_w32_kuser, kd_debugger_enabled) == 0x2D4, "KUSER KdDebuggerEnabled");
_Static_assert(__builtin_offsetof(struct ciuki_w32_kuser, number_of_physical_pages) == 0x2E8, "KUSER NumberOfPhysicalPages");
_Static_assert(__builtin_offsetof(struct ciuki_w32_kuser, test_ret_instruction_lo) == 0x2F8, "KUSER TestRetInstruction");
_Static_assert(__builtin_offsetof(struct ciuki_w32_kuser, system_call) == 0x300, "KUSER SystemCall");
_Static_assert(__builtin_offsetof(struct ciuki_w32_kuser, system_call_return) == 0x304, "KUSER SystemCallReturn");
_Static_assert(__builtin_offsetof(struct ciuki_w32_kuser, tick_count) == CIUKI_W32_SHARED_TICK_COUNT, "KUSER TickCount");
_Static_assert(__builtin_offsetof(struct ciuki_w32_kuser, cookie) == 0x330, "KUSER Cookie");
_Static_assert(CIUKI_W32_SHARED_PRIVATE >= CIUKI_W32_KUSER_SIZE && CIUKI_W32_SHARED_PRIVATE + 24 <= 4096,
               "the private block is outside KUSER_SHARED_DATA and inside the page");

/* fx-q3msg (2026-11-20): per-process read-only queue status page at
 * CIUKI_W32_QUEUE_STATUS, the model of Wine 10.0's queue_shm_t
 * (server/protocol.def; dlls/win32u/message.c check_queue_bits). The kernel
 * writes it whenever a queue, a session latch, the desktop channel or the
 * lease input of the process changes; USER reads it to skip every W32_MESSAGE,
 * W32_SERVICE and channel call whose answer would be "nothing". A value may
 * be stale only towards "something pending" (one extra call), never towards
 * "nothing". threads[] has one record per thread that owns a message queue
 * (tid 0: free); queued/synthetic/changed are the kernel queue's QS classes
 * of queued records (WM_QUIT counts as QS_POSTMESSAGE), its MARK bits and its
 * changed bits. desktop is the desktop endpoint (descriptor + 1, 0: none). */
#define CIUKI_W32_QUEUE_STATUS 0x7FFE1000u
#define CIUKI_W32_QUEUE_VERSION 1u
#define CIUKI_W32_QUEUE_THREADS 64u
#define CIUKI_W32_QUEUE_DESKTOP 1u   /* flags: desktop channel readable, hung up or not linked */
#define CIUKI_W32_QUEUE_LEASE 2u     /* flags: routed lease input records waiting */
#define CIUKI_W32_QUEUE_IDLE 4u      /* flags: input-idle latch set and launch feedback over */
#define CIUKI_W32_QUEUE_LEASE_COVER 8u /* flags: the lease input route armed for it is a COVER route (fx-scperf) */
#define CIUKI_W32_QUEUE_SESSION 1u   /* services: W32_SVC_SESSION has a latch to return */
struct ciuki_w32_queue_thread {
    uint32_t tid;
    uint32_t sequence;
    uint32_t queued;
    uint32_t synthetic;
    uint32_t changed;
    uint32_t services;
    uint32_t reserved0;
    uint32_t reserved1;
};
_Static_assert(sizeof(struct ciuki_w32_queue_thread) == 32, "ciuki_w32_queue_thread frozen size");
struct ciuki_w32_queue_status {
    uint32_t version;
    uint32_t sequence;
    uint32_t flags;
    uint32_t desktop;
    uint32_t reserved[4];
    struct ciuki_w32_queue_thread threads[CIUKI_W32_QUEUE_THREADS];
};
_Static_assert(sizeof(struct ciuki_w32_queue_status) == 2080, "ciuki_w32_queue_status frozen size");
/* fx-cursorshm: byte offset in CIUKI_W32_QUEUE_STATUS. Independent of
 * the queue flags and of the input ring's event sequence. Zero sequence
 * means unavailable, odd means writing. Read armed/window/x/y between
 * matching even sequence loads, with acquire ordering at both ends.
 * armed=1 uses the same window and client coordinates as the cursor FD
 * (window 0 is legal). Disarm publishes armed=0 and clears the payload.
 * A reader that sees no stable snapshot within a bounded number of
 * attempts uses CIUKI_INPUT_LEASE_CURSOR_FD. */
#define CIUKI_W32_QUEUE_CURSOR 0x820u
struct ciuki_w32_queue_cursor {
    uint32_t sequence;
    uint32_t armed;
    uint32_t window;
    int32_t x;
    int32_t y;
};
_Static_assert(sizeof(struct ciuki_w32_queue_cursor) == 20, "ciuki_w32_queue_cursor size");
_Static_assert(sizeof(struct ciuki_w32_queue_status) <= CIUKI_W32_QUEUE_CURSOR &&
               CIUKI_W32_QUEUE_CURSOR + sizeof(struct ciuki_w32_queue_cursor) <= CIUKI_W32_PAINT_CLOCKS &&
               CIUKI_W32_PAINT_CLOCKS + CIUKI_W32_PAINT_SLOTS * sizeof(struct ciuki_w32_paint_clock) <= 4096,
               "cursor and paint counters fit in the process queue page");


/* F6 approved extension, 2026-10-20; public integers are SDK-owned. */
#define AF_UNSPEC 0
#define AF_INET 2
#define AF_IPX 6
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOCK_RAW 3
#define SOCK_SEQPACKET 5
#define SOCK_NONBLOCK 2048
#define SOCK_CLOEXEC 524288
#define IPPROTO_IP 0
#define IPPROTO_ICMP 1
#define IP_TTL 2
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define NSPROTO_IPX 1000
#define NSPROTO_SPX 1256
/* fx-gap61 (NW-13): SPX II sockets fall back to SPX on the wire (an SPX II
 * endpoint talks SPX to a peer that does not set the SPX II bit). */
#define NSPROTO_SPXII 1257
#define IPX_PTYPE 0x4000
#define IPX_FILTERPTYPE 0x4001
#define IPX_DSTYPE 0x4002
#define IPX_STOPFILTERPTYPE 0x4003
#define IPX_MAXSIZE 0x4006
#define IPX_ADDRESS 0x4007
#define IPX_GETNETINFO 0x4008
#define IPX_GETNETINFO_NORIP 0x4009
#define IPX_MAX_ADAPTER_NUM 0x400d
#define IPX_RECEIVE_BROADCAST 0x400f
#define IPX_IMMEDIATESPXACK 0x4010
#define SHUT_RD 0
#define SHUT_WR 1
#define SHUT_RDWR 2
#define MSG_TRUNC 32
#define CIUKI_SOCKET_IO_V2 2u
/* fx-bc-nw6: TCP urgent data (BSD urgent pointer). SO_OOB_PENDING reads 1
 * while unread out-of-band data waits outside the stream; always 0 with
 * SO_OOBINLINE (Winsock SIOCATMARK is its inverse). */
#define MSG_OOB 1
#define MSG_PEEK 2
#define MSG_DONTWAIT 64
#define MSG_NOSIGNAL 16384
#define SOL_SOCKET 1
#define SO_REUSEADDR 2
#define SO_TYPE 3
#define SO_ERROR 4
#define SO_BROADCAST 6
#define SO_SNDBUF 7
#define SO_RCVBUF 8
#define SO_KEEPALIVE 9
#define SO_RCVTIMEO 20
#define SO_SNDTIMEO 21
#define SO_RX_BYTES 22
#define SO_TX_BYTES 23
#define SO_OOBINLINE 10
#define SO_OOB_PENDING 24
#define SO_LINGER 13
#define TCP_NODELAY 1
#define POLLIN 1
#define POLLPRI 2
#define POLLOUT 4
#define POLLERR 8
#define POLLHUP 16
#define POLLNVAL 32
#define CIUKI_NET_ABI_VERSION 1
#define CIUKI_SOCKET_MAX 48
#define CIUKI_SOCKET_PROCESS_MAX 16
#define CIUKI_SOCKET_IO_MAX 32768
#define CIUKI_UDP_MAX 1472
#define CIUKI_DNS_MAX 4
#define CIUKI_NET_INFO_CONFIG 0u
#define CIUKI_NET_INFO_SOCKETS 1u
#define CIUKI_NET_INFO_STATS 2u
#define CIUKI_NET_INFO_ROUTES 3u
#define CIUKI_NET_ROUTES_MAX 4u
#define CIUKI_RESOLVE_START 1u
#define CIUKI_RESOLVE_POLL 2u
#define CIUKI_RESOLVE_CANCEL 3u
#define CIUKI_RESOLVE_PENDING 4u
#define CIUKI_NET_SOCKET_CLOSED 0u
#define CIUKI_NET_SOCKET_LISTEN 1u
#define CIUKI_NET_SOCKET_CONNECTING 2u
#define CIUKI_NET_SOCKET_CONNECTED 3u
#define CIUKI_NET_SOCKET_CLOSE_WAIT 4u
#pragma pack(push, 4)
struct ciuki_net_protocol_stats {
    uint32_t received;
    uint32_t sent;
    uint32_t dropped;
    uint32_t errors;
    uint32_t checksum_errors;
    uint32_t length_errors;
    uint32_t memory_errors;
    uint32_t protocol_errors;
};
struct ciuki_net_statistics {
    uint32_t size;
    uint32_t version;
    struct ciuki_net_protocol_stats ip;
    struct ciuki_net_protocol_stats icmp;
    struct ciuki_net_protocol_stats tcp;
    struct ciuki_net_protocol_stats udp;
    uint32_t tcp_active_opens;
    uint32_t tcp_passive_opens;
    uint32_t tcp_failed_connects;
    uint32_t tcp_resets;
    uint32_t tcp_retransmitted;
    uint32_t tcp_received;
    uint32_t tcp_sent;
    uint32_t tcp_receive_errors;
    uint32_t tcp_reset_segments;
    uint32_t udp_no_ports;
    uint32_t udp_receive_errors;
    uint32_t tcp_connections;
};
struct ciuki_net_route {
    uint32_t destination;
    uint32_t mask;
    uint32_t gateway;
    uint32_t interface_address;
};
struct ciuki_net_routes {
    uint32_t size;
    uint32_t version;
    uint32_t count;
    uint32_t reserved;
    struct ciuki_net_route routes[CIUKI_NET_ROUTES_MAX];
};
struct ciuki_resolve_query {
    uint32_t size;
    uint32_t version;
    uint32_t action;
    uint32_t token;
    uint32_t name;
    uint32_t name_bytes;
    uint32_t address;
    int32_t status;
};
struct ciuki_net_socket_info {
    uint32_t pid;
    uint32_t type;
    uint32_t state;
    uint32_t local_address;
    uint16_t local_port;
    uint16_t peer_port;
    uint32_t peer_address;
};
struct ciuki_net_socket_list {
    uint32_t version;
    uint32_t size;
    uint32_t count;
    uint32_t reserved;
    struct ciuki_net_socket_info sockets[CIUKI_SOCKET_MAX];
};
struct ciuki_sockaddr_in {
    uint16_t family;
    uint16_t port;
    uint32_t address;
    uint8_t zero[8];
};
/* Native 16-byte carrier; Winsock SOCKADDR_IPX omits reserved. */
struct ciuki_sockaddr_ipx {
    uint16_t family;
    uint8_t network[4];
    uint8_t node[6];
    uint16_t socket;
    uint16_t reserved;
};
struct ciuki_ipx_address_data {
    int32_t adapternum;
    uint8_t netnum[4];
    uint8_t nodenum[6];
    uint8_t wan;
    uint8_t status;
    int32_t maxpkt;
    uint32_t linkspeed;
};
struct ciuki_ipx_netnum_data {
    uint8_t netnum[4];
    uint16_t hopcount;
    uint16_t netdelay;
    int32_t cardnum;
    uint8_t router[6];
    uint16_t reserved;
};
struct ciuki_socket_linger {
    int32_t on;
    int32_t seconds;
};
struct ciuki_socket_io {
    uint32_t size;
    uint32_t version;
    int32_t fd;
    uint32_t buffer;
    uint32_t bytes;
    uint32_t flags;
    uint32_t address;
    uint32_t address_length;
    /* v1: both zero. v2 receive: [0] optional output u32 flags pointer
     * (MSG_TRUNC for a discarded datagram tail), [1] zero. v2 send: zero. */
    uint32_t reserved[2];
};
/* SOCKOPT operation 0 gets, 1 sets. Operation 2 consumes the socket fd and
 * waits for final IPv4 UDP endpoint deletion; other references retain it.
 * For operation 2, level/name/value/length/reserved must all be zero.
 * Syscall CLOSE (35) still reads only EBX and defers transport deletion. */
#define CIUKI_SOCKOPT_CLOSE_WAIT_UDP 2u
struct ciuki_socket_option {
    uint32_t size;
    uint32_t version;
    int32_t fd;
    uint32_t operation;
    int32_t level;
    int32_t name;
    uint32_t value;
    uint32_t length;
    uint32_t reserved[2];
};
struct ciuki_pollfd {
    int32_t fd;
    int16_t events;
    int16_t revents;
};
struct ciuki_resolve4 {
    uint32_t size;
    uint32_t version;
    uint32_t name;
    uint32_t name_bytes;
    uint32_t address;
    int32_t status;
    uint32_t reserved[2];
};
struct ciuki_netctl {
    uint32_t size;
    uint32_t version;
    uint32_t operation;
    uint32_t interface_id;
    int32_t authority_fd;
    uint32_t payload;
    uint32_t payload_bytes;
    uint32_t reserved;
};
struct ciuki_socket_timeval {
    int64_t seconds;
    int32_t microseconds;
    uint32_t zero;
};
/* Authenticated accepted native desktop client identity. W32_SVC_NATIVE_IDENTITY
 * takes the accepted client PID in pid, this output address in endpoint.
 * Only the owning session desktop may query its retained accepted link. */
struct ciuki_w32_native_identity {
    uint32_t pid;
    uint32_t endpoint;
    char path[260];
};

#pragma pack(pop)
#endif /* CIUKI_ABI_H */
