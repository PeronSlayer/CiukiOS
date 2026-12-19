/* fx-ndis round 31 (lead decision 3, Intel ANS stage (c)): the network
 * configuration subsystem a network component's notify object talks to,
 * for ndhelper.exe (the isolated Win32 helper that already runs device
 * co-installers, round 13). Windows XP's netcfgx.dll loads the object named
 * by the component's Ndi\ClsID (in the DLL Ndi\ComponentDll), calls
 * INetCfgComponentControl::Initialize with the component and the INetCfg
 * object, INetCfgComponentSetup::Install, the binding notifications for the
 * component's new binding paths, then ApplyRegistryChanges and
 * ApplyPnpChanges (Microsoft "Creating and Initializing an Instance of a
 * Notify Object", "Applying Component Changes to the Registry", "Adding
 * Registry Values for a Notify Object", "Intermediate Driver Notify Object";
 * copies in the lane's build/codex/r31/msdocs/). Interfaces, IIDs and
 * method order: mingw-w64 netcfgx.idl and netcfgn.idl (public domain);
 * component enumeration and OpenParamKey as ReactOS 0.4.15
 * dll/win32/netcfgx (netcfg_iface.c EnumClientServiceProtocol,
 * inetcfgcomp_iface.c INetCfgComponent_fnOpenParamKey), adapters opening
 * their driver key as Windows' INetCfgComponent::OpenParamKey does.
 *
 * Everything the notify object writes goes through the process's registry
 * (the REGISTRY broker's capture view after JOIN), so the SYSTEM install
 * transaction records it as the package's own effects, as the co-installer
 * capture does. A component the notify object installs
 * (INetCfgClassSetup::Install, e.g. Intel's PRONtObj.dll adding an
 * iANSMiniport virtual adapter) is created through ops->install.
 *
 * Freestanding (no libc): built into ndhelper.exe and host tests.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDHELPER_NETCFG_H
#define CIUKI_NDHELPER_NETCFG_H
#include <stddef.h>
#include <stdint.h>
#ifndef W32API
#if defined(__i386__)
#define W32API __attribute__((stdcall))
#else
#define W32API
#endif
#endif
typedef int32_t ncx_hresult;
typedef uint16_t ncx_wchar;
struct ncx_guid { uint32_t data1; uint16_t data2, data3; uint8_t data4[8]; };
#define NCX_S_OK 0
#define NCX_S_FALSE 1
#define NCX_E_NOTIMPL ((ncx_hresult)0x80004001u)
#define NCX_E_NOINTERFACE ((ncx_hresult)0x80004002u)
#define NCX_E_POINTER ((ncx_hresult)0x80004003u)
#define NCX_E_FAIL ((ncx_hresult)0x80004005u)
#define NCX_E_UNEXPECTED ((ncx_hresult)0x8000ffffu)
#define NCX_E_OUTOFMEMORY ((ncx_hresult)0x8007000eu)
#define NCX_E_INVALIDARG ((ncx_hresult)0x80070057u)
/* netcfgx.idl: MAKE_HRESULT(SEVERITY_ERROR/SUCCESS, FACILITY_ITF, 0xa0xx). */
#define NCX_NETCFG_E_ALREADY_INITIALIZED ((ncx_hresult)0x8004a020u)
#define NCX_NETCFG_E_IN_USE ((ncx_hresult)0x8004a022u)
#define NCX_NETCFG_E_NO_WRITE_LOCK ((ncx_hresult)0x8004a024u)
#define NCX_NETCFG_E_ADAPTER_NOT_FOUND ((ncx_hresult)0x8004a027u)
#define NCX_NETCFG_S_DISABLE_QUERY ((ncx_hresult)0x0004a022u)
#define NCX_NETCFG_S_STILL_REFERENCED ((ncx_hresult)0x0004a023u)
/* HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND): FindComponent of an unknown ID. */
#define NCX_E_NOT_FOUND ((ncx_hresult)0x80070002u)
/* NETWORK_INSTALL_TIME, BIND_FLAGS1, NCF_*, EBP_*, OBO_* (netcfgn.idl/netcfgx.idl). */
#define NCX_NSF_PRIMARYINSTALL 0x1u
#define NCX_NSF_POSTSYSINSTALL 0x2u
#define NCX_NCN_ADD 0x1u
#define NCX_NCN_REMOVE 0x2u
#define NCX_NCN_UPDATE 0x4u
#define NCX_NCN_ENABLE 0x10u
#define NCX_NCN_DISABLE 0x20u
#define NCX_NCN_BINDING_PATH 0x100u
#define NCX_NCN_PROPERTYCHANGE 0x200u
#define NCX_NCN_NET 0x10000u
#define NCX_NCN_NETTRANS 0x20000u
#define NCX_NCN_NETCLIENT 0x40000u
#define NCX_NCN_NETSERVICE 0x80000u
#define NCX_NCF_VIRTUAL 0x1u
#define NCX_NCF_PHYSICAL 0x4u
#define NCX_NCF_HIDDEN 0x8u
#define NCX_NCF_LOWER 0x1u
#define NCX_NCF_UPPER 0x2u
#define NCX_EBP_ABOVE 0x1u
#define NCX_EBP_BELOW 0x2u
#define NCX_OBO_USER 1u
#define NCX_OBO_COMPONENT 2u
#define NCX_OBO_SOFTWARE 3u
/* The four network component classes (devguid.h). */
enum { NCX_CLASS_NET = 0, NCX_CLASS_NETTRANS, NCX_CLASS_NETCLIENT, NCX_CLASS_NETSERVICE, NCX_CLASSES };
extern const struct ncx_guid ncx_class_guid[NCX_CLASSES];
/* IIDs (netcfgx.idl, netcfgn.idl, unknwn.idl). */
extern const struct ncx_guid NCX_IID_IUnknown, NCX_IID_IClassFactory, NCX_IID_INetCfg, NCX_IID_INetCfgLock,
    NCX_IID_INetCfgComponent, NCX_IID_IEnumNetCfgComponent, NCX_IID_INetCfgClass, NCX_IID_INetCfgClassSetup,
    NCX_IID_INetCfgComponentBindings, NCX_IID_INetCfgBindingPath, NCX_IID_IEnumNetCfgBindingPath,
    NCX_IID_INetCfgBindingInterface, NCX_IID_IEnumNetCfgBindingInterface, NCX_IID_INetCfgPnpReconfigCallback,
    NCX_IID_INetCfgComponentControl, NCX_IID_INetCfgComponentSetup, NCX_IID_INetCfgComponentNotifyBinding,
    NCX_IID_INetCfgComponentNotifyGlobal, NCX_IID_INetCfgComponentPropertyUi,
    /* fx-ndis round 32: the LAN connection context a property UI is shown
     * for (mingw-w64 netcfgn.idl: c08956a6-1cd3-11d1-b1c5-00805fc1270e). */
    NCX_IID_INetLanConnectionUiInfo;
/* INetCfgComponent::RaisePropertyUi flags (netcfgx.idl NCRP_FLAGS). */
#define NCX_NCRP_QUERY_PROPERTY_UI 1u
#define NCX_NCRP_SHOW_PROPERTY_UI 2u
/* HRESULT_FROM_WIN32(ERROR_CANCELLED): the user cancelled a selection. */
#define NCX_E_CANCELLED ((ncx_hresult)0x800704c7u)
int ncx_guid_equal(const struct ncx_guid *, const struct ncx_guid *);
/* "{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}" (StringFromGUID2's form, 38
 * characters) to and from a GUID. */
int ncx_guid_parse(const char *text, struct ncx_guid *out);
void ncx_guid_format(const struct ncx_guid *, char out[39]);

/* Bounds of one session: the command line (NDH_COMMAND bytes) names fewer
 * adapters than this; components the notify object installs are counted
 * in. A request past them fails with E_OUTOFMEMORY, as an allocation would. */
#define NCX_COMPONENTS 32u
#define NCX_PATHS 64u
#define NCX_TEXT 128u          /* one ANSI field, terminator included */
#define NCX_PATH 260u          /* a notify object DLL's Win32 path (MAX_PATH), terminator included */
#define NCX_RANGE 128u
/* What the helper knows about one component (ANSI, the system code page;
 * the COM methods hand out UTF-16 copies). */
struct ncx_component_desc {
    unsigned cls;                          /* NCX_CLASS_* */
    char id[NCX_TEXT];                     /* the INF ID (component ID or hardware ID), lower case as Windows stores it */
    char display[NCX_TEXT], help[NCX_TEXT];
    char bind_name[NCX_TEXT];              /* its service (protocol/client/service), "{GUID}" for an adapter */
    char devnode[NCX_TEXT];                /* adapters: the PnP device instance ID */
    char param_key[NCX_TEXT];              /* HKLM-relative key OpenParamKey opens */
    char upper[NCX_RANGE], lower[NCX_RANGE];   /* Ndi\Interfaces UpperRange / LowerRange */
    uint32_t characteristics;              /* NCF_* */
    struct ncx_guid instance;
};
struct ncx_ops {
    void *ctx;
    /* CoTaskMemAlloc / CoTaskMemFree: strings the methods return, and the
     * enumerator objects. */
    void *(*alloc)(void *ctx, size_t bytes);
    void (*free)(void *ctx, void *block);
    /* RegCreateKeyExA(HKEY_LOCAL_MACHINE, path, ..., KEY_READ|KEY_WRITE):
     * 0 and *key, or a Win32 error. */
    uint32_t (*open_key)(void *ctx, const char *path, void **key);
    /* ANSI (the system code page) to UTF-16: the count written with the
     * terminator, 0 on failure (MultiByteToWideChar(CP_ACP)). */
    unsigned (*widen)(void *ctx, const char *text, ncx_wchar *out, unsigned capacity);
    unsigned (*narrow)(void *ctx, const ncx_wchar *text, char *out, unsigned capacity);
    /* INetCfgClassSetup::Install of component id in class cls on behalf of
     * the owner: fills the new component's description (instance GUID,
     * devnode, parameter key, ranges) from its installed package, or
     * returns an HRESULT failure (NETCFG_E_ADAPTER_NOT_FOUND-like: no
     * package with that ID). */
    ncx_hresult (*install)(void *ctx, unsigned cls, const char *id, struct ncx_component_desc *out);
    /* INetCfgClassSetup::DeInstall of a component this session installed. */
    ncx_hresult (*deinstall)(void *ctx, const struct ncx_component_desc *);
    /* INetCfgPnpReconfigCallback::SendPnpReconfig (NCRL_NDIS 1, NCRL_TDI 2):
     * recorded for the driver; S_OK. */
    ncx_hresult (*reconfig)(void *ctx, uint32_t layer, const char *upper, const char *lower, const void *data, uint32_t bytes);
    /* fx-ndis round 32. Optional: the component's property sheet, as
     * NetCfg shows it (PropertySheet over the HPROPSHEETPAGE handles the
     * notify object's MergePropPages created, modal to window, captioned
     * with the component's display name, starting at start or the first
     * page): >0 the user chose OK, 0 Cancel, <0 the sheet failed. */
    int (*sheet)(void *ctx, void *window, const char *caption, void *const *pages, unsigned count, const ncx_wchar *start);
    /* Optional: pages MergePropPages created that no sheet shows
     * (DestroyPropertySheetPage). */
    void (*destroy_page)(void *ctx, void *page);
    /* Optional: INetCfgClassSetup::SelectAndInstall's "Select Network
     * Component" choice among the components of class cls the session can
     * install: 1 with the chosen component ID in id, 0 when the user
     * cancelled, <0 on failure. */
    int (*select)(void *ctx, unsigned cls, void *window, char id[NCX_TEXT]);
    /* Optional: a new instance of component 0's notify object class (its
     * IUnknown, one reference the caller releases), as CoCreateInstance
     * creates one for RaisePropertyUi (ReactOS CreateNotificationObject). */
    void *(*create)(void *ctx);
    /* fx-ndis round 32 (agent I). Optional: a new instance of component
     * index's own notify object (its IUnknown, one reference the caller
     * releases), as NetCfg creates the object of whichever component
     * RaisePropertyUi is called on (Microsoft "Displaying and Changing
     * Properties": "creates an instance of the notify object"; ReactOS
     * 0.4.15 inetcfgcomp_iface.c CreateNotificationObject: the component's
     * Ndi\ClsID, CoCreateInstance); NULL when the component has no notify
     * object or it cannot be created. Index 0 may use create instead. */
    void *(*create_for)(void *ctx, unsigned index);
    /* fx-ndis round 33 (agent D, lead decision 5). Optional: the component
     * whose notify object runs from now on (its instance GUID), or NULL when
     * the session's own component's runs again: settings written meanwhile
     * belong to that component (the capture records them under it). */
    void (*owner)(void *ctx, const struct ncx_guid *instance);
};
/* One binding path: owner -> lower (depth 1, one binding interface). */
struct ncx_path;
struct ncx_component;
struct ncx_session;
/* COM objects: the vtable pointer first, then the session. */
struct ncx_object { const void *vtbl; struct ncx_session *session; uint32_t refs; uint32_t index; };
struct ncx_session {
    struct ncx_ops ops;
    struct ncx_object netcfg, lock, callback;     /* INetCfg, INetCfgLock, INetCfgPnpReconfigCallback */
    struct ncx_object classes[NCX_CLASSES], setups[NCX_CLASSES];
    unsigned count, installed_from;               /* components; the first one this session installed */
    struct ncx_component_desc desc[NCX_COMPONENTS];
    struct ncx_object component[NCX_COMPONENTS], bindings[NCX_COMPONENTS];
    uint8_t removed[NCX_COMPONENTS];
    unsigned path_count;
    struct { unsigned owner, lower; uint8_t enabled, notified; char interface_name[NCX_TEXT]; } paths[NCX_PATHS];
    struct ncx_object path[NCX_PATHS], binding_interface[NCX_PATHS];
    /* The notify object's interfaces (NULL when it has none). */
    void *control, *setup, *notify_binding, *notify_global;
    uint32_t global_mask;                         /* GetSupportedNotifications */
    unsigned live_enumerators;                    /* allocated and not yet released */
    /* fx-ndis round 32: the notify object of component 0 (its IUnknown,
     * held by the caller) for INetCfgComponent::RaisePropertyUi on that
     * component, and the INetLanConnectionUiInfo context object. */
    void *object;
    struct ncx_object lan_info;
    int lan_adapter;                              /* the adapter it names, -1 none */
};
/* A session over count components (desc[0] is the component being
 * installed; the others the installed adapters and components). The ranges
 * bind as NetCfg binds them: an upper component's LowerRange shares a name
 * with the lower component's UpperRange ("noupper"/"nolower" never bind).
 * Returns 0 or -1 (bad arguments). */
int ncx_session_init(struct ncx_session *, const struct ncx_ops *, const struct ncx_component_desc *, unsigned count);
/* What the run did, for the helper's diagnostics and the tests. */
struct ncx_trace {
    ncx_hresult initialize, install, apply_registry, apply_pnp, cancel;
    unsigned queried, notified, disabled, global_calls, installed;
    int failed;                                   /* the step that failed: 0 none, 1 no control, 2 initialize, 3 install, 4 registry, 5 pnp */
};
/* Run the notify object of desc[0] for its installation. object is the
 * IUnknown (refs held by the caller) the class factory created. Sequence:
 * QueryInterface for INetCfgComponentControl (required), INetCfgComponentSetup,
 * INetCfgComponentNotifyBinding, INetCfgComponentNotifyGlobal;
 * Initialize(component, INetCfg, TRUE); Install(flags); for each binding
 * path of the component (its LowerRange against every lower component),
 * QueryBindingPath(NCN_ADD|NCN_ENABLE) then NotifyBindingPath (NCN_ENABLE,
 * or NCN_DISABLE when the query answered NETCFG_S_DISABLE_QUERY); for every
 * component the object installed during the run, SysNotifyComponent when it
 * asked for that class; ApplyRegistryChanges; ApplyPnpChanges(callback).
 * A failed Install or ApplyRegistryChanges calls CancelChanges. Every
 * interface is released before the call returns. Returns the outcome
 * (S_OK, or the first failure). */
ncx_hresult ncx_run_install(struct ncx_session *, void *object, uint32_t flags, struct ncx_trace *);
/* The same for a removal (fInstalling FALSE, INetCfgComponentSetup::Removing,
 * NCN_REMOVE for each path, ApplyRegistryChanges, ApplyPnpChanges). */
ncx_hresult ncx_run_remove(struct ncx_session *, void *object, struct ncx_trace *);
/* fx-ndis round 32: the component's property UI, as NetCfg raises it
 * (Microsoft "Creating Property Pages for the Component"; ReactOS 0.4.15
 * dll/win32/netcfgx/inetcfgcomp_iface.c CreateNotificationObject and
 * INetCfgComponent_fnRaisePropertyUi): the object's
 * INetCfgComponentPropertyUi and INetCfgComponentControl;
 * QueryPropertyUi(context) (S_FALSE: the component shows no properties);
 * Initialize(component 0, INetCfg, FALSE); SetContext(context);
 * MergePropPages; the sheet (ops->sheet); on OK ValidateProperties, then
 * ApplyProperties and the subsystem's apply (ApplyRegistryChanges,
 * ApplyPnpChanges), on Cancel CancelProperties. A validation that fails
 * shows the merged pages again (the sheet stays open on Windows; here a
 * new sheet), at most NCX_PROPERTY_ROUNDS times. context: the adapter
 * component whose LAN connection the pages are for (an
 * INetLanConnectionUiInfo naming its instance GUID, as Windows XP's LAN
 * connection properties pass it), or -1 for none (NULL). */
#define NCX_PROPERTY_ROUNDS 16u
struct ncx_property_trace {
    ncx_hresult query, initialize, context, merge, validate, apply, cancel, apply_registry, apply_pnp, cancel_changes;
    unsigned pages, sheets, validations;
    int result;                                   /* 1 applied, 0 cancelled, 2 no property UI, -1 failed */
};
ncx_hresult ncx_run_properties(struct ncx_session *, void *object, void *window, int context, struct ncx_property_trace *);
/* fx-ndis round 32: NetCfg's removal of component index (a component the
 * notify object of component 0 installed, such as an intermediate driver's
 * virtual adapter removed from Device Manager), as the network class
 * installer removes it (Microsoft "Installing, Upgrading, and Removing the
 * Component", "Intermediate Driver Notify Object": the notify object is
 * told of the virtual miniport's removal): Initialize(component 0, INetCfg,
 * FALSE); NotifyBindingPath(NCN_REMOVE|NCN_ENABLE) for each enabled path
 * from component 0 to it; SysNotifyComponent(NCN_REMOVE|class) when the
 * object asked for that class and NCN_REMOVE; SysNotifyBindingPath(NCN_REMOVE)
 * for the other components' paths to it when it asked for NCN_BINDING_PATH;
 * ops->deinstall (the component's key goes); ApplyRegistryChanges;
 * ApplyPnpChanges. NCX_E_INVALIDARG for component 0 or an unknown index. */
ncx_hresult ncx_run_component_removal(struct ncx_session *, void *object, unsigned index, struct ncx_trace *);
/* The COM interface pointer for component i (INetCfgComponent*). */
void *ncx_component(struct ncx_session *, unsigned i);
void *ncx_netcfg(struct ncx_session *);
#endif
