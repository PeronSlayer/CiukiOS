/* SPDX-License-Identifier: MIT
 * Bounded, polled YMODEM, YMODEM-G, CRC16/CRC32 ZMODEM and basic Kermit. No UART or UI calls. */
#ifndef CIUKI_SERIAL_TRANSFER_H
#define CIUKI_SERIAL_TRANSFER_H
#include <stddef.h>
#include <stdint.h>
/* TRANSFER_YMODEMG (fx-gap61 G3, AX-8): Windows 98 HyperTerminal's Ymodem-G, the streaming YMODEM: the receiver asks with 'G',
 * the sender sends every block without waiting for an ACK and the receiver cancels on the first bad block. */
/* TRANSFER_ZMODEM_CR (fx-gap61 axr2, AX-8): Windows 98 HyperTerminal's "Zmodem with Crash Recovery". The wire protocol is ZMODEM;
 * the sender sets ZF0 of ZFILE to ZCRESUM (Forsberg, ZMODEM Protocol Reference, ZFILE: "Recover/Resume interrupted file
 * transfer ... If the destination file exists and is no longer than the source, append to the destination file and start
 * transfer at the offset corresponding to the receiver's end of file"; zmodem.h: ZCRESUM 3), and a receiver in this mode
 * answers the ZFILE with a ZRPOS at the length of its partial file. The ZFILE file information carries the modification date
 * (octal Unix time) after the length, so a partial file is only resumed for the same file. */
enum transfer_protocol { TRANSFER_YMODEM=1, TRANSFER_ZMODEM, TRANSFER_KERMIT, TRANSFER_YMODEMG, TRANSFER_ZMODEM_CR };
struct transfer_io {
    int (*read)(void *,uint8_t *,size_t);
    int (*write)(void *,const uint8_t *,size_t);
    int (*seek)(void *,uint32_t);
    void *ctx;
};
/* Optional session callbacks. A receive name is a validated basename, never
 * a pathname. next: 1 another file, 0 end of batch, -errno failure. finish is
 * called before acknowledging a completed file, including an empty file. */
struct transfer_batch_io {
    int (*begin)(void *,const char *,uint32_t,int known_size);
    int (*finish)(void *);
    int (*next)(void *,char *name,size_t,uint32_t *size);
    /* Crash recovery: the sender asked for ZCRESUM. The session opens the persistent partial file of `name` (or the
     * existing destination file when it is no longer than the source) and returns in *offset the length already held;
     * 0 starts from the beginning, -errno refuses the file. mtime is the sender's modification time, 0 when unknown. */
    int (*resume)(void *,const char *name,uint32_t size,uint32_t mtime,uint32_t *offset);
    void *ctx;
};
struct transfer {
    struct transfer_io io;
    struct transfer_batch_io batch;
    int protocol,sending,state,phase; /* state: 0 running, 1 done, -1 failed, -2 cancelled */
    unsigned seq,retries,quiet,cans;
    uint32_t position,size; int known_size;
    char name[128],message[96];
    uint8_t frame[2056],last[2400],out[8192];
    size_t used,want,last_length,out_length;
    int parse,escape,end,crc_bytes,header_type,hex_half;
    uint8_t header[9]; unsigned header_used;
    int ztx32,zrx32; /* negotiated transmit FCS; FCS selected by the received header */
    unsigned kmax,kquote,keol,kpad,kpadchar; int k8; unsigned kbin;
    unsigned files;
    unsigned krpt,kcheck_type; int krx8,krxrpt;
    int crash; uint32_t mtime,zf0;   /* crash recovery mode; the file's modification time; ZF0 of the last ZFILE header */
};
int transfer_init(struct transfer *,int protocol,int sending,const struct transfer_io *,const char *name,uint32_t size);
size_t transfer_input(struct transfer *,const uint8_t *,size_t);
size_t transfer_take(struct transfer *,uint8_t *,size_t);
void transfer_tick(struct transfer *,unsigned milliseconds);
void transfer_cancel(struct transfer *);
void transfer_set_batch(struct transfer *,const struct transfer_batch_io *);
#endif
