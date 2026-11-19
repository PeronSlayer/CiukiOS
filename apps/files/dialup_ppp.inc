/* SPDX-License-Identifier: MIT
 * Owned asynchronous modem/PPP relay. The protocol runs in the native kernel
 * tcpip_thread; this worker only moves bounded serial octets and reports state. */
struct dp_ops {
    int (*open)(void *,unsigned);
    int (*control)(void *,int,uint32_t,void *,size_t);
    ssize_t (*read)(void *,int,void *,size_t);
    ssize_t (*write)(void *,int,const void *,size_t);
    void (*close)(void *,int);
    uint64_t (*now)(void *);
    void (*sleep)(void *,unsigned);
    void *context;
    /* fx-net-scope: syscall 90 Dial-Up operations for the Microsoft VPN
     * Adapter (tunnel slot); NULL where no tunnel exists. */
    int (*tunnel)(void *,unsigned,struct ciuki_dialup *);
};
struct dp_call {
    struct du_job job;
    struct du_ui *ui;
    struct dp_ops ops;
    struct fn_connection connection;
    pthread_mutex_t lock;
    struct ciuki_ppp_status status;
    int stop,error;
    char progress[128];
};
static void dp_wipe(void *data,size_t n) { volatile unsigned char *p=data;while(n--) *p++=0; }
static int dp_stopping(struct dp_call *c) { return __atomic_load_n(&c->stop,__ATOMIC_ACQUIRE); }
static void dp_progress(struct dp_call *c,const char *text,int error,const struct ciuki_ppp_status *status)
{
    char shown[128];if(text)snprintf(shown,sizeof(shown),"%s",text);
    pthread_mutex_lock(&c->lock);
    int changed=(text && strcmp(c->progress,shown)) || c->error!=error || (status && memcmp(&c->status,status,sizeof(*status)));
    if(changed) { if(text)snprintf(c->progress,sizeof(c->progress),"%s",shown);c->error=error;if(status)c->status=*status; }
    pthread_mutex_unlock(&c->lock);if(changed)du_wake(c->ui);
}
static int dp_wait(struct dp_call *c,unsigned ms)
{
    for(unsigned n=0;n<ms;n+=10) { if(dp_stopping(c))return -ECANCELED;c->ops.sleep(c->ops.context,ms-n<10?ms-n:10); }return 0;
}
static int dp_write_all(struct dp_call *c,int fd,const void *data,size_t bytes,uint64_t until)
{
    const unsigned char *p=data;size_t sent=0;
    while(sent<bytes) {
        if(dp_stopping(c))return -ECANCELED;uint64_t now=c->ops.now(c->ops.context);if(now==UINT64_MAX)return -EIO;if(now>=until)return -ETIMEDOUT;
        ssize_t n=c->ops.write(c->ops.context,fd,p+sent,bytes-sent);
        if(n>0 && (size_t)n<=bytes-sent)sent+=(size_t)n;
        else if(n<0 && (errno==EAGAIN || errno==EINTR))c->ops.sleep(c->ops.context,10);
        else return -(n<0?errno:EIO);
    }return 0;
}
static int dp_command(struct dp_call *c,int fd,const char *command,int carrier,unsigned wait)
{
    uint64_t now=c->ops.now(c->ops.context);if(now==UINT64_MAX)return -EIO;uint64_t until=now+wait;
    int error=dp_write_all(c,fd,command,strlen(command),until);if(error)return error;
    char line[128];size_t used=0;
    for(;;) {
        if(dp_stopping(c))return -ECANCELED;now=c->ops.now(c->ops.context);if(now==UINT64_MAX)return -EIO;if(now>=until)return -ETIMEDOUT;
        unsigned char ch;ssize_t n=c->ops.read(c->ops.context,fd,&ch,1);
        if(n<0 && (errno==EAGAIN || errno==EINTR)) { c->ops.sleep(c->ops.context,10);continue; }
        if(n!=1)return -(n<0?errno:EIO);
        if(ch=='\r' || ch=='\n') {
            if(!used)continue;line[used]=0;used=0;
            if(carrier && (!strcmp(line,"CONNECT") || !strncmp(line,"CONNECT ",8)))return 0;
            if(!carrier && !strcmp(line,"OK"))return 0;
            if(!strcmp(line,"BUSY"))return -EBUSY;
            if(!strcmp(line,"NO DIALTONE") || !strcmp(line,"NO DIAL TONE"))return -ENETDOWN;
            if(!strcmp(line,"NO CARRIER") || !strcmp(line,"NO ANSWER"))return -ECONNREFUSED;
            if(!strcmp(line,"ERROR"))return -EIO;
        } else if(ch>=32 && ch<127) { if(used+1>=sizeof(line))return -EOVERFLOW;line[used++]=(char)ch; }
    }
}
/* Microsoft VPN Adapter: the kernel PPTP client does the work; this worker
 * starts it, mirrors its state into the folder's status and disconnects. */
static void dp_tunnel(struct dp_call *c)
{
    struct dp_ops *o=&c->ops;int error=0,sent_stop=0,was_up=0;
    struct ciuki_dialup r={.version=CIUKI_DUN_VERSION,.size=sizeof(r),.flags=CIUKI_DUN_VPN};
    dp_progress(c,_("Connecting to the VPN server..."),0,NULL);
    if(!o->tunnel)error=-ENOSYS;
    if(!error)error=o->tunnel(o->context,CIUKI_DUN_GET,&r);
    if(!error) {
        uint32_t generation=r.generation;const struct fn_connection *n=&c->connection;
        unsigned auth=n->authentication;
        r=(struct ciuki_dialup){.version=CIUKI_DUN_VERSION,.size=sizeof(r),.generation=generation,.flags=CIUKI_DUN_VPN|
            (n->ppp_flags&CIUKI_PPP_DEFAULT_ROUTE?CIUKI_DUN_DEFAULT_ROUTE:0u)|(auth && !(auth&CIUKI_PPP_AUTH_PAP)?CIUKI_DUN_ENCRYPTED_PASSWORD:0u)|
            (n->ppp_flags&FN_PPP_ENCRYPT?CIUKI_DUN_ENCRYPT_DATA:0u)|(n->ppp_flags&FN_PPP_COMPRESS?CIUKI_DUN_COMPRESS:0u)};
        snprintf(r.phone,sizeof(r.phone),"%s",n->phone);
        if(n->domain[0])snprintf(r.user,sizeof(r.user),"%s\\%s",n->domain,n->username);else snprintf(r.user,sizeof(r.user),"%s",n->username);
        snprintf(r.password,sizeof(r.password),"%s",n->password);
        error=o->tunnel(o->context,CIUKI_DUN_CONNECT,&r);
        dp_wipe(r.password,sizeof(r.password));dp_wipe(c->connection.password,sizeof(c->connection.password));
    }
    while(!error) {
        if(dp_stopping(c) && !sent_stop) {
            struct ciuki_dialup d=r;error=o->tunnel(o->context,CIUKI_DUN_DISCONNECT,&d);if(error)break;r=d;sent_stop=1;dp_progress(c,_("Disconnecting..."),0,NULL);
        }
        struct ciuki_dialup g={.version=CIUKI_DUN_VERSION,.size=sizeof(g),.flags=CIUKI_DUN_VPN};
        error=o->tunnel(o->context,CIUKI_DUN_GET,&g);if(error)break;
        if(g.generation!=r.generation) { error=-ECONNRESET;break; }
        r=g;
        struct ciuki_ppp_status s={.version=CIUKI_PPP_VERSION,.size=sizeof(s),.state=g.state==CIUKI_DUN_CONNECTED?CIUKI_PPP_CONNECTED:g.state==CIUKI_DUN_FAILED?CIUKI_PPP_FAILED:g.state==CIUKI_DUN_OFFLINE?CIUKI_PPP_IDLE:CIUKI_PPP_CONNECTING,
            .error=g.error,.address=g.address,.peer=g.peer,.dns={g.dns[0],g.dns[1]},.received=g.received,.transmitted=g.transmitted};
        if(g.state==CIUKI_DUN_FAILED) { error=g.error?g.error:-EIO;break; }
        if(g.state==CIUKI_DUN_OFFLINE) { if(!sent_stop && !was_up)error=-ECONNRESET;break; }
        was_up|=g.state==CIUKI_DUN_CONNECTED;
        dp_progress(c,sent_stop?_("Disconnecting..."):g.state==CIUKI_DUN_CONNECTED?_("Connected"):g.state==CIUKI_DUN_NEGOTIATING?_("Verifying the user name and password..."):_("Connecting to the VPN server..."),0,&s);
        o->sleep(o->context,100);
    }
    dp_wipe(&r,sizeof(r));
    char message[128];if(error && error!=-ECANCELED)snprintf(message,sizeof(message),_("Connection failed: %s"),ciuki_strerror(-error));else snprintf(message,sizeof(message),_("Disconnected"));
    dp_progress(c,message,error==-ECANCELED?0:error,NULL);
}
static void dp_worker(void *v)
{
    struct dp_call *c=v;struct dp_ops *o=&c->ops;int fd=-1,error=0,started=0,stopping=0;uint64_t stop_at=0;
    if(c->connection.port==FN_VPN_PORT) { dp_tunnel(c);return; }
    struct ciuki_ppp_config config={.version=CIUKI_PPP_VERSION,.size=sizeof(config),.flags=(c->connection.ppp_flags&7u)|(c->connection.ppp_flags&FN_PPP_COMPRESS?CIUKI_PPP_COMPRESS:0u),.authentication=c->connection.authentication,.address=c->connection.address,.dns={c->connection.dns[0],c->connection.dns[1]}};
    if(c->connection.domain[0])snprintf(config.username,sizeof(config.username),"%s\\%s",c->connection.domain,c->connection.username);else snprintf(config.username,sizeof(config.username),"%s",c->connection.username);
    snprintf(config.password,sizeof(config.password),"%s",c->connection.password);
    dp_progress(c,_("Opening the modem..."),0,NULL);fd=(o->open)(o->context,c->connection.port);if(fd<0) { error=-errno;goto done; }
    struct ciuki_com_line line={.version=CIUKI_COM_VERSION,.size=sizeof(line),.baud=c->connection.baud,.data_bits=8,.stop_bits=1,.parity=CIUKI_COM_PARITY_NONE,.rx_trigger=1};
    struct ciuki_com_modem modem={.version=CIUKI_COM_VERSION,.size=sizeof(modem)};
    if(o->control(o->context,fd,COM_SET_LINE,&line,sizeof(line)) || o->control(o->context,fd,COM_SET_MODEM,&modem,sizeof(modem))) { error=-errno;goto done; }
    if((error=dp_wait(c,150)))goto done;modem.outputs=CIUKI_COM_DTR|CIUKI_COM_RTS|(c->connection.outputs&CIUKI_COM_RTS_CTS);
    if(o->control(o->context,fd,COM_SET_MODEM,&modem,sizeof(modem))) { error=-errno;goto done; }
    dp_progress(c,_("Initializing the modem..."),0,NULL);
    if((error=dp_command(c,fd,"ATZ\r",0,5000)) || (error=dp_command(c,fd,"ATE0V1&C1&D2\r",0,5000)))goto done;  /* l10n-ignore */
    char dial[40];snprintf(dial,sizeof(dial),"ATDT%s\r",c->connection.phone);dp_progress(c,_("Dialing..."),0,NULL);if((error=dp_command(c,fd,dial,1,90000)))goto done;
    dp_progress(c,_("Verifying the user name and password..."),0,NULL);
    if(o->control(o->context,fd,COM_PPP_START,&config,sizeof(config))) { error=-errno;goto done; }started=1;
    dp_wipe(config.password,sizeof(config.password));dp_wipe(c->connection.password,sizeof(c->connection.password));
    unsigned char pending[CIUKI_PPP_CHUNK];size_t bytes=0,sent=0;
    struct ciuki_ppp_data packet;struct ciuki_ppp_status status;
    for(;;) {
        uint64_t now=o->now(o->context);if(now==UINT64_MAX) { error=-EIO;break; }
        if(dp_stopping(c) && !stopping) {
            status=(struct ciuki_ppp_status){.version=CIUKI_PPP_VERSION,.size=sizeof(status),.token=config.token};
            if(o->control(o->context,fd,COM_PPP_STOP,&status,sizeof(status))) { error=-errno;break; }stopping=1;stop_at=now;dp_progress(c,_("Disconnecting..."),0,&status);
        }
        if(stopping && now-stop_at>=3000)break;
        status=(struct ciuki_ppp_status){.version=CIUKI_PPP_VERSION,.size=sizeof(status),.token=config.token};
        if(o->control(o->context,fd,COM_PPP_STATUS,&status,sizeof(status))) { error=-errno;break; }
        if(status.state==CIUKI_PPP_FAILED) { error=status.error?status.error:-EIO;dp_progress(c,NULL,0,&status);break; }
        if(status.state==CIUKI_PPP_IDLE) { if(!stopping)error=-ECONNRESET;break; }
        dp_progress(c,stopping?_("Disconnecting..."):status.state==CIUKI_PPP_CONNECTED?_("Connected"):status.phase>=9?_("Logging on to the network..."):_("Verifying the user name and password..."),0,&status);
        packet=(struct ciuki_ppp_data){.version=CIUKI_PPP_VERSION,.size=sizeof(packet),.token=config.token};
        ssize_t n=o->read(o->context,fd,packet.data,sizeof(packet.data));
        if(n>0 && (size_t)n<=sizeof(packet.data)) { packet.length=(unsigned)n;if(o->control(o->context,fd,COM_PPP_INPUT,&packet,sizeof(packet))) { error=-errno;break; } }
        else if(n==0 || n>(ssize_t)sizeof(packet.data) || (n<0 && errno!=EAGAIN && errno!=EINTR)) { error=-(n<0?errno:EIO);break; }
        if(sent==bytes) {
            packet=(struct ciuki_ppp_data){.version=CIUKI_PPP_VERSION,.size=sizeof(packet),.token=config.token,.length=CIUKI_PPP_CHUNK};
            if(o->control(o->context,fd,COM_PPP_OUTPUT,&packet,sizeof(packet))) { error=-errno;break; }
            if(packet.length>sizeof(pending)) { error=-EIO;break; }bytes=packet.length;sent=0;if(bytes)memcpy(pending,packet.data,bytes);
        }
        if(sent<bytes) {
            n=o->write(o->context,fd,pending+sent,bytes-sent);
            if(n>0 && (size_t)n<=bytes-sent)sent+=(size_t)n;else if(n==0 || n>(ssize_t)(bytes-sent) || (n<0 && errno!=EAGAIN && errno!=EINTR)) { error=-(n<0?errno:EIO);break; }
        }
        o->sleep(o->context,10);
    }
done:
    if(fd>=0) {
        /* DTR drop and final close also detach the kernel PPP owner on error. */
        struct ciuki_com_modem hangup={.version=CIUKI_COM_VERSION,.size=sizeof(hangup)};(void)o->control(o->context,fd,COM_SET_MODEM,&hangup,sizeof(hangup));(o->close)(o->context,fd);
    }
    (void)started;dp_wipe(&config,sizeof(config));dp_wipe(c->connection.password,sizeof(c->connection.password));
    char message[128];if(error && error!=-ECANCELED)snprintf(message,sizeof(message),_("Connection failed: %s"),ciuki_strerror(-error));else snprintf(message,sizeof(message),_("Disconnected"));dp_progress(c,message,error== -ECANCELED?0:error,NULL);
}
static int dp_active(struct dp_call *c) { return c && c->job.started && !du_job_ready(&c->job); }
static void dp_free(struct dp_call *c)
{ if(!c)return;__atomic_store_n(&c->stop,1,__ATOMIC_RELEASE);du_job_finish(&c->job);pthread_mutex_destroy(&c->lock);dp_wipe(c,sizeof(*c));free(c); }
#ifndef FILES_NETWORK_TEST
static int dp_native_open(void *v,unsigned port) { (void)v;char path[20];snprintf(path,sizeof(path),"/dev/com%u",port);return open(path,O_RDWR|O_CLOEXEC|O_NONBLOCK); }
static int dp_native_control(void *v,int fd,uint32_t op,void *p,size_t n) { (void)v;return ciuki_devctl(fd,op,p,n); }
static ssize_t dp_native_read(void *v,int fd,void *p,size_t n) { (void)v;return read(fd,p,n); }
static ssize_t dp_native_write(void *v,int fd,const void *p,size_t n) { (void)v;return write(fd,p,n); }
static void dp_native_close(void *v,int fd) { (void)v;(void)close(fd); }
static uint64_t dp_native_now(void *v) { (void)v;return fn_now(); }
static void dp_native_sleep(void *v,unsigned ms) { (void)v;struct timespec t={.tv_sec=(time_t)(ms/1000),.tv_nsec=(long)(ms%1000)*1000000};while(nanosleep(&t,&t) && errno==EINTR) {} }
static int dp_native_tunnel(void *v,unsigned op,struct ciuki_dialup *r)
{ (void)v;extern int ciuki_dialup_control(unsigned,struct ciuki_dialup *);return ciuki_dialup_control(op,r)?-errno:0; }
static const struct dp_ops dp_native_ops={dp_native_open,dp_native_control,dp_native_read,dp_native_write,dp_native_close,dp_native_now,dp_native_sleep,NULL,dp_native_tunnel};
#endif
static struct dp_call *dp_start(const struct fn_connection *connection,struct du_ui *ui,const struct dp_ops *ops)
{
    if(!fn_connection_valid(connection)) { errno=EINVAL;return NULL; }struct dp_call *c=calloc(1,sizeof(*c));if(!c)return NULL;
    c->connection=*connection;c->ui=ui;c->ops=*ops;int e=pthread_mutex_init(&c->lock,NULL);if(e) { free(c);errno=e;return NULL; }
    int r=du_job_start_ui(&c->job,dp_worker,c,ui);if(r) { pthread_mutex_destroy(&c->lock);dp_wipe(c,sizeof(*c));free(c);errno=-r;return NULL; }return c;
}
