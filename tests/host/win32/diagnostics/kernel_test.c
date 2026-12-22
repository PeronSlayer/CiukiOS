/* Real kernel fault/record machinery on the RAM fixture; no guest execution. */
#define W32_KERNEL_BRIDGE
#include "../kernel_core_test.c"
#undef main
#include <stdarg.h>
static char diagnostic_log[4*1024*1024];
static size_t diagnostic_at;
/* fx-gtamenu round 2 (review r1 H1): the lines each sink took. klog stands
 * for the waiting sinks (w32_log is klog in the fixture); w32_log_nowait is
 * the kernel's non-waiting one (core/output.c), the same log text. */
static unsigned waiting_lines,nowait_lines;
/* fx-gtamenu round 3 (review r2 N1): when set, the non-waiting lines are
 * also written here, as w32_line formats them, for bootlog_lease_test.c. */
static FILE *nowait_copy;
static void diagnostic_append(const char *format,va_list args){
    if(!diagnostic_log[0])diagnostic_at=0;
    size_t at=diagnostic_at;
    int n=vsnprintf(diagnostic_log+at,sizeof(diagnostic_log)-at,format,args);
    CHECK(n>=0&&(unsigned)n+at+2<sizeof(diagnostic_log));diagnostic_log[at+(unsigned)n]='\n';diagnostic_log[at+(unsigned)n+1]=0;diagnostic_at=at+(unsigned)n+1;
}
void klog(const char *format,...){
    va_list args;va_start(args,format);waiting_lines++;diagnostic_append(format,args);va_end(args);
}
void w32_log_nowait(const char *format,...){
    size_t at=diagnostic_log[0]?diagnostic_at:0;
    va_list args;va_start(args,format);nowait_lines++;diagnostic_append(format,args);va_end(args);
    if(nowait_copy)CHECK(fwrite(diagnostic_log+at,1,diagnostic_at-at,nowait_copy)==diagnostic_at-at);
}
static unsigned log_count(const char *needle){
    unsigned n=0;for(const char *c=diagnostic_log;(c=strstr(c,needle));c++)n++;return n;
}
static struct proc_thread *new_win32_mode(struct process **p,int host){
    CHECK(!proc_prepare(proc_supervisor(),p));(*p)->personality=PROC_WIN32;(*p)->memory->win32=true;
    (*p)->w32_image=0x400000;proc_set_name(*p,"C:\\Games\\fixture.exe");
    if(host){const char *reason=0;CHECK(!w32_process_init(*p));CHECK(!w32_win16_host_prepare(*p,&reason));}
    struct proc_thread *t;CHECK(!proc_thread_prepare(*p,0x400000,0,0,0,0,0,true,&t));
    struct ciuki_w32_vm a=request(0x400000,4096,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_EXECUTE_READWRITE);CHECK(!w32_vm_alloc((*p)->memory,&a));
    (*p)->published=true;(*p)->state=PROC_LIVE;t->task->state=T_RUNNING;t->task->win32=true;g_current=t->task;return t;
}
static struct proc_thread *new_win32(struct process **p){return new_win32_mode(p,0);}
static void destroy_win32(struct process *p){g_current=&controller;proc_stop(p,p->raw_exit,0);proc_collect();}
static void fault_classes(void){
    const unsigned vectors[]={14,0,13,3,6,14,16,16,16,16,16,16,19};
    const uint32_t statuses[]={0xc0000005,0xc0000094,0xc0000096,0x80000003,0xc000001d,0xc00000fd,0xc0000090,0xc000008d,0xc000008e,0xc0000091,0xc0000093,0xc000008f,0xc00002b4};
    for(unsigned i=0;i<sizeof(vectors)/sizeof(*vectors);i++){
        struct process *p;struct proc_thread *t=new_win32(&p);
        uint8_t fp[512] __attribute__((aligned(16)));t->task->fpu_area=fp;memset(fp,0,sizeof(fp));
        g_cpu_fxsr=i==12;g_cpu_sse=g_cpu_fxsr;fpu_init();t->task->fpu_valid=true;
        if(i>=6&&i<12){put16(fp,0x40);put16(fp+4,(uint16_t)(1u<<(i-6)));}
        if(i==12){put16(fp,0x027f);put32(fp+24,1);}
        uint8_t halt=0xf4;CHECK(!ua_write(p->memory,0x400123,&halt,1));
        uint32_t stack=t->stack_base+t->stack_bytes-32;
        uint32_t words[8]={0,1,0xdeadbeef,3,4,5,6,7};CHECK(!ua_write(p->memory,stack,words,sizeof(words)));
        struct trap_frame tf={.vector=vectors[i],.eip=0x400123,.user_esp=stack,.eax=1,.ebx=2,.ecx=3,.edx=4,.esi=5,.edi=6,.ebp=7,.eflags=0x202,.cs=0x1b,.ds=0x23,.es=0x23,.fs=0x4b,.gs=0x23,.user_ss=0x23};
        uint32_t address=0xdead0000;
        if(i==5){
            address=t->stack_base+4096;t->stack_guard=address;
            CHECK(!ua_w32_change(p->memory,address,4096,W32_VM_ALLOC,W32_PAGE_READWRITE|W32_PAGE_GUARD,0,true));
        }
        w32_fault_count=w32_fault_head=0;expect_exit=true;
        if(!setjmp(exited)){w32_fault(&tf,address);CHECK(false);}expect_exit=false;
        CHECK(w32_fault_count==1);const struct ciuki_w32_fault *f=&w32_fault_queue[w32_fault_head];
        CHECK(f->code==statuses[i]&&f->eip==0x400123&&f->offset==0x123&&f->valid==255);
        CHECK(!strcmp(f->exe,"fixture.exe")&&!strcmp(f->module,"fixture.exe"));
        CHECK(f->registers[0]==1&&f->registers[6]==7&&f->registers[7]==stack&&!memcmp(f->stack,words,sizeof(words)));
        CHECK(p->raw_exit==(int32_t)statuses[i]&&p->w32->exit_reason==W32_EXIT_CRASH);
        fpu_task_release(t->task);g_current=&controller;proc_collect();diagnostic_log[0]=0;
    }
    puts("PASS AV/divide/privileged/breakpoint/illegal/guard-stack/x87-six/SSE fault Details and exception exit codes");
}
static void malformed_and_budgets(void){
    struct process *p;struct proc_thread *t=new_win32(&p);diagnostic_log[0]=0;w32_fault_head=w32_fault_count=0;
    struct ciuki_w32_context c={.eip=0x400123,.esp=0xfffffffc,.eax=0x11223344};
    w32_crash_capture(t,&c,0xc0000005,"C:\\Private\\fixture.dll",0x400000);
    CHECK(!w32_fault_queue[0].valid&&!strcmp(w32_fault_queue[0].module,"fixture.dll"));
    CHECK(strstr(diagnostic_log,"11223344")&&!strstr(diagnostic_log,"Private"));
    w32_crash_capture(t,&c,1,"duplicate",0);CHECK(w32_fault_count==1);
    uint32_t ldr=t->teb+600,entry=t->teb+680,wide=t->teb+800;p->w32_peb=t->teb+512;
    CHECK(!ua_write(p->memory,p->w32_peb+12,&ldr,4)&&!ua_write(p->memory,ldr+12,&entry,4));
    uint16_t dll[]={'s','a','f','e','.','d','l','l'};uint32_t row[13]={0};row[0]=ldr+12;row[6]=0x400000;row[8]=4096;row[11]=sizeof(dll);row[12]=wide;
    CHECK(!ua_write(p->memory,entry,row,sizeof(row))&&!ua_write(p->memory,wide,dll,sizeof(dll)));
    char found[64]="unknown";uint32_t found_base=0;diag_module(p,0x400123,found,&found_base);CHECK(!strcmp(found,"safe.dll")&&found_base==0x400000);
    uint32_t bad=0xfffffffc;CHECK(!ua_write(p->memory,p->w32_peb+12,&bad,4));strcpy(found,"unknown");diag_module(p,0x400123,found,&found_base);CHECK(!strcmp(found,"unknown"));
    struct ciuki_w32_report_args report={.header={1,sizeof(report),W32_REPORT,0},.action=W32_REPORT_CRASH,.code=0xc0000005,.context=t->teb+2048};
    report.code=0xc0000005;CHECK(!ua_write(p->memory,report.context,&c,sizeof(c))&&!w32_report_call(t,&report));
    report.action=W32_REPORT_NEXT;CHECK(w32_report_call(t,&report)==W32_STATUS_ACCESS_DENIED);
    report=(struct ciuki_w32_report_args){.header={1,sizeof(report),W32_REPORT,0},.action=W32_REPORT_NEXT,.buffer=t->teb+4096,.bytes=sizeof(struct ciuki_w32_fault)};
    CHECK(!w32_record_validate(&report,sizeof(report),false));
    p->personality=PROC_NATIVE;p->w32->service=W32_SERVICE_DESKTOP;fake_desktop_pid=p->pid;
    CHECK(!w32_report_call(t,&report)&&report.result==1);struct ciuki_w32_fault handoff;
    CHECK(!ua_read(p->memory,&handoff,report.buffer,sizeof(handoff))&&handoff.code==0xc0000005&&!handoff.valid);
    p->personality=PROC_WIN32;p->w32->service=0;fake_desktop_pid=0;
    struct ciuki_w32_diagnostic a={.kind=3};strcpy((char *)a.payload,"stub fixture.dll!Missing");
    for(unsigned i=0;i<80;i++)w32_diagnostic_record(t,&a);CHECK(p->w32->diagnostics->stub_count==1);
    a.kind=1;strcpy((char *)a.payload,"warning check=bounded module=C:\\Private\\fixture.dll");
    for(unsigned i=0;i<70;i++)w32_diagnostic_record(t,&a);
    CHECK(p->w32->diagnostics->warnings==64&&p->w32->diagnostics->suppressed==6);
    strcpy((char *)a.payload,"load check=missing-export module=fixture.dll");w32_diagnostic_record(t,&a);
    CHECK(strstr(diagnostic_log,"load check=missing-export")&&p->w32->diagnostics->suppressed==6);
    strcpy((char *)a.payload,"debug check=PRIVATE_USER_TEXT module=secret");w32_diagnostic_record(t,&a);
    CHECK(!strstr(diagnostic_log,"PRIVATE_USER_TEXT")&&!strstr(diagnostic_log,"Private"));
    uint32_t h;struct w32_object *o=w32_object_new(W32_OBJ_EVENT);CHECK(o&&!w32_handle_install(p,o,~0u,false,&h));CHECK(!w32_handle_close(p,h));w32_release(o);
    w32_diagnostic_exit(p);CHECK(strstr(diagnostic_log,"suppressed=6")&&strstr(diagnostic_log,"reason=crash")&&strstr(diagnostic_log,"peak_handles=1 threads=1"));
    size_t bytes=strlen(diagnostic_log);w32_diagnostic_exit(p);CHECK(bytes==strlen(diagnostic_log));
    destroy_win32(p);diagnostic_log[0]=0;puts("PASS malformed stack, dedup, 64 warnings plus suppression, redaction and lifecycle peaks");
}
static void io_and_refusals(void){
    struct process *p;struct proc_thread *t=new_win32(&p);struct w32_diagnostic_state *s=diag_state(p);CHECK(s);
    s->mask=W32_SHIM_BIT(W32_SH_IO_PIT)|W32_SHIM_BIT(W32_SH_IO_GAMEPORT)|W32_SHIM_BIT(W32_SH_FPU_CW);s->cw=0x037f;
    CHECK(w32_initial_cw(p)==0x037f&&w32_task_cw(t->task)==0x037f);
    struct trap_frame tf={.eax=0x12340000,.eip=0x400000,.edx=0x201};uint8_t dxin[]={0xec},latch[]={0xe6,0x43},counter[]={0xe4,0x40};
    CHECK(w32_io_emulate(t,&tf,dxin,1)&&tf.eax==0x123400ff&&tf.eip==0x400001);
    tf.eax=0;g_ticks=100;CHECK(w32_io_emulate(t,&tf,latch,2));uint16_t saved=s->pit_latch;
    CHECK(w32_io_emulate(t,&tf,counter,2)&&(tf.eax&255)==(saved&255));g_ticks=1;
    CHECK(w32_io_emulate(t,&tf,counter,2)&&(tf.eax&255)==saved>>8&&s->pit_last>=100*1193u);
    uint8_t bad[]={0xe4,0x60},word[]={0xed},prefix[]={0x66,0xec};uint32_t ip=tf.eip;
    CHECK(!w32_io_emulate(t,&tf,bad,2)&&!w32_io_emulate(t,&tf,word,1)&&!w32_io_emulate(t,&tf,prefix,2)&&tf.eip==ip);
    w32_fault_count=w32_fault_head=0;struct ciuki_file file;
    /* fx-inst-msi: Windows Installer images and packages are never refused
     * by name (no refusal record; any failure is the ordinary open error). */
    CHECK(w32_loader_open(p,"C:\\title.msi",&file)!=-ENOSYS&&w32_loader_open(p,"msiexec.exe",&file)!=-ENOSYS&&
          w32_loader_open(p,"MSI.DLL",&file)!=-ENOSYS&&w32_fault_count==0);
    for(unsigned i=2;i<=7;i++)w32_refusal_queue(p,i,"fixture.dll",i==2?5:193);
    CHECK(w32_fault_count==6);
    w32_fault_count=w32_fault_head=0;destroy_win32(p);diagnostic_log[0]=0;
    make_pe(pe_data,false);put32(pe_data+0x98+96+14*8,0x1000);put32(pe_data+0x98+100+14*8,16);
    struct ciuki_file f={pe_data,sizeof(pe_data),pe_read,0};struct w32_image im;CHECK(w32_pe_validate(&f,&im)==-ENOEXEC&&!strcmp(im.failure,"unsupported-runtime"));
    puts("PASS virtual PIT/gameport allowlist and monotonic latch, fpu policy, no MSI name refusal, driver/runtime/loader/server refusals");
}
/* G13 (ER-1, SY-8): a native program killed by a processor fault reaches the
 * desktop mailbox with its registers, stack words and faulting address. */
static void native_faults(void){
    struct process *p;CHECK(!proc_prepare(proc_supervisor(),&p));proc_set_name(p,"/Programs/Crash Test");
    struct proc_thread *t;CHECK(!proc_thread_prepare(p,0x400000,0,0,0,0,0,true,&t));
    p->published=true;p->state=PROC_LIVE;t->task->state=T_RUNNING;g_current=t->task;
    uint32_t stack=t->stack_base+t->stack_bytes-32;uint32_t words[8]={9,8,7,6,5,4,3,2};
    CHECK(!ua_write(p->memory,stack,words,sizeof(words)));
    struct trap_frame tf={.vector=14,.err=6,.eip=0x401234,.cs=0x1b,.user_esp=stack,.eax=1,.ebx=2,.ecx=3,.edx=4,.esi=5,.edi=6,.ebp=7,.eflags=0x10246};
    diagnostic_log[0]=0;w32_fault_count=w32_fault_head=0;
    fake_desktop_pid=0;native_fault_report(t,&tf,0x10);
    CHECK(!w32_fault_count&&strstr(diagnostic_log,"[fault] native")&&strstr(diagnostic_log,"vector=14")&&strstr(diagnostic_log,"eip=00401234"));
    fake_desktop_pid=2;native_fault_report(t,&tf,0x10);
    CHECK(w32_fault_count==1);const struct ciuki_w32_fault *f=&w32_fault_queue[w32_fault_head];
    CHECK(f->kind==W32_REPORT_NATIVE_FAULT&&f->pid==p->pid&&f->tid==t->tid&&f->code==(14u|6u<<8)&&f->eip==0x401234&&f->offset==0x10&&f->valid==255);
    CHECK(!strcmp(f->exe,"Crash_Test")&&!f->module[0]);
    CHECK(f->registers[0]==1&&f->registers[1]==2&&f->registers[2]==3&&f->registers[3]==4&&f->registers[4]==5&&f->registers[5]==6&&
        f->registers[6]==7&&f->registers[7]==stack&&f->registers[8]==0x10246&&!memcmp(f->stack,words,sizeof(words)));
    native_fault_report(t,&tf,0x10);CHECK(w32_fault_count==1);   /* one record per process */
    tf.user_esp=0xfffffffc;                                         /* unreadable stack: valid mask clear */
    struct process *q;CHECK(!proc_prepare(proc_supervisor(),&q));struct proc_thread *u;CHECK(!proc_thread_prepare(q,0x400000,0,0,0,0,0,true,&u));
    q->published=true;q->state=PROC_LIVE;
    native_fault_report(u,&tf,0);CHECK(w32_fault_count==2);
    f=&w32_fault_queue[(w32_fault_head+1)%16];CHECK(f->valid==0&&f->stack[0]==0&&f->registers[7]==0xfffffffc);
    tf.cs=8;tf.user_esp=stack;native_fault_report(u,&tf,0);CHECK(w32_fault_count==2);  /* kernel mode frame: ignored */
    tf.cs=0x1b;q->personality=PROC_WIN32;native_fault_report(u,&tf,0);CHECK(w32_fault_count==2);   /* Win32 has its own path */
    q->personality=PROC_NATIVE;w32_fault_count=w32_fault_head=0;
    for(unsigned i=0;i<16;i++){struct ciuki_w32_fault x={.kind=W32_REPORT_NATIVE_FAULT,.pid=5000+i};diag_enqueue(q,&x);}
    diagnostic_log[0]=0;native_fault_report(u,&tf,0);
    CHECK(w32_fault_count==16&&strstr(diagnostic_log,"dialog-queue-full"));
    w32_fault_count=w32_fault_head=0;
    g_current=&controller;proc_stop(q,0,0);proc_stop(p,0,0);proc_collect();fake_desktop_pid=0;diagnostic_log[0]=0;
    puts("PASS native fault record: registers, stack, address, vector/error packing, one per process, no desktop = log only");
}
static void win16_faults(void) {
    struct process *p;struct proc_thread *t=new_win32(&p);
    struct ciuki_w32_win16_fault guest={.version=1,.group=0xffffffff,.generation=0xffffffff,
        .vector=13,.error_code=0x782,.address=0xdead0000,.cs=0x87,.ss=0x8f,.ds=0x97,.es=0x9f,
        .segment=2,.thunk_ordinal=50};
    memcpy(guest.module,"FIXTURE",8);memcpy(guest.thunk_module,"KERNEL",7);
    struct ciuki_w32_context context={.eip=0x12345,.esp=0x18000,.eax=0xdeadbeef};
    struct ciuki_w32_report_args report={.header={1,sizeof(report),W32_REPORT,0},.action=W32_REPORT_WIN16_FAULT,
        .buffer=0x400100,.bytes=sizeof(guest),.context=0x400200,.code=0xc0000005};
    CHECK(!ua_write(p->memory,report.buffer,&guest,sizeof(guest)) && !ua_write(p->memory,report.context,&context,sizeof(context)));
    CHECK(w32_record_validate(&report,sizeof(report),false)==0);
    CHECK(w32_report_call(t,&report)==W32_STATUS_ACCESS_DENIED);
    destroy_win32(p);t=new_win32_mode(&p,1);
    CHECK(!ua_write(p->memory,report.buffer,&guest,sizeof(guest)) && !ua_write(p->memory,report.context,&context,sizeof(context)));
    w32_fault_count=w32_fault_head=0;CHECK(!w32_report_call(t,&report));
    CHECK(w32_fault_count==1 && p->w32->exit_reason==W32_EXIT_CRASH);
    CHECK(w32_fault_queue[0].eip==0x12345 && w32_fault_queue[0].registers[7]==0x18000 && w32_fault_queue[0].registers[0]==0xdeadbeef);
    w32_fault_count=w32_fault_head=0;destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS Win16 fault transport: authority, record validation, full USE32 EIP/ESP and crash cleanup");
}
static void ui_evidence(void){
    struct process *p;struct proc_thread *t=new_win32(&p);diagnostic_log[0]=0;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_UI};
    struct ciuki_w32_ui_diagnostic ui={.event=CIUKI_W32_UI_MESSAGE|CIUKI_W32_UI_RESULT,.hwnd=0x1234,.buttons=(1u<<6)|(1u<<7),.result=7};
    memset(ui.title,'T',sizeof(ui.title));memset(ui.text,'x',sizeof(ui.text));ui.text[3]='\n';ui.text[4]='"';ui.text[5]='\\';
    memcpy(a.payload,&ui,sizeof(ui));CHECK(!w32_record_validate(&a,sizeof(a),true));
    a.pid=99;CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);a.pid=0;
    w32_diagnostic_record(t,&a);
    CHECK(strstr(diagnostic_log,"api=MessageBox") && strstr(diagnostic_log,"hwnd=00001234"));
    CHECK(strstr(diagnostic_log,"buttons=000000c0 result=7") && strstr(diagnostic_log,"xxx   xxx"));
    CHECK(strchr(diagnostic_log,'\n')==diagnostic_log+strlen(diagnostic_log)-1);
    ui.event=CIUKI_W32_UI_DIALOG;ui.result=0;memcpy(a.payload,&ui,sizeof(ui));
    w32_diagnostic_record(t,&a);CHECK(strstr(diagnostic_log,"api=DialogBox") && strstr(diagnostic_log,"result=pending"));
    ui.event=CIUKI_W32_UI_DIALOG|CIUKI_W32_UI_RESULT;ui.result=0x80000000u;memcpy(a.payload,&ui,sizeof(ui));
    w32_diagnostic_record(t,&a);CHECK(strstr(diagnostic_log,"result=-2147483648"));
    struct w32_diagnostic_state *state=p->w32->diagnostics;
    for(unsigned i=0;i<140;i++){diagnostic_log[0]=0;w32_diagnostic_record(t,&a);}
    CHECK(state->ui_dialogs==129);CHECK(!diagnostic_log[0]);
    ui.event=CIUKI_W32_UI_SHOW;strcpy(ui.text,"#32770");memcpy(a.payload,&ui,sizeof(ui));
    diagnostic_log[0]=0;w32_diagnostic_record(t,&a);CHECK(strstr(diagnostic_log,"class=\"#32770\""));
    ui.event=CIUKI_W32_UI_DESTROY;memcpy(a.payload,&ui,sizeof(ui));
    diagnostic_log[0]=0;w32_diagnostic_record(t,&a);CHECK(strstr(diagnostic_log,"event=destroy"));
    for(unsigned i=2;i<512;i++){diagnostic_log[0]=0;w32_diagnostic_record(t,&a);}
    diagnostic_log[0]=0;w32_diagnostic_record(t,&a);CHECK(strstr(diagnostic_log,"category=window suppressed"));
    diagnostic_log[0]=0;w32_diagnostic_record(t,&a);CHECK(!diagnostic_log[0] && state->ui_windows==513);
    ui.event=0;memcpy(a.payload,&ui,sizeof(ui));CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);
    destroy_win32(p);diagnostic_log[0]=0;
    t=new_win32(&p);ui.event=CIUKI_W32_UI_CREATE;memcpy(a.payload,&ui,sizeof(ui));w32_diagnostic_record(t,&a);
    CHECK(strstr(diagnostic_log,"api=CreateDialog") && p->w32->diagnostics->ui_dialogs==1);
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS typed UI evidence: 160 bytes, full arrays, one sanitized line, kernel PID, independent 128/512 process caps and lifecycle reset");
}
/* fx-gamesquit round 4: the loader's record of a module placed away from
 * its preferred base (sdk/win32/ldr/loader.c module_record). The kernel
 * writes it only for a range the caller maps itself, with exact hex fields,
 * at most 64 per process plus one suppression line. */
static void module_records(void){
    struct process *p;struct proc_thread *t=new_win32(&p);diagnostic_log[0]=0;
    struct ciuki_w32_diagnostic a={.kind=1};
    strcpy((char *)a.payload,"module check=relocated:7d000000:00400000:00001000 module=C:\\Private\\comcat.dll");
    w32_diagnostic_record(t,&a);
    char expect[160];snprintf(expect,sizeof(expect),"[win32] module pid=%u name=comcat.dll preferred=7d000000 base=00400000 size=00001000\n",p->pid);
    CHECK(!strcmp(diagnostic_log,expect));
    static const char *const refused[]={
        "module check=relocated:7d000000:00500000:00001000 module=a.dll",     /* not mapped by the caller */
        "module check=relocated:7d000000:00400000:00002000 module=a.dll",     /* larger than the mapping */
        "module check=relocated:00400000:00400000:00001000 module=a.dll",     /* not relocated */
        "module check=relocated:7d000000:00400000:00000000 module=a.dll",     /* empty */
        "module check=relocated:7D000000:00400000:00001000 module=a.dll",     /* not the loader's digits */
        "module check=relocated:7d000000:00400000:0001000 module=a.dll",      /* short field */
        "module check=relocated:7d000000:00400000:00001000:0 module=a.dll",   /* trailing field */
        "module check=relocated:7d000000:00400800:00000800 module=a.dll",     /* not a page base */
        "module check=moved:7d000000:00400000:00001000 module=a.dll",
    };
    for(unsigned i=0;i<sizeof(refused)/sizeof(*refused);i++){
        diagnostic_log[0]=0;strcpy((char *)a.payload,refused[i]);w32_diagnostic_record(t,&a);CHECK(!diagnostic_log[0]);
    }
    strcpy((char *)a.payload,"module check=relocated:7d000000:00400000:00001000 module=b.dll");
    for(unsigned i=1;i<70;i++){diagnostic_log[0]=0;w32_diagnostic_record(t,&a);CHECK((i<64)==!!strstr(diagnostic_log,"name=b.dll"));}
    CHECK(p->w32->diagnostics->modules==65);
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS module records: relocated bases of the caller's own mappings, exact fields, 64 per process");
}
/* fx-dplaylan round 4: wsock32's record of a failing call ("SITE:ERROR",
 * sdk/win32/offline/wsock.c fail_at): exact line, wsock32 only, a decimal
 * error, 64 per process and one suppression line. */
static void winsock_records(void){
    struct process *p;struct proc_thread *t=new_win32(&p);diagnostic_log[0]=0;
    struct ciuki_w32_diagnostic a={.kind=1};
    strcpy((char *)a.payload,"winsock check=overlapped_io:10040 module=wsock32.dll");
    w32_diagnostic_record(t,&a);
    char expect[160];snprintf(expect,sizeof(expect),"[win32] winsock pid=%u tid=%u site=overlapped_io error=10040\n",p->pid,t->tid);
    CHECK(!strcmp(diagnostic_log,expect));
    static const char *const refused[]={
        "winsock check=overlapped_io module=wsock32.dll",        /* no error */
        "winsock check=:10040 module=wsock32.dll",               /* no site */
        "winsock check=overlapped_io: module=wsock32.dll",       /* empty error */
        "winsock check=overlapped_io:10x40 module=wsock32.dll",  /* not decimal */
        "winsock check=overlapped_io:10040 module=dplayx.dll",   /* not wsock32 */
        "winsock check=bad\"name:1 module=wsock32.dll",          /* not a token */
    };
    for(unsigned i=0;i<sizeof(refused)/sizeof(*refused);i++){
        diagnostic_log[0]=0;strcpy((char *)a.payload,refused[i]);w32_diagnostic_record(t,&a);CHECK(!diagnostic_log[0]);
    }
    strcpy((char *)a.payload,"winsock check=addressed:10061 module=wsock32.dll");
    for(unsigned i=1;i<70;i++){
        diagnostic_log[0]=0;w32_diagnostic_record(t,&a);
        CHECK((i<64)==!!strstr(diagnostic_log,"site=addressed error=10061"));
        CHECK((i==64)==!!strstr(diagnostic_log," suppressed"));
        CHECK((i>64)==!diagnostic_log[0]);
    }
    CHECK(p->w32->diagnostics->winsock==65);
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS winsock records: failing wsock32 call site and error, exact fields, 64 per process and one suppression line");
}
/* fx-oopcom: a reused Wine DLL's ERR/FIXME site (sdk/win32/ntdll/wine_debug.c): class, channel, function, never
 * the message text; err/fixme only, tokens only, 64 per process and one suppression line. */
static void wine_records(void){
    struct process *p;struct proc_thread *t=new_win32(&p);diagnostic_log[0]=0;
    struct ciuki_w32_diagnostic a={.kind=1};
    strcpy((char *)a.payload,"wine check=err:start_rpcss module=ole");
    w32_diagnostic_record(t,&a);
    char expect[160];snprintf(expect,sizeof(expect),"[win32] wine pid=%u tid=%u class=err channel=ole function=start_rpcss\n",p->pid,t->tid);
    CHECK(!strcmp(diagnostic_log,expect));
    static const char *const refused[]={
        "wine check=start_rpcss module=ole",          /* no class */
        "wine check=err: module=ole",                 /* no function */
        "wine check=warn:create_server module=ole",   /* WARN is not recorded */
        "wine check=trace:x module=ole",              /* nor TRACE */
        "wine check=err:a\"b module=ole",             /* not a token */
        "wine check=err:Failed to start module=ole",  /* text never fits the grammar */
    };
    for(unsigned i=0;i<sizeof(refused)/sizeof(*refused);i++){
        diagnostic_log[0]=0;strcpy((char *)a.payload,refused[i]);w32_diagnostic_record(t,&a);CHECK(!diagnostic_log[0]);
    }
    strcpy((char *)a.payload,"wine check=fixme:CoGetCallContext module=ole");
    for(unsigned i=1;i<70;i++){
        diagnostic_log[0]=0;w32_diagnostic_record(t,&a);
        CHECK((i<64)==!!strstr(diagnostic_log,"class=fixme channel=ole function=CoGetCallContext"));
        CHECK((i==64)==!!strstr(diagnostic_log," suppressed"));
        CHECK((i>64)==!diagnostic_log[0]);
    }
    CHECK(p->w32->diagnostics->wine==65);
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS wine records: class, channel and function of a Wine ERR/FIXME, never its text, 64 per process");
}
/* fx-gtad3d: a WineD3D adapter-creation WARN/ERR's sanitized text (sdk/win32/ntdll/wine_debug.c wine_text_record):
 * err or warn, the d3d or winediag channel, a function and a text token; 32 per process and one suppression line.
 * Round 2 (review r1 finding 1): the record prints a line of the kernel's table (diagnostics.c wine_text_lines) and
 * the message's numbers, never the received text; a text that is no line is "unlisted". */
static void wine_text_case(struct proc_thread *t,struct ciuki_w32_diagnostic *a,const char *payload,const char *tail){
    diagnostic_log[0]=0;strcpy((char *)a->payload,payload);w32_diagnostic_record(t,a);
    char expect[300];snprintf(expect,sizeof(expect),"[win32] wine-text pid=%u tid=%u %s\n",t->process->pid,t->tid,tail);
    if(strcmp(diagnostic_log,expect)){printf("payload: %s\nlog:    %sexpect: %s",payload,diagnostic_log,expect);CHECK(0);}
}
static void wine_text_records(void){
    struct process *p;struct proc_thread *t=new_win32(&p);diagnostic_log[0]=0;
    /* A synthetic relocated module with only the stack-moving instructions
     * of the three routines. No CRT image is needed by this fixture. */
    struct w32_diagnostic_state *diag=diag_state(p);
    CHECK(diag && !diag->profile_modules);
    struct w32_profile_modules *modules=w32_alloc(sizeof(*modules));
    CHECK(modules);
    diag->profile_modules=modules;
    modules->count=1;
    strcpy(modules->entries[0].name,"MSVCRT.DLL");
    modules->entries[0].base=0x10000000;
    modules->entries[0].bytes=0x50000;
    struct ciuki_w32_vm region=request(0x10040000,65536,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(p->memory,&region));
    CHECK(!w32_profile_crt(p->pid));
    CHECK(!ua_write(p->memory,0x1004c180,"\x66\x90\x55\x89\xe5\x5d\xe9\xc5\x0e\0\0",11));
    CHECK(!ua_write(p->memory,0x1004ced0,"\x66\x90\x55\x89\xe5\x53\x57\x56\x83\xec\x20",11));
    CHECK(!ua_write(p->memory,0x1004d03c,"\x83\xc4\x20\x5e\x5f\x5b\x5d\xc3",8));
    CHECK(!ua_write(p->memory,0x1004d05d,"\x55\x89\xe5\x53\x57\x56\x83\xec\x1c",9));
    CHECK(!ua_write(p->memory,0x1004d2ac,"\x83\xc4\x1c\x5e\x5f\x5b\x5d\xc3",8));
    /* fx-gtaload: the four CRT rows diagnostics.c added (review r1 of fx-gtatexenv, Low 4). */
    CHECK(!ua_write(p->memory,0x10048218,"\x56\x57\x8b\x7c\x24\x0c\x8b\x74\x24\x10",10));
    CHECK(!ua_write(p->memory,0x100482ee,"\x8b\x44\x24\x0c\x5f\x5e\xc3",7));
    CHECK(!ua_write(p->memory,0x10048400,"\x8b\x44\x24\x0c\x5f\x5e\xc3",7));
    CHECK(!ua_write(p->memory,0x1004d057,"\x0f\x85\xbb\xb1\xff\xff",6));
    CHECK(w32_profile_crt(p->pid)==0x10000000 && !w32_profile_crt(p->pid+1));
    uint32_t word=0,caller=0x00400123;
    CHECK(!ua_write(p->memory,0x400ffc,&caller,4));
    CHECK(ua_profile_word(p->memory,0x400ffc,&word) && word==caller);
    CHECK(!ua_profile_word(p->memory,0x400ffe,&word) && !ua_profile_word(p->memory,0x401000,&word));
    CHECK(!ua_profile_word(p->memory,0xc0000000,&word));
    uint32_t *leaf=pte(p->memory,0x400ffc,false),saved=*leaf;
    *leaf=saved|PTE_SHARED;CHECK(!ua_profile_word(p->memory,0x400ffc,&word));
    *leaf=saved&~PTE_U;CHECK(!ua_profile_word(p->memory,0x400ffc,&word));
    *leaf=saved&~PTE_P;CHECK(!ua_profile_word(p->memory,0x400ffc,&word));
    *leaf=saved;
    puts("PASS relocated CRT identification and no-fault private return word");
    struct ciuki_w32_diagnostic a={.kind=1};
    /* This path is independent of the adapter text budget. A format or
     * operation change must survive numeric folding in the generic sink. */
    /* fx-gtatexenv: the last word is the GL environment the draw applied
     * (wined3d_ffp_legacy_texenv_draw): only 0, GL_ADD, GL_REPLACE,
     * GL_MODULATE or GL_DECAL; the 14-word form before it is refused. */
    const char *old_shape="d3d-texenv check=00000000:00000004:00000002:00000001:00000002:00000002:00000001:"
                          "31545844:00000001:00000000:00000000:00000001:00000000:8876081e module=wined3d.dll";
    diagnostic_log[0]=0;
    strcpy((char *)a.payload,old_shape);
    w32_diagnostic_record(t,&a);
    const char *bad_mode="d3d-texenv check=00000000:00000004:00000002:00000001:00000002:00000002:00000001:"
                         "31545844:00000001:00000000:00000000:00000001:00000000:8876081e:00008570 module=wined3d.dll";
    strcpy((char *)a.payload,bad_mode);
    w32_diagnostic_record(t,&a);
    CHECK(!log_count("class=warn"));
    const char *rejected="d3d-texenv check=00000000:00000004:00000002:00000001:00000002:00000002:00000001:"
                         "31545844:00000001:00000000:00000000:00000001:00000000:8876081e:00002100 module=wined3d.dll";
    strcpy((char *)a.payload,rejected);
    for(unsigned i=0;i<34;i++) w32_diagnostic_record(t,&a);
    CHECK(log_count("class=warn stage=0 color=4:2:1 alpha=2:2:1 d3dformat=31545844 has_alpha=1 key=0 blend=0 test=1 rt_alpha=0 hr=8876081e applied=2100")==32);
    diagnostic_log[0]=0;
    const char *created="d3d-created check=000003e8:00000015:00000010:00000004:00000001 module=wined3d.dll";
    strcpy((char *)a.payload,created);
    for(unsigned i=0;i<81;i++) w32_diagnostic_record(t,&a);
    CHECK(log_count("ms=1000 d3dformat=00000015 count=16 bytes=4294967300")==80);
    uint64_t ticks=g_ticks;
    g_ticks+=1000;
    w32_diagnostic_record(t,&a);
    CHECK(log_count("texture-created")==81);
    g_ticks=ticks;
    diagnostic_log[0]=0;
    strcpy((char *)a.payload,"d3d-created check=000003e8:00000015:00000010:00000004:00000001 module=other.dll");
    w32_diagnostic_record(t,&a);
    strcpy((char *)a.payload,"d3d-created check=000003e8:00000015:00000010:00000004:private module=wined3d.dll");
    w32_diagnostic_record(t,&a);
    CHECK(!diagnostic_log[0]);
    puts("PASS WineD3D numeric texture diagnostics, budgets and 64-bit totals");
    static const char *const cases[][2]={
        /* The T23 trial's lines (boot 187). */
        {"wine-text check=warn:wined3d_adapter_gl_init:No_suitable_pixel_formats_found. module=d3d",
         "class=warn channel=d3d function=wined3d_adapter_gl_init message=No_suitable_pixel_formats_found. values=0:0:0"},
        {"wine-text check=err:wined3d_adapter_gl_init:You_are_using_the_backbuffer_for_offscreen_rendering._This_is_"
         "unsupported_and_will_be_removed_in_a_future_version. module=winediag",
         "class=err channel=winediag function=wined3d_adapter_gl_init message=You_are_using_the_backbuffer_for_"
         "offscreen_rendering._This_is_unsupported_and_will_be_removed_in_a_future_version. values=0:0:0"},
        /* Numbers: hexadecimal with and without 0x, decimal, negative, three of them. */
        {"wine-text check=err:wined3d_adapter_gl_init:Failed_to_get_a_GL_context_for_adapter_0x0012ff40. module=d3d",
         "class=err channel=d3d function=wined3d_adapter_gl_init message=Failed_to_get_a_GL_context_for_adapter_$. "
         "values=12ff40:0:0"},
        {"wine-text check=warn:wined3d_adapter_init_gl_caps:OpenGL_version_1.3_too_low_limiting_GLSL_version_to_1.30. module=d3d",
         "class=warn channel=d3d function=wined3d_adapter_init_gl_caps message=OpenGL_version_#.#_too_low_limiting_GLSL_"
         "version_to_1.30. values=1:3:0"},
        {"wine-text check=warn:wined3d_adapter_init_gl_caps:Unexpected_device_count_-1. module=d3d",
         "class=warn channel=d3d function=wined3d_adapter_init_gl_caps message=Unexpected_device_count_#. values=ffffffff:0:0"},
        {"wine-text check=err:wined3d_driver_info_init:No_driver_version_info_found_for_device_8086_3582_driver_model_0x5. module=d3d",
         "class=err channel=d3d function=wined3d_driver_info_init message=No_driver_version_info_found_for_device_$_$_"
         "driver_model_$. values=8086:3582:5"},
        {"wine-text check=warn:wined3d_create:Failed_to_initialize_wined3d_object_hr_0x8876086A. module=d3d",
         "class=warn channel=d3d function=wined3d_create message=Failed_to_initialize_wined3d_object_hr_$. values=8876086a:0:0"},
        /* A string conversion is matched, never printed. */
        {"wine-text check=err:wined3d_adapter_create_output:Failed_to_initialise_output_._DISPLAY1_hr_0x80004005. module=d3d",
         "class=err channel=d3d function=wined3d_adapter_create_output message=Failed_to_initialise_output*hr_$. "
         "values=80004005:0:0"},
        {"wine-text check=err:wined3d_adapter_create_output:Failed_to_initialise_output_C_Users_Mario_segreto_hr_0x1. module=d3d",
         "class=err channel=d3d function=wined3d_adapter_create_output message=Failed_to_initialise_output*hr_$. values=1:0:0"},
        {"wine-text check=err:wined3d_parse_gl_version:Invalid_OpenGL_version_string. module=d3d",
         "class=err channel=d3d function=wined3d_parse_gl_version message=Invalid_OpenGL_version_string*. values=0:0:0"},
        {"wine-text check=warn:wined3d_adapter_find_fill_offset:Using_a_filling_convention_fixup_offset_of_-1_0.500000. module=d3d",
         "class=warn channel=d3d function=wined3d_adapter_find_fill_offset message=Using_a_filling_convention_fixup_"
         "offset_of_-1*. values=0:0:0"},
        /* No line of the site: unlisted, without the text. A cut line, another
         * class or channel, a number where a word is, a program's text. */
        {"wine-text check=err:wined3d_adapter_gl_init:You_are_using_the_backbuffer module=winediag",
         "class=err channel=winediag function=wined3d_adapter_gl_init message=unlisted values=0:0:0"},
        {"wine-text check=err:wined3d_adapter_gl_init:No_suitable_pixel_formats_found. module=d3d",
         "class=err channel=d3d function=wined3d_adapter_gl_init message=unlisted values=0:0:0"},
        {"wine-text check=warn:wined3d_adapter_gl_init:No_suitable_pixel_formats_found. module=winediag",
         "class=warn channel=winediag function=wined3d_adapter_gl_init message=unlisted values=0:0:0"},
        {"wine-text check=err:wined3d_adapter_gl_init:Failed_to_get_a_GL_context_for_adapter_Mario. module=d3d",
         "class=err channel=d3d function=wined3d_adapter_gl_init message=unlisted values=0:0:0"},
        {"wine-text check=err:wined3d_adapter_gl_init:C_Games_Mario_save.dat module=d3d",
         "class=err channel=d3d function=wined3d_adapter_gl_init message=unlisted values=0:0:0"},
        {"wine-text check=warn:wined3d_adapter_gl_init:No_suitable_pixel_formats_found._Mario module=d3d",
         "class=warn channel=d3d function=wined3d_adapter_gl_init message=unlisted values=0:0:0"},
    };
    for(unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++){
        wine_text_case(t,&a,cases[i][0],cases[i][1]);
        CHECK(!strstr(diagnostic_log,"Mario")&&!strstr(diagnostic_log,"segreto")&&!strstr(diagnostic_log,"DISPLAY1"));
    }
    static const char *const refused[]={
        "wine-text check=warn:wined3d_adapter_gl_init module=d3d",      /* no text */
        "wine-text check=warn::text module=d3d",                         /* no function */
        "wine-text check=fixme:f:text module=d3d",                       /* FIXME keeps its class record only */
        "wine-text check=trace:f:text module=d3d",
        "wine-text check=warn:f:text module=ole",                        /* only WineD3D's channels */
        "wine-text check=warn:wined3d_adapter_gl_init:No_suitable_pixel_formats_found. module=ole",
        "wine-text check=warn:f:No suitable module=d3d",                 /* spaces never fit the grammar */
        "wine-text check=warn:f:a\"b module=d3d",                        /* not a token */
        "wine-text check=warn:CreateFileA:C_Users_Mario module=d3d",     /* not an adapter-creation site */
        "wine-text check=warn:wined3d_adapter_gl_ini:No_suitable_pixel_formats_found. module=d3d",
    };
    for(unsigned i=0;i<sizeof(refused)/sizeof(*refused);i++){
        diagnostic_log[0]=0;strcpy((char *)a.payload,refused[i]);w32_diagnostic_record(t,&a);CHECK(!diagnostic_log[0]);
    }
    unsigned recorded=sizeof(cases)/sizeof(*cases);
    CHECK(p->w32->diagnostics->wine_text==recorded);
    strcpy((char *)a.payload,"wine-text check=warn:wined3d_adapter_init_gl_caps:WGL_extensions_not_supported. module=d3d");
    for(unsigned i=recorded;i<40;i++){
        diagnostic_log[0]=0;w32_diagnostic_record(t,&a);
        CHECK((i<32)==!!strstr(diagnostic_log,"message=WGL_extensions_not_supported. values=0:0:0"));
        CHECK((i==32)==!!strstr(diagnostic_log," suppressed"));
        CHECK((i>32)==!diagnostic_log[0]);
    }
    CHECK(p->w32->diagnostics->wine_text==33 && !p->w32->diagnostics->wine);
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS wine-text records: class, channel, function and the table line (with its numbers) of a WineD3D "
         "adapter-creation WARN/ERR, never the received text; unlisted otherwise; 32 per process");
}
/* fx-gtamenu: a DirectInput device call (sdk/win32/input/directinput.c di_record): the kernel's API name and
 * five numbers; 64 per process and one suppression line; nothing else from dinput.dll or another module. */
static void dinput_records(void){
    struct process *p;struct proc_thread *t=new_win32(&p);diagnostic_log[0]=0;
    struct ciuki_w32_diagnostic a={.kind=1};
    static const char *const cases[][2]={
        {"dinput check=CreateDevice:1:800:0:1:0 module=dinput.dll","api=CreateDevice device=1 arg=800 result=00000000 calls=1 extra=0"},
        {"dinput check=SetCooperativeLevel:1:6:0:1:0 module=dinput.dll","api=SetCooperativeLevel device=1 arg=6 result=00000000 calls=1 extra=0"},
        {"dinput check=Acquire:1:6:80070005:1d:2 module=dinput.dll","api=Acquire device=1 arg=6 result=80070005 calls=29 extra=2"},
        {"dinput check=GetDeviceState:1:14:8007001e:3:0 module=dinput.dll","api=GetDeviceState device=1 arg=14 result=8007001e calls=3 extra=0"},
        {"dinput check=FirstInput:1:1:0:5:3 module=dinput.dll","api=FirstInput device=1 arg=1 result=00000000 calls=5 extra=3"},
        {"dinput check=Pointer:1:1:0:1:1 module=dinput.dll","api=Pointer device=1 arg=1 result=00000000 calls=1 extra=1"},
    };
    for(unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++){
        diagnostic_log[0]=0;strcpy((char *)a.payload,cases[i][0]);w32_diagnostic_record(t,&a);
        char expect[240];snprintf(expect,sizeof(expect),"[win32] dinput pid=%u tid=%u %s\n",p->pid,t->tid,cases[i][1]);
        if(strcmp(diagnostic_log,expect)){printf("payload: %s\nlog:    %sexpect: %s",cases[i][0],diagnostic_log,expect);CHECK(0);}
    }
    static const char *const refused[]={
        "dinput check=Acquire:1:6:0:1:0 module=user32.dll",        /* not dinput.dll */
        "dinput check=Poll:1:6:0:1:0 module=dinput.dll",           /* not a call of the table */
        "dinput check=Acquire:1:6:0:1 module=dinput.dll",          /* four numbers */
        "dinput check=Acquire:1:6:0:1:0:0 module=dinput.dll",      /* six */
        "dinput check=Acquire:1:6:0:1:123456789 module=dinput.dll",/* nine digits */
        "dinput check=Acquire:1:6:0:1:A module=dinput.dll",        /* upper case */
        "dinput check=Acquire:1::0:1:0 module=dinput.dll",         /* empty number */
        "dinput check=Acquire:1:secret:0:1:0 module=dinput.dll",
        "dinput check=Acquire module=dinput.dll",
    };
    for(unsigned i=0;i<sizeof(refused)/sizeof(*refused);i++){
        diagnostic_log[0]=0;strcpy((char *)a.payload,refused[i]);w32_diagnostic_record(t,&a);CHECK(!diagnostic_log[0]);
    }
    unsigned recorded=sizeof(cases)/sizeof(*cases);
    CHECK(p->w32->diagnostics->dinput==recorded);
    strcpy((char *)a.payload,"dinput check=GetDeviceData:2:10:0:1:0 module=dinput.dll");
    for(unsigned i=recorded;i<70;i++){
        diagnostic_log[0]=0;w32_diagnostic_record(t,&a);
        CHECK((i<64)==!!strstr(diagnostic_log,"api=GetDeviceData device=2 arg=10 result=00000000 calls=1 extra=0"));
        CHECK((i==64)==!!strstr(diagnostic_log," suppressed"));
        CHECK((i>64)==!diagnostic_log[0]);
    }
    CHECK(p->w32->diagnostics->dinput==65);
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS fx-gtamenu dinput records: a DirectInput device call as the kernel's API name and five numbers, 64 per process");
}
/* fx-gtad3d round 2 (review r1 finding 3): an IDirect3D8/9 answer (Wine 9 d3d8/d3d9 directx.c, platform patch
 * d3d8_ciuki_query): the kernel's API name and nine numbers; 128 per process and one suppression line. */
static void d3d_query_records(void){
    struct process *p;struct proc_thread *t=new_win32(&p);diagnostic_log[0]=0;
    struct ciuki_w32_diagnostic a={.kind=1};
    static const char *const cases[][2]={
        {"d3d-query check=GetAdapterDisplayMode:0:0:0:0:0:400:300:3c:16 module=d3d8.dll",
         "version=8 api=GetAdapterDisplayMode adapter=0 args=0:0:0 result=00000000 values=400:300:3c:16"},
        {"d3d-query check=GetAdapterModeCount:0:0:0:0:14:0:0:0:0 module=d3d8.dll",
         "version=8 api=GetAdapterModeCount adapter=0 args=0:0:0 result=00000014 values=0:0:0:0"},
        {"d3d-query check=GetDeviceCaps:0:1:0:0:8876086a:0:0:0:0 module=d3d8.dll",
         "version=8 api=GetDeviceCaps adapter=0 args=1:0:0 result=8876086a values=0:0:0:0"},
        {"d3d-query check=CreateDevice:0:1:40:16:0:280:1e0:1:50 module=d3d9.dll",
         "version=9 api=CreateDevice adapter=0 args=1:40:16 result=00000000 values=280:1e0:1:50"},
        {"d3d-query check=GetAdapterIdentifier:1:2:0:0:0:53338d03:ffffffff:40014:a0d79 module=d3d9.dll",
         "version=9 api=GetAdapterIdentifier adapter=1 args=2:0:0 result=00000000 values=53338d03:ffffffff:40014:a0d79"},
        /* fx-gtatexconv: the IDirect3DDevice8 failures (d3d8 device.c and texture.c, platform patch
         * d3d8_ciuki_device_failure): a 256x256 A8R8G8B8 managed texture, a read-only lock of its
         * level 2, a lost device. */
        {"d3d-query check=CreateTexture:0:1000100:9:15:8007000e:0:1:0:0 module=d3d8.dll",
         "version=8 api=CreateTexture adapter=0 args=1000100:9:15 result=8007000e values=0:1:0:0"},
        {"d3d-query check=LockRect:0:2:10:0:8876086c:15:400040:1:0 module=d3d8.dll",
         "version=8 api=LockRect adapter=0 args=2:10:0 result=8876086c values=15:400040:1:0"},
        {"d3d-query check=TestCooperativeLevel:0:0:0:0:88760868:1:0:0:0 module=d3d8.dll",
         "version=8 api=TestCooperativeLevel adapter=0 args=0:0:0 result=88760868 values=1:0:0:0"},
        {"d3d-query check=Present:0:0:0:0:88760868:1:0:0:0 module=d3d8.dll",
         "version=8 api=Present adapter=0 args=0:0:0 result=88760868 values=1:0:0:0"},
    };
    for(unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++){
        diagnostic_log[0]=0;strcpy((char *)a.payload,cases[i][0]);w32_diagnostic_record(t,&a);
        char expect[240];snprintf(expect,sizeof(expect),"[win32] d3d-query pid=%u tid=%u %s\n",p->pid,t->tid,cases[i][1]);
        if(strcmp(diagnostic_log,expect)){printf("payload: %s\nlog:    %sexpect: %s",cases[i][0],diagnostic_log,expect);CHECK(0);}
    }
    static const char *const refused[]={
        "d3d-query check=GetAdapterDisplayMode:0:0:0:0:0:400:300:3c:16 module=ddraw.dll",   /* not d3d8/d3d9 */
        "d3d-query check=Mario:0:0:0:0:0:400:300:3c:16 module=d3d8.dll",                    /* not a query of the table */
        "d3d-query check=GetAdapterDisplayMode:0:0:0:0:0:400:300:3C:16 module=d3d8.dll",    /* upper-case digit */
        "d3d-query check=GetAdapterDisplayMode:0:0:0:0:0:400:300:3c:123456789 module=d3d8.dll", /* nine digits */
        "d3d-query check=GetAdapterDisplayMode:0:0:0:0:0:400:300:3c module=d3d8.dll",       /* eight numbers */
        "d3d-query check=GetAdapterDisplayMode:0:0:0:0:0:400:300:3c:16:0 module=d3d8.dll",  /* ten */
        "d3d-query check=GetAdapterDisplayMode:0:0:0:0:0:400::3c:16 module=d3d8.dll",       /* empty number */
        "d3d-query check=GetAdapterDisplayMode:0:0:0:0:0:400:segreto:3c:16 module=d3d8.dll",
        "d3d-query check=GetAdapterDisplayMode module=d3d8.dll",
    };
    for(unsigned i=0;i<sizeof(refused)/sizeof(*refused);i++){
        diagnostic_log[0]=0;strcpy((char *)a.payload,refused[i]);w32_diagnostic_record(t,&a);CHECK(!diagnostic_log[0]);
    }
    unsigned recorded=sizeof(cases)/sizeof(*cases);
    CHECK(p->w32->diagnostics->d3d_query==recorded);
    strcpy((char *)a.payload,"d3d-query check=EnumAdapterModes:0:5:0:0:0:280:1e0:3c:16 module=d3d8.dll");
    for(unsigned i=recorded;i<140;i++){
        diagnostic_log[0]=0;w32_diagnostic_record(t,&a);
        CHECK((i<128)==!!strstr(diagnostic_log,"api=EnumAdapterModes adapter=0 args=5:0:0 result=00000000 values=280:1e0:3c:16"));
        CHECK((i==128)==!!strstr(diagnostic_log," suppressed"));
        CHECK((i>128)==!diagnostic_log[0]);
    }
    CHECK(p->w32->diagnostics->d3d_query==129);
    /* fx-gtad3d round 3 (review r2 finding 3): after the 128, the deciding
     * answers keep 16 records: GetDeviceCaps, CreateDevice, a failed
     * HRESULT, no adapter or no mode. A successful check or a non-zero count
     * stays suppressed. */
    static const char *const deciding[]={
        "d3d-query check=GetDeviceCaps:0:1:0:0:0:%x:0:0:0 module=d3d8.dll",
        "d3d-query check=CreateDevice:0:1:40:%x:0:280:1e0:1:50 module=d3d8.dll",
        "d3d-query check=CheckDeviceFormat:0:1:16:%x:8876086a:1:3:0:0 module=d3d8.dll",
        "d3d-query check=GetAdapterModeCount:%x:0:0:0:0:0:0:0:0 module=d3d9.dll",
        "d3d-query check=GetAdapterCount:0:0:0:%x:0:0:0:0:0 module=d3d9.dll",
        "d3d-query check=BeginScene:0:0:0:%x:8876086c:0:0:0:0 module=d3d8.dll", /* fx-gtatexconv */
    };
    static const char *const routine[]={
        "d3d-query check=CheckDeviceFormat:0:1:16:%x:0:1:3:0:0 module=d3d8.dll",
        "d3d-query check=GetAdapterModeCount:%x:0:0:0:14:0:0:0:0 module=d3d9.dll",
    };
    unsigned kept=0;
    for(unsigned i=0;i<20;i++){
        diagnostic_log[0]=0;snprintf((char *)a.payload,sizeof(a.payload),routine[i%2],i);w32_diagnostic_record(t,&a);
        CHECK(!diagnostic_log[0]);
        diagnostic_log[0]=0;snprintf((char *)a.payload,sizeof(a.payload),deciding[i%(sizeof(deciding)/sizeof(*deciding))],i);w32_diagnostic_record(t,&a);
        CHECK((i<16)==!!strstr(diagnostic_log,"[win32] d3d-query pid="));
        kept+=!!diagnostic_log[0];
    }
    CHECK(kept==16&&p->w32->diagnostics->d3d_query==129&&p->w32->diagnostics->d3d_query_reserved==16);
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS d3d-query records: an IDirect3D8/9 answer as the kernel's API name and nine numbers, 128 per process");
    puts("PASS fx-gtad3d round 3 d3d-query reserve: 16 deciding answers after the 128");
}
static void trace_request(struct proc_thread *t,struct ciuki_w32_diagnostic *a,struct ciuki_w32_trace *r){
    memset(r->module+strlen(r->module),0,sizeof(r->module)-strlen(r->module));
    memset(r->symbol+strlen(r->symbol),0,sizeof(r->symbol)-strlen(r->symbol));
    a->status=0;memcpy(a->payload,r,sizeof(*r));
    CHECK(!w32_record_validate(a,sizeof(*a),true));
    struct w32_diagnostic_state *s=t->process->w32->diagnostics;
    unsigned before=s?s->trace_count:0;
    diagnostic_log[0]=0;w32_diagnostic_record(t,a);
    if(a->status==CIUKI_W32_TRACE_ON){
        /* Capture itself emits nothing. Exercise the same frozen formatter
         * separately for the existing numeric/layout assertions below. */
        CHECK(!diagnostic_log[0]);
        s=t->process->w32->diagnostics;
        if(s->trace_count!=before){
#ifdef TRACE_HEAP_RESULTS
            if(w32_heap_observation(a)){
                unsigned at=(s->trace_ring->heap_next+TRACE_HEAP_RESULTS-1)%TRACE_HEAP_RESULTS;
                trace_emit(t->process,&s->trace_ring->heaps[at],trace_sink(true));return;
            }
#endif
            unsigned at=(s->trace_ring->next+CIUKI_W32_TRACE_LIMIT-1)%CIUKI_W32_TRACE_LIMIT;
            trace_emit(t->process,&s->trace_ring->chunks[at/TRACE_CHUNK][at%TRACE_CHUNK],trace_sink(true));
        }
    }
}
static void preview_last_trace(struct proc_thread *t){
    struct trace_ring *ring=t->process->w32->diagnostics->trace_ring;
    unsigned at=(ring->next+CIUKI_W32_TRACE_LIMIT-1)%CIUKI_W32_TRACE_LIMIT;
    trace_emit(t->process,&ring->chunks[at/TRACE_CHUNK][at%TRACE_CHUNK],trace_sink(true));
}
static void bounded_import_trace(void){
    struct process *p;struct proc_thread *t=new_win32(&p);diagnostic_log[0]=0;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};
    CHECK(!p->w32->diagnostics);
    trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_OFF&&!p->w32->diagnostics&&!diagnostic_log[0]);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->protect_trace=true;
    trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_OFF&&!diagnostic_log[0]);
    p->w32->secdrv=true;
    trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON&&strstr(diagnostic_log,"seq=1 event=begin"));
    struct w32_diagnostic_state *s=p->w32->diagnostics;
    CHECK(!w32_shared_map(p));
    CHECK(w32_shared_frame);
    volatile struct ciuki_w32_kuser *k=P2V(w32_shared_frame);
    uint64_t saved_ticks=g_ticks;
    k->tick_count_multiplier=CIUKI_W32_KUSER_TICK_MULTIPLIER;
    k->tick_count.high1=k->tick_count.high2=0;k->tick_count.low=123;
    g_ticks=1000;
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_LEAVE,.id=41,.module="kernel32.dll",.symbol="GetTickCount"};
    r.value[7]=0xfffffffe;trace_request(t,&a,&r);
    diagnostic_log[0]=0;r.value[7]=4;trace_request(t,&a,&r);
    CHECK(strstr(diagnostic_log,"id=41 module=kernel32.dll function=GetTickCount"));
    CHECK(strstr(diagnostic_log,"clock=0 valid=1 prior=1 value=4 delta=6\n"));
    CHECK(strstr(diagnostic_log,"delta_ms=")&&strstr(diagnostic_log,"delta_kuser="));
    CHECK(strstr(diagnostic_log,"kuser=123 delta_kuser=0 kuser_valid=1")); /* actual page, not current tick */
    strcpy(r.module,"winmm.dll");strcpy(r.symbol,"timeGetTime");r.value[7]=100;trace_request(t,&a,&r);
    diagnostic_log[0]=0;r.value[7]=103;trace_request(t,&a,&r);
    CHECK(strstr(diagnostic_log,"clock=1 valid=1 prior=1 value=103 delta=3\n"));
    strcpy(r.module,"kernel32.dll");strcpy(r.symbol,"QueryPerformanceCounter");
    r.value[4]=1;r.value[0]=0x400800;r.value[7]=1;uint64_t qpc=0x123456789ULL;
    CHECK(!ua_write(p->memory,r.value[0],&qpc,8));trace_request(t,&a,&r);
    qpc+=19;CHECK(!ua_write(p->memory,r.value[0],&qpc,8));diagnostic_log[0]=0;trace_request(t,&a,&r);
    CHECK(strstr(diagnostic_log,"clock=2 valid=1 prior=1 value=4886718364 delta=19\n"));
    r.value[0]=0xfffffffd;diagnostic_log[0]=0;trace_request(t,&a,&r);
    CHECK(strstr(diagnostic_log,"clock=2 valid=0 prior=1 value=0 delta=0\n"));
    /* A pointer argument is printed as an integer, never followed. */
    strcpy(r.symbol,"CreateFileA");r.value[0]=0x400900;
    CHECK(!ua_write(p->memory,0x400900,"PRIVATE_GAME_BUFFER",20));diagnostic_log[0]=0;trace_request(t,&a,&r);
    CHECK(!strstr(diagnostic_log,"PRIVATE_GAME_BUFFER"));
    struct ciuki_w32_exception e={.code=W32_EXCEPTION_SINGLE_STEP,.address=0x400123};
    struct ciuki_w32_context c={.eip=0x400124,.eflags=0x302};diagnostic_log[0]=0;w32_trace_trap(t,&e,&c);preview_last_trace(t);
    CHECK(strstr(diagnostic_log,"event=trap code=80000004 address=00400123 module=unknown offset=00400123 eip=00400124"));
    CHECK(strstr(diagnostic_log,"00000302 debug="));
    const uint32_t codes[]={0x80000003u,0xC0000094u,0xC0000096u,0xC0000005u};
    for(unsigned n=0;n<sizeof(codes)/sizeof(codes[0]);n++){
        e.code=codes[n];diagnostic_log[0]=0;w32_trace_trap(t,&e,&c);preview_last_trace(t);
        char want[32];snprintf(want,sizeof(want),"event=trap code=%08x",codes[n]);CHECK(strstr(diagnostic_log,want));
    }
    /* Names and event kinds are structurally validated, never free text. */
    r.event=99;memcpy(a.payload,&r,sizeof(r));a.status=0;CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);
    r.event=CIUKI_W32_TRACE_ENTER;r.symbol[2]='\n';memcpy(a.payload,&r,sizeof(r));CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);
    memset(r.symbol,'x',sizeof(r.symbol));memcpy(a.payload,&r,sizeof(r));CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="private.tmp",.symbol="#0012"};
    /* Hot calls count once per function, never evicting a useful record. */
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="ntdll.dll",.symbol="memcpy"};
    unsigned count=s->trace_count;
    for(unsigned n=0;n<5000;n++){
        trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON&&!diagnostic_log[0]);
        r.event=CIUKI_W32_TRACE_LEAVE;trace_request(t,&a,&r);r.event=CIUKI_W32_TRACE_ENTER;
    }
    CHECK(s->trace_count==count && s->trace_ring->hot_count==1 && s->trace_ring->hot[0].calls==5000);
    /* The tail survives more than two full laps, across thread IDs. */
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="private.tmp",.symbol="#0012"};
    for(unsigned n=1;n<=8192;n++){
        r.id=n;trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);
    }
    CHECK(s->trace_count==count+8192 && s->trace_ring->count==4096);
    diagnostic_log[0]=0;
    struct ciuki_w32_diagnostic ui={.kind=CIUKI_W32_DIAG_UI};
    struct ciuki_w32_ui_diagnostic message={.event=CIUKI_W32_UI_MESSAGE};memcpy(ui.payload,&message,sizeof(message));
    w32_diagnostic_record(t,&ui);
    CHECK(s->trace_state==2 && strstr(diagnostic_log,"event=ring records=4094") && strstr(diagnostic_log,"id=8192 "));
    CHECK(!strstr(diagnostic_log,"id=4096 ") && !strstr(diagnostic_log,"PRIVATE_GAME_BUFFER"));
    CHECK(strstr(diagnostic_log,"event=count module=ntdll.dll function=memcpy calls=5000"));
    CHECK(strstr(diagnostic_log,"event=end") && strstr(diagnostic_log,"api=MessageBox"));
    unsigned lines=0;for(const char *q=diagnostic_log;*q;q++)if(*q=='\n')lines++;
    CHECK(lines==4097); /* 4096 trace lines, plus the ordinary UI record. */
    for(unsigned n=0;n<10;n++){diagnostic_log[0]=0;trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_OFF&&!diagnostic_log[0]);}
    r.event=CIUKI_W32_TRACE_BEGIN;trace_request(t,&a,&r);CHECK(!diagnostic_log[0]&&s->trace_state==2);
    g_ticks=saved_ticks;destroy_win32(p);diagnostic_log[0]=0;
    t=new_win32(&p);CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);
    diagnostic_log[0]=0;w32_diagnostic_record(t,&ui);CHECK(strstr(diagnostic_log,"event=end"));
    diagnostic_log[0]=0;r.event=CIUKI_W32_TRACE_ENTER;trace_request(t,&a,&r);CHECK(!diagnostic_log[0]&&a.status==CIUKI_W32_TRACE_OFF);
    destroy_win32(p);diagnostic_log[0]=0;
    /* fx-gtad3d round 2 (review r1 finding 3): ntdll ends the window when the
     * game binds its first graphics module (protect_trace.c handover): the
     * ring is dumped with reason=handover and the module is named from the
     * kernel's list; later records are refused. Another name is an ordinary
     * end. */
    for(unsigned forged=0;forged<3;forged++){
        t=new_win32(&p);CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.id=7,.module="kernel32.dll",.symbol="VirtualProtect"};
        trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);
        static const char *const modules[]={"d3d8.dll","ciukigl-i915.dll","c_users_mario.dll"};
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_END,.symbol="handover"};strcpy(r.module,modules[forged]);
        diagnostic_log[0]=0;trace_request(t,&a,&r);
        char want[96];snprintf(want,sizeof(want),"[win32] trace pid=%u tid=%u event=handover module=%s\n",p->pid,t->tid,
                               forged==1?"ciukigl":modules[forged]);
        CHECK(a.status==CIUKI_W32_TRACE_OFF&&p->w32->diagnostics->trace_state==2);
        CHECK((forged<2)==!!strstr(diagnostic_log,want)&&!strstr(diagnostic_log,"mario"));
        CHECK(strstr(diagnostic_log,forged<2?"reason=handover ":"reason=end ")&&strstr(diagnostic_log,"id=7 module=kernel32.dll"));
        CHECK(strstr(diagnostic_log,"event=end records="));
        diagnostic_log[0]=0;r.event=CIUKI_W32_TRACE_ENTER;trace_request(t,&a,&r);CHECK(!diagnostic_log[0]&&a.status==CIUKI_W32_TRACE_OFF);
        destroy_win32(p);diagnostic_log[0]=0;
    }
    puts("PASS fx-gtad3d trace hand-over: ring dumped with reason=handover, module from the kernel's list, window closed");
    /* fx-gtad3d round 3 (review r2 finding 2): the hand-over arrives with the
     * loader lock held, so its dump is capped at 512 lines, the newest kept;
     * an ordinary END still dumps the whole tail. */
    for(unsigned handover=0;handover<2;handover++){
        t=new_win32(&p);CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="kernel32.dll",.symbol="VirtualProtect"};
        for(unsigned n=1;n<=3000;n++){r.id=n;trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);}
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_END,.symbol="handover"};
        strcpy(r.module,handover?"d3d8.dll":"c_users_mario.dll");
        diagnostic_log[0]=0;trace_request(t,&a,&r);
        unsigned dumped=0;for(const char *q=diagnostic_log;*q;q++)if(*q=='\n')dumped++;
        CHECK(strstr(diagnostic_log,"id=3000 module=kernel32.dll")&&a.status==CIUKI_W32_TRACE_OFF);
        CHECK(strstr(diagnostic_log,handover?"reason=handover ":"reason=end "));
        if(handover)CHECK(dumped==513&&!strstr(diagnostic_log,"id=2000 module=kernel32.dll")); /* event line + 512 */
        else CHECK(dumped>3000&&strstr(diagnostic_log,"id=1 module=kernel32.dll"));
        destroy_win32(p);diagnostic_log[0]=0;
    }
    puts("PASS fx-gtad3d round 3 hand-over dump: 512 lines, the newest kept; an ordinary end dumps the whole tail");
    /* fx-gtamenu: a present lease granted to the secdrv program while its
     * window is open ends the window, whatever order its modules were bound
     * in: the next record (from any thread) dumps the capped tail with
     * reason=lease and is answered OFF, so ntdll stops sending; later
     * records are refused without a line. A grant before BEGIN does not
     * stop the window from opening, and another process is untouched. */
    {
        t=new_win32(&p);CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
        struct process *other;struct proc_thread *u=new_win32(&other);CHECK(!w32_diagnostic_image(other,0,4096));
        other->w32->secdrv=true;
        w32_trace_lease(p->pid); /* no window yet: nothing to end */
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);
        trace_request(u,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="kernel32.dll",.symbol="VirtualProtect"};
        for(unsigned n=1;n<=3000;n++){r.id=n;trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);}
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="ntdll.dll",.symbol="RtlEnterCriticalSection"};
        trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);
        diagnostic_log[0]=0;w32_trace_lease(p->pid);CHECK(!diagnostic_log[0]&&p->w32->diagnostics->trace_state==1);
        unsigned waited=waiting_lines,unwaited=nowait_lines;
        trace_request(t,&a,&r); /* a hot counter record: no ON answer either */
        unsigned dumped=0;for(const char *q=diagnostic_log;*q;q++)if(*q=='\n')dumped++;
        char want[80];snprintf(want,sizeof(want),"[win32] trace pid=%u tid=%u event=lease\n",p->pid,t->tid);
        CHECK(a.status==CIUKI_W32_TRACE_OFF&&p->w32->diagnostics->trace_state==2&&strstr(diagnostic_log,want));
        CHECK(strstr(diagnostic_log,"reason=lease ")&&strstr(diagnostic_log,"id=3000 module=kernel32.dll"));
        /* Round 3 (review r2 N1): the lease line and the newest 64 lines: the
         * ring line, the hot counter and the 62 newest records. */
        CHECK(dumped==65&&strstr(diagnostic_log,"id=2939 module=kernel32.dll")&&!strstr(diagnostic_log,"id=2938 module=kernel32.dll"));
        /* Round 2 (review r1 H1): the game thread that pays the end never
         * waits for the UART; every line took the non-waiting sink. */
        CHECK(waiting_lines==waited&&nowait_lines-unwaited==65);
        for(unsigned n=0;n<4;n++){
            diagnostic_log[0]=0;r.event=n&1?CIUKI_W32_TRACE_LEAVE:CIUKI_W32_TRACE_ENTER;trace_request(t,&a,&r);
            CHECK(!diagnostic_log[0]&&a.status==CIUKI_W32_TRACE_OFF);
        }
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.id=9,.module="kernel32.dll",.symbol="VirtualProtect"};
        trace_request(u,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON&&other->w32->diagnostics->trace_state==1);
        /* Round 3: the kept ring is written at exit, through the waiting
         * sink, and only once. Round 4 (lead decision): PID 1 writes it,
         * so only its newest 512 lines: the ring line, the counter and the
         * 510 newest records (the 2491 older ones include BEGIN's). */
        diagnostic_log[0]=0;waited=waiting_lines;unwaited=nowait_lines;w32_diagnostic_exit(p);
        CHECK(log_count("reason=exit ")==1&&log_count("event=enter ")==510&&log_count("event=count ")==1);
        CHECK(log_count("[win32] trace pid=")==512&&strstr(diagnostic_log,"records=510 overwritten=2491 hot=1 reason=exit "));
        CHECK(strstr(diagnostic_log,"id=2491 module=kernel32.dll")&&!strstr(diagnostic_log,"id=2490 module=kernel32.dll"));
        CHECK(strstr(diagnostic_log,"id=3000 module=kernel32.dll")&&waiting_lines-waited>=512&&nowait_lines==unwaited);
        diagnostic_log[0]=0;w32_diagnostic_exit(p);CHECK(!strstr(diagnostic_log,"event=ring"));
        destroy_win32(other);destroy_win32(p);diagnostic_log[0]=0;
    }
    puts("PASS fx-gtamenu lease hand-over: a granted lease ends an open window, capped dump, reason=lease, other processes untouched");
    /* Round 2 (review r1 L2): a lease that arrives while a checkpoint dumps
     * its frozen ring still ends the window on the next record (ntdll stops
     * sending at the OFF answer, so a deferred end would leave the kernel's
     * side open until exit); the fresh ring is dumped with reason=lease,
     * without waiting, as a hand-over END during a checkpoint dumps it.
     * A hand-over dump keeps the waiting sink. */
    {
        t=new_win32(&p);CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.id=41,.module="kernel32.dll",.symbol="VirtualProtect"};
        trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);
        struct w32_diagnostic_state *ds=p->w32->diagnostics;
        ds->trace_flushing=true; /* a checkpoint's frozen ring is being written */
        w32_trace_lease(p->pid);
        diagnostic_log[0]=0;unsigned waited=waiting_lines,unwaited=nowait_lines;
        r.id=42;trace_request(t,&a,&r);
        char want[80];snprintf(want,sizeof(want),"[win32] trace pid=%u tid=%u event=lease\n",p->pid,t->tid);
        CHECK(a.status==CIUKI_W32_TRACE_OFF&&ds->trace_state==2&&strstr(diagnostic_log,want));
        CHECK(strstr(diagnostic_log,"reason=lease ")&&strstr(diagnostic_log,"id=41 module=kernel32.dll"));
        CHECK(waiting_lines==waited&&nowait_lines>unwaited);
        ds->trace_flushing=false;
        /* Round 3 (review r2 N1): the exit writes the kept ring, waiting. */
        diagnostic_log[0]=0;waited=waiting_lines;unwaited=nowait_lines;w32_diagnostic_exit(p);
        CHECK(strstr(diagnostic_log,"reason=exit ")&&strstr(diagnostic_log,"id=41 module=kernel32.dll"));
        CHECK(waiting_lines>waited&&nowait_lines==unwaited);
        destroy_win32(p);diagnostic_log[0]=0;
        t=new_win32(&p);CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_END,.module="d3d8.dll",.symbol="handover"};
        diagnostic_log[0]=0;waited=waiting_lines;unwaited=nowait_lines;trace_request(t,&a,&r);
        CHECK(strstr(diagnostic_log,"reason=handover ")&&waiting_lines>waited&&nowait_lines==unwaited);
        destroy_win32(p);diagnostic_log[0]=0;
    }
    puts("PASS fx-gtamenu round 2 lease end: non-waiting sink, ends during a checkpoint dump, hand-over unchanged");
    /* Round 3 (review r2 N1): the lease dump is the newest 64 lines; at most
     * 16 of them are call counters, so the records nearest the grant stay;
     * the exit dump writes every counter and record of the kept ring. */
    {
        t=new_win32(&p);CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);
        for(unsigned n=0;n<20;n++){
            r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.symbol="memcpy"};
            snprintf(r.module,sizeof(r.module),"hot%02u.dll",n);trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);
        }
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="kernel32.dll",.symbol="VirtualProtect"};
        for(unsigned n=1;n<=100;n++){r.id=n;trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);}
        w32_trace_lease(p->pid);
        diagnostic_log[0]=0;unsigned waited=waiting_lines,unwaited=nowait_lines;
        r.id=101;trace_request(t,&a,&r);
        CHECK(a.status==CIUKI_W32_TRACE_OFF&&nowait_lines-unwaited==65&&waiting_lines==waited);
        CHECK(log_count("event=count ")==16&&log_count("event=enter ")==47);
        CHECK(strstr(diagnostic_log,"id=54 module=kernel32.dll")&&!strstr(diagnostic_log,"id=53 module=kernel32.dll"));
        CHECK(strstr(diagnostic_log,"records=47 ")&&strstr(diagnostic_log,"hot=16 ")&&!strstr(diagnostic_log,"id=101 "));
        diagnostic_log[0]=0;w32_diagnostic_exit(p);
        CHECK(log_count("event=count ")==20&&log_count("event=enter ")==100&&strstr(diagnostic_log,"reason=exit "));
        destroy_win32(p);diagnostic_log[0]=0;
    }
    puts("PASS fx-gtamenu round 3 lease dump: newest 64 lines, at most 16 counters, a small kept ring written whole at exit");
    /* A process exit flushes a window even without a dialog. */
    t=new_win32(&p);CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    r.event=CIUKI_W32_TRACE_BEGIN;trace_request(t,&a,&r);
    r.event=CIUKI_W32_TRACE_ENTER;r.id=0xabc;trace_request(t,&a,&r);
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_LEAVE,.module="kernel32.dll",.symbol="QueryPerformanceCounter"};
    r.value[4]=1;r.value[0]=0x400800;r.value[7]=1;
    qpc=1234567;CHECK(!ua_write(p->memory,r.value[0],&qpc,8));trace_request(t,&a,&r);
    qpc=7654321;CHECK(!ua_write(p->memory,r.value[0],&qpc,8));
    diagnostic_log[0]=0;w32_diagnostic_exit(p);CHECK(strstr(diagnostic_log,"event=ring")&&strstr(diagnostic_log,"id=2748 "));
    CHECK(strstr(diagnostic_log,"value=1234567")&&!strstr(diagnostic_log,"value=7654321"));
    diagnostic_log[0]=0;w32_diagnostic_exit(p);CHECK(!diagnostic_log[0]);destroy_win32(p);diagnostic_log[0]=0;
    /* Both the table and a later chunk can fail without a crash or a leak. */
    for(unsigned phase=0;phase<2;phase++){
        t=new_win32(&p);CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_BEGIN};
        if(phase){
            trace_request(t,&a,&r);r.event=CIUKI_W32_TRACE_ENTER;
            while(p->w32->diagnostics->trace_count<TRACE_CHUNK)trace_request(t,&a,&r);
        }
        alloc_fail=0;trace_request(t,&a,&r);alloc_fail=-1;
        CHECK(a.status==CIUKI_W32_TRACE_OFF && p->w32->diagnostics->trace_state==2);
        CHECK(strstr(diagnostic_log,phase?"reason=memory":"event=unavailable"));
        destroy_win32(p);diagnostic_log[0]=0;
    }
    puts("PASS R14 ring: tail across two wraps, per-function hot counts, capture-time values, 4096-line flush at MessageBox/exit and complete cleanup");
    puts("PASS R12 trace: kernel shim/window authority, numeric privacy, independent wrapping clocks and first MessageBox stop");
}
static void cd_ioctl_numeric_records(void){
    struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;diagnostic_log[0]=0;
    w32_protect_note(t,false,"nt-cdrom-ioctl","code-24000:in-0:out-324:result-0");
    CHECK(strstr(diagnostic_log,"nt-cdrom-ioctl pid=")&&strstr(diagnostic_log,"code=00024000 in=0 out=804 result=0"));
    diagnostic_log[0]=0;
    w32_protect_note(t,false,"nt-cdrom-ioctl","code-fffffffd:in-10:out-20:result-1");
    CHECK(strstr(diagnostic_log,"code=fffffffd in=16 out=32 result=1"));
    const char *invalid[]={"code-100000000:in-0:out-0:result-0",
        "code-1:in-0:out-0:result-1:PRIVATE","code-1:in-:out-0:result-0"};
    for(unsigned i=0;i<3;i++){
        diagnostic_log[0]=0;w32_protect_note(t,false,"nt-cdrom-ioctl",invalid[i]);
        CHECK(!strstr(diagnostic_log,"[win32] nt-cdrom-ioctl"));
    }
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS R18 CD records: supported/unsupported codes and decimal sizes/errors, closed numeric parser and no buffer contents");
}
/* R18: freeze the decision before child/unload/nonzero-exit, keep a fresh
 * live ring, and enforce one budget across every checkpoint and final tail. */
static void trace_decision_checkpoints(void){
    struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};
    trace_request(t,&a,&r);diagnostic_log[0]=0;
    const char *names[]={"CreateProcessA","CreateProcessW","FreeLibrary","FreeLibraryAndExitThread","ExitProcess"};
    unsigned total=0;
    for(unsigned event=0;event<5;event++){
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="private.tmp",.symbol="Decision",.id=event+200};
        /* Fill a ring twice, so only its latest entries can be selected. */
        for(unsigned n=0;n<8192;n++){r.value[0]=n;a.status=0;memcpy(a.payload,&r,sizeof(r));w32_diagnostic_record(t,&a);}
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="kernel32.dll"};
        strcpy(r.symbol,names[event]);r.value[4]=1;r.value[0]=0xfeedface;
        struct trace_ring *prior=p->w32->diagnostics->trace_ring;
        memcpy(a.payload,&r,sizeof(r));diagnostic_log[0]=0;w32_diagnostic_record(t,&a);
        CHECK(a.status==CIUKI_W32_TRACE_ON && p->w32->diagnostics->trace_state==1);
        CHECK(p->w32->diagnostics->trace_ring!=prior && !p->w32->diagnostics->trace_ring->count);
        CHECK(strstr(diagnostic_log,"event=ring") && strstr(diagnostic_log,"function=Decision") && strstr(diagnostic_log,names[event]));
        CHECK(strstr(diagnostic_log,event<2?"reason=child":event<4?"reason=unload":"reason=nonzero-exit"));
        unsigned lines=0;for(const char *q=diagnostic_log;*q;q++)lines+=*q=='\n';
        CHECK(lines==512);total+=lines;
    }
    /* Zero exit is not a decision checkpoint. */
    r.value[0]=0;memcpy(a.payload,&r,sizeof(r));diagnostic_log[0]=0;w32_diagnostic_record(t,&a);CHECK(!diagnostic_log[0]);
    /* Exhaust checkpoint allocation, while preserving the final 1024 lines. */
    struct ciuki_w32_trace fill={.event=CIUKI_W32_TRACE_ENTER,.module="private.tmp",.symbol="BeforeBudget"};
    for(unsigned n=0;n<8192;n++){memcpy(a.payload,&fill,sizeof(fill));w32_diagnostic_record(t,&a);}
    r.value[0]=1;memcpy(a.payload,&r,sizeof(r));diagnostic_log[0]=0;w32_diagnostic_record(t,&a);
    for(const char *q=diagnostic_log;*q;q++)total+=*q=='\n';
    CHECK(total<=3072);
    diagnostic_log[0]=0;w32_diagnostic_record(t,&a);CHECK(!diagnostic_log[0]);
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="private.tmp",.symbol="Tail"};
    for(unsigned n=0;n<8192;n++){r.id=n;memcpy(a.payload,&r,sizeof(r));w32_diagnostic_record(t,&a);}
    CHECK(total==3072&&p->w32->diagnostics->trace_logged==3072);
    diagnostic_log[0]=0;trace_flush(p,p->w32->diagnostics,"exit");
    CHECK(strstr(diagnostic_log,"id=8191 ")&&strstr(diagnostic_log,"reason=exit"));
    /* fx-gtamenu round 4 (lead decision): 1024 lines of budget remain, but
     * an exit tail is capped at the newest 512 (PID 1 writes it). */
    unsigned tail=0;for(const char *q=diagnostic_log;*q;q++)tail+=*q=='\n';total+=tail;
    CHECK(tail==512&&strstr(diagnostic_log,"id=7681 ")&&!strstr(diagnostic_log,"id=7680 "));
    CHECK(total==3584&&p->w32->diagnostics->trace_logged==3584);
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS R18 trace checkpoints: immutable decision rings at child/unload/nonzero exit, resumed capture, zero exit ignored, final tail capped at 512 and shared 4096-line budget");
}
/* R22: use only the public note/trace entry points and emitted records,
 * so the identical fixture compiles against b04d3d76f for parent controls. */
static void r23_saturation(int repeated){
    struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    for(unsigned n=0;n<64;n++){
        char detail[96];snprintf(detail,sizeof(detail),"code-%x:in-0:out-0:result-0",0x200000+n);
        w32_protect_note(t,false,"nt-cdrom-ioctl",detail);
    }
    diagnostic_log[0]=0;
    w32_protect_note(t,false,"nt-cdrom-ioctl",repeated?"code-200000:in-0:out-0:result-1":"code-23456789:in-0:out-0:result-1");
    CHECK(strstr(diagnostic_log,"nt-cdrom-ioctl pid=")&&strstr(diagnostic_log,"nt-cdrom-ioctl-unsupported pid="));
    CHECK(strstr(diagnostic_log,repeated?"code=00200000":"code=23456789"));
    for(unsigned n=0;n<20;n++)w32_protect_note(t,false,"nt-cdrom-ioctl","code-200001:in-0:out-0:result-0");
    CHECK(strstr(diagnostic_log,repeated?"code=00200000":"code=23456789"));
    destroy_win32(p);puts("PASS R23 unsupported code survives saturation and tail overwrite");
}
static void r22_diagnostics(int budget){
    struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);
    for(unsigned n=0;n<300;n++)w32_protect_note(t,false,"CreateFile","error-0");
    diagnostic_log[0]=0;
    w32_protect_note(t,false,"nt-cdrom-ioctl","code-2402c:in-2:out-18:result-0");
    if(budget)CHECK(strstr(diagnostic_log,"nt-cdrom-ioctl pid=")&&strstr(diagnostic_log,"code=0002402c in=2 out=24 result=0"));
    diagnostic_log[0]=0;w32_protect_note(t,false,"nt-cdrom-ioctl","code-2402c:in-2:out-18:result-0");CHECK(!diagnostic_log[0]);
    w32_protect_note(t,false,"nt-cdrom-ioctl","code-12345678:in-0:out-0:result-1");
    if(budget)CHECK(strstr(diagnostic_log,"nt-cdrom-ioctl-unsupported pid=")&&strstr(diagnostic_log,"code=12345678"));
    for(unsigned n=0;n<200;n++){
        char detail[96];snprintf(detail,sizeof(detail),"code-%x:in-0:out-0:result-0",0x200000+n);
        w32_protect_note(t,false,"nt-cdrom-ioctl",detail);
    }
    unsigned records=0;for(char *c=diagnostic_log;(c=strstr(c,"nt-cdrom-ioctl pid="));c++)records++;
    if(budget)CHECK(records==63); /* first distinct code was emitted before clearing */
    diagnostic_log[0]=0;
    w32_protect_note(t,false,"secdrv-ioctl","code-ef002407:cmd-3f:in-514:out-c18:error-0:written-1:answer-0");
    CHECK(!diagnostic_log[0]);
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="private.tmp",.symbol="Cleanup"};
    for(unsigned n=0;n<9000;n++)trace_request(t,&a,&r);
    /* Consume the ordinary checkpoint allowance. The first nonzero-exit
     * decision must still be captured from its reserved allowance. */
    for(unsigned n=0;n<6;n++){
        for(unsigned j=0;j<600;j++)trace_request(t,&a,&r);
        struct ciuki_w32_trace boundary={.event=CIUKI_W32_TRACE_ENTER,.module="kernel32.dll",.symbol="FreeLibrary"};
        memcpy(a.payload,&boundary,sizeof(boundary));diagnostic_log[0]=0;w32_diagnostic_record(t,&a);
    }
    diagnostic_log[0]=0;
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="kernel32.dll",.symbol="ExitProcess"};r.value[4]=1;r.value[0]=0xfeedface;
    memcpy(a.payload,&r,sizeof(r));w32_diagnostic_record(t,&a);
    CHECK(strstr(diagnostic_log,"reason=nonzero-exit")&&strstr(diagnostic_log,"device=secdrv code=ef002407 command=0000003f"));
    CHECK(strstr(diagnostic_log,"device=cdrom code=002000c7")&&!strstr(diagnostic_log,"PRIVATE_GAME"));
    unsigned lines=0;for(char *c=diagnostic_log;*c;c++)lines+=*c=='\n';CHECK(lines<=512);
    diagnostic_log[0]=0;trace_flush(p,p->w32->diagnostics,"exit");
    CHECK(strstr(diagnostic_log,"device=secdrv")&&p->w32->diagnostics->trace_logged<=4096);
    destroy_win32(p);diagnostic_log[0]=0;
    t=new_win32(&p);CHECK(!w32_diagnostic_image(p,0,4096));
    w32_protect_note(t,false,"nt-cdrom-ioctl","code-2402c:in-2:out-18:result-0");CHECK(!diagnostic_log[0]);
    p->w32->nt_version=true;
    struct ciuki_w32_diagnostic cd_note={.header={1,sizeof(cd_note),W32_DIAGNOSTIC,0},.kind=1};
    strcpy((char*)cd_note.payload,"cdrom-ioctl check=code-2402c:in-2:out-18:result-0 module=kernel32.dll");
    w32_diagnostic_record(t,&cd_note);CHECK(strstr(diagnostic_log,"nt-cdrom-ioctl pid="));
    destroy_win32(p);puts("PASS R22 independent CD budget, exact dedup, coded unsupported record, last device operations and reserved exit decision");
}
/* fx-gtasysinfo: boot 184 spent the 256-record API budget on CreateFile
 * and secdrv records, so the later information-class records were lost.
 * They now take one record per distinct service, class and status, outside
 * that budget, with a count in the exit summary. */
static void ntdll_protect(struct proc_thread *t,const char *reason){
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=1};
    snprintf((char *)a.payload,sizeof(a.payload),"protect check=%s module=ntdll.dll",reason);
    w32_diagnostic_record(t,&a);
}
static void gtasysinfo_class_records(void){
    struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    diagnostic_log[0]=0;
    for(unsigned n=0;n<300;n++)ntdll_protect(t,"CreateFile:error-0");
    CHECK(log_count("site=CreateFile ")==256&&log_count("category=api suppressed")==1);
    for(unsigned n=0;n<5;n++)ntdll_protect(t,"NtQuerySystemInformation:class-00000023:status-00000000");
    for(unsigned n=0;n<3;n++)ntdll_protect(t,"NtQuerySystemInformation:class-0000000b:status-c0000004");
    ntdll_protect(t,"NtQuerySystemInformation:class-0000000b:status-00000000");
    for(unsigned n=0;n<7;n++)ntdll_protect(t,"NtQueryInformationProcess:class-00000007:status-00000000");
    ntdll_protect(t,"NtSetInformationThread:class-00000011:status-00000000");
    CHECK(log_count("site=NtQuerySystemInformation detail=class-00000023:status-00000000 ")==1);
    CHECK(log_count("site=NtQuerySystemInformation detail=class-0000000b:status-c0000004 ")==1);
    CHECK(log_count("site=NtQuerySystemInformation detail=class-0000000b:status-00000000 ")==1);
    CHECK(log_count("site=NtQueryInformationProcess detail=class-00000007:status-00000000 ")==1);
    CHECK(log_count("site=NtSetInformationThread detail=class-00000011:status-00000000 ")==1);
    CHECK(log_count("site=CreateFile ")==256&&log_count("category=api suppressed")==1);
    /* Malformed or unknown sites stay ordinary (budgeted) records. */
    ntdll_protect(t,"NtQuerySystemInformation:class-1:status-zz");
    ntdll_protect(t,"NtQueryKey:class-00000000:status-00000000");
    CHECK(!strstr(diagnostic_log,"status-zz")&&!strstr(diagnostic_log,"site=NtQueryKey"));
    /* Bounded: 48 distinct entries, then new keys fall back to the budget
     * and the table says so once. */
    for(unsigned n=0;n<60;n++){
        char reason[96];snprintf(reason,sizeof(reason),"NtQuerySystemInformation:class-%08x:status-c0000003",0x100+n);
        ntdll_protect(t,reason);
    }
    CHECK(log_count("site=NtQuerySystemInformation detail=class-00000")==3+(48-5));
    CHECK(log_count("protect-class pid=")==1&&strstr(diagnostic_log,"table=48 full"));
    diagnostic_log[0]=0;w32_diagnostic_exit(p);
    CHECK(log_count("[win32] protect-class pid=")==48+1);
    CHECK(strstr(diagnostic_log,"site=NtQuerySystemInformation class=00000023 status=00000000 count=5 "));
    CHECK(strstr(diagnostic_log,"site=NtQuerySystemInformation class=0000000b status=c0000004 count=3 "));
    CHECK(strstr(diagnostic_log,"site=NtQuerySystemInformation class=0000000b status=00000000 count=1 "));
    CHECK(strstr(diagnostic_log,"site=NtQueryInformationProcess class=00000007 status=00000000 count=7 "));
    CHECK(strstr(diagnostic_log,"site=NtSetInformationThread class=00000011 status=00000000 count=1 "));
    CHECK(strstr(diagnostic_log,"overflow=17")&&strstr(diagnostic_log,"[win32] exit pid="));
    CHECK(strstr(diagnostic_log,"protect-class pid=")<strstr(diagnostic_log,"[win32] exit pid="));
    destroy_win32(p);
    /* An untraced process keeps no protect records at all. */
    t=new_win32(&p);CHECK(!w32_diagnostic_image(p,0,4096));diagnostic_log[0]=0;
    ntdll_protect(t,"NtQuerySystemInformation:class-0000000b:status-c0000004");
    w32_diagnostic_exit(p);CHECK(!strstr(diagnostic_log,"protect"));
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS fx-gtasysinfo per-class protect records: once per service/class/status outside the API budget, counts at exit, bounded");
}
static void r22_dump_budget(void){
    struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);
    r.event=CIUKI_W32_TRACE_ENTER;strcpy(r.module,"kernel32.dll");strcpy(r.symbol,"DeviceIoControl");r.id=1;trace_request(t,&a,&r);
    w32_protect_note(t,false,"nt-cdrom-ioctl","code-2402c:in-2:out-18:result-0");
    struct w32_diagnostic_state *s=p->w32->diagnostics;s->trace_logged=4094;
    diagnostic_log[0]=0;trace_dump(p,s,s->trace_ring,"nonzero-exit",512,trace_sink(true));
    unsigned lines=0;for(char *c=diagnostic_log;*c;c++)lines+=*c=='\n';
    CHECK(lines==2&&s->trace_logged==4096);
    diagnostic_log[0]=0;trace_dump(p,s,s->trace_ring,"exit",512,trace_sink(true));CHECK(!diagnostic_log[0]&&s->trace_logged==4096);
    destroy_win32(p);puts("PASS R22 stale trace allowance clamps to the live shared line budget");
}
static void r27_device_history(void){
    struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;p->w32->nt_version=true;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);
    struct w32_diagnostic_state *s=p->w32->diagnostics;
    for(unsigned n=0;n<300;n++)w32_protect_note(t,false,"IsDebuggerPresent","result-0");
    w32_protect_note(t,false,"secdrv-ioctl","code-ef002407:cmd-43:in-514:out-c18:error-0:written-1:answer-12345678");
    w32_protect_note(t,false,"nt-cdrom-ioctl","code-4100c:in-0:out-1000:result-1:h-50000008:n-0:ms-7");
    struct ciuki_w32_diagnostic note={.header={1,sizeof(note),W32_DIAGNOSTIC,0},.kind=1};
    strcpy((char*)note.payload,"cdrom-file check=a-2:h-50000008:l-89abcdef:u-12345678:n-10000:r-10000:e-0:ms-ae3 module=kernel32.dll");
    w32_diagnostic_record(t,&note);
    for(unsigned n=0;n<40;n++){
        snprintf((char*)note.payload,sizeof(note.payload),"cdrom-file check=a-2:h-5000000c:l-%x:u-12345678:n-10000:r-%x:e-17:ms-ae3 module=kernel32.dll",0x89abcdefu+n,n);
        w32_diagnostic_record(t,&note);
    }
    strcpy((char*)note.payload,"cdrom-file check=a-4:h-50000008:l-0:u-1:n-0:r-0:e-0:ms-3 module=kernel32.dll");
    w32_diagnostic_record(t,&note);
    w32_protect_note(t,false,"nt-cdrom-file","a-2:h-1:l-0:u-0:n-0:r-0:e-0:ms-0:PRIVATE_GAME");
    p->w32->secdrv=false;
    strcpy((char*)note.payload,"cdrom-file check=a-2:h-feedffff:l-0:u-0:n-1:r-1:e-0:ms-0 module=kernel32.dll");
    w32_diagnostic_record(t,&note);p->w32->secdrv=true;
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="ntdll.dll",.symbol="Cleanup"};
    for(unsigned n=0;n<9000;n++)trace_request(t,&a,&r);
    diagnostic_log[0]=0;trace_checkpoint(p,s,"nonzero-exit");
    CHECK(strstr(diagnostic_log,"device=secdrv code=ef002407 command=00000043")&&strstr(diagnostic_log,"written=1 driver_value=12345678"));
    CHECK(strstr(diagnostic_log,"device=cdrom code=0004100c")&&strstr(diagnostic_log,"handle=50000008 bytes=0 ms=7"));
    char expected[128];snprintf(expected,sizeof(expected),"offset=%llu requested=65536 bytes=39 result=23 ms=2787",(unsigned long long)(0x1234567889abcdefull+39));
    CHECK(strstr(diagnostic_log,"event=optical-file")&&strstr(diagnostic_log,expected));
    CHECK(strstr(diagnostic_log,"api=SetFilePointer handle=50000008")&&strstr(diagnostic_log,"offset=4294967296"));
    CHECK(!strstr(diagnostic_log,"PRIVATE_GAME")&&!strstr(diagnostic_log,"handle=feedffff"));
    unsigned lines=0;for(char *c=diagnostic_log;*c;c++)lines+=*c=='\n';CHECK(lines<=512&&s->trace_logged<=4096);
    diagnostic_log[0]=0;trace_flush(p,s,"exit");CHECK(strstr(diagnostic_log,"event=optical-file"));
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS R27 separate scalar optical histories: full offsets, durations, Secdrv answers, noise survival, privacy and exit budget");
}
static void r28_control_history(void){
    struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;p->w32->nt_version=true;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);
    struct ciuki_w32_diagnostic note={.header={1,sizeof(note),W32_DIAGNOSTIC,0},.kind=1};
    /* Real user diagnostic transport, after the shared protect budget. */
    for(unsigned n=0;n<300;n++)w32_protect_note(t,false,"IsDebuggerPresent","result-0");
    const char *details[]={
        "v2-2403e:10:930:0:50000008:930:7:8000:0:1:ffffffff:0:0:ffffffff:0",
        "v2-2403e:10:1260:0:50000008:1260:8:8800:0:2:ffffffff:0:0:ffffffff:0",
        "v2-4d004:12ac:12ac:0:50000008:3e:0:ffffffff:ffffffff:0:28:800:0:2:12031105",
        "v2-4d014:12ac:12ac:0:50000008:3e:0:ffffffff:ffffffff:0:be:930:0:2:12031000",
        /* Maximum-width values fit the existing 208-byte transport. */
        "v2-2403e:ffffffff:ffffffff:ffffffff:ffffffff:ffffffff:ffffffff:ffffffff:ffffffff:ffffffff:ffffffff:ffffffff:ffffffff:ffffffff:ffffffff"
    };
    for(unsigned n=0;n<sizeof(details)/sizeof(details[0]);n++){
        int bytes=snprintf((char*)note.payload,sizeof(note.payload),"cdrom-ioctl check=%s module=kernel32.dll",details[n]);
        CHECK(bytes>0&&(unsigned)bytes<sizeof(note.payload));w32_diagnostic_record(t,&note);
    }
    /* A trailing string is outside the closed scalar grammar. */
    w32_protect_note(t,false,"nt-cdrom-ioctl","v2-2403e:10:930:0:feedffff:930:7:8000:0:1:ffffffff:0:0:ffffffff:0:PRIVATE_GAME");
    diagnostic_log[0]=0;trace_checkpoint(p,p->w32->diagnostics,"nonzero-exit");
    CHECK(strstr(diagnostic_log,"offset=32768 sectors=1")&&strstr(diagnostic_log,"offset=34816 sectors=2"));
    CHECK(strstr(diagnostic_log,"command=00000028")&&strstr(diagnostic_log,"requested=2048 transferred=0 scsi_status=00000002 sense_bytes=18 key=03 asc=11 ascq=05"));
    CHECK(strstr(diagnostic_log,"command=000000be")&&strstr(diagnostic_log,"requested=2352 transferred=0 scsi_status=00000002 sense_bytes=18 key=03 asc=10 ascq=00"));
    CHECK(strstr(diagnostic_log,"offset=18446744073709551615 sectors=4294967295"));
    CHECK(!strstr(diagnostic_log,"PRIVATE_GAME")&&!strstr(diagnostic_log,"handle=feedffff"));
    unsigned lines=0;for(char *c=diagnostic_log;*c;c++)lines+=*c=='\n';CHECK(lines<=512&&p->w32->diagnostics->trace_logged<=4096);
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS R28 RAW_READ and SPTI scalar history, sense, maximum widths, privacy and budget");
}
static void gtasd_clock(void){
    uint64_t saved_ticks=g_ticks;
    for(unsigned high=0;high<2;high++){
        struct process *p;struct proc_thread *t=new_win32(&p);
        CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;p->w32->nt_version=true;
        g_ticks=((uint64_t)high<<32)+133350;
        struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
        struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);
        /* Literal PIT units, independent of the production converter. */
        unsigned long long raw=g_ticks,ms=raw*1193000/1193182;
        CHECK(ms!=raw);char tick[80],raw_tick[80];
        snprintf(tick,sizeof(tick),"tick_ms=%llu",ms);
        snprintf(raw_tick,sizeof(raw_tick),"raw_tick=%llu",raw);
        diagnostic_log[0]=0;
        w32_protect_note(t,false,"nt-cdrom-ioctl","code-24000:in-0:out-324:result-0");
        CHECK(strstr(diagnostic_log,tick)&&strstr(diagnostic_log,raw_tick));
        w32_protect_note(t,false,"nt-cdrom-ioctl","v2-4d004:12ac:12ac:0:8:3e:0:ffffffff:ffffffff:0:28:800:0:2:12031105");
        w32_protect_note(t,false,"secdrv-ioctl","code-ef002407:cmd-43:in-514:out-c18:error-0:written-1:answer-0");
        w32_protect_file(t,8,W32_F_READ,3,77,0,65536,65536,0,2787);
        r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_LEAVE,.module="kernel32.dll",.symbol="HeapAlloc"};
        r.value[4]=7;r.value[2]=0x6f8756d0;r.value[9]=8;r.value[12]=1;trace_request(t,&a,&r);
        /* Saturation of the old protection stream must not hide these tails. */
        for(unsigned n=0;n<300;n++)w32_protect_note(t,false,"IsDebuggerPresent","result-0");
        g_ticks+=9;
        diagnostic_log[0]=0;trace_checkpoint(p,p->w32->diagnostics,"nonzero-exit");
        unsigned operations=0;
        for(const char *line=diagnostic_log;line&&*line;){
            const char *end=strchr(line,'\n');CHECK(end);
            const char *op=strstr(line,"event=operation"),*file=strstr(line,"event=optical-file");
            if((op&&op<end)||(file&&file<end)){
                const char *a=strstr(line,tick),*b=strstr(line,raw_tick);
                CHECK(a&&a<end&&b&&b<end);operations++;
            }
            line=end+1;
        }
        CHECK(operations==4);
        CHECK(strstr(diagnostic_log,"event=leave id=0 module=kernel32.dll function=HeapAlloc"));
        CHECK(strstr(diagnostic_log,"result=00000000:00000000 error=8")&&strstr(diagnostic_log,"known=1 entry_only=0"));
        destroy_win32(p);diagnostic_log[0]=0;
    }
    g_ticks=saved_ticks;puts("PASS gtasd common PIT clock, 64-bit uptime, retained scalar completions");
}
/* R4: the real outer syscall boundary must not publish an overdue latency
 * summary under the loader lock, even with a fully resident payload. */
static void resident_latency(void){
    uint64_t before=g_ticks;struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=1};
    strcpy((char *)a.payload,"module-handle check=a:00000000:00000000:00000000:0000007b:00000001 module=-");
    struct ciuki_w32_diagnostic trace={.header={1,sizeof(trace),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&trace,&r);
    CHECK(!ua_write(p->memory,0x400000,&a,sizeof(a)));
    t->task->w32_slow_window=1;t->task->w32_slow_suppressed=7;t->task->w32_slow_max=456;
    g_ticks=10000;diagnostic_log[0]=0;
    struct trap_frame tf={.ebx=0x400000,.ecx=sizeof(a),.edx=W32_DIAGNOSTIC};
    CHECK(!w32_syscall(&tf));
    CHECK(!diagnostic_log[0]);
    CHECK(t->task->w32_slow_suppressed==7&&t->task->w32_slow_max==456&&t->task->w32_slow_window==1);
    /* A cold or malformed private observation must not fall through either. */
    tf.ebx=0x500000;CHECK(w32_syscall(&tf)==-EFAULT&&!diagnostic_log[0]);
    tf.ebx=0x400000;tf.ecx=16;CHECK(w32_syscall(&tf)==-EINVAL&&!diagnostic_log[0]);
    tf.ecx=sizeof(a);tf.edx=0;CHECK(!w32_syscall(&tf));
    CHECK(strstr(diagnostic_log,"syscall-suppressed")&&strstr(diagnostic_log,"count=7 max_ms=456"));
    CHECK(!t->task->w32_slow_suppressed&&t->task->w32_slow_window==g_ticks);
    destroy_win32(p);diagnostic_log[0]=0;g_ticks=before;
    puts("PASS R4 resident observation defers overdue latency reporting to an ordinary syscall");
}
static void resident_heap(void){
    struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);
    /* Force the next ordinary record to need a new trace chunk. */
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="fixture.dll",.symbol="Ordinary"};
    for(unsigned i=1;i<TRACE_CHUNK;i++)trace_request(t,&a,&r);
    struct w32_diagnostic_state *s=p->w32->diagnostics;unsigned count=s->trace_count;
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_LEAVE,.module="kernel32.dll",.symbol="HeapAlloc"};
    r.value[0]=0x10000;r.value[2]=32;r.value[4]=7;r.value[7]=0x20000;r.value[9]=123;r.value[12]=1;
    memcpy(a.payload,&r,sizeof(r));a.status=0;
    diagnostic_log[0]=0;alloc_fail=0;w32_diagnostic_record(t,&a);alloc_fail=-1;
    CHECK(!diagnostic_log[0]&&s->trace_state==1&&s->trace_count==count+1);
    /* Real trap: read-only record, no pins, no allocation attempt, no
     * copyback. The successful user allocation's scalar result is retained. */
    a.pid=a.tid=a.status=0;CHECK(!ua_write(p->memory,0x400000,&a,sizeof(a)));
    struct ciuki_w32_vm q=request(0x400000,4096,0,W32_PAGE_READONLY);CHECK(!w32_vm_protect(p->memory,&q));
    unsigned backing=p->memory->backing,blocks=heap_blocks;count=s->trace_count;
    struct trap_frame tf={.ebx=0x400000,.ecx=sizeof(a),.edx=W32_DIAGNOSTIC,.esi=CIUKI_W32_DIAG_TRACE};
    alloc_fail=1;CHECK(!w32_syscall(&tf));CHECK(alloc_fail==1);alloc_fail=-1;
    CHECK(!diagnostic_log[0]&&s->trace_state==1&&s->trace_count==count+1);
    CHECK(!p->memory->pins&&p->memory->backing==backing&&heap_blocks==blocks);
    /* Reject every event that could allocate, log or inspect user buffers. */
    q=request(0x400000,4096,0,W32_PAGE_READWRITE);CHECK(!w32_vm_protect(p->memory,&q));
    unsigned events[]={CIUKI_W32_TRACE_BEGIN,CIUKI_W32_TRACE_END,CIUKI_W32_TRACE_ENTER};
    for(unsigned i=0;i<sizeof(events)/sizeof(*events);i++){
        struct ciuki_w32_trace invalid=r;invalid.event=events[i];memcpy(a.payload,&invalid,sizeof(invalid));
        CHECK(!ua_write(p->memory,0x400000,&a,sizeof(a)));
        CHECK(w32_syscall(&tf)==-EINVAL&&s->trace_count==count+1&&!diagnostic_log[0]);
    }
    memcpy(a.payload,&r,sizeof(r));CHECK(!ua_write(p->memory,0x400000,&a,sizeof(a)));
    /* Cold input is a loss, not a page-in. */
    tf.ebx=0x500000;CHECK(w32_syscall(&tf)==-EFAULT&&!diagnostic_log[0]);tf.ebx=0x400000;
    /* Retain the latest 64 observations; count the five overwritten
     * entries plus the cold input, without stopping ordinary capture. */
    for(unsigned i=0;i<TRACE_HEAP_RESULTS+3;i++){alloc_fail=0;CHECK(!w32_syscall(&tf));alloc_fail=-1;}
    CHECK(s->trace_state==1&&!diagnostic_log[0]);
    struct ciuki_w32_diagnostic note={.kind=1};
    strcpy((char *)note.payload,"module-handle check=a:00000000:00000000:00000000:0000007b:00000001 module=-");
    w32_diagnostic_record(t,&note);
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="fixture.dll",.symbol="AfterHeap"};
    trace_request(t,&a,&r);diagnostic_log[0]=0;trace_checkpoint(p,s,"test-heaps");
    CHECK(strstr(diagnostic_log,"heap_records=64 heap_dropped=6"));
    CHECK(strstr(diagnostic_log,"function=HeapAlloc")&&strstr(diagnostic_log,"result=00000000:00020000 error=123"));
    CHECK(strstr(diagnostic_log,"function=AfterHeap"));
    unsigned seq=0,records=0;
    for(char *line=diagnostic_log;line&&*line;line=strchr(line,'\n')){
        if(*line=='\n')line++;
        char *end=strchr(line,'\n'),*field=strstr(line," seq=");
        if(field&&end&&field<end){unsigned n=(unsigned)strtoul(field+5,0,10);CHECK(n>seq);seq=n;records++;}
        if(!end)break;
    }
    CHECK(records==TRACE_CHUNK+TRACE_HEAP_RESULTS+2);
    /* A small remaining dump budget must count each omitted family once
     * while merging all three streams in original sequence order. */
    trace_request(t,&a,&r);w32_diagnostic_record(t,&note);
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_LEAVE,.module="kernel32.dll",.symbol="HeapAlloc"};
    r.value[4]=7;r.value[12]=1;memcpy(a.payload,&r,sizeof(r));
    for(unsigned i=0;i<20;i++)w32_diagnostic_record(t,&a);
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="fixture.dll",.symbol="AfterHeap"};
    trace_request(t,&a,&r);diagnostic_log[0]=0;trace_dump(p,s,s->trace_ring,"test-budget",3,trace_sink(true));
    CHECK(strstr(diagnostic_log,"records=2 overwritten=1"));
    CHECK(strstr(diagnostic_log,"module_records=0 module_dropped=1 heap_records=1 heap_dropped=19"));
    CHECK(strstr(diagnostic_log,"function=HeapAlloc")&&strstr(diagnostic_log,"function=AfterHeap"));
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS R4 HeapAlloc completion uses resident preallocated storage and exact bounded losses");
}
/* Heap boundary transport and provenance across frozen trace windows. */
static void heap_submit(struct process *p,const struct ciuki_w32_trace *r,int status){
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    memcpy(a.payload,r,sizeof(*r));
    CHECK(!ua_write(p->memory,0x400000,&a,sizeof(a)));
    struct trap_frame tf={.ebx=0x400000,.ecx=sizeof(a),.edx=W32_DIAGNOSTIC,.esi=CIUKI_W32_DIAG_TRACE};
    unsigned backing=p->memory->backing,blocks=heap_blocks;
    /* Every admitted heap boundary, including the pre-mutation events,
     * must defer overdue latency output while the loader lock is held.
     * Rejected private records have the same nonscheduling guarantee. */
    struct task *task=g_current;
    uint64_t ticks=g_ticks;g_ticks=10000;
    task->w32_slow_window=1;task->w32_slow_suppressed=7;task->w32_slow_max=456;
    diagnostic_log[0]=0;alloc_fail=1;
    CHECK(w32_syscall(&tf)==status);
    CHECK(alloc_fail==1&&!diagnostic_log[0]&&!p->memory->pins);
    CHECK(p->memory->backing==backing&&heap_blocks==blocks);
    CHECK(task->w32_slow_window==1&&task->w32_slow_suppressed==7&&task->w32_slow_max==456);
    task->w32_slow_window=task->w32_slow_suppressed=task->w32_slow_max=0;
    g_ticks=ticks;
    alloc_fail=-1;
}
static void heap_trap(struct process *p, const char *api, bool before, uint32_t heap,
                      uint32_t third, uint32_t fourth, uint32_t result, uint32_t peb, int status){
    struct ciuki_w32_trace r={.event=before?CIUKI_W32_TRACE_ENTER:CIUKI_W32_TRACE_LEAVE,.module="kernel32.dll"};
    strcpy(r.symbol,api);
    r.value[0]=heap;r.value[2]=third;r.value[3]=fourth;r.value[4]=!strcmp(api,"HeapReAlloc")?15:7;
    r.value[7]=result;r.value[9]=result?123:8;r.value[10]=0x10040432;r.value[11]=peb;
    r.value[12]=1;r.value[13]=before;
    /* Never trust asserted validity or prefilled header bytes. */
    r.value[5]=r.value[16]=r.value[21]=0xdeadbeef;
    heap_submit(p,&r,status);
}
static void heap_scalar_history(void){
    struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);
    struct w32_diagnostic_state *s=p->w32->diagnostics;
    /* The application's call site alone prevents a contiguous reservation
     * of the requested size in the production Win32 application range. */
    struct ciuki_w32_vm code=request(0x10040000,4096,W32_MEM_RESERVE,W32_PAGE_EXECUTE_READ);
    CHECK(!w32_vm_alloc(p->memory,&code));
    struct ciuki_w32_vm large=request(0,0x6f8756d0,W32_MEM_RESERVE|W32_MEM_TOP_DOWN,W32_PAGE_READWRITE);
    CHECK(w32_vm_alloc(p->memory,&large)==W32_STATUS_NO_MEMORY);
    const uint32_t heap=0x400200,peb=0x400300,ptr=0x400600;
    heap_trap(p,"HeapAlloc",0,heap,0xf70,0,ptr,peb,0);
    unsigned origin=s->trace_count;
    heap_trap(p,"HeapAlloc",1,heap,32,0,0,peb,-EINVAL);
    heap_trap(p,"HeapFreeX",1,heap,ptr,0,0,peb,-EINVAL);
    heap_trap(p,"HeapFree",1,heap,ptr,0,1,peb,-EINVAL);
    heap_trap(p,"HeapSize",1,heap,ptr,0,0,peb,-EINVAL);
    CHECK(s->trace_count==origin);
    heap_trap(p,"HeapSize",0,heap,ptr,0,0xf70,peb,0);
    heap_trap(p,"HeapReAlloc",1,heap,ptr,0x222,0,peb,0);
    heap_trap(p,"HeapReAlloc",0,heap,ptr,0x222,0,peb,0); /* old extent survives */
    trace_checkpoint(p,s,"unload");
    CHECK(strstr(diagnostic_log,"function=HeapSize")&&strstr(diagnostic_log,"function=HeapReAlloc"));
    heap_trap(p,"HeapAlloc",0,heap,ptr+16,0,0,peb,0);
    const struct heap_match *m=&s->trace_ring->heaps[0].match;
    CHECK(m->seq==origin&&m->ptr==ptr&&m->bytes==0xf70&&!m->released);
    heap_trap(p,"HeapFree",1,heap,ptr,0,0,peb,0);
    heap_trap(p,"HeapFree",0,heap,ptr,0,1,peb,0);
    unsigned freed=s->trace_count;
    heap_trap(p,"HeapAlloc",0,heap,0x6f8756d0,0,0,peb,0);
    heap_trap(p,"HeapAlloc",0,heap,ptr,0,0,peb,0);
    m=&s->trace_ring->heaps[4].match;
    CHECK(m->seq==origin&&m->ptr==ptr&&m->released==freed);
    for(unsigned i=0;i<100;i++)heap_trap(p,"HeapFree",1,heap+0x10,ptr,0,0,peb,0);
    CHECK(s->trace_ring->heap_dropped==100);
    trace_checkpoint(p,s,"nonzero-exit");
    CHECK(strstr(diagnostic_log,"event=enter id=0 module=kernel32.dll function=HeapFree"));
    CHECK(strstr(diagnostic_log,"result=00000000:00000001 error=123 caller=10040432 known=1 entry_only=0"));
    CHECK(strstr(diagnostic_log,"peb=00400300 history_wrapped=0"));
    CHECK(strstr(diagnostic_log,"alloc_ptr=00400600 alloc_bytes=00000f70"));
    const char *removed[]={"sample=","readable=","units=","tail=","base_offset=","block_type=",
        "block_flags=","heap_flags=","force_flags=","process_heap=","nt_global_flag=","match_addr=","match_word="};
    for(unsigned i=0;i<sizeof(removed)/sizeof(*removed);i++)CHECK(!strstr(diagnostic_log,removed[i]));
    CHECK(!strstr(diagnostic_log,"deadbeef"));
    /* Reuse, then moving realloc. Old and new extents must not be conflated. */
    heap_trap(p,"HeapAlloc",0,heap,0x80,0,ptr,peb,0);origin=s->trace_count;
    heap_trap(p,"HeapReAlloc",0,heap,ptr,0x100,ptr+0x200,peb,0);
    heap_trap(p,"HeapAlloc",0,heap,ptr,0,0,peb,0);
    m=&s->trace_ring->heaps[2].match;
    CHECK(m->seq==origin&&m->released==origin+1&&m->bytes==0x80);
    heap_trap(p,"HeapAlloc",0,heap,ptr+0x208,0,0,peb,0);
    m=&s->trace_ring->heaps[3].match;
    CHECK(m->seq==origin+1&&!m->released&&m->bytes==0x100);
    for(unsigned i=0;i<HEAP_HISTORY;i++)heap_trap(p,"HeapAlloc",0,heap,32,0,0x500000+i*64,peb,0);
    heap_trap(p,"HeapAlloc",0,heap,ptr,0,0,peb,0);
    unsigned last=(s->trace_ring->heap_next+TRACE_HEAP_RESULTS-1)%TRACE_HEAP_RESULTS;
    CHECK(!s->trace_ring->heaps[last].match.ptr&&(s->trace_ring->heaps[last].r.value[5]&HEAP_HISTORY_WRAPPED));
    trace_flush(p,s,"exit");
    CHECK(strstr(diagnostic_log,"history_wrapped=1"));
    unsigned count=s->trace_count;
    heap_trap(p,"HeapAlloc",0,heap,16,0,ptr,peb,0);CHECK(s->trace_count==count);
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS scalar heap arguments, results, history, reuse, traps and losses");
}
static void heap_origin_test(void){
    struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace begin={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&begin);
    struct w32_diagnostic_state *s=p->w32->diagnostics;
    const uint32_t base=0x10000000,pc=base+0x1040,heap=0x400200,ptr=0x400600;
    uint32_t sp=t->stack_base+t->stack_bytes-256,bp=sp+32;
    /* A real kernel image view, with a synthetic load, argument setup and call.
     * The next page is executable too, but its PE section contains data. */
    make_pe(pe_data,false);put32(pe_data+0x98+28,base);put16(pe_data+0x86,2);
    uint8_t *section=pe_data+0x98+224+40;
    put32(section+8,4096);put32(section+12,0x2000);put32(section+16,512);
    put32(section+20,1024);put32(section+36,0x60000040);
    memset(pe_data+512,0x90,64);memset(pe_data+1024,0xab,64);
    const uint8_t instructions[]={0x8b,0x4e,0xf8,0x51,0x6a,0,0x52,0xff,0x15,0x10,0x20,0x00,0x10};
    memcpy(pe_data+512+64-sizeof(instructions),instructions,sizeof(instructions));
    struct ciuki_file file={pe_data,sizeof(pe_data),pe_read,0};struct w32_image im;
    CHECK(!w32_pe_validate(&file,&im)&&!w32_image_map(p,&file,&im,false));
    uint8_t byte;
    CHECK(!ua_read(p->memory,&byte,base,1)&&!ua_read(p->memory,&byte,pc-1,1));
    CHECK(!ua_read(p->memory,&byte,pc+4095,1));
    uint32_t frames[]={bp+16,pc+32,0xc0ffee11,0xc0ffee22,bp+16,pc+64};
    CHECK(!ua_write(p->memory,bp,frames,sizeof(frames)));
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_ENTER,.id=57,.module="kernel32.dll",.symbol="HeapAlloc",
        .value={heap,0,0x6f8756d0,0,7,3,4,0,0,71,pc,0x70001234,1,1,1,2,5,6,bp,sp,0x246,1}};
    r.value[21]=0;heap_submit(p,&r,-EINVAL);r.value[21]=1;
    r.value[4]=3;heap_submit(p,&r,-EINVAL);r.value[4]=7;
    r.value[2]=32;heap_submit(p,&r,-EINVAL);r.value[2]=0x6f8756d0;
    heap_submit(p,&r,0);
    /* Change both sources before emitting the frozen record. */
    memset(frames,0,sizeof(frames));CHECK(!ua_write(p->memory,bp,frames,sizeof(frames)));
    CHECK(!ua_write(p->memory,pc-4,frames,4));
    trace_checkpoint(p,s,"unload");
    char expected[180];
    snprintf(expected,sizeof(expected),"regs=00000001:00000002:00000003:00000004:00000005:00000006:%08x:%08x:00000246",bp,sp);
    CHECK(strstr(diagnostic_log,expected)&&!strstr(diagnostic_log,"c0ffee"));
    CHECK(strstr(diagnostic_log,"caller=10001040 target=70001234")&&strstr(diagnostic_log,"event=enter id=57"));
    CHECK(strstr(diagnostic_log,"depth=2 returns=10001060:10001080:00000000:00000000"));
    CHECK(strstr(diagnostic_log,"code_start=10001000 code_bytes=64 code_hex=90909090:"));
    CHECK(strstr(diagnostic_log,"9090908b:4ef8516a:0052ff15:10200010"));
    /* Only the newest same-heap unreleased base qualifies below the threshold. */
    heap_trap(p,"HeapAlloc",0,heap,0x40,0,ptr,0,0);unsigned origin=s->trace_count;
    trace_checkpoint(p,s,"unload");
    r.value[2]=ptr;r.value[0]=heap+16;heap_submit(p,&r,0);
    r.value[0]=heap;r.value[2]=ptr+8;heap_submit(p,&r,0);
    trace_checkpoint(p,s,"unload");CHECK(!strstr(diagnostic_log,"code_hex="));
    r.value[2]=ptr;r.value[10]=base+0x1004;heap_submit(p,&r,0);
    trace_checkpoint(p,s,"unload");snprintf(expected,sizeof(expected),"live_seq=%u ",origin);
    CHECK(strstr(diagnostic_log,expected)&&strstr(diagnostic_log,"code_start=10001000 code_bytes=4 code_hex=90909090:00000000"));
    heap_trap(p,"HeapFree",0,heap,ptr,0,1,0,0);heap_submit(p,&r,0);
    trace_checkpoint(p,s,"unload");CHECK(!strstr(diagnostic_log,"code_hex="));
    /* Non-code image sections, private RWX pages, invalid stack links and
     * out-of-range addresses never supply bytes or unverified stack words. */
    r.value[2]=0x6f8756d0;
    const uint32_t pcs[]={pc+4096,0x400380,0,0xfffffffc,base+32};
    memset(frames,0xab,sizeof(frames));CHECK(!ua_write(p->memory,0x400370,frames,sizeof(frames)));
    frames[1]=0x400380;CHECK(!ua_write(p->memory,bp,frames,sizeof(frames)));
    for(unsigned i=0;i<sizeof(pcs)/sizeof(*pcs);i++){
        r.value[10]=pcs[i];heap_submit(p,&r,0);trace_checkpoint(p,s,"unload");
        CHECK(strstr(diagnostic_log,"depth=0 returns=00000000:")&&strstr(diagnostic_log,"code_bytes=0 code_hex=00000000:"));
        CHECK(!strstr(diagnostic_log,"abababab"));
    }
    r.value[10]=pc;r.value[18]=bp+1;
    struct ciuki_w32_vm guard=request(base+0x1000,PAGE_SIZE,0,W32_PAGE_EXECUTE_READ|W32_PAGE_GUARD);
    CHECK(!w32_vm_protect(p->memory,&guard));
    heap_submit(p,&r,0);trace_checkpoint(p,s,"unload");
    CHECK(strstr(diagnostic_log,"code_bytes=0 ")&&(ua_find(p->memory,pc)->w32_protect&W32_PAGE_GUARD));
    guard=request(base+0x1000,PAGE_SIZE,0,W32_PAGE_EXECUTE_READ);
    CHECK(!w32_vm_protect(p->memory,&guard));
    uint32_t chain[10];
    for(unsigned i=0;i<5;i++){chain[2*i]=bp+8*(i+1);chain[2*i+1]=pc+i*4;}
    CHECK(!ua_write(p->memory,bp,chain,sizeof(chain)));
    r.value[18]=bp;heap_submit(p,&r,0);trace_checkpoint(p,s,"unload");
    CHECK(strstr(diagnostic_log,"depth=4 returns=10001040:10001044:10001048:1000104c "));
    r.value[18]=bp+1;
    for(unsigned i=0;i<TRACE_HEAP_RESULTS+3;i++)heap_submit(p,&r,0);
    trace_dump(p,s,s->trace_ring,"test-budget",3,trace_sink(true));
    CHECK(strstr(diagnostic_log,"heap_records=2 heap_dropped=65")&&strstr(diagnostic_log,"depth=0 "));
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS resident HeapAlloc origin, scoped registers, bounded stack, executable PE bytes and losses");
}
static void gtantdll_loader_reads(void){
    struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace begin={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&begin);
    struct w32_diagnostic_state *s=p->w32->diagnostics;
    const uint32_t base=0x70000000,ldr=0x601100,entry=0x602100;
    make_pe(pe_data,true);put32(pe_data+0x98+28,base);
    /* Two sorted names, with the second at EAT index zero. The first
     * page of RX contains no instruction in the directory span. */
    put32(pe_data+0x98+96,0x1000);put32(pe_data+0x98+100,0x100);
    put32(pe_data+0x98+224+36,0x60000020);
    uint8_t *ed=pe_data+512;memset(ed,0,512);
    put32(ed+12,0x1028);put32(ed+16,1);put32(ed+20,2);put32(ed+24,2);
    put32(ed+28,0x1040);put32(ed+32,0x1048);put32(ed+36,0x1050);
    memcpy(ed+40,"ntdll.dll",10);
    put32(ed+64,0x1100);put32(ed+68,0x1110);put32(ed+72,0x105f);put32(ed+76,0x1054);
    put16(ed+80,1);put16(ed+82,0);memcpy(ed+84,"BetaSecret\0BetaSea",19);
    const uint8_t steps[]={0xcf,0x9d,0x8a,0x00,0x8a,0x00}; /* iretd, popfd, two mov al,[eax] */
    memcpy(ed+0x100,steps+2,4); /* IRETD target on the guarded RX page */
    /* The real process_loader and its lock reside in ntdll's writable data. */
    const uint32_t lock=base+0x2100,head=ldr+12;
    uint8_t *data=pe_data+0x98+224+40;
    put16(pe_data+0x86,2);put32(data+8,4096);put32(data+12,0x2000);put32(data+36,0xc0000080);
    struct ciuki_file file={pe_data,sizeof(pe_data),pe_read,0};struct w32_image im;
    CHECK(!w32_pe_validate(&file,&im)&&!w32_image_map(p,&file,&im,true));
    uint8_t byte;CHECK(!ua_read(p->memory,&byte,base,1));
    CHECK(!ua_read(p->memory,&byte,base+4096,1));
    struct ciuki_w32_vm vm=request(0x600000,4*4096,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(p->memory,&vm));p->w32_peb=vm.address;
    uint32_t fields[9]={ldr+12,ldr+12,0,0,0,0,base,0,im.bytes};
    CHECK(!ua_write(p->memory,p->w32_peb+12,&ldr,4));
    CHECK(!ua_write(p->memory,p->w32_peb+0xa0,&lock,4));
    uint32_t owner=t->tid+1;
    CHECK(!ua_user_write(p->memory,lock+12,&owner,4));
    CHECK(!ua_write(p->memory,head,&entry,4));
    CHECK(!ua_write(p->memory,head+4,&head,4));
    CHECK(!ua_write(p->memory,entry,fields,sizeof(fields)));
    uint32_t pages[]={p->w32_peb,ldr,entry,base},original[4];
    for(unsigned i=0;i<4;i++)original[i]=*pte(p->memory,pages[i],false);
    struct ciuki_w32_diagnostic note={.header={1,sizeof(note),W32_DIAGNOSTIC,0},.kind=1};
    strcpy((char *)note.payload,"module-handle check=a:00001234:70000000:00000000:0000007b:00000000 module=Ntdll.dll");
    struct trap_frame tf={.vector=14,.err=5,.eip=0x400500,.cs=SEL_UCODE,.ds=SEL_UDATA,.es=SEL_UDATA};
    uint8_t scalar[640]={0};
    for(unsigned i=0;i<sizeof(scalar);i+=2)scalar[i]=0x8a; /* mov al,[eax] */
    CHECK(!ua_write(p->memory,tf.eip,scalar,sizeof(scalar)));
    const uint8_t strings[]={0xa6,0xf3,0xa6,0xf3,0xa7,0x67,0xa6,0x61};
    CHECK(!ua_write(p->memory,0x400800,strings,sizeof(strings)));
    CHECK(!ua_write(p->memory,0x400810,steps,sizeof(steps)));
    const uint32_t stack=p->w32_peb+0x100,frame[]={base+0x1100,SEL_UCODE,0x346};
    CHECK(!ua_write(p->memory,stack,frame,sizeof(frame)));
    unsigned backing=p->memory->backing,blocks=heap_blocks;
    diagnostic_log[0]=0;alloc_fail=1;
    CHECK(!t->task->w32_loader_reads);
    w32_diagnostic_record(t,&note);CHECK(t->task->w32_loader_reads);
    CHECK(!ua_sample_page(p->memory,0x400000,0)); /* executable */
    CHECK(!ua_sample_page(p->memory,0x603000,0)); /* cold */
    struct loader_window *window=&s->trace_ring->reading;
    /* Interrupted list_add after prev->Flink, before head->Blink. Even a
     * forward walk with valid entry backlinks must skip this interval. */
    w32_loader_read_return(t,&tf);
    CHECK(!window->pages&&!window->ranges&&!window->sample.count&&window->sample.missed==1);
    for(unsigned i=0;i<4;i++)CHECK(*pte(p->memory,pages[i],false)==original[i]);
    CHECK(!w32_loader_read_trap(t,&tf,entry+0x44));
    CHECK(!ua_write(p->memory,head+4,&entry,4));
    owner=t->tid;CHECK(!ua_user_write(p->memory,lock+12,&owner,4));
    w32_loader_read_return(t,&tf);
    CHECK(w32_loader_read_trap(t,&tf,entry+0x44)&&window->retry&&window->sample.count==1);
    /* Interrupted list_remove after next->Blink, before prev->Flink.
     * A pending retry must not rearm the old page set for a foreign owner. */
    owner=t->tid+1;CHECK(!ua_user_write(p->memory,lock+12,&owner,4));
    CHECK(!ua_write(p->memory,head+4,&head,4));
    w32_loader_read_return(t,&tf);
    CHECK(!window->retry&&!window->pages&&!window->ranges&&window->sample.missed==2);
    for(unsigned i=0;i<4;i++)CHECK(*pte(p->memory,pages[i],false)==original[i]);
    CHECK(!w32_loader_read_trap(t,&tf,base+60)&&window->sample.count==1);
    CHECK(!ua_write(p->memory,head,&head,4));
    owner=0;CHECK(!ua_user_write(p->memory,lock+12,&owner,4));
    w32_loader_read_return(t,&tf);
    CHECK(window->ranges==2&&window->pages==2); /* newly empty list */
    tf.vector=32;CHECK(!w32_loader_read_trap(t,&tf,0));tf.vector=14;
    CHECK(!ua_write(p->memory,head,&entry,4)&&!ua_write(p->memory,head+4,&entry,4));
    uint32_t cold=0x603000;
    CHECK(!ua_write(p->memory,p->w32_peb+0xa0,&cold,4));
    w32_loader_read_return(t,&tf);
    CHECK(!window->pages&&!window->ranges&&window->sample.missed==3);
    CHECK(!ua_write(p->memory,p->w32_peb+0xa0,&lock,4));
    w32_diagnostic_record(t,&note);
    uint32_t offsets[]={12,0x14,0x44,60};
    for(unsigned n=0;n<4;n++){
        w32_loader_read_return(t,&tf);
        for(unsigned i=0;i<4;i++)
            CHECK(*pte(p->memory,pages[i],false)==(i<n?original[i]:original[i]&~PTE_U));
        CHECK(w32_loader_read_trap(t,&tf,pages[n]+offsets[n]));
        for(unsigned i=0;i<4;i++)CHECK(*pte(p->memory,pages[i],false)==original[i]);
    }
    tf.vector=32;w32_loader_read_return(t,&tf);CHECK(!w32_loader_read_trap(t,&tf,0));
    tf.vector=128;w32_loader_read_return(t,&tf);CHECK(!w32_loader_read_trap(t,&tf,0));
    for(unsigned i=0;i<4;i++)CHECK(*pte(p->memory,pages[i],false)==original[i]);
    tf.vector=14;tf.err=4;w32_loader_read_return(t,&tf);
    CHECK(!w32_loader_read_trap(t,&tf,0x603000)); /* genuine fault */
    tf.err=7;w32_loader_read_return(t,&tf);CHECK(w32_loader_read_trap(t,&tf,ldr+12)); /* write */
    CHECK(window->sample.missed==1); /* write retry leaves the page open */
    tf.err=5;w32_loader_read_return(t,&tf);CHECK(w32_loader_read_trap(t,&tf,entry+0x80)); /* other object */
    CHECK(!diagnostic_log[0]&&alloc_fail==1&&!p->memory->pins&&backing==p->memory->backing&&blocks==heap_blocks);
    alloc_fail=-1;
    heap_trap(p,"HeapAlloc",0,0x400200,64,0,0x400600,p->w32_peb,0);
    CHECK(t->task->w32_loader_reads);
    heap_trap(p,"HeapAlloc",0,0x400200,0x6f8756d0,0,0,p->w32_peb,0);
    CHECK(!t->task->w32_loader_reads&&!diagnostic_log[0]);
    trace_checkpoint(p,s,"unload");
    CHECK(strstr(diagnostic_log,"event=loader-window ")&&strstr(diagnostic_log,"samples=4 missed=1 dropped=0 excluded=2"));
    CHECK(strstr(diagnostic_log,"structure=PEB offset=0000000c\n"));
    CHECK(strstr(diagnostic_log,"structure=PEB_LDR_DATA offset=00000014\n"));
    CHECK(strstr(diagnostic_log,"structure=NTDLL_ENTRY offset=00000044\n"));
    CHECK(strstr(diagnostic_log,"structure=NTDLL_DOS offset=0000003c\n"));
    CHECK(!strstr(diagnostic_log,"offset=00000080"));
    w32_diagnostic_record(t,&note);
    window=&s->trace_ring->reading;
    /* No intervening syscall or timer. Read both pages repeatedly and
     * distinguish a byte inside a string from the name table itself. */
    uint32_t walk[]={0,0x3c,0x80,0x98+96,0x98+224+40+36,0x1018,0x104c,0x1054,0x1056,0x1052,0x1040,0x1040};
    uint32_t rx=*pte(p->memory,base+4096,false);
    diagnostic_log[0]=0;alloc_fail=1;
    for(unsigned i=0;i<ARRAY_SIZE(walk);i++){
        tf.vector=14;tf.err=5;tf.eflags=0x202;
        w32_loader_read_return(t,&tf);
        CHECK(*pte(p->memory,base+4096,false)==(rx&~PTE_U));
        CHECK(w32_loader_read_trap(t,&tf,base+walk[i]));
        CHECK(*pte(p->memory,base+4096,false)==rx);
        CHECK(tf.eflags==0x202);
        w32_loader_read_return(t,&tf);CHECK(tf.eflags==0x302);
        tf.vector=1;tf.eip+=2;
        CHECK(w32_loader_read_trap(t,&tf,0)&&tf.eflags==0x202);
        CHECK(*pte(p->memory,base+4096,false)==rx);
    }
    CHECK(!diagnostic_log[0]&&alloc_fail==1&&!window->sample.missed&&window->sample.count==11);
    alloc_fail=-1;
    heap_trap(p,"HeapAlloc",0,0x400200,0x6f8756d0,0,0,p->w32_peb,0);
    trace_checkpoint(p,s,"unload");
    CHECK(strstr(diagnostic_log,"samples=11 missed=0 dropped=0 excluded=0"));
    CHECK(strstr(diagnostic_log,"structure=NTDLL_NT offset=00000078"));
    CHECK(strstr(diagnostic_log,"structure=NTDLL_SECTION offset=00000024 index=1"));
    CHECK(strstr(diagnostic_log,"structure=NTDLL_EXPORT offset=00000018"));
    CHECK(strstr(diagnostic_log,"structure=NTDLL_NAMES offset=00000000 index=1"));
    CHECK(strstr(diagnostic_log,"structure=NTDLL_NAME offset=00000002 index=1"));
    CHECK(strstr(diagnostic_log,"structure=NTDLL_ORDINALS offset=00000000 index=1"));
    CHECK(strstr(diagnostic_log,"structure=NTDLL_EAT offset=00000000 index=0"));
    CHECK(!strstr(diagnostic_log,"BetaSecret"));
    /* A scalar read must not leave the loader entry page open for the
     * following comparison. Segment pushes need only save 16 bits. */
    w32_diagnostic_record(t,&note);
    window=&s->trace_ring->reading;
    tf.vector=14;w32_loader_read_return(t,&tf);
    CHECK(w32_loader_read_trap(t,&tf,entry+0x18));
    w32_loader_read_return(t,&tf);tf.vector=1;tf.eip=0x400800;
    CHECK(w32_loader_read_trap(t,&tf,0)&&tf.eflags==0x202);
    tf.vector=14;tf.esi=entry+0x20;tf.edi=entry+0x44;
    tf.ds|=0xabcd0000;tf.es|=0x12340000;
    w32_loader_read_return(t,&tf);
    CHECK(w32_loader_read_trap(t,&tf,tf.esi));
    CHECK(window->sample.count==3&&!window->sample.missed);
    CHECK(window->sample.hits[1].offset==0x20&&window->sample.hits[2].offset==0x44);
    w32_loader_read_return(t,&tf);tf.vector=1;tf.eip++;
    CHECK(w32_loader_read_trap(t,&tf,0)&&tf.eflags==0x202);
    tf.ds=tf.es=SEL_UDATA;
    /* Two ordinary modules have no identity in the public record. The
     * same field offset in both must not look like a complete sample. */
    loader_range(window,entry+0x80,0x50,READ_ENTRY);
    loader_range(window,entry+0x100,0x50,READ_ENTRY);
    tf.vector=14;tf.eip=0x400800;tf.esi=entry+0x98;tf.edi=entry+0x118;
    w32_loader_read_return(t,&tf);
    CHECK(w32_loader_read_trap(t,&tf,tf.edi));
    CHECK(window->sample.count==4&&window->sample.missed==1);
    w32_loader_read_return(t,&tf);tf.vector=1;tf.eip++;
    CHECK(w32_loader_read_trap(t,&tf,0)&&tf.eflags==0x202);
    /* A single #PF must cover both names. Step REP one iteration at a
     * time, returning to the same PC until count exhaustion or mismatch. */
    for(unsigned mode=0;mode<3;mode++){
        diagnostic_log[0]=0;
        w32_diagnostic_record(t,&note);
        window=&s->trace_ring->reading;
        unsigned width=mode==2?4:1, iterations=mode==0?1:mode==1?3:2;
        tf.eip=0x400800+(mode==0?0:mode==1?1:3);
        tf.esi=base+0x1054;tf.edi=base+0x105f;
        tf.ecx=mode==2?5:iterations;
        blocks=heap_blocks;
        alloc_fail=1;
        for(unsigned i=0;i<iterations;i++){
            tf.vector=14;
            w32_loader_read_return(t,&tf);
            CHECK(*pte(p->memory,base+4096,false)==(rx&~PTE_U));
            CHECK(w32_loader_read_trap(t,&tf,mode==2?tf.edi:tf.esi));
            CHECK(window->sample.count==2*(i+1));
            for(unsigned k=0;k<2;k++){
                struct loader_hit *h=&window->sample.hits[2*i+k];
                CHECK(h->kind==READ_NAME&&h->index==(mode==2?k:1-k)&&h->offset==i*width);
            }
            w32_loader_read_return(t,&tf);CHECK(tf.eflags==0x302);
            tf.esi+=width;tf.edi+=width;
            if(mode)tf.ecx--;
            if(i+1==iterations)tf.eip+=mode?2:1;
            tf.vector=1;CHECK(w32_loader_read_trap(t,&tf,0)&&tf.eflags==0x202);
        }
        CHECK(!window->sample.missed&&!window->sample.excluded&&!diagnostic_log[0]);
        CHECK(alloc_fail==1&&!p->memory->pins&&backing==p->memory->backing&&blocks==heap_blocks);
        alloc_fail=-1;
        heap_trap(p,"HeapAlloc",0,0x400200,0x6f8756d0,0,0,p->w32_peb,0);
        trace_checkpoint(p,s,"unload");
        CHECK(strstr(diagnostic_log,"missed=0 dropped=0 excluded=0"));
        CHECK(strstr(diagnostic_log,"structure=NTDLL_NAME offset=00000000 index=0"));
        CHECK(strstr(diagnostic_log,"structure=NTDLL_NAME offset=00000000 index=1"));
        CHECK(!strstr(diagnostic_log,"BetaSe"));
    }
    /* A program uses a stack on an observed page to enable TF. POPFD and
     * IRETD first trap after the following MOV. Model that instruction
     * and a second user step across another normally guarded page. */
    for(unsigned i=0;i<2;i++){
        w32_diagnostic_record(t,&note);
        window=&s->trace_ring->reading;
        tf.vector=14;tf.eip=0x400811-i;tf.user_esp=i?stack:stack+8;
        w32_loader_read_return(t,&tf);
        CHECK(*pte(p->memory,stack,false)==(original[0]&~PTE_U));
        CHECK(w32_loader_read_trap(t,&tf,tf.user_esp));
        CHECK(window->sample.missed==1&&!window->pending);
        w32_loader_read_return(t,&tf);
        CHECK(tf.eflags==0x202&&!window->stepping&&*pte(p->memory,stack,false)==original[0]);
        CHECK(!ua_user_read_resident(p->memory,&tf.eflags,stack+8,4));
        tf.user_esp=stack+12;tf.eip=i?frame[0]:tf.eip+1;
        if(i){
            /* IRETD lands on the export page. Its fetch faults before
             * the first user step. Retrying it must preserve user TF. */
            CHECK(*pte(p->memory,tf.eip,false)==(rx&~PTE_U));
            CHECK(w32_loader_read_trap(t,&tf,tf.eip)&&tf.eflags==frame[2]);
            w32_loader_read_return(t,&tf);
            CHECK(tf.eflags==frame[2]&&!window->stepping&&!window->pages);
        }
        for(unsigned j=0;j<2;j++){
            CHECK(!ua_user_read_resident(p->memory,&byte,tf.eip,1)&&byte==0x8a);
            tf.eax=j?base+60:stack;
            CHECK(!ua_user_read_resident(p->memory,&byte,tf.eax,1));
            tf.eip+=2;tf.vector=1;
            CHECK(!w32_loader_read_trap(t,&tf,0)&&tf.eflags==frame[2]);
            if(!j)w32_loader_read_return(t,&tf);
        }
        CHECK(window->sample.missed==(i?4u:2u)&&window->faults==1+i&&!window->pages);
        tf.eflags=0x202;tf.eip=0x400500;tf.eax=stack;
        w32_loader_read_return(t,&tf);
        CHECK(*pte(p->memory,stack,false)==(original[0]&~PTE_U));
        tf.vector=14;CHECK(w32_loader_read_trap(t,&tf,stack));
        w32_loader_read_return(t,&tf);CHECK(tf.eflags==0x302);
        tf.vector=1;tf.eip+=2;
        CHECK(w32_loader_read_trap(t,&tf,0)&&tf.eflags==0x202);
    }
    /* A suspension can leave the retry PC unchanged but replace MOV
     * with POPFD before the final return. Do not borrow TF then either. */
    w32_diagnostic_record(t,&note);
    tf.vector=14;tf.user_esp=stack+8;tf.eax=tf.user_esp;
    w32_loader_read_return(t,&tf);
    CHECK(w32_loader_read_trap(t,&tf,tf.user_esp)&&window->pending);
    CHECK(!ua_write(p->memory,tf.eip,steps+1,1));
    w32_loader_read_return(t,&tf);
    CHECK(tf.eflags==0x202&&!window->stepping&&window->sample.missed==1);
    CHECK(*pte(p->memory,stack,false)==original[0]);
    tf.vector=32;CHECK(!w32_loader_read_trap(t,&tf,0));
    CHECK(!ua_write(p->memory,tf.eip,scalar,1));
    /* Grouped REP, unsupported address override, POPAD (multiple stack
     * reads), and unavailable instruction bytes cannot claim completeness. */
    diagnostic_log[0]=0;
    w32_diagnostic_record(t,&note);
    window=&s->trace_ring->reading;
    uint32_t pcs[]={0x400801,0x400805,0x400807,0x603000};
    for(unsigned i=0;i<ARRAY_SIZE(pcs);i++){
        tf.vector=14;tf.eip=pcs[i];tf.ecx=3;tf.user_esp=tf.esi=base+0x1054;tf.edi=base+0x105f;
        w32_loader_read_return(t,&tf);
        CHECK(*pte(p->memory,base+4096,false)==(rx&~PTE_U));
        CHECK(w32_loader_read_trap(t,&tf,tf.esi));
        w32_loader_read_return(t,&tf);
        CHECK(*pte(p->memory,base+4096,false)==rx);
        if(!i){ /* only the known REP comparison borrows a step */
            CHECK(tf.eflags==0x302);
            tf.vector=1;tf.ecx=0;
            CHECK(w32_loader_read_trap(t,&tf,0)&&tf.eflags==0x202);
        }else{
            CHECK(tf.eflags==0x202&&!window->stepping);
            tf.vector=32;CHECK(!w32_loader_read_trap(t,&tf,0));
        }
        CHECK(window->sample.missed==i+1);
    }
    CHECK(!ua_sample_page(p->memory,0x603000,0));
    heap_trap(p,"HeapAlloc",0,0x400200,0x6f8756d0,0,0,p->w32_peb,0);
    trace_checkpoint(p,s,"unload");
    CHECK(strstr(diagnostic_log,"samples=2 missed=4 dropped=0 excluded=0"));
    tf.eip=0x400500;
    /* Exercise the retry path past the interval budget, including an
     * incomplete final batch. All 301 addresses are on the same page. */
    diagnostic_log[0]=0;
    w32_diagnostic_record(t,&note);
    window=&s->trace_ring->reading;
    for(unsigned i=0;i<301;i++){
        tf.vector=14;
        w32_loader_read_return(t,&tf);
        CHECK(w32_loader_read_trap(t,&tf,base+i));
        w32_loader_read_return(t,&tf);
        CHECK(tf.eflags==0x302);
        tf.vector=1;tf.eip+=2;
        CHECK(w32_loader_read_trap(t,&tf,0) && tf.eflags==0x202);
    }
    CHECK(window->intervals==1 && window->faults==301 && window->sample.count==301);
    heap_trap(p,"HeapAlloc",0,0x400200,0x6f8756d0,0,0,p->w32_peb,0);
    trace_checkpoint(p,s,"unload");
    CHECK(strstr(diagnostic_log,"samples=301 missed=0 dropped=0"));
    CHECK(strstr(diagnostic_log," count=5 reads=00070000:000000a8:"));
    /* A full window still fits one normal checkpoint. Enforce the
     * process-wide budget too, including a partial final group. */
    struct loader_result *full=&s->trace_ring->reads;
    full->start=123;full->failure=124;full->count=READ_HITS;
    for(unsigned i=0;i<READ_HITS;i++)full->hits[i]=(struct loader_hit){READ_NAME,i,2};
    diagnostic_log[0]=0;
    trace_dump(p,s,s->trace_ring,"unload",512,trace_sink(true));
    CHECK(strstr(diagnostic_log,"samples=2048 missed=0 dropped=0"));
    CHECK(strstr(diagnostic_log,"event=loader-batch lookup_seq=123 count=8 reads=000d0000:00000002:"));
    CHECK(strstr(diagnostic_log,"000d07ff:00000002\n"));
    diagnostic_log[0]=0;
    trace_dump(p,s,s->trace_ring,"unload",3,trace_sink(true));
    CHECK(strstr(diagnostic_log,"samples=8 missed=0 dropped=2040"));
    full->failure=0;
    w32_diagnostic_record(t,&note);window=&s->trace_ring->reading;
    tf.eflags=0x302;tf.vector=1;w32_loader_read_return(t,&tf);
    CHECK(!w32_loader_read_trap(t,&tf,0)&&tf.eflags==0x302&&window->sample.missed==1);
    tf.eflags=0x202;tf.vector=14;w32_loader_read_return(t,&tf);
    CHECK(w32_loader_read_trap(t,&tf,base+60));w32_loader_read_return(t,&tf);
    tf.vector=32;CHECK(!w32_loader_read_trap(t,&tf,0)&&tf.eflags==0x202);
    CHECK(*pte(p->memory,base+4096,false)==rx);
    window->faults=READ_FAULTS;
    w32_loader_read_return(t,&tf);
    CHECK(!t->task->w32_loader_reads&&window->sample.missed==2);
    struct ciuki_w32_vm guard=request(0x602000,4096,0,W32_PAGE_GUARD|W32_PAGE_READWRITE);
    CHECK(!w32_vm_protect(p->memory,&guard));
    uint32_t guarded=*pte(p->memory,entry,false);
    w32_diagnostic_record(t,&note);w32_loader_read_return(t,&tf);
    CHECK(!ua_sample_page(p->memory,0x602000,0));
    tf.vector=14;tf.err=4;CHECK(!w32_loader_read_trap(t,&tf,entry));
    CHECK(*pte(p->memory,entry,false)==guarded);
    guard=request(0x602000,4096,0,W32_PAGE_READWRITE);CHECK(!w32_vm_protect(p->memory,&guard));
    original[2]=*pte(p->memory,entry,false);
    uint64_t before=g_ticks;
    w32_diagnostic_record(t,&note);g_ticks+=READ_TICKS;w32_loader_read_return(t,&tf);
    CHECK(!t->task->w32_loader_reads);g_ticks=before;
    w32_diagnostic_record(t,&note);w32_observation_lost(t,true);
    CHECK(!t->task->w32_loader_reads);
    w32_diagnostic_record(t,&note);trace_checkpoint(p,s,"child");w32_loader_read_return(t,&tf);
    CHECK(!t->task->w32_loader_reads);
    for(unsigned i=0;i<4;i++)CHECK(*pte(p->memory,pages[i],false)==original[i]);
    destroy_win32(p);diagnostic_log[0]=0;
    puts("PASS resident loader samples, PTE restore, retry, loss, expiration and offset-only output");
}
static void gtantdll_proc_lookup(void){
    uint64_t before=g_ticks;struct process *p;struct proc_thread *t=new_win32(&p);
    CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=1};
    const char *text="proc-address check=00600000:70010000:00000000:0000007b:00000001:00000000:10010000 module=ntdll.dll!NtQueryPerformanceCounter";
    strcpy((char *)a.payload,text);
    struct ciuki_w32_diagnostic trace={.header={1,sizeof(trace),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&trace,&r);
    struct w32_diagnostic_state *s=p->w32->diagnostics;
    /* A clock-export name must not send this scalar completion through the
     * ordinary performance-counter buffer reader. The base is cold. */
    struct ciuki_w32_vm q=request(0x600000,4096,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(p->memory,&q));
    CHECK(!ua_write(p->memory,0x400000,&a,sizeof(a)));
    q=request(0x400000,4096,0,W32_PAGE_READONLY);CHECK(!w32_vm_protect(p->memory,&q));
    unsigned backing=p->memory->backing,blocks=heap_blocks;
    t->task->w32_slow_window=1;t->task->w32_slow_suppressed=7;t->task->w32_slow_max=456;
    g_ticks=10000;diagnostic_log[0]=0;
    struct trap_frame tf={.ebx=0x400000,.ecx=sizeof(a),.edx=W32_DIAGNOSTIC};
    for(unsigned i=0;i<TRACE_LOOKUPS+3;i++){
        alloc_fail=1;CHECK(!w32_syscall(&tf));CHECK(alloc_fail==1);alloc_fail=-1;
        CHECK(!diagnostic_log[0]&&p->memory->backing==backing&&!p->memory->pins&&heap_blocks==blocks);
        CHECK(t->task->w32_slow_window==1&&t->task->w32_slow_suppressed==7&&t->task->w32_slow_max==456);
    }
    CHECK(s->trace_count==TRACE_LOOKUPS+4&&s->trace_ring->lookup_count==TRACE_LOOKUPS);
    CHECK(s->trace_ring->lookup_dropped==3);
    struct trace_snapshot *e=&s->trace_ring->lookups[(s->trace_ring->lookup_next+TRACE_LOOKUPS-1)%TRACE_LOOKUPS];
    CHECK(e->module_lookup==3&&e->r.value[0]==0x600000&&e->r.value[1]==0x70010000&&e->r.value[3]==123);
    CHECK(e->r.value[4]==1&&e->r.value[6]==0x10010000&&!strcmp(e->r.symbol,"NtQueryPerformanceCounter"));
    /* Captured names and scalars survive producer mutation. */
    memset(a.payload,0,sizeof(a.payload));
    trace_emit(p,e,trace_sink(true));
    CHECK(strstr(diagnostic_log,"event=proc-address api=LdrGetProcedureAddress module=ntdll.dll function=NtQueryPerformanceCounter handle=00600000 address=70010000 status=00000000 error=123 ordinal=1 name_flags=0 caller=10010000"));
    diagnostic_log[0]=0;tf.ebx=0x600000;CHECK(w32_syscall(&tf)==-EFAULT);
    CHECK(!diagnostic_log[0]&&p->memory->backing==backing&&s->trace_ring->lookup_dropped==4);
    const char *bad[]={
        "proc-address check=0:0:0:0:0:10:0 module=ntdll.dll!Foo", /* invalid flags */
        "proc-address check=0:0:0:0:0:0 module=ntdll.dll!Foo", /* missing field */
        "proc-address check=0:0:0:0:0:0:0 module=ntdll.dll", /* no symbol */
        "proc-address check=0:0:0:0:0:0:0 module=ntdll.dll!private text"
    };
    unsigned count=s->trace_count;
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++){
        strcpy((char *)a.payload,bad[i]);w32_diagnostic_record(t,&a);CHECK(s->trace_count==count);
    }
    trace_checkpoint(p,s,"test-procs");
    CHECK(strstr(diagnostic_log,"module_records=16 module_dropped=4"));
    destroy_win32(p);diagnostic_log[0]=0;g_ticks=before;
    puts("PASS gtantdll procedure completions: scalar-only resident transport, no allocation/pins/page-in/latency output, bounded exact losses");
}
static void gtasd_module_lookup(void){
    struct process *p;struct proc_thread *t=new_win32(&p);CHECK(!w32_process_init(p));
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=1};
    strcpy((char *)a.payload,"module-handle check=a:00001234:00400000:00000000:0000007b:00000000 module=provider.dll");
    w32_diagnostic_record(t,&a);CHECK(!p->w32->diagnostics); /* ordinary process, no allocation */
    p->w32->secdrv=true;
    w32_diagnostic_record(t,&a);CHECK(!p->w32->diagnostics); /* closed window, no allocation */
    CHECK(!w32_diagnostic_image(p,0,0)); /* spawn-time initialization, outside lookup */
    struct ciuki_w32_diagnostic trace={.header={1,sizeof(trace),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&trace,&r);
    struct w32_diagnostic_state *s=p->w32->diagnostics;
    uint8_t header[256]={0};header[0]='M';header[1]='Z';put32(header+60,64);
    put32(header+64,0x4550);put16(header+68,0x14c);put16(header+70,3);put16(header+84,224);
    put16(header+88,0x10b);put32(header+104,0x1000);put32(header+116,0x400000);
    put32(header+120,0x1000);put32(header+144,0x4000);put32(header+148,0x200);
    put32(header+180,16);put32(header+184,0x2000);put32(header+188,0x180);
    CHECK(!ua_write(p->memory,0x400000,header,sizeof(header)));
    uint64_t before=g_ticks;g_ticks=10000;
    diagnostic_log[0]=0;w32_diagnostic_record(t,&a);CHECK(!diagnostic_log[0]);
    unsigned at=(s->trace_ring->lookup_next+TRACE_LOOKUPS-1)%TRACE_LOOKUPS;
    struct trace_snapshot *e=&s->trace_ring->lookups[at];
    CHECK(e->r.value[3]==5&&e->r.value[15]==0x400000&&e->r.value[16]==0x4000);
    CHECK(e->r.value[0]==0x1234&&e->r.value[7]==0x400000&&e->r.value[9]==123);
    /* No re-read at dump: changing the image cannot rewrite past evidence. */
    put32(header+144,0xdeadbeef);CHECK(!ua_write(p->memory,0x400000,header,sizeof(header)));
    diagnostic_log[0]=0;trace_emit(p,e,trace_sink(true));
    CHECK(strstr(diagnostic_log,"event=module-handle api=GetModuleHandleA module=provider.dll name_ptr=00001234 handle=00400000 status=00000000 error=123"));
    CHECK(strstr(diagnostic_log,"header_state=5 lfanew=00000040 image_base=00400000 image_size=00004000 headers=00000200 sections=3 export_rva=00002000 export_size=00000180 section_align=00001000 entry_rva=00001000 directories=16"));
    /* Missing, unreadable, malformed and wrapping headers are observations,
     * never faults or guessed PE fields. The original memory is unchanged. */
    for(unsigned mode=0;mode<5;mode++){
        uint32_t base=mode==0?0:mode==1?0x500000:0x400000;
        if(mode==2)header[0]=0;
        if(mode==3){header[0]='M';put32(header+60,0xffffffff);}
        if(mode==4){put32(header+60,64);put16(header+88,0x20b);}
        CHECK(!ua_write(p->memory,0x400000,header,sizeof(header)));
        snprintf((char *)a.payload,sizeof(a.payload),"module-handle check=l:00005678:%08x:00000000:0000007b:00000000 module=provider.dll",base);
        diagnostic_log[0]=0;w32_diagnostic_record(t,&a);
        at=(s->trace_ring->lookup_next+TRACE_LOOKUPS-1)%TRACE_LOOKUPS;
        e=&s->trace_ring->lookups[at];
        CHECK(e->r.value[3]==mode);
    }
    for(unsigned guard=0;guard<2;guard++){
        uint32_t protection=guard?W32_PAGE_READONLY|W32_PAGE_GUARD:W32_PAGE_NOACCESS;
        struct ciuki_w32_vm q=request(0x400000,4096,0,protection);CHECK(!w32_vm_protect(p->memory,&q));
        w32_diagnostic_record(t,&a);
        at=(s->trace_ring->lookup_next+TRACE_LOOKUPS-1)%TRACE_LOOKUPS;
        e=&s->trace_ring->lookups[at];CHECK(e->r.value[3]==1);
        q=request(0x400000,4096,0,W32_PAGE_READONLY);CHECK(!w32_vm_protect(p->memory,&q)&&q.old_protect==protection);
    }
    unsigned count=s->trace_count;
    const char *bad[]={"x:1:0:0:0:0","a:1:0:0:0:10","a:1:0:0:0","a:1:0:0:0:0:1","a:100000000:0:0:0:0"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++){
        snprintf((char *)a.payload,sizeof(a.payload),"module-handle check=%s module=provider.dll",bad[i]);
        w32_diagnostic_record(t,&a);CHECK(s->trace_count==count);
    }
    /* Cold committed header must stay cold, including across a page edge;
     * a failed snapshot never partially overwrites the destination. */
    struct ciuki_w32_vm cold=request(0x600000,8192,W32_MEM_RESERVE|W32_MEM_COMMIT,W32_PAGE_READWRITE);
    CHECK(!w32_vm_alloc(p->memory,&cold));
    uint32_t backing=p->memory->backing;uint8_t observed[128];memset(observed,0xa5,sizeof(observed));
    CHECK(ua_user_read_resident(p->memory,observed,0x600000,sizeof(observed))==-EFAULT);
    CHECK(p->memory->backing==backing&&!p->memory->pins);
    for(unsigned i=0;i<sizeof(observed);i++)CHECK(observed[i]==0xa5);
    CHECK(!ua_write(p->memory,0x600000,header,sizeof(header)));
    backing=p->memory->backing;
    CHECK(ua_user_read_resident(p->memory,observed,0x600ff0,sizeof(observed))==-EFAULT);
    CHECK(p->memory->backing==backing);
    for(unsigned i=0;i<sizeof(observed);i++)CHECK(observed[i]==0xa5);
    /* Invoke the actual syscall while diagnostics cannot allocate. The
     * prefix is resident; the complete one-way record needs no pin/copyback. */
    memset(a.payload,0,sizeof(a.payload));
    strcpy((char *)a.payload,"module-handle check=l:00005678:00601000:00000000:0000007b:00000000 module=cold.dll");
    CHECK(!ua_write(p->memory,0x600000,&a,sizeof(a)));
    cold=request(0x600000,4096,0,W32_PAGE_READONLY);CHECK(!w32_vm_protect(p->memory,&cold));
    struct trap_frame tf={.ebx=0x600000,.ecx=sizeof(a),.edx=W32_DIAGNOSTIC};uint32_t op=0,action=0;
    unsigned looked=s->trace_ring->lookup_count;count=s->trace_count;
    alloc_fail=0;CHECK(!w32_dispatch_record(&tf,t,&op,&action));alloc_fail=-1;
    CHECK(op==W32_DIAGNOSTIC&&s->trace_count==count+1&&s->trace_ring->lookup_count==looked+1);
    CHECK(p->memory->backing==backing&&!p->memory->pins);
    e=&s->trace_ring->lookups[(s->trace_ring->lookup_next+TRACE_LOOKUPS-1)%TRACE_LOOKUPS];
    CHECK(e->r.value[3]==1&&!strcmp(e->r.symbol,"cold.dll"));
    /* Resident header + cold remainder: private transport refuses without
     * faulting the second page in, even with a readable user range. */
    CHECK(!ua_write(p->memory,0x600fc0,&a,64));tf.ebx=0x600fc0;
    CHECK(w32_dispatch_record(&tf,t,&op,&action)==-EFAULT&&p->memory->backing==backing);
    tf.ebx=0x601000; /* even the prefix is cold: there must be no pin fallback */
    CHECK(w32_dispatch_record(&tf,t,&op,&action)==-EFAULT&&p->memory->backing==backing);
    CHECK(s->trace_ring->lookup_dropped==2);
    tf.ebx=0x600000;tf.ecx=16;CHECK(w32_dispatch_record(&tf,t,&op,&action)==-EINVAL);
    /* Exercise the independent lookup budget and exact overwrite summary. */
    uint32_t expected_dropped=s->trace_ring->lookup_dropped+s->trace_ring->lookup_count+TRACE_LOOKUPS+3-TRACE_LOOKUPS;
    for(unsigned i=0;i<TRACE_LOOKUPS+3;i++)w32_diagnostic_record(t,&a);
    CHECK(s->trace_ring->lookup_count==TRACE_LOOKUPS&&s->trace_ring->lookup_dropped==expected_dropped);
    diagnostic_log[0]=0;trace_checkpoint(p,s,"test-lookups");
    char summary[64];snprintf(summary,sizeof(summary),"module_records=16 module_dropped=%u",expected_dropped);
    CHECK(strstr(diagnostic_log,summary));
    for(unsigned i=0;i<DEVICE_TAIL+5;i++)w32_protect_file(t,8,W32_F_READ,3,77,0,1,1,0,0);
    CHECK(s->device_dropped[2]==5);
    /* Late completions remain after a full ring and old protect budget. */
    r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="kernel32.dll",.symbol="VirtualProtect"};
    memcpy(trace.payload,&r,sizeof(r));
    for(unsigned i=0;i<CIUKI_W32_TRACE_LIMIT+1;i++)w32_diagnostic_record(t,&trace);
    for(unsigned i=0;i<300;i++)w32_protect_note(t,false,"IsDebuggerPresent","result-0");
    strcpy((char *)a.payload,"module-handle check=l:00005678:00000000:c0000135:0000007b:00000000 module=missing.dll");
    w32_diagnostic_record(t,&a);diagnostic_log[0]=0;trace_checkpoint(p,s,"nonzero-exit");
    CHECK(strstr(diagnostic_log,"file_dropped=5"));
    CHECK(strstr(diagnostic_log,"api=LdrGetDllHandle module=missing.dll name_ptr=00005678 handle=00000000 status=c0000135 error=123"));
    trace_flush(p,s,"end");count=s->trace_count;w32_diagnostic_record(t,&a);CHECK(s->trace_count==count);
    destroy_win32(p);diagnostic_log[0]=0;g_ticks=before;
    puts("PASS gtasd module names, actual results, checked mapped headers, bounded late history");
}
/* fx-gtamenu round 4 (lead decision 2026-12-19): w32_diagnostic_exit runs
 * in PID 1 (process.c close_resources, objects.c w32_process_died) and its
 * dump waits for the UART, so no exit dump may write more than 512 lines,
 * whatever the ring holds. Each case fills everything a dump can print:
 * two laps of the widest records, every hot counter, every device tail
 * entry at its widest and a loader failure with a full read sample. Case 0
 * exits with the window still open (trace_flush "exit"), case 1 after a
 * lease kept the ring, case 2 after a nonzero ExitProcess checkpoint (the
 * program's thread, already capped at 512). The lines are counted from the
 * log and from the shared budget; their wire bytes (one CR added a line)
 * bound PID 1's wait for the UART. */
static void exit_dump_bound(void){
    unsigned widest=0,most=0;
    for(unsigned mode=0;mode<3;mode++){
        struct process *p;struct proc_thread *t=new_win32(&p);CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
        struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
        struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);
        for(unsigned n=0;n<TRACE_HOT;n++){
            r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.symbol="RtlTryEnterCriticalSection"};
            memset(r.module,'m',sizeof(r.module)-1);snprintf(r.module,sizeof(r.module),"%02u",n);r.module[2]='m';
            trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);
        }
        struct w32_diagnostic_state *s=p->w32->diagnostics;CHECK(s->trace_ring->hot_count==TRACE_HOT);
        for(unsigned n=0;n<2*CIUKI_W32_TRACE_LIMIT;n++){
            r=(struct ciuki_w32_trace){.event=n&1?CIUKI_W32_TRACE_LEAVE:CIUKI_W32_TRACE_ENTER,.id=0xffffffffu-n};
            memset(r.module,'m',sizeof(r.module)-1);memset(r.symbol,'f',sizeof(r.symbol)-1);
            for(unsigned v=0;v<22;v++)r.value[v]=0xffffffffu;
            trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);
        }
        /* The BEGIN record is the first entry. */
        CHECK(s->trace_ring->count==CIUKI_W32_TRACE_LIMIT&&s->trace_ring->overwritten==CIUKI_W32_TRACE_LIMIT+1);
        static const uint32_t codes[DEVICE_KINDS]={0x2403eu,0xef002407u,0xffffffffu};
        for(unsigned k=0;k<DEVICE_KINDS;k++){
            for(unsigned n=0;n<DEVICE_TAIL;n++){
                struct device_operation o;memset(&o,0xff,sizeof(o));o.kind=k+1;o.code=codes[k];o.command=W32_F_READ;
                o.ms=g_ticks;s->device_tail[k][n]=o;
            }
            s->device_next[k]=0;s->device_count[k]=DEVICE_TAIL;s->device_dropped[k]=UINT64_MAX/2;
        }
        struct loader_result *reads=&s->trace_ring->reads;
        *reads=(struct loader_result){.tid=0xffffffffu,.start=0xffffffffu,.failure=0xffffffffu,.count=READ_HITS,
                                      .missed=0xffffffffu,.excluded=0xffffffffu};
        for(unsigned n=0;n<READ_HITS;n++)reads->hits[n]=(struct loader_hit){.kind=READ_NAME,.index=0xffffu,.offset=0xffffffffu};
        if(mode==1){
            w32_trace_lease(p->pid);diagnostic_log[0]=0;unsigned unwaited=nowait_lines;
            trace_request(t,&a,&r);
            CHECK(a.status==CIUKI_W32_TRACE_OFF&&s->trace_state==2&&nowait_lines-unwaited==TRACE_LEASE_LINES+1);
        }else if(mode==2){
            r=(struct ciuki_w32_trace){.event=CIUKI_W32_TRACE_ENTER,.module="kernel32.dll",.symbol="ExitProcess"};
            r.value[4]=1;r.value[0]=0xffffffffu;
            /* Not trace_request: its preview would read the fresh ring. */
            uint32_t logged=s->trace_logged;a.status=0;memcpy(a.payload,&r,sizeof(r));
            diagnostic_log[0]=0;w32_diagnostic_record(t,&a);
            CHECK(strstr(diagnostic_log,"reason=nonzero-exit ")&&s->trace_state==1&&s->trace_logged-logged==512);
        }
        uint32_t logged=s->trace_logged;unsigned waited=waiting_lines;
        diagnostic_log[0]=0;w32_diagnostic_exit(p);
        unsigned lines=0,bytes=0,longest=0;
        for(const char *q=diagnostic_log;*q;){
            const char *e=strchr(q,'\n');CHECK(e);unsigned n=(unsigned)(e-q)+1;
            if(!strncmp(q,"[win32] trace pid=",18)){lines++;bytes+=n+1;if(n>longest)longest=n;}
            q=e+1;
        }
        CHECK(lines==s->trace_logged-logged&&lines<=TRACE_EXIT_LINES&&waiting_lines-waited>=lines);
        CHECK(log_count("reason=exit ")==1&&log_count("event=operation ")+log_count("event=optical-file ")==DEVICE_KINDS*DEVICE_TAIL);
        if(mode<2)CHECK(lines==TRACE_EXIT_LINES&&log_count("event=count ")==TRACE_HOT&&log_count("event=loader-batch ")==READ_HITS/8);
        CHECK(longest<=628);
        if(bytes>most)most=bytes;
        if(longest>widest)widest=longest;
        printf("fx-gtamenu round 4 exit dump: case=%u lines=%u wire_bytes=%u longest=%u\n",mode,lines,bytes,longest);
        diagnostic_log[0]=0;w32_diagnostic_exit(p);CHECK(!strstr(diagnostic_log,"event=ring"));
        destroy_win32(p);diagnostic_log[0]=0;
    }
    printf("fx-gtamenu round 4 exit dump bound: lines<=%u longest=%u wire_bytes<=%u\n",TRACE_EXIT_LINES,widest,most);
    puts("PASS fx-gtamenu round 4 exit dump bound: an open window, a lease-kept ring and a nonzero exit each write at most 512 lines at exit");
}
/* fx-gtamenu round 3 (review r2 N1): write the lease dump of a ring whose
 * every line is as long as a trace line gets (the longest module and
 * function names, every value at its widest) to `path`, line by line as
 * the non-waiting sink formats it. bootlog_lease_test.c replays the file
 * through the production boot log; it checks the size, this the shape. */
static void lease_bootlog(const char *path){
    struct process *p;struct proc_thread *t=new_win32(&p);CHECK(!w32_diagnostic_image(p,0,4096));p->w32->secdrv=true;
    struct ciuki_w32_diagnostic a={.header={1,sizeof(a),W32_DIAGNOSTIC,0},.kind=CIUKI_W32_DIAG_TRACE};
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_BEGIN};trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);
    for(unsigned n=0;n<4000;n++){
        r=(struct ciuki_w32_trace){.event=n&1?CIUKI_W32_TRACE_LEAVE:CIUKI_W32_TRACE_ENTER,.id=0xffffffffu-n};
        memset(r.module,'m',sizeof(r.module)-1);memset(r.symbol,'f',sizeof(r.symbol)-1);
        for(unsigned v=0;v<22;v++)r.value[v]=0xffffffffu;
        trace_request(t,&a,&r);CHECK(a.status==CIUKI_W32_TRACE_ON);
    }
    w32_trace_lease(p->pid);
    nowait_copy=fopen(path,"wb");CHECK(nowait_copy);
    diagnostic_log[0]=0;unsigned unwaited=nowait_lines,waited=waiting_lines;
    trace_request(t,&a,&r);
    CHECK(!fclose(nowait_copy));nowait_copy=0;
    CHECK(a.status==CIUKI_W32_TRACE_OFF&&waiting_lines==waited&&strstr(diagnostic_log,"reason=lease "));
    unsigned longest=0,lines=0;
    for(const char *q=diagnostic_log;*q;){const char *e=strchr(q,'\n');CHECK(e);unsigned n=(unsigned)(e-q)+1;if(n>longest)longest=n;q=e+1;lines++;}
    CHECK(lines==nowait_lines-unwaited);
    printf("fx-gtamenu round 3 lease dump file: lines=%u longest=%u\n",lines,longest);
    destroy_win32(p);diagnostic_log[0]=0;
}
int main(int argc,char **argv){
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);g_current=&controller;controller.state=T_RUNNING;proc_init();
    if(argc==2&&!strcmp(argv[1],"gtasd")){gtasd_clock();return 0;}
    if(argc==2&&!strcmp(argv[1],"gtasd-modules")){gtasd_module_lookup();return 0;}
    if(argc==2&&!strcmp(argv[1],"gtantdll-procs")){gtantdll_proc_lookup();return 0;}
    if(argc==2&&!strcmp(argv[1],"gtantdll-reads")){gtantdll_loader_reads();return 0;}
    if(argc==2&&!strcmp(argv[1],"resident-latency")){resident_latency();return 0;}
    if(argc==2&&!strcmp(argv[1],"heap-metadata")){heap_scalar_history();return 0;}
    if(argc==2&&!strcmp(argv[1],"heap-origin")){heap_origin_test();return 0;}
    if(argc==2&&!strcmp(argv[1],"resident-heap")){resident_heap();return 0;}
    if(argc==2&&!strcmp(argv[1],"r28")){r28_control_history();return 0;}
    if(argc==2&&!strcmp(argv[1],"r27")){r27_device_history();return 0;}
    if(argc==2&&!strcmp(argv[1],"r23-saturated")){r23_saturation(0);return 0;}
    if(argc==2&&!strcmp(argv[1],"r23-repeated")){r23_saturation(1);return 0;}
    if(argc==2&&!strcmp(argv[1],"r22-budget")){r22_dump_budget();return 0;}
    if(argc==2&&!strcmp(argv[1],"r22-exit")){r22_diagnostics(0);return 0;}
    if(argc==2&&!strcmp(argv[1],"r22")){r22_diagnostics(1);return 0;}
    if(argc==2&&!strcmp(argv[1],"gtasysinfo")){gtasysinfo_class_records();return 0;}
    if(argc==3&&!strcmp(argv[1],"lease-bootlog")){lease_bootlog(argv[2]);return 0;}
    if(argc==2&&!strcmp(argv[1],"exit-bound")){exit_dump_bound();return 0;}
    if(argc==2){
        if(!strcmp(argv[1],"cd-records"))cd_ioctl_numeric_records();
        else {CHECK(!strcmp(argv[1],"checkpoints"));trace_decision_checkpoints();}
    }else{
        gtantdll_loader_reads();
        heap_scalar_history();heap_origin_test();resident_latency();resident_heap();gtantdll_proc_lookup();gtasd_module_lookup();gtasd_clock();r28_control_history();r27_device_history();r23_saturation(0);r23_saturation(1);r22_dump_budget();r22_diagnostics(1);gtasysinfo_class_records();cd_ioctl_numeric_records();trace_decision_checkpoints();exit_dump_bound();bounded_import_trace();ui_evidence();module_records();winsock_records();wine_records();wine_text_records();d3d_query_records();dinput_records();fault_classes();malformed_and_budgets();io_and_refusals();native_faults();win16_faults();
    }
    printf("diagnostic teardown pages=%u mappings=%u heap=%u\n",pages_used,g_user_mappings,heap_blocks);
    CHECK(!pages_used&&!g_user_mappings&&heap_blocks==1);free(ram);return 0;
}
