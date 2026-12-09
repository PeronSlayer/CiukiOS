/* fx-safedisc round 2 (lead decision D3): the Windows 98 SE Configuration
 * Manager keys of the ATAPI CD-ROM drives. Included by defaults.c (its
 * string() helper); declared in registry.h (wr_cd_probe, wr_hardware).
 *
 * Windows 98 keeps the hardware tree in RAM, rebuilt at every start
 * (Windows 98 Resource Kit ch. 31, "HKEY_DYN_DATA": "The Config Manager
 * subkey, sometimes referred to as the hardware tree, is a record in RAM of
 * the current system configuration ... created every time the system
 * starts"; Microsoft KB 250568). Its bus enumerators keep each device's
 * "device type, assigned drive letter, hardware ID, and device manufacturer"
 * under HKEY_LOCAL_MACHINE\Enum (Resource Kit ch. 31, "Enum Subtree").
 * Programs of the period find a CD-ROM drive's letter and its ASPI target
 * through them: each node of HKEY_DYN_DATA\Config Manager\Enum names its
 * device key in HardWareKey; the CDROM-class key holds SCSITargetID,
 * SCSILUN and CurrentDriveLetterAssignment, and its instance name points at
 * the IDE controller's key (DeviceDesc). SafeDisc 2 walks exactly this and
 * reports "Missing CD-ROM" without it (rust-dos PR #391, traced on booted
 * Windows 98 SE; the value set below is the one that trace records, written
 * here independently). Class GUIDs: Microsoft Learn, "System-Defined Device
 * Setup Classes Available to Vendors" (CDROM 4d36e965-..., HDC 4d36e96a-...).
 *
 * Publication (lead decision D3: volatile and read-only; round 5, review
 * R2-2: only the device keys):
 *  - every device key made here (a drive's instance key, a controller's
 *    key, a Configuration Manager node) is in hive 3, the volatile
 *    HKEY_DYN_DATA hive: never serialized (storage.c serialise and hive.inc
 *    save only the keys of their own hive), made again at each start of the
 *    service (wr_load); the parents under HKLM\Enum (Enum, Enum\BIOS,
 *    Enum\BIOS\*PNP0600, Enum\SCSI, Enum\SCSI\<id>) are made, when absent,
 *    as ordinary persistent HKLM keys, as Windows 98's SYSTEM.DAT has them;
 *  - no client changes them: walk() creates nothing under a volatile key,
 *    W32R_SET and W32R_DELETE_VALUE answer 5, wr_key_policy refuses write
 *    access in the secured broker, and W32R_DELETE_KEY refuses a volatile
 *    target or a key that holds one (registry.c);
 *  - an intermediate key that already exists (HKLM\Enum, Enum\BIOS,
 *    Enum\SCSI, a SCSI device ID shared by two identical drives) is reused
 *    whatever its hive; a device key that exists as a persistent key (an
 *    administrator made it) is left alone and that drive is not published,
 *    so a published value is never written to a hive file.
 *
 * Names (ESDI_506 and the SCSI enumerator):
 *  - controller: HKLM\Enum\BIOS\*PNP0600\<node>, node 0F for the primary
 *    channel and 10 for the secondary (0F + channel beyond them);
 *  - drive: HKLM\Enum\SCSI\<id>\BIOS&*PNP0600&<node><target><lun>, id =
 *    INQUIRY vendor (8) + product (16) + the revision's first character,
 *    blanks and characters a key name cannot hold as '_';
 *  - Config Manager nodes: eight hex digits, the address of the node in
 *    CONFIGMG's memory on Windows 98; here a fixed address per channel and
 *    per optical slot. Status 0000600Ah: DN_DRIVER_LOADED | DN_STARTED |
 *    DN_DISABLEABLE | DN_REMOVABLE (cfgmgr32.h); Problem 0. */
#if defined(__CIUKIOS__) && !defined(__linux__)
#include <ciuki/abi.h>
#include <fcntl.h>
#include <unistd.h>
int ciuki_devctl(int, uint32_t, void *, uint32_t);
/* An INQUIRY ASCII field (SPC-2 4.4.1: printable, blank padded), kept as
 * sent; anything else as a blank. */
static void hw_field(char *out, const uint8_t *in, unsigned n)
{
    for (unsigned i = 0; i < n; i++) out[i] = in[i] >= 0x20 && in[i] < 0x7f ? (char)in[i] : ' ';
    out[n] = 0;
}
#endif
#define WR_HW_VOLATILE 3u
#define WR_HW_NODE_BASE 0xC1F04000u   /* the controllers' nodes; the drives' follow at +0x800 */
/* upd13t integration (lead, 2026-12-09): the start-up probe names a drive from its IDENTIFY PACKET DEVICE
 * model (MEDIA_CD_INFO) and sends no INQUIRY through MEDIA_CD_SCSI. With that one pass-through INQUIRY at
 * the registry's start, acceptance acc-indexed-ddraw-640 failed every run on the upd13t candidate (the desktop
 * repainted too slowly after the second DirectDraw loss), and passed every run without it; the cause is under
 * investigation (directive fx-ptdesk). The INQUIRY path stays for when it is cleared. */
static const int wr_cd_inquiry_at_start = 0;
unsigned wr_cd_probe(struct wr_cd_drive *out, unsigned max)
{
#if defined(__CIUKIOS__) && !defined(__linux__)
    /* The registry broker is a SYSTEM service: MEDIA_CD_SCSI admits it
     * (media_dev.c security_device_system). INQUIRY needs no medium and is
     * one of the commands that keep CD audio playing (MMC-3 5.11). */
    int fd = open("/dev/media", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    unsigned n = 0;
    for (uint32_t slot = 0; slot < WR_CD_DRIVES && n < max; slot++) {
        struct ciuki_media_cd_state st = {.version = CIUKI_MEDIA_CD_VERSION, .size = sizeof(st), .slot = slot};
        if (ciuki_devctl(fd, MEDIA_CD_STATE, &st, sizeof(st)) || !st.present) continue;
        struct wr_cd_drive *d = &out[n++];
        memset(d, 0, sizeof(*d));
        d->channel = slot / 2u; d->unit = slot % 2u; d->letter = st.letter < 26u ? st.letter : 26u;
        uint8_t inquiry[36] = {0};
        struct ciuki_media_cd_scsi q = {.version = CIUKI_MEDIA_CD_VERSION, .size = sizeof(q), .slot = slot, .cdb_length = 6,
                                        .cdb = {0x12, 0, 0, 0, sizeof(inquiry), 0},
                                        .buffer = (uint32_t)(uintptr_t)inquiry, .buffer_bytes = sizeof(inquiry)};
        if (wr_cd_inquiry_at_start && !ciuki_devctl(fd, MEDIA_CD_SCSI, &q, sizeof(q)) && q.status == CIUKI_CD_SCSI_GOOD && q.done >= 36u) {
            hw_field(d->vendor, inquiry + 8, 8); hw_field(d->product, inquiry + 16, 16); hw_field(d->revision, inquiry + 32, 4);
        } else {
            /* No identification (a drive that failed INQUIRY): the device
             * keys still name its target and letter. The IDENTIFY model is
             * the fallback product (MEDIA_CD_INFO). */
            struct ciuki_media_cd_info info = {.version = CIUKI_MEDIA_CD_VERSION, .size = sizeof(info), .slot = slot};
            memcpy(d->vendor, "ATAPI   ", 9); memcpy(d->revision, "    ", 5);
            memset(d->product, ' ', 16); d->product[16] = 0;
            if (!ciuki_devctl(fd, MEDIA_CD_INFO, &info, sizeof(info)))
                for (unsigned i = 0; i < 16 && info.model[i]; i++) d->product[i] = info.model[i] == '_' ? ' ' : info.model[i];
        }
    }
    close(fd);
    return n;
#else
    (void)out; (void)max;
    return 0;
#endif
}
/* A key the published tree passes through: reused when it exists, made in
 * its parent's hive otherwise. Round 5 (review R2-2): under HKLM\Enum the
 * parents (Enum, Enum\BIOS, Enum\BIOS\*PNP0600, Enum\SCSI and a drive's
 * SCSI device ID) are ordinary persistent keys, as SYSTEM.DAT holds them on
 * Windows 98 (Resource Kit ch. 31, "Enum Subtree"), so a program or an
 * administrator still creates keys below HKLM\Enum; only the device keys
 * (hw_device_key) are volatile. Under HKEY_DYN_DATA everything is volatile,
 * as that hive is. */
static struct wr_key *hw_path_key(struct wr_server *s, struct wr_key *parent, const char *name)
{
    if (!parent) return NULL;
    struct wr_key *k = wr_child(s, parent, name);
    return k ? k : wr_add_key(s, parent, name, parent->hive);
}
/* A device key: 0 with *out (volatile: new, or made by an earlier pass), 1
 * when a persistent key holds the name, -1 for memory. */
static int hw_device_key(struct wr_server *s, struct wr_key *parent, const char *name, struct wr_key **out)
{
    if (!parent) return -1;
    struct wr_key *k = wr_child(s, parent, name);
    if (k && WR_PERSISTENT(k->hive)) return 1;
    if (!k) k = wr_add_key(s, parent, name, WR_HW_VOLATILE);
    *out = k;
    return k ? 0 : -1;
}
static int hw_binary(struct wr_server *s, struct wr_key *k, const char *name, uint32_t value, uint32_t bytes)
{
    const uint8_t data[4] = {(uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16), (uint8_t)(value >> 24)};
    return !wr_put(s, k, name, 3, data, bytes);
}
static void hw_skip(struct wr_server *s, const char *what, unsigned channel, unsigned unit)
{
    char line[96];
    snprintf(line, sizeof(line), "[win32] registry cd-enum skipped channel=%u unit=%u reason=%s", channel, unit, what);
    s->io.log(s->io.opaque, line);
}
/* The controller's key and node, once per channel. 1, 0 for memory, -1 when
 * the key is persistent. */
static int hw_controller(struct wr_server *s, struct wr_key *pnp, struct wr_key *nodes, unsigned channel)
{
    char node[8], text[64], key[40]; struct wr_key *k = NULL, *n = NULL;
    snprintf(node, sizeof(node), "%02X", 0x0Fu + channel);
    snprintf(key, sizeof(key), "BIOS\\*PNP0600\\%s", node);
    int e = hw_device_key(s, pnp, node, &k); if (e) return e > 0 ? -1 : 0;
    snprintf(text, sizeof(text), "hdc\\%04u", channel);
    if (!hw_binary(s, k, "Capabilities", 0x14, 4) || !string(s, k, "HardwareID", "BIOS\\*PNP0600,*PNP0600", 1) ||
        !string(s, k, "ClassGUID", "{4d36e96a-e325-11ce-bfc1-08002be10318}", 1) || !string(s, k, "Class", "hdc", 1) ||
        !string(s, k, "Driver", text, 1) || !string(s, k, "Mfg", "(Standard hard disk drivers)", 1) ||
        !string(s, k, "DeviceDesc", "Standard IDE/ESDI Hard Disk Controller", 1) || !hw_binary(s, k, "ConfigFlags", 0, 4)) return 0;
    snprintf(text, sizeof(text), "%08X", WR_HW_NODE_BASE + channel * 0x100u);
    if (hw_device_key(s, nodes, text, &n)) return 0;
    return string(s, n, "HardWareKey", key, 1) && hw_binary(s, n, "Problem", 0, 4) && hw_binary(s, n, "Status", 0x600a, 4) ? 1 : 0;
}
static int hw_drive(struct wr_server *s, struct wr_key *scsi, struct wr_key *nodes, const struct wr_cd_drive *d, unsigned index)
{
    char id[32], instance[32], text[96]; struct wr_key *k = NULL, *n = NULL;
    const char *fields[3] = {d->vendor, d->product, d->revision}; const unsigned widths[3] = {8, 16, 1};
    unsigned at = 0;
    for (unsigned f = 0; f < 3; f++) {
        size_t length = strlen(fields[f]);
        for (unsigned i = 0; i < widths[f]; i++) {
            char c = i < length ? fields[f][i] : ' ';
            id[at++] = c > ' ' && c < 0x7f && c != '\\' && c != '/' && c != ',' && c != '&' ? c : '_';
        }
    }
    id[at] = 0;
    snprintf(instance, sizeof(instance), "BIOS&*PNP0600&%02X%u0", 0x0Fu + d->channel, d->unit);
    int e = hw_device_key(s, hw_path_key(s, scsi, id), instance, &k);
    if (e > 0) { hw_skip(s, "persistent-key", d->channel, d->unit); return 1; }
    if (e) return 0;
    char target[2] = {(char)('0' + d->unit), 0}, letter[2] = {(char)('A' + d->letter), 0};
    snprintf(text, sizeof(text), "%s,GenCD,SCSI\\%s", id, id);
    if (!hw_binary(s, k, "Capabilities", 0x14, 4) || !hw_binary(s, k, "AutoInsertNotification", 1, 1) ||
        !string(s, k, "SCSITargetID", target, 1) || !string(s, k, "SCSILUN", "0", 1) ||
        !string(s, k, "RevisionLevel", d->revision, 1) || !string(s, k, "ProductId", d->product, 1) ||
        !string(s, k, "Manufacturer", d->vendor, 1) || !hw_binary(s, k, "DeviceType", 5, 1) ||
        !hw_binary(s, k, "Removable", 1, 1) || !hw_binary(s, k, "IDEMaster", d->unit ? 0 : 1, 1) ||
        !string(s, k, "HardwareID", text, 1) || !string(s, k, "Class", "CDROM", 1) ||
        !string(s, k, "ClassGUID", "{4d36e965-e325-11ce-bfc1-08002be10318}", 1)) return 0;
    snprintf(text, sizeof(text), "CDROM\\%04u", index);
    if (!string(s, k, "Driver", text, 1) || !string(s, k, "Mfg", "(Standard CD-ROM device)", 1)) return 0;
    snprintf(text, sizeof(text), "%s %s", d->vendor, d->product);
    if (!string(s, k, "DeviceDesc", text, 1) || !hw_binary(s, k, "ConfigFlags", 0, 4)) return 0;
    /* A drive without a letter (none was free) has no assignment value. */
    if (d->letter < 26u && !string(s, k, "CurrentDriveLetterAssignment", letter, 1)) return 0;
    char node[12]; snprintf(node, sizeof(node), "%08X", WR_HW_NODE_BASE + 0x800u + (d->channel * 2u + d->unit) * 0x100u);
    snprintf(text, sizeof(text), "SCSI\\%s\\%s", id, instance);
    if (hw_device_key(s, nodes, node, &n)) return 0;
    return string(s, n, "HardWareKey", text, 1) && hw_binary(s, n, "Problem", 0, 4) && hw_binary(s, n, "Status", 0x600a, 4);
}
int wr_hardware(struct wr_server *s, const struct wr_cd_drive *drives, unsigned count)
{
    if (!count) return 1;
    struct wr_key *enumeration = hw_path_key(s, s->roots[0], "Enum");
    struct wr_key *pnp = hw_path_key(s, hw_path_key(s, enumeration, "BIOS"), "*PNP0600");
    struct wr_key *scsi = hw_path_key(s, enumeration, "SCSI");
    struct wr_key *nodes = hw_path_key(s, hw_path_key(s, s->roots[WR_HW_VOLATILE], "Config Manager"), "Enum");
    if (!pnp || !scsi || !nodes) return 0;
    int ok = 1; uint32_t channels = 0; unsigned index = 0;
    for (unsigned i = 0; i < count; i++) {
        const struct wr_cd_drive *d = &drives[i];
        if (d->unit > 1u || d->channel > 15u || d->letter > 26u) { hw_skip(s, "invalid", d->channel, d->unit); continue; }
        if (!(channels & (1u << d->channel))) {
            int e = hw_controller(s, pnp, nodes, d->channel);
            if (e < 0) { hw_skip(s, "persistent-controller", d->channel, d->unit); continue; }
            if (!e) { ok = 0; continue; }
            channels |= 1u << d->channel;
        }
        if (!hw_drive(s, scsi, nodes, d, index++)) ok = 0;
    }
    return ok;
}
