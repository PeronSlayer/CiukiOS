/* fx-ndis round 30 (lead decisions 3 and 4, Intel ANS stage (a)): the
 * miniports' upper edges in one NDIS host. The physical miniport is the
 * binding engine's adapter 0, so protocols and IM drivers bind it; each IM
 * instance the engine starts gets a second miniport model (a virtual
 * miniport running the layered characteristics); the host's netif (its
 * channel, CiukiOS's own TCP/IP binding) is fed by exactly one of them: the
 * first running virtual miniport when there is one (the IM driver's
 * notify object moves TCP/IP's binding from the physical adapter to its
 * virtual adapter on Windows), otherwise the physical miniport. The NdisM*
 * services route each call to the miniport its adapter handle names.
 *
 * Sources: ReactOS 0.4.15 drivers/network/ndis/ndis/miniport.c and
 * protocol.c (copies in build/codex/r29/reactos/); Microsoft
 * windows-driver-docs-ddi NdisIMInitializeDeviceInstanceEx ("NDIS calls
 * MiniportInitializeEx ... the virtual miniport") and the DDK passthru IM
 * sample's attribute flags. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDIS_UPPER_H
#define CIUKI_NDIS_UPPER_H
#include "ndis_services.h"
/* Physical adapters beside the first one in a team's host (native.h
 * NDIS_TEAM_MEMBERS - 1). */
#define NDIS_UPPER_MEMBERS 3u
struct ndis_upper_ops {
    void *context;
    /* Kernel memory for a virtual miniport model (zeroed), and its release. */
    void *(*alloc)(void *,unsigned bytes);
    void (*free)(void *,void *,unsigned bytes);
};
struct ndis_upper {
    bool live,published;
    /* fx-ndis round 32 (agent H): Disable of a team's first adapter: its
     * MiniportHalt runs once its protocols are unbound (first_halt_wanted),
     * the other adapters keep running; Enable starts it again. */
    bool first_halt_wanted;
    struct ndis_binding *engine;
    struct ndis_services *services;
    struct ndis_miniport *physical;
    struct ndis_mp_ops mp_ops;
    struct ndis_upper_ops ops;
    char name[NDIS_BIND_NAME];             /* the physical adapter's "\Device\{GUID}" */
    struct ndis_miniport *instance[NDIS_BIND_INSTANCES];
    bool reported[NDIS_BIND_INSTANCES];    /* its MiniportInitialize result went to the engine */
    bool halt_wanted[NDIS_BIND_INSTANCES]; /* the engine asked for MiniportHalt */
    int netif_owner;                       /* -1 the physical miniport, else the instance; members: NDIS_UPPER_NETIF_MEMBER(k) */
    /* fx-ndis round 32 (teams, round 31 lead decision 1): the other
     * physical adapters of the host's miniport driver (one NDIS_MINIPORT_
     * BLOCK each, MiniportInitialize per adapter after the first adapter
     * runs, one at a time, as the PnP manager starts devices). Each is
     * published to the binding engine as its own adapter under its own
     * "\Device\{GUID}" name; Disable halts that adapter alone (its protocols
     * unbound first) while the others keep running. */
    struct ndis_upper_member {
        struct ndis_miniport *miniport;     /* the model (ops.alloc), NULL before its start */
        struct ndis_mp_ops ops;             /* its hardware context (native.c member record) */
        char name[NDIS_BIND_NAME];
        unsigned raw_irq;
        bool live,published,disabled,reported;
    } member[NDIS_UPPER_MEMBERS];
    unsigned member_count;
};
#define NDIS_UPPER_NETIF_MEMBER(k) (-2-(int)(k))
/* name: the physical adapter's device name, "\Device\{GUID}". */
int ndis_upper_init(struct ndis_upper *,struct ndis_binding *,struct ndis_services *,struct ndis_miniport *physical,
                    const struct ndis_mp_ops *,const struct ndis_upper_ops *,const char *name);
/* "\Device\{GUID}" from 16 bytes of a digest, formatted as an RFC 9562
 * version 8 (name-based, SHA-256) UUID: stable across boots for the same
 * device as the NetCfgInstanceId Windows stores at install. */
void ndis_upper_device_name(char out[NDIS_BIND_NAME],const uint8_t digest[16]);
/* The engine's lower-edge operations (struct ndis_bind_ops) for any adapter. */
uint32_t ndis_upper_send(struct ndis_upper *,unsigned adapter,uint32_t packet);
uint32_t ndis_upper_request(struct ndis_upper *,unsigned adapter,bool set,uint32_t oid,uint32_t buffer,uint32_t bytes,
                            uint32_t *done,uint32_t *needed);
uint32_t ndis_upper_reset(struct ndis_upper *,unsigned adapter);
void ndis_upper_returned(struct ndis_upper *,unsigned adapter,uint32_t packet);
int ndis_upper_instance_start(struct ndis_upper *,unsigned instance,uint32_t chars,uint32_t bytes,uint32_t device_context);
int ndis_upper_instance_halt(struct ndis_upper *,unsigned instance);
/* Publishes the physical adapter when it runs, polls the virtual
 * miniports, reports their initialization and halt to the engine and moves
 * the netif to the miniport that should feed it. */
void ndis_upper_poll(struct ndis_upper *);
/* The miniport whose adapter handle (config: WrapperConfigurationContext)
 * this is; NULL for none. */
struct ndis_miniport *ndis_upper_miniport(struct ndis_upper *,uint32_t handle,bool config);
/* The miniport feeding the netif (link state and MAC address). */
struct ndis_miniport *ndis_upper_netif(struct ndis_upper *);
/* Every virtual miniport halted or never started: nothing of the IM side
 * is outstanding. */
bool ndis_upper_idle(const struct ndis_upper *);
/* fx-ndis round 32 (teams): another physical adapter of the host's driver
 * (its own hardware context in ops, its device name, its raw interrupt
 * line); its MiniportInitialize runs from ndis_upper_poll once the first
 * adapter runs and every earlier member has left initialization. The
 * member's index, or -1. */
int ndis_upper_member_add(struct ndis_upper *,const struct ndis_mp_ops *,const char *name,unsigned raw_irq);
struct ndis_miniport *ndis_upper_member(struct ndis_upper *,unsigned k);
/* Device Manager's Disable (true) / Enable (false) of member k: the
 * adapter's protocols are unbound and MiniportHalt runs; Enable runs
 * MiniportInitialize again on a new block. 0 for an unknown member. */
int ndis_upper_member_disable(struct ndis_upper *,unsigned k,bool disabled);
/* fx-ndis round 32 (agent H): Device Manager's Disable (true) / Enable
 * (false) of the host's first adapter while team members run, as Windows
 * removes that device's stack alone: its protocols are unbound
 * (ProtocolUnbindAdapter), MiniportHalt runs, it leaves the engine; the
 * members, the virtual miniports and the host stay. Enable runs
 * MiniportInitialize again on its block (ndis_mp_readapt) and publishes it
 * again. Members (re)start meanwhile from the driver's registration. 0
 * without members or in a state that cannot change now. */
int ndis_upper_first_disable(struct ndis_upper *,bool disabled);
/* A member still has to run MiniportInitialize (or is running it): the
 * driver's INIT sections stay until none has. */
bool ndis_upper_members_initializing(const struct ndis_upper *);
/* The host's stop: every running member is halted (protocols unbound
 * first); true once none is running or halting. */
bool ndis_upper_members_halt(struct ndis_upper *);
/* The miniport whose MiniportInitialize token this is (a member), or NULL. */
struct ndis_miniport *ndis_upper_member_by_adapter(struct ndis_upper *,uint32_t adapter_handle);
/* Releases the virtual miniport models (host stop; host memory goes with
 * the process). */
void ndis_upper_release(struct ndis_upper *);
#endif
