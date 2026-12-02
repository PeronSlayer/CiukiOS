/* Native CreateProcess + authenticated desktop ACCEPT. The optional desktop
 * fixture consumes these very channel messages with production desk_receive.
 * SPDX-License-Identifier: MIT */
static struct process *stock_child;
static uint32_t stock_client_buffer,stock_server_buffer;
static int stock_server_fd;
int stock_kernel_message(int from_child,struct ciuki_message *m)
{
    struct process *from=from_child?stock_child:wk_desktop,*to=from_child?wk_desktop:stock_child;
    int send_fd=from_child?3:stock_server_fd,recv_fd=from_child?stock_server_fd:3;
    uint32_t src=from_child?stock_client_buffer:stock_server_buffer,dst=from_child?stock_server_buffer:stock_client_buffer;
    struct proc_thread *sender=NULL,*receiver=NULL;
    for(unsigned i=0;i<CIUKI_THREAD_MAX;i++) {
        struct proc_thread *t=proc_thread_slot(i);
        if(t&&t->process==from&&!sender)sender=t;
        if(t&&t->process==to&&!receiver)receiver=t;
    }
    CHECK(sender&&receiver);
    unsigned state;struct task *saved=wk_enter(sender,&state);
    CHECK(!ua_write(from->memory,src,m,sizeof(*m)));
    int e=channel_send(from,send_fd,src,DONTWAIT);wk_leave(sender,saved,state);if(e)return e;
    saved=wk_enter(receiver,&state);
    CHECK(channel_recv(to,recv_fd,dst,DONTWAIT)==1);
    CHECK(!ua_read(to->memory,m,dst,sizeof(*m)));wk_leave(receiver,saved,state);return 0;
}
int stock_kernel_info(int fd,struct ciuki_surface_info *info)
{ return surface_info(wk_desktop,fd,info); }
int stock_kernel_surface(void)
{ return surface_create(stock_child,100,80,CIUKI_SURFACE_XRGB8888); }
void stock_kernel_close(int server,int fd)
{ CHECK(!desktop_close(server?wk_desktop:stock_child,fd)); }
extern void stockapps_desktop_handshake(uint32_t pid,int fd,const struct ciuki_w32_native_identity *) __attribute__((weak));
static void test_stock_native_desktop(void)
{
    wk_setup();
    const struct ciuki_file_ops ops={.open=loader_open};proc_set_file_ops(&ops);
    struct ciuki_mmap_args map=map_args(PAGE_SIZE,PROT_READ|PROT_WRITE);
    struct ciuki_w32_vm scratch={.bytes=PAGE_SIZE,.flags=W32_MEM_RESERVE|W32_MEM_COMMIT,.protect=W32_PAGE_READWRITE};
    CHECK(!w32_vm_alloc(wk_a->memory,&scratch));uint32_t address=scratch.address;CHECK(address);
    const char image[]="/Programs/wordpad",line[]="\"/Programs/wordpad\" \"C:\\Games\\readme.rtf\"",env[]="A=B\0";
    CHECK(!ua_write(wk_a->memory,(uint32_t)address,image,sizeof(image)));
    CHECK(!ua_write(wk_a->memory,(uint32_t)address+256,line,sizeof(line)));
    CHECK(!ua_write(wk_a->memory,(uint32_t)address+512,env,sizeof(env)));
    struct ciuki_w32_spawn_args a={.image=(uint32_t)address,.command=(uint32_t)address+256,
        .environment=(uint32_t)address+512,.environment_bytes=sizeof(env),.handle_flags=W32_SPAWN_EXPLICIT_IMAGE};
    unsigned state;struct task *saved=wk_enter(wk_at,&state);
    CHECK(!w32_process_call(wk_at,&a)&&!a.error);wk_leave(wk_at,saved,state);stock_child=proc_find(a.pid);
    CHECK(stock_child && stock_child->personality==PROC_NATIVE);
    CHECK(desktop_fd(stock_child,3) && desktop_fd(stock_child,3)->kind==DESKTOP_CHANNEL);
    CHECK(stock_child->w32->endpoint[0]==4);
    struct ciuki_w32_service_args accepted=wk_service(wk_dt,W32_SVC_ACCEPT,W32_SERVICE_DESKTOP,0,0);
    CHECK(!accepted.error&&accepted.result&&accepted.pid==a.pid);stock_server_fd=(int)accepted.endpoint;
    CHECK(w32_service_desktop_client(wk_desktop,a.pid));
    stock_client_buffer=(uint32_t)ua_mmap(stock_child->memory,&map);
    stock_server_buffer=(uint32_t)ua_mmap(wk_desktop->memory,&map);
    CHECK((int32_t)stock_client_buffer>0&&(int32_t)stock_server_buffer>0);
    struct ciuki_w32_service_args query=wk_service(wk_dt,W32_SVC_NATIVE_IDENTITY,W32_SERVICE_DESKTOP,a.pid,stock_server_buffer);
    CHECK(!query.error&&query.result);
    struct ciuki_w32_native_identity identity;
    CHECK(!ua_read(wk_desktop->memory,&identity,stock_server_buffer,sizeof(identity)));
    CHECK(identity.pid==a.pid&&identity.endpoint==(uint32_t)stock_server_fd&&!strcmp(identity.path,image));
    CHECK(wk_service(wk_at,W32_SVC_NATIVE_IDENTITY,W32_SERVICE_DESKTOP,a.pid,address).error==5);
    if(stockapps_desktop_handshake)stockapps_desktop_handshake(a.pid,stock_server_fd,&identity);
    else {
        struct ciuki_message m={.length=4,.data={1,1,0,0}};
        CHECK(!stock_kernel_message(1,&m)&&m.sender_pid==a.pid);
        m=(struct ciuki_message){.length=4,.data={1,2,0,0}};
        CHECK(!stock_kernel_message(0,&m)&&m.sender_pid==wk_desktop->pid);
    }
    CHECK(!w32_handle_close(wk_a,a.process_handle)&&!w32_handle_close(wk_a,a.thread_handle));
    proc_discard(stock_child);stock_child=NULL;
    CHECK(!w32_service_desktop_client(wk_desktop,a.pid));
    /* The desktop owns an accepted peer until it observes HUP and closes. */
    CHECK(!desktop_close(wk_desktop,stock_server_fd));
    /* DEFRAG's Files child must retain the existing fixed-path registry
     * client permission. Its unaccepted desktop peer is reclaimed on abort. */
    const char files[]="/Programs/files",files_line[]="\"/Programs/files\" --disk-tool=defrag:D";
    CHECK(!ua_write(wk_a->memory,address,files,sizeof(files)));
    CHECK(!ua_write(wk_a->memory,address+256,files_line,sizeof(files_line)));
    a=(struct ciuki_w32_spawn_args){.image=address,.command=address+256,
        .environment=address+512,.environment_bytes=sizeof(env),.handle_flags=W32_SPAWN_EXPLICIT_IMAGE};
    uint32_t endpoints=w32_accounts.endpoints;
    saved=wk_enter(wk_at,&state);CHECK(!w32_process_call(wk_at,&a)&&!a.error);wk_leave(wk_at,saved,state);
    stock_child=proc_find(a.pid);CHECK(stock_child&&stock_child->w32->service==NATIVE_FILES_REGISTRY);
    CHECK(stock_child->w32->endpoint[0]==4 && w32_accounts.endpoints==endpoints+1);
    CHECK(!w32_handle_close(wk_a,a.process_handle)&&!w32_handle_close(wk_a,a.thread_handle));
    proc_discard(stock_child);stock_child=NULL;CHECK(w32_accounts.endpoints==endpoints);
    const char *images[]={"/Programs/control","/Programs/files","/Programs/tasks","/Programs/mixer","/Programs/sysmon","/tmp/control"};
    for(unsigned k=0;k<sizeof(images)/sizeof(*images);k++) {
        char command[100];snprintf(command,sizeof(command),"\"%s\"",images[k]);
        CHECK(!ua_write(wk_a->memory,address,images[k],strlen(images[k])+1));
        CHECK(!ua_write(wk_a->memory,address+256,command,strlen(command)+1));
        a=(struct ciuki_w32_spawn_args){.image=address,.command=address+256,.environment=address+512,
            .environment_bytes=sizeof(env),.handle_flags=W32_SPAWN_EXPLICIT_IMAGE};
        saved=wk_enter(wk_at,&state);CHECK(!w32_process_call(wk_at,&a)&&!a.error);wk_leave(wk_at,saved,state);
        stock_child=proc_find(a.pid);CHECK(stock_child);
        CHECK(wk_service(wk_dt,W32_SVC_NATIVE_IDENTITY,W32_SERVICE_DESKTOP,a.pid,stock_server_buffer).error==5);
        accepted=wk_service(wk_dt,W32_SVC_ACCEPT,W32_SERVICE_DESKTOP,0,0);
        CHECK(!accepted.error&&accepted.result&&accepted.pid==a.pid);stock_server_fd=(int)accepted.endpoint;
        query=wk_service(wk_dt,W32_SVC_NATIVE_IDENTITY,W32_SERVICE_DESKTOP,a.pid,stock_server_buffer);
        CHECK(!query.error&&query.result);
        CHECK(!ua_read(wk_desktop->memory,&identity,stock_server_buffer,sizeof(identity)));
        CHECK(identity.pid==a.pid&&identity.endpoint==(uint32_t)stock_server_fd&&!strcmp(identity.path,images[k]));
        stock_client_buffer=(uint32_t)ua_mmap(stock_child->memory,&map);CHECK((int32_t)stock_client_buffer>0);
        if(stockapps_desktop_handshake)stockapps_desktop_handshake(a.pid,stock_server_fd,&identity);
        CHECK(!w32_handle_close(wk_a,a.process_handle)&&!w32_handle_close(wk_a,a.thread_handle));
        proc_discard(stock_child);stock_child=NULL;
        CHECK(wk_service(wk_dt,W32_SVC_NATIVE_IDENTITY,W32_SERVICE_DESKTOP,a.pid,stock_server_buffer).error==5);
        CHECK(!desktop_close(wk_desktop,stock_server_fd));
    }
    wk_teardown();
    puts("PASS fx-u13stockapps native desktop: CreateProcess fd 3, authenticated ACCEPT, channel round trip and exit cleanup");
}
