/* Kernel settings-file pattern; no filesystem work on tcpip_thread.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/files.h>
#include <ciuki/net_control.h>
#include <ciuki/ipx_config.h>
#include <ciuki/netlog.h>
#include <ciuki/system_settings.h>
#include <ciuki/mm.h>
#include <ciuki/cpu.h>
#include "../fs/vfs_table_pages.h" /* fx-bootmap: tables outside the boot map */
static struct vfs *settings_vfs;
static struct vfs_table *table;
static struct kmutex lock;
static struct ciuki_net_config saved[2];
static struct net_config_identity saved_ids[2];
static char buffer[NET_SETTINGS_BYTES];
static char netlog_text[NETLOG_SETTINGS_BYTES + 1];
/* QEMU only (SMBIOS says so; physical PCs have no fw_cfg): the run-time item
 * opt/it.alcybercloud.ciukios/netlog holds the same tokens as BOOT.CFG, so
 * a QEMU run streams its log without rebuilding the image or turning the
 * boot into a test request. QEMU fw_cfg: selector 0x510, data 0x511,
 * signature item 0, file directory 0x19 (big-endian count, 64-byte entries:
 * size, select, reserved, 56-byte name). The kernel has no other user. */
#define NETLOG_FWCFG_NAME "opt/it.alcybercloud.ciukios/netlog"
static char netlog_fwcfg[64];
static size_t netlog_qemu_option(void)
{
    if (!(g_boot.flags & CBI_F_SMBIOS_QEMU)) return 0;
    uint8_t b[64];
    cpu_outw(0x510, 0);
    for (unsigned i = 0; i < 4; i++) b[i] = inb(0x511);
    if (memcmp(b, "QEMU", 4)) return 0;
    cpu_outw(0x510, 0x19);
    for (unsigned i = 0; i < 4; i++) b[i] = inb(0x511);
    uint32_t count = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
    for (uint32_t n = 0; n < count && n < 256; n++) {
        for (unsigned i = 0; i < 64; i++) b[i] = inb(0x511);
        if (memcmp(b + 8, NETLOG_FWCFG_NAME, sizeof(NETLOG_FWCFG_NAME))) continue;
        uint32_t size = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
        uint16_t select = (uint16_t)(b[4] << 8 | b[5]);
        if (!size || size >= sizeof(netlog_fwcfg)) return 0;
        cpu_outw(0x510, select);
        for (uint32_t i = 0; i < size; i++) netlog_fwcfg[i] = (char)inb(0x511);
        netlog_fwcfg[size] = 0;
        return size;
    }
    return 0;
}
/* fx-ota netlog: the QEMU item, then a BOOT.CFG token (netlog=0 |
 * netlog=<ip>[:port] | netlog=broadcast[:port], like Linux's netconsole=
 * parameter), then C:\SYSTEM\SETTINGS\netlog.cfg; none (release images)
 * means off. Enabled, the early records move into NETLOG_QUEUE_BYTES of
 * NORMAL pages. */
static void netlog_decide(int file_state, size_t bytes)
{
    struct netlog_config boot, file = {0}, chosen = {0};
    const char *source = "none", *reason = "absent";
    size_t qemu = netlog_qemu_option();
    int token = qemu ? netlog_parse_boot_option(netlog_fwcfg, qemu, &boot) : 0;
    if (token) source = "qemu";
    else { token = netlog_parse_boot_option(g_boot.options, sizeof(g_boot.options), &boot); if (token) source = "boot"; }
    int parsed = file_state > 0 ? netlog_parse_settings(netlog_text, bytes, &file) : -1;
    if (token > 0) { chosen = boot; reason = "token"; }
    else if (token < 0) reason = "invalid_token";
    else if (file_state > 0 && !parsed) { chosen = file; source = "file"; reason = "saved"; }
    else if (file_state > 0) { source = "file"; reason = "invalid"; }
    else if (file_state < 0) { source = "file"; reason = "read_failed"; }
    /* Review M6: broadcast only under QEMU; SYSTEM logs only to a unicast
     * collector named in BOOT.CFG or netlog.cfg (not the QEMU item). */
    if (g_boot.flags & CBI_F_SMBIOS_QEMU) chosen.flags |= NETLOG_CF_QEMU;
    if (chosen.mode == NETLOG_UNICAST && source[0] != 'q' && source[0] != 'n') /* "boot" or "file" */
        chosen.flags |= NETLOG_CF_SYSTEM_LOGS;
    if (chosen.mode == NETLOG_BROADCAST && !(chosen.flags & NETLOG_CF_QEMU)) {
        reason = "broadcast_hardware"; chosen.mode = NETLOG_OFF;
    }
    void *memory = 0; size_t size = 0;
    if (chosen.mode != NETLOG_OFF) {
        uint32_t phys = pmm_alloc_contig(NETLOG_QUEUE_BYTES / PAGE_SIZE);
        if (phys) { memory = P2V(phys); size = NETLOG_QUEUE_BYTES; }
    }
    int refused = netlog_configure(&chosen, memory, size);
    if (refused) {
        reason = refused == NETLOG_REFUSED_BROADCAST ? "broadcast_hardware" : "not_lan_address";
        for (uint32_t i = 0; memory && i < NETLOG_QUEUE_BYTES / PAGE_SIZE; i++) pmm_free(V2P(memory) + i * PAGE_SIZE);
    }
    struct netlog_stats s; netlog_snapshot(&s);
    const uint8_t *a = (const uint8_t *)&chosen.address; char target[16] = "none";
    if (chosen.mode == NETLOG_BROADCAST) memcpy(target, "broadcast", 10);
    else if (chosen.mode == NETLOG_UNICAST) ksnprintf(target, sizeof(target), "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
    klog("[netlog] config source=%s reason=%s state=%s collector=%s port=%u system_logs=%u queue=%u records=%u dropped=%llu",
         source, reason, s.enabled ? "on" : "off", target, chosen.port, s.enabled && (chosen.flags & NETLOG_CF_SYSTEM_LOGS) ? 1u : 0u,
         s.capacity, s.queued, (unsigned long long)s.dropped);
}
extern int net_control_driver(unsigned, struct ciuki_net_control *, bool) __attribute__((weak));
static int identity(unsigned index, struct net_config_identity *id)
{
    struct ciuki_net_control n = {.index = index};
    int e = net_control_driver ? net_control_driver(index, &n, false) : -ENODEV;
    if (!e) { memset(id, 0, sizeof(*id)); id->vendor=n.pci_vendor; id->device=n.pci_device; memcpy(id->mac,n.mac,6); }
    return e;
}
void net_settings_load(struct vfs *v)
{
    net_ipx_frame_publish(CIUKI_IPX_FRAME_AUTO);
    kmutex_init(&lock); settings_vfs = v;
    memset(saved_ids, 0, sizeof(saved_ids));
    for (unsigned i = 0; i < 2; i++) net_config_default(&saved[i]);
    const char *reason = "storage_absent";
    int netlog_file = 0; size_t netlog_bytes = 0;
    /* fx-folderids: netlog.cfg and ipx.cfg are in the SETTINGS folder (ID 50),
     * NETWORK.INI and its NETWORK.NEW in the SYSTEM folder (ID 45). */
    char netlog_path[64], ipx_path[64], ini_path[64];
    bool paths = system_settings_path(netlog_path, sizeof(netlog_path), "C:", NETLOG_SETTINGS_LEAF) &&
        system_settings_path(ipx_path, sizeof(ipx_path), "C:", IPX_CONFIG_LEAF) &&
        folder_path(ini_path, sizeof(ini_path), "C:", FOLDER_ID_SYSTEM, "NETWORK.INI");
    if (!paths) klog("[net] settings path too long; defaults");
    if (paths && v && v->volumes[2] && !vfs_table_open(v, &table, 2)) {
        int nl = vfs_open(table, netlog_path, VFS_READ, VFS_DENY_NONE, 0);
        if (nl >= 0) {
            int e = vfs_read(table, nl, netlog_text, sizeof(netlog_text), &netlog_bytes);
            vfs_close(table, nl);
            netlog_file = e || netlog_bytes > NETLOG_SETTINGS_BYTES ? -1 : 1;
        } else if (nl != -FS_ENOENT && nl != -FS_ENOTDIR) netlog_file = -1;
        int fd = vfs_open(table, ini_path, VFS_READ, VFS_DENY_NONE, 0);
        size_t n = 0;
        reason = fd == -FS_ENOENT ? "missing" : "read_failed";
        if (fd >= 0) {
            int e = vfs_read(table, fd, buffer, sizeof(buffer), &n);
            vfs_close(table, fd);
            reason = e ? "read_failed" : net_config_parse(buffer, n, saved, saved_ids) ? "invalid" : "saved";
        }
        fd = vfs_open(table, ipx_path, VFS_READ, VFS_DENY_NONE, 0);
        if (fd>=0) {
            char text[IPX_CONFIG_BYTES+1]; size_t size=0; unsigned framing;
            int e=vfs_read(table,fd,text,sizeof(text),&size);
            vfs_close(table,fd);
            if (!e && ipx_config_parse(text,size,&framing)) net_ipx_frame_publish(framing);
            else klog("[net] ipx config invalid; frame_type=Auto");
        }
        vfs_table_close(&table);
    }
    klog("[net] config boot=%s fallback=%s", reason, !strncmp(reason, "saved", 6) ? "none" : "dhcp");
    netlog_decide(netlog_file, netlog_bytes);
}
void net_settings_get(unsigned index, struct ciuki_net_config *out)
{
    struct net_config_identity id;
    int e = identity(index, &id);
    kmutex_lock(&lock);
    net_config_default(out);
    if (!e) for (unsigned i=0; i<2; i++) if (!memcmp(&id, &saved_ids[i], sizeof(id))) { *out=saved[i]; break; }
    kmutex_unlock(&lock);
}
int net_settings_save(unsigned index, const struct ciuki_net_config *c)
{
    if (index >= 2 || !net_config_valid(c)) return -EINVAL;
    struct net_config_identity id;
    int error = identity(index, &id); if (error) return error;
    kmutex_lock(&lock);
    if (!settings_vfs || !settings_vfs->volumes[2]) { kmutex_unlock(&lock); return -ENODEV; }
    unsigned slot = index;
    for (unsigned i=0; i<2; i++) if (!memcmp(&id, &saved_ids[i], sizeof(id))) { slot=i; break; }
    if (memcmp(&id, &saved_ids[slot], sizeof(id)))
        for (unsigned i=0; i<2; i++) if (!saved_ids[i].vendor) { slot=i; break; }
    struct ciuki_net_config both[2]; struct net_config_identity ids[2];
    memcpy(both, saved, sizeof(both)); memcpy(ids, saved_ids, sizeof(ids)); both[slot] = *c; ids[slot] = id;
    size_t n = net_config_format(both, ids, buffer, sizeof(buffer)), done = 0;
    /* temp/target are the same files twice: with the drive for the VFS open, without it for the
     * POSIX-namespace rename (px_validate refuses ':'; the old spelling was "/system/NETWORK.NEW"). */
    char temp[64], target[64], px_temp[64], px_target[64];
    int e = n && folder_path(temp, sizeof(temp), "C:", FOLDER_ID_SYSTEM, "NETWORK.NEW") &&
        folder_path(target, sizeof(target), "C:", FOLDER_ID_SYSTEM, "NETWORK.INI") &&
        folder_path(px_temp, sizeof(px_temp), "", FOLDER_ID_SYSTEM, "NETWORK.NEW") &&
        folder_path(px_target, sizeof(px_target), "", FOLDER_ID_SYSTEM, "NETWORK.INI") ? vfs_table_open(settings_vfs, &table, 2) : -FS_EINVAL;
    if (!e) {
        int fd = vfs_open(table, temp, VFS_READ|VFS_WRITE|VFS_CREATE|VFS_TRUNCATE, VFS_DENY_ALL, 0);
        e = fd < 0 ? fd : vfs_write(table, fd, buffer, n, &done);
        if (!e && done != n) e = -FS_EIO;
        if (!e) e = vfs_commit(table, fd);
        if (fd >= 0) { int close = vfs_close(table, fd); if (!e) e = close; }
        if (!e) {
            struct px_namespace *space;
            error = files_attach(settings_vfs, &space);
            if (!error) {
                vfs_lock(settings_vfs, 0);
                error = px_rename_locked(space, space->root, px_temp, px_target);
                vfs_unlock(settings_vfs);
            }
            if (error) e = -FS_EIO;
        }
        if (!e) e = vfs_flush_drive(table, 2);
        vfs_table_close(&table);
    }
    if (!e) { saved[slot] = *c; saved_ids[slot] = id; }
    kmutex_unlock(&lock); return px_error(e);
}
