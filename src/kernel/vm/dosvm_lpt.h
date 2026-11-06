/* Trusted VMM policy only. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOSVM_LPT_H
#define CIUKI_DOSVM_LPT_H
struct dosvm;
struct v86_frame;
struct dosvm_lpt_state { uint32_t index, generation; bool raw, disabled; };
/* Private capture state; no guest pointer or public ABI. */
struct dosvm_print_capture {
    uint64_t last_byte, retry_tick;
    uint32_t bytes, slot;
    int fd;
    unsigned used;
    bool enabled, opened, finish, busy, failed, ack;
    uint8_t data, control, buffer[512];
    uint8_t ecr, epp_address, fifo[16], fifo_runs[16], fifo_head, fifo_count, repeat;
    bool epp_timeout, dma_terminal;

};
int dosvm_print_byte(struct dosvm *, uint8_t);
int dosvm_print_port_byte(struct dosvm *, unsigned slot, uint8_t);
/* Trusted drain of bytes accepted before stop; guest entry remains closed. */
int dosvm_print_pending_byte(struct dosvm *, unsigned slot, uint8_t);
int dosvm_print_flush(struct dosvm *, bool final);
void dosvm_print_service(struct dosvm *);
int dosvm_lpt_bda(struct dosvm *);
int dosvm_lpt_init(struct dosvm *);
void dosvm_lpt_service(struct dosvm *);
void dosvm_lpt_stop(struct dosvm *);
int dosvm_lpt_bios(struct dosvm *, struct v86_frame *);
/* Explicit policy seam; never callable through guest INT17 or guest registers. */
int dosvm_lpt_lease(struct dosvm *, unsigned slot, unsigned physical, bool raw);
#endif
