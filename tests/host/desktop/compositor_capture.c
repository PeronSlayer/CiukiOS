/* Deterministic production-compositor fixture; never guest evidence.
 * usage: capture portrait.xrgb out.xrgb mode [WIDTHxHEIGHT]
 * Modes plain, shell and about are pinned by test_desktop.py and
 * test_normal_boot.py at 640x480; the others render the desktop shell for
 * review (start, desktop, wall=<spec>, about-general, about-credits, about-licences, about-focus, about-long, run,
 * shutdown, context, volume, switcher, documents, settings; fx-l10n: message,
 * notify, history, endtask, icon-menu, window-menu, power, lowdisk). Built with
 * -DCAPTURE_DECODE and image.c, wallfile=<host image> renders the default
 * desktop.cfg (wallpaper path and mode) with that file as the decoded image.
 * SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../sdk/libciuki/intl_runtime.h"   /* fx-l10n review modes */
#include "../../../apps/desktop/about_facts.h"       /* fx-aboutui: the summary is built by the production functions */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef CAPTURE_ICONS
#include "../../../apps/libdeskui/deskui.h"
static const uint32_t *capture_icon(const char *name,unsigned size) { return du_icon_argb(name,size); }
#endif
static void programs(struct desktop *d)
{
    static const char *const names[] = {"ciuknote", "control", "demo", "dosbox", "files", "hello", "libc_smoke", "lua", "tasks"};
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        strcpy(d->programs[i].name, names[i]);
        snprintf(d->programs[i].path, sizeof(d->programs[i].path), "/Programs/%s", names[i]);
    }
    d->program_count = sizeof(names) / sizeof(names[0]);
}
static void hover(struct desktop *d, int32_t x, int32_t y)
{
    /* fx-integfix11: pixel destination, unscaled MouseKeys motion (fx-mouseaccel scales relative hardware counts). */
    struct ciuki_input_event e = {.type = CIUKI_INPUT_MOTION, .source = DESK_ACCESS_SOURCE, .value = x - d->mouse_x, .value2 = y - d->mouse_y};
    desk_input(d, &e);
}
static void press(struct desktop *d, int button)
{
    struct ciuki_input_event e = {.type = CIUKI_INPUT_BUTTON, .code = button, .value = 1};
    desk_input(d, &e); e.value = 0; desk_input(d, &e);
}
static int fake_window(struct desktop *d, int slot, const char *title, uint32_t w, uint32_t h, uint32_t colour, int program)
{
    struct desk_client *c = &d->clients[slot];
    uint32_t *pixels = malloc((size_t)w * h * 4); assert(pixels);
    for (size_t k = 0; k < (size_t)w * h; k++) pixels[k] = colour;
    c->window = 1; c->pixels = pixels; c->info.width = w; c->info.height = h; c->program = program;
    c->window_id = ++d->next_window_id; c->channel = -1; c->internal = 0;
    snprintf(c->title, sizeof(c->title), "%s", title);
    c->frame = desk_frame(w, h, 0, DESK_TOPBAR);
    desk_move(d, slot, 160 + slot * 40, DESK_TOPBAR + 40 + slot * 30);
    desk_focus(d, slot);
    return slot;
}
/* fx-aboutui: the facts of a ThinkPad T23 (Pentium III-M, S3 SuperSavage/IXC, ICH3 AC97, PRO/100), built from
 * the record shapes the kernel returns (call 76 and 71) and the repository's own hardware-id table by the same
 * functions desktop.c's collector calls. Synthetic review data, not a hardware qualification claim. */
static char *about_hwids(void)
{
    /* ABOUT_HWIDS, else the table beside this source (the path the compiler was given). */
    char beside[1024]; const char *path=getenv("ABOUT_HWIDS");
    if (!path) {
        const char *slash=strrchr(__FILE__,'/'); int n=slash ? (int)(slash-__FILE__) : 1;
        snprintf(beside,sizeof(beside),"%.*s/../../../assets/hwids/pci-ids.json",n,slash ? __FILE__ : ".");
        path=beside;
    }
    FILE *f=fopen(path,"rb"); assert(f && !fseek(f,0,SEEK_END));
    long n=ftell(f); assert(n>0 && !fseek(f,0,SEEK_SET));
    char *db=malloc((size_t)n+1); assert(db && fread(db,1,(size_t)n,f)==(size_t)n && !fclose(f)); db[n]=0;
    return db;
}
static void about_fixture(struct desktop *d,int variant)
{
    static struct ciuki_devices_info info; static struct ciuki_display_info disp;
    memset(&info,0,sizeof(info)); memset(&disp,0,sizeof(disp));
    info.version=CIUKI_DEVICES_VERSION; info.size=sizeof(info);
    /* Pentium III-M (Tualatin, 1133 MHz class): CPUID.1 EAX 0x6B1, brand index 6, function 2 descriptors 0Ch 08h 83h, no brand string. */
    strcpy(info.cpu_vendor,"GenuineIntel"); info.cpu_family=6; info.cpu_model=11; info.cpu_stepping=1;
    info.cpu_signature=0x6B1; info.cpu_brand_index=6; info.cpu_extended_max=0; info.cpu_cache_source=CIUKI_CPU_CACHE_LEAF2;
    info.cpu_cache_l1d_kb=16; info.cpu_cache_l1i_kb=16; info.cpu_cache_l2_kb=512; info.build_number=5768;
    static const struct { unsigned cls,state,bus,vendor,device; const char *name; } defs[]={
        {0,0,0,0,0,"8254 programmable interval timer"},{1,0,1,0x5333,0x8c2e,"VBE framebuffer"},{2,3,0,0,0,"PS/2 keyboard"},
        {3,3,0,0,0,"PS/2 mouse"},{4,0,0,0,0,"ATA disk (primary master)"},{5,0,0,0,0,"ATAPI CD-ROM (secondary master)"},
        {6,0,1,0x8086,0x2485,"PCI audio controller"},{7,0,1,0x8086,0x2449,"PCI Ethernet controller"},{8,0,0,0,0,"16550 serial port"}};
    for (unsigned k=0;k<sizeof(defs)/sizeof(defs[0]);k++) {
        struct ciuki_device_record *r=&info.devices[info.count++];
        r->id=k+1; r->class_id=defs[k].cls; r->state=defs[k].state; r->bus_type=defs[k].bus; r->vendor=defs[k].vendor; r->device=defs[k].device;
        strcpy(r->name,defs[k].name);
        /* fx-areafix2: the T23's SuperSavage IX/C carries IBM's subsystem 1014:01fc (docs/design/savage-2d.md). */
        if (defs[k].vendor==0x5333) { r->sub_vendor=0x1014; r->sub_device=0x01fc; }
    }
    disp.version=CIUKI_DISPLAY_VERSION; disp.size=sizeof(disp); disp.width=(uint16_t)d->width; disp.height=(uint16_t)d->height; disp.bpp=32;
    strcpy(disp.vendor,"S3 Graphics"); strcpy(disp.product,"SuperSavage/IXC"); disp.pci_vendor=0x5333; disp.pci_device=0x8c2e;
    char *db=about_hwids();
    struct about_facts *f=&d->sh.about;
    memset(f,0,sizeof(*f));
    if (variant==1) {   /* long names, the longest the records hold (64 bytes) */
        strcpy(info.cpu_brand,"Mobile Intel(R) Pentium(R) 4 CPU - M 1.80GHz");
        for (unsigned k=0;k<info.count;k++) if (info.devices[k].class_id==6 || info.devices[k].class_id==7) {
            info.devices[k].bus_type=0; memset(info.devices[k].name,0,sizeof(info.devices[k].name));
            strcpy(info.devices[k].name,info.devices[k].class_id==6 ? "Creative Sound Blaster Live! Value EMU10K1 PCI Audio Adapter" : "Realtek RTL8139/810x Family Fast Ethernet NIC Adapter 1");
        }
        strcpy(disp.product,"ATI MOBILITY RADEON 9000 (RV250 Lf) Graphics Accelerator 64MB");
        disp.pci_vendor=0; disp.pci_device=0;
    }
    about_facts_devices(f,&info,"i686",db); about_facts_display(f,&disp,db);
    free(db);
    f->memory_valid=1; f->memory_total_k=511u*1024; f->memory_free_k=402u*1024;
    f->disk_state=ABOUT_DISK_KNOWN; f->disk_total=6442450944ull; f->disk_free=4617089843ull;
    f->uptime_s=754; f->uptime_ns=d->now_ns;
}
static void key(struct desktop *d,unsigned code,unsigned mods)
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=code,.value=1};
    d->sh.modifiers=mods; desk_input(d,&e); e.value=0; desk_input(d,&e); d->sh.modifiers=0;
}
int main(int argc,char **argv)
{
    assert(argc==4 || argc==5);
    unsigned W=640, H=480;
    if (argc==5) assert(sscanf(argv[4],"%ux%u",&W,&H)==2 && W>=320 && H>=240 && W<=2048 && H<=2048);
    struct desktop *d=calloc(1,sizeof(*d)); assert(d);
    desk_init(d,&fake_ops,W,H);
    d->now_ns=12345000000000ull; d->realtime_second=43210;
    d->mouse_x=(int32_t)W/2; d->mouse_y=(int32_t)H/2;
    uint32_t *portrait=malloc(256*256*4); assert(portrait);
    FILE *f=fopen(argv[1],"rb"); assert(f && fread(portrait,4,256*256,f)==256*256 && !fclose(f));
    d->portrait=portrait;
#ifdef CAPTURE_ICONS
    d->icon=capture_icon;
#endif
    uint32_t *guarded=calloc((size_t)W*H+2,4); assert(guarded);
    guarded[0]=guarded[(size_t)W*H+1]=0xfeedface; d->pixels=guarded+1;
    const char *mode=argv[3];
    if (!strcmp(mode,"shell")) {
        desk_shell_enable(d);
        strcpy(d->programs[0].name,"demo"); strcpy(d->programs[0].path,"/System/tests/demo");
        d->program_count=1; d->menu_open=1;
    } else if (!strcmp(mode,"about")) {
        desk_shell_enable(d); strcpy(d->build_identity,"f2-30-host-preview"); desk_about(d); about_fixture(d,0);
    } else if (strcmp(mode,"plain")) {
        /* Review renders: a realistic evening on the 1024x768 profiles. */
        programs(d);
        d->realtime_second = 1791763200ull + 20*3600 + 46*60;   /* 2026-10-12 20:46 UTC */
        strcpy(d->build_identity,"host-preview"); strcpy(d->version,"0.9.0-prealpha");
        d->sh.mixer_state=2; d->sh.volume=70;
        d->sh.system_valid=1; d->sh.mem_total_k=511u*1024; d->sh.mem_free_k=480u*1024; d->sh.processes=6; d->sh.uptime_s=754;
        strcpy(d->sh.cpu_name,"i686");
        if (!strncmp(mode,"wall=",5)) { cfg_defaults(&d->sh.cfg); snprintf(d->sh.cfg.wallpaper,sizeof(d->sh.cfg.wallpaper),"%s",mode+5); }
#ifdef CAPTURE_DECODE
        if (!strncmp(mode,"wallfile=",9)) {
            /* desktop.c wallpaper_load with the default settings: the host file stands in for their path. */
            cfg_defaults(&d->sh.cfg);
            FILE *g=fopen(mode+9,"rb"); assert(g && !fseek(g,0,SEEK_END));
            long size=ftell(g); assert(size>0 && (unsigned long)size<=DESK_IMAGE_FILE_MAX && !fseek(g,0,SEEK_SET));
            uint8_t *data=malloc((size_t)size); assert(data && fread(data,1,(size_t)size,g)==(size_t)size && !fclose(g));
            assert(!desk_image_decode(data,(size_t)size,&d->sh.image)); free(data);
            printf("WALLPAPER %s %ux%u mode=%s\n",d->sh.cfg.wallpaper,d->sh.image.width,d->sh.image.height,cfg_mode_names[d->sh.cfg.wallpaper_mode]);
        }
#endif
        desk_shell_enable(d);
        desk_shell_wallpaper_update(d);
        if (!strcmp(mode,"start") || !strcmp(mode,"documents") || !strcmp(mode,"settings")) {
            hover(d,DESK_START_X+DESK_START_W/2,DESK_START_Y+DESK_START_H/2); press(d,1);   /* the Ciuki button in the top bar */
            struct desk_box m=desk_menu_box(d);
            int row = !strcmp(mode,"start") ? 0 : !strcmp(mode,"documents") ? 1 : 2;
            hover(d,60,m.y+3+row*SH_START_ROW+14);
            if (!strcmp(mode,"start")) { hover(d,m.x+m.w+40,m.y+3+14); hover(d,m.x+m.w+40,m.y+3+14+SH_SUB_ROW); }
        } else if (!strncmp(mode,"about-",6)) {
            if (getenv("ABOUT_THEME")) assert(!desk_theme_use(getenv("ABOUT_THEME")));   /* "Platinum" or "Ciuki Blue" */
            if (getenv("ABOUT_SCHEME") || getenv("ABOUT_DPI")) {   /* a classic scheme ("Windows Standard", "High Contrast Black") and/or a DPI */
                if (getenv("ABOUT_SCHEME")) assert(!cfg_scheme_use(&d->sh.cfg,getenv("ABOUT_SCHEME")));
                if (getenv("ABOUT_DPI")) d->sh.cfg.appearance.dpi=(uint16_t)atoi(getenv("ABOUT_DPI"));
                assert(!desk_theme_use(DESK_THEME_DEFAULT)); desk_appearance_apply(&d->sh.cfg.appearance);
                /* The production path of a settings change: the desktop icons are laid out again for the new metrics
                 * (they were placed when the shell was enabled, before the DPI was set). */
                d->sh.cfg.appearance_set=1; desk_shell_apply(d);
            }
            d->mouse_x=(int32_t)W-24; d->mouse_y=(int32_t)H-60;                          /* the pointer stays clear of the window */
            strcpy(d->version,"1.0.0-beta.1");
            if (!strncmp(mode,"about-app",9)) {
                /* A program's own About (ShellAbout): CiukPaint's native window, or a Win32 window with its own 32 x 32 icon. */
                int slot=fake_window(d,1,"CiukPaint",360,220,0xffffffu,0); strcpy(d->clients[slot].application,"paint");
                if (!strcmp(mode,"about-app-icon")) {   /* synthetic window icon (DESK_V3_WINDOW_ICON): a blue disc with a yellow ring */
                    d->clients[slot].v3_icon16=calloc(256+1024,4); assert(d->clients[slot].v3_icon16);
                    d->clients[slot].v3_icon32=d->clients[slot].v3_icon16+256; d->clients[slot].v3_icon_mask=3;
                    for (int y=0;y<32;y++) for (int x=0;x<32;x++) {
                        int dx=2*x-31, dy=2*y-31, r2=dx*dx+dy*dy;
                        d->clients[slot].v3_icon32[y*32+x]=r2<=900 ? (r2>=600 ? 0xffffd000u : 0xff1060d0u) : 0;
                    }
                }
                assert(!desk_about_program(d,slot,!strcmp(mode,"about-app-icon") ? "Sample Win32 Program\nA program that calls ShellAbout.\nIts own icon is shown above." :
                       "CiukPaint\nOriginal CiukiOS bitmap editor.\nBMP and PNG import, one undo level."));
            } else desk_about(d);
            about_fixture(d,!strcmp(mode,"about-long"));
            if (!strncmp(mode,"about-credits",13)) d->sh.about_tab=1;
            else if (!strncmp(mode,"about-licences",14)) d->sh.about_tab=2;
            if (!strcmp(mode,"about-credits-end") || !strcmp(mode,"about-credits-wheel") || !strcmp(mode,"about-credits-pgdn") || !strcmp(mode,"about-licences-end")) {
                /* f2-97: the real input paths of the scrollable lists (keyboard and wheel). */
                struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=0x14f,.value=1};
                if (!strcmp(mode,"about-credits-pgdn")) e.code=0x151;
                if (!strcmp(mode,"about-credits-wheel")) { e.type=CIUKI_INPUT_WHEEL; e.code=0; e.value=-2; desk_input(d,&e); e.value=-1; }
                desk_input(d,&e);
                if (e.type==CIUKI_INPUT_KEY) { e.value=0; desk_input(d,&e); }
            } else if (!strcmp(mode,"about-focus")) {   /* Tab twice: Copy is focused and becomes the default button */
                key(d,DU_KEY_TAB,0); key(d,DU_KEY_TAB,0);
            } else if (!strcmp(mode,"about-copy")) {    /* Tab Tab Enter: the support report goes to the clipboard */
                const char *clip=getenv("ABOUT_CLIP"); assert(clip && !du_clipboard_path(clip));
                key(d,DU_KEY_TAB,0); key(d,DU_KEY_TAB,0); key(d,DU_KEY_ENTER,0);
                const char *text=du_clipboard_get(); assert(text);
                printf("CLIPBOARD-BEGIN\n%sCLIPBOARD-END\n",text);
            }
        } else if (!strcmp(mode,"run")) {
            desk_internal_open(d,DESK_INTERNAL_RUN); strcpy(d->sh.run_text,"lua /system/tests/ciuki-f2.lua"); d->sh.run_length=(unsigned)strlen(d->sh.run_text);
        } else if (!strcmp(mode,"shutdown")) {
            desk_internal_open(d,DESK_INTERNAL_SHUTDOWN);
        } else if (!strcmp(mode,"context")) {
            hover(d,(int32_t)W/2+140,(int32_t)H/2+120); press(d,CIUKI_BUTTON_RIGHT);
        } else if (!strcmp(mode,"volume")) {
            fake_window(d,1,"CiukNote",360,220,0xffffffu,DESK_APP_NOTE);
            struct desk_box t=desk_shell_tray_icon_box(d,SH_TRAY_VOLUME);
            hover(d,t.x+8,t.y+10); press(d,1);
        } else if (!strcmp(mode,"switcher")) {
            fake_window(d,1,"Files",420,260,0xffffffu,DESK_APP_FILES);
            fake_window(d,2,"CiukNote",360,220,0xffffffu,DESK_APP_NOTE);
            fake_window(d,3,"Task Manager",300,240,0xf0f0f0u,0); d->clients[3].taskman=1;
            struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=0x38,.value=1}; desk_input(d,&e);
            e.code=0x0f; desk_input(d,&e); e.value=0; desk_input(d,&e);
        } else if (!strcmp(mode,"message")) {   /* fx-l10n: a shell confirmation (Yes/No) with the shell's own texts */
            desk_shell_confirm(d,ciuki_dgettext("desktop","CiukiDOS Mode"),
                ciuki_dgettext("desktop","This program is set to run in CiukiDOS mode and cannot run while other programs are running. "
                               "All other programs will close if you choose to continue.\n\nDo you want to continue?"),
                DU_DLG_ICON_WARNING,SH_CONFIRM_DOSMODE);
        } else if (!strcmp(mode,"lowdisk")) {
            char text[256];
            snprintf(text,sizeof(text),ciuki_dgettext("desktop","Drive %c: is running low on disk space.\nTo free space by deleting old or unnecessary files, click Disk Cleanup."),'C');
            desk_shell_confirm(d,ciuki_dgettext("desktop","Low disk space"),text,DU_DLG_ICON_WARNING,SH_CONFIRM_CLEANUP);
        } else if (!strcmp(mode,"notify") || !strcmp(mode,"history")) {
            /* fx-l10n: the notification service's panels and its history, posted through the shell's own paths. */
            desk_shell_notify(d,ciuki_dgettext("desktop","Removable media"),ciuki_dgettext("desktop","Disc inserted"),DU_DLG_ICON_INFO,SH_NOTIFY_MEDIA);
            desk_shell_notify(d,ciuki_dgettext("desktop","Network"),ciuki_dgettext("desktop","The network cable is disconnected."),DU_DLG_ICON_WARNING,SH_NOTIFY_NETWORK);
            desk_shell_notify_system(d,SH_NOTIFY_POWER,NC_CRITICAL,ciuki_dgettext("desktop","Battery critical"),
                ciuki_dgettext("desktop","The battery is low. Connect the computer to AC power."),"power",ciuki_dgettext("desktop","Power Options"));
            for (int k=0;k<12;k++) { d->now_ns+=40000000ull; desk_shell_tick(d); }
            if (!strcmp(mode,"history")) {
                struct desk_box tray=desk_shell_tray_icon_box(d,SH_TRAY_NOTIFICATION);
                hover(d,tray.x+3,tray.y+3); press(d,1);
                d->now_ns+=10000000ull; desk_shell_tick(d);
            }
        } else if (!strcmp(mode,"endtask")) {
            fake_window(d,1,"CiukNote",360,220,0xffffffu,DESK_APP_NOTE);
            d->clients[1].pid=4242;   /* fx-endtask: the dialog opens only for a process with a visible window */
            desk_end_task_open(d,DESK_HANG_NOT_RESPONDING,0,d->clients[1].pid,0,"CiukNote");
        } else if (!strcmp(mode,"icon-menu")) {
            hover(d,40,DESK_TOPBAR+40); press(d,CIUKI_BUTTON_RIGHT);
        } else if (!strcmp(mode,"window-menu")) {
            fake_window(d,1,"CiukNote",360,220,0xffffffu,DESK_APP_NOTE);
            struct ciuki_input_event e={.type=CIUKI_INPUT_KEY,.code=0x38,.value=1}; desk_input(d,&e);
            e.code=0x39; desk_input(d,&e); e.value=0; desk_input(d,&e); e.code=0x38; desk_input(d,&e);
        } else if (!strcmp(mode,"desktop")) {
            fake_window(d,1,"Files",420,260,0xffffffu,DESK_APP_FILES);
            d->sh.icon_selected=0; hover(d,(int32_t)W/2,(int32_t)H/2);
        }
    }
    /* fx-deskmotion2: the settled screen, not the first frame of a window's zoom. */
    desk_animation_finish(d);
    desk_composite(d,(struct desk_box){0,0,(int32_t)W,(int32_t)H});
    f=fopen(argv[2],"wb"); assert(f && fwrite(d->pixels,4,(size_t)W*H,f)==(size_t)W*H && !fclose(f));
    assert(guarded[0]==0xfeedface && guarded[(size_t)W*H+1]==0xfeedface);
#ifdef CAPTURE_DECODE
    desk_image_free(&d->sh.image);
#endif
    free(guarded); free(portrait); free(d->sh.wall); free(d);
    return 0;
}
