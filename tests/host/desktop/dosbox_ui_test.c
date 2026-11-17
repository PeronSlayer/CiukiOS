/* DOS properties painted by the actual libdeskui/compositor/theme path.
 * SPDX-License-Identifier: MIT */
#include <ciuki/abi.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <unistd.h>
#include "../../../apps/dosbox/window.h"
#include <assert.h>
#include <stdio.h>

static struct dosbox_window window;
static uint32_t pixels[640*480+1],guest[640*480];
static void frame(const char *folder,const char *name)
{
    struct du_canvas c={pixels,640,480,{0,0,640,480}};
    pixels[640*480]=0x5a5a5a5a;
    db_paint(&window,&c,guest);
    assert(pixels[640*480]==0x5a5a5a5a);
    char path[1024]; assert(snprintf(path,sizeof(path),"%s/%s.ppm",folder,name)<(int)sizeof(path));
    FILE *f=fopen(path,"wb"); assert(f); assert(fprintf(f,"P6\n640 480\n255\n")>0);
    for (unsigned i=0;i<640*480;i++) {
        uint32_t p=pixels[i]; unsigned char rgb[]={(unsigned char)(p>>16),(unsigned char)(p>>8),(unsigned char)p};
        assert(fwrite(rgb,1,3,f)==3);
    }
    assert(!fclose(f));
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    assert(argc==2);
    dosbox_profile_default(&window.profile,"C:\\GAMES\\DEMO.EXE");
    /* fx-caretblink: the sheet shows its caret only in a focused window, in its visible phase
     * (dosbox_settings arms both when the sheet opens, as the desktop focuses it). */
    window.caret_focused=1;window.caret_blink_ms=530;
    db_properties(&window);db_caret_restart(&window); frame(argv[1],"program-hidden");
    unsigned hide=DB_FIELD_COUNT;
    for (unsigned i=0;i<DB_FIELD_COUNT;i++) if (db_fields[i].offset==offsetof(struct dosbox_profile,hide_windows)) hide=i;
    assert(hide<DB_FIELD_COUNT && db_kind(hide)==DB_KIND_CHECK && window.draft.hide_windows);
    window.field=(int)hide;
    struct ciuki_input_event key={.type=CIUKI_INPUT_KEY,.code=CIUKI_KEY_SPACE,.value=1};
    int action=DB_NONE;
    assert(db_input(&window,&key,&action) && !window.draft.hide_windows && window.profile.hide_windows);
    frame(argv[1],"program-visible");
    db_page(&window,4); frame(argv[1],"misc");
    db_page(&window,2);window.draft.environment=4096;frame(argv[1],"memory");
    db_page(&window,3);frame(argv[1],"screen");
    db_page(&window,5); window.draft.com[0]=CIUKI_DOSVM_COM_3F8; frame(argv[1],"ports");
    db_page(&window,0); db_advanced_open(&window); frame(argv[1],"advanced");
    key.code=CIUKI_KEY_ESCAPE; assert(db_input(&window,&key,&action) && !window.advanced);
    assert(db_input(&window,&key,&action) && !window.properties && window.profile.hide_windows);
    /* fx-bc-dos2: Memory Protected, Advanced with CiukiDOS mode and its
     * options, the Configuration dialog and the launch-time suggestion. */
    dosbox_machine_add(&window.machine,DW_MOUSE,0,"C:\\MOUSE\\MOUSE.COM");
    dosbox_machine_add(&window.machine,DW_SOUND,0,"SET BLASTER=A220 I5 D1 H5 T6");
    dosbox_machine_add(&window.machine,DW_CACHE,0,"C:\\DOS\\SMARTDRV.EXE");
    db_properties(&window); db_page(&window,2); window.draft.protect=1; frame(argv[1],"memory-protected");
    db_page(&window,0); db_advanced_open(&window);
    window.dosmode_draft.enabled=1; window.dosmode_draft.custom=1;
    strcpy(window.dosmode_draft.config,"FILES=30");
    strcpy(window.dosmode_draft.autoexec,"C:\\MOUSE\\MOUSE.COM\nSET BLASTER=A220 I5 D1 H5 T6");
    window.advanced_field=DB_ADV_WIZARD; frame(argv[1],"advanced-ciukidos");
    key.code=CIUKI_KEY_ENTER; assert(db_input(&window,&key,&action) && window.wizard);
    assert(window.wizard_selected==((1u<<DW_MOUSE)|(1u<<DW_SOUND)));
    frame(argv[1],"configuration");
    key.code=CIUKI_KEY_ESCAPE; assert(db_input(&window,&key,&action) && !window.wizard);
    assert(db_input(&window,&key,&action) && !window.advanced);
    assert(db_input(&window,&key,&action) && !window.properties);
    db_offer_open(&window,DOSBOX_RMOPT_MOUSE); frame(argv[1],"suggest");
    key.code=CIUKI_KEY_ESCAPE; assert(db_input(&window,&key,&action) && action==DB_OFFER_RUN && !window.offer);
    puts("PASS fx-bc DOS frames: production toolkit, editable detection, nested Cancel and canvas guards; fx-bc-dos2 Protected, CiukiDOS mode options and suggestion");
    return 0;
}
