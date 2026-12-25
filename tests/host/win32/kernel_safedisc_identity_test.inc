/* fx-safedisc round 11: production object, security, snapshot and section paths.
 * Synthetic process IDs/names and payload only; no protected program bytes.
 * SPDX-License-Identifier: GPL-2.0-only */
static void test_safedisc_identity(void)
{
    struct w32_account before=w32_accounts;
    unsigned heap_before=heap_blocks,pages_before=pages_used;
    g_current=&controller;controller.state=T_RUNNING;
    struct process *parent,*child,*system,*foreign;
    struct proc_thread *pt=object_process(proc_supervisor(),&parent);
    struct proc_thread *ct=object_process(parent,&child);
    object_process(proc_supervisor(),&system);system->personality=PROC_NATIVE;
    struct proc_thread *ft=object_process(proc_supervisor(),&foreign);
    struct ciuki_credential ordinary={.version=1,.size=64,.uid=1000,.primary_gid=545,
        .session_id=11,.flags=CIUKI_CRED_INTERACTIVE,.group_count=1,.groups={545}};
    parent->subject->credential=child->subject->credential=ordinary;
    foreign->subject->credential=ordinary;foreign->subject->credential.uid=1001;
    g_current=ct->task;g_current->state=T_RUNNING;
    struct ciuki_w32_object_args op={.action=W32_OBJ_OPEN,.type=W32_OBJ_PROCESS,
        .value=parent->pid,.access=0x1f0fff};
    CHECK(!w32_object_call(ct,&op) && !op.error && op.result);
    uint32_t parent_handle=op.result;
    /* A Win32 caller cannot open native SYSTEM processes, even as admin. */
    const uint32_t rights[]={0x1f0fff,0x400,0x100000,0x40,0x10,0x20,1};
    for(unsigned admin=0;admin<2;admin++) {
        child->subject->credential=ordinary;
        if(admin){child->subject->credential.groups[1]=544;child->subject->credential.group_count=2;}
        for(unsigned i=0;i<ARRAY_SIZE(rights);i++) {
            op=(struct ciuki_w32_object_args){.action=W32_OBJ_OPEN,.type=W32_OBJ_PROCESS,
                .value=system->pid,.access=rights[i]};
            CHECK(!w32_object_call(ct,&op) && op.error==5 && !op.result);
        }
        op=(struct ciuki_w32_object_args){.action=W32_OBJ_OPEN,.type=W32_OBJ_PROCESS,
            .value=foreign->pid,.access=0x1f0fff};
        CHECK(!w32_object_call(ct,&op) && op.error==5 && !op.result);
        op=(struct ciuki_w32_object_args){.action=W32_OBJ_OPEN,.type=W32_OBJ_PROCESS,
            .value=foreign->pid,.access=0x400};
        CHECK(!w32_object_call(ct,&op) && op.error==(admin?0u:5u));
        if(admin) CHECK(!w32_handle_close(child,op.result));
    }
    child->subject->credential=ordinary;
    /* Native ordinary apps keep the same-user grant; personality is not authority. */
    foreign->personality=PROC_NATIVE;foreign->subject->credential=ordinary;
    op=(struct ciuki_w32_object_args){.action=W32_OBJ_OPEN,.type=W32_OBJ_PROCESS,
        .value=foreign->pid,.access=0x1f0fff};
    CHECK(!w32_object_call(ct,&op) && !op.error && !w32_handle_close(child,op.result));
    foreign->subject->credential.session_id=12;
    op=(struct ciuki_w32_object_args){.action=W32_OBJ_OPEN,.type=W32_OBJ_PROCESS,
        .value=foreign->pid,.access=0x1f0fff};
    CHECK(!w32_object_call(ct,&op) && op.error==5 && !op.result);
    struct ciuki_w32_system_args basic={.action=W32_S_PROCESS_BASIC,.handle=parent_handle};
    CHECK(!w32_system_call(ct,&basic) && !basic.error && basic.value==parent->pid &&
        basic.low==parent->creators[0] && basic.high==parent->w32_peb && basic.result==8);
    CHECK(!w32_handle_close(child,parent_handle));
    uint32_t weak;
    CHECK(!w32_handle_install(child,parent->w32->identity,0x100000,false,&weak));
    basic=(struct ciuki_w32_system_args){.action=W32_S_PROCESS_BASIC,.handle=weak};
    CHECK(!w32_system_call(ct,&basic) && basic.error==5);
    CHECK(!w32_handle_close(child,weak));
    CHECK(!w32_handle_install(child,parent->w32->identity,0x1000,false,&weak));
    basic=(struct ciuki_w32_system_args){.action=W32_S_PROCESS_BASIC,.handle=weak};
    CHECK(!w32_system_call(ct,&basic) && basic.error==5); /* XP requires QUERY_INFORMATION */
    CHECK(!w32_handle_close(child,weak));
    basic=(struct ciuki_w32_system_args){.action=W32_S_PROCESS_BASIC,.handle=W32_CURRENT_THREAD};
    CHECK(!w32_system_call(ct,&basic) && basic.error==6);
    uint32_t retained;
    CHECK(!w32_handle_install(child,parent->w32->identity,0x400,false,&retained));
    uint32_t parent_peb=parent->w32_peb,parent_creator=parent->creators[0];
    puts("PASS fx-safedisc round 11 OpenProcess: native SYSTEM denied to user/admin, user/session/rights checks, same-user native app allowed");

    char name[64];snprintf(name,sizeof(name),"SAFEDISC_ERROR_%08X",parent->pid);
    uint16_t names[3][96]={{0}};
    for(unsigned i=0;i<3;i++) {
        char text[96];snprintf(text,sizeof(text),"%s%s",i==1?"Local\\":i==2?"Global\\":"",name);
        for(unsigned j=0;text[j];j++)names[i][j]=(uint8_t)text[j];
    }
    uint32_t cn=ct->teb+512,pn=pt->teb+512,fn=ft->teb+512;
    CHECK(!ua_write(child->memory,cn,names,sizeof(names)) && !ua_write(parent->memory,pn,names,sizeof(names)) &&
        !ua_write(foreign->memory,fn,names,sizeof(names)));
    struct ciuki_w32_section_args sec={.kind=W32_SEC_PAGEFILE,.bytes=4096,
        .protect=W32_PAGE_READWRITE,.name=cn};
    CHECK(!w32_section_call(ct,&sec) && !sec.error);
    struct ciuki_w32_view_args cv={.action=W32_VIEW_MAP,.section=sec.result,.bytes=4096,.access=W32_FILE_MAP_WRITE};
    CHECK(!w32_view_call(ct,&cv) && !cv.error);
    /* Newer foreign homonym is first in the list. It must neither leak nor shadow. */
    g_current=ft->task;g_current->state=T_RUNNING;
    struct ciuki_w32_section_args fs={.kind=W32_SEC_PAGEFILE,.bytes=4096,
        .protect=W32_PAGE_READWRITE,.name=fn};
    CHECK(!w32_section_call(ft,&fs) && !fs.error);
    CHECK(w32_lookup(ft,fs.result,0)!=w32_lookup(ct,sec.result,0));
    uint32_t mark=0x1234abcd,seen;
    CHECK(!ua_write(child->memory,cv.address,&mark,4));
    g_current=pt->task;g_current->state=T_RUNNING;
    for(unsigned i=0;i<3;i++) {
        op=(struct ciuki_w32_object_args){.action=W32_OBJ_OPEN,.type=W32_OBJ_SECTION,
            .name=pn+i*sizeof(names[0]),.access=W32_FILE_MAP_WRITE};
        CHECK(!w32_object_call(pt,&op) && !op.error && w32_lookup(pt,op.result,0)==w32_lookup(ct,sec.result,0));
        struct ciuki_w32_view_args pv={.action=W32_VIEW_MAP,.section=op.result,.bytes=4096,.access=W32_FILE_MAP_WRITE};
        CHECK(!w32_view_call(pt,&pv) && !pv.error && !ua_read(parent->memory,&seen,pv.address,4) && seen==mark);
        if(i==2) {
            /* Closing the child handle/view leaves the parent's mapping alive. */
            cv.action=W32_VIEW_UNMAP;CHECK(!w32_view_call(ct,&cv) && !cv.error && !w32_handle_close(child,sec.result));
            CHECK(!ua_read(parent->memory,&seen,pv.address,4) && seen==mark);
        }
        pv.action=W32_VIEW_UNMAP;CHECK(!w32_view_call(pt,&pv) && !pv.error && !w32_handle_close(parent,op.result));
    }
    /* Only the foreign session now owns the name: all aliases are absent locally. */
    for(unsigned i=0;i<3;i++) {
        op=(struct ciuki_w32_object_args){.action=W32_OBJ_OPEN,.type=W32_OBJ_SECTION,
            .name=pn+i*sizeof(names[0]),.access=W32_FILE_MAP_WRITE};
        CHECK(!w32_object_call(pt,&op) && op.error==2 && !op.result);
    }
    CHECK(!w32_handle_close(foreign,fs.result));
    puts("PASS fx-safedisc round 11 child mapping: parent opens PID name, shared bytes/lifetime, Local/Global aliases, foreign session isolation");

    /* Actual creator exit reparents the child for wait/reap, never for Win32 identity. */
    uint32_t creator=parent->pid;
    g_current=&controller;proc_stop(parent,0,0);proc_collect();
    CHECK(child->ppid!=creator && child->creators[0]==creator);
    g_current=ct->task;g_current->state=T_RUNNING;
    basic=(struct ciuki_w32_system_args){.action=W32_S_PROCESS_BASIC,.handle=retained};
    CHECK(!w32_system_call(ct,&basic) && !basic.error && basic.value==creator && basic.low==parent_creator &&
        basic.high==parent_peb && !basic.extra && basic.result==8);
    CHECK(!w32_handle_close(child,retained));
    basic=(struct ciuki_w32_system_args){.action=W32_S_PROCESS_BASIC,.handle=W32_CURRENT_PROCESS};
    CHECK(!w32_system_call(ct,&basic) && !basic.error && basic.low==creator && basic.value==child->pid);
    struct ciuki_w32_snapshot_args snap={.action=1,.flags=2};
    CHECK(!w32_snapshot_call(ct,&snap) && !snap.error);
    bool found=false;
    for(unsigned i=0;i<CIUKI_PROCESS_MAX;i++) {
        struct ciuki_w32_snapshot_entry e;
        struct ciuki_w32_snapshot_args next={.action=i?3:2,.handle=snap.result,.buffer=cn,.bytes=sizeof(e)};
        CHECK(!w32_snapshot_call(ct,&next));if(next.error==18)break;
        CHECK(!next.error && !ua_read(child->memory,&e,cn,sizeof(e)));
        if(e.id==child->pid){CHECK(e.parent==creator);found=true;break;}
    }
    CHECK(found && !w32_handle_close(child,snap.result));
    puts("PASS fx-safedisc round 11 creator exit: native basic information and Toolhelp retain creation PID after reparent");
    g_current=&controller;proc_discard(child);proc_discard(system);proc_discard(foreign);proc_collect();
    proc_set_file_ops(0);
    CHECK(!memcmp(&before,&w32_accounts,sizeof(before)) && heap_blocks==heap_before && pages_used==pages_before);
}
