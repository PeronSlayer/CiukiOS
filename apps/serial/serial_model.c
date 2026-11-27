/* SPDX-License-Identifier: MIT
 * Serial Terminal model: connection, keyboard, capture, text and XMODEM transfers. */
#include "serial.h"
#include "serial_tapi.h"
#include "l10n.h"
#if !defined(__linux__) && !defined(__APPLE__)
#include <unistd.h>
#else
/* Only these POSIX calls are needed; avoid host sysconf enums colliding with
 * the deliberately freestanding CiukiOS ABI used by the model harness. */
int close(int);
int fsync(int);
#endif

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* A transfer's staging file goes away unless it is a crash recovery partial file, which the next transfer resumes. */
static void drop_temp(struct serial_term *t)
{
    if (t->transfer_temp[0] && !t->partial_keep) remove(t->transfer_temp);
    t->transfer_temp[0]=0;t->partial_keep=0;
}
static void batch_clear(struct serial_term *t)
{
    for (unsigned i=0;i<t->batch_count;i++) free(t->batch_paths[i]);
    free(t->batch_paths);t->batch_paths=NULL;t->batch_count=t->batch_at=0;
}

static const unsigned bauds[] = {110, 300, 600, 1200, 2400, 4800, 9600, 14400, 19200, 38400, 57600, 115200};
int serial_baud_valid(unsigned baud)
{
    for (unsigned i = 0; i < sizeof(bauds) / sizeof(bauds[0]); i++) if (bauds[i] == baud) return 1;
    return 0;
}
int serial_parse_format(const char *text, struct serial_line *line)
{
    if (!text || strlen(text) != 3) return -EINVAL;
    int bits = text[0] - '0', stop = text[2] - '0', parity;
    switch (text[1] | 0x20) { case 'n': parity = SERIAL_NONE; break; case 'o': parity = SERIAL_ODD; break; case 'e': parity = SERIAL_EVEN; break;
                              case 'm': parity = SERIAL_MARK; break; case 's': parity = SERIAL_SPACE; break; default: return -EINVAL; }
    if (bits < 5 || bits > 8 || stop < 1 || stop > 2) return -EINVAL;
    line->data_bits = bits; line->parity = parity; line->stop_bits = stop;
    return 0;
}
void serial_format_text(const struct serial_line *line, char *out, size_t size)
{
    snprintf(out, size, "%d%c%d", line->data_bits, "NOEMS"[line->parity], line->stop_bits);
}
void serial_init(struct serial_term *t, const struct serial_ops *ops)
{
    memset(t, 0, sizeof(*t)); t->ops = *ops; t->port = 1;
    t->line = (struct serial_line){9600, 8, SERIAL_NONE, 1};
    t->ansi = 1; screen_init(&t->screen, 1);
    t->outputs = SERIAL_DTR | SERIAL_RTS;
}
void serial_close_files(struct serial_term *t)
{
    drop_temp(t);
    free(t->transfer);t->transfer=NULL;
    batch_clear(t);
    serial_capture_stop(t);
    (void)serial_print_capture_stop(t);
    if (t->xm_file) { fclose(t->xm_file); t->xm_file = NULL; }
    free(t->text); t->text = NULL; t->text_length = t->text_at = 0;
    t->xm_active = 0;
}
int serial_connect(struct serial_term *t)
{
    if (t->connected) return 0;
    int r = t->ops.open(t->ops.ctx, t->port);
    if (r) { snprintf(t->message, sizeof(t->message), r == -EBUSY ? _("COM%u could not be opened: the port is in use") : r == -ENOENT || r == -ENODEV ? _("COM%u could not be opened: there is no such port") : _("COM%u could not be opened: an error occurred"), t->port); return r; }
    r = t->ops.configure(t->ops.ctx, &t->line);
    if (!r && t->ops.modem) r = t->ops.modem(t->ops.ctx, t->outputs);
    if (r) { t->ops.close(t->ops.ctx); snprintf(t->message, sizeof(t->message), _("COM%u could not be set up"), t->port); return r; }
    t->connected = 1; t->tx_head = t->tx_count = 0; t->message[0] = 0;
    return 0;
}
void serial_disconnect(struct serial_term *t)
{
    if (t->call==SERIAL_CALL_TAPI) {      /* lineDrop while the call is set up */
        serial_tapi_drop(t->tapi); t->call=SERIAL_CALL_NONE;
        snprintf(t->message,sizeof(t->message),"%s",_("Call cancelled"));
        return;
    }
    if (!t->connected) return;
    if (t->call!=SERIAL_CALL_NONE && t->ops.modem && t->ops.modem(t->ops.ctx,t->outputs & ~SERIAL_DTR))
        snprintf(t->message,sizeof(t->message),_("The modem did not accept the DTR hang-up"));
    t->call=SERIAL_CALL_NONE; t->carrier_seen=0;
    if (t->xm_active) {      /* a transfer cannot outlive the connection */
        serial_xmodem_cancel(t); xmodem_cancel(&t->xm);
        if (t->xm_file) { fclose(t->xm_file); t->xm_file = NULL; }
        if (!t->xm_sending && !t->transfer) remove(t->xm_path);
        snprintf(t->message, sizeof(t->message), _("Transfer cancelled: the port was closed"));
        t->xm_active = 0;
        drop_temp(t);
        free(t->transfer);t->transfer=NULL;
        batch_clear(t);
    }
    free(t->text); t->text = NULL; t->text_length = t->text_at = 0;
    t->ops.close(t->ops.ctx); t->connected = 0; t->tx_count = 0;
}
int serial_set_port(struct serial_term *t, unsigned number)
{
    if (number < 1 || number > SERIAL_PORTS) return -EINVAL;
    int was = t->connected;
    if (was) serial_disconnect(t);
    t->port = number;
    return was ? serial_connect(t) : 0;
}
int serial_set_line(struct serial_term *t, const struct serial_line *line)
{
    if (!serial_baud_valid(line->baud) || line->data_bits < 5 || line->data_bits > 8 || line->parity < 0 || line->parity > SERIAL_SPACE ||
        line->stop_bits < 1 || line->stop_bits > 2) return -EINVAL;
    int r = t->connected ? t->ops.configure(t->ops.ctx, line) : 0;
    if (!r) t->line = *line;
    return r;
}
int serial_set_modem(struct serial_term *t, unsigned outputs)
{
    outputs &= SERIAL_DTR | SERIAL_RTS | SERIAL_RTS_CTS;
    int r = t->connected && t->ops.modem ? t->ops.modem(t->ops.ctx, outputs) : 0;
    if (!r) t->outputs = outputs;
    return r;
}
/* ---- keyboard ---- */
static size_t queue_bytes(struct serial_term *t, const uint8_t *bytes, size_t length)
{
    size_t room = SERIAL_TX - t->tx_count, n = length < room ? length : room;
    for (size_t i = 0; i < n; i++) t->tx[(t->tx_head + t->tx_count++) % SERIAL_TX] = bytes[i];
    return n;
}
size_t serial_send(struct serial_term *t, const uint8_t *bytes, size_t length)
{
    if (!t->connected || t->xm_active || (t->call!=SERIAL_CALL_NONE && t->call!=SERIAL_CALL_ONLINE)) return 0;
    size_t n = queue_bytes(t, bytes, length);
    if (t->local_echo) screen_feed(&t->screen, bytes, n);
    return n;
}
/* Hayes/V.250 command state is distinct from an open direct-COM session.
 * Bound command lines below the 40-character limit in Microsoft's Init
 * guidance. Never accept CR, semicolon, ampersand or arbitrary AT commands. */
int serial_phone_valid(const char *s)
{
    if (!s || !*s || strlen(s)>40) return 0;
    int digit=0;
    for (;*s;s++) {
        if (*s>='0' && *s<='9') digit=1;
        /* net7: TAPI canonical addresses, "+39 (02) 1234567", are formatted with spaces, parentheses and dashes. */
        else if (!strchr("+*#,Ww ()-",*s)) return 0;   /* l10n-ignore: dial-string characters */
    }
    return digit;
}
/* fx-bc-net7 (AX-8): calls go through TAPI (lineOpen, lineMakeCall or
 * lineAnswer, lineGetID comm/datamodem) instead of Hayes strings of our own:
 * the modem's INF commands, the Dialing Properties and the response table
 * come from Control Panel > Modems and Telephony. */
static int call_begin(struct serial_term *t,int answering,const char *phone)
{
    if (!t->tapi) { snprintf(t->message,sizeof(t->message),"%s",_("No modem is installed. Add one in Control Panel > Modems.")); return -ENODEV; }
    if (t->call || t->xm_active || t->text || t->tx_count) return -EBUSY;
    serial_disconnect(t);                 /* a direct session ends; TAPI opens the modem's port */
    int e=serial_tapi_open(t->tapi,t->tapi->device);
    if (!e) e=answering ? serial_tapi_answer(t->tapi,t) : serial_tapi_make_call(t->tapi,t,phone);
    if (e) {
        snprintf(t->message,sizeof(t->message),"%s",e==-EINVAL ? _("The number cannot be dialled with the current dialing properties") : _("The modem could not be opened"));
        return e;
    }
    t->call=SERIAL_CALL_TAPI; t->answering=answering; t->carrier_seen=0;
    if (answering) snprintf(t->message,sizeof(t->message),"%s",_("Waiting for a call"));
    else snprintf(t->message,sizeof(t->message),_("Dialling %.80s"),t->tapi->displayable);
    return 0;
}
int serial_dial(struct serial_term *t,const char *phone)
{
    if (!serial_phone_valid(phone)) return -EINVAL;
    char number[64]; strcpy(number,phone);
    int e=call_begin(t,0,number); if (!e) strcpy(t->phone,number);
    return e;
}
int serial_answer(struct serial_term *t) { return call_begin(t,1,NULL); }
static void call_fail(struct serial_term *t,const char *why)
{
    serial_disconnect(t); snprintf(t->message,sizeof(t->message),"%s",why);
}
/* LINE_CALLSTATE: CONNECTED hands the port over (lineGetID comm/datamodem),
 * DISCONNECTED reports the reason. */
static void call_complete(struct serial_term *t,int result)
{
    if (result==TC_CALL_OK) {
        t->connected=1; t->call=SERIAL_CALL_ONLINE; t->tx_head=t->tx_count=0;
        snprintf(t->message,sizeof(t->message),_("Connected %.40s"),t->tapi->connect.text);
        return;
    }
    t->call=SERIAL_CALL_NONE;
    const char *why=result==TC_CALL_BUSY ? _("The line is busy") : result==TC_CALL_NOANSWER ? _("There was no answer") :
        result==TC_CALL_NODIALTONE ? _("There is no dial tone") : result==TC_CALL_NOCARRIER ? _("The modem could not connect (NO CARRIER)") :
        result==TC_CALL_ERROR ? _("The modem reported an error") : result==TC_CALL_TIMEOUT ? _("The modem did not respond") :
        result==TC_CALL_CANCELLED ? _("Call cancelled") : result==TC_CALL_BADADDRESS ? _("The number cannot be dialled with the current dialing properties") :
        _("The modem port could not be used");
    snprintf(t->message,sizeof(t->message),"%s",why);
}
size_t serial_key(struct serial_term *t, unsigned key, unsigned ch, unsigned modifiers)
{
    uint8_t out[4]; size_t n = 0;
    static const char qrow[] = "qwertyuiop", arow[] = "asdfghjkl", zrow[] = "zxcvbnm";
    t->scroll_back = 0;
    if (key == DU_KEY_ENTER || key == 0x11c) { out[n++] = '\r'; if (t->send_lf) out[n++] = '\n'; }
    else if (key == DU_KEY_BACKSPACE) out[n++] = 0x08;
    else if (key == DU_KEY_TAB) out[n++] = 0x09;
    else if (key == DU_KEY_ESC) out[n++] = 0x1b;
    else if (key == DU_KEY_DELETE) out[n++] = 0x7f;
    else if (key == DU_KEY_UP || key == DU_KEY_DOWN || key == DU_KEY_RIGHT || key == DU_KEY_LEFT || (key >= DU_KEY_F1 && key <= DU_KEY_F1 + 3)) {
        /* net7: arrows and PF1-PF4 follow the emulation and the host's cursor-key mode (VT100 DECCKM, VT52). */
        int k = key == DU_KEY_UP ? SCREEN_KEY_UP : key == DU_KEY_DOWN ? SCREEN_KEY_DOWN : key == DU_KEY_RIGHT ? SCREEN_KEY_RIGHT : key == DU_KEY_LEFT ? SCREEN_KEY_LEFT : SCREEN_KEY_PF1 + (int)(key - DU_KEY_F1);
        char seq[8]; size_t len = screen_key(&t->screen, k, seq);
        if (!len) { if (k >= SCREEN_KEY_PF1) return 0; seq[0] = 0x1b; seq[1] = '['; seq[2] = "ABCD"[k - 1]; len = 3; }   /* TTY keeps the ANSI arrows */
        return serial_send(t, (const uint8_t *)seq, len);
    } else if (key == DU_KEY_HOME) { out[n++] = 0x1b; out[n++] = '['; out[n++] = 'H'; }
    else if (modifiers & DU_CTRL) {
        int letter = -1;
        if (key >= 0x10 && key <= 0x19) letter = qrow[key - 0x10]; else if (key >= 0x1e && key <= 0x26) letter = arow[key - 0x1e];
        else if (key >= 0x2c && key <= 0x32) letter = zrow[key - 0x2c];
        if (letter < 0) return 0;
        out[n++] = (uint8_t)(letter & 0x1f);
    } else if (ch >= 32 && ch < 127) out[n++] = (uint8_t)ch;
    else if (ch >= 0xa0 && ch <= 0xff) out[n++] = (uint8_t)ch;
    else return 0;
    return serial_send(t, out, n);
}
/* ---- capture and transfers ---- */
int serial_capture_start(struct serial_term *t, const char *path)
{
    serial_capture_stop(t);
    if (strlen(path) >= sizeof(t->capture_path)) return -ENAMETOOLONG;
    t->capture = fopen(path, "ab");
    if (!t->capture) return -errno;
    snprintf(t->capture_path, sizeof(t->capture_path), "%s", path);
    return 0;
}
void serial_capture_stop(struct serial_term *t)
{
    if (t->capture) { fclose(t->capture); t->capture = NULL; }
    t->capture_path[0] = 0;
}
/* ---- Capture to Printer and File > Print ---- */
#define PRINT_CAPTURE_PAGE 65536u   /* text waiting for a form feed is spooled at this size */
static int print_flush(struct serial_term *t)
{
    if (!t->print_length)return 0;
    int id=cp_submit_text(t->print_root,CP_PRINTERS,_("Serial Terminal capture"),t->print_text,t->print_length,NULL,NULL);
    int e=id<0 ? -errno : 0;
    t->print_length=0;
    if (e)snprintf(t->message,sizeof(t->message),_("The captured text could not be queued for printing: %s"),ciuki_strerror(-e));
    return e;
}
int serial_print_capture_start(struct serial_term *t)
{
    if (t->print_capture)return 0;
    struct cp_config *config=malloc(sizeof(*config));if (!config)return -ENOMEM;
    int e=cp_config_load(t->print_root,config) ? -errno : 0;
    if (!e && (config->default_printer>=CP_PRINTERS || !config->printers[config->default_printer].present))e=-ENODEV;
    free(config);
    if (e) { snprintf(t->message,sizeof(t->message),e==-ENODEV ? _("No printer is installed. Add one in Printers first.") : _("The printer settings could not be read. Open Printers to check them."));return e; }
    t->print_text=malloc(PRINT_CAPTURE_PAGE+1024);if (!t->print_text)return -ENOMEM;
    t->print_length=0;t->print_capture=1;return 0;
}
int serial_print_capture_stop(struct serial_term *t)
{
    if (!t->print_capture)return 0;
    int e=print_flush(t);
    free(t->print_text);t->print_text=NULL;t->print_capture=0;return e;
}
static void print_capture_text(struct serial_term *t,const uint8_t *data,size_t length)
{
    for (size_t i=0;i<length;i++) {
        uint8_t c=data[i];
        if (!(c=='\t' || c=='\n' || c=='\r' || c=='\f' || (c>=32 && c!=0x7f)))continue;
        t->print_text[t->print_length++]=(char)c;
        if (c=='\f' || t->print_length>=PRINT_CAPTURE_PAGE)(void)print_flush(t);
    }
}
size_t serial_session_text(const struct serial_term *t,const struct screen_selection *sel,char **out,size_t *sel_start,size_t *sel_end)
{
    struct screen_selection all;screen_select_all(&all,&t->screen);
    size_t n=screen_selection_text(&t->screen,&all,NULL,0);
    char *text=malloc(n+1);*out=text;*sel_start=*sel_end=0;if (!text)return 0;
    screen_selection_text(&t->screen,&all,text,n+1);
    while (n>=2 && text[n-1]=='\n' && text[n-2]=='\r')n-=2;   /* the empty lines below the last output are not printed */
    text[n]=0;
    if (sel && sel->active) {
        /* Where the selection starts in that text: every line before it, then its column on its own (blank-trimmed) line. */
        int forward=sel->anchor_line<sel->line || (sel->anchor_line==sel->line && sel->anchor_col<=sel->col);
        unsigned l0=forward ? sel->anchor_line : sel->line,c0=forward ? sel->anchor_col : sel->col;
        size_t base=0;
        if (l0) { struct screen_selection before={.active=1,.anchor_line=0,.anchor_col=0,.line=l0-1,.col=SCREEN_COLS-1};base=screen_selection_text(&t->screen,&before,NULL,0)+2; }
        struct screen_selection row={.active=1,.anchor_line=l0,.anchor_col=0,.line=l0,.col=SCREEN_COLS-1};
        size_t length=screen_selection_text(&t->screen,&row,NULL,0);
        size_t start=base+(c0<length ? c0 : length),end=start+screen_selection_text(&t->screen,sel,NULL,0);
        if (start>n)start=n;
        if (end>n)end=n;
        if (start<end) { *sel_start=start;*sel_end=end; }
    }
    return n;
}
int serial_send_text_file(struct serial_term *t, const char *path)
{
    if (!t->connected) return -ENOTCONN;
    if (t->xm_active || t->text || (t->call && t->call!=SERIAL_CALL_ONLINE)) return -EBUSY;
    FILE *f = fopen(path, "rb");
    if (!f) return -errno;
    fseek(f, 0, SEEK_END); long size = ftell(f); rewind(f);
    if (size < 0 || size > 1024 * 1024) { fclose(f); return -EFBIG; }
    char *data = malloc((size_t)size + 1);
    if (!data) { fclose(f); return -ENOMEM; }
    size_t got = fread(data, 1, (size_t)size, f); int bad = ferror(f); fclose(f);
    if (bad) { free(data); return -EIO; }
    t->text = data; t->text_length = got; t->text_at = 0;
    return 0;
}
static int xm_read(void *ctx, uint8_t *buffer, size_t size)
{
    struct serial_term *t = ctx; size_t n = fread(buffer, 1, size, t->xm_file);
    return ferror(t->xm_file) ? -EIO : (int)n;
}
static int xm_write(void *ctx, const uint8_t *buffer, size_t size)
{
    struct serial_term *t = ctx;
    return fwrite(buffer, 1, size, t->xm_file) == size ? 0 : -EIO;
}
static int xm_begin(struct serial_term *t, const char *path, int sending, int one_k_or_crc)
{
    if (!t->connected) return -ENOTCONN;
    if (t->xm_active || t->text || (t->call && t->call!=SERIAL_CALL_ONLINE)) return -EBUSY;
    if (strlen(path) >= sizeof(t->xm_path)) return -ENAMETOOLONG;
    t->xm_file = fopen(path, sending ? "rb" : "wb");
    if (!t->xm_file) return -errno;
    snprintf(t->xm_path, sizeof(t->xm_path), "%s", path);
    struct xmodem_io io = {xm_read, xm_write, t};
    if (sending) xmodem_send_init(&t->xm, &io, one_k_or_crc); else xmodem_receive_init(&t->xm, &io, one_k_or_crc);
    t->xm_active = 1; t->xm_sending = sending; t->xm_linger_ms = 0;
    return 0;
}
int serial_xmodem_send(struct serial_term *t, const char *path, int one_k) { return xm_begin(t, path, 1, one_k); }
int serial_xmodem_receive(struct serial_term *t, const char *path, int crc) { return xm_begin(t, path, 0, crc); }
static int transfer_seek(void *ctx, uint32_t offset)
{ struct serial_term *t=ctx;return fseek(t->xm_file,(long)offset,SEEK_SET) ? -EIO : 0; }
int serial_transfer_start(struct serial_term *t,const char *path,int protocol,int sending)
{
    if (!t->connected) return -ENOTCONN;
    if (t->xm_active || t->text || (t->call && t->call!=SERIAL_CALL_ONLINE)) return -EBUSY;
    if (!path || strlen(path)+8>=sizeof(t->xm_path)) return -ENAMETOOLONG;
    struct transfer *engine=calloc(1,sizeof(*engine));if(!engine)return -ENOMEM;
    FILE *f=NULL;int e=0;long size=0;
    if (sending) {
        f=fopen(path,"rb");
        if (f) { if(fseek(f,0,SEEK_END) || (size=ftell(f))<0 || fseek(f,0,SEEK_SET))e=-EIO; }
    } else {
        snprintf(t->transfer_temp,sizeof(t->transfer_temp),"%s.XXXXXX",path);
        int fd=mkstemp(t->transfer_temp);
        if(fd>=0) { f=fdopen(fd,"wb");if(!f)close(fd); }
    }
    if(!f && !e)e=-errno;
    if(!e) {
        struct transfer_io io={xm_read,xm_write,transfer_seek,t};
        const char *base=strrchr(path,'/');base=base ? base+1 : path;
        e=transfer_init(engine,protocol,sending,&io,base,(uint32_t)size);
        struct stat st;if (!e && sending && !fstat(fileno(f),&st) && st.st_mtime>0)engine->mtime=(uint32_t)st.st_mtime;
    }
    if(e) {
        if(f)fclose(f);
        drop_temp(t);
        free(engine);return e;
    }
    t->xm_file=f;t->transfer=engine;t->xm_active=1;t->xm_sending=sending;t->xm_linger_ms=0;
    snprintf(t->xm_path,sizeof(t->xm_path),"%s",path);return 0;
}
static int batch_next(void *ctx,char *name,size_t cap,uint32_t *size)
{
    struct serial_term *t=ctx;
    if (t->xm_file) { int e=fclose(t->xm_file);t->xm_file=NULL;if (e)return -EIO; }
    if (++t->batch_at==t->batch_count)return 0;
    const char *path=t->batch_paths[t->batch_at],*base=strrchr(path,'/');base=base ? base+1 : path;
    if (strlen(base)>=cap)return -ENAMETOOLONG;
    FILE *f=fopen(path,"rb");if (!f)return -errno;
    long bytes;int e=fseek(f,0,SEEK_END) || (bytes=ftell(f))<0 || fseek(f,0,SEEK_SET) ? -EIO : 0;
    if (e) { fclose(f);return e; }
    struct stat st;if (t->transfer)t->transfer->mtime=!fstat(fileno(f),&st) && st.st_mtime>0 ? (uint32_t)st.st_mtime : 0;
    t->xm_file=f;*size=(uint32_t)bytes;strcpy(name,base);snprintf(t->xm_path,sizeof(t->xm_path),"%s",path);return 1;
}
static int batch_begin(void *ctx,const char *name,uint32_t size,int known)
{
    (void)size;(void)known;struct serial_term *t=ctx;
    if (t->xm_file || !*name || name[0]=='.' || strpbrk(name,"/\\:"))return -EINVAL;
    if (snprintf(t->xm_path,sizeof(t->xm_path),"%s/%s",t->receive_folder,name)>=(int)sizeof(t->xm_path))return -ENAMETOOLONG;
    struct stat st;if (!stat(t->xm_path,&st))return -EEXIST;if (errno!=ENOENT)return -errno;
    if (snprintf(t->transfer_temp,sizeof(t->transfer_temp),"%s.XXXXXX",t->xm_path)>=(int)sizeof(t->transfer_temp))return -ENAMETOOLONG;
    int fd=mkstemp(t->transfer_temp);if (fd<0) { t->transfer_temp[0]=0;return -errno; }
    t->xm_file=fdopen(fd,"wb");if (!t->xm_file) { close(fd);remove(t->transfer_temp);t->transfer_temp[0]=0;return -EIO; }
    return 0;
}
/* Crash recovery (fx-gap61 axr2): "<name>.zpart" holds the verified part of the file received so far and "<name>.zrec" the
 * length and modification time the sender announced for it, so a partial file is only resumed for the same file. */
#define ZREC_MAGIC "ZREC1"
static int zrec_path(const struct serial_term *t,char *out,size_t cap)
{ return snprintf(out,cap,"%s.zrec",t->xm_path)>=(int)cap ? -ENAMETOOLONG : 0; }
static int zrec_write(const struct serial_term *t,uint32_t size,uint32_t mtime)
{
    char path[sizeof(t->xm_path)+8];int e=zrec_path(t,path,sizeof(path));if (e)return e;
    FILE *f=fopen(path,"wb");if (!f)return -errno;
    if (fprintf(f,"%s %u %u\n",ZREC_MAGIC,size,mtime)<0 || fflush(f) || fsync(fileno(f)))e=-EIO;
    if (fclose(f))e=-EIO;
    if (e)remove(path);return e;
}
static int zrec_matches(const struct serial_term *t,uint32_t size,uint32_t mtime)
{
    char path[sizeof(t->xm_path)+8];if (zrec_path(t,path,sizeof(path)))return 0;
    FILE *f=fopen(path,"rb");if (!f)return 0;
    char magic[8];unsigned s=0,m=0;int ok=fscanf(f,"%7s %u %u",magic,&s,&m)==3 && !strcmp(magic,ZREC_MAGIC) && s==size && m==mtime;
    fclose(f);return ok;
}
static int copy_file(const char *from,const char *to,uint32_t limit)
{
    FILE *in=fopen(from,"rb");if (!in)return -errno;
    FILE *out=fopen(to,"wb");if (!out) { int e=-errno;fclose(in);return e; }
    uint8_t chunk[2048];uint32_t left=limit;int e=0;
    while (left) {
        size_t want=left<sizeof(chunk) ? left : sizeof(chunk),n=fread(chunk,1,want,in);
        if (!n) { if (ferror(in))e=-EIO;break; }
        if (fwrite(chunk,1,n,out)!=n) { e=-EIO;break; }
        left-=(uint32_t)n;
    }
    if (fflush(out) || fsync(fileno(out)))e=e?e:-EIO;
    if (fclose(out))e=e?e:-EIO;fclose(in);
    if (e)remove(to);return e;
}
/* ZCRESUM: continue the partial file of this name when the same file (length and date) was being received; else, when the
 * destination exists and is no longer than the source, append to a copy of it (a growing file is updated without sending the old
 * data again, ZMODEM reference); a longer destination is never overwritten. */
static int batch_resume(void *ctx,const char *name,uint32_t size,uint32_t mtime,uint32_t *offset)
{
    struct serial_term *t=ctx;*offset=0;
    if (t->xm_file || !*name || name[0]=='.' || strpbrk(name,"/\\:"))return -EINVAL;
    if (snprintf(t->xm_path,sizeof(t->xm_path),"%s/%s",t->receive_folder,name)>=(int)sizeof(t->xm_path))return -ENAMETOOLONG;
    if (snprintf(t->transfer_temp,sizeof(t->transfer_temp),"%s.zpart",t->xm_path)>=(int)sizeof(t->transfer_temp))return -ENAMETOOLONG;
    struct stat part,whole;uint32_t have=0;int append=0,e=0;
    int have_part=!stat(t->transfer_temp,&part);
    if (have_part && S_ISREG(part.st_mode) && part.st_size>=0 && (uint64_t)part.st_size<=size && zrec_matches(t,size,mtime)) { have=(uint32_t)part.st_size;append=1; }
    else {
        if (have_part)remove(t->transfer_temp);
        if (!stat(t->xm_path,&whole)) {
            if (!S_ISREG(whole.st_mode) || whole.st_size<0 || (uint64_t)whole.st_size>size) { t->transfer_temp[0]=0;return -EEXIST; }
            e=copy_file(t->xm_path,t->transfer_temp,(uint32_t)whole.st_size);if (e) { t->transfer_temp[0]=0;return e; }
            have=(uint32_t)whole.st_size;append=1;
        } else if (errno!=ENOENT) { t->transfer_temp[0]=0;return -errno; }
        e=zrec_write(t,size,mtime);if (e) { remove(t->transfer_temp);t->transfer_temp[0]=0;return e; }
    }
    t->xm_file=fopen(t->transfer_temp,append ? "ab" : "wb");
    if (!t->xm_file) { e=-errno;t->transfer_temp[0]=0;return e; }
    t->partial_keep=1;*offset=have;return 0;
}
static int batch_finish(void *ctx)
{
    struct serial_term *t=ctx;if (!t->xm_file)return -EINVAL;
    int e=fflush(t->xm_file) || fsync(fileno(t->xm_file)) ? -EIO : 0;
    if (fclose(t->xm_file))e=-EIO;t->xm_file=NULL;
    struct stat st;
    if (t->partial_keep) {   /* the finished partial file replaces the destination it was appended to */
        if (!e && rename(t->transfer_temp,t->xm_path))e=-errno;
        if (!e) { char rec[sizeof(t->xm_path)+8];if (!zrec_path(t,rec,sizeof(rec)))remove(rec);t->partial_keep=0; }
        t->transfer_temp[0]=0;return e;
    }
    if (!e && !stat(t->xm_path,&st))e=-EEXIST;
    if (!e && errno!=ENOENT)e=-errno;
    if (!e && rename(t->transfer_temp,t->xm_path))e=-errno;
    if (e)remove(t->transfer_temp);t->transfer_temp[0]=0;
    return e;
}
int serial_send_files(struct serial_term *t,const char *const *paths,unsigned count,int protocol)
{
    if (!paths || !count || count>256)return -EINVAL;
    char **copy=calloc(count,sizeof(*copy));if (!copy)return -ENOMEM;
    int e=0;
    for (unsigned i=0;i<count;i++) {
        if (!paths[i] || strlen(paths[i])>=sizeof(t->xm_path)) { e=-ENAMETOOLONG;break; }
        copy[i]=malloc(strlen(paths[i])+1);if (!copy[i]) { e=-ENOMEM;break; }strcpy(copy[i],paths[i]);
    }
    if (!e)e=serial_transfer_start(t,paths[0],protocol,1);
    if (e) { for (unsigned i=0;i<count;i++)free(copy[i]);free(copy);return e; }
    batch_clear(t);t->batch_paths=copy;t->batch_count=count;t->batch_at=0;
    struct transfer_batch_io io={.next=batch_next,.ctx=t};transfer_set_batch(t->transfer,&io);return 0;
}
int serial_receive_files(struct serial_term *t,const char *folder,int protocol)
{
    if (!t->connected)return -ENOTCONN;
    if (t->xm_active || t->text || (t->call && t->call!=SERIAL_CALL_ONLINE))return -EBUSY;
    if (!folder || !*folder || strlen(folder)>=sizeof(t->receive_folder))return -EINVAL;
    struct stat st;if (stat(folder,&st))return -errno;if (!S_ISDIR(st.st_mode))return -ENOTDIR;
    struct transfer *engine=calloc(1,sizeof(*engine));if (!engine)return -ENOMEM;
    struct transfer_io fio={xm_read,xm_write,transfer_seek,t};
    int e=transfer_init(engine,protocol,0,&fio,"batch",0);if (e) { free(engine);return e; }
    struct transfer_batch_io bio={.begin=batch_begin,.finish=batch_finish,.resume=batch_resume,.ctx=t};transfer_set_batch(engine,&bio);
    if (folder!=t->receive_folder)strcpy(t->receive_folder,folder);
    t->transfer=engine;t->xm_active=1;t->xm_sending=0;t->xm_linger_ms=0;return 0;
}
static void transfer_drain(struct serial_term *t)
{
    uint8_t out[256];size_t n;
    while(t->tx_count<SERIAL_TX && (n=transfer_take(t->transfer,out,SERIAL_TX-t->tx_count<sizeof(out) ? SERIAL_TX-t->tx_count : sizeof(out))))queue_bytes(t,out,n);
}
static void transfer_finish(struct serial_term *t,unsigned elapsed_ms)
{
    struct transfer *x=t->transfer;
    if(!x->state || x->out_length)return;
    if(t->xm_file) {
        int bad=0;
        if(!t->xm_sending && x->state==1 && (fflush(t->xm_file) || fsync(fileno(t->xm_file))))bad=1;
        if(fclose(t->xm_file))bad=1;
        t->xm_file=NULL;
        if(!t->xm_sending && x->state==1 && !bad && rename(t->transfer_temp,t->xm_path))bad=1;
        if(bad)x->state=-1;
        drop_temp(t);
        snprintf(t->message,sizeof(t->message),x->state==1 ? _("Transfer complete: %u bytes") : x->state==-2 ? _("Transfer cancelled: %u bytes") : _("Transfer failed: %u bytes"),x->position);
    }
    if(!t->xm_sending && x->state==1 && (t->xm_linger_ms+=elapsed_ms)<3000)return;
    snprintf(t->message,sizeof(t->message),x->state==1 ? P_("Transfer complete: %u file","Transfer complete: %u files",x->files) : x->state==-2 ? P_("Transfer cancelled: %u file","Transfer cancelled: %u files",x->files) : P_("Transfer failed: %u file","Transfer failed: %u files",x->files),x->files);
    free(t->transfer);t->transfer=NULL;t->xm_active=0;batch_clear(t);
}
static void deliver(struct serial_term *,const uint8_t *,size_t);
static void automatic_input(struct serial_term *t,const uint8_t *data,size_t n)
{
    static const uint8_t init[]={'*','*',24,'B','0','0'};
    if (!t->auto_zmodem || !t->receive_folder[0] || t->text) { deliver(t,data,n);return; }
    for (size_t i=0;i<n;i++) {
        uint8_t c=data[i];
        if (c!=init[t->zdetect_used]) {
            if (t->zdetect_used)deliver(t,t->zdetect,t->zdetect_used);
            t->zdetect_used=0;
        }
        if (c==init[t->zdetect_used]) {
            t->zdetect[t->zdetect_used++]=c;
            if (t->zdetect_used==sizeof(init)) {
                int e=serial_receive_files(t,t->receive_folder,TRANSFER_ZMODEM);
                if (e) { deliver(t,t->zdetect,t->zdetect_used);t->zdetect_used=0;snprintf(t->message,sizeof(t->message),_("Automatic receive: %s"),ciuki_strerror(-e));continue; }
                (void)transfer_input(t->transfer,t->zdetect,t->zdetect_used);t->zdetect_used=0;
                (void)transfer_input(t->transfer,data+i+1,n-i-1);transfer_drain(t);return;
            }
        } else deliver(t,&c,1);
    }
}
void serial_xmodem_cancel(struct serial_term *t)
{
    if (!t->xm_active) return;
    /* Unsent payload belongs to the cancelled transfer. Reserve room for its
     * cancellation so a full, CTS-blocked queue cannot retain local resources. */
    if (t->transfer || !xmodem_finished(&t->xm)) t->tx_head = t->tx_count = 0;
    if (t->transfer) { transfer_cancel(t->transfer);transfer_drain(t);return; }
    xmodem_cancel(&t->xm);
    uint8_t out[8]; size_t n = xmodem_take(&t->xm, out, sizeof(out));
    queue_bytes(t, out, n);
}
#define XM_LINGER_MS 3000
static void xm_finish_if_done(struct serial_term *t, unsigned elapsed_ms)
{
    if (!t->xm_active || !xmodem_finished(&t->xm) || t->xm.pending_length) return;
    if (!t->xm_sending && t->xm.state == XM_DONE && (t->xm_linger_ms += elapsed_ms) < XM_LINGER_MS) {   /* the file is complete: close it now, stay quiet-ready */
        if (t->xm_file) { fclose(t->xm_file); t->xm_file = NULL; }
        snprintf(t->message, sizeof(t->message), _("Transfer complete: %s"), t->xm.message);
        return;
    }
    t->xm_linger_ms = 0;
    if (t->xm_file) { fclose(t->xm_file); t->xm_file = NULL; }
    snprintf(t->message, sizeof(t->message), t->xm.state == XM_DONE ? _("Transfer complete: %s") : t->xm.state == XM_CANCELLED ? _("Transfer cancelled: %s") : _("Transfer failed: %s"), t->xm.message);
    if ((t->xm.state == XM_FAILED || t->xm.state == XM_CANCELLED) && !t->xm_sending) remove(t->xm_path);   /* never leave a half-received file */
    t->xm_active = 0;
}
/* ---- the loop ---- */
static void flush_output(struct serial_term *t)
{
    while (t->tx_count) {
        uint8_t chunk[256]; size_t n = t->tx_count < sizeof(chunk) ? t->tx_count : sizeof(chunk);
        for (size_t i = 0; i < n; i++) chunk[i] = t->tx[(t->tx_head + i) % SERIAL_TX];
        int w = t->ops.write(t->ops.ctx, chunk, n);
        if (w <= 0) { if (w < 0) { snprintf(t->message, sizeof(t->message), _("The port reported a write error")); t->tx_count = 0; } break; }
        t->tx_head = (t->tx_head + (unsigned)w) % SERIAL_TX; t->tx_count -= (unsigned)w; t->transmitted += (uint64_t)w;
    }
}
static void deliver(struct serial_term *t, const uint8_t *data, size_t length)
{
    uint8_t shown[1024]; size_t n = 0;
    for (size_t i = 0; i < length; i++) {
        shown[n++] = data[i];
        if (t->receive_lf && data[i] == '\r' && (i + 1 == length || data[i + 1] != '\n')) shown[n++] = '\n';
        if (n + 2 > sizeof(shown) || i + 1 == length) { screen_feed(&t->screen, shown, n); n = 0; }
    }
    /* net7: VT100 device attributes and status reports answer the host, as a terminal does. */
    if (t->screen.reply_length) { (void)serial_send(t, t->screen.reply, t->screen.reply_length); t->screen.reply_length = 0; }
    if (t->capture) {
        for (size_t i = 0; i < length; i++) if (data[i] == '\t' || data[i] == '\n' || data[i] == '\r' || (data[i] >= 32 && data[i] != 0x7f)) fputc(data[i], t->capture);
        fflush(t->capture);
    }
    if (t->print_capture)print_capture_text(t,data,length);
}
void serial_pump(struct serial_term *t, unsigned elapsed_ms)
{
    if (t->call==SERIAL_CALL_TAPI) {      /* the TAPI worker owns the port until the call state settles */
        int result;
        if (serial_tapi_finished(t->tapi,&result)) call_complete(t,result);
        return;
    }
    if (!t->connected) return;
    if (t->ops.status && t->ops.status(t->ops.ctx, &t->status)) {
        snprintf(t->message, sizeof(t->message), _("The port status is unavailable"));
        if (t->outputs & SERIAL_RTS_CTS) {
            /* A quarantined port blocks I/O, not local transfer completion. */
            if (t->transfer) { transfer_drain(t); transfer_finish(t, 0); }
            else xm_finish_if_done(t, 0);
            return;
        }
    }
    if (t->call==SERIAL_CALL_ONLINE && t->ops.status) {
        if (t->status.modem & 0x80) t->carrier_seen=1;
        else if (t->carrier_seen) { call_fail(t,_("Modem: NO CARRIER")); return; }
    }
    /* Hardware backpressure is not a lost packet. Keep protocol timers still
     * while bytes wait for CTS, including bytes already queued in the driver. */
    if ((t->outputs & SERIAL_RTS_CTS) && !(t->status.modem & 0x10)) elapsed_ms = 0;
    uint8_t buffer[512]; int n=0, rounds = 0;
    if(t->transfer)transfer_drain(t);
    while ((!t->transfer || t->transfer->out_length<2000) && rounds++ < 8 && (n = t->ops.read(t->ops.ctx, buffer, sizeof(buffer))) > 0) {
        t->received += (uint64_t)n;
        if (t->xm_active) {
            size_t used = 0;
            while (used < (size_t)n) {
                if(t->transfer) {
                    size_t took=transfer_input(t->transfer,buffer+used,(size_t)n-used);
                    transfer_drain(t);
                    if(!took)break;
                    used+=took;continue;
                }
                size_t took = xmodem_input(&t->xm, buffer + used, (size_t)n - used);
                uint8_t out[XMODEM_OUT]; size_t m;
                while ((m = xmodem_take(&t->xm, out, sizeof(out))) > 0) { if (queue_bytes(t, out, m) < m) break; }
                if (!took) break;
                used += took;
            }
        } else automatic_input(t, buffer, (size_t)n);
        if (n < (int)sizeof(buffer)) break;
    }
    if (n < 0) { snprintf(t->message, sizeof(t->message), _("The port reported a read error")); }
    if(t->transfer) {
        transfer_tick(t->transfer,elapsed_ms);transfer_drain(t);
        if(!t->transfer->state)snprintf(t->transfer->message,sizeof(t->transfer->message),t->xm_sending ? _("Sending %u bytes") : _("Receiving %u bytes"),t->transfer->position);
        transfer_finish(t,elapsed_ms);
    }
    else if (t->xm_active) {
        xmodem_tick(&t->xm, elapsed_ms);
        uint8_t out[XMODEM_OUT]; size_t m;
        while (t->tx_count + 256 < SERIAL_TX && (m = xmodem_take(&t->xm, out, 256)) > 0) queue_bytes(t, out, m);
        xm_finish_if_done(t, elapsed_ms);
    } else if (t->text) {
        while (t->text_at < t->text_length && t->tx_count < SERIAL_TX - 2) {
            uint8_t c = (uint8_t)t->text[t->text_at++];
            if (c == '\n') {   /* line ends go out as a return (and a line feed when asked); a CR LF pair already sent its return */
                int pair = t->text_at >= 2 && t->text[t->text_at - 2] == '\r';
                if (!pair) { c = '\r'; queue_bytes(t, &c, 1); }
                if (t->send_lf) { c = '\n'; queue_bytes(t, &c, 1); }
                continue;
            }
            queue_bytes(t, &c, 1);
            if (t->local_echo) screen_feed(&t->screen, &c, 1);
        }
        if (t->text_at >= t->text_length) { free(t->text); t->text = NULL; t->text_length = t->text_at = 0; }
    }
    flush_output(t);
    if (t->ops.status) t->ops.status(t->ops.ctx, &t->status);
}
void serial_clear(struct serial_term *t) { screen_clear(&t->screen); t->scroll_back = 0; }
void serial_status_line(const struct serial_term *t, char *out, size_t size)
{
    char fmt[8]; serial_format_text(&t->line, fmt, sizeof(fmt));
    if (t->call==SERIAL_CALL_TAPI) {
        unsigned stage=serial_tapi_stage(t->tapi);
        snprintf(out, size, "%s   COM%u %u %s   %s", t->answering ? _("Waiting for a call") : stage<=TC_STAGE_INIT ? _("Initializing") : _("Calling"),
                 t->port, t->line.baud, fmt, t->message);
        return;
    }
    if (!t->connected) { snprintf(out, size, _("Disconnected   COM%u %u %s%s%s"), t->port, t->line.baud, fmt, t->message[0] ? "   " : "", t->message); return; }
    const char *state=_("Connected");
    snprintf(out, size, "%s   COM%u %u %s   %s %s %s %s   RX %llu  TX %llu%s%s%s%s", state,t->port, t->line.baud, fmt, /* l10n-ignore: modem status line: technical signal names */
             t->outputs & SERIAL_DTR ? "DTR" : "dtr", t->outputs & SERIAL_RTS ? "RTS" : "rts", t->status.modem & 0x10 ? "CTS" : "cts", t->status.modem & 0x20 ? "DSR" : "dsr",
             (unsigned long long)t->received, (unsigned long long)t->transmitted, t->capture ? "   CAPTURE" : "", t->print_capture ? "   PRINT" : "",
             t->xm_active ? "   " : t->message[0] ? "   " : "", t->xm_active ? (t->transfer ? t->transfer->message : t->xm.message) : t->message);
}
