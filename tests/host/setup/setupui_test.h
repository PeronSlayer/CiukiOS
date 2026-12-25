/* SPDX-License-Identifier: MIT -- fx-setupui, production renderer observations. */
#include "../../../apps/desktop/theme.h"
#include "../../../apps/libdeskui/internal.h"
static int setupui_trace;
static char setupui_text[65536];
static enum st_mark setupui_marks[12];
static unsigned setupui_mark_count;
int __real_st_text_line(struct du_canvas *,int,int,int,int,const char *,uint32_t);
int __real_st_text_wrap(struct du_canvas *,int,struct du_rect,int,const char *,uint32_t);
void __real_st_mark_paint(struct du_canvas *,int,int,int,enum st_mark);
static void setupui_record(const char *s)
{
    size_t n=strlen(setupui_text),k=strlen(s);
    assert(n+k+2<sizeof(setupui_text));memcpy(setupui_text+n,s,k);setupui_text[n+k]='\n';setupui_text[n+k+1]=0;
}
int __wrap_st_text_line(struct du_canvas *c,int font,int x,int y,int h,const char *s,uint32_t ink)
{
    if(c&&setupui_trace)setupui_record(s);
    return __real_st_text_line(c,font,x,y,h,s,ink);
}
int __wrap_st_text_wrap(struct du_canvas *c,int font,struct du_rect r,int h,const char *s,uint32_t ink)
{
    int height=__real_st_text_wrap(c,font,r,h,s,ink);
    if(c&&setupui_trace){
        setupui_record(s);
        if(a.page==ST_PAGE_COMPONENTS && r.x==a.r[3].x && r.y==a.r[3].y){
            struct du_widget *link=du_get(&ui,ST_ID_DEFAULTS);assert(link);
            assert(height<=r.h && r.y>link->box.y+link->box.h);
            if(a.r[2].y+a.r[2].h>r.y)fprintf(stderr,"components list bottom=%d estimate y=%d language=%s\n",a.r[2].y+a.r[2].h,r.y,ciuki_intl_language_code());
            assert(a.r[2].y+a.r[2].h<=r.y);
        }
    }
    return height;
}
void __wrap_st_mark_paint(struct du_canvas *c,int x,int y,int size,enum st_mark m)
{
    if(setupui_trace && a.page==ST_PAGE_COPY){assert(setupui_mark_count<12);setupui_marks[setupui_mark_count++]=m;}
    __real_st_mark_paint(c,x,y,size,m);
}
static void setupui_render(void)
{
    setupui_text[0]=0;setupui_mark_count=0;setupui_trace=1;st_render(&a);setupui_trace=0;
}
/* Match a complete observed renderer row, not a shared model substring. */
static void setupui_expect_row(const char *row)
{
    size_t n=strlen(row);
    unsigned found=0;
    for(const char *p=setupui_text;*p;){
        const char *end=strchr(p,'\n');assert(end);
        if((size_t)(end-p)==n&&!memcmp(p,row,n))found++;
        p=end+1;
    }
    if(found!=1)fprintf(stderr,"expected one row (%u found), page=%s language=%s: %s\nobserved:\n%s",
                       found,st_page_name(a.page),ciuki_intl_language_code(),row,setupui_text);
    assert(found==1);
}
static int setupui_link=CIUKI_NET_LINK_DOWN;
static int setupui_network(void *ctx,struct ciuki_net_state *out)
{(void)ctx;if(out->version!=CIUKI_NET_VERSION || out->size!=sizeof(*out))return -EINVAL;memset(out,0,sizeof(*out));out->version=CIUKI_NET_VERSION;out->size=sizeof(*out);out->present=1;out->link=setupui_link;return 0;}
static int setupui_rebound;
static int setupui_devices(void *ctx,struct ciuki_devices_info *out)
{
    int r=dev(ctx,out);
    strcpy(out->devices[0].name,setupui_rebound?"Rebound adapter C":setupui_link==CIUKI_NET_LINK_UP?"Bound adapter B":"Intel PRO/1000 MT Desktop Adapter");
    return r;
}
static unsigned setupui_seen;
static void setupui_progress_present(void *ctx,const uint32_t *p,int w,int h)
{
    present(ctx,p,w,h);
    if(a.progress.phase!=SETUP_PHASE_COPY)return;
    setupui_render();
    if(!strcmp(a.step,"begin")){
        assert(setupui_marks[1]==ST_MARK_PENDING&&setupui_marks[2]==ST_MARK_ACTIVE);setupui_seen|=1;
    }else if(!strcmp(a.step,"/CiukiOS/Shared/Pictures/Wallpapers/ciuki.bmp")){
        assert(setupui_marks[1]==ST_MARK_PENDING&&setupui_marks[2]==ST_MARK_ACTIVE);setupui_seen|=2;
    }else if(!strcmp(a.step,"/CiukiOS/System/Applications/terminal/terminal")){
        assert(setupui_marks[1]==ST_MARK_PENDING&&setupui_marks[2]==ST_MARK_ACTIVE);setupui_seen|=4;
    }else if(!strcmp(a.step,"/CiukiOS/System/VMM.ELF")){
        assert(setupui_marks[1]==ST_MARK_ACTIVE&&setupui_marks[2]==ST_MARK_OK);setupui_seen|=8;
    }else if(!strcmp(a.step,"verify")){
        assert(setupui_marks[1]==ST_MARK_OK&&setupui_marks[2]==ST_MARK_OK&&setupui_marks[3]==ST_MARK_ACTIVE);setupui_seen|=16;
    }
}
static void setupui_frames(void)
{
    static const unsigned modes[][2]={{640,480},{800,600},{1024,768}};
    static const enum st_page pages[]={ST_PAGE_HARDWARE,ST_PAGE_COMPONENTS,ST_PAGE_NETWORK,ST_PAGE_SUMMARY,ST_PAGE_COPY,ST_PAGE_RESTART};
    for(unsigned it=0;it<2;it++)for(unsigned mode=0;mode<3;mode++){
        fixture();init();assert(!st_language_choose(&a,it?"it":"en"));
        strcpy(a.disks[0].model,"VMware Virtual IDE CDROM Drive");
        strcpy(a.cd.model,"VBOX CD-ROM");
        strcpy(a.devices.devices[0].name,"Intel PRO/1000 MT Desktop Adapter");
        a.h.network=setupui_network;a.h.devices=setupui_devices;setupui_rebound=0;setupui_link=CIUKI_NET_LINK_DOWN;
        st_hw_evaluate(&a);
        FILE *manifest=tmpfile();assert(manifest);
        fputs("{\"files\":[{\"path\":\"/system/kernel\",\"component\":\"system\",\"size\":1},"
              "{\"path\":\"/Games/one\",\"component\":\"games\",\"size\":4096},"
              "{\"path\":\"/Games/two\",\"component\":\"doom\",\"size\":4097},"
              "{\"path\":\"COMPONEN/F0000001.BIN\",\"component\":\"doom\",\"size\":4097}]}",manifest);
        rewind(manifest);struct st_size counted[SETUP_COMP_COUNT];assert(!st_manifest_sizes(manifest,counted));fclose(manifest);
        assert(counted[4].bytes==8193&&counted[4].alloc_bytes==12288&&counted[4].files==2);
        a.sizes[4]=counted[4];
        a.plan=setup_fake.plan;strcpy(a.plan.disk.model,"VMware Virtual IDE CDROM Drive");
        a.plan.answers=a.answers;a.plan.components=a.answers.components;
        for(unsigned p=0;p<sizeof(pages)/sizeof(pages[0]);p++){
            a.progress=(struct setup_progress){.phase=SETUP_PHASE_COPY,.files_total=900,.files_done=24,.bytes_total=4096,.bytes_done=2048};
            a.copy=(struct st_copy_status){.total={1,2},.done={1,0},.active=2};
            a.dest_letter='E';a.verified_files=1234;
            st_goto(&a,pages[p]);setupui_render();
            if(pages[p]==ST_PAGE_HARDWARE){
                assert(strstr(setupui_text,"VMware Virtual IDE CDROM Drive")&&strstr(setupui_text,"VBOX CD-ROM"));
                assert(!strstr(setupui_text,"VMware_Virtual")&&!strstr(setupui_text,"VBOX_CD"));
            }
            if(pages[p]==ST_PAGE_SUMMARY)assert(strstr(setupui_text,"VMware Virtual IDE CDROM Drive"));
            if(pages[p]==ST_PAGE_COMPONENTS){
                assert(strstr(setupui_text,"12 KB")&&!strstr(setupui_text,"0 MB"));
                assert(strstr(setupui_text,it?"Richiesti:":"Space required"));
                struct du_widget *defaults=du_get(&ui,ST_ID_DEFAULTS);assert(defaults);
                const char *title=ciuki_dgettext("setup","Choose the components");
                assert(a.r[0].x+st_text_width(DESK_FONT_TITLE,title)+8<=defaults->box.x);
            }
            if(pages[p]==ST_PAGE_NETWORK){
                assert(strstr(setupui_text,"Intel PRO/1000 MT Desktop Adapter"));
                assert(strstr(setupui_text,it?"cavo non collegato":"cable not connected"));
                a.net_manual=1;st_page_build(&a);
                struct du_widget *ip=du_get(&ui,ST_ID_IP);assert(ip);du_set_text(ip,"10.2.3.4");
                du_focus(&ui,ST_ID_IP);int focus=ui.focus;
                setupui_link=CIUKI_NET_LINK_UP;f.now+=1000000000ull;st_turn(&a);setupui_render();
                assert(strstr(setupui_text,it?"cavo collegato":"cable connected"));
                assert(!strstr(setupui_text,it?"cavo non collegato":"cable not connected"));
                assert(du_get(&ui,ST_ID_IP)==ip&&!strcmp(ip->text,"10.2.3.4")&&ui.focus==focus);
                assert(strstr(setupui_text,"Bound adapter B"));
                setupui_rebound=1;f.now+=1000000000ull;st_turn(&a);setupui_render();
                assert(strstr(setupui_text,"Rebound adapter C")&&!strstr(setupui_text,"Bound adapter B"));
                setupui_rebound=0;
                f.no_nic=1;f.now+=1000000000ull;st_turn(&a);setupui_render();
                assert(a.adapter_none&&du_get(&ui,ST_ID_DHCP)->disabled&&ip->disabled);
                assert(strstr(setupui_text,it?"Nessuna scheda":"No network adapter"));
                f.no_nic=0;f.now+=1000000000ull;st_turn(&a);setupui_render();
                assert(!a.adapter_none&&!du_get(&ui,ST_ID_DHCP)->disabled&&!ip->disabled);
                assert(du_get(&ui,ST_ID_IP)==ip&&!strcmp(ip->text,"10.2.3.4")&&ui.focus==focus);
                size_t used=a.pool_used;
                for(unsigned n=0;n<100;n++){setupui_link=n&1?CIUKI_NET_LINK_UP:CIUKI_NET_LINK_DOWN;f.now+=300000000ull;st_turn(&a);}
                assert(a.pool_used==used);
            }
            if(pages[p]==ST_PAGE_COPY)assert(setupui_mark_count==7&&setupui_marks[1]==ST_MARK_OK&&setupui_marks[2]==ST_MARK_ACTIVE);
            if(pages[p]==ST_PAGE_RESTART){
                assert(strstr(setupui_text,"\001C:\001")&&strstr(setupui_text,"C:\\SYSTEM\\SETUP.LOG"));
                assert(strstr(setupui_text,"C:\\SYSTEM\\HARDWARE.TXT")&&strstr(setupui_text,"1 234"));
                assert(!strstr(setupui_text,"E:")&&!strstr(setupui_text,"900"));
                assert(strstr(setupui_text,it?"Completata":"Finished"));
                assert(!strstr(setupui_text,it?"memoria fino":"memory until"));
                a.countdown_deadline=a.now+1000000000ull;setupui_render();
                assert(strstr(setupui_text,it?"1\001 secondo":"1\001 second"));
                assert(!strstr(setupui_text,it?"1\001 secondi":"1\001 seconds"));
                a.countdown_deadline=a.now+2000000000ull;setupui_render();
                assert(strstr(setupui_text,it?"2\001 secondi":"2\001 seconds"));
            }
            /* Setup uses a centred 640x480 design canvas at every mode. */
            unsigned w=modes[mode][0],h=modes[mode][1];uint32_t *screen=malloc((size_t)w*h*4);assert(screen);
            for(unsigned n=0;n<w*h;n++)screen[n]=ST_BACKGROUND;
            for(unsigned y=0;y<ST_H;y++)memcpy(screen+(size_t)(y+(h-ST_H)/2)*w+(w-ST_W)/2,pixels+y*ST_W,ST_W*4);
            char path[1024];snprintf(path,sizeof(path),"%s/setupui-%s-%s-%ux%u.xrgb",folder,it?"it":"en",st_page_name(a.page),w,h);
            FILE *out=fopen(path,"wb");assert(out);assert(fwrite(screen,4,(size_t)w*h,out)==(size_t)w*h);assert(!fclose(out));free(screen);
        }
        assert(!st_language_choose(&a,"en"));st_free(&a);
    }
    /* The event-loop fixture resets public progress in later phases. Real
     * transaction snapshots are replayed separately below. */
    fixture();init();summary();
    a.h.present=setupui_progress_present;setupui_seen=0;
    setup_fake.copy=(struct st_copy_status){.total={1,2},.active=2};
    setup_fake_progress(SETUP_PHASE_COPY,"begin",0,12288,900);
    setup_fake.events[0].copy=setup_fake.copy;
    setup_fake_progress(SETUP_PHASE_COPY,"/CiukiOS/Shared/Pictures/Wallpapers/ciuki.bmp",4096,12288,1000);
    setup_fake.events[1].copy=(struct st_copy_status){.total={1,2},.done={0,1},.active=2};
    setup_fake_progress(SETUP_PHASE_COPY,"/CiukiOS/System/Applications/terminal/terminal",8192,12288,1100);
    setup_fake.events[2].copy=(struct st_copy_status){.total={1,2},.done={0,2},.active=2};
    setup_fake_progress(SETUP_PHASE_COPY,"/CiukiOS/System/VMM.ELF",12288,12288,1200);
    setup_fake.events[3].copy=(struct st_copy_status){.total={1,2},.done={1,2},.active=1};
    setup_fake_progress(SETUP_PHASE_COPY,"verify",12288,12288,1200);
    setup_fake.events[4].copy=(struct st_copy_status){.total={1,2},.done={1,2},.verifying=1};
    setup_fake_progress(SETUP_PHASE_CONFIGURE,"begin",0,0,1200);
    setup_fake_progress(SETUP_PHASE_PUBLISH,"begin",0,0,1300);
    setup_fake_progress(SETUP_PHASE_COMPLETE,"begin",0,0,1400);
    tap(DU_KEY_F10);assert(a.page==ST_PAGE_RESTART&&a.verified_files==3&&!a.progress.files_total&&setupui_seen==31);
    setupui_render();assert(strstr(setupui_text,"verified: 3 files read back"));st_free(&a);
    /* Output callers must stop at the embedded NUL, preserve underscores and
     * leading spaces, trim padding and escape controls for their own format. */
    const char disk_raw[40]="  D_K=C\001\n\"\\  \0DISK_HIDDEN_\002       ";
    const char cd_raw[40]="  C_D=R\002\r\"\\   \0CD_HIDDEN_\001       ";
    static const enum st_page identity_pages[]={
        ST_PAGE_HARDWARE,ST_PAGE_SUMMARY,ST_PAGE_DISK,ST_PAGE_RESCUE
    };
    for(unsigned it=0;it<2;it++)for(unsigned p=0;p<sizeof(identity_pages)/sizeof(identity_pages[0]);p++){
        /* Fresh state and trace per caller: another page/row cannot satisfy it. */
        fixture();init();assert(!st_language_choose(&a,it?"it":"en"));
        memcpy(a.disks[0].model,disk_raw,40);memcpy(a.cd.model,cd_raw,40);
        st_hw_evaluate(&a);
        assert(strstr(a.report,"  ATA 0:0 \"  D_K=C????\" serial"));
        assert(strstr(a.report,"  ATAPI 0:0 \"  C_D=R????\" media ready\r\n"));
        assert(!strstr(a.report,disk_raw)&&!strstr(a.report,cd_raw));
        assert(!strstr(a.report,"HIDDEN_")&&!strstr(a.report,"D K=C")&&!strstr(a.report,"C D=R"));
        a.plan=setup_fake.plan;memcpy(a.plan.disk.model,disk_raw,40);
        st_goto(&a,identity_pages[p]);setupui_render();
        char expected[256];
        /* fx-vmpolish: sizes on screen follow the chosen language; the
         * HARDWARE.TXT report stays English. */
        const char *gb=it?"8,0 GB":"8.0 GB";
        assert(strstr(a.report,"8.0 GB")&&!strstr(a.report,"8,0 GB")&&!strstr(setupui_text,it?"8.0 GB":"8,0 GB"));
        if(a.page==ST_PAGE_HARDWARE){
            snprintf(expected,sizeof(expected),ciuki_dgettext("setup","Selected disk %s, %s%s%s"),
                     "  D_K=C??\"\\",gb,"","");
            char labelled[320];
            snprintf(labelled,sizeof(labelled),"\001%s:\001 %s",ciuki_dgettext("setup","Hard disk"),expected);
            setupui_expect_row(labelled);
            snprintf(expected,sizeof(expected),ciuki_dgettext("setup","ATAPI %u:%u %s, Setup CD in the drive"),
                     0u,0u,"  C_D=R??\"\\");
            snprintf(labelled,sizeof(labelled),"\001%s:\001 %s",ciuki_dgettext("setup","CD-ROM"),expected);
            setupui_expect_row(labelled);
        }else if(a.page==ST_PAGE_SUMMARY){
            snprintf(expected,sizeof(expected),ciuki_dgettext("setup","\001Disk:\001 ATA %u %s, serial %.20s, %s (%llu sectors)"),
                     0u,"  D_K=C??\"\\","DISK-0001",gb,16777216ull);
            setupui_expect_row(expected);
        }else if(a.page==ST_PAGE_DISK){
            snprintf(expected,sizeof(expected),ciuki_dgettext("setup","\001ATA %u:%u %s\001, serial %s, %s"),
                     0u,0u,"  D_K=C??\"\\","DISK-0001",gb);
            setupui_expect_row(expected);
        }else{
            snprintf(expected,sizeof(expected),"\001ATA 0:0\001   D_K=C??\"\\, %s",gb);
            setupui_expect_row(expected);
        }
        assert(!strstr(setupui_text,disk_raw)&&!strstr(setupui_text,cd_raw));
        assert(!strstr(setupui_text,"HIDDEN_")&&!strstr(setupui_text,"D K=C")&&!strstr(setupui_text,"C D=R"));
        assert(!memcmp(a.disks[0].model,disk_raw,40)&&!memcmp(a.cd.model,cd_raw,40));
        assert(!memcmp(a.plan.disk.model,disk_raw,40));st_free(&a);
    }
    puts("PASS fx-setupui Round 4: 8 independent English/Italian Hardware, Summary, disk selection and Rescue callers; distinct disk/CD identities and exact rows");
    /* fx-itnames: the Stop page's "Everything else" sentence is built from translatable pieces. One passed category
     * has its own sentence; several are joined by commas and the translated conjunction, and agree in gender and
     * number in Italian (no English "is"/"are" or lower-case words survive). */
    static const struct{int refusal;const char *en;const char *it;}stops[]={
        {ST_STOP_VIDEO,"Firmware, disk, CD-ROM and input are supported.","Firmware, disco rigido, CD-ROM e dispositivi di input sono supportati."},
        {ST_STOP_NO_DISK,"Firmware, CD-ROM, display and input are supported.","Firmware, CD-ROM, scheda video e dispositivi di input sono supportati."},
        {ST_STOP_NO_CD,"Firmware, disk, display and input are supported.","Firmware, disco rigido, scheda video e dispositivi di input sono supportati."},
        {ST_STOP_DISK,"Firmware, CD-ROM, display and input are supported.","Firmware, CD-ROM, scheda video e dispositivi di input sono supportati."},
    };
    for(unsigned it=0;it<2;it++)for(unsigned n=0;n<sizeof(stops)/sizeof(stops[0]);n++){
        fixture();f.refusal=stops[n].refusal;if(f.refusal==ST_STOP_NO_DISK)f.disks_n=0;if(f.refusal==ST_STOP_DISK)f.disks[0].installable=0;
        init();assert(a.page==ST_PAGE_STOP&&(int)a.stop==stops[n].refusal);
        assert(!st_language_choose(&a,it?"it":"en"));st_page_build(&a);setupui_render();
        setupui_expect_row(it?stops[n].it:stops[n].en);
        assert(!strstr(setupui_text,it?" supported":"sono supportat"));
        assert(!st_language_choose(&a,"en"));st_free(&a);
    }
    struct setup_answers pick;struct setup_inf_status status;
    const char *selector="[Setup]\nVersion=2\nDisk=model=\"  A_B=C  D  \" serial=\"  SERIAL  \"\n";
    assert(!setup_inf_parse(selector,strlen(selector),&pick,&status));
    assert(!strcmp(pick.disk_model,"  A_B=C  D")&&!strcmp(pick.disk_serial,"  SERIAL"));
    struct setup_inf_disk identities[16]={{.present=1}};
    strcpy(identities[0].model,"  A_B=C  D");strcpy(identities[0].serial,"  SERIAL");
    assert(!setup_inf_disk_rules(&pick,identities,NULL,&status));
    memmove(pick.disk_model,pick.disk_model+2,strlen(pick.disk_model+2)+1);
    assert(setup_inf_disk_rules(&pick,identities,NULL,&status));
    FILE *db=tmpfile();assert(db);
    fputs("{\n\"8086:100e\": \"Intel PRO/1000 MT Desktop Adapter\",\n\"8086:100e:1028:0001\": \"Dell Ethernet Adapter\"\n}\n",db);
    struct ciuki_device_record nic={.vendor=0x8086,.device=0x100e,.sub_vendor=0x1028,.sub_device=1};char name[96];
    rewind(db);assert(!st_pci_adapter_name(db,&nic,name,sizeof(name))&&!strcmp(name,"Dell Ethernet Adapter"));
    nic.sub_device=2;rewind(db);assert(!st_pci_adapter_name(db,&nic,name,sizeof(name))&&!strcmp(name,"Intel PRO/1000 MT Desktop Adapter"));
    nic.device=0xffff;rewind(db);assert(st_pci_adapter_name(db,&nic,name,sizeof(name))==-ENOENT);fclose(db);
    puts("PASS fx-setupui: 36 Setup fixtures, English/Italian, 640x480/800x600/1024x768, text, component non-overlap, live cable/focus, copy ticks, verified count, installed C:, PCI adapter names");
}

#ifdef CIUKI_ISO_SETUP
static int setupnet_devices(void *ctx,struct ciuki_devices_info *out)
{
    (void)ctx;
    if(out->version!=CIUKI_DEVICES_VERSION || out->size!=sizeof(*out))return -EINVAL;
    iso_detect_virtualbox_snapshot(out,setupui_link==CIUKI_NET_LINK_UP?NET_LINK_UP:NET_LINK_DOWN);
    return 0;
}
#endif
static unsigned setupnet_unusable_state;
static int setupnet_unusable_devices(void *ctx,struct ciuki_devices_info *out)
{
    int e=dev(ctx,out);
    if(setupnet_unusable_state==UINT32_MAX)out->count=0;
    else out->devices[0].state=setupnet_unusable_state;
    return e;
}
static void setupnet_transaction_snapshots(void)
{
    const char *path=getenv("CIUKI_SETUP_COPY_SNAPSHOTS");
    if(!path)return;
    FILE *fp=fopen(path,"r");assert(fp);
    fixture();init();st_goto(&a,ST_PAGE_COPY);
    unsigned layout,files,total,system,programs,done_system,done_programs,active,verifying;
    unsigned layouts=0,partial=0,completed_group=0,verification=0,records=0;
    unsigned long long bytes,bytes_total;
    int n;
    while((n=fscanf(fp,"%u %u %u %llu %llu %u %u %u %u %u %u",
        &layout,&files,&total,&bytes,&bytes_total,&system,&programs,&done_system,&done_programs,&active,&verifying))!=EOF) {
        assert(n==11 && layout<2 && files==done_system+done_programs && total==system+programs);
        layouts|=1u<<layout;records++;
        a.progress=(struct setup_progress){.phase=SETUP_PHASE_COPY,.files_done=files,.files_total=total,.bytes_done=bytes,.bytes_total=bytes_total};
        a.copy=(struct st_copy_status){.total={system,programs},.done={done_system,done_programs},.active=active,.verifying=verifying};
        /* These active/done fields come verbatim from st_copy_snapshot()
         * inside the real transaction's progress callback, not a UI fixture. */
        for(unsigned it=0;it<2;it++) {
            assert(!st_language_choose(&a,it?"it":"en"));setupui_render();
            unsigned count=0;for(unsigned i=0;i<setupui_mark_count;i++)count+=setupui_marks[i]==ST_MARK_ACTIVE;
            assert(setupui_mark_count==7 && count==1);
            if(verifying)assert(!active && setupui_marks[3]==ST_MARK_ACTIVE);
            else {
                assert(active>=1 && active<=2 && setupui_marks[active]==ST_MARK_ACTIVE);
                assert(strstr(setupui_text,it?" file \xc2\xb7 ":" files \xc2\xb7 ") && !!strstr(setupui_text," files ")==!it);
            }
        }
        if(verifying)verification|=1u<<layout;
        else {
            if(done_system<system && done_programs<programs)partial|=1u<<layout;
            if(a.copy.done[active-1]==a.copy.total[active-1])completed_group|=1u<<layout;
        }
    }
    assert(!ferror(fp) && !fclose(fp));st_free(&a);
    assert(records && layouts==3 && partial==3 && completed_group==3 && verification==3);
    printf("PASS fx-setupnet real transaction replay: %u file-completion/verification snapshots, both layouts, one active rendered step in English/Italian\n",records);
}
static void setupnet_cases(void)
{
#ifdef CIUKI_ISO_SETUP
    fixture();init();a.h.devices=setupnet_devices;a.h.network=setupui_network;
    st_goto(&a,ST_PAGE_NETWORK);
    for(unsigned i=0;i<24;i++) {
        setupui_link=i&1?CIUKI_NET_LINK_DOWN:CIUKI_NET_LINK_UP;
        f.now+=250000001ull;st_turn(&a);
        assert(a.devices_ok && a.net_ok && !a.adapter_none);
        unsigned named=0;
        for(unsigned j=0;j<a.devices.count;j++)if(a.devices.devices[j].vendor==0x8086 && a.devices.devices[j].device==0x100e)
            named=strstr(a.adapter,a.devices.devices[j].name)!=NULL;
        assert(named && strstr(a.adapter,"Adapter found:"));
        assert(strstr(a.adapter,setupui_link==CIUKI_NET_LINK_UP?"cable connected":"cable not connected"));
        assert(!du_get(&ui,ST_ID_DHCP)->disabled && du_get(&ui,ST_ID_DHCP)->value);
    }
    printf("PASS fx-setupnet VirtualBox Setup inventory: %u/%u records\n",a.devices.count,CIUKI_DEVICES_MAX);
    tap(DU_KEY_F10);assert(a.page==ST_PAGE_SUMMARY && a.answers.network==SETUP_NET_DHCP);
    st_free(&a);
#endif
    const unsigned unavailable[]={CIUKI_DEVICE_ABSENT,CIUKI_DEVICE_QUARANTINED,UINT32_MAX};
    for(unsigned i=0;i<3;i++) {
        fixture();init();setupnet_unusable_state=unavailable[i];a.h.devices=setupnet_unusable_devices;
        st_inventory(&a);st_goto(&a,ST_PAGE_NETWORK);st_network_refresh(&a);
        assert(a.adapter_none && du_get(&ui,ST_ID_DHCP)->disabled);
        tap(DU_KEY_F10);assert(a.page==ST_PAGE_SUMMARY && a.answers.network==SETUP_NET_DHCP);st_free(&a);
    }
    setupnet_transaction_snapshots();
    fixture();init();st_goto(&a,ST_PAGE_COPY);a.progress.phase=SETUP_PHASE_COPY;
    a.progress.bytes_total=a.progress.bytes_done=32768;a.progress.files_total=8;a.progress.files_done=8;
    for(unsigned it=0;it<2;it++) {
        assert(!st_language_choose(&a,it?"it":"en"));
        for(unsigned active=1;active<=2;active++) {
            a.progress.files_done=3;a.progress.bytes_done=12288;
            a.copy=(struct st_copy_status){.total={4,4},.done={1,2},.active=active};setupui_render();
            unsigned count=0;for(unsigned i=0;i<setupui_mark_count;i++)count+=setupui_marks[i]==ST_MARK_ACTIVE;
            assert(count==1 && setupui_marks[active]==ST_MARK_ACTIVE);
            if(!it && active==2)frame("setupnet-copy-partial");
        }
        a.progress.files_done=8;a.progress.bytes_done=32768;
        for(unsigned n=0;n<=8;n++) {
            a.copy=(struct st_copy_status){.total={4,4},.done={4,4},.verifying=1,.verified_files=n,.verified_bytes=n*4096};
            setupui_render();assert(setupui_mark_count==7 && setupui_marks[3]==ST_MARK_ACTIVE);
            unsigned count=0;for(unsigned i=0;i<setupui_mark_count;i++)count+=setupui_marks[i]==ST_MARK_ACTIVE;assert(count==1);
            assert(strstr(setupui_text,it?"Avanzamento della verifica":"Verification progress"));
            char expected[80];snprintf(expected,sizeof(expected),it?"%u di 8 file verificati":"%u of 8 files verified",n);
            assert(strstr(setupui_text,expected) && !strstr(setupui_text,it?"meno di un minuto":"less than a minute"));
            char percent[16];snprintf(percent,sizeof(percent),"%u %%",n*100/8);assert(strstr(setupui_text,percent));
            if(n==3)frame(it?"setupnet-verifying-it":"setupnet-verifying-en");
        }
        a.progress.phase=SETUP_PHASE_CONFIGURE;setupui_render();assert(setupui_marks[3]==ST_MARK_OK && setupui_marks[4]==ST_MARK_ACTIVE);
        a.progress.phase=SETUP_PHASE_COPY;
    }
    assert(!st_language_choose(&a,"en"));st_free(&a);
    fixture();init();st_goto(&a,ST_PAGE_ACCOUNT);
    for(unsigned field=0;field<ST_SECRET_FIELDS;field++)for(unsigned chars=0;chars<=127;chars+=127) {
        memset(a.acct.secret[field],'x',chars);a.acct.secret[field][chars]=0;
        focus(ST_ID_SECRET+(int)field);ui.input_caret_on=1;st_render(&a);
        struct du_widget *w=du_get(&ui,ST_ID_SECRET+(int)field);
        assert(!w->text[0]); /* plaintext is never placed in a UI widget */
        struct du_rect r=du_active_text_caret(&ui);assert(r.w==1 && r.h>0 && r.x<w->box.x+w->box.w);
        assert(pixels[r.y*ST_W+r.x]==DU_INK);
        uint32_t expected[ST_W*21];assert(w->box.h==21);
        for(int y=0;y<21;y++)memcpy(expected+y*ST_W,pixels+(w->box.y+y)*ST_W,ST_W*4);
        struct du_widget edit=*w;edit.kind=DU_EDIT;memset(edit.text,'*',chars);edit.text[chars]=0;edit.cursor=edit.anchor=chars;
        du_draw_widget(&ui,&edit,1);
        for(int y=0;y<21;y++)assert(!memcmp(expected+y*ST_W+w->box.x,pixels+(w->box.y+y)*ST_W+w->box.x,(size_t)w->box.w*4));
        ui.input_caret_on=0;st_render(&a);assert(pixels[r.y*ST_W+r.x]!=DU_INK);
    }
    st_free(&a);
    puts("PASS fx-setupnet: versioned VirtualBox refresh with link up/down, DHCP/no-NIC choices, exclusive copy/verification rows, verified counters, password edit pixels and scrolled caret");
}
/* fx-vmpolish: the destination page. The whole erase warning (a
 * refused disk: the reason instead) is on screen in both languages whatever the disk's name and state, every block has its own
 * rectangle, and the list below still scrolls to its last row. */
static int next_disabled(void){struct du_widget *w=du_get(&ui,ST_ID_NEXT);assert(w);return w->disabled;}
static void destination_page(void)
{
    static const struct { const char *name,*model,*serial; int parts,incomplete,refused,disks; } cases[]={
        {"vbox","VBOX HARDDISK","VB1f2e3d4c-5b6a7988",2,0,0,1},
        {"vmware","VMware Virtual IDE Hard Drive","00000000000000000001",0,0,0,1},
        {"widest","WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW","WWWWWWWWWWWWWWWWWWWW",2,1,0,2},
        {"refused","VMware Virtual IDE Hard Drive","00000000000000000001",2,0,1,2},
        {"refused-empty","VMware Virtual IDE Hard Drive","00000000000000000001",2,0,2,2},
    };
    for(unsigned it=0;it<2;it++)for(unsigned n=0;n<sizeof(cases)/sizeof(cases[0]);n++){
        fixture();f.disks_n=cases[n].disks;
        struct st_disk *d=&f.disks[0];
        d->sectors=8ull*1024*1024;d->part_count=(unsigned)cases[n].parts;
        snprintf(d->model,sizeof(d->model),"%.40s",cases[n].model);snprintf(d->serial,sizeof(d->serial),"%.20s",cases[n].serial);
        if(cases[n].incomplete)d->install=ST_INSTALL_INCOMPLETE;
        /* refused 1: libdisk's own text (disk_refusal_text); 2: no reason at all */
        if(cases[n].refused){d->installable=0;snprintf(d->refusal,sizeof(d->refusal),"%s",cases[n].refused==1?"smaller than 1 GB":"");}
        f.disks[1]=f.disks[0];f.disks[1].unit=1;f.disks[1].installable=0;
        init();assert(!st_language_choose(&a,it?"it":"en"));st_goto(&a,ST_PAGE_DISK);
        const struct st_disk *shown=st_selected_disk(&a);assert(shown);
        setupui_render();
        const char *warning=ciuki_dgettext("setup","Everything on this disk will be erased, including every partition and volume listed below.");
        assert(it==(strncmp(warning,"Everything",10)!=0));
        if(cases[n].refused){
            /* nothing is erased and Next is disabled: the reason, in the chosen
             * language, replaces the erase warning (never English in Italian) */
            const char *english=cases[n].refused==1?"smaller than 1 GB":"Setup cannot install on this disk.";
            assert(!strstr(setupui_text,warning)&&next_disabled());
            const char *reason=ciuki_dgettext("setup",english);
            assert(it==(strcmp(reason,english)!=0)&&!strcmp(reason,st_refusal_text(shown)));
            static char sentence[192];
            if(cases[n].refused==1){snprintf(sentence,sizeof(sentence),ciuki_dgettext("setup","Setup cannot install on this disk: %s."),reason);warning=sentence;}
            else warning=reason;
            if(it)assert(!strstr(setupui_text,english));
        }
        setupui_expect_row(warning);
        struct du_rect box=a.r[8];
        assert(box.h&&st_text_wrap(NULL,DESK_FONT_BOLD,(struct du_rect){0,0,box.w,0},15,warning,0)<=box.h);
        /* the same paragraph on an unclipped canvas, pixel for pixel */
        static uint32_t alone[ST_W*ST_H];struct du_canvas canvas={alone,ST_W,ST_H,{0,0,ST_W,ST_H}};
        for(unsigned i=0;i<ST_W*ST_H;i++)alone[i]=pixels[(box.y+box.h-1)*ST_W+box.x+box.w-1];
        st_text_wrap(&canvas,DESK_FONT_BOLD,box,15,warning,0x800000);
        unsigned red=0;
        for(int y=box.y;y<box.y+box.h;y++){
            assert(!memcmp(pixels+y*ST_W+box.x,alone+y*ST_W+box.x,(size_t)box.w*4));
            for(int x=box.x;x<box.x+box.w;x++)red+=alone[y*ST_W+x]==0x800000;
        }
        assert(red>100);
        struct du_widget *prev=du_get(&ui,ST_ID_DISK_PREV),*next=du_get(&ui,ST_ID_NEXT);assert(prev&&next);
        assert(prev->box.y+prev->box.h<=box.y&&box.y+box.h<=a.r[1].y&&a.r[1].h>=3*15);
        assert(a.r[1].y+a.r[1].h<=a.r[3].y&&a.r[3].y+a.r[3].h<=a.r[2].y&&a.r[2].y+a.r[2].h<=next->box.y);
        for(int i=0;i<3;i++){
            assert(a.r[5+i].y>=a.r[2].y&&a.r[5+i].y+a.r[5+i].h<=(i<2?a.r[6+i].y:a.r[2].y+a.r[2].h));
        }
        /* a real disk's name is whole without scrolling; 40 W's take four lines */
        assert(!a.view.scroll&&a.view.count&&(n==2||a.view.lines[0].y+a.view.lines[0].h<=a.r[1].h-4));
        assert(strstr(setupui_text,it?"4,0 GB":"4.0 GB")&&!strstr(setupui_text,it?"4.0 GB":"4,0 GB"));
        assert(strstr(a.report,"4.0 GB")&&!strstr(a.report,"4,0 GB"));
        char name[64];snprintf(name,sizeof(name),"destination-%s-%s",it?"it":"en",cases[n].name);frame(name);
        for(unsigned i=0;i<40;i++)st_view_wheel(&a.view,-1);
        const struct st_line *last=&a.view.lines[a.view.count-1];
        assert(last->y+last->h-a.view.scroll<=a.r[1].h);
        if(cases[n].refused){
            /* the hardware page names the same reason in the chosen language;
             * HARDWARE.TXT keeps libdisk's English */
            st_goto(&a,ST_PAGE_HARDWARE);
            unsigned found=0;for(unsigned r=0;r<a.row_count;r++)found+=strstr(a.rows[r].shown,st_refusal_text(shown))!=NULL;
            assert(found==1);
            if(cases[n].refused==1)assert(strstr(a.report,"not installable: smaller than 1 GB"));
            assert(!strstr(a.report,"più"));
        }
        no_writes();assert(!st_language_choose(&a,"en"));st_free(&a);
    }
    puts("PASS fx-vmpolish destination page: 10 English/Italian disk cases, whole erase warning, refusal reasons translated, empty reason generic, separate blocks, list scrolls, sizes in the chosen language, English report");
}
/* fx-vmpolish: the name is stored and shown exactly as typed with Shift. */
static void typed_name(void)
{
    fixture();init();st_goto(&a,ST_PAGE_USER);focus(ST_ID_USER);
    st_key(&a,0x2a,1);type("t");st_key(&a,0x2a,0);type("ester");
    assert(!strcmp(du_get(&ui,ST_ID_USER)->text,"Tester"));
    tap(DU_KEY_TAB);type("testpc");tap(DU_KEY_F10);assert(a.page==ST_PAGE_ACCOUNT);
    assert(!strcmp(a.answers.user_name,"Tester")&&!strcmp(a.answers.computer_name,"TESTPC"));
    passwords("ciukiciuki","rescuedog");assert(a.page==ST_PAGE_NETWORK);
    assert(!strcmp((const char *)a.answers.user_name,"Tester"));
    tap(DU_KEY_F10);assert(a.page==ST_PAGE_SUMMARY&&a.plan_ok&&!strcmp(a.plan.answers.user_name,"Tester"));
    for(unsigned i=0;i<a.view.count&&!strstr(a.view.lines[i].text,"User:");i++)a.view.scroll=a.view.lines[i].y+a.view.lines[i].h;
    setupui_render();assert(strstr(setupui_text,"\001User:\001 Tester ")&&!strstr(setupui_text,"tester")&&!strstr(setupui_text,"TESTER"));
    no_writes();st_free(&a);
    puts("PASS fx-vmpolish typed user name: Shift kept in the field, the answers, the plan and the Summary");
}
