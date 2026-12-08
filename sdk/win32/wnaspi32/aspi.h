/* ASPI for Win32 records (fx-safedisc), as WNASPI32.DLL callers lay them
 * out: one-byte packing, 32-bit pointers. Field names and values follow the
 * Adaptec "ASPI for Win32 Technical Reference" (1997) and the Windows 95
 * DDK, cross-checked with Wine include/wnaspi32.h; the sizes are those
 * Windows 98 SE's APIX.VXD checks. Sources: docs/validation/fx-safedisc.md.
 * Private to the DLL and its host tests; not an SDK header.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_WNASPI32_ASPI_H
#define CIUKI_WNASPI32_ASPI_H
#include <stdint.h>

#define ASPI_SENSE_LEN 14u
/* SRB_Cmd */
#define SC_HA_INQUIRY 0x00u
#define SC_GET_DEV_TYPE 0x01u
#define SC_EXEC_SCSI_CMD 0x02u
#define SC_ABORT_SRB 0x03u
#define SC_RESET_DEV 0x04u
#define SC_SET_HA_PARMS 0x05u
#define SC_GET_DISK_INFO 0x06u
#define SC_RESCAN_SCSI_BUS 0x07u
#define SC_GETSET_TIMEOUTS 0x08u
/* SRB_Flags */
#define SRB_POSTING 0x01u
#define SRB_ENABLE_RESIDUAL_COUNT 0x04u
#define SRB_DIR_IN 0x08u
#define SRB_DIR_OUT 0x10u
#define SRB_EVENT_NOTIFY 0x40u
/* SRB_Status */
#define SS_PENDING 0x00u
#define SS_COMP 0x01u
#define SS_ABORTED 0x02u
#define SS_ABORT_FAIL 0x03u
#define SS_ERR 0x04u
#define SS_INVALID_CMD 0x80u
#define SS_INVALID_HA 0x81u
#define SS_NO_DEVICE 0x82u
#define SS_INVALID_SRB 0xe0u
#define SS_BUFFER_ALIGN 0xe1u
#define SS_ILLEGAL_MODE 0xe2u
#define SS_NO_ASPI 0xe3u
#define SS_FAILED_INIT 0xe4u
#define SS_ASPI_IS_BUSY 0xe5u
#define SS_BUFFER_TO_BIG 0xe6u
#define SS_MISMATCHED_COMPONENTS 0xe7u
#define SS_NO_ADAPTERS 0xe8u
#define SS_INSUFFICIENT_RESOURCES 0xe9u
#define SS_ASPI_IS_SHUTDOWN 0xeau
#define SS_BAD_INSTALL 0xebu
/* SRB_HaStat */
#define HASTAT_OK 0x00u
#define HASTAT_TIMEOUT 0x09u
#define HASTAT_COMMAND_TIMEOUT 0x0bu
#define HASTAT_SEL_TO 0x11u
#define HASTAT_DO_DU 0x12u /* data overrun */
/* SRB_TargStat (SCSI status byte) */
#define ASPI_STATUS_GOOD 0x00u
#define ASPI_STATUS_CHKCOND 0x02u
#define ASPI_DTYPE_CDROM 0x05u

#pragma pack(push, 1)
struct aspi_header {
    uint8_t cmd, status, ha, flags;
    uint32_t hdr_rsvd;
};
struct aspi_ha_inquiry {
    struct aspi_header h;
    uint8_t count, scsi_id;
    uint8_t manager[16], identifier[16], unique[16];
    uint16_t rsvd1;
};
struct aspi_dev_type {
    struct aspi_header h;
    uint8_t target, lun, type, rsvd1;
};
struct aspi_exec {
    struct aspi_header h;
    uint8_t target, lun;
    uint16_t rsvd1;
    uint32_t buf_len, buf_pointer;
    uint8_t sense_len, cdb_len, ha_stat, targ_stat;
    uint32_t post_proc, rsvd2;
    uint8_t rsvd3[16], cdb[16], sense[ASPI_SENSE_LEN + 2];
};
struct aspi_abort {
    struct aspi_header h;
    uint32_t to_abort;
};
struct aspi_reset {
    struct aspi_header h;
    uint8_t target, lun, rsvd1[12], ha_stat, targ_stat;
    uint32_t post_proc, rsvd2;
    uint8_t rsvd3[32];
};
struct aspi_disk_info {
    struct aspi_header h;
    uint8_t target, lun, drive_flags, int13_info, heads, sectors, rsvd1[10];
};
#pragma pack(pop)
_Static_assert(sizeof(struct aspi_header) == 8, "SRB_Header");
_Static_assert(sizeof(struct aspi_ha_inquiry) == 60, "SRB_HAInquiry");
_Static_assert(sizeof(struct aspi_dev_type) == 12, "SRB_GDEVBlock");
_Static_assert(sizeof(struct aspi_exec) == 80, "SRB_ExecSCSICmd");
_Static_assert(sizeof(struct aspi_abort) == 12, "SRB_Abort");
_Static_assert(sizeof(struct aspi_reset) == 64, "SRB_BusDeviceReset");
_Static_assert(sizeof(struct aspi_disk_info) == 24, "SRB_GetDiskInfo");
#endif
