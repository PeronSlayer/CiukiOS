/* fx-props: production sheets under fx-cpui's absolute geometry audit.
 * SPDX-License-Identifier: MIT */
#include "fake_vfs.h"
#include "../../../apps/files/app.h"
#include "../l10n/layout_audit.h"
#include <assert.h>
#include "files_wait.h"
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <unistd.h>
#include "../../../apps/dosbox/program.h"
#include <locale.h>
#include <time.h>
static struct files_app app;
static struct du_ui ui;
static uint32_t pixels[760*520];
static int info(const char *path,struct ciuki_file_info *out)
{
    int n=fake_lookup(path); if(n<0)return -ENOENT;
    *out=(struct ciuki_file_info){.version=1,.size=sizeof(*out),.mask=63,
        .attributes=fake_nodes[n].meta.attributes,.file_size=fake_nodes[n].meta.size,.allocated=4096,
        .created=1791700000,.modified=1791700000,.accessed=1791676800};
    strcpy(out->short_name,"EXAMPLE.TXT");return 0;
}
static int attributes(const char *p,uint32_t bits) { (void)p;(void)bits;return 0; }
static int version(const char *p,char *out,size_t cap)
{
    if(!strstr(p,".exe"))return -ENOEXEC;
    snprintf(out,cap,"File version:\t1.2.3.4\nDescription:\tVersion fixture\nCompany:\tCiukiOS\nCopyright:\tFixture\nLanguage:\t0x0409");return 0;
}
static int command_settings(struct files_app *a,const char *command) { (void)a;(void)command;return 0; }
static int usage(const char *p,unsigned *out) { if(!strstr(p,".pif"))return -ENOEXEC;*out=3;return 0; }
static int profile_read(const char *path,const char *command,struct dosbox_profile *p)
{
    if (!command && !strstr(path,".pif")) return -ENOEXEC;
    dosbox_profile_default(p,command ? command : "C:\\DUKE3D\\DUKE3D.BAT"); return 0;
}
static int profile_write(const struct dosbox_profile *p) { (void)p;return 0; }
static void capture(const char *folder,const char *name)
{
    la_prepare();ui.dirty=1;du_render(&ui);la_save(folder,name,pixels,760,520);la_audit(&ui,name,760);
    cpui_dialog_pages(&ui,folder,name,pixels);
}
static void sheet(const char *path,const char *folder,const char *name)
{
    files_test_wait(&app);files_properties_path(&app,path);
    for(unsigned i=0;i<5000 && app.job_active;i++) {
        files_event(&ui,&(struct du_event){.type=DU_EV_TICK,.id=1},&app);
        struct timespec pause={0,1000000};nanosleep(&pause,NULL);
    }
    assert(!app.job_active && ui.dialog.sheet);capture(folder,name);
}
static void shortcut(const char *path,const char *target,const char *arguments)
{
    struct desk_launch_record *r=calloc(1,sizeof(*r));uint8_t b[DESK_LINK_BYTES];assert(r);
    r->show=1;strcpy(r->label,"Comment");strcpy(r->target,target);strcpy(r->arguments,arguments);
    unsigned n=desk_link_encode(r,b,sizeof(b));assert(n && !fm_write_new(&fake_vfs,path,b,n));free(r);
}
int main(int argc,char **argv)
{
    assert(argc==2);(void)setlocale(LC_ALL,"");fake_reset();fake_image_tree();
    int node=fake_file("/Documents/Example.txt",123,1);assert(node>=0);
    fake_nodes[node].meta.owner_known=1;fake_nodes[node].meta.uid=42;fake_nodes[node].meta.mode=0100640;
    fake_create("/Documents/Folder",FM_DIR);fake_file("/Documents/Version.exe",16,1);fake_file("/Documents/DOS.pif",369,1);
    shortcut("/Documents/Example.lnk","/Documents/Example.txt","--fixture");
    shortcut("/Documents/Duke.lnk","/Programs/dosbox","--name=Duke \\DUKE3D\\DUKE3D.BAT");
    fake_nodes[fake_lookup("/Documents/Duke.lnk")].meta.owner_known=1;
    fake_nodes[fake_lookup("/Documents/Duke.lnk")].meta.uid=42;
    fake_nodes[fake_lookup("/Documents/Duke.lnk")].meta.mode=0100640;
    du_init(&ui,pixels,760,520);assert(!files_setup(&app,&ui,&fake_vfs,"/Documents"));
    app.dos_profile_read=profile_read;app.dos_profile_write=profile_write;app.file_info=info;app.set_attributes=attributes;app.version_info=version;app.dos_usage=usage;app.dos_command_settings=command_settings;
    assert(!files_test_navigate(&app,"/Documents"));
    const char *paths[]={"/Documents/Example.txt","/Documents/Folder","/Documents/Version.exe","/Documents/DOS.pif","/Documents/Example.lnk","/Documents/Duke.lnk"};
    const char *names[]={"file","folder","version","pif","shortcut","duke"};
    for(unsigned i=0;i<6;i++){sheet(paths[i],argv[1],names[i]);du_dialog_close_all(&ui);}
    sheet("/Documents/Example.lnk",argv[1],"icon-parent");
    ui.dialog.items[3].active=1;ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_SELECT},&app);
    ui.dialog.changed(&ui,&(struct du_event){.type=DU_EV_ACTIVATE,.id=481},&app);capture(argv[1],"change-icon");
    du_dialog_close_all(&ui);files_destroy(&app);fake_assert_clean();du_release(&ui);
    puts("PASS fx-props production property pages and owned Change Icon geometry");return 0;
}
