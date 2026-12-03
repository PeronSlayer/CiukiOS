/* Local-only package importer. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DRIVER_PACK_H
#define CIUKI_DRIVER_PACK_H
#include "../../src/kernel/ndis/package.h"
/* fx-ndis round 16 (lead decision 2): an INF has no size limit (SetupAPI
 * and SetupX bound it only by memory; ndp_file_limit). Broadcom's UTF-16
 * bcmwl5.inf is 1,208,610 bytes (22,615 entries). */
#define DP_PATH 256u
struct dp_plan {
    char source[NDP_FILES][192];
    /* Preview-only media alternatives. Not part of the installed manifest or
     * any public ABI. Preview freezes the chosen source before staging. */
    char cabinet[NDP_FILES][192];
    uint32_t cabinet_only[NDP_FILES],source_size[NDP_FILES];
    /* fx-ndis round 17 (lead decision 3), preview-only: win4, a Windows 4
     * INF; win98, the Windows 98 install was selected; nt_alternative, an
     * NT selection found an NT install for the device (known only after an
     * NT selection: the one used when the Windows 98 selection fails or its
     * files are not on the media). */
    uint32_t win4,win98,nt_alternative;
    /* fx-ndis round 18 (lead decision 1), preview-only: disk, each file's
     * [SourceDisksNames] description (ANSI); root, the folder the
     * installation reads every source from (the selected folder, or the
     * common folder of it and the disk location the user gave for the
     * Windows 98 files: plan sources are relative to it); need_*, set when
     * dp_preview_media returns DP_NEED_MEDIA: the Windows 98 file it looked
     * for, its disk's description and the folder it looked in. */
    char disk[NDP_FILES][96];
    char root[DP_PATH],need_file[192],need_disk[96],need_path[DP_PATH];
    /* fx-ndis round 14/15 (NDP v9): the manifest is one contiguous record
     * of manifest.size bytes, its variable tail continuing into tail_room,
     * so &plan->manifest is the whole record (sealed, uploaded and written
     * as it is). Keep these two members last and in this order. */
    struct ndp_manifest manifest;
    uint8_t tail_room[NDP_MANIFEST_MAX-sizeof(struct ndp_manifest)];
};
#define DP_MANIFEST_CAPACITY ((size_t)NDP_MANIFEST_MAX)
_Static_assert(offsetof(struct dp_plan,tail_room)==offsetof(struct dp_plan,manifest)+sizeof(struct ndp_manifest),"plan manifest record is contiguous");
/* Fetch relative INF bytes from the selected directory. Caller frees output. */
typedef int (*dp_fetch)(void *,const char *,uint8_t **,size_t *);
int dp_parse(struct dp_plan *,const char *inf,const struct ndp_device *,unsigned nt_minor,dp_fetch,void *,char reason[160]);
/* fx-ndis round 30: the reader of the machine's INI files an Ini2Reg entry
 * moves into the registry (a Win32 path, "C:\\WINDOWS\\WIN.INI"; -ENOENT
 * when absent). Unset: an Ini2Reg entry finds no INI and moves nothing. */
void dp_set_ini_reader(dp_fetch,void *);
/* NT installation language, not the process/UI language. Supported machine
 * locales share CP1252. dp_parse supplies the default English locale. */
int dp_parse_language(struct dp_plan *,const char *,const struct ndp_device *,unsigned nt_minor,
                      uint32_t language,dp_fetch,void *,char reason[160]);
/* fx-ndis round 17. media: the Win32 path of the folder the INF is
 * installed from ("D:\\NET"; DIRID 1; NULL or "" for none), recorded in
 * the manifest. flags: DP_PARSE_NT_ONLY selects the NT install of a
 * Windows 4 INF instead of its Windows 98 one (lead decision 3). */
#define DP_PARSE_NT_ONLY 1u
int dp_parse_media(struct dp_plan *,const char *,const struct ndp_device *,unsigned nt_minor,uint32_t language,
                   const char *media,unsigned flags,dp_fetch,void *,char reason[160]);
/* fx-ndis round 26 (lead decision 3): a Net-class INF for a child device a
 * WDM bus driver enumerated on `device` (the PCI function its bus package
 * is installed on): hardware and compatible are the child's ID lists
 * (multi-sz, as IRP_MN_QUERY_ID returned them; compatible may be NULL);
 * the models are ranked by Microsoft's identifier score and the package is
 * NDP_KIND_CHILD with the matched child ID as its hardware_id. A non-Net
 * INF is refused. dp_parse_media installs a System-class (or INF-defined
 * class with [ClassInstall32]) NT INF as NDP_KIND_BUS. */
int dp_parse_child_media(struct dp_plan *,const char *inf,const struct ndp_device *,const char *hardware,const char *compatible,
                         unsigned nt_minor,uint32_t language,const char *media,unsigned flags,dp_fetch,void *,char reason[160]);
/* fx-ndis round 33 (agent E, lead decision 6): a Net-class INF for a non-PCI
 * device (package.h ndp_device_nonpci: an ISA PnP card, an ACPI/PnP BIOS
 * node, or a legacy card added as Windows 98's Add New Hardware adds one,
 * ROOT\NET\<instance> with the chosen model's ID as its only hardware ID):
 * hardware and compatible are the device's ID lists (multi-sz, best first,
 * isa_cm.h), ranked as for a bus child; the package is its NDP_KIND_MINIPORT
 * and records the install section's LogConfig sections in its driver key
 * (HKR\LogConfig\<NNNN>). Windows 98 sections are preferred as for PCI. */
int dp_parse_nonpci_media(struct dp_plan *,const char *inf,const struct ndp_device *,const char *hardware,const char *compatible,
                          unsigned nt_minor,uint32_t language,const char *media,unsigned flags,dp_fetch,void *,char reason[160]);
/* The same for a legacy card added as Windows 98's Add New Hardware adds
 * one (Resource Kit ch. 14: "To install a driver for a legacy network
 * adapter"): the user picks a manufacturer and a model; manufacturer is the
 * [Manufacturer] entry's undecorated models section ("Novell" in Windows 98
 * SE netnovel.inf), model_id the chosen row's hardware ID, instance the
 * ROOT\NET\<instance> number (isa_cm.h ndis_isa_root_identity). */
int dp_parse_root_media(struct dp_plan *,const char *inf,unsigned instance,const char *model_id,const char *manufacturer,
                        unsigned nt_minor,uint32_t language,const char *media,unsigned flags,dp_fetch,void *,char reason[160]);
/* fx-ndis round 30 (Intel ANS stage (b)): a network component installed
 * without a device by its component ID (the first ID of an INF model row,
 * case-insensitive), as Windows' INetCfgClassSetup::Install does: a
 * NetTrans INF becomes NDP_KIND_PROTOCOL, a Net INF whose install declares
 * NCF_VIRTUAL NDP_KIND_VIRTUAL (package.h); NT install only; the package is
 * named <INF stem>-<component ID in lower case>. Both must declare their
 * Ndi\\Interfaces ranges; a protocol's Ndi\\Service must be the service
 * its INF adds (AddService flags 0 accepted for it). */
int dp_parse_component_media(struct dp_plan *,const char *inf,const char *component,unsigned nt_minor,uint32_t language,
                             const char *media,unsigned flags,dp_fetch,void *,char reason[160]);
/* Machine settings only. Missing file uses English; other I/O errors refuse.
 * The explicit path also permits host fixtures without touching host settings. */
int dp_machine_language(const char *path,uint32_t *language);
/* fx-ndis round 31 (lead decision 3): the models a component INF of class
 * class_name ("NetTrans", "Net", "NetService", "NetClient") offers, as the
 * Network control panel's selection lists them (NT decoration, first ID). */
struct dp_model { char id[96], name[128]; };
/* Add New Hardware's manufacturer/model rows. Caller frees the complete
 * returned list; the manufacturer's undecorated section disambiguates IDs
 * reused by different manufacturers. Windows 4 INFs use their 9x rows. */
struct dp_root_model { char id[96],name[128],manufacturer[96],manufacturer_name[128]; };
int dp_root_models(const char *inf,unsigned minor,dp_fetch,void *,struct dp_root_model **,char reason[160]);
int dp_component_models(const char *inf,const char *class_name,unsigned minor,dp_fetch,void *,
                        struct dp_model *out,unsigned cap,char reason[160]);
/* Trusted installer participant: read only an immutable, completely staged
 * package by installed basename. Reparse its actual INFs at the installer's
 * NT 5.2 target and compare every declaration/selection/private value, not
 * just the caller's seal. The reader must pin a snapshot for the whole call.
 * This is validation, never authority to mutate registry or system files. */
int dp_verify_staged(const struct ndp_manifest *,ndp_reader,void *,char reason[160]);
/* fx-ndis round 13 (co-installers): the same comparison for a package whose
 * manifest carries a capture (capture_seal): the INF's manifest with that
 * capture applied must be the staged manifest. NULL: the INF-only form. */
struct ndp_capture;
int dp_verify_staged_capture(const struct ndp_manifest *,ndp_reader,void *,const struct ndp_capture *,char reason[160]);
/* The capture's seal over its bytes, and its application to the INF-only
 * manifest it ran for (out may alias base; nothing written on refusal).
 * fx-ndis round 15: v2 records are variable length; the seal is their last
 * 32 bytes (dp_capture_seal_of). */
void dp_capture_seal(struct ndp_capture *);
const uint8_t *dp_capture_seal_of(const struct ndp_capture *);
/* A capture record built from net changes (malloc'ed, sealed). */
struct dp_capture_builder { struct ndp_build build; uint32_t *ops; unsigned ops_cap; };
int dp_capture_add_private(struct dp_capture_builder *,uint32_t op,const char *key,const char *name,uint32_t type,
                           const uint8_t *data,uint32_t bytes);
int dp_capture_add_effect(struct dp_capture_builder *,const struct ndp_effect_view *);
void dp_capture_builder_free(struct dp_capture_builder *);
/* fx-ndis round 32: a reconfiguration keeps the global effects the
 * installed record's capture added (section NDC_SECTION), in their order,
 * renumbered for inf (the INF-only record's). 0 or -errno. */
int dp_capture_carry_effects(struct dp_capture_builder *,const struct ndp_manifest *installed,const char *inf);
struct ndc_dif;
int dp_capture_finish(const struct dp_capture_builder *,const uint8_t base_seal[32],uint32_t reserved,
                      const struct ndc_dif *,unsigned dif_count,struct ndp_capture **out);
/* The device instance ID of the PCI function as co-installers see it
 * ("PCI\\VEN_v&DEV_d&SUBSYS_s&REV_r\\3&hash&0&devfn"), at most 95 bytes. */
void dp_instance_id(const struct ndp_device *,char out[96]);
/* fx-ndis round 13: Device Manager's device co-installer run before the
 * SYSTEM transaction (driver_pack_coinst.c; docs/design/
 * ndis-driver-pack-install.md "Round 13"). Production binds the broker
 * link, the media adapter, the temporary directory and ciuki_spawn. */
struct dp_coinst_ops {
    void *ctx;
    /* One driver-pack request on the installing link; upload: the package
     * upload (BEGIN, PARTs) precedes op. 0 and the 64-byte reply, or -errno. */
    int (*request)(void *,unsigned op,int upload,uint8_t reply[64]);
    /* dp_extract_verified, or a fixture. */
    int (*extract)(void *,const struct dp_plan *,unsigned file,const char *root,const char *dir,const char *name);
    int (*make_dir)(void *,const char *);
    int (*remove)(void *,const char *,int directory);
    int (*spawn)(void *,const char *command,intptr_t *child);
    /* 0 once the child ended (*status 0 only for exit status 0). With
     * cancellable set: -ECANCELED as soon as the user chose Cancel in the
     * installer UI (checked before the child's state, so a Cancel that
     * races the helper's exit still cancels); without it the call only
     * reaps (after kill). Round 14 (lead decision 2): no deadline, as
     * SetupAPI has none; a co-installer waiting on its own dialog shows it. */
    int (*wait)(void *,intptr_t child,int cancellable,int *status);
    void (*kill)(void *,intptr_t child);
    /* fx-ndis round 31 (lead decision 3): a protocol's notify object. The
     * installed packages INetCfg shows it (dp_installed_all; NULL: none;
     * the caller frees each record and the array), and the component list
     * written as a file of the private folder. */
    int (*installed)(void *,struct ndp_manifest ***out);
    int (*write_file)(void *,const char *path,const void *data,size_t bytes);
    /* fx-ndis round 32 (agent I). Optional: the verified bytes of file i of
     * an installed package's store copy into dir/name (dp_extract_installed,
     * or a fixture): another component's notify object DLL for
     * INetCfgComponent::RaisePropertyUi. NULL: other components' notify
     * objects are not offered (their RaisePropertyUi answers S_FALSE). */
    int (*extract_installed)(void *,const struct ndp_manifest *installed,unsigned i,const char *dir,const char *name);
    /* fx-ndis round 33 (agent D, lead decision 5). Optional: the 64-byte
     * CAPTURE_END reply (bytes 16-31: the instance GUID of another component
     * whose notify object wrote settings, zero for none). */
    void (*capture_ended)(void *,const uint8_t reply[64]);
    /* Optional: SelectAndInstall's Have Disk (the helper asked the Control
     * Panel to browse for components of class cls, "NetTrans" ...): answers
     * the component lines to offer (ncx_list_line 'I' lines, out[cap],
     * their length) or <0 when the user cancelled (-ECANCELED) or nothing
     * was found; the chosen package becomes the transaction's companion. */
    int (*have_disk)(void *,const char *cls,char *out,size_t cap);
    /* Optional, with have_disk: one step of the wait (at most 50 ms): 1
     * the child ended (*status as wait), 0 still running, -ECANCELED the
     * user's Cancel, <0 an error; and a whole small file of the private
     * folder (-ENOENT when absent). */
    int (*wait_step)(void *,intptr_t child,int *status);
    int (*read_file)(void *,const char *path,char *out,size_t cap,size_t *got);
};
/* fx-ndis round 31: the component list (apps/ndhelper/netcfg_list.h) of a
 * protocol package's notify-object run: the protocol (its NetCfg instance,
 * service, Parameters key and binding ranges), every installed adapter
 * package (miniport or bus child: its NetCfgInstanceId as its host names
 * it, devnode, ranges), and NDP_VIRTUAL_SLOTS pre-assigned slots of the
 * installed virtual-miniport packages (slot n of virtuals[n mod count]).
 * Returns the length written to out (cap bytes), or -E2BIG / -EINVAL. */
int dp_netcfg_list(const struct ndp_manifest *protocol,struct ndp_manifest *const *installed,unsigned count,char *out,size_t cap);
/* fx-ndis round 32 (agent I): the same, also listing every other installed
 * network component package (NetTrans, NetClient, NetService: the
 * protocol-kind records whose package is not protocol's), as INetCfg
 * enumerates every installed component (ReactOS 0.4.15 netcfg_iface.c
 * EnumClientServiceProtocol), after the adapters and the virtual slots;
 * line_of (count entries, or NULL) receives each installed record's C line
 * index, -1 when it has none. N lines are the caller's (ncx_list_notify_line). */
int dp_netcfg_list_ex(const struct ndp_manifest *protocol,struct ndp_manifest *const *installed,unsigned count,char *out,size_t cap,
                      int *line_of);
/* fx-ndis round 32: a component package's NCF_* characteristics (its
 * driver key's Characteristics value, recorded since round 32), fallback
 * when the record has none (NULL record too). */
uint32_t dp_component_characteristics(const struct ndp_manifest *,uint32_t fallback);
/* Every installed package record of the store (malloc'ed array of
 * malloc'ed records); the count, or -errno. */
int dp_installed_all(const char *store,struct ndp_manifest ***out);
/* 0: the broker holds the ended capture for this link's next EXECUTE.
 * Otherwise the capture is aborted, reason says why, nothing changed;
 * -ECANCELED: the user cancelled (the helper was ended). */
int dp_coinstall(const struct dp_coinst_ops *,const struct dp_plan *,const char *root,const char *temp,char reason[160]);
/* fx-ndis round 32: a reconfiguration of an installed component package
 * whose notify object configures it (plan: the package re-staged from its
 * store copy, dp_preview_installed; the caller uploads it as mode 2): its
 * Properties (DP_CONFIGURE_PROPERTIES, target the adapter GUID whose LAN
 * connection the pages are for, or NULL) or the removal of a virtual
 * adapter it installed (DP_CONFIGURE_DEINSTALL, target its instance GUID),
 * in ndhelper.exe inside the capture. 0: the broker holds the ended
 * capture; -EALREADY: the user cancelled the pages or there are none
 * (nothing to record, the capture aborted); other errors as dp_coinstall. */
#define DP_CONFIGURE_PROPERTIES 3u
#define DP_CONFIGURE_DEINSTALL 4u
int dp_configure(const struct dp_coinst_ops *,const struct dp_plan *,const char *root,const char *temp,
                 unsigned verb,const char *target,char reason[160]);
/* fx-ndis round 14 (lead decision 5): the installed package's co-installers
 * for DIF_REMOVE before the removal's EXECUTE (o->request uploads the
 * removal). 0 when they ran (or the package has none); otherwise the
 * capture is aborted and nothing changed (-ECANCELED: the user cancelled). */
int dp_coinstall_remove(const struct dp_coinst_ops *,const struct ndp_manifest *installed,char reason[160]);
/* fx-ndis round 31: an installed protocol's notify object for its removal
 * (ndp_notify_helper >= 0), with its component list in a private folder of
 * temp. 0 when it ran; otherwise the capture is aborted, nothing changed. */
int dp_notify_remove(const struct dp_coinst_ops *,const struct ndp_manifest *installed,const char *temp,char reason[160]);
/* fx-ndis round 33 (agent D, lead decision 5): the installed component
 * package (protocol, client, service or virtual adapter) whose NetCfg
 * instance GUID (ndp_component_guid, 16 bytes in COM's binary layout) is
 * guid: its index in installed[count], or -1. */
int dp_component_by_guid(struct ndp_manifest *const *installed,unsigned count,const uint8_t guid[16]);
/* fx-ndis round 33 (agent D, lead decision 5): the Have Disk answer for
 * the component a staged plan installs (netcfg_list.h): its I line (a
 * protocol, client or service: its instance GUID, service and Parameters
 * key), or, for a virtual-miniport package, one I line per pre-assigned
 * slot of the protocol package (protocol) that the session can fill; then
 * END. Returns the length written to out, or -errno. */
int dp_havedisk_answer(const struct ndp_manifest *chosen,const struct ndp_manifest *protocol,char *out,size_t cap);
/* The installed manifest of dev, malloc'ed at its own length (NULL and
 * *error on refusal). */
struct ndp_manifest *dp_installed_manifest(const struct ndp_device *,const char *store,int *error);
/* fx-ndis round 28: child non-zero selects the package installed on the
 * function's bus child device (NDP_KIND_CHILD), zero the function's own. */
struct ndp_manifest *dp_installed_manifest_child(const struct ndp_device *,int child,const char *store,int *error);
/* fx-ndis round 31: the installed package of a removal's devnode (device
 * and NDP_KIND_*: a component kind names the all-zero device). */
struct ndp_manifest *dp_installed_manifest_kind(const struct ndp_device *,uint32_t kind,const char *store,int *error);
/* A native VFS path as a Win32 path, ANSI, at most MAX_PATH: /mnt/<letter>/...
 * is that drive ("D:\\..."; the native namespace's drive mounts), any other
 * path is below C:. (driver_pack.c; round 17: also the media of DIRID 1.) */
int dp_win32_path(const char *native,char *out,size_t cap);
/* The verified bytes of package file i into dir/name (driver_pack_io.c). */
int dp_extract_verified(const struct dp_plan *,unsigned i,const char *root,const char *dir,const char *name);
/* fx-ndis round 32 (agent I): the same from an installed package's store
 * copy (store/<package>/<file>, verified against its record's size and
 * SHA-256 as dp_preview_installed verifies the store copy). */
int dp_extract_installed(const struct ndp_manifest *installed,unsigned i,const char *store,const char *dir,const char *name);
int dp_capture_apply(struct ndp_manifest *out,size_t capacity,const struct ndp_manifest *base,const struct ndp_capture *,char reason[160]);
/* The same into a malloc'ed record of its own size (*out). */
int dp_capture_apply_new(struct ndp_manifest **out,const struct ndp_manifest *base,const struct ndp_capture *,char reason[160]);
/* Native adapter. The selected directory can be on local FAT or a mounted CD.
 * Scan returns individual candidates; choosing one never chooses a duplicate. */
int dp_scan(const char *root,char names[][192],unsigned capacity);
int dp_preview(struct dp_plan *,const char *root,const char *inf,const struct ndp_device *,char reason[160]);
/* fx-ndis round 18 (lead decision 1): the preview with Windows 98's
 * "Insert Disk" prompt. The Windows 98 install of a Windows 4 INF is
 * selected first; when one of its files is not on the media, DP_NEED_MEDIA
 * (positive) is returned with plan->need_* set, and the caller prompts for
 * the disk as Windows 98 Setup does (SetupPromptForDisk: the disk's
 * description, the file, a "Copy files from" location). The caller then
 * previews again with disk = the location the user gave (the missing files
 * are read from there: their declared path, then their name) or, when the
 * user cancels, with DP_MEDIA_CANCELLED: the INF's NT install, as before
 * (refused with the missing file when the INF has none). A Windows 98
 * selection that fails for another reason (an LE VxD miniport, no
 * DevLoader *ndis) uses the NT install directly: no file is missing, so
 * Windows 98 would not prompt. dp_preview is dp_preview_media(..., NULL,
 * DP_MEDIA_CANCELLED, ...): the non-interactive form. */
#define DP_NEED_MEDIA 1
#define DP_MEDIA_CANCELLED 1u
int dp_preview_media(struct dp_plan *,const char *root,const char *inf,const struct ndp_device *,const char *disk,
                     unsigned flags,char reason[160]);
/* fx-ndis round 27: dp_preview_media for a bus driver's child device on dev
 * (hardware/compatible: its ID lists, multi-sz; dp_parse_child_media). */
int dp_preview_child_media(struct dp_plan *,const char *root,const char *inf,const struct ndp_device *,const char *hardware,
                           const char *compatible,const char *disk,unsigned flags,char reason[160]);
/* fx-ndis round 31 (lead decision 3): a component INF's model by component
 * ID, previewed as dp_preview_media previews a device's (files hashed from
 * the folder); and the models of class class_name one INF of the folder offers. */
int dp_preview_component(struct dp_plan *,const char *root,const char *inf,const char *component,char reason[160]);
int dp_folder_component_models(const char *root,const char *inf,const char *class_name,struct dp_model *out,unsigned cap,char reason[160]);
int dp_folder_root_models(const char *root,const char *inf,struct dp_root_model **,char reason[160]);
int dp_preview_root_media(struct dp_plan *,const char *root,const char *inf,unsigned instance,const struct dp_root_model *,
                          const char *disk,unsigned flags,char reason[160]);
/* fx-ndis round 32: an installed component package (protocol, client,
 * service) re-staged from its store folder store/<package> for a
 * reconfiguration: its INF reparsed with the installed record's language,
 * media and component ID (the INF-only record a mode 2 upload carries),
 * every file read from the store copy under its own name and identical to
 * the installed one; plan->root is that folder. -EILSEQ when the store
 * copy no longer matches the installed record. */
int dp_preview_installed(struct dp_plan *,const char *store,const struct ndp_manifest *installed,char reason[160]);
int dp_install(const struct dp_plan *,const char *root,const char *store,char reason[160]);
int dp_uninstall(const struct ndp_device *,const char *store,char reason[160]);
typedef int (*dp_busy_check)(void *,const struct ndp_device *);
int dp_uninstall_checked(const struct ndp_device *,const char *store,dp_busy_check,void *,char reason[160]);
int dp_installed(const struct ndp_device *,const char *store);
int dp_details(const struct ndp_device *,const char *store,struct ndp_manifest *,size_t capacity);
/* The installed package's miniport service name. */
int dp_installed_service(const struct ndp_device *,const char *store,char service[64]);
/* fx-ndis round 11: 1 when another package's DelService deleted this
 * adapter's driver service (by: that package), 0 when not, or -errno. */
int dp_service_deleted(const struct ndp_device *,const char *store,char by[64]);
/* Installed packages (G30 Add New Hardware catalogue): display name and service of each valid manifest in the
 * store, sorted by name. Returns the count, 0 for a missing store, or -errno. */
struct dp_entry { char name[128], service[64]; };
int dp_catalog(const char *store,struct dp_entry *out,unsigned capacity);
/* Test-only failure injection is supplied through this callback, NULL in production. */
typedef int (*dp_fault)(const char *operation,void *);
void dp_test_fault(dp_fault,void *);
#endif
