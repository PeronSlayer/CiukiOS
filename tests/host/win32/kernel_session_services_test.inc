/* img26 session service startup through production security, records and
 * channels. Only executable bytes, RAM, scheduler and display are fixtures.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct proc_thread *session_service_role(struct process *parent, uint32_t session,
                                               uint32_t role, struct process **out)
{
    CHECK(!proc_prepare(parent,out));
    if (session) CHECK(!security_session_attach(*out,session));
    const char *path=security_role_image(role);
    CHECK(!security_role_prepare(parent,*out,role,path));
    w32_service_delegate(parent,*out,path);
    struct ciuki_file file=fixture_file();
    struct proc_strings *strings=proc_strings_new();
    CHECK(strings && !proc_strings_add(strings,path,(uint32_t)strlen(path)+1,false));
    CHECK(!prepare_image(*out,&file,strings,0));
    proc_strings_free(strings);
    proc_publish(*out,0);
    for (unsigned i=0;i<CIUKI_THREAD_MAX;i++) {
        struct proc_thread *t=proc_thread_slot(i);
        if (t && t->process==*out) return t;
    }
    CHECK(false); return 0;
}
static struct ciuki_w32_service_args session_service_call(struct proc_thread *t,
                                                         uint32_t action, uint32_t service)
{
    struct ciuki_w32_service_args a={.header={1,sizeof(a),W32_SERVICE,0},
        .action=action,.service=service};
    CHECK(!w32_record_validate(&a,sizeof(a),t->process->personality==PROC_WIN32));
    CHECK(!w32_service_call(t,&a));
    return a;
}
static void test_service_records(void)
{
    /* Independently enumerate every published service action. The old gate
     * rejects 10 even though the handler implements it and the ABI lists it. */
    const uint32_t actions[]={W32_SVC_REGISTER,W32_SVC_CONNECT,W32_SVC_ACCEPT,
        W32_SVC_PRIORITY,W32_SVC_FOCUS,W32_SVC_INPUT,W32_SVC_WAIT,
        W32_SVC_NOTIFY,W32_SVC_SESSION,W32_SVC_LISTEN,W32_SVC_RECONNECT,W32_SVC_NATIVE_IDENTITY};
    for (unsigned i=0;i<ARRAY_SIZE(actions);i++) {
        struct ciuki_w32_service_args a={.header={1,sizeof(a),W32_SERVICE,0},
            .action=actions[i],.service=W32_SERVICE_DESKTOP};
        CHECK(!w32_record_validate(&a,sizeof(a),false));
        CHECK(!w32_record_validate(&a,sizeof(a),true));
        a.result=1; CHECK(w32_record_validate(&a,sizeof(a),false)==-EINVAL);
        a.result=0; a.error=5; CHECK(w32_record_validate(&a,sizeof(a),false)==-EINVAL);
    }
    const uint32_t invalid[]={0,W32_SVC_NATIVE_IDENTITY+1,UINT32_MAX};
    for (unsigned i=0;i<ARRAY_SIZE(invalid);i++) {
        struct ciuki_w32_service_args a={.header={1,sizeof(a),W32_SERVICE,0},.action=invalid[i]};
        CHECK(w32_record_validate(&a,sizeof(a),false)==-EINVAL);
        CHECK(w32_record_validate(&a,sizeof(a),true)==-EINVAL);
    }
    puts("W32 service records: all twelve actions admitted; unknown and output fields refused PASS");
}
static struct proc_thread *reconnect_publisher;
static unsigned reconnect_sleeps;
static void reconnect_publication(uint64_t deadline)
{
    CHECK(deadline==UINT64_MAX);
    reconnect_sleeps++; g_ticks+=1000;
    struct ciuki_w32_service_args a=session_service_call(reconnect_publisher,W32_SVC_REGISTER,1);
    CHECK(!a.error && a.result);
}
static void session_services_case(bool administrator)
{
    if (administrator) proc_init();
    struct process *logon,*owner,*server;
    session_service_role(proc_supervisor(),0,CIUKI_SECURITY_ROLE_LOGON,&logon);
    struct ciuki_credential credential={.version=1,.size=64,.uid=1000,.primary_gid=545,
        .group_count=2,.groups={544,545},.flags=CIUKI_CRED_INTERACTIVE};
    if (!administrator) { credential.group_count=1;credential.groups[0]=545;credential.groups[1]=0; }
    struct ciuki_security_profile profile={.version=1,.size=112,.uid=1000};
    uint32_t session;
    CHECK(!session_reserve(&credential,&profile,&session));
    /* Same order as BOOT1.LOG:431-433. supervisor_desktop_pid is already
     * role-aware in production; the missing display activation denies IPC. */
    struct proc_thread *st=session_service_role(logon,session,CIUKI_SECURITY_ROLE_W32SRV,&server);
    struct proc_thread *dt=session_service_role(logon,session,CIUKI_SECURITY_ROLE_DESKTOP,&owner);
    CHECK(security_roles_active() && security_same(owner,server));
    fake_desktop_pid=owner->pid; registry_grant=false;
    CHECK(!grants_display_owner(owner));
    CHECK(!service_pid[0] && !service_pid[1]);
    uint64_t start=g_ticks;
    struct ciuki_w32_service_args a=session_service_call(dt,W32_SVC_CONNECT,2);
    CHECK(!a.error && a.result && g_ticks==start);
    fake_desktop_pid=0; /* session-role paths must not fall back to this hint */
    uint32_t console_fd=a.endpoint;
    a=session_service_call(st,W32_SVC_ACCEPT,2);
    CHECK(!a.error && a.result && a.pid==owner->pid);
    CHECK(!owner->fds[console_fd].object->inheritable && !server->fds[a.endpoint].object->inheritable);
    a=session_service_call(dt,W32_SVC_CONNECT,2);
    CHECK(!a.error && a.result && a.endpoint==console_fd);

    a=session_service_call(dt,W32_SVC_REGISTER,1); CHECK(!a.error && a.result);
    a=session_service_call(st,W32_SVC_REGISTER,2); CHECK(!a.error && a.result);
    a=session_service_call(dt,W32_SVC_LISTEN,1); CHECK(!a.error && a.result);
    struct desktop_description *listener=desktop_fd(owner,(int32_t)a.endpoint);
    CHECK(listener && !channel_listen_poll_events(owner,listener));
    a=session_service_call(st,W32_SVC_LISTEN,2); CHECK(!a.error && a.result);
    struct desktop_description *server_listener=desktop_fd(server,(int32_t)a.endpoint);
    CHECK(server_listener && !channel_listen_poll_events(server,server_listener));

    struct process *control,*random,*client,*foreign;
    struct proc_thread *ct=make_process(owner,&control),*rt=make_process(owner,&random);
    w32_service_delegate(owner,control,"/Programs/control");
    w32_service_delegate(owner,random,"/User/control");
    CHECK(control->w32 && !random->w32 && !security_role(control));
    a=session_service_call(ct,W32_SVC_CONNECT,2); CHECK(!a.error && a.result);
    a=session_service_call(ct,W32_SVC_CONNECT,1); CHECK(a.error==5 && !a.result);
    a=session_service_call(rt,W32_SVC_CONNECT,2); CHECK(a.error==5 && !a.result);
    a=session_service_call(dt,W32_SVC_CONNECT,1); CHECK(a.error==5 && !a.result);
    /* A copied marker is not authority, even with identical credentials. */
    CHECK(!w32_process_init(random)); random->w32->service=W32_SERVICE_DESKTOP;
    a=session_service_call(rt,W32_SVC_CONNECT,2); CHECK(a.error==5 && !a.result);
    a=session_service_call(rt,W32_SVC_REGISTER,1); CHECK(a.error==5 && !a.result);
    a=session_service_call(rt,W32_SVC_LISTEN,1); CHECK(a.error==5 && !a.result);

    struct process *console,*files,*impostor,*descendant;
    make_process(owner,&console);
    struct proc_thread *files_thread=make_process(console,&files),*impostor_thread=make_process(console,&impostor);
    w32_service_delegate(console,files,"/Programs/files");
    w32_service_delegate(console,impostor,"/User/files");
    CHECK(files->w32 && !security_role(files) && !impostor->w32);
    a=session_service_call(files_thread,W32_SVC_CONNECT,2);CHECK(!a.error && a.result);
    uint32_t files_endpoint=a.endpoint;
    a=session_service_call(files_thread,W32_SVC_CONNECT,2);CHECK(!a.error && a.endpoint==files_endpoint);
    a=session_service_call(files_thread,W32_SVC_CONNECT,1);CHECK(a.error==5 && !a.result);
    a=session_service_call(files_thread,W32_SVC_REGISTER,2);CHECK(a.error==5 && !a.result);
    a=session_service_call(files_thread,W32_SVC_LISTEN,2);CHECK(a.error==5 && !a.result);
    a=session_service_call(impostor_thread,W32_SVC_CONNECT,2);CHECK(a.error==5 && !a.result);
    struct proc_thread *descendant_thread=make_process(files,&descendant);
    a=session_service_call(descendant_thread,W32_SVC_CONNECT,2);CHECK(a.error==5 && !a.result);

    struct proc_thread *wt=object_process(owner,&client);
    CHECK(channel_listen_poll_events(owner,listener)==POLLIN);
    CHECK(channel_listen_poll_events(server,server_listener)==POLLIN);
    a=(struct ciuki_w32_service_args){.header={1,sizeof(a),W32_SERVICE,0},
        .action=W32_SVC_WAIT,.service=2,.pid=W32_INFINITE};
    CHECK(!w32_record_validate(&a,sizeof(a),false));
    CHECK(!w32_service_call(st,&a) && !a.error && a.result && g_ticks==start);
    CHECK(!w32_service_desktop_client(owner,client->pid));
    a=session_service_call(dt,W32_SVC_ACCEPT,1); CHECK(!a.error && a.result && a.pid==client->pid);
    CHECK(w32_service_desktop_client(owner,client->pid));
    CHECK(!channel_listen_poll_events(owner,listener));
    a=session_service_call(wt,W32_SVC_CONNECT,1); CHECK(!a.error && a.result);
    a=session_service_call(wt,W32_SVC_CONNECT,2); CHECK(!a.error && a.result);
    CHECK(!w32_service_desktop_client(random,client->pid));
    /* Native reconnect waits on publication, then returns the authenticated
     * session desktop. A copied role marker cannot redirect discovery. */
    owner->w32->desktop_ready=false;
    reconnect_publisher=dt; reconnect_sleeps=0; on_kwait=reconnect_publication;
    a=(struct ciuki_w32_service_args){.header={1,sizeof(a),W32_SERVICE,0},
        .action=W32_SVC_RECONNECT,.service=1,.pid=W32_INFINITE};
    CHECK(!w32_record_validate(&a,sizeof(a),false));
    CHECK(!w32_service_call(rt,&a) && !a.error && a.result && reconnect_sleeps==1);
    on_kwait=0; start=g_ticks;
    int native_fd=(int)a.endpoint;
    CHECK(channel_listen_poll_events(owner,listener)==POLLIN);
    a=session_service_call(dt,W32_SVC_ACCEPT,1);
    CHECK(!a.error && a.result && a.pid==random->pid);
    CHECK(channel_peer_pid(random,native_fd)==owner->pid);
    CHECK(!random->fds[native_fd].object->inheritable);
    CHECK(!impostor->w32);
    a=session_service_call(impostor_thread,W32_SVC_RECONNECT,1);
    CHECK(!a.error && a.result && impostor->w32 && !impostor->w32->service);
    a=session_service_call(dt,W32_SVC_ACCEPT,1); CHECK(!a.error && a.result && a.pid==impostor->pid);
    a=session_service_call(wt,W32_SVC_SESSION,2);
    CHECK(!a.error && (a.result&CIUKI_SYSTEM_SHELL_PENDING) && a.pid==owner->pid);
    a=session_service_call(wt,W32_SVC_SESSION,2); CHECK(!a.error && !a.result);
    a=session_service_call(rt,W32_SVC_RECONNECT,2); CHECK(a.error==87 && !a.result);

    struct ciuki_w32_service_args focus={.action=W32_SVC_FOCUS,.service=1,.pid=client->pid,.endpoint=wt->tid};
    CHECK(!w32_service_call(dt,&focus) && !focus.error && focus.result && wt->task->focused);
    unsigned delivered=fixture_inputs;
    focus=(struct ciuki_w32_service_args){.action=W32_SVC_INPUT,.service=1,.pid=client->pid,.endpoint=wt->tid};
    CHECK(!w32_service_call(dt,&focus) && !focus.error && focus.result && fixture_inputs==delivered+1);
    task_focus(NULL);
    struct proc_thread *ft=object_process(proc_supervisor(),&foreign);
    a=session_service_call(ft,W32_SVC_CONNECT,1); CHECK(a.error==1062 && !a.result);
    a=session_service_call(ft,W32_SVC_CONNECT,2); CHECK(a.error==1062 && !a.result);
    a=session_service_call(ft,W32_SVC_RECONNECT,1); CHECK(a.error==1460 && !a.result);
    CHECK(!w32_service_desktop_client(owner,foreign->pid));

    /* Both legacy and call-101 connect namespaces resolve session roles.
     * Call-101 ACCEPT attests the desktop without a display grant. */
    struct ciuki_security_link in={.version=1,.size=64,.service=CIUKI_SECURITY_SERVICE_W32SRV},out;
    uint32_t result=0;
    CHECK(!channel_security_link(owner,CIUKI_SECURITY_SERVICE_CONNECT,&in,&out,&result));
    CHECK(out.peer_pid==server->pid && out.peer_role==CIUKI_SECURITY_ROLE_W32SRV);
    CHECK(!channel_security_link(server,CIUKI_SECURITY_SERVICE_ACCEPT,&in,&out,&result));
    CHECK(out.peer_pid==owner->pid && out.peer_role==CIUKI_SECURITY_ROLE_DESKTOP && out.session_id==session);
    CHECK(channel_security_link(foreign,CIUKI_SECURITY_SERVICE_CONNECT,&in,&out,&result)==-EACCES);
    CHECK(g_ticks==start); /* no timeout/backoff or event wait on startup */
    owner->subject->live=false;
    a=session_service_call(dt,W32_SVC_CONNECT,2); CHECK(a.error==5 && !a.result);
    a=session_service_call(ct,W32_SVC_CONNECT,2); CHECK(a.error==5 && !a.result);
    a=session_service_call(files_thread,W32_SVC_CONNECT,2);CHECK(a.error==5 && !a.result);
    CHECK(!w32_service_desktop_client(owner,client->pid));
    owner->subject->live=true;
    g_current=&controller;
    proc_discard(foreign); proc_discard(client); proc_discard(control); proc_discard(random);
    proc_discard(descendant);proc_discard(files);proc_discard(impostor);proc_discard(console);
    uint32_t state;
    CHECK(!security_session_end(session,true,&state));
    proc_discard(server); proc_discard(owner);
    CHECK(!security_session_end(session,false,&state) && state==CIUKI_SECURITY_SESSION_DEAD);
    proc_discard(logon);
    registry_grant=true;
    CHECK(!links && !w32_accounts.endpoints);
    puts("fx-t26 W32 session services: first connect before display, LISTEN/ACCEPT readiness, immediate server WAIT, PE attach, Control Panel, call-101 attestation, focus/input, foreign/revoked denial and cleanup PASS");
}
static void test_session_services(void)
{
    session_services_case(true);
    session_services_case(false);
    puts("fx-filesops Files IPC: console-launched administrator and standard user, fixed image only, no server/desktop authority or inheritance PASS");
}
