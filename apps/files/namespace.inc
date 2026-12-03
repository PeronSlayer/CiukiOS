/* SPDX-License-Identifier: MIT
 * fx-explorer: Files' shell namespace providers (docs/validation/fx-explorer.md).
 *
 * Windows 98 Explorer shows shell folders beside the file system: the
 * Desktop with My Computer, My Documents, Network Neighborhood and the
 * Recycle Bin; Control Panel's applets; the Printers folder; Network
 * Neighborhood's workgroup computers, Entire Network and each server's
 * shares. These providers implement the user-space interface of model.h
 * (struct fm_namespace) over the services CiukiOS already has: the shared
 * Control Panel catalogue (apps/desktop/settings_catalog.h), the spooler's
 * printer configuration (apps/libprint/print.h, read through the VFS), the
 * netshare daemon's published browse list (apps/netshare/browse_view.h) and
 * the SMB client's share enumeration (VFS "//NAME"). Opening an item starts
 * the existing applet or program; no kernel interface is involved.
 *
 * Every provider runs on the scan worker with ctx = that scan's private
 * files_app snapshot, so it never reads the UI thread's state. */
#include "../desktop/settings_catalog.h"
#include "../libprint/print.h"
#include "../libprint/userqueue.h"
#include "../netshare/browse_view.h"

static int ns_item(fm_shell_emit emit, void *ctx, const char *name, const char *target, const char *program,
                   const char *argument, const char *icon, const char *type, const char *comment, unsigned rank, unsigned folder)
{
    struct fm_shell_item *item = calloc(1, sizeof(*item));
    if (!item) return -ENOMEM;
    snprintf(item->name, sizeof(item->name), "%s", name);
    snprintf(item->target, sizeof(item->target), "%s", target ? target : "");
    snprintf(item->program, sizeof(item->program), "%s", program ? program : "");
    snprintf(item->argument[0], sizeof(item->argument[0]), "%s", argument ? argument : "");
    snprintf(item->icon, sizeof(item->icon), "%s", icon ? icon : "type:folder");
    snprintf(item->type, sizeof(item->type), "%s", type ? type : "");
    snprintf(item->comment, sizeof(item->comment), "%s", comment ? comment : "");
    item->rank = rank; item->folder = folder;
    int r = emit(ctx, item); free(item); return r;
}

/* ---- Desktop ---- */
static void ns_desktop_path(char out[FM_PATH]) { profile_child(out, FM_PATH, "Desktop"); }  /* l10n-ignore */
static const char *ns_computer_label(const struct files_app *a) { return a->system_labels[0][0] ? a->system_labels[0] : _("My Computer"); }
static int ns_desktop_claims(void *ctx, const char *path, int *augment)
{
    (void)ctx; char desktop[FM_PATH]; ns_desktop_path(desktop);
    if (!fm_same_path(path, desktop)) return 0;
    *augment = 1; return 1;
}
static int ns_desktop_list(void *ctx, const char *path, const struct fm_vfs *fs, fm_shell_emit emit, void *out)
{
    (void)path; (void)fs; struct files_app *a = ctx;
    int r=0;
    if(!a->system_icon_hidden[CFG_ICON_COMPUTER])
        r=ns_item(emit,out,ns_computer_label(a),FM_COMPUTER,NULL,NULL,"place:computer",_("System Folder"),"",0,1);
    char documents[161];
    if(!r && !a->system_icon_hidden[CFG_ICON_DOCUMENTS])
        r=ns_item(emit,out,a->system_labels[1][0] ? a->system_labels[1] : _("My Documents"),profile_documents(documents),NULL,NULL,
            cfg_system_icon(CFG_ICON_DOCUMENTS,a->system_icon_picture[CFG_ICON_DOCUMENTS],0),_("System Folder"),"",1,1);
    if(!r && !a->system_icon_hidden[CFG_ICON_NETWORK])
        r=ns_item(emit,out,_("Network Neighborhood"),FM_NETWORK,NULL,NULL,
            cfg_system_icon(CFG_ICON_NETWORK,a->system_icon_picture[CFG_ICON_NETWORK],0),_("System Folder"),"",2,1);
    if(!r && !a->system_icon_hidden[CFG_ICON_BIN])
        r=ns_item(emit,out,_("Recycle Bin"),FM_RECYCLE,NULL,NULL,
            cfg_system_icon(CFG_ICON_BIN,a->system_icon_picture[CFG_ICON_BIN],0),_("System Folder"),"",3,1);
    if(!r && !a->system_icon_hidden[CFG_ICON_PICTURES]) {
        char pictures[FM_PATH]; struct fm_meta meta;
        profile_pictures(pictures,sizeof(pictures),profile_documents(documents));
        if(!fs->stat_path(fs->ctx,pictures,&meta) && meta.type==FM_DIR)
            r=ns_item(emit,out,_("Pictures"),pictures,NULL,NULL,
                cfg_system_icon(CFG_ICON_PICTURES,a->system_icon_picture[CFG_ICON_PICTURES],0),_("System Folder"),"",4,1);
    }
    return r;
}
/* Explorer's hierarchy: My Computer, Network Neighborhood and the Recycle
 * Bin sit on the Desktop; Up from them shows the Desktop. */
static int ns_desktop_parent(void *ctx, const char *path, char out[FM_PATH])
{
    (void)ctx; char desktop[FM_PATH]; ns_desktop_path(desktop);
    if (fm_same_path(path, desktop)) return 1;
    if (!path[0] || !strcmp(path, FM_NETWORK) || fm_is_recycle(path)) { strcpy(out, desktop); return 0; }
    return -ENOENT;
}

/* ---- Control Panel ---- */
static int ns_control_claims(void *ctx, const char *path, int *augment)
{ (void)ctx; *augment = 0; return !strcmp(path, FM_CONTROL); }
static int ns_control_list(void *ctx, const char *path, const struct fm_vfs *fs, fm_shell_emit emit, void *out)
{
    (void)ctx; (void)path; (void)fs; int r = 0;
    for (unsigned k = 0; !r && k < CP_APPLETS; k++) {
        /* fx-cpia: Printers already has its shell-folder junction below. */
        if(cp_applets[k].page==CP_PRINTERS_PAGE) continue;
        char argument[64]; snprintf(argument, sizeof(argument), "--panel=%s", cp_applets[k].name);
        const char *category = cp_applets[k].category < CP_CATEGORIES ? D_("desktop", cp_categories[cp_applets[k].category].label) : "";
        r = ns_item(emit, out, D_("desktop", cp_applets[k].label), NULL, "/Programs/control", argument, cp_applets[k].icon, _("Control Panel applet"), category, 1, 0);
    }
    /* Windows 98 Control Panel also holds the Printers folder. */
    if (!r) r = ns_item(emit, out, _("Printers"), FM_PRINTERS, NULL, NULL, "printer", _("System Folder"), _("Add, remove and configure printers"), 1, 0);
    return r;
}

/* ---- Printers ---- */
static int ns_printers_claims(void *ctx, const char *path, int *augment)
{ (void)ctx; *augment = 0; return !strcmp(path, FM_PRINTERS); }
/* The spooler's machine configuration (CP_ROOT/printers, libprint print.c);
 * an absent file is the spooler's default single text printer. */
/* One stored side (print.h struct cp_config_file) through the file layer: 0, -ENOENT when absent, or -EINVAL. */
static int ns_printer_side(const struct fm_vfs *fs, const char *path, struct cp_config_file *f)
{
    int fd = fs->open(fs->ctx, path, 0);
    if (fd < 0) return fd;
    unsigned n = 0; int r = 0;
    while (!r && n < sizeof(*f)) { int got = fs->read(fs->ctx, fd, (char *)f + n, (unsigned)sizeof(*f) - n); if (got < 0) r = got; else if (!got) break; else n += (unsigned)got; }
    int closed = fs->close(fs->ctx, fd);
    if (!r) r = closed;
    if (!r && n != sizeof(*f)) r = -EINVAL;
    for (unsigned i = 0; !r && i < CP_MACHINE_PRINTERS; i++)
        if (f->printers[i].present && (!memchr(f->printers[i].name, 0, sizeof(f->printers[i].name)) || !f->printers[i].name[0] ||
            strchr(f->printers[i].name, '/') || !memchr(f->printers[i].port, 0, sizeof(f->printers[i].port)))) r = -EINVAL;
    return r;
}
/* The merged printer list the native queue's readers get: the machine list, then this user's connections (fx-pointprint
 * continuation 19). A machine list without printers is a real state (every printer deleted), not an error. */
static int ns_printer_config(const struct fm_vfs *fs, struct cp_config *c)
{
    /* the two stored sides are about 3 KiB each: on the heap, the 4 KiB frame limit of the native build applies */
    struct cp_config_file *sides = calloc(2, sizeof(*sides));
    if (!sides) return -ENOMEM;
    struct cp_config_file *machine = &sides[0], *user = &sides[1];
    char path[CP_PATH + 16]; snprintf(path, sizeof(path), "%s/printers", CP_ROOT);
    int r = ns_printer_side(fs, path, machine);
    if (r == -ENOENT) {
        memset(machine, 0, sizeof(*machine)); machine->magic = CP_CONFIG_MAGIC; machine->version = 1; machine->printers[0].present = 1;
        strcpy(machine->printers[0].name, "Generic / Text Only"); strcpy(machine->printers[0].port, "/Documents/print.prn");  /* l10n-ignore: spooler default */
        r = 0;
    } else if (!r && (machine->magic != CP_CONFIG_MAGIC || machine->version != 1 || machine->default_printer >= CP_MACHINE_PRINTERS)) r = -EINVAL;
    if (!r) {
        char queue[CP_PATH]; const struct cp_config_file *with = NULL;
        if (cp_user_queue(getenv("USERPROFILE"), queue, sizeof(queue)) && snprintf(path, sizeof(path), "%s/connections", queue) < (int)sizeof(path)) {
            int e = ns_printer_side(fs, path, user);
            if (!e && user->magic == CP_USER_MAGIC && user->version == 1) with = user;
            else if (e && e != -ENOENT) r = e;
            else if (!e) r = -EINVAL;
        }
        if (!r) cp_view_merge(c, machine, with);
    }
    free(sides);
    return r;
}
static int ns_printers_list(void *ctx, const char *path, const struct fm_vfs *fs, fm_shell_emit emit, void *out)
{
    (void)ctx; (void)path;
    int r = ns_item(emit, out, _("Add Printer"), NULL, "/Programs/printers", "--add", "printer", _("Printer wizard"), _("Installs a local or network printer"), 0, 0);
    struct cp_config *c = calloc(1, sizeof(*c));
    if (!c) return -ENOMEM;
    if (!r) r = ns_printer_config(fs, c);
    for (unsigned i = 0; !r && i < CP_PRINTERS; i++) {
        if (!c->printers[i].present) continue;
        char argument[24], comment[128]; snprintf(argument, sizeof(argument), "--queue=%u", i);
        snprintf(comment, sizeof(comment), "%s%s", c->printers[i].port, i == c->default_printer ? _(" (Default)") : "");
        r = ns_item(emit, out, c->printers[i].name, NULL, "/Programs/printers", argument, "printer", _("Printer"), comment, 1, 0);
    }
    free(c); return r;
}
static int ns_printers_parent(void *ctx, const char *path, char out[FM_PATH])
{ (void)ctx; (void)path; (void)out; return -ENOENT; }

/* ---- Network Neighborhood ---- */
static int ns_server(const char *path) { return path[0] == '/' && path[1] == '/' && path[2] && path[2] != '/' && !strchr(path + 2, '/'); }
static int ns_network_claims(void *ctx, const char *path, int *augment)
{
    (void)ctx; *augment = 0;
    return !strcmp(path, FM_NETWORK) || !strcmp(path, FM_ENTIRE_NETWORK) || fm_beneath(path, FM_ENTIRE_NETWORK) || ns_server(path);
}
static int ns_view_read(struct files_app *a, struct ns_browser *view)
{
    if (a->network_view) return a->network_view(a, view);
    char path[NS_PATH]; ns_view_path(getenv("USERPROFILE"), path);
    struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
    if (ns_view_load(path, view, (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u)) memset(view, 0, sizeof(*view));
    return 0;
}
struct ns_shares { fm_shell_emit emit; void *out; const char *server; };
/* Disk shares are folders; printer queues start the printer wizard, as
 * Windows 98 offers to install a network printer opened from its server.
 * Hidden administrative shares (NAME$) stay out of browse views. */
static int ns_share_emit(const char *name, const struct fm_meta *meta, void *v)
{
    struct ns_shares *s = v; size_t n = strlen(name);
    if (!n || name[n - 1] == '$' || strchr(name, '/')) return 0;
    char target[FM_PATH];
    if (snprintf(target, sizeof(target), "%s/%s", s->server, name) >= (int)sizeof(target)) return 0;
    if (meta->type == FM_DIR) return ns_item(s->emit, s->out, name, target, NULL, NULL, "place:remote", _("Network share"), "", 1, 1);
    struct fm_shell_item *item=calloc(1,sizeof(*item)); if (!item) return -ENOMEM;
    snprintf(item->name,sizeof(item->name),"%s",name); strcpy(item->program,"/Programs/printers");
    strcpy(item->argument[0],"--add");
    int length=snprintf(item->argument[1],sizeof(item->argument[1]),"--network=%s",target);
    strcpy(item->icon,"printer"); snprintf(item->type,sizeof(item->type),"%s",_("Network printer")); item->rank=1;
    int e=length<0 || (size_t)length>=sizeof(item->argument[1]) ? -ENAMETOOLONG : s->emit(s->out,item);
    free(item); return e;
}
static int ns_network_list(void *ctx, const char *path, const struct fm_vfs *fs, fm_shell_emit emit, void *out)
{
    struct files_app *a = ctx; int r = 0;
    if (ns_server(path)) {
        /* A server's shares: the SMB client's NetShareEnum (RAP) through the VFS. */
        struct ns_shares shares = {emit, out, path};
        return fs->list(fs->ctx, path, FM_LIST_NAMES_ONLY, ns_share_emit, &shares);
    }
    struct ns_browser *view = calloc(1, sizeof(*view));
    if (!view) return -ENOMEM;
    r = ns_view_read(a, view);
    const char *workgroup = view->selected[0] ? view->selected : "";
    if (!r && !strcmp(path, FM_NETWORK)) {
        r = ns_item(emit, out, _("Entire Network"), FM_ENTIRE_NETWORK, NULL, NULL, "place:network", _("Network"), "", 0, 1);
        for (unsigned i = 0; !r && i < NS_PEERS; i++) {
            const struct ns_peer *p = &view->peers[i]; char target[FM_PATH];
            if (!p->name[0] || (p->group[0] && workgroup[0] && strcasecmp(p->group, workgroup))) continue;
            snprintf(target, sizeof(target), "//%s", p->name);
            r = ns_item(emit, out, p->name, target, NULL, NULL, "place:server", _("Computer"), p->comment, 1, 1);
        }
    } else if (!r && !strcmp(path, FM_ENTIRE_NETWORK)) {
        for (unsigned i = 0; !r && i < NS_PEERS; i++) {
            const struct ns_peer *g = &view->groups[i]; char target[FM_PATH];
            if (!g->name[0] || snprintf(target, sizeof(target), "%s/%s", FM_ENTIRE_NETWORK, g->name) >= (int)sizeof(target)) continue;
            r = ns_item(emit, out, g->name, target, NULL, NULL, "place:network", _("Workgroup"), g->comment, 1, 1);
        }
        if (!r && workgroup[0]) {
            char target[FM_PATH]; snprintf(target, sizeof(target), "%s/%s", FM_ENTIRE_NETWORK, workgroup);
            r = ns_item(emit, out, workgroup, target, NULL, NULL, "place:network", _("Workgroup"), "", 1, 1);
        }
    } else if (!r) {
        const char *group = fm_basename(path);
        for (unsigned i = 0; !r && i < NS_PEERS; i++) {
            const struct ns_peer *p = &view->peers[i]; char target[FM_PATH];
            const char *member = p->group[0] ? p->group : workgroup;
            if (!p->name[0] || strcasecmp(member, group)) continue;
            snprintf(target, sizeof(target), "//%s", p->name);
            r = ns_item(emit, out, p->name, target, NULL, NULL, "place:server", _("Computer"), p->comment, 1, 1);
        }
    }
    free(view); return r;
}
static int ns_network_parent(void *ctx, const char *path, char out[FM_PATH])
{
    (void)ctx;
    if (ns_server(path) || !strcmp(path, FM_ENTIRE_NETWORK)) { strcpy(out, FM_NETWORK); return 0; }
    if (fm_beneath(path, FM_ENTIRE_NETWORK)) { strcpy(out, FM_ENTIRE_NETWORK); return 0; }
    return -ENOENT;
}

/* Whether a location is a shell view without a file system destination:
 * Computer and the namespace folders refuse New, Paste and drops. */
static int shell_view(const char *path) { return !path[0] || fm_is_namespace(path); }
static int at_desktop(const char *path) { char desktop[FM_PATH]; ns_desktop_path(desktop); return fm_same_path(path, desktop); }
static void namespaces_install(struct files_app *a)
{
    struct fm_model *m = &a->model;
    m->namespaces[0] = (struct fm_namespace){a, ns_desktop_claims, ns_desktop_list, ns_desktop_parent};
    m->namespaces[1] = (struct fm_namespace){a, ns_control_claims, ns_control_list, NULL};
    m->namespaces[2] = (struct fm_namespace){a, ns_printers_claims, ns_printers_list, ns_printers_parent};
    m->namespaces[3] = (struct fm_namespace){a, ns_network_claims, ns_network_list, ns_network_parent};
    m->namespaces[4] = (struct fm_namespace){a, ns_zip_claims, ns_zip_list, ns_zip_parent};
    m->namespace_count = 5;
}
/* A scan copies the providers with its own snapshot as their context. */
static void namespaces_copy(struct files_app *to, const struct files_app *from)
{
    to->zip_list=from->zip_list; to->zip_list_ex=from->zip_list_ex; to->zip_open_member=from->zip_open_member; to->zip_stage=from->zip_stage; to->zip_update=from->zip_update;
    to->model.namespace_count = from->model.namespace_count;
    for (unsigned i = 0; i < from->model.namespace_count; i++) { to->model.namespaces[i] = from->model.namespaces[i]; to->model.namespaces[i].ctx = to; }
    to->network_view = from->network_view;
}
