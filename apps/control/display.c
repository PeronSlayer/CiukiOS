/* SPDX-License-Identifier: MIT
 * Display mode selection and confirmation; all I/O belongs to cp_host.
 * The desktop owns mode switching. f1-23 owns the framebuffer relayout. */
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"
#include "control.h"
#include "../desktop/profile.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include "l10n.h"

#define SECOND 1000000000ull
#define CONFIRM_TIME (15 * SECOND)

const char *cp_adapter_name(uint16_t vendor, uint16_t device, char *out, size_t size)
{
    snprintf(out, size, _("Unknown adapter (%04x:%04x)"), (unsigned)vendor, (unsigned)device);
    return out;
}

void cp_settings_message(struct ciuki_message *m, uint32_t serial, unsigned request, int value, int flag)
{
    desk_message(m, DESK_SETTINGS, 24);
    m->data[0] = DESK_SHELL_VERSION;
    desk_put32(m->data + 4, serial); desk_put32(m->data + 8, request);
    if(request==DESK_SETTINGS_MASTER) {
        desk_put32(m->data+12,(uint32_t)value);desk_put32(m->data+16,(uint32_t)value);
        desk_put32(m->data+20,(uint32_t)(flag!=0));
    } else if(request==DESK_SETTINGS_DISPLAY || request==DESK_SETTINGS_DISPLAY_PREVIEW || request==DESK_SETTINGS_SOUND_TEST || request==DESK_SETTINGS_SAVER_PREVIEW) {
        desk_put32(m->data+12,(uint32_t)value);
        if(request==DESK_SETTINGS_DISPLAY || request==DESK_SETTINGS_DISPLAY_PREVIEW)desk_put32(m->data+16,(uint32_t)flag);
    }
}

/* Reuse the shell launch protocol, with a bounded list of settings targets. */
int cp_applet_message(struct ciuki_message *m,uint32_t serial,int page)
{
    const char *target="control",*arg=NULL;
    if(page==CP_PRINTERS_PAGE) { target="printers";arg=""; }
    else if(page==CP_UPDATE) { target="update";arg=""; }   /* fx-updatedist */
    else if(page==CP_DISPLAY) arg="--panel=display";
    else if(page==CP_POWER) arg="--panel=power";
    else if(page==CP_DESKTOP_THEMES) arg="--panel=themes";
    else if(page==CP_VISUAL_EFFECTS) arg="--panel=effects";
    else if(page==CP_DESKTOP_WEB) arg="--panel=desktop-web";
    if (!arg) return -EINVAL;
    unsigned t=(unsigned)strlen(target),n=(unsigned)strlen(arg);
    desk_message(m,DESK_LAUNCH,16+t+n);m->data[0]=DESK_SHELL_VERSION;m->data[2]=DESK_RESIZE_MINOR;
    desk_put32(m->data+4,serial);desk_put32(m->data+8,t);memcpy(m->data+12,target,t);
    desk_put32(m->data+12+t,n);memcpy(m->data+16+t,arg,n);
    return 0;
}

static void label(struct cp_app *a, int id, const char *s)
{ struct du_widget *w=du_get(a->ui,id); if (w && strcmp(w->text,s)) { du_set_text(w,s); du_invalidate(a->ui,w->box); } }
static int eligible(const struct ciuki_display_mode *m)
{
    return m->id && m->linear && m->width >= 640 && m->width <= 2048 && m->height >= 480 && m->height <= 2048 &&
           (m->bpp == 8 || m->bpp == 16 || m->bpp == 24 || m->bpp == 32) && m->pitch >= (uint32_t)m->width * (m->bpp / 8);
}
static uint16_t active_mode(const struct cp_app *a)
{
    if (!a->display_ok) return 0;
    for (unsigned i = 0; i < a->display.mode_count; i++) {
        const struct ciuki_display_mode *m = &a->display.modes[i];
        if (eligible(m) && m->current && m->width == a->display.width && m->height == a->display.height && m->bpp == a->display.bpp)
            return m->id;
    }
    return 0;
}
uint16_t cp_display_selected_mode(const struct cp_app *a)
{
    if (!a->display_ok || a->area >= a->area_count || a->depth >= a->depth_count) return 0;
    uint16_t id = 0;
    for (unsigned i = 0; i < a->display.mode_count; i++) {
        const struct ciuki_display_mode *m = &a->display.modes[i];
        if (eligible(m) && m->width == a->area_w[a->area] && m->height == a->area_h[a->area] && m->bpp == a->depths[a->depth]) {
            if (m->current) return m->id;
            if (!id) id = m->id;
        }
    }
    return id;
}
int cp_display_rate_valid(struct cp_app *a, uint16_t mode, uint32_t rate)
{
    if (!rate) return 1; /* Firmware default needs no explicit timing. */
    struct ciuki_display_refresh r={.version=CIUKI_MONITOR_VERSION,.size=sizeof(r),.mode_id=mode};
    if (!mode || !a->host.refresh_rates || a->host.refresh_rates(a->host.ctx,&r) ||
        r.version!=CIUKI_MONITOR_VERSION || r.size!=sizeof(r) || r.mode_id!=mode || r.supported_count>16) return 0;
    for (unsigned i=0;i<r.supported_count;i++) if (r.rates_millihz[i]==rate) return 1;
    return 0;
}
static void selection_changed(struct cp_app *a)
{
    uint16_t mode=cp_display_selected_mode(a);
    /* The active mode/request pair stays valid without a new query, so a
     * transient capability-query failure cannot drop the current rate. */
    if (!(mode && mode==active_mode(a) && a->cfg.display_refresh==a->host.active_refresh_request) &&
        !cp_display_rate_valid(a,mode,a->cfg.display_refresh)) {
        a->cfg.display_refresh=0;a->display_dirty=1;
    }
    cp_display_sync(a);
}
static void depths_build(struct cp_app *a, unsigned preferred)
{
    static const char *const labels[] = {N_("8-bit Indexed Color"), N_("16-bit High Color"), N_("24-bit True Color"), N_("32-bit True Color")};
    static const uint16_t bits[] = {8, 16, 24, 32};
    a->depth_count = 0; a->depth = 0;
    if (a->area >= a->area_count) return;
    for (unsigned k = 0; k < 4; k++) for (unsigned i = 0; i < a->display.mode_count; i++) {
        const struct ciuki_display_mode *m = &a->display.modes[i];
        if (!eligible(m) || m->width != a->area_w[a->area] || m->height != a->area_h[a->area] || m->bpp != bits[k]) continue;
        unsigned n = a->depth_count++;
        a->depths[n] = bits[k]; a->depth_items[n] = (struct du_item){0}; a->depth_items[n].text[0] = _(labels[k]);
        if (bits[k] == preferred) a->depth = n;
        break;
    }
}
static void info_lines(struct cp_app *a)
{
    char fallback[64];
    memset(a->adapter_lines, 0, sizeof(a->adapter_lines));
    if (!a->display_ok) {
        strcpy(a->adapter_lines[0], _("Display information is unavailable."));
        label(a, CP_SUMMARY, _("Display information unavailable"));
    } else {
        const struct ciuki_display_info *d = &a->display;
        snprintf(a->adapter_lines[0], 160, _("Screen: %u x %u, %u-bit color"), d->width, d->height, d->bpp);
        snprintf(a->adapter_lines[1], 160, _("Pitch: %u bytes per scanline"), d->pitch);
        char vram[32]; ciuki_format_size(vram, sizeof(vram), d->vram_bytes);
        snprintf(a->adapter_lines[2], 160, _("VBE: %x.%02x   Video memory: %s"), (unsigned)(d->vbe_version >> 8),
                 (unsigned)(d->vbe_version & 255), vram);
        snprintf(a->adapter_lines[4],160,_("Adapter: %s"),a->adapter_name);
        snprintf(a->adapter_lines[5], 160, _("PCI: %04x:%04x"), d->pci_vendor, d->pci_device);
        snprintf(a->adapter_lines[6], 160, _("VBE OEM: %s"), d->oem[0] ? d->oem : _("Unavailable"));
        snprintf(a->adapter_lines[7], 160, _("VBE vendor: %s"), d->vendor[0] ? d->vendor : _("Unavailable"));
        snprintf(a->adapter_lines[8], 160, _("VBE product: %s"), d->product[0] ? d->product : _("Unavailable"));
        snprintf(fallback, sizeof(fallback), _("Display %u x %u, %u-bit color"), d->width, d->height, d->bpp);
        label(a, CP_SUMMARY, fallback);
    }
    snprintf(a->adapter_lines[9],sizeof(a->adapter_lines[9]),"%s",a->monitor_line);
}
/* Kernel reasons are diagnostics, never UI text. Keep unknown reasons in the
 * existing logs and describe their failure class without exposing tokens. */
static const char *acceleration_reason(const char *reason, int quarantined)
{
    if (!strcmp(reason,"attempt_retained") || !strcmp(reason,"attempt_blocked"))
        return _("the previous startup test did not finish");
    if (!strcmp(reason,"performance_setting")) return _("disabled in Performance settings");
    if (!strcmp(reason,"hardware_profile")) return _("disabled in this hardware profile");
    if (!strcmp(reason,"safe_mode")) return _("CiukiOS is running in Safe Mode");
    if (!strcmp(reason,"startup_choice") || !strcmp(reason,"boot_disabled")) return _("disabled at startup");
    if (!strcmp(reason,"pending")) return _("the startup test has not completed");
    if (!strcmp(reason,"cursor_only")) return _("the hardware draws only the pointer");
    if (!strcmp(reason,"no_driver") || !strcmp(reason,"unsupported")) return _("no compatible hardware driver");
    if (!strcmp(reason,"config_unqualified")) return _("this configuration has not passed the hardware test");
    if (quarantined) return _("the driver stopped after a hardware error");
    return _("the driver could not enable hardware acceleration");
}
void cp_engine_refresh(struct cp_app *a)
{
    struct ciuki_display_engine_info engine={0};
    int available=a->host.engine_info && !a->host.engine_info(a->host.ctx,&engine) &&
        engine.version==CIUKI_DISPLAY_ENGINE_VERSION && engine.size==sizeof(engine);
    if (!available) memset(&engine,0,sizeof(engine));
    a->devices.version=CIUKI_DEVICES_VERSION; a->devices.size=sizeof(a->devices);
    unsigned sub_vendor=0, sub_device=0;   /* fx-areafix2: the adapter's subsystem, for its subsystem name */
    if (a->host.devices && !a->host.devices(a->host.ctx,&a->devices) && cp_snapshot_valid(&a->devices)) {
        for (unsigned i=0;i<a->devices.count;i++) {
            const struct ciuki_device_record *r=&a->devices.devices[i];
            if (r->bus_type==CIUKI_BUS_PCI && r->vendor==a->display.pci_vendor && r->device==a->display.pci_device && a->display.pci_vendor) {
                sub_vendor=r->sub_vendor; sub_device=r->sub_device; break;
            }
        }
        for (unsigned i=0;i<a->devices.count;i++) {
            const struct ciuki_device_record *record=&a->devices.devices[i];
            if (record->id!=CIUKI_DEVICE_ACCELERATOR_ID) continue;
            snprintf(engine.display_name,sizeof(engine.display_name),"%.*s",(int)sizeof(record->driver_display_name),record->driver_display_name);
            snprintf(engine.driver_id,sizeof(engine.driver_id),"%.*s",(int)sizeof(record->driver),record->driver);
            snprintf(engine.reason,sizeof(engine.reason),"%.*s",(int)sizeof(record->reason),record->reason);
            engine.ready=record->accel_ready; engine.native_used=record->native_used;
            engine.quarantined=record->state==CIUKI_DEVICE_QUARANTINED;
            available=1; break;
        }
    }
    engine.driver_id[sizeof(engine.driver_id)-1]=0;
    engine.display_name[sizeof(engine.display_name)-1]=0;
    engine.reason[sizeof(engine.reason)-1]=0;
    a->engine_bound=available && engine.driver_id[0] && strcmp(engine.driver_id,"swdib");
    a->retry_available=a->engine_bound && (!engine.ready || engine.quarantined || !strcmp(engine.reason,"attempt_retained")) && a->host.accel_retry;
    snprintf(a->chip_name,sizeof(a->chip_name),"%s",a->engine_bound ?
        (engine.display_name[0] ? engine.display_name : engine.driver_id) : _("Not reported"));
    snprintf(a->driver_name,sizeof(a->driver_name),"%s",a->engine_bound ? engine.driver_id : _("Software renderer"));
    if (available && engine.ready && !engine.quarantined)
        snprintf(a->engine_line,sizeof(a->engine_line),_("2D acceleration: enabled"));
    else if (available)
        snprintf(a->engine_line,sizeof(a->engine_line),_("2D acceleration: disabled: %s"),
            acceleration_reason(a->engine_bound ? engine.reason : "no_driver",engine.quarantined));
    else {
        struct ciuki_accel_info legacy={0};
        if (!a->host.engine || a->host.engine(a->host.ctx,&legacy))
            snprintf(a->engine_line,sizeof(a->engine_line),_("2D acceleration: status unavailable"));
        else snprintf(a->engine_line,sizeof(a->engine_line),"%s",legacy.quarantined ?
            _("2D acceleration: disabled after a hardware error") : legacy.capabilities ?
            _("2D acceleration: enabled") : _("2D acceleration: disabled: no compatible hardware driver"));
    }
    char resolved[128]={0};
    cp_adapter_name(a->display.pci_vendor,a->display.pci_device,resolved,sizeof(resolved));
    if (a->engine_bound) snprintf(resolved,sizeof(resolved),"%s",a->chip_name);
    else if (a->display.product[0]) snprintf(resolved,sizeof(resolved),"%s",a->display.product);
    {
        char name[128]={0};
        if (!cp_pci_name(a,a->display.pci_vendor,a->display.pci_device,sub_vendor,sub_device,name,sizeof(name)))
            snprintf(resolved,sizeof(resolved),"%s",name);
    }
    snprintf(a->adapter_name,sizeof(a->adapter_name),"%s",resolved);
    snprintf(a->display_line,sizeof(a->display_line),_("Display: %s on %s"),a->monitor_name,a->adapter_name);
    struct ciuki_r3d_caps caps={0};
    int e=a->host.render3d_info ? a->host.render3d_info(a->host.ctx,a->display.width,a->display.height,a->display.bpp,&caps) : -ENOSYS;
    snprintf(a->render3d_line,sizeof(a->render3d_line),"%s",e || caps.version!=CIUKI_R3D_VERSION ?
        _("3D / OpenGL: hardware status unavailable") : caps.features ?
        _("3D / OpenGL: hardware acceleration available") :
        _("3D / OpenGL: software rendering; hardware has not passed qualification"));
    if (engine.ready && !strcmp(engine.reason,"attempt_retained"))
        snprintf(a->render3d_line,sizeof(a->render3d_line),_("3D / OpenGL: software rendering: %s"),
            acceleration_reason(engine.reason,0));
    char card[160],driver[96];
    snprintf(card,sizeof(card),_("Adapter: %s"),a->adapter_name);
    snprintf(driver,sizeof(driver),_("Driver: %s"),a->driver_name);
    label(a,972,card);
    label(a,CP_SETTINGS_DRIVER,driver);
    label(a,CP_SETTINGS_MONITOR,a->monitor_line);
    label(a,CP_SETTINGS_REFRESH,a->refresh_line);
    label(a,CP_SETTINGS_2D,a->engine_line);
    label(a,CP_SETTINGS_3D,a->render3d_line);
    if (du_dialog_id(a->ui)==4134) {
        struct du_dialog *d=&a->ui->dialog;
        du_set_text(&d->items[23],a->engine_line);
        du_set_text(&d->items[24],a->render3d_line);
        d->items[30].disabled=!a->retry_available;
        du_invalidate(a->ui,d->box);
    }
}
int cp_display_refresh(struct cp_app *a)
{
    uint32_t shown_w=a->display.width, shown_h=a->display.height;
    struct ciuki_display_info d = {.version = CIUKI_DISPLAY_VERSION, .size = sizeof(d)};
    a->display_ok = a->host.display && !a->host.display(a->host.ctx, &d) &&
        d.version == CIUKI_DISPLAY_VERSION && d.size == sizeof(d) && d.mode_count <= CIUKI_DISPLAY_MAX_MODES;
    a->host.monitor_info=(struct ciuki_monitor_info){.version=CIUKI_MONITOR_VERSION,.size=sizeof(a->host.monitor_info)};
    if (!a->host.monitor || a->host.monitor(a->host.ctx,&a->host.monitor_info) ||
        a->host.monitor_info.version!=CIUKI_MONITOR_VERSION || a->host.monitor_info.size!=sizeof(a->host.monitor_info))
        memset(&a->host.monitor_info,0,sizeof(a->host.monitor_info));
    a->host.monitor_info.name[31]=0; a->host.monitor_info.manufacturer[3]=0;
    a->area_count = a->depth_count = a->area = a->depth = 0;
    if (a->display_ok) {
        d.oem[63] = d.vendor[63] = d.product[63] = 0;
        a->display = d;
        a->host.screen_w = d.width; a->host.screen_h = d.height;
        for (unsigned i = 0; i < d.mode_count; i++) {
            const struct ciuki_display_mode *m = &d.modes[i];
            if (!eligible(m)) continue;
            unsigned k = 0;
            while (k < a->area_count && (a->area_w[k] < m->width || (a->area_w[k] == m->width && a->area_h[k] < m->height))) k++;
            if (k < a->area_count && a->area_w[k] == m->width && a->area_h[k] == m->height) continue;
            for (unsigned j = a->area_count; j > k; j--) { a->area_w[j] = a->area_w[j-1]; a->area_h[j] = a->area_h[j-1]; }
            a->area_w[k] = m->width; a->area_h[k] = m->height; a->area_count++;
        }
        for (unsigned i = 0; i < a->area_count; i++) {
            snprintf(a->area_labels[i],32,"%u x %u%s",a->area_w[i],a->area_h[i],
                a->area_w[i]==a->host.monitor_info.native_width && a->area_h[i]==a->host.monitor_info.native_height ? _(" (native)") : "");
            a->area_items[i] = (struct du_item){0}; a->area_items[i].text[0] = a->area_labels[i];
            if (a->area_w[i] == d.width && a->area_h[i] == d.height) a->area = i;
        }
        depths_build(a, d.bpp); a->preview_valid = 0;
    } else memset(&a->display, 0, sizeof(a->display));
    a->host.refresh_info=(struct ciuki_display_refresh){.version=CIUKI_MONITOR_VERSION,.size=sizeof(a->host.refresh_info)};
    for(unsigned i=0;i<d.mode_count && i<CIUKI_DISPLAY_MAX_MODES;i++) if(d.modes[i].current) a->host.refresh_info.mode_id=d.modes[i].id;
    if (!a->host.refresh_rates || a->host.refresh_rates(a->host.ctx,&a->host.refresh_info) ||
        a->host.refresh_info.version!=CIUKI_MONITOR_VERSION || a->host.refresh_info.size!=sizeof(a->host.refresh_info) ||
        a->host.refresh_info.supported_count>16)
        a->host.refresh_info=(struct ciuki_display_refresh){.version=CIUKI_MONITOR_VERSION,.size=sizeof(a->host.refresh_info)};
    a->host.active_refresh_request=a->host.refresh_info.current_millihz;
    if(a->host.refresh_request) {
        struct ciuki_display_refresh request=a->host.refresh_info;
        if(a->host.refresh_request(a->host.ctx,&request))a->display_ok=0;
        else a->host.active_refresh_request=request.current_millihz;
    }
    const struct ciuki_monitor_info *m=&a->host.monitor_info;
    if (m->flags&CIUKI_MONITOR_EDID_VALID)
        snprintf(a->monitor_name,sizeof(a->monitor_name),"%s",m->name[0] ? m->name :
            m->manufacturer[0] ? m->manufacturer : _("Plug and Play Monitor"));
    else if ((m->flags&CIUKI_MONITOR_PANEL) && m->native_width && m->native_height)
        snprintf(a->monitor_name,sizeof(a->monitor_name),_("LCD panel %u x %u"),m->native_width,m->native_height);
    else snprintf(a->monitor_name,sizeof(a->monitor_name),_("Monitor not detected"));
    snprintf(a->monitor_line,sizeof(a->monitor_line),_("Monitor: %s"),a->monitor_name);
    uint32_t hz=a->host.refresh_info.current_millihz;
    if (hz) snprintf(a->refresh_line,sizeof(a->refresh_line),_("Refresh rate: %u.%03u Hz"),hz/1000,hz%1000);
    else snprintf(a->refresh_line,sizeof(a->refresh_line),_("Refresh rate: firmware default (not reported)"));
    cp_engine_refresh(a);
    info_lines(a);
    snprintf(a->adapter_lines[4],sizeof(a->adapter_lines[4]),_("Adapter: %s"),a->adapter_name);
    snprintf(a->adapter_lines[9],sizeof(a->adapter_lines[9]),"%s",a->monitor_line);
    /* The preview is painted by the page, not by a widget: a new aspect (another
     * mode, or no display information) must repaint it, or a partial render keeps
     * the old bezel. */
    if (a->ui && a->page==CP_DISPLAY && a->display_tab==CP_SCREEN_SETTINGS &&
        (shown_w!=a->display.width || shown_h!=a->display.height)) du_invalidate(a->ui,CP_MONITOR_BOX);
    cp_display_sync(a);
    return a->display_ok ? 0 : -1;
}
void cp_display_sync(struct cp_app *a)
{
    const int ids[]={CP_AREA,CP_DEPTH,CP_APPLY,CP_OK,CP_DISPLAY_TABS_ID,CP_REFRESH,4133};
    struct { unsigned active,count; int disabled; } old[7];
    for (unsigned i=0;i<7;i++) { struct du_widget *v=du_get(a->ui,ids[i]); old[i].active=v?v->active:0; old[i].count=v?v->count:0; old[i].disabled=v?v->disabled:0; }
    struct du_widget *w=du_get(a->ui,CP_AREA);
    if (w) { w->count = a->area_count; w->active = a->area; w->value=(int)a->area; w->lo=0; w->hi=a->area_count ? (int)a->area_count-1 : 0; w->disabled = !a->area_count || a->mode_state; if(w->kind==DU_LISTVIEW) du_list_ensure(w, w->active); }
    w = du_get(a->ui, CP_DEPTH);
    if (w) { w->count = a->depth_count; w->active = a->depth; w->value=(int)a->depth; w->disabled = !a->depth_count || a->mode_state; if(w->kind==DU_LISTVIEW) du_list_ensure(w, w->active); }
    for (unsigned i = 0; i < a->area_count; i++) a->area_items[i].selected = i == a->area;
    for (unsigned i = 0; i < a->depth_count; i++) a->depth_items[i].selected = i == a->depth;
    w = du_get(a->ui, CP_APPLY);
    if (w) w->disabled = a->mode_state || a->display_write ||
        (!a->display_dirty && !a->board.dirty /* fx-voodoo12 round 3, fx-integfix6 */ &&
         (!active_mode(a) || !cp_display_selected_mode(a) || cp_display_selected_mode(a)==active_mode(a)));
    w=du_get(a->ui,CP_OK); if (w) w->disabled=a->mode_state || a->display_write;
    w=du_get(a->ui,CP_DISPLAY_TABS_ID); if (w) w->disabled=a->mode_state || a->display_write;
    w = du_get(a->ui, CP_REFRESH); if (w) w->disabled = a->mode_state != CP_MODE_IDLE;
    w = du_get(a->ui,4133); if(w) w->disabled=a->mode_state || a->display_write;
    for (unsigned i=0;i<7;i++) { struct du_widget *v=du_get(a->ui,ids[i]); if (v && (v->active!=old[i].active || v->count!=old[i].count || v->disabled!=old[i].disabled)) du_invalidate_widget(a->ui,v->id); }
    label(a, CP_MODE_NOTE, !a->display_ok ? _("Display information is unavailable.") : !active_mode(a) ?
        _("The current mode cannot be restored safely.") : _("Apply tests the new settings before saving."));
    label(a,973,a->area<a->area_count ? a->area_labels[a->area] : _("Unavailable"));
}
void cp_adapter_paint(struct cp_app *a, struct du_canvas *c)
{
    for (unsigned i = 0; i < 10; i++) du_text_fit(c, 24, 48 + (int)i * 26, c->width - 48, a->adapter_lines[i], DU_INK);
}
static int request(struct cp_app *a,uint16_t id,uint32_t rate)
{ return a->host.apply ? a->host.apply(a->host.ctx,DESK_SETTINGS_DISPLAY_PREVIEW,id,(int)rate) : -1; }
static int rate_matches(uint32_t actual,uint32_t wanted)
{ return !wanted ? !actual : actual && (actual>wanted ? actual-wanted : wanted-actual)<=wanted/100; }
static void finish(struct cp_app *a, const char *status)
{
    a->mode_state = CP_MODE_IDLE;
    a->mode_retry=0;
    du_timer_stop(a->ui, CP_MODE_TIMER);
    if (du_dialog_id(a->ui) == CP_CONFIRM) du_dialog_close(a->ui);
    cp_display_refresh(a); label(a, 3, status);
}
static void restore_failed(struct cp_app *a, const char *status)
{
    a->display_accept=0;
    a->cfg.display_refresh=a->previous_refresh;
    if (a->display_leaving) {
        a->display_preview=1; a->display_leaving=0;
        a->close_pending=a->navigation_pending=0;
    }
    finish(a,status);
}
void cp_display_cancel(struct cp_app *a)
{
    if (a->mode_state == CP_MODE_IDLE || a->mode_state == CP_MODE_REVERT) return;
    if (du_dialog_id(a->ui) == CP_CONFIRM) du_dialog_close(a->ui);
    a->mode_state = CP_MODE_REVERT; a->mode_deadline = a->ui->now + CONFIRM_TIME;
    a->mode_retry=0;
    a->display_accept=0;
    a->cfg.display_refresh=a->previous_refresh;
    if (request(a,a->previous_mode,a->previous_refresh)) { restore_failed(a, _("The previous mode could not be requested. Try Cancel again.")); return; }
    label(a, 3, _("Restoring the previous display mode...")); cp_display_sync(a);
}
static void countdown(struct cp_app *a)
{
    unsigned seconds = a->ui->now >= a->mode_deadline ? 0 : (unsigned)((a->mode_deadline - a->ui->now + SECOND - 1) / SECOND);
    snprintf(a->ui->dialog.text, sizeof(a->ui->dialog.text), P_("Keep these settings?\nReverting in %u second.", "Keep these settings?\nReverting in %u seconds.", seconds), seconds);
    du_invalidate(a->ui,a->ui->dialog.box);
}
void cp_display_result(struct cp_app *a, int result)
{
    if (result==-EBUSY && (a->mode_state==CP_MODE_WAIT || a->mode_state==CP_MODE_REVERT) && a->ui->now<a->mode_deadline) {
        a->mode_retry=1; a->mode_retry_ns=a->ui->now+SECOND;
        label(a,3,_("Display is finishing a frame; waiting to retry...")); return;
    }
    if (a->mode_state == CP_MODE_REVERT) {
        if (result || cp_display_refresh(a) || active_mode(a) != a->previous_mode || a->host.active_refresh_request!=a->previous_refresh || !rate_matches(a->host.refresh_info.current_millihz,a->previous_refresh))
            restore_failed(a, _("The previous display mode could not be restored. Try Cancel again."));
        else finish(a, _("The previous display mode was restored."));
        return;
    }
    if (a->mode_state != CP_MODE_WAIT) return;
    if (result) { a->display_accept=0; a->cfg.display_refresh=a->previous_refresh; finish(a, _("The desktop refused the display mode.")); return; }
    if (cp_display_refresh(a) || active_mode(a) != a->pending_mode || a->host.active_refresh_request!=a->pending_refresh || !rate_matches(a->host.refresh_info.current_millihz,a->pending_refresh)) { cp_display_cancel(a); return; }
    a->mode_state = CP_MODE_CONFIRM; a->mode_deadline = a->ui->now + CONFIRM_TIME;
    const char *const buttons[] = {C_("dialog:display confirm", "Keep"), C_("dialog:display confirm", "Revert")};
    du_message(a->ui, CP_CONFIRM, _("Display Settings"), _("Keep these settings?\nReverting in 15 seconds."), DU_DLG_ICON_QUESTION, buttons, 2, 1, 1);
    countdown(a); cp_display_sync(a);
}
void cp_display_saved(struct cp_app *a, int error)
{
    if (a->mode_state!=CP_MODE_SAVE) return;
    if (error) {
        a->display_accept=0;
        char text[256]; if (error<0) error=-error;
        if (error==EISDIR) snprintf(text,sizeof(text),_("Restoring the previous mode: %s: %s (%d)"),profile_settings(),ciuki_strerror(error),error);
        else snprintf(text,sizeof(text),_("Restoring the previous mode: %s (%d)"),ciuki_strerror(error),error);
        cp_display_cancel(a); label(a,3,text);
    } else {
        finish(a,_("Display settings saved."));
        if(cp_display_partial_report(a)) { cp_display_sync(a); return; }
        if (a->display_accept) cp_display_accept(a);
        if (!a->host.apply || a->host.apply(a->host.ctx,DESK_SETTINGS_RELOAD,0,0))
            label(a,3,_("Saved. Desktop reload could not be requested."));
    }
}
static int persist(struct cp_app *a)
{
    a->cfg.display_mode = a->pending_mode;a->cfg.display_refresh=a->pending_refresh;
    return cp_display_store(a);
}
int cp_display_event(struct cp_app *a, const struct du_event *e)
{
    if (e->type == DU_EV_TICK && e->id == CP_MODE_TIMER) {
        if (a->mode_state==CP_MODE_SAVE) return 1; /* Keep was confirmed; durable completion owns the reply. */
        if (a->mode_retry && a->ui->now>=a->mode_retry_ns && a->ui->now<a->mode_deadline) {
            a->mode_retry=0;
            if (request(a,a->mode_state==CP_MODE_REVERT ? a->previous_mode : a->pending_mode,a->mode_state==CP_MODE_REVERT ? a->previous_refresh : a->pending_refresh))
                restore_failed(a,_("The display retry could not be requested."));
            return 1;
        }
        if (a->mode_state && a->ui->now >= a->mode_deadline) {
            if (a->mode_state == CP_MODE_REVERT) restore_failed(a, _("No reply while restoring the display mode. Try Cancel again."));
            else cp_display_cancel(a);
        } else if (a->mode_state == CP_MODE_CONFIRM) countdown(a);
        return 1;
    }
    if (e->id == CP_CONFIRM && e->type == DU_EV_DIALOG) {
        if (a->mode_state != CP_MODE_CONFIRM) return 1;
        if (e->index || a->ui->now >= a->mode_deadline) { a->display_accept=0; cp_display_cancel(a); }
        else if (cp_display_refresh(a) || active_mode(a) != a->pending_mode || a->host.active_refresh_request!=a->pending_refresh || !rate_matches(a->host.refresh_info.current_millihz,a->pending_refresh) || persist(a)) {
            a->display_accept=0; cp_display_cancel(a); label(a, 3, _("Settings could not be saved; restoring the previous mode."));
        } else if (a->host.save_async) {
            a->mode_state=CP_MODE_SAVE;
            label(a,3,_("Saving display settings...")); cp_display_sync(a);
        } else {
            finish(a, _("Display settings saved."));
            if (a->display_accept) cp_display_accept(a);
            if (!a->host.apply || a->host.apply(a->host.ctx, DESK_SETTINGS_RELOAD, 0, 0)) label(a, 3, _("Saved. Desktop reload could not be requested."));
        }
        return 1;
    }
    if (e->id == CP_REFRESH && e->type == DU_EV_ACTIVATE && !a->mode_state) {
        cp_display_refresh(a); return 1;
    }
    if (a->mode_state) return e->id >= CP_AREA_LABEL && e->id <= CP_REFRESH;
    if (e->id == CP_AREA && (e->type == DU_EV_SELECT || e->type == DU_EV_CHANGE) && e->index >= 0 && (unsigned)e->index < a->area_count) {
        unsigned bits = a->depth < a->depth_count ? a->depths[a->depth] : a->display.bpp;
        a->area = (unsigned)e->index; depths_build(a, bits); selection_changed(a); return 1;
    }
    if (e->id == CP_DEPTH && e->type == DU_EV_SELECT && e->index >= 0 && (unsigned)e->index < a->depth_count) {
        a->depth = (unsigned)e->index; selection_changed(a); return 1;
    }
    if (e->id == CP_APPLY && e->type == DU_EV_ACTIVATE) {
        if (a->display_write) return 1;
        a->pending_mode = cp_display_selected_mode(a);a->pending_refresh=a->cfg.display_refresh;
        /* Only a changed mode/rate pair needs the target mode's capability
         * list.  An unchanged active pair, or no known mode, must not stop
         * the rest of the display settings (wallpaper, saver, appearance)
         * from being stored when the refresh query is unavailable. */
        int unchanged=a->pending_mode==active_mode(a) && a->host.active_refresh_request==a->pending_refresh;
        if (a->pending_mode && !unchanged && !cp_display_rate_valid(a,a->pending_mode,a->pending_refresh)) {
            a->display_accept=0;label(a,3,_("The selected refresh rate is no longer available. Open Advanced to select a rate."));return 1;
        }
        if (!active_mode(a) || !a->pending_mode || unchanged) {
            if (a->display_dirty && cp_display_store(a)) a->display_accept=0;
            cp_display_sync(a); return 1;
        }
        cp_display_refresh(a); /* capture the actual previous mode at Apply, not at panel creation */
        a->previous_mode = active_mode(a);a->previous_refresh=a->host.active_refresh_request;
        int listed = 0;
        for (unsigned i = 0; i < a->display.mode_count; i++)
            if (eligible(&a->display.modes[i]) && a->display.modes[i].id == a->pending_mode) listed = 1;
        if (!listed) { a->display_accept=0; label(a, 3, _("The selected display mode is no longer available.")); return 1; }
        if (!cp_display_rate_valid(a,a->pending_mode,a->pending_refresh)) {
            a->display_accept=0;label(a,3,_("The selected refresh rate is no longer available. Open Advanced to select a rate."));return 1;
        }
        if (!a->pending_mode || !a->previous_mode || (a->pending_mode == a->previous_mode && a->previous_refresh==a->pending_refresh)) return 1;
        a->mode_state = CP_MODE_WAIT; a->mode_deadline = a->ui->now + CONFIRM_TIME;
        if (du_timer_start(a->ui, CP_MODE_TIMER, SECOND, 1) || request(a,a->pending_mode,a->pending_refresh)) {
            a->display_accept=0; finish(a, _("The display mode could not be requested.")); return 1;
        }
        label(a, 3, _("Applying the display mode...")); cp_display_sync(a); return 1;
    }
    return 0;
}

/* Display preview ownership and readiness, f2-88c. The app.c paint/event glue
 * calls these functions; no other applet's scheduling policy changes. */
static const struct desk_theme *chosen(const struct cp_app *a)
{ const struct desk_theme *t = desk_theme_named(a->cfg.theme); return t ? t : desk_theme; }
static uint32_t desktop_colour(const struct cp_app *a, const struct desk_theme *t)
{ return a->cfg.desktop_color == CFG_DESKTOP_COLOR ? t->desktop : a->cfg.desktop_color; }
void cp_preview_request(struct cp_app *a, struct cp_preview_req *r, int have_image)
{
    uint32_t sh = a->host.screen_h ? a->host.screen_h : 768, bar = sh ? (32u * 144u) / sh : 6;
    const struct desk_theme *t = chosen(a);
    memset(r, 0, sizeof(*r));
    snprintf(r->path, sizeof(r->path), "%s", a->cfg.wallpaper);
    r->mode = a->cfg.wallpaper_mode; r->pattern=a->cfg.wallpaper_pattern; r->colour = desktop_colour(a, t); r->bar = bar;
    r->font = t->font_large; r->label = t->desktop_label; r->aa = t->text_aa; r->portrait = a->host.portrait;
    if (have_image) r->image = a->image;
}
static int preview_request_same(const struct cp_app *a, const struct cp_preview_req *r)
{
    struct cp_preview_req now; cp_preview_request((struct cp_app *)a, &now, 0);
    return !strncmp(now.path, r->path, sizeof(now.path)) && now.mode == r->mode && now.pattern==r->pattern && now.colour == r->colour &&
           now.bar == r->bar && now.font == r->font && now.label == r->label && now.aa == r->aa &&
           now.portrait == r->portrait;
}

int cp_system_thumbnail(const char *path, char *name, size_t size)
{
    static const char *const names[] = {"Ciuk1", "Ciuk2", "Ciuk3"};
    /* FAT paths are case insensitive; accept their normal case variants, but
     * not another user file with the same basename or an arbitrary prefix. */
    for (unsigned i = 0; i < 3; i++) {
        char full[64]; snprintf(full, sizeof(full), "/system/wallpapers/%s.png", names[i]);
        unsigned k = 0;
        while (full[k] && path[k]) {
            unsigned a = (unsigned char)full[k], b = (unsigned char)path[k];
            if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
            if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
            if (a != b) break;
            k++;
        }
        if (!full[k] && !path[k]) { snprintf(name, size, "%s-192x144.raw", names[i]); return 1; }
    }
    return 0;
}
void cp_preview_cancel(struct cp_app *a)
{
    du_timer_stop(a->ui, 700); /* deferred first paint, never a completion timer */
    a->preview_pending = 0; a->preview_valid = 0;
    if (a->decode_wait && !a->decode_cancelled) {
        a->decode_cancelled = 1;
        if (a->host.decode_cancel) a->host.decode_cancel(a->host.ctx);
    }
}
void cp_preview_ready(struct cp_app *a)
{
    struct cp_preview_done done = {.preview = a->preview};
    if (!a->decode_wait || !a->host.decode_poll || a->host.decode_poll(a->host.ctx, &done) <= 0) return;
    int cancelled = a->decode_cancelled || done.error == -ECANCELED;
    a->decode_wait = a->decode_cancelled = 0;
    a->decode_ms = done.decode_ms; a->render_ms = done.render_ms; a->decode_done++;
    int current = !cancelled && a->page == CP_DISPLAY && a->display_tab == CP_BACKGROUND &&
                  !strncmp(done.req.path, a->cfg.wallpaper, sizeof(done.req.path));
    if (done.image.pixels && current) {
        desk_image_free(&a->image); a->image = done.image;
        snprintf(a->image_path, sizeof(a->image_path), "%s", done.req.path);
    } else {
        if (!cancelled && !done.image.pixels) snprintf(a->decode_failed, sizeof(a->decode_failed), "%s", done.req.path);
        desk_image_free(&done.image);
    }
    a->preview_pending = 2;
    a->preview_valid = done.rendered && current && a->image.pixels && preview_request_same(a, &done.req);
    if (!cancelled && current && !done.image.pixels) {
        for (size_t i = 0; i < 192 * 144; i++) a->preview[i] = desktop_colour(a, chosen(a));
        a->preview_valid = 1;
    }
    if (a->page == CP_DISPLAY && a->display_tab == CP_BACKGROUND)
        du_invalidate(a->ui,(struct du_rect){24,44,208,188});
}
int cp_display_wait_ms(uint64_t now, uint64_t deadline)
{
    /* Round up: sub-ms or overdue timers must not turn poll into a busy loop.
     * The caller has already dispatched due timers in du_window_turn(). */
    if (deadline == UINT64_MAX) return -1;
    if (deadline <= now) return 1;
    uint64_t left = deadline - now;
    return left >= 2147483647ull * 1000000ull ? 2147483647 : (int)((left + 999999ull) / 1000000ull);
}
