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
    bool enabled, opened, finish, busy, failed, ack, epp_timeout, owner_ready;
    uint8_t channel, repeat, reverse_repeat, reverse_used, reverse_read, negotiation;
    bool protocol_error;
    uint8_t reverse_mode; /* 1 nibble, 2 byte, 0 ECP/EPP or compatibility */
    bool reverse_pending, reverse_high;
    uint8_t reverse[128];
    uint8_t data, control, address, ecr, test_used, test_read, test_last, test_fifo[16], buffer[512];
};
int dosvm_print_byte(struct dosvm *, uint8_t);
int dosvm_print_byte_port(struct dosvm *, unsigned, uint8_t);
int dosvm_print_flush(struct dosvm *, bool final);
void dosvm_print_service(struct dosvm *);
int dosvm_lpt_bda(struct dosvm *);
int dosvm_lpt_init(struct dosvm *);
/* Trusted virtual-peripheral input; commands carry an ECP RLE count.
 * No input/empty reverse FIFO never fabricates a device response. */
int dosvm_lpt_receive(struct dosvm *,unsigned port,uint8_t byte,bool command);
void dosvm_lpt_service_irq(struct dosvm *,unsigned port);
void dosvm_lpt_stop(struct dosvm *);
int dosvm_lpt_bios(struct dosvm *, struct v86_frame *);
/* Explicit policy seam; never callable through guest INT17 or guest registers. */
int dosvm_lpt_lease(struct dosvm *, unsigned slot, unsigned physical, bool raw);
#endif
