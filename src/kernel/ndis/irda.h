/* IrDA NDIS medium and bounded IrLAP upper edge. GPL-2.0-only */
#ifndef CIUKI_NDIS_IRDA_H
#define CIUKI_NDIS_IRDA_H
#include "channel.h"
#include "activation.h"
#define NDIS_MEDIUM_IRDA 10u
#define OID_IRDA_RECEIVING 0x0a010100u
#define OID_IRDA_TURNAROUND_TIME 0x0a010101u
#define OID_IRDA_SUPPORTED_SPEEDS 0x0a010102u
#define OID_IRDA_LINK_SPEED 0x0a010103u
#define OID_IRDA_MEDIA_BUSY 0x0a010104u
#define OID_IRDA_EXTRA_RCV_BOFS 0x0a010200u
/* NDIS_CLASS_ID::NdisClassIrdaPacketInfo (2), DDK ndis.h. */
struct ndis_irda_packet_info { uint32_t next,class_id,size,extra_bofs,min_turnaround; };
struct ndis_miniport;
enum ndis_irda_state { IRDA_NDM,IRDA_SETUP,IRDA_UA_TX,IRDA_SPEED_WAIT,IRDA_PRIMARY,IRDA_SECONDARY,IRDA_CLOSING };
struct ndis_irda {
    uint32_t address,peer;
    uint64_t received,transmitted,dropped;
    uint8_t peer_name[22];
    /* A copied connectionless UI indication; full queue means a drop,
     * never a driver-held packet or an overwrite of unread payload. */
    uint8_t data[NDIS_RING_FRAME-2];
    unsigned bytes;
    bool data_ready;
    struct ndis_miniport *miniport;
    enum ndis_irda_state state;
    uint32_t speed,tx_max,turnaround,bofs,max_turn,disconnect;
    uint64_t deadline,last_rx;
    uint8_t caddr,vs,vr,va;
    bool primary,turn,remote_busy,unacked,tx_failed,tx_complete,speed_requested,tx_queued;
    uint32_t tx_token;
    uint32_t random,discovery_source;uint8_t discovery_slot;
    uint8_t retry[NDIS_RING_FRAME];unsigned retry_bytes;
    /* The installed worker is the single consumer/producer of this
     * protocol state. Keep its copied frame off the small kernel stack;
     * the enclosing native allocation accounts for these bytes. */
    uint8_t scratch[NDIS_RING_FRAME];
};
void ndis_irda_init(struct ndis_irda *,uint32_t address);
/* Check/build genuine IrLAP discovery frames. CRC/BOF/escaping belong to
 * the hardware miniport; these buffers start at IrLAP's address octet. */
bool ndis_irda_frame_valid(const uint8_t *,unsigned);
unsigned ndis_irda_xid(const struct ndis_irda *,uint8_t *,bool command,uint32_t destination,uint8_t slot,uint8_t flags);
/* Drain at most one copied frame. A valid peer's discovery slot requests
 * a response. Admission opens its durable attempt immediately before TX;
 * only this real RX plus the miniport's final SendComplete can pass it.
 * No peer is an idle observation, not an adapter failure. */
int ndis_irda_poll(struct ndis_irda *,struct ndis_channel *,struct ndis_activation *,uint64_t now,uint32_t *probe_token);
/* In a secondary's receive turn, connected data is queued until the next
 * poll; success then returns token 0. A nonzero token identifies an
 * immediate miniport send, whose completion enters ndis_irda_tx_done. */
int ndis_irda_send(struct ndis_irda *,struct ndis_channel *,const uint8_t *,unsigned,uint32_t *token);
int ndis_irda_receive(struct ndis_irda *,uint8_t *,unsigned capacity,unsigned *bytes);
/* Connected IrLAP upper primitives: SNRM/UA QoS negotiation, numbered
 * data, RR/RNR/REJ, retransmission and DISC. No Ethernet translation. */
int ndis_irda_connect(struct ndis_irda *,struct ndis_channel *,uint32_t peer,uint64_t now);
int ndis_irda_disconnect(struct ndis_irda *,struct ndis_channel *,uint64_t now);
void ndis_irda_tx_done(struct ndis_irda *,uint32_t token,int status);
#endif
