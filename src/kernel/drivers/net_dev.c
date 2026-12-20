/* Public read-only network observations; no register or configuration access.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/security_device.h>
#include <ciuki/files.h>
#include <ciuki/net.h>
#include <ciuki/setup_mode.h>
#include "../fs/network_runtime.h"
#pragma weak network_mapping_user
#pragma weak network_print_user
#pragma weak network_print_source_user
#pragma weak network_logon_user
#pragma weak network_admin_user
#include "../net/netbios_runtime.h"
#pragma weak netbios_user
#pragma weak setup_mode
#pragma weak net_count
#pragma weak net_get
#include "../ndis/native.h"
#pragma weak ndis_qualified_package
#pragma weak ndis_package_busy
/* fx-ndis round 33 (lead decision 7): network component packages. */
extern bool ndis_installed_component_restart(const uint8_t image_hash[32]) __attribute__((weak));
extern bool ndis_installed_components_busy(void) __attribute__((weak));
extern int ndis_installed_nonpci(const struct ndp_device *,bool *) __attribute__((weak));

static int driver_pack_query(uint32_t address,uint32_t bytes)
{
    if(bytes!=sizeof(struct ciuki_driver_pack_query)) return -EINVAL;
    struct ciuki_driver_pack_query q;
    int err=copy_from_user(&q,address,sizeof(q)); if(err) return err;
    if(q.version!=CIUKI_DRIVER_PACK_VERSION) return -EOPNOTSUPP;
    if(q.size!=sizeof(q) || q.qualified || q.busy || q.reserved[0] || q.reserved[1] ||
       (q.bus!=NDP_DEVICE_NONPCI && (q.bus>255 || q.slot>31 || q.function>7)) || q.vendor>65535 || q.device>65535 ||
       q.sub_vendor>65535 || q.sub_device>65535 || q.revision>255) return -EINVAL;
    if(q.bus==NDP_DEVICE_NONPCI) {
        const struct ndp_device d={q.bus,q.slot,q.function,q.vendor,q.device,q.sub_vendor,q.sub_device,q.revision};
        if(!ndp_device_valid(&d)) return -EINVAL;
        bool busy=true;q.qualified=ndis_installed_nonpci && ndis_installed_nonpci(&d,&busy);q.busy=q.qualified && busy;
        return copy_to_user(address,&q,sizeof(q));
    }
    /* fx-ndis round 33 (lead decision 7): the all-zero device names a network
     * component package (abi.h CIUKI_DRIVER_PACK_BUSY_RESTART). */
    if(!q.bus && !q.slot && !q.function && !q.vendor && !q.device && !q.sub_vendor && !q.sub_device && !q.revision) {
        q.qualified=1;
        q.busy=ndis_installed_component_restart && ndis_installed_component_restart(q.binary_hash)?CIUKI_DRIVER_PACK_BUSY_RESTART:
               ndis_installed_components_busy && ndis_installed_components_busy()?1u:0u;
        return copy_to_user(address,&q,sizeof(q));
    }
    for(unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        /* fx-ndis round 27: any class (a bus package's function); admission keeps the per-kind rules. */
        if(!p || p->bus!=q.bus || p->dev!=q.slot || p->fn!=q.function ||
           p->vendor!=q.vendor || p->device!=q.device || p->sub_vendor!=q.sub_vendor || p->sub_device!=q.sub_device || p->revision!=q.revision) continue;
        q.qualified=ndis_qualified_package && ndis_qualified_package(q.binary_hash,p,q.package_seal);
        q.busy=ndis_package_busy && ndis_package_busy(p);
        break;
    }
    return copy_to_user(address,&q,sizeof(q));
}

/* fx-idlework2: POLLIN while this description has not read the current
 * adapter state (the fx-26 model of /dev/media). */
int net_poll_events(struct file_description *f)
{
    return !f->observed_valid || f->observed != net_state_serial() ? POLLIN : 0;
}
int net_devctl(struct process *p, int32_t fd, uint32_t op, uint32_t address, uint32_t bytes)
{
    if (!file_fd_object(p, fd)) return -EBADF;
    struct file_description *d = file_fd(p, fd);
    if (!d || d->node->kind != PX_NET) return -ENOTTY;
    if(op==NET_PROVIDER_ADMIN)
        return network_admin_user ? network_admin_user(p,d->node->space->vfs,address,bytes) : -ENODEV;
    if(op==NET_NETBIOS)
        return netbios_user ? netbios_user(p,d,address,bytes) : -ENODEV;
    if(op==NET_LOGON_CONTROL)
        return network_logon_user ? network_logon_user(p,d->node->space->vfs,address,bytes) : -ENODEV;
    if(op==NET_PROVIDER_CONTROL)
        return network_mapping_user ? network_mapping_user(p,d->node->space->vfs,address,bytes) : -ENODEV;
    if(op==NET_PRINT_DISCOVER)
        return network_print_user ? network_print_user(p,d->node->space->vfs,address,bytes) : -ENODEV;
    if(op==NET_PRINT_SOURCE)
        return network_print_source_user ? network_print_source_user(p,d->node->space->vfs,address,bytes) : -ENODEV;
    if(op==NET_GET_COUNTERS) {
        if(bytes!=sizeof(struct ciuki_net_counters))return -EINVAL;
        struct ciuki_net_counters q;int e=copy_from_user(&q,address,sizeof(q));if(e)return e;
        if(q.version!=1||q.size!=sizeof(q))return -EINVAL;
        unsigned index=q.index;q=(struct ciuki_net_counters){.version=1,.size=sizeof(q),.index=index,.count=net_count?net_count():0};
        struct netif *n=net_get?net_get(index):0;if(!n)return -ENODEV;
        kmutex_lock(&n->mutex);
        q.rx_bytes=n->stats.rx_bytes;q.tx_bytes=n->stats.tx_bytes;
        q.rx_nonunicast=n->stats.rx_nonunicast;q.tx_nonunicast=n->stats.tx_nonunicast;
        q.rx_unicast=n->stats.rx_packets-n->stats.rx_nonunicast;q.tx_unicast=n->stats.tx_submitted-n->stats.tx_nonunicast;
        q.rx_discards=n->stats.rx_dropped;q.tx_discards=n->stats.tx_dropped;
        q.rx_errors=n->stats.rx_errors;q.tx_errors=n->stats.tx_errors;q.rx_unknown=n->stats.rx_unknown;
        kmutex_unlock(&n->mutex);return copy_to_user(address,&q,sizeof(q));
    }
    if (op==CIUKI_SETUP_NET_QUERY) {
        if (!security_device_setup(p) || !setup_mode || !setup_mode()) return -EPERM;
        if (bytes!=sizeof(struct ciuki_setup_net)) return -EINVAL;
        struct ciuki_setup_net q;
        int e=copy_from_user(&q,address,sizeof(q)); if(e)return e;
        if(q.version!=CIUKI_SETUP_FAT_VERSION || q.size!=sizeof(q) || q.reserved) return -EINVAL;
        q=(struct ciuki_setup_net){.version=CIUKI_SETUP_FAT_VERSION,.size=sizeof(q)};
        q.count=net_count ? net_count() : 0;
        if(q.count>2 || (q.count && !net_get))return -EOVERFLOW;
        for(unsigned i=0;i<q.count;i++) {
            struct netif *n=net_get(i); if(!n)return -EIO;
            /* PCI identity and station MAC are immutable after discovery. */
            q.identity[i].vendor=n->pci.vendor; q.identity[i].device=n->pci.device;
            memcpy(q.identity[i].mac,n->address,6);
        }
        return copy_to_user(address,&q,sizeof(q));
    }
    if (op == NET_QUERY_DRIVER_PACK) return driver_pack_query(address,bytes);
    if (op != NET_GET_STATE) return -ENOTTY;
    if (bytes != sizeof(struct ciuki_net_state)) return -EINVAL;
    struct ciuki_net_state state;
    int err = copy_from_user(&state, address, sizeof(state));
    if (err) return err;
    if (state.version != CIUKI_NET_VERSION) return -EOPNOTSUPP;
    if (state.size != sizeof(state) || state.reserved0[0] || state.reserved0[1] || state.reserved1) return -EINVAL;
    /* The serial is taken before the state: a change made meanwhile leaves
     * the description readable again. */
    uint32_t serial = net_state_serial();
    net_state_snapshot(&state);
    d->observed = serial; d->observed_valid = true;
    return copy_to_user(address, &state, sizeof(state));
}
