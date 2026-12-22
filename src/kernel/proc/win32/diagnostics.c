/* Bounded process records, virtual I/O, crash facts and desktop mailbox.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h> /* sec-k07 */
#include <ciuki/mm.h>
#include <ciuki/w32_core.h>
#include <ciuki/w32_objects.h>
#include <ciuki/security.h>
#include <ciuki/supervisor.h>
#include <ciuki/sha256.h>
#include "../../probes/play_observer.h"
#include "../../core/lease_perf.h"
#include "paint_profile.h"
#pragma weak play_runtime_diagnostic
#pragma weak play_runtime_exit
#pragma weak play_runtime_shims
#pragma weak w32_image_cache_source_identity /* fx-dllcache2: fixtures without imagecache.c */
#pragma weak w32_image_cache_source_attributes /* fx-peimage round 2, as above */
#pragma weak w32_compat_attributes
#pragma weak w32_changed_wake /* wait.c; fixtures without it model the wait */
struct w32_stub_record {struct w32_stub_record *next;char name[212];};
/* Seven snapshots nearly fill one small-heap allocation; the pointer table and hot
 * counters exist only after a traced process opens its observation window. */
#define TRACE_CHUNK 7u
#define TRACE_CHUNKS ((CIUKI_W32_TRACE_LIMIT+TRACE_CHUNK-1)/TRACE_CHUNK)
#define TRACE_HOT 64u
#define TRACE_LOOKUPS 16u
#include "heap_observation.h"
#include "loader_reads.h"
#include "csym.h"
#define TRACE_HEAP_RESULTS 64u
struct trace_snapshot {
    struct ciuki_w32_trace r;
    uint32_t tid, seq, tick, tick_delta, published, clock, valid, prior, module_base;
    uint64_t ms;
    union {
        struct {uint64_t delta, value, elapsed;};
        struct heap_match match;
        const struct heap_site *site;
    };
    uint32_t module_lookup; /* private text producer, not a public trace event */
};
struct trace_hot { char module[48], symbol[64]; uint64_t calls; };
#define CD_CODE_LIMIT 64u
#define DEVICE_TAIL 16u
#include "gdi_profile.h"
/* Separate tails: a font/resource read storm cannot evict the last control
 * or Secdrv result. All are scalar facts, with no user buffer contents. */
#define DEVICE_KINDS 3u
struct device_operation {
    uint32_t kind,code,command,in,out,result,tid,handle,bytes,duration,answer,written;
    /* Kind-specific scalar aliases keep the bounded dump below its kernel
     * frame guard. CD controls use command/opcode, written/requested and
     * answer/packed sense; file events retain their original fields. */
    union { uint32_t drive; uint32_t sectors; };
    uint64_t ms,offset;
    union { uint64_t file; struct { uint32_t scsi_status, transferred; }; };
};
struct trace_ring {
    struct loader_window reading;
    struct loader_result reads;
    uint32_t read_dropped;
    struct trace_snapshot *chunks[TRACE_CHUNKS];
    /* Preallocated at BEGIN/checkpoint, never allocated by a lookup under
     * the user loader lock. Keep the latest completions, not the first ones. */
    struct trace_snapshot lookups[TRACE_LOOKUPS];
    uint32_t lookup_count, lookup_next;
    uint64_t lookup_dropped;
    struct heap_history history;
    struct trace_snapshot heaps[TRACE_HEAP_RESULTS];
    struct heap_site sites[TRACE_HEAP_RESULTS];
    uint32_t heap_count, heap_next;
    uint64_t heap_dropped;
    struct trace_hot hot[TRACE_HOT];
    uint32_t count, next, hot_count;
    uint64_t overwritten;
};
struct w32_profile_modules {
    bool building;
    unsigned count;
    struct {uint32_t base,bytes;char name[64];} entries[128];
};
/* fx-gtasysinfo: NTDLL's information-class records ("<service>:class-X:
 * status-Y") are kept once per distinct service, class and status, with a
 * count, outside the API record budget: the first one is logged at once,
 * repeats only count, and the process exit prints one summary per entry.
 * Kernel-internal state, not ABI. */
#define W32_PROTECT_CLASSES 48u
struct w32_protect_class {
    uint32_t site,kind,status,count;
    uint64_t first_ms,last_ms;
};
struct w32_diagnostic_state {
    struct w32_stub_record *stubs;
    struct w32_stub_record *demands;
    uint32_t demand_count;
    bool demand_started,demand_overflow;
    bool is5_logged;   /* fx-is5win16: one IS5 fallback record per process */
    bool w16_stop_logged; /* fx-wormsw16: one Win16 host stop record per process */
    uint32_t warnings,suppressed,stub_count,mask,cw;
    uint32_t timestamp,image_size;
    uint32_t startup_stage;
    uint32_t modules;  /* fx-gamesquit round 4: [win32] module records */
    uint32_t winsock;  /* fx-dplaylan round 4: [win32] winsock failure records */
    uint32_t wine;     /* fx-oopcom: [win32] wine records (Wine ERR/FIXME sites) */
    uint32_t wine_text; /* fx-gtad3d: [win32] wine-text records (WineD3D adapter creation) */
    uint32_t texenv,texture_bins;
    uint64_t texture_start;
    uint32_t d3d_query; /* fx-gtad3d round 2: [win32] d3d-query records (IDirect3D8/9 answers) */
    uint32_t d3d_query_reserved; /* fx-gtad3d round 3: deciding answers after the 128 */
    uint32_t dinput; /* fx-gtamenu: [win32] dinput records (DirectInput device calls) */
    uint32_t protect,protect_faults; /* fx-safedisc round 6: [win32] protect records */
    uint32_t protect_access;         /* fx-safedisc round 10: delivered page faults */
    struct w32_protect_class protect_classes[W32_PROTECT_CLASSES]; /* fx-gtasysinfo */
    uint32_t protect_class_count,protect_class_dropped;
    uint32_t cd_codes[CD_CODE_LIMIT],cd_code_count;
    bool cd_suppressed;
    struct device_operation device_tail[DEVICE_KINDS][DEVICE_TAIL];
    uint32_t device_next[DEVICE_KINDS],device_count[DEVICE_KINDS];
    uint64_t device_dropped[DEVICE_KINDS];
    uint32_t trace_state,trace_count,trace_tick,trace_time_valid,trace_tick_valid;
    uint32_t trace_logged;
    bool trace_flushing,exit_checkpointed;
    bool trace_lease; /* fx-gtamenu: a present lease was granted while the window was open */
    uint64_t trace_ms,trace_time[3];
    struct trace_ring *trace_ring;
    struct w32_profile_modules *profile_modules;
    struct w32_paint_slot paints[W32_PAINT_SLOTS];
    struct w32_paint_report paint_reports[W32_PAINT_REPORTS];
    struct w32_gdi_thread gdi[W32_GDI_THREADS];
    struct w32_wait_budget wait_trace[W32_GDI_THREADS];
    uint32_t wait_trace_dropped;
    uint32_t gdi_dropped;
    uint64_t frame_second;
    uint32_t frame_records,frame_dropped;
    uint32_t paint_records,paint_dropped;
    uint64_t paint_second;
    uint32_t ui_dialogs,ui_windows;
    uint32_t refused;
    uint64_t pit_last;
    uint16_t pit_latch;
    uint8_t pit_byte;
    bool configured,crashed,exited,dialog_queued,pit_latched;
};
static void gdi_cost_report(uint32_t pid,const struct w32_gdi_thread *v,uint32_t dropped) {
    static const char *const paths[]={"rows","mono","expand","rop16"};
    for (unsigned k=0;k<W32_GDI_PATHS;k++) {
        const struct w32_gdi_cost *c=&v->costs[k];if (!c->calls) continue;
        w32_log("[gdi32] conversion pid=%u tid=%u path=%s calls=%u user_ms=%llu kernel_ms=%llu wall_ms=%llu max_ms=%llu dropped=%u",
            pid,v->tid,paths[k],c->calls,c->user,c->kernel,c->wall,c->max_wall,dropped);
    }
}
static void wait_report(struct proc_thread *t,uint32_t op,uint32_t object,uint32_t type,
        uint32_t owner,uint32_t expected,uint64_t wall,uint64_t blocked,uint32_t dropped) {
    w32_log("[win32] wait-object pid=%u tid=%u op=%u object=%08x type=%u owner_tid=%u expected=%08x wall_ms=%llu blocked_ms=%llu suppressed=%u",
        t->process->pid,t->tid,op,object,type,owner,expected,wall,blocked,dropped);
}
/* Caller holds the IRQ guard. Entries last as long as the process. */
static struct w32_wait_budget *wait_budget(struct w32_diagnostic_state *s,uint32_t tid,bool create) {
    for (unsigned i=0;i<W32_GDI_THREADS;i++) {
        struct w32_wait_budget *v=&s->wait_trace[i];
        if (!v->tid) {
            if (!create) return 0;
            v->tid=tid;
        }
        if (v->tid==tid) return v;
    }
    return 0;
}
static struct ciuki_w32_fault w32_fault_queue[16];
static unsigned w32_fault_head,w32_fault_count;
static uint32_t w32_fault_session[16];
/* --- sec-k07 (begin): Win32 part of logoff teardown ---
 * Called by PID 1 while a session is CLOSING (after its processes were
 * stopped): pending crash/refusal reports of that session are discarded so
 * no later desktop can read them, and the Win32 objects still bound to the
 * session (named objects, query tokens) are counted; COLLECT keeps the
 * session CLOSING until none remains. Handles/views/waits die with their
 * processes (proc exit), tokens already deny queries once CLOSING. */
unsigned w32_session_revoke(uint32_t session)
{
    if (!session) return 0;
    uint32_t f=irq_save();
    unsigned kept=0,n=w32_fault_count;
    for (unsigned i=0;i<n;i++) {
        unsigned from=(w32_fault_head+i)%16;
        if (w32_fault_session[from]==session) continue;
        unsigned to=(w32_fault_head+kept)%16;
        if (to!=from) { w32_fault_queue[to]=w32_fault_queue[from]; w32_fault_session[to]=w32_fault_session[from]; }
        kept++;
    }
    w32_fault_count=kept;
    unsigned retained=0;
    for (struct w32_object *o=w32_objects;o;o=o->next)
        if (o->security_session==session || (o->type==W32_OBJ_TOKEN && o->u.token.session_id==session)) retained++;
    irq_restore(f);
    return retained;
}
/* --- sec-k07 (end) --- */
static int diag_cmp(const char *a,const char *b){size_t n=strlen(a);return n==strlen(b)?strncmp(a,b,n):1;}
/* The process can checkpoint, end the trace or be torn down while the
 * thread is off CPU. Never retain a ring pointer in a task. */
static struct loader_window *loader_window_for(struct proc_thread *t) {
    if (!t || !t->task || !t->task->w32_loader_reads) return NULL;
    struct w32_diagnostic_state *s = t->process->w32 ? t->process->w32->diagnostics : NULL;
    if (s && s->trace_state == 1 && s->trace_ring && s->trace_ring->reading.sample.tid == t->tid)
        return &s->trace_ring->reading;
    t->task->w32_loader_reads = false;
    return NULL;
}
void w32_loader_read_return(struct proc_thread *t, struct trap_frame *tf) {
    struct loader_window *w = loader_window_for(t);
    if (w) loader_arm(w,t,tf);
}
bool w32_loader_read_trap(struct proc_thread *t, struct trap_frame *tf, uint32_t address) {
    struct loader_window *w = loader_window_for(t);
    return w && loader_restore(w,t,tf,address);
}
static void loader_boundary(struct trace_ring *ring, struct proc_thread *t,
                            const struct trace_snapshot *e, bool heap) {
    struct loader_window *w = &ring->reading;
    const uint32_t *v = e->r.value;
    if (!t->task) return;
    if ((e->module_lookup == 1 || e->module_lookup == 2) && v[7] && !v[1] && !v[2] &&
        loader_ntdll(e->r.symbol)) {
        if (w->sample.tid && w->sample.tid != t->tid) ring->read_dropped++;
        w->sample.tid = t->tid;
        w->sample.start = e->seq;
        w->sample.count = w->sample.missed = w->sample.excluded = 0;
        w->ntdll = v[7];
        w->tick = (uint32_t)g_ticks;
        w->intervals = w->faults = w->pages = w->ranges = 0;
        w->retry = w->pending = w->stepping = false;
        t->task->w32_loader_reads = true;
    } else if (heap && w->sample.tid == t->tid && !e->r.id &&
               e->r.event == CIUKI_W32_TRACE_LEAVE && !diag_cmp(e->r.symbol,"HeapAlloc") && !v[7]) {
        t->task->w32_loader_reads = false;
        if (ring->reads.failure) ring->read_dropped += ring->reads.count + 1;
        memcpy(&ring->reads,&w->sample,__builtin_offsetof(struct loader_result,hits) +
               w->sample.count * sizeof(struct loader_hit));
        ring->reads.failure = e->seq;
        w->sample.tid = 0;
    }
}
static struct w32_diagnostic_state *diag_state(struct process *p){
    if(!p->w32&&w32_process_init(p))return 0;
    if(!p->w32->diagnostics)p->w32->diagnostics=w32_alloc(sizeof(struct w32_diagnostic_state));
    return p->w32->diagnostics;
}
int w32_diagnostic_image(struct process *p,uint32_t stamp,uint32_t size){
    struct w32_diagnostic_state *s=diag_state(p);if(!s)return -ENOMEM;s->timestamp=stamp;s->image_size=size;return 0;
}
static void diag_name(char *out,unsigned cap,const char *name){
    const char *base=name?name:"unknown";
    for(const char *p=base;*p;p++)if(*p=='/'||*p=='\\')base=p+1;
    unsigned n=0;for(;base[n]&&n+1<cap;n++){
        unsigned c=(uint8_t)base[n];out[n]=(char)((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='_'||c=='-'||c=='@'||c=='?'||c=='$'||c==':'||c=='~'?c:'_');
    }out[n]=0;
}
static void diag_path(char out[260],const char *path){
    unsigned n=0;for(;path[n]&&n<259;n++){unsigned c=(uint8_t)path[n];
        out[n]=(char)((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='_'||c=='-'||c=='/'||c=='\\'||c==':'?c:'_');}
    out[n]=0;
}
/* fx-safedisc round 10: '~' too, the first character of the temporary
 * modules GetTempFileName names with a "~df"/"~de" prefix (~df394b.tmp). */
static bool diag_token(const char *s){
    if(!*s)return false;
    for(;*s;s++){unsigned c=(uint8_t)*s;if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='_'||c=='-'||c=='!'||c=='@'||c=='?'||c=='$'||c==':'||c=='#'||c=='~'))return false;}
    return true;
}
/* fx-gtad3d round 2 (review r1 finding 1): the WineD3D adapter-creation
 * messages a wine-text record may name. ntdll sends the sanitized text of
 * an ERR or WARN from one of these sites (sdk/win32/ntdll/wine_debug.c
 * wine_text_sites, wine_text_record); the kernel prints a line of this
 * table, never the text it received, so the record carries no program or
 * user data: a program cannot make WineD3D print its own text through
 * these messages, and the one string conversion of a message (an output's
 * device name, a GL version string, a float) is matched, not printed.
 * Each line is ntdll's form of the message (characters outside
 * [A-Za-z0-9_.-] as one '_', trailing '_' removed) with '#' for a decimal
 * conversion (%d, %u), '$' for a hexadecimal one (%x, %#lx, %p, with or
 * without 0x) and '*' for a string or floating-point one together with the
 * separators around it. The table is every ERR and WARN of those sites on
 * the d3d and winediag channels in the Wine 9 source vendored in
 * third_party/wine9-d3d with the platform patch applied;
 * tests/host/win32/diagnostics/test_diagnostics.py WineTextTableTests
 * derives it from that source and compares. A line has at most one '*' and
 * three numbers (the matcher's bounds). */
enum{WT_WARN=0,WT_ERR=1};
enum{WT_D3D=0,WT_WINEDIAG=1};
struct wine_text_line{const char *function,*message;uint8_t cls,channel;};
static const struct wine_text_line wine_text_lines[]={
    /* BEGIN wine-text table */
    {"wined3d_create","Failed_to_allocate_wined3d_object_memory.",WT_ERR,WT_D3D},
    {"wined3d_create","Failed_to_initialize_wined3d_object_hr_$.",WT_WARN,WT_D3D},
    {"wined3d_init","Failed_to_create_adapter.",WT_WARN,WT_D3D},
    {"wined3d_init","Failed_to_create_the_3D_add-in_board_s_adapter.",WT_WARN,WT_D3D},
    {"wined3d_driver_info_init","Failed_to_get_OS_version_reporting_2000_XP.",WT_ERR,WT_D3D},
    {"wined3d_driver_info_init","Failed_to_get_global_memory_status.",WT_ERR,WT_D3D},
    {"wined3d_driver_info_init","No_driver_version_info_found_for_device_$_$_driver_model_$.",WT_ERR,WT_D3D},
    {"wined3d_adapter_create_output","Failed_to_initialise_output*hr_$.",WT_ERR,WT_D3D},
    {"wined3d_caps_gl_ctx_create","Failed_to_create_a_window.",WT_ERR,WT_D3D},
    {"wined3d_caps_gl_ctx_create","Failed_to_create_default_context_for_capabilities_initialization.",WT_WARN,WT_D3D},
    {"wined3d_caps_gl_ctx_create","Failed_to_find_a_suitable_pixel_format.",WT_ERR,WT_D3D},
    {"wined3d_caps_gl_ctx_create","Failed_to_get_a_DC.",WT_ERR,WT_D3D},
    {"wined3d_caps_gl_ctx_create","Failed_to_make_caps_GL_context_current.",WT_ERR,WT_D3D},
    {"wined3d_caps_gl_ctx_create","Failed_to_restore_previous_GL_context.",WT_ERR,WT_D3D},
    {"wined3d_caps_gl_ctx_create_attribs","Failed_to_delete_new_context_last_error_$.",WT_ERR,WT_D3D},
    {"wined3d_caps_gl_ctx_create_attribs","Failed_to_delete_old_context_last_error_$.",WT_ERR,WT_D3D},
    {"wined3d_caps_gl_ctx_create_attribs","Failed_to_make_new_context_current_last_error_$.",WT_ERR,WT_D3D},
    {"wined3d_caps_gl_ctx_destroy","Failed_to_disable_caps_GL_context.",WT_ERR,WT_D3D},
    {"wined3d_caps_gl_ctx_destroy","Failed_to_restore_previous_GL_context.",WT_ERR,WT_D3D},
    {"wined3d_caps_gl_ctx_destroy","wglDeleteContext_$_failed_last_error_$.",WT_ERR,WT_D3D},
    {"wined3d_parse_gl_version","Invalid_OpenGL_major_version_#.",WT_ERR,WT_D3D},
    {"wined3d_parse_gl_version","Invalid_OpenGL_version_string*.",WT_ERR,WT_D3D},
    {"wined3d_adapter_gl_init","Couldn_t_create_an_OpenGL_#.#_context_trying_fallback_to_a_lower_version.",WT_WARN,WT_D3D},
    {"wined3d_adapter_gl_init","Disabling_ARB_texture_storage_because_fragment_pipe_doesn_t_support_colour-keying.",WT_WARN,WT_D3D},
    {"wined3d_adapter_gl_init","Failed_to_get_a_GL_context_for_adapter_$.",WT_ERR,WT_D3D},
    {"wined3d_adapter_gl_init","Failed_to_initialize_GL_caps_for_adapter_$.",WT_ERR,WT_D3D},
    {"wined3d_adapter_gl_init","Failed_to_initialize_GL_format_info.",WT_ERR,WT_D3D},
    {"wined3d_adapter_gl_init","No_suitable_pixel_formats_found.",WT_WARN,WT_D3D},
    {"wined3d_adapter_gl_init","Requested_invalid_GL_version_#.#.",WT_ERR,WT_WINEDIAG},
    {"wined3d_adapter_gl_init","You_are_using_the_backbuffer_for_offscreen_rendering._This_is_unsupported_and_will_be_removed_in_a_future_version.",WT_ERR,WT_WINEDIAG},
    {"wined3d_adapter_init_gl_caps","Card_$_$_not_found_in_driver_DB.",WT_ERR,WT_D3D},
    {"wined3d_adapter_init_gl_caps","Disabling_APPLE_ycbcr_422_because_of_ARB_texture_storage.",WT_ERR,WT_D3D},
    {"wined3d_adapter_init_gl_caps","Disabling_ARB_draw_indirect_because_ARB_base_instance_is_not_supported.",WT_WARN,WT_D3D},
    {"wined3d_adapter_init_gl_caps","Disabling_ARB_texture_multisample_because_immutable_storage_is_not_supported.",WT_WARN,WT_D3D},
    {"wined3d_adapter_init_gl_caps","OpenGL_version_#.#_too_low_limiting_GLSL_version_to_1.30.",WT_WARN,WT_D3D},
    {"wined3d_adapter_init_gl_caps","Received_a_NULL_GL_EXTENSIONS.",WT_ERR,WT_D3D},
    {"wined3d_adapter_init_gl_caps","Received_a_NULL_GL_RENDERER.",WT_ERR,WT_D3D},
    {"wined3d_adapter_init_gl_caps","Received_a_NULL_GL_VENDOR.",WT_ERR,WT_D3D},
    {"wined3d_adapter_init_gl_caps","Received_a_NULL_GL_VERSION.",WT_ERR,WT_D3D},
    {"wined3d_adapter_init_gl_caps","Unexpected_device_count_#.",WT_WARN,WT_D3D},
    {"wined3d_adapter_init_gl_caps","WGL_extensions_not_supported.",WT_WARN,WT_D3D},
    {"wined3d_adapter_init_limits","Disabling_ARB_shader_atomic_counters.",WT_WARN,WT_D3D},
    {"wined3d_adapter_init_limits","Graphics_pipeline_sampler_count_#_is_greater_than_combined_sampler_count_#.",WT_WARN,WT_D3D},
    {"wined3d_adapter_init_format_info","Failed_to_allocate_memory.",WT_ERR,WT_D3D},
    {"wined3d_adapter_find_fill_offset","Using_a_filling_convention_fixup_offset_of_-1*.",WT_WARN,WT_D3D},
    {"wined3d_adapter_find_polyoffset_scale","PolygonOffset_scale_factor_detection_failed_using_fallback_value_2_#.",WT_ERR,WT_D3D},
    /* END wine-text table */
};
/* A number at *S: decimal with an optional '-' ('#'), or hexadecimal with
 * an optional 0x ('$'); the longest run of digits. Its value modulo 2^32. */
static bool wine_text_number(const char **s,bool hex,uint32_t *value){
    const char *t=*s;bool negative=false;uint32_t v=0;unsigned digits=0;
    if(hex&&t[0]=='0'&&(t[1]=='x'||t[1]=='X')&&((t[2]>='0'&&t[2]<='9')||(t[2]>='a'&&t[2]<='f')||(t[2]>='A'&&t[2]<='F')))t+=2;
    else if(!hex&&*t=='-')negative=true,t++;
    for(;;t++,digits++){
        unsigned c=(uint8_t)*t,d;
        if(c>='0'&&c<='9')d=c-'0';else if(hex&&c>='a'&&c<='f')d=c-'a'+10;else if(hex&&c>='A'&&c<='F')d=c-'A'+10;else break;
        v=hex?v<<4|d:v*10u+d;
    }
    if(!digits)return false;
    *value=negative?0u-v:v;*s=t;return true;
}
/* TEXT is the table line LINE: literal characters, '#' and '$' numbers
 * (the first three stored in V), '*' any run. Recursion only at '*', one
 * per line: at most the text's length squared steps. */
static bool wine_text_match(const char *line,const char *text,uint32_t v[3],unsigned n){
    for(;*line;line++){
        if(*line=='*'){
            for(const char *s=text;;s++){
                if(wine_text_match(line+1,s,v,n))return true;
                if(!*s)return false;
            }
        }
        if(*line=='#'||*line=='$'){
            uint32_t x;
            if(!wine_text_number(&text,*line=='$',&x))return false;
            if(n<3)v[n]=x;
            n++;continue;
        }
        if(*line!=*text)return false;
        text++;
    }
    return !*text;
}
/* fx-gamesquit round 4: "relocated:PPPPPPPP:BBBBBBBB:SSSSSSSS", the
 * preferred base, actual base and SizeOfImage of a module the loader placed
 * away from its preferred base (eight lower-case hex digits each). */
static bool diag_relocated(const char *s,uint32_t v[3]){
    if(strncmp(s,"relocated",9))return false;s+=9;
    for(unsigned k=0;k<3;k++){
        if(*s++!=':')return false;
        uint32_t n=0;
        for(unsigned i=0;i<8;i++,s++){
            unsigned c=(uint8_t)*s;
            if(c>='0'&&c<='9')n=n<<4|(c-'0');else if(c>='a'&&c<='f')n=n<<4|(c-'a'+10);else return false;
        }
        v[k]=n;
    }
    return !*s;
}
#define W32_DIAG_MODULE_RECORDS 64u
static void diag_module(struct process *p,uint32_t eip,char name[64],uint32_t *base){
    uint32_t ldr=0,next=0;
    if(!p->w32_peb||ua_read(p->memory,&ldr,p->w32_peb+12,4)||ldr>UINT32_MAX-12||
        ua_read(p->memory,&next,ldr+12,4))return;
    for(unsigned n=0;next&&next!=ldr+12&&n<256;n++){
        uint32_t row[13];if(next>UINT32_MAX-sizeof(row)||ua_read(p->memory,row,next,sizeof(row)))return;
        if(eip>=row[6]&&eip-row[6]<row[8]){
            uint32_t wide=row[12];unsigned bytes=row[11]&65535,at=0;
            if(bytes&1||bytes>510||wide>UINT32_MAX-bytes)return;
            for(unsigned i=0;i<bytes/2&&at<63;i++){uint16_t ch;if(ua_read(p->memory,&ch,wide+2*i,2))return;name[at++]=ch>=32&&ch<127?(char)ch:'_';}
            name[at]=0;*base=row[6];return;
        }
        if(next==row[0])return;next=row[0];
    }
}
/* Refresh on the process's own loader/page diagnostic boundary. The
 * profiler worker never faults a foreign/exiting process's loader memory.
 * Publishing COUNT last gives it a completed, kernel-owned module map. */
static void profile_refresh(struct process *p) {
    struct w32_diagnostic_state *s=diag_state(p);
    if (!s || !p->w32_peb) return;
    if (!s->profile_modules) {
        struct w32_profile_modules *fresh=w32_alloc(sizeof(*fresh));
        uint32_t f=irq_save();
        if (!s->profile_modules) {s->profile_modules=fresh;fresh=0;}
        irq_restore(f);
        if (fresh) w32_free(fresh,sizeof(*fresh));
    }
    struct w32_profile_modules *m=s->profile_modules;
    if (!m) return;
    uint32_t f=irq_save();
    if (m->building) {irq_restore(f);return;}
    m->building=true;m->count=0;irq_restore(f);
    uint32_t ldr=0,next=0;unsigned count=0;
    if (ua_read(p->memory,&ldr,p->w32_peb+12,4) || !ldr || ldr>UINT32_MAX-12 ||
        ua_read(p->memory,&next,ldr+12,4)) goto done;
    for (unsigned n=0;next && next!=ldr+12 && n<128;n++) {
        uint32_t row[13];
        if (next>UINT32_MAX-sizeof(row) || ua_read(p->memory,row,next,sizeof(row))) break;
        unsigned bytes=row[11]&65535u;uint32_t wide=row[12];
        if (row[8] && !(bytes&1) && bytes<=510 && wide<=UINT32_MAX-bytes) {
            uint16_t wide_name[63];unsigned chars=bytes/2<63 ? bytes/2 : 63;
            if (chars && !ua_read(p->memory,wide_name,wide,chars*2)) {
                m->entries[count].base=row[6];m->entries[count].bytes=row[8];
                memset(m->entries[count].name,0,64);
                for (unsigned at=0;at<chars;at++) {
                    uint16_t ch=wide_name[at];
                    m->entries[count].name[at]=(ch>32 && ch<127 && ch!='=') ? (char)ch : '_';
                }
                count++;
            }
        }
        if (next==row[0]) break;
        next=row[0];
    }
done:
    f=irq_save();m->count=count;m->building=false;irq_restore(f);
}
bool w32_profile_resolve(uint32_t pid,uint32_t address,char name[64],uint32_t *base) {
    uint32_t f=irq_save();
    struct process *p=proc_find(pid);
    struct w32_diagnostic_state *s=p && p->state==PROC_LIVE && p->w32 ? p->w32->diagnostics : 0;
    const struct w32_profile_modules *m=s ? s->profile_modules : 0;
    bool found=false;
    if (m && !m->building) for (unsigned i=0;i<m->count;i++) {
        if (address>=m->entries[i].base && address-m->entries[i].base<m->entries[i].bytes) {
            memcpy(name,m->entries[i].name,64);*base=m->entries[i].base;found=true;break;
        }
    }
    irq_restore(f);return found;
}
static void demand_lost(struct proc_thread *t,struct w32_diagnostic_state *s){
    if(!s->demand_overflow){s->demand_overflow=true;klog("[win32] demand pid=%u op=overflow",t->process->pid);}
}
/* fx-hlfps: the .csym section of a mapped module (csym.h), read in the
 * process's own context: the section table from the image headers, at most
 * 32 sections. Its address and size, or false. Asked for by the hot list
 * only (at most 8 addresses every 10 s), so the module map keeps its layout
 * and profile_refresh reads no more than before. This code stays after
 * demand_lost, outside the profile_refresh..demand_lost range that host
 * fixtures copy verbatim (tests/host/test_hlmenu6_r12.py,
 * test_hlmenu6_r13.py page_source). */
static bool profile_symbols(struct process *p,uint32_t base,uint32_t bytes,uint32_t *sym,uint32_t *sym_bytes) {
    uint32_t lfanew=0;uint16_t sections=0,optional=0;
    if (bytes<64 || ua_read(p->memory,&lfanew,base+60,4) || lfanew>bytes-24 ||
        ua_read(p->memory,&sections,base+lfanew+6,2) || ua_read(p->memory,&optional,base+lfanew+20,2))
        return false;
    uint32_t table=lfanew+24+optional;
    if (sections>32 || table>bytes || sections*40u>bytes-table) return false;
    for (unsigned i=0;i<sections;i++) {
        uint32_t row[4];char name[8];
        if (ua_read(p->memory,name,base+table+40*i,8) || ua_read(p->memory,row,base+table+40*i+8,16)) return false;
        if (memcmp(name,".csym\0\0\0",8)) continue;
        /* row: VirtualSize, VirtualAddress, SizeOfRawData, PointerToRawData */
        if (row[1]>bytes || row[0]<16 || row[0]>bytes-row[1]) return false;
        struct csym_header h;
        if (ua_read(p->memory,&h,base+row[1],sizeof(h)) || !csym_header_valid(&h,row[0])) return false;
        *sym=base+row[1];*sym_bytes=row[0];return true;
    }
    return false;
}
/* fx-hlfps: the lease profiler's hot list (core/lease_perf.inc) names
 * ADDRESS: its module and base as w32_profile_resolve, and for a module with
 * a .csym table the function and the offset into it. Only in the context of
 * process PID (one of its own system calls): the module's headers and table
 * are read from its own memory, a bounded binary search (csym.h). Any
 * module of the process's loader list that carries a valid .csym section
 * is read, not only the DLLs CiukiOS builds (review r1 finding 3): a
 * program module with one would name its own functions, at most 47
 * sanitized bytes each, in its own [prof-hot] records only.
 * True when the module is known; FUNCTION is empty without a name. */
static int profile_read(void *context,void *dst,uint32_t address,uint32_t bytes) {
    return ua_read(((struct process *)context)->memory,dst,address,bytes);
}
bool w32_profile_symbol(uint32_t pid,uint32_t address,char module[64],uint32_t *base,char function[48],uint32_t *offset) {
    struct proc_thread *t=g_current ? proc_thread_for(g_current) : 0;
    struct process *p=t ? t->process : 0;
    function[0]=0;*offset=0;
    if (!p || p->pid!=pid || p->state!=PROC_LIVE || !p->w32) return false;
    struct w32_diagnostic_state *s=p->w32->diagnostics;
    const struct w32_profile_modules *m=s ? s->profile_modules : 0;
    uint32_t bytes=0,sym=0,sym_bytes=0;bool found=false;
    uint32_t f=irq_save();
    if (m && !m->building) for (unsigned i=0;i<m->count;i++) {
        if (address>=m->entries[i].base && address-m->entries[i].base<m->entries[i].bytes) {
            memcpy(module,m->entries[i].name,64);*base=m->entries[i].base;bytes=m->entries[i].bytes;
            found=true;break;
        }
    }
    irq_restore(f);
    if (!found || !profile_symbols(p,*base,bytes,&sym,&sym_bytes)) return found;
    struct csym_header h;
    if (ua_read(p->memory,&h,sym,sizeof(h)) || !csym_header_valid(&h,sym_bytes)) return true;
    if (!csym_find(profile_read,p,sym,sym_bytes,&h,address-*base,function,offset)) function[0]=0;
    return true;
}
/* fx-gtaperf: recognize the recorded Wine 10 i386 CRT even after relocation.
 * The sample decoder depends on these prologues and epilogues. Refuse an
 * unknown layout. Only a system call of the process may check its PE. */
uint32_t w32_profile_crt(uint32_t pid) {
    struct proc_thread *t=proc_thread_for(g_current);
    const struct process *p=t ? t->process : NULL;
    if(!p || p->pid!=pid || p->state!=PROC_LIVE || !p->w32 || !p->w32->diagnostics) return 0;
    uint32_t base=0,f=irq_save();
    const struct w32_profile_modules *m=p->w32->diagnostics->profile_modules;
    if(m && !m->building) for(unsigned i=0;i<m->count;i++) {
        const char *name=m->entries[i].name;
        unsigned j=0;
        while(j<10 && (name[j]|32)=="msvcrt.dll"[j]) j++;
        if(j==10 && !name[j] && m->entries[i].bytes>=0x4d2b4) {base=m->entries[i].base;break;}
    }
    irq_restore(f);
    if(!base || base>CIUKI_MAIN_STACK_LIMIT-0x4d2b4u) return 0;
    static const struct {uint32_t rva,n;uint8_t code[11];} checks[]={
        {0x48218,10,{0x56,0x57,0x8b,0x7c,0x24,0x0c,0x8b,0x74,0x24,0x10}},
        {0x482ee,7,{0x8b,0x44,0x24,0x0c,0x5f,0x5e,0xc3}},
        {0x48400,7,{0x8b,0x44,0x24,0x0c,0x5f,0x5e,0xc3}},
        {0x4d057,6,{0x0f,0x85,0xbb,0xb1,0xff,0xff}},
        {0x4c180,11,{0x66,0x90,0x55,0x89,0xe5,0x5d,0xe9,0xc5,0x0e,0,0}},
        {0x4ced0,11,{0x66,0x90,0x55,0x89,0xe5,0x53,0x57,0x56,0x83,0xec,0x20}},
        {0x4d03c,8,{0x83,0xc4,0x20,0x5e,0x5f,0x5b,0x5d,0xc3}},
        {0x4d05d,9,{0x55,0x89,0xe5,0x53,0x57,0x56,0x83,0xec,0x1c}},
        {0x4d2ac,8,{0x83,0xc4,0x1c,0x5e,0x5f,0x5b,0x5d,0xc3}},
    };
    for(unsigned i=0;i<sizeof(checks)/sizeof(checks[0]);i++) {
        uint8_t bytes[11];
        if(ua_read(p->memory,bytes,base+checks[i].rva,checks[i].n) ||
           memcmp(bytes,checks[i].code,checks[i].n)) return 0;
    }
    return base;
}
/* R12: the kernel owns the window and total record budget. Binary records
 * never pass through the text observer bridge. No allocation, memory read
 * or clock sampling for an unshimmed/inactive process. */
/* File scope also lets gen_log_schema.py infer the closed event enum. */
/* fx-gtad3d round 2 (review r1 finding 3): the graphics modules whose first
 * bind ends a protection trace (ntdll protect_trace.c handover; the last
 * entry stands for opengl32's ciukigl-*.dll family modules). */
static const char *const trace_graphics[]={"ddraw.dll","wineddraw.dll","d3dim.dll","d3dim700.dll","d3d8.dll",
                                           "d3d9.dll","wined3d.dll","opengl32.dll","ciukigl"};
/* fx-gtad3d round 2: the IDirect3D8/9 queries a d3d-query record names.
 * fx-gtatexconv: then the IDirect3DDevice8 calls d3d8.dll records when they
 * fail (d3d8 device.c and texture.c, third_party/wine9-d3d), TestCooperativeLevel
 * when it is not D3D_OK; each of those is a deciding answer (a failed HRESULT). */
static const char *const d3d_query_apis[]={"GetAdapterCount","GetAdapterIdentifier","GetAdapterModeCount",
    "EnumAdapterModes","GetAdapterDisplayMode","CheckDeviceType","CheckDeviceFormat",
    "CheckDeviceMultiSampleType","CheckDepthStencilMatch","GetDeviceCaps","CreateDevice",
    "CreateTexture","LockRect","BeginScene","Present","Reset","TestCooperativeLevel"};
/* fx-gtamenu: the DirectInput device calls a dinput record names
 * (sdk/win32/input/directinput.c di_record_names). */
static const char *const dinput_apis[]={"CreateDevice","SetDataFormat","SetCooperativeLevel","Acquire",
    "Unacquire","GetDeviceState","GetDeviceData","FirstInput","Pointer"};
static const char *const trace_events[]={"","begin","end","enter","leave","exception","handler","result","gap","trap","context"};
/* R14: a bounded tail, not a first-N cutoff. Snapshot all derived values
 * while the program is still running; flushing never reads its buffers. */
/* fx-gtamenu round 2 (review r1 H1): the dump's sink. w32_log waits for
 * UART room (COM1 at 38400 baud, about 3.8 KB/s: a 512-line dump is about
 * 40 s of wire time); w32_log_nowait never waits, and the sinks then keep
 * only what fits (round 3, review r2 N1). The disk boot log admits a burst
 * into its 64 KB RAM queue (256 slices of 256 bytes, bootlog.h), which the
 * storage writer empties every 250 ms at most, and drops the slices that
 * find it full; the network log copies every line into its own 256 KB
 * queue, dropping its oldest entries; the black box keeps the newest 64 KB
 * of all output; the UART takes only its spare capacity, less the
 * evidence reserve (core/serial.c). A non-waiting burst is therefore kept
 * small (TRACE_LEASE_LINES). Hosted fixtures that supply a single sink
 * fall back to w32_log. */
extern void w32_log_nowait(const char *,...) __attribute__((weak));
typedef void (*trace_log_fn)(const char *,...);
static trace_log_fn trace_sink(bool wait){return wait||!w32_log_nowait?w32_log:w32_log_nowait;}
/* fx-gtamenu round 3 (review r2 N1): the lease dump is one burst of
 * non-waiting lines that never schedules, and the boot log's RAM queue is
 * not emptied while it runs. Round 2's 512 lines (about 193 KB) overflowed
 * the 64 KB queue: BOOT.LOG kept about the oldest 128 lines and dropped the
 * newest, then every protected record until the next storage turn. The
 * newest 64 lines are kept now: the ring line and 63 records or counters.
 * A trace line is at most 628 bytes (3 slices; about 377 bytes, 2 slices,
 * on boot 193), so with the event=lease line the burst takes at most 192
 * of the 256 slices (about 24 KB typical, at most 40 KB), and an empty
 * queue keeps it whole with room for the records that follow it
 * (tests/host/win32/diagnostics/bootlog_lease_test.c). At most
 * TRACE_LEASE_HOT of the lines are call counters, so the records nearest
 * the grant are kept. The ring stays for the exit dump, which writes its
 * newest TRACE_EXIT_LINES through the waiting sink (w32_diagnostic_exit). */
#define TRACE_LEASE_LINES 64u
#define TRACE_LEASE_HOT 16u
static void trace_emit(struct process *p,const struct trace_snapshot *e,trace_log_fn emit){
    struct ciuki_w32_trace r=e->r;const uint32_t *v=r.value;
    uint32_t seq=e->seq,tick=e->tick,tick_delta=e->tick_delta,published=e->published,
        clock=e->clock,valid=e->valid,prior=e->prior;
    if(!e->module_lookup && heap_boundary(&r)){
        if(r.id){
            const struct heap_site *site=e->site;
            const uint32_t *c=site->code;
            emit("[win32] trace pid=%u tid=%u seq=%u event=enter id=%u module=kernel32.dll function=HeapAlloc args=7:%08x:%08x:%08x:00000000 error=%u caller=%08x target=%08x known=1 entry_only=1 tick_ms=%llu regs=%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x live_seq=%u depth=%u returns=%08x:%08x:%08x:%08x code_start=%08x code_bytes=%u code_hex=%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x",
                p->pid,e->tid,seq,r.id,v[0],v[1],v[2],v[9],v[10],v[11],(unsigned long long)e->ms,
                v[14],v[15],v[5],v[6],v[16],v[17],v[18],v[19],v[20],site->live_seq,site->depth,
                site->returns[0],site->returns[1],site->returns[2],site->returns[3],
                site->bytes?v[10]-site->bytes:0,site->bytes,
                c[0],c[1],c[2],c[3],c[4],c[5],c[6],c[7],c[8],c[9],c[10],c[11],c[12],c[13],c[14],c[15]);
            return;
        }
        const struct heap_match *m=&e->match;
        emit("[win32] trace pid=%u tid=%u seq=%u event=%s id=0 module=kernel32.dll function=%s args=%x:%08x:%08x:%08x:%08x result=00000000:%08x error=%u caller=%08x known=1 entry_only=%u tick_ms=%llu peb=%08x history_wrapped=%u alloc_seq=%u alloc_ptr=%08x alloc_bytes=%08x released_seq=%u",
            p->pid,e->tid,seq,trace_events[r.event],r.symbol,v[4],v[0],v[1],v[2],v[3],v[7],v[9],v[10],v[13],
            (unsigned long long)e->ms,v[11],!!(v[5]&HEAP_HISTORY_WRAPPED),
            m->seq,m->ptr,m->bytes,m->released);
        return;
    }
    uint64_t ms=e->ms,delta=e->delta,value=e->value,elapsed=e->elapsed;
    if(e->module_lookup==3){
        emit("[win32] trace pid=%u tid=%u seq=%u event=proc-address api=LdrGetProcedureAddress module=%s function=%s handle=%08x address=%08x status=%08x error=%u ordinal=%u name_flags=%u caller=%08x tick_ms=%llu",
            p->pid,e->tid,seq,r.module,r.symbol,v[0],v[1],v[2],v[3],v[4],v[5],v[6],(unsigned long long)e->ms);
    }else if(e->module_lookup){
        emit("[win32] trace pid=%u tid=%u seq=%u event=module-handle api=%s module=%s name_ptr=%08x handle=%08x status=%08x error=%u name_flags=%u header_state=%u lfanew=%08x image_base=%08x image_size=%08x headers=%08x sections=%u export_rva=%08x export_size=%08x section_align=%08x entry_rva=%08x directories=%u tick_ms=%llu",
            p->pid,e->tid,seq,e->module_lookup==1?"GetModuleHandleA":"LdrGetDllHandle",r.symbol,
            v[0],v[7],v[1],v[9],v[2],v[3],v[14],v[15],v[16],v[17],v[18],v[19],v[20],v[21],v[10],v[11],
            (unsigned long long)ms);
    }else if(r.event==CIUKI_W32_TRACE_ENTER||r.event==CIUKI_W32_TRACE_LEAVE){
        emit("[win32] trace pid=%u tid=%u seq=%u event=%s id=%u module=%s function=%s args=%x:%08x:%08x:%08x:%08x ecx=%08x edx=%08x result=%08x:%08x error=%u caller=%08x target=%08x known=%u entry_only=%u tick_ms=%llu delta_ms=%llu kuser=%u delta_kuser=%u kuser_valid=%u clock=%u valid=%u prior=%u value=%llu delta=%llu",
            p->pid,e->tid,seq,trace_events[r.event],r.id,r.module,r.symbol,v[4],v[0],v[1],v[2],v[3],v[5],v[6],v[8],v[7],v[9],v[10],v[11],v[12],v[13],
            (unsigned long long)ms,(unsigned long long)delta,tick,tick_delta,published,clock,valid?1u:0u,prior,(unsigned long long)value,(unsigned long long)elapsed);
    }else if(r.event==CIUKI_W32_TRACE_CONTEXT){
        emit("[win32] trace pid=%u tid=%u seq=%u event=context code=%08x address=%08x eip=%08x handler=%08x result=%08x changed=%02x segments=%08x:%08x:%08x:%08x:%08x:%08x old_segments=%08x:%08x:%08x:%08x:%08x:%08x x87_hash=%08x:%08x simd_hash=%08x:%08x tick_ms=%llu delta_ms=%llu kuser=%u delta_kuser=%u kuser_valid=%u",
            p->pid,e->tid,seq,v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8],v[9],v[10],v[11],v[12],v[13],v[14],v[15],v[16],v[17],v[18],v[19],v[20],v[21],
            (unsigned long long)ms,(unsigned long long)delta,tick,tick_delta,published);
    }else if(r.event>=CIUKI_W32_TRACE_EXCEPTION&&r.event!=CIUKI_W32_TRACE_GAP){
        const char *clean=r.module; uint32_t base=e->module_base;
        emit("[win32] trace pid=%u tid=%u seq=%u event=%s code=%08x address=%08x module=%s offset=%08x eip=%08x handler=%08x result=%08x changed=%05x regs=%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x debug=%08x:%08x:%08x:%08x:%08x:%08x context=%08x tick_ms=%llu delta_ms=%llu kuser=%u delta_kuser=%u kuser_valid=%u",
            p->pid,e->tid,seq,trace_events[r.event],v[0],v[1],clean,v[1]-base,v[2],v[3],v[4],v[5],
            v[6],v[7],v[8],v[9],v[10],v[11],v[12],v[13],v[14],v[15],v[16],v[17],v[18],v[19],v[20],v[21],
            (unsigned long long)ms,(unsigned long long)delta,tick,tick_delta,published);
    }else if(r.event==CIUKI_W32_TRACE_GAP){
        emit("[win32] trace pid=%u tid=%u seq=%u event=gap reason=%u tick_ms=%llu delta_ms=%llu kuser=%u delta_kuser=%u kuser_valid=%u",
            p->pid,e->tid,seq,v[0],(unsigned long long)ms,(unsigned long long)delta,tick,tick_delta,published);
    }else if(r.event==CIUKI_W32_TRACE_END){
        emit("[win32] trace pid=%u tid=%u seq=%u event=end records=%u tick_ms=%llu delta_ms=%llu kuser=%u delta_kuser=%u kuser_valid=%u",
            p->pid,e->tid,seq,seq,(unsigned long long)ms,(unsigned long long)delta,tick,tick_delta,published);
    }else{
        emit("[win32] trace pid=%u tid=%u seq=%u event=%s imports=%u lost=%u tick_ms=%llu delta_ms=%llu kuser=%u delta_kuser=%u kuser_valid=%u",
            p->pid,e->tid,seq,trace_events[r.event],v[0],v[1],(unsigned long long)ms,(unsigned long long)delta,tick,tick_delta,published);
    }

}

/* Exact API names, not prefixes that could hide a timing/debug API. These
 * routines have no buffer contents worth recording. Count ENTERs only. */
static bool trace_hot_name(const char *s){
    static const char *const names[]={"memcpy","memmove","memset","memcmp","bzero",
        "RtlMoveMemory","RtlCopyMemory","RtlFillMemory","RtlZeroMemory","RtlCompareMemory",
        "w32_copy","w32_fill","w32_strlen","strlen","strnlen","wcslen","wcsnlen",
        "lstrlen","lstrlenA","lstrlenW","RtlEnterCriticalSection","RtlLeaveCriticalSection",
        "RtlTryEnterCriticalSection","EnterCriticalSection","LeaveCriticalSection","TryEnterCriticalSection"};
    for(unsigned i=0;i<sizeof(names)/sizeof(names[0]);i++)if(!diag_cmp(s,names[i]))return true;
    return false;
}
/* R18: detach a ring before the logger can schedule; no application
 * buffer is read during a flush. Checkpoints share the original 4096-line
 * budget, retaining 1024 lines for the final MessageBox/exit tail (an exit
 * tail writes at most TRACE_EXIT_LINES of them, fx-gtamenu round 4). */
static void trace_ring_free(struct trace_ring *ring){
    if(!ring)return;
    for(unsigned i=0;i<TRACE_CHUNKS;i++)w32_free(ring->chunks[i],TRACE_CHUNK*sizeof(struct trace_snapshot));
    w32_free(ring,sizeof(*ring));
}
struct trace_cursor {
    struct trace_ring *ring;
    uint32_t at, normal, lookup_at, lookups, heap_at, heaps;
};
static const struct trace_snapshot *trace_next(struct trace_cursor *c){
    struct trace_ring *ring=c->ring;
    const struct trace_snapshot *e=c->normal?&ring->chunks[c->at/TRACE_CHUNK][c->at%TRACE_CHUNK]:0;
    unsigned kind=0;
    if(c->lookups&&(!e||ring->lookups[c->lookup_at].seq<e->seq)){
        e=&ring->lookups[c->lookup_at];kind=1;
    }
    if(c->heaps&&(!e||ring->heaps[c->heap_at].seq<e->seq)){
        e=&ring->heaps[c->heap_at];kind=2;
    }
    if(kind==1){c->lookup_at=(c->lookup_at+1)%TRACE_LOOKUPS;c->lookups--;}
    else if(kind==2){c->heap_at=(c->heap_at+1)%TRACE_HEAP_RESULTS;c->heaps--;}
    else {c->at=(c->at+1)%CIUKI_W32_TRACE_LIMIT;c->normal--;}
    return e;
}
/* Up to 2048 distinct loader offsets must fit the normal 512-line
 * checkpoint together with the lookup, failed call and device tail.
 * The schema accepts numeric tuples. Each pair is kind:index (16 bits
 * each in the first word), then byte offset. Unused pairs are zero. */
static void loader_batch(uint32_t pid, const struct loader_result *r, unsigned first, unsigned count, trace_log_fn emit) {
    uint32_t v[16]={0};
    for(unsigned i=0;i<count;i++) {
        const struct loader_hit *h=&r->hits[first+i];
        v[2*i]=((uint32_t)h->kind<<16)|h->index;
        v[2*i+1]=h->offset;
    }
    emit("[win32] trace pid=%u tid=%u event=loader-batch lookup_seq=%u count=%u reads=%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x:%08x",
            pid,r->tid,r->start,count,v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8],v[9],v[10],v[11],v[12],v[13],v[14],v[15]);
}
static void trace_dump(struct process *p,struct w32_diagnostic_state *s,struct trace_ring *ring,const char *reason,uint32_t lines,
                       trace_log_fn emit){
    /* A checkpoint and process exit can reach this with allowances sampled
     * before either dump. Reserve against the live counter atomically. */
    uint32_t flags=irq_save(),remaining=CIUKI_W32_TRACE_LIMIT-s->trace_logged;
    if(lines>remaining)lines=remaining;
    if(!lines){irq_restore(flags);return;}
    struct device_operation operations[DEVICE_KINDS*DEVICE_TAIL];unsigned ops=0;
    uint64_t device_dropped[DEVICE_KINDS];memcpy(device_dropped,s->device_dropped,sizeof(device_dropped));
    if(!diag_cmp(reason,"nonzero-exit")||!diag_cmp(reason,"exit")){
        /* Reserve newest entries fairly even at the last few log lines. */
        for(unsigned age=0;age<DEVICE_TAIL&&ops+1<lines;age++)
            for(unsigned k=0;k<DEVICE_KINDS&&ops+1<lines;k++)if(age<s->device_count[k])
                operations[ops++]=s->device_tail[k][(s->device_next[k]+DEVICE_TAIL-1-age)%DEVICE_TAIL];
        for(unsigned k=0;k<DEVICE_KINDS;k++){
            unsigned kept=0;for(unsigned n=0;n<ops;n++)kept+=operations[n].kind==k+1;
            device_dropped[k]+=s->device_count[k]-kept;
        }
    }
    uint32_t hot=ring->hot_count;
    if(!diag_cmp(reason,"lease")&&hot>TRACE_LEASE_HOT)hot=TRACE_LEASE_HOT; /* the records nearest the grant first */
    if(hot>lines-1-ops)hot=lines-1-ops;
    uint32_t budget=lines-1-hot-ops,count=ring->count+ring->lookup_count+ring->heap_count;
    const struct loader_result *reads=&ring->reads;
    uint32_t stride=reads->count>budget/2 ? 8 : 1;
    uint32_t read_lines=reads->failure ? (reads->count+stride-1)/stride+1 : 0;
    if(read_lines>budget)read_lines=budget;
    budget-=read_lines;
    uint32_t omitted=count>budget?count-budget:0;
    count-=omitted;
    struct trace_cursor cursor={ring,
        (ring->next+CIUKI_W32_TRACE_LIMIT-ring->count)%CIUKI_W32_TRACE_LIMIT,ring->count,
        (ring->lookup_next+TRACE_LOOKUPS-ring->lookup_count)%TRACE_LOOKUPS,ring->lookup_count,
        (ring->heap_next+TRACE_HEAP_RESULTS-ring->heap_count)%TRACE_HEAP_RESULTS,ring->heap_count};
    /* Merge by sequence so the separate allocation-free tail keeps the
     * original ordering, including when a dump retains only its last lines. */
    for(unsigned n=0;n<omitted;n++)trace_next(&cursor);
    uint32_t lookup_omitted=ring->lookup_count-cursor.lookups,heap_omitted=ring->heap_count-cursor.heaps;
    /* Reserve the lines before the first potentially scheduling log call. */
    s->trace_logged+=1+count+hot+ops+read_lines;
    irq_restore(flags);
    emit("[win32] trace pid=%u event=ring records=%u overwritten=%llu hot=%u reason=%s module_records=%u module_dropped=%llu heap_records=%u heap_dropped=%llu cd_dropped=%llu secdrv_dropped=%llu file_dropped=%llu",
        p->pid,count,(unsigned long long)(ring->overwritten+omitted-lookup_omitted-heap_omitted),hot,reason,
        cursor.lookups,(unsigned long long)(ring->lookup_dropped+lookup_omitted),
        cursor.heaps,(unsigned long long)(ring->heap_dropped+heap_omitted),
        (unsigned long long)device_dropped[0],(unsigned long long)device_dropped[1],(unsigned long long)device_dropped[2]);
    for(unsigned n=0;n<count;n++)trace_emit(p,trace_next(&cursor),emit);
    if(read_lines){
        uint32_t emitted=(read_lines-1)*stride;
        if(emitted>reads->count)emitted=reads->count;
        static const char *const structures[]={"PEB","PEB_LDR_DATA","LDR_ENTRY","NTDLL_ENTRY","PE_HEADER","NTDLL_HEADER",
            "NTDLL_DOS","NTDLL_NT","NTDLL_SECTION","NTDLL_EXPORT","NTDLL_EAT","NTDLL_NAMES","NTDLL_ORDINALS",
            "NTDLL_NAME","NTDLL_DLL_NAME"};
        emit("[win32] trace pid=%u tid=%u event=loader-window lookup_seq=%u failure_seq=%u samples=%u missed=%u dropped=%u excluded=%u",
                p->pid,reads->tid,reads->start,reads->failure,emitted,reads->missed,
                ring->read_dropped+reads->count-emitted,reads->excluded);
        for(unsigned n=0;n<emitted;n+=stride) {
            if(stride>1) {
                loader_batch(p->pid,reads,n,emitted-n<stride?emitted-n:stride,emit);
                continue;
            }
            const struct loader_hit *h=&reads->hits[n];
            if(h->kind==READ_SECTION || (h->kind>=READ_EAT && h->kind<=READ_NAME))
                emit("[win32] trace pid=%u tid=%u event=loader-read lookup_seq=%u structure=%s offset=%08x index=%u",
                        p->pid,reads->tid,reads->start,structures[h->kind],h->offset,(unsigned)h->index);
            else
                emit("[win32] trace pid=%u tid=%u event=loader-read lookup_seq=%u structure=%s offset=%08x",
                        p->pid,reads->tid,reads->start,structures[h->kind],h->offset);
        }
    }
    for(unsigned n=0;n<hot;n++){
        struct trace_hot *h=&ring->hot[n];
        emit("[win32] trace pid=%u event=count module=%s function=%s calls=%llu",
            p->pid,h->module,h->symbol,(unsigned long long)h->calls);
    }
    for(unsigned n=0;n<ops;n++){
        const struct device_operation *o=&operations[n];
        /* w32_now is raw PIT ticks. Use the API trace's clock here too;
         * mixing them can reverse the apparent order of nearby events. */
        unsigned long long ms=w32_shared_ms(o->ms),raw=o->ms;
        if(o->kind==3)
            emit("[win32] trace pid=%u event=optical-file tid=%u api=%s handle=%08x drive=%u file_id=%llu offset=%llu requested=%u bytes=%u result=%u ms=%u tick_ms=%llu raw_tick=%llu",
                p->pid,o->tid,o->command==W32_F_READ?"ReadFile":"SetFilePointer",o->handle,o->drive,
                (unsigned long long)o->file,(unsigned long long)o->offset,o->in,o->bytes,o->result,o->duration,ms,raw);
        else if(o->kind==1 && (o->code==0x2403e || o->code==0x4d004 || o->code==0x4d014))
            emit("[win32] trace pid=%u event=operation device=cdrom code=%08x command=%08x in=%u out=%u result=%u tick_ms=%llu tid=%u handle=%08x bytes=%u ms=%u offset=%llu sectors=%u requested=%u transferred=%u scsi_status=%08x sense_bytes=%u key=%02x asc=%02x ascq=%02x raw_tick=%llu",
                p->pid,o->code,o->command,o->in,o->out,o->result,ms,o->tid,o->handle,o->bytes,o->duration,
                (unsigned long long)o->offset,o->sectors,o->written,o->transferred,o->scsi_status,
                o->answer>>24,(o->answer>>16)&15,(o->answer>>8)&255,o->answer&255,raw);
        else
            emit("[win32] trace pid=%u event=operation device=%s code=%08x command=%08x in=%u out=%u result=%u tick_ms=%llu tid=%u handle=%08x bytes=%u ms=%u written=%u driver_value=%08x raw_tick=%llu",
                p->pid,o->kind==1?"cdrom":"secdrv",o->code,o->command,o->in,o->out,o->result,ms,
                o->tid,o->handle,o->bytes,o->duration,o->written,o->answer,raw);
    }
}
/* fx-gtad3d round 3 (review r2 finding 2): ntdll sends the hand-over END
 * from bind_imports with the loader lock held (protect_trace.c
 * prepare_imports), so its dump is capped like a checkpoint's (512 lines,
 * the newest kept): through a 38400-baud COM1 the whole remaining budget
 * (about 1,400 lines on boot 187) would hold every other thread of the
 * program at the loader lock for tens of seconds. */
#define TRACE_HANDOVER_LINES 512u
/* fx-gtamenu round 4 (lead decision 2026-12-19): an exit dump runs in PID 1
 * (process.c close_resources from proc_collect, objects.c
 * w32_process_died) and paces at the wire: the whole remaining budget, up
 * to about 4,000 lines (about 1.5 MB, about 6.5 minutes at 3,840 bytes/s),
 * held PID 1 from reaping, security polling and role restarts, and
 * signalled the program's process object only afterwards. Every exit dump
 * (a window still open at exit, or the ring a lease kept) is capped like
 * the hand-over, the newest lines kept: at most 512 lines of at most 629
 * wire bytes, about 84 s of wire time (about 50 s for the boot 193 line
 * shape; tests/host/win32/diagnostics/kernel_test.c exit_dump_bound). */
#define TRACE_EXIT_LINES TRACE_HANDOVER_LINES
static void trace_flush(struct process *p,struct w32_diagnostic_state *s,const char *reason){
    uint32_t flags=irq_save();
    if(s->trace_state!=1 || !s->trace_ring){irq_restore(flags);return;}
    s->trace_state=2;
    struct trace_ring *ring=s->trace_ring;
    uint32_t remaining=CIUKI_W32_TRACE_LIMIT-s->trace_logged;
    if(!diag_cmp(reason,"handover")&&remaining>TRACE_HANDOVER_LINES)remaining=TRACE_HANDOVER_LINES;
    if(!diag_cmp(reason,"lease")&&remaining>TRACE_LEASE_LINES)remaining=TRACE_LEASE_LINES;
    if(!diag_cmp(reason,"exit")&&remaining>TRACE_EXIT_LINES)remaining=TRACE_EXIT_LINES;
    irq_restore(flags);
    trace_dump(p,s,ring,reason,remaining,trace_sink(diag_cmp(reason,"lease")!=0));
}
static void trace_checkpoint(struct process *p,struct w32_diagnostic_state *s,const char *reason){
    bool decision=!diag_cmp(reason,"nonzero-exit")&&!s->exit_checkpointed;
    uint32_t ceiling=CIUKI_W32_TRACE_LIMIT-(decision?512:1024);
    if(s->trace_state!=1 || s->trace_flushing || s->trace_logged>=ceiling)return;
    struct trace_ring *fresh=w32_alloc(sizeof(*fresh));
    if(!fresh)return; /* optional diagnostics must not affect program behavior */
    uint32_t flags=irq_save();
    if(s->trace_state!=1 || s->trace_flushing || s->trace_logged>=ceiling){
        irq_restore(flags);trace_ring_free(fresh);return;
    }
    struct trace_ring *frozen=s->trace_ring;
    fresh->history=frozen->history;
    s->trace_ring=fresh;s->trace_flushing=true;
    if(decision)s->exit_checkpointed=true;
    uint32_t lines=ceiling-s->trace_logged;
    if(lines>512)lines=512;
    irq_restore(flags);
    trace_dump(p,s,frozen,reason,lines,trace_sink(true));
    trace_ring_free(frozen);
    s->trace_flushing=false;
}
/* Fixed standard fields only; no page-in, reservation, allocation or wait.
 * States: 0 no handle, 1 unreadable DOS, 2 invalid DOS, 3 unreadable NT,
 * 4 invalid NT/PE32, 5 readable PE32. Never dereference a caller pointer. */
static void lookup_header(struct process *p,uint32_t v[22]){
    uint32_t base=v[7];if(!base)return;
    uint8_t dos[64],nt[128];v[3]=1;
    if(base>UINT32_MAX-sizeof(dos)||ua_user_read_resident(p->memory,dos,base,sizeof(dos)))return;
    v[3]=2;if(dos[0]!='M'||dos[1]!='Z')return;
    uint32_t off;memcpy(&off,dos+60,4);v[14]=off;v[3]=3;
    if(off>UINT32_MAX-base||base+off>UINT32_MAX-sizeof(nt)||ua_user_read_resident(p->memory,nt,base+off,120))return;
    v[3]=4;
    uint16_t machine,magic,olen,sections;uint32_t signature;
    memcpy(&signature,nt,4);memcpy(&machine,nt+4,2);memcpy(&sections,nt+6,2);
    memcpy(&olen,nt+20,2);memcpy(&magic,nt+24,2);
    if(off<64||signature!=0x4550||machine!=0x14c||magic!=0x10b||olen<96)return;
    v[4]=olen; /* length to the section table after the optional header */
    memcpy(&v[15],nt+52,4);memcpy(&v[16],nt+80,4);memcpy(&v[17],nt+84,4);v[18]=sections;
    memcpy(&v[21],nt+56,4);memcpy(&v[10],nt+40,4);memcpy(&v[11],nt+116,4);
    if(v[11]){
        if(olen<104)return;
        v[3]=3;if(ua_user_read_resident(p->memory,nt+120,base+off+120,8))return;
        memcpy(&v[19],nt+120,4);memcpy(&v[20],nt+124,4);
    }
    v[3]=5;
}
static void trace_record_impl(struct proc_thread *t,struct ciuki_w32_diagnostic *a,unsigned lookup){
    struct process *p=t->process;
    struct w32_diagnostic_state *s=p->w32?p->w32->diagnostics:0;
    a->status=CIUKI_W32_TRACE_OFF;
    if(!s||!p->w32->secdrv)return;
    struct ciuki_w32_trace r;memcpy(&r,a->payload,sizeof(r));
    bool heap=!lookup && heap_boundary(&r);
    if(r.event<CIUKI_W32_TRACE_BEGIN||r.event>CIUKI_W32_TRACE_CONTEXT)return;
    if(r.event==CIUKI_W32_TRACE_BEGIN){
        if(s->trace_state)return;
        struct trace_ring *ring=w32_alloc(sizeof(*ring));
        if(s->trace_state){w32_free(ring,sizeof(*ring));return;}
        if(!ring){s->trace_state=2;w32_log("[win32] trace pid=%u event=unavailable reason=memory",p->pid);return;}
        s->trace_ring=ring;s->trace_state=1;
    }
    if(s->trace_state!=1)return;
    /* fx-gtamenu: the game's first full-screen frame ends the window (see
     * w32_trace_lease); the next record of any of its threads ends it and
     * is answered OFF, never the display's grant path. Round 2 (review r1
     * H1): that thread can be the game's render thread, which the
     * display's 10 s first-frame watchdog guards (display_present.c), or
     * hold the loader lock, so the line and the capped dump use the
     * non-waiting sink, which keeps only what each sink has room for.
     * Round 3 (review r2 N1): the dump is the newest TRACE_LEASE_LINES,
     * which fit the boot log's RAM queue; the ring is kept, and the exit
     * dump writes its newest TRACE_EXIT_LINES (round 4) through the
     * waiting sink. The UART takes only its spare capacity. Review r1 L2:
     * a checkpoint dumping its frozen ring does not defer the end (ntdll
     * stops at the OFF answer, so no later record would end the kernel's
     * side); the lease dumps the fresh ring, as a hand-over END does. */
    if(s->trace_lease){
        trace_sink(false)("[win32] trace pid=%u tid=%u event=lease",p->pid,t->tid);
        trace_flush(p,s,"lease");
        return;
    }
    struct trace_ring *ring=s->trace_ring;
    a->status=CIUKI_W32_TRACE_ON;
    if(!lookup&&(r.event==CIUKI_W32_TRACE_ENTER||r.event==CIUKI_W32_TRACE_LEAVE)&&trace_hot_name(r.symbol)){
        if(r.event==CIUKI_W32_TRACE_LEAVE)return;
        for(unsigned n=0;n<ring->hot_count;n++){
            struct trace_hot *h=&ring->hot[n];
            if(!diag_cmp(h->module,r.module)&&!diag_cmp(h->symbol,r.symbol)){
                if(h->calls!=UINT64_MAX)h->calls++;return;
            }
        }
        if(ring->hot_count<TRACE_HOT){
            struct trace_hot *h=&ring->hot[ring->hot_count++];
            memcpy(h->module,r.module,sizeof(h->module));memcpy(h->symbol,r.symbol,sizeof(h->symbol));h->calls=1;return;
        }
        /* An unexpectedly broad import set keeps ordinary records instead
         * of silently dropping a function when the counter table is full. */
    }
    struct trace_snapshot e={.r=r,.tid=t->tid,.clock=3,.module_lookup=lookup};
    uint32_t *v=e.r.value;
    struct heap_match match={0};
    struct heap_site site={0};
    bool origin=false;
    if(heap && r.id){
        origin=heap_origin(t,&ring->history,v,&site);
        /* Medium-sized nonmatches keep the ordinary numeric ENTER only. */
        if(!origin)memset(v+14,0,8*sizeof(*v));
    }else if(heap){
        /* After an oversized failure keep the associated teardown even
         * when unrelated heaps generate many frees in the exit window. */
        if(r.symbol[4]=='F' && ring->history.focus && v[0]!=ring->history.focus){
            ring->heap_dropped++;
            return;
        }
        match=heap_observe(&ring->history,&e.r,s->trace_count+1);
    }
    if(lookup && lookup<=2)lookup_header(p,v);
    if(lookup){ /* private scalar completions never enter clock/user reads */ }
    else if(r.event==CIUKI_W32_TRACE_LEAVE&&!diag_cmp(r.module,"kernel32.dll")&&!diag_cmp(r.symbol,"GetTickCount")){e.clock=0;e.value=v[7];e.valid=1;}
    else if(r.event==CIUKI_W32_TRACE_LEAVE&&!diag_cmp(r.module,"winmm.dll")&&!diag_cmp(r.symbol,"timeGetTime")){e.clock=1;e.value=v[7];e.valid=1;}
    else if(r.event==CIUKI_W32_TRACE_LEAVE&&((!diag_cmp(r.module,"kernel32.dll")&&!diag_cmp(r.symbol,"QueryPerformanceCounter")&&v[7])||
            (!diag_cmp(r.module,"ntdll.dll")&&!diag_cmp(r.symbol,"NtQueryPerformanceCounter")&&!v[7]))){
        e.clock=2;e.valid=(v[4]&1)&&v[0]<=UINT32_MAX-8&&!ua_read(p->memory,&e.value,v[0],8);
    }
    if(r.event>=CIUKI_W32_TRACE_EXCEPTION&&r.event!=CIUKI_W32_TRACE_GAP&&r.event!=CIUKI_W32_TRACE_CONTEXT){
        char module[64]="unknown";diag_module(p,v[1],module,&e.module_base);
        memset(e.r.module,0,sizeof(e.r.module));diag_name(e.r.module,sizeof(e.r.module),module);
    }
    /* Allocate outside IRQ masking; recheck the window after every possible
     * scheduling point. The kernel is UP and non-preemptive between them. */
    if(s->trace_state!=1)return;
    ring=s->trace_ring;
    unsigned chunk=ring->next/TRACE_CHUNK;
    if(!lookup&&!heap&&!ring->chunks[chunk]){
        struct trace_snapshot *page=w32_alloc(TRACE_CHUNK*sizeof(*page));
        if(s->trace_state!=1){w32_free(page,TRACE_CHUNK*sizeof(*page));return;}
        if(!page){trace_flush(p,s,"memory");a->status=CIUKI_W32_TRACE_OFF;return;}
        /* A peer may have allocated this chunk while allocation waited. */
        ring=s->trace_ring;
        chunk=ring->next/TRACE_CHUNK;
        if(ring->chunks[chunk])w32_free(page,TRACE_CHUNK*sizeof(*page));else ring->chunks[chunk]=page;
    }
    uint32_t flags=irq_save();
    if(s->trace_state!=1){irq_restore(flags);a->status=CIUKI_W32_TRACE_OFF;return;}
    ring=s->trace_ring;
    e.ms=w32_shared_ms(w32_now());
    if(w32_shared_frame){
        const volatile struct ciuki_w32_kuser *k=P2V(w32_shared_frame);
        uint32_t multiplier=k->tick_count_multiplier;
        if(multiplier&&k->tick_count.high1==k->tick_count.high2){
            uint32_t low=k->tick_count.low,high=(uint32_t)k->tick_count.high1;
            e.tick=(uint32_t)((((uint64_t)low*multiplier)>>24)+(((uint64_t)high*multiplier)<<8));e.published=1;
        }
    }
    e.seq=++s->trace_count;e.delta=e.seq>1?e.ms-s->trace_ms:0;
    e.tick_delta=e.seq>1&&e.published&&s->trace_tick_valid?e.tick-s->trace_tick:0;
    s->trace_ms=e.ms;s->trace_tick=e.tick;s->trace_tick_valid=e.published;
    if(e.clock<3){
        e.prior=(s->trace_time_valid>>e.clock)&1;
        e.elapsed=e.valid&&e.prior?e.value-s->trace_time[e.clock]:0;
        if(e.clock<2)e.elapsed=(uint32_t)e.elapsed;
        if(e.valid){s->trace_time[e.clock]=e.value;s->trace_time_valid|=1u<<e.clock;}
    }
    if(lookup || heap)loader_boundary(ring,t,&e,heap);
    if(lookup){
        ring->lookups[ring->lookup_next]=e;
        ring->lookup_next=(ring->lookup_next+1)%TRACE_LOOKUPS;
        if(ring->lookup_count<TRACE_LOOKUPS)ring->lookup_count++;else ring->lookup_dropped++;
    }else if(heap){
        if(origin){
            ring->sites[ring->heap_next]=site;
            e.site=&ring->sites[ring->heap_next];
        }else if(!r.id)e.match=match;
        ring->heaps[ring->heap_next]=e;
        ring->heap_next=(ring->heap_next+1)%TRACE_HEAP_RESULTS;
        if(ring->heap_count<TRACE_HEAP_RESULTS)ring->heap_count++;else ring->heap_dropped++;
    }else{
        *(&ring->chunks[ring->next/TRACE_CHUNK][ring->next%TRACE_CHUNK])=e;
        ring->next=(ring->next+1)%CIUKI_W32_TRACE_LIMIT;
        if(ring->count<CIUKI_W32_TRACE_LIMIT)ring->count++;else ring->overwritten++;
    }
    irq_restore(flags);
    if(r.event==CIUKI_W32_TRACE_END){
        /* fx-gtad3d round 2 (review r1 finding 3): ntdll ends the window when
         * the game binds its first graphics module (protect_trace.c
         * handover); the module is named from this list, never from the
         * record. */
        int handover=-1;
        if(!diag_cmp(r.symbol,"handover"))
            for(unsigned k=0;k<sizeof(trace_graphics)/sizeof(*trace_graphics)&&handover<0;k++)
                if(!diag_cmp(r.module,trace_graphics[k])||(k==8&&!strncmp(r.module,"ciukigl-",8)))handover=(int)k;
        if(handover>=0&&s->trace_state==1)
            w32_log("[win32] trace pid=%u tid=%u event=handover module=%s",p->pid,t->tid,trace_graphics[handover]);
        trace_flush(p,s,handover>=0?"handover":"end");a->status=CIUKI_W32_TRACE_OFF;
    }
    else if(r.event==CIUKI_W32_TRACE_ENTER && !r.id){
        if(!diag_cmp(r.module,"kernel32.dll")){
            if(!diag_cmp(r.symbol,"CreateProcessA")||!diag_cmp(r.symbol,"CreateProcessW"))trace_checkpoint(p,s,"child");
            else if(!diag_cmp(r.symbol,"FreeLibrary")||!diag_cmp(r.symbol,"FreeLibraryAndExitThread"))trace_checkpoint(p,s,"unload");
            else if(!diag_cmp(r.symbol,"ExitProcess")&&(r.value[4]&1)&&r.value[0])trace_checkpoint(p,s,"nonzero-exit");
        }
    }
}
static void trace_record(struct proc_thread *t,struct ciuki_w32_diagnostic *a){trace_record_impl(t,a,0);}
/* fx-gtamenu: the protection hands over to the game when the game starts
 * its graphics. ntdll ends the window when the first graphics module is
 * bound while it is open (protect_trace.c handover); a game whose graphics
 * module was bound before the protection's first request kept the window
 * open for the rest of its life, and with it one system call for every
 * import call of its modules (two for most) and kernel32's heap boundaries:
 * GTA III's menu ran at 25 frames with about 14800 W32_DIAGNOSTIC calls a
 * second (T23 boot 193). The display grants a full-screen present lease
 * (display_present.c) only to a program that has started its graphics, so
 * a grant to a secdrv process ends an open window as well, whatever the
 * order its modules were bound in. A window that opens after the grant
 * is not ended here. Called by the display after a successful grant, with
 * no display lock held. */
void w32_trace_lease(uint32_t pid){
    uint32_t flags=irq_save();
    struct process *p=proc_find(pid);
    struct w32_diagnostic_state *s=p && p->state==PROC_LIVE && p->w32 && p->w32->secdrv ? p->w32->diagnostics : 0;
    if(s && s->trace_state==1)s->trace_lease=true;
    irq_restore(flags);
}
/* A private observation whose user record is cold must remain visible as a
 * loss, even though its payload cannot be inspected without faulting. */
void w32_observation_lost(struct proc_thread *t,bool heap){
    struct w32_diagnostic_state *s=t->process->w32?t->process->w32->diagnostics:0;
    uint32_t flags=irq_save();
    if(s&&t->process->w32->secdrv&&s->trace_state==1&&s->trace_ring){
        if(heap)s->trace_ring->heap_dropped++;else s->trace_ring->lookup_dropped++;
        /* A missed boundary may itself have closed or replaced the window. */
        if(s->trace_ring->reading.sample.tid==t->tid){
            s->trace_ring->reading.sample.tid=0;
            s->trace_ring->read_dropped++;
            if(t->task)t->task->w32_loader_reads=false;
        }
    }
    irq_restore(flags);
}
void w32_trace_trap(struct proc_thread *t,const struct ciuki_w32_exception *e,const struct ciuki_w32_context *c){
    struct w32_diagnostic_state *s=t->process->w32?t->process->w32->diagnostics:0;
    if(!s||s->trace_state!=1||!t->process->w32->secdrv)return;
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_TRAP};
    r.value[0]=e->code;r.value[1]=e->address;r.value[2]=c->eip;
    const uint32_t registers[]={c->eax,c->ebx,c->ecx,c->edx,c->esi,c->edi,c->ebp,c->esp,c->eflags,
        c->debug[0],c->debug[1],c->debug[2],c->debug[3],c->debug[4],c->debug[5],c->flags};
    memcpy(r.value+6,registers,sizeof(registers));
    struct ciuki_w32_diagnostic a={.kind=CIUKI_W32_DIAG_TRACE};memcpy(a.payload,&r,sizeof(r));trace_record(t,&a);
}
/* fx-safedisc round 6: protection records for the SafeDisc process (shim
 * secdrv@1) and every process it, or a traced process, creates (its cleanup
 * child). They name the API or exception a protection check used, never
 * program or disc bytes. Bounded per process: 256 API records and 128
 * exception records, then one suppressed line each. Never allocates: the
 * state exists once the shim set is configured. */
#define W32_PROTECT_RECORDS 256u
#define W32_PROTECT_FAULTS 128u
/* fx-safedisc round 10: page faults delivered to the program (an access
 * violation or a guard-page exception its own handler may expect) have
 * their own budget, so a run of them never hides the later debug-related
 * exceptions; category "access". */
#define W32_PROTECT_ACCESS 64u
enum {PROTECT_API,PROTECT_FAULT,PROTECT_ACCESS};
bool w32_protect_traced(const struct process *p){return p->w32&&(p->w32->secdrv||p->w32->protect_trace);}
/* Four closed scalar fields, never an application string/buffer. This
 * typed record also survives the public log collector's text redaction. */
static bool device_values(const char *p,const char *const *names,unsigned count,uint32_t *value){
    if(!p)return false;
    for(unsigned n=0;n<count;n++){
        unsigned len=(unsigned)strlen(names[n]);if(strncmp(p,names[n],len))return false;p+=len;
        uint32_t v=0;unsigned digits=0;
        while((*p>='0'&&*p<='9')||(*p>='a'&&*p<='f')){
            if(++digits>8)return false;
            v=(v<<4)|(uint32_t)(*p<='9'?*p-'0':*p-'a'+10);p++;
        }
        if(!digits)return false;value[n]=v;
        if(n+1<count){if(*p++!=':')return false;}else if(*p)return false;
    }
    return true;
}
/* SDK-local grammar over the existing diagnostic transport. Numeric API
 * results and a sanitized basename only, retained in the ordinary tail. */
static void module_lookup_record(struct proc_thread *t,const char *reason,const char *name){
    if(!t->process->w32->secdrv||!diag_token(name)||strlen(name)>=64)return;
    unsigned api=reason[0]=='a'?1:reason[0]=='l'?2:0;
    if(!api||reason[1]!=':')return;
    static const char *const fields[]={"","","","",""};
    uint32_t v[5];if(!device_values(reason+2,fields,5,v)||v[4]>15)return;
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_LEAVE};
    memcpy(r.symbol,name,strlen(name)+1);
    r.value[0]=v[0];r.value[7]=v[1];r.value[1]=v[2];r.value[9]=v[3];r.value[2]=v[4];
    struct ciuki_w32_diagnostic a={.kind=CIUKI_W32_DIAG_TRACE};memcpy(a.payload,&r,sizeof(r));
    trace_record_impl(t,&a,api);
}
/* Private scalar grammar, shared preallocated lookup tail and loss counter.
 * No user-memory access, state allocation, pinning, logging or flush here. */
static void proc_lookup_record(struct proc_thread *t,const char *reason,const char *token){
    if(!t->process->w32->secdrv)return;
    unsigned length=0;
    while(length<48 && token[length] && token[length]!='!')length++;
    if(!length || length==48 || token[length]!='!')return;
    const char *bang=token+length;
    if(!diag_token(bang+1) || strlen(bang+1)>=64)return;
    struct ciuki_w32_trace r={.event=CIUKI_W32_TRACE_LEAVE};
    memcpy(r.module,token,(unsigned)(bang-token));
    if(!diag_token(r.module))return;
    memcpy(r.symbol,bang+1,strlen(bang+1)+1);
    static const char *const fields[]={"","","","","","",""};
    if(!device_values(reason,fields,7,r.value) || r.value[5]>15)return;
    struct ciuki_w32_diagnostic a={.kind=CIUKI_W32_DIAG_TRACE};memcpy(a.payload,&r,sizeof(r));
    trace_record_impl(t,&a,3);
}
static void device_remember(struct w32_diagnostic_state *s,const struct device_operation *op){
    unsigned k=op->kind-1;
    uint32_t flags=irq_save();s->device_tail[k][s->device_next[k]]=*op;
    s->device_next[k]=(s->device_next[k]+1)%DEVICE_TAIL;
    if(s->device_count[k]<DEVICE_TAIL)s->device_count[k]++;else s->device_dropped[k]++;
    irq_restore(flags);
}
/* Internal producer for both file frontends. Caller holds the description's
 * cursor serialization; this copies scalars only, with no allocation/log. */
void w32_protect_file(struct proc_thread *t,uint32_t handle,uint32_t action,uint32_t drive,uint64_t file,
                      uint64_t offset,uint32_t requested,uint32_t bytes,uint32_t error,uint32_t duration){
    struct process *p=t?t->process:0;
    if(!p||!w32_protect_traced(p)||(action!=W32_F_READ&&action!=W32_F_SEEK))return;
    struct w32_diagnostic_state *s=p->w32->diagnostics;if(!s)return;
    struct device_operation op={.kind=3,.command=action,.handle=handle,.drive=drive,.file=file,.offset=offset,
        .in=requested,.bytes=bytes,.result=error,.duration=duration,.ms=w32_now(),.tid=t->tid};
    device_remember(s,&op);
}
/* fx-gtasysinfo: the NTDLL services whose numeric records carry an
 * information class (native.c, sysinfo.c w32_nt_note). */
static const char *const protect_class_sites[]={
    "NtQuerySystemInformation","NtQueryInformationProcess","NtSetInformationThread",
    "NtQueryInformationThread","NtQueryObject"};
#define PROTECT_CLASS_SITES (sizeof(protect_class_sites)/sizeof(protect_class_sites[0]))
/* True when the record was taken by the per-class table: logged once when
 * new, counted when repeated. A full table leaves new keys to the ordinary
 * budget and says so once. */
static bool protect_class_note(struct proc_thread *t,struct w32_diagnostic_state *s,const char *site,const char *detail){
    unsigned k=0;
    while(k<PROTECT_CLASS_SITES&&diag_cmp(site,protect_class_sites[k]))k++;
    static const char *const names[]={"class-","status-"};
    uint32_t v[2];
    if(k==PROTECT_CLASS_SITES||!device_values(detail,names,2,v))return false;
    uint64_t cycles=read_tsc_unserialized(),ms=w32_now();
    uint32_t flags=irq_save();
    unsigned i=0;
    while(i<s->protect_class_count&&(s->protect_classes[i].site!=k||s->protect_classes[i].kind!=v[0]||
          s->protect_classes[i].status!=v[1]))i++;
    bool fresh=false,full=false;
    if(i<s->protect_class_count){
        struct w32_protect_class *c=&s->protect_classes[i];
        if(c->count<UINT32_MAX)c->count++;
        c->last_ms=ms;
    }else if(i<W32_PROTECT_CLASSES){
        s->protect_classes[i]=(struct w32_protect_class){.site=k,.kind=v[0],.status=v[1],.count=1,.first_ms=ms,.last_ms=ms};
        s->protect_class_count++;fresh=true;
    }else{
        full=!s->protect_class_dropped;
        if(s->protect_class_dropped<UINT32_MAX)s->protect_class_dropped++;
    }
    irq_restore(flags);
    if(full)klog("[win32] protect-class pid=%u table=%u full",t->process->pid,W32_PROTECT_CLASSES);
    if(!fresh)return i<W32_PROTECT_CLASSES;
    klog("[win32] protect pid=%u tid=%u site=%s detail=%s tick_ms=%llu shared_ms=%u tsc=%llu",t->process->pid,t->tid,
         protect_class_sites[k],detail,(unsigned long long)ms,(uint32_t)w32_shared_ms(ms),(unsigned long long)cycles);
    return true;
}
static void protect_class_summary(const struct process *p,const struct w32_diagnostic_state *s){
    for(unsigned i=0;i<s->protect_class_count&&i<W32_PROTECT_CLASSES;i++){
        const struct w32_protect_class *c=&s->protect_classes[i];
        klog("[win32] protect-class pid=%u site=%s class=%08x status=%08x count=%u first_ms=%llu last_ms=%llu",
             p->pid,protect_class_sites[c->site<PROTECT_CLASS_SITES?c->site:0],c->kind,c->status,c->count,
             (unsigned long long)c->first_ms,(unsigned long long)c->last_ms);
    }
    if(s->protect_class_dropped)klog("[win32] protect-class pid=%u overflow=%u",p->pid,s->protect_class_dropped);
}
static void protect_note(struct proc_thread *t,unsigned category,const char *site,const char *detail){
    struct process *p=t->process;
    struct w32_diagnostic_state *s=p->w32?p->w32->diagnostics:0;
    bool cd_site=!diag_cmp(site,"nt-cdrom-ioctl");
    if(!s||(!w32_protect_traced(p)&&!(p->w32->nt_version&&cd_site)))return;
    static const char *const cd_names[]={"code-","in-","out-","result-"};
    static const char *const cd_full[]={"code-","in-","out-","result-","h-","n-","ms-"};
    static const char *const file_names[]={"a-","h-","l-","u-","n-","r-","e-","ms-"};
    static const char *const sec_names[]={"code-","cmd-","in-","out-","error-","written-","answer-"};
    static const char *const cd_v2[]={"v2-","","","","","","","","","","","","","",""};
    uint32_t v[15];
    bool extended_cd=cd_site&&device_values(detail,cd_v2,15,v);
    bool full_cd=extended_cd||(cd_site&&device_values(detail,cd_full,7,v));
    if(cd_site&&(full_cd||device_values(detail,cd_names,4,v))){
        uint64_t ms=w32_now();
        struct device_operation op={.kind=1,.code=v[0],.command=UINT32_MAX,.in=v[1],.out=v[2],.result=v[3],.ms=ms,
            .tid=t->tid,.handle=full_cd?v[4]:0,.bytes=full_cd?v[5]:0,.duration=full_cd?v[6]:0};
        if(extended_cd){
            op.offset=(uint64_t)v[8]<<32|v[7];op.sectors=v[9];op.command=v[10];
            op.written=v[11];op.transferred=v[12];op.scsi_status=v[13];op.answer=v[14];
        }else{op.offset=UINT64_MAX;op.scsi_status=UINT32_MAX;}
        device_remember(s,&op);
        uint32_t flags=irq_save();unsigned i;
        for(i=0;i<s->cd_code_count;i++)if(s->cd_codes[i]==v[0])break;
        bool fresh=i==s->cd_code_count&&i<CD_CODE_LIMIT;
        bool full=i==CD_CODE_LIMIT&&!s->cd_suppressed;
        if(full)s->cd_suppressed=true;
        if(fresh)s->cd_codes[s->cd_code_count++]=v[0];
        irq_restore(flags);
        /* Unsupported controls must always retain their numeric evidence,
         * even on a repeated code, after saturation and after tail wrap. */
        if(fresh||v[3]==1){
            klog("[win32] nt-cdrom-ioctl pid=%u code=%08x in=%u out=%u result=%u tick_ms=%llu raw_tick=%llu",
                p->pid,v[0],v[1],v[2],v[3],(unsigned long long)w32_shared_ms(ms),(unsigned long long)ms);
            if(v[3]==1)klog("[win32] nt-cdrom-ioctl-unsupported pid=%u code=%08x",p->pid,v[0]);
        }
        if(full)klog("[win32] nt-cdrom-ioctl-suppressed pid=%u limit=%u",p->pid,CD_CODE_LIMIT);
        return;
    }
    if(!w32_protect_traced(p))return;
    if(!diag_cmp(site,"nt-cdrom-file")){
        if(device_values(detail,file_names,8,v)&&(v[0]==W32_F_READ||v[0]==W32_F_SEEK))
            w32_protect_file(t,v[1],v[0],26,0,(uint64_t)v[3]<<32|v[2],v[4],v[5],v[6],v[7]);
        return;
    }
    if(!diag_cmp(site,"secdrv-ioctl")&&device_values(detail,sec_names,7,v)){
        struct device_operation op={.kind=2,.code=v[0],.command=v[1],.in=v[2],.out=v[3],.result=v[4],.ms=w32_now(),
            .tid=t->tid,.written=v[5],.answer=v[6]};
        device_remember(s,&op);
    }
    if(category==PROTECT_API&&protect_class_note(t,s,site,detail))return;
    uint32_t *count=category==PROTECT_FAULT?&s->protect_faults:category==PROTECT_ACCESS?&s->protect_access:&s->protect;
    uint32_t limit=category==PROTECT_FAULT?W32_PROTECT_FAULTS:category==PROTECT_ACCESS?W32_PROTECT_ACCESS:W32_PROTECT_RECORDS;
    if(*count>=limit){
        if(*count==limit){(*count)++;klog("[win32] protect pid=%u category=%s suppressed",p->pid,
                                       category==PROTECT_FAULT?"exception":category==PROTECT_ACCESS?"access":"api");}
        return;
    }
    (*count)++;
    /* Clock samples precede the record's possible serial backpressure.
     * The raw P6 TSC is diagnostic, not a millisecond clock or a serialized
     * instruction timing. Together these samples bound checkpoints around
     * the protection's user-mode timing/SEH probes without changing them. */
    uint64_t cycles=read_tsc_unserialized(),ms=w32_now();
    klog("[win32] protect pid=%u tid=%u site=%s detail=%s tick_ms=%llu shared_ms=%u tsc=%llu",p->pid,t->tid,site,detail&&*detail?detail:"-",
         (unsigned long long)ms,(uint32_t)w32_shared_ms(ms),(unsigned long long)cycles);
}
void w32_protect_note(struct proc_thread *t,bool fault,const char *site,const char *detail){
    protect_note(t,fault?PROTECT_FAULT:PROTECT_API,site,detail);
}
/* A CPU exception (vector) or a RaiseException (vector UINT32_MAX) about to
 * be dispatched to the process. #NM and the x87/SIMD faults are not
 * protection checks and stay unrecorded; of the raised codes only the
 * debug-related ones (ntstatus.h) are recorded. A #GP whose error code has
 * the IDT bit names the software interrupt the IDT refused at CPL 3 (Intel
 * SDM Vol. 3A 6.13 "Error Code"): int 2Dh, int 2Eh, int 41h.
 * fx-safedisc round 10: a page fault delivered to the program (one the
 * kernel did not resolve: exception.c sets task->fault_cr2 before this
 * call) is recorded with its error code (Intel SDM Vol. 3A 4.7: bit 0
 * present, bit 1 write, bit 2 user, bit 4 instruction fetch), the exception
 * code (access violation, guard page, in-page error) and the faulting
 * address, never the bytes there. */
void w32_protect_fault(struct proc_thread *t,uint32_t vector,uint32_t error,uint32_t code,uint32_t address){
    if(!w32_protect_traced(t->process))return;
    /* Once the category's suppression line is out, formatting every
     * subsequent exception is dead work. Leave the boundary itself to
     * protect_note, including the first suppression and both budgets. */
    struct w32_diagnostic_state *s=t->process->w32->diagnostics;
    bool access=vector==14 || (vector==UINT32_MAX && (code==0xC0000005u || code==0x80000001u));
    if(!s || (access ? s->protect_access>W32_PROTECT_ACCESS : s->protect_faults>W32_PROTECT_FAULTS))return;
    char detail[96];
    if(vector==14){
        ksnprintf(detail,sizeof(detail),"vector-14:error-%x:code-%08x:eip-%08x:address-%08x",error,code,address,t->task->fault_cr2);
        protect_note(t,PROTECT_ACCESS,"exception",detail);
        return;
    }
    if(vector==UINT32_MAX){
        /* fx-safedisc round 10: and a raised access violation or guard-page
         * code (0xC0000005, 0x80000001), raised on purpose for a handler. */
        if(code!=0x80000003u&&code!=0x80000004u&&code!=0xC0000008u&&code!=0xC0000096u&&code!=0x40010005u&&
           code!=0x40010006u&&code!=0x40010007u&&code!=0x406D1388u&&code!=0xC000001Du&&code!=0xC0000005u&&code!=0x80000001u)return;
        ksnprintf(detail,sizeof(detail),"raise:code-%08x:eip-%08x",code,address);
    }else if(vector==7||vector==16||vector==19)return;
    else if(vector==13&&(error&2))ksnprintf(detail,sizeof(detail),"vector-13:int-%02x:code-%08x:eip-%08x",(error>>3)&255,code,address);
    else ksnprintf(detail,sizeof(detail),"vector-%u:error-%x:code-%08x:eip-%08x",vector,error,code,address);
    protect_note(t,access?PROTECT_ACCESS:PROTECT_FAULT,"exception",detail);
}
/* A traced process's CreateProcess (process.c w32_process_call): the
 * creation flags (DEBUG_PROCESS 1 and DEBUG_ONLY_THIS_PROCESS 2 are not
 * creation flags CiukiOS accepts: ERROR_INVALID_PARAMETER), the error and
 * the child, which is traced in turn. */
void w32_protect_spawn(struct proc_thread *t,uint32_t flags,uint32_t error,uint32_t child){
    if(!w32_protect_traced(t->process))return;
    char detail[64];
    ksnprintf(detail,sizeof(detail),"flags-%08x:error-%u:child-%u",flags,error,child);
    w32_protect_note(t,false,"CreateProcess",detail);
}
/* UI strings are untrusted and can fill the entire wire array. Strip
 * control characters and quoting delimiters before formatting one line. */
static void ui_text(char *out,const char *in,unsigned bytes){
    unsigned i=0;
    for(;i<bytes && in[i];i++){
        unsigned c=(uint8_t)in[i];out[i]=(char)(c>=32 && c<127 && c!='"' && c!='\\'?c:' ');
    }
    out[i]=0;
}
static void ui_record(struct proc_thread *t,struct w32_diagnostic_state *s,const struct ciuki_w32_diagnostic *a){
    struct ciuki_w32_ui_diagnostic ui;memcpy(&ui,a->payload,sizeof(ui));
    uint32_t event=ui.event & ~CIUKI_W32_UI_RESULT;
    if(event<CIUKI_W32_UI_MESSAGE || event>CIUKI_W32_UI_DESTROY || a->status ||
        (event>=CIUKI_W32_UI_SHOW && (ui.event&CIUKI_W32_UI_RESULT)))return;
    if(event==CIUKI_W32_UI_MESSAGE&&!(ui.event&CIUKI_W32_UI_RESULT)){
        struct ciuki_w32_trace end={.event=CIUKI_W32_TRACE_END};
        struct ciuki_w32_diagnostic stop={.kind=CIUKI_W32_DIAG_TRACE};memcpy(stop.payload,&end,sizeof(end));trace_record(t,&stop);
    }
    bool window=event>=CIUKI_W32_UI_SHOW;
    uint32_t *count=window?&s->ui_windows:&s->ui_dialogs,limit=window?512u:128u;
    if(*count>=limit){
        if(*count==limit){(*count)++;w32_log("[win32] ui pid=%u category=%s suppressed",t->process->pid,window?"window":"dialog");}
        return;
    }
    (*count)++;
    char title[33],text[161];ui_text(title,ui.title,sizeof(ui.title));ui_text(text,ui.text,sizeof(ui.text));
    static const char *const events[]={"","MessageBox","DialogBox","CreateDialog","show","destroy"};
    if(window) w32_log("[win32] window pid=%u hwnd=%08x event=%s title=\"%s\" class=\"%s\"",t->process->pid,ui.hwnd,events[event],title,text);
    else if(!(ui.event&CIUKI_W32_UI_RESULT))
        w32_log("[win32] ui pid=%u hwnd=%08x api=%s title=\"%s\" text=\"%s\" buttons=%08x result=pending",t->process->pid,ui.hwnd,events[event],title,text,ui.buttons);
    else w32_log("[win32] ui pid=%u hwnd=%08x api=%s title=\"%s\" text=\"%s\" buttons=%08x result=%d",t->process->pid,ui.hwnd,events[event],title,text,ui.buttons,(int32_t)ui.result);
}
/* Completed syscall blocked time (not callback wall time). Called by both
 * Win32 and native latency boundaries; the GUI page owns its thread's waits. */
void w32_paint_wait_batch(struct proc_thread *t,uint32_t op,
        const struct w32_wait_observation *objects,unsigned count,
        uint64_t start,uint64_t blocked_start,uint64_t end,uint64_t blocked_end) {
    struct w32_diagnostic_state *s=t->process->w32?t->process->w32->diagnostics:0;
    if (!s || !t->task) return;
    uint32_t f=irq_save();
    /* Charge every dependency before serial admission can block this task
     * or let another thread publish a page. All use the same wake endpoint. */
    for (unsigned i=0;i<W32_PAINT_SLOTS;i++) {
        struct w32_paint_slot *p=&s->paints[i];
        if (!p->hwnd || p->tid!=t->tid) continue;
        uint64_t since=start>p->start ? start : p->start;
        uint64_t base=blocked_start>p->blocked_start ? blocked_start : p->blocked_start;
        if (end>since) for (unsigned j=0;j<count;j++) {
            const struct w32_wait_observation *o=&objects[j];
            w32_paint_wait_charge(p,op,o->object,o->type,o->owner,o->value,
                end-since,blocked_end>base?blocked_end-base:0);
        }
    }
    /* A click can wait before any new page has started. Reserve this
     * batch's bounded records now; logging never changes its time window. */
    if (t->background) {
        /* A presentation service must not enter serial admission, even
         * outside USER. Keep page charges, count omitted wait records. */
        if (count && end-start>=50) s->wait_trace_dropped+=count;
        irq_restore(f);return;
    }
    unsigned emit=0;uint32_t dropped=0;
    if (count && end-start>=50) {
        struct w32_wait_budget *v=wait_budget(s,t->tid,true);
        if (v) {
            if (end-v->second>=1000) {v->second=end;v->count=0;}
            while (emit<count && v->count<2) {v->count++;emit++;}
            if (emit) {dropped=v->dropped;v->dropped=0;}
            v->dropped+=count-emit;
            if (emit && op==W32_WORD && v->defer_word) {
                /* WORD always has exactly one untyped dependency. */
                if (v->pending<2)
                    v->words[v->pending++]=(struct w32_word_report){end-start,
                        blocked_end>blocked_start?blocked_end-blocked_start:0,objects[0].object,objects[0].value,dropped};
                else v->dropped+=dropped+1;
                emit=0;
            }
        } else s->wait_trace_dropped+=count;
    }
    irq_restore(f);
    for (unsigned i=0;i<emit;i++) {
        const struct w32_wait_observation *o=&objects[i];
        wait_report(t,op,o->object,o->type,o->owner,o->value,end-start,
                    blocked_end>blocked_start?blocked_end-blocked_start:0,i?0:dropped);
    }
}
void __attribute__((weak)) w32_paint_wait_detail(struct proc_thread *t,uint32_t op,uint32_t object,
        uint32_t type,uint32_t owner,uint32_t value,uint64_t start,uint64_t blocked_start) {
    if (!t->task) return;
    uint32_t f=irq_save();
    uint64_t end=g_ticks,blocked_end=t->task->blocked_ticks;
    irq_restore(f);
    const struct w32_wait_observation observation={object,type,owner,value};
    w32_paint_wait_batch(t,op,&observation,1,start,blocked_start,end,blocked_end);
}
void __attribute__((weak)) w32_paint_blocked(struct proc_thread *t,uint32_t op,uint32_t action,uint64_t ms) {
    struct w32_diagnostic_state *s=t->process->w32?t->process->w32->diagnostics:0;
    if (!s || !ms || !t->task) return;
    uint32_t f=irq_save();w32_paint_charge(s->paints,t->tid,op,action,ms,t->task->blocked_ticks);irq_restore(f);
}
/* The queue page is already mapped read-only by this process. Resolve
 * its frame with interrupts off on every update, never retain a pointer
 * across an unmap. Each owner normally has just one open page. */
static volatile struct ciuki_w32_paint_clock *paint_clocks(struct proc_thread *t) {
    uint32_t frame=t && t->process->w32 ? t->process->w32->status_frame : 0;
    return frame ? (void *)((uintptr_t)P2V(frame)+CIUKI_W32_PAINT_CLOCKS) : NULL;
}
void w32_paint_clock_tick(struct task *task) {
    volatile struct ciuki_w32_paint_clock *clocks=paint_clocks(task->proc_thread);
    if (!clocks) return;
    for (uint32_t mask=task->w32_paint_mask;mask;mask&=mask-1) {
        unsigned i=__builtin_ctz(mask);
        clocks[i].user_ticks=(uint32_t)task->user_ticks;
        clocks[i].faults=task->page_fault_count;
    }
}
static void paint_clock_end(struct proc_thread *t,struct w32_paint_slot *p,unsigned i) {
    struct proc_thread *owner=proc_thread_find(t->process,p->tid);
    if (owner && owner->task) owner->task->w32_paint_mask&=~(1u<<i);
    volatile struct ciuki_w32_paint_clock *clocks=paint_clocks(t);
    if (clocks) clocks[i]=(struct ciuki_w32_paint_clock){0};
}
void __attribute__((weak)) w32_paint_vram(struct proc_thread *t,uint64_t bytes) {
    struct w32_diagnostic_state *s=t->process->w32?t->process->w32->diagnostics:0;
    if (!s) return;
    uint32_t f=irq_save();
    for (unsigned i=0;i<W32_PAINT_SLOTS;i++) {
        struct w32_paint_slot *p=&s->paints[i];
        if (!p->hwnd) continue;
        if (p->tid==t->tid) {
            p->vram_read+=bytes;
            volatile struct ciuki_w32_paint_clock *clocks=paint_clocks(t);
            if (clocks) clocks[i].read=(uint32_t)p->vram_read;
        }
        else p->peer_read+=bytes;
    }
    irq_restore(f);
}
void __attribute__((weak)) w32_paint_store(struct proc_thread *t,uint64_t bytes,bool copy) {
    struct w32_diagnostic_state *s=t->process->w32?t->process->w32->diagnostics:0;
    if (!s) return;
    uint32_t f=irq_save();
    for (unsigned i=0;i<W32_PAINT_SLOTS;i++) {
        struct w32_paint_slot *p=&s->paints[i];
        if (!p->hwnd) continue;
        if (p->tid!=t->tid) {p->peer_written+=bytes;continue;}
        p->vram_written+=bytes;
        volatile struct ciuki_w32_paint_clock *clocks=paint_clocks(t);
        if (clocks) clocks[i].written=(uint32_t)p->vram_written;
        if (copy) p->device_copy+=bytes;
    }
    irq_restore(f);
}
/* Non-faulting endpoints only. No diag_state(), module lookup, output,
 * user pointers or dynamic storage under the caller's GDI lock. */
extern uint64_t g_tsc_per_ms __attribute__((weak));
extern uint64_t ktime_cycles(void) __attribute__((weak));
static uint32_t paint_us(uint64_t us) {return us>UINT32_MAX ? UINT32_MAX : (uint32_t)us;}
void w32_paint_observe(struct proc_thread *t,const struct ciuki_w32_paint_call *q) {
    struct w32_diagnostic_state *s=t->process->w32?t->process->w32->diagnostics:0;
    if (!s || !t->task) return;
    uint32_t f=irq_save();
    uint64_t rate=&g_tsc_per_ms && ktime_cycles ? g_tsc_per_ms : 0;
    uint64_t now=rate ? ktime_cycles() : 0;
    for (unsigned i=0;i<W32_PAINT_SLOTS;i++) {
        struct w32_paint_slot *p=&s->paints[i];
        if (!p->hwnd || p->tid!=t->tid) continue;
        struct w32_paint_calls *c=&p->calls;
        if (!q) {c->sequence=0;c->dropped++;continue;}
        if (!q->end) {
            if (c->sequence) c->dropped++;
            c->sequence=q->sequence;c->start=now;c->ticks_start=g_ticks;
            c->user_start=t->task->user_ticks;c->faults_start=t->task->page_fault_count;
            c->read_start=p->vram_read;c->written_start=p->vram_written;
            continue;
        }
        if (!c->sequence || c->sequence!=q->sequence || q->kind>CIUKI_W32_GDI_SURFACE) {
            c->dropped++;continue;
        }
        c->sequence=0;
        uint64_t cycles=now-c->start;
        uint64_t us=rate && cycles<=UINT64_MAX/1000 ? cycles*1000/rate : (g_ticks-c->ticks_start)*1000;
        c->totals[q->kind].count++;c->totals[q->kind].us+=us;
        c->totals[q->kind].faults+=t->task->page_fault_count-c->faults_start;
        unsigned n=c->count;
        if (n==W32_PAINT_TOP) {
            c->dropped++; /* charge the evicted record too */
            if (us<=c->top[n-1].wall_us) continue;
            n--;
        } else c->count++;
        while (n && us>c->top[n-1].wall_us) {c->top[n]=c->top[n-1];n--;}
        c->top[n]=(struct w32_paint_sample){.call=*q,.wall_us=paint_us(us),
            .user_us=paint_us((t->task->user_ticks-c->user_start)*1000),
            .faults=t->task->page_fault_count-c->faults_start,
            .read=p->vram_read-c->read_start,.written=p->vram_written-c->written_start};
    }
    irq_restore(f);
}
/* The old endpoint trap remains readable for older DLLs. Current USER
 * submits one immutable batch with PUBLISH. Keep the resident helper's
 * 256-byte bound and validate the private copy before using any counts. */
static uint64_t paint_batch_us(uint32_t hi,uint32_t lo,uint64_t rate) {
    uint64_t cycles=((uint64_t)hi<<32)|lo;
    return cycles<=UINT64_MAX/1000 ? cycles*1000/(rate ? rate : 1) : 0;
}
static __attribute__((noinline)) bool paint_import(struct proc_thread *t,uint32_t address,
                                                   struct w32_paint_calls *out) {
    struct ciuki_w32_paint_batch b;
    if (address>UINT32_MAX-sizeof(b)) return false;
    for (unsigned off=0;off<sizeof(b);off+=256) {
        unsigned n=sizeof(b)-off;
        if (ua_user_read_resident(t->process->memory,(uint8_t *)&b+off,address+off,n<256?n:256))
            return false;
    }
    if (b.count>W32_PAINT_TOP) return false;
    for (unsigned i=0;i<b.count;i++) {
        const struct ciuki_w32_paint_call *q=&b.top[i].call;
        if (!q->sequence || q->end!=1 || q->kind>CIUKI_W32_GDI_SURFACE ||
            q->source>CIUKI_W32_SURF_DISPLAY || q->target>CIUKI_W32_SURF_DISPLAY ||
            q->source_format>CIUKI_W32_FMT_BITFIELDS || q->target_format>CIUKI_W32_FMT_BITFIELDS ||
            q->source_bpp>32 || q->target_bpp>32 || q->brush>16 || q->stretch>4) return false;
    }
    uint64_t rate=&g_tsc_per_ms ? g_tsc_per_ms : 0;
    out->count=b.count;out->dropped=b.dropped;
    for (unsigned i=0;i<=CIUKI_W32_GDI_SURFACE;i++) {
        const struct ciuki_w32_paint_total *v=&b.totals[i];
        out->totals[i].count=v->count;
        out->totals[i].faults=v->faults;
        out->totals[i].us=paint_batch_us(v->cycles_hi,v->cycles_lo,rate);
    }
    for (unsigned i=0;i<b.count;i++) {
        const struct ciuki_w32_paint_sample *v=&b.top[i];
        out->top[i]=(struct w32_paint_sample){.call=v->call,
            .wall_us=paint_us(paint_batch_us(v->cycles_hi,v->cycles_lo,rate)),
            .user_us=paint_us((uint64_t)v->user_ticks*1000),.faults=v->faults,
            .read=v->read,.written=v->written};
    }
    return true;
}
static uint64_t paint_fault_wall(const struct task *t,uint64_t now) {
    return t->page_fault_ticks+(t->page_fault_depth ? now-t->page_fault_since : 0);
}
static uint64_t paint_fault_blocked(const struct task *t,uint64_t blocked) {
    return t->page_fault_blocked+(t->page_fault_depth ? blocked-t->page_fault_blocked_start : 0);
}
static void paint_drain(struct proc_thread *,struct w32_diagnostic_state *);
static void paint_record(struct proc_thread *t,struct ciuki_w32_diagnostic *a) {
    struct w32_diagnostic_state *s=t->process->w32 ? t->process->w32->diagnostics : 0;
    if (!s) return;
    struct ciuki_w32_paint q;memcpy(&q,a->payload,sizeof(q));
    if (q.action==CIUKI_W32_PAINT_DRAIN) {paint_drain(t,s);return;}
    if (q.action==CIUKI_W32_PAINT_DISCARD) {
        uint32_t f=irq_save();
        for (unsigned i=0;i<W32_PAINT_REPORTS;i++)
            if (s->paint_reports[i].publisher==t->tid) {
                s->paint_reports[i].publisher=0;s->paint_dropped++;
            }
        irq_restore(f);return;
    }
    if (!q.hwnd) return;
    uint32_t f=irq_save();
    struct w32_paint_slot *p=w32_paint_find(s->paints,q.hwnd);
    if (q.action==CIUKI_W32_PAINT_BEGIN) {
        struct proc_thread *owner=proc_thread_find(t->process,q.owner_tid);
        if (!owner || !owner->task) {irq_restore(f);return;}
        if (p) paint_clock_end(t,p,p-s->paints);
        else p=w32_paint_find(s->paints,0);
        if (p) *p=(struct w32_paint_slot){.hwnd=q.hwnd,.tid=owner->tid,.start=g_ticks,
            .blocked_start=owner->task->blocked_ticks+
                (owner->task->blocked_open ? g_ticks-owner->task->blocked_since : 0),
            .user_start=owner->task->user_ticks,.kernel_start=owner->task->kernel_ticks,
            .faults_start=owner->task->page_fault_count,.classes=owner->task->page_fault_classes,
            .fault_start=paint_fault_wall(owner->task,g_ticks),
            .fault_blocked_start=paint_fault_blocked(owner->task,owner->task->blocked_ticks+
                (owner->task->blocked_open ? g_ticks-owner->task->blocked_since : 0))};
        else s->paint_dropped++;
        volatile struct ciuki_w32_paint_clock *clocks=paint_clocks(t);
        if (p && clocks) {
            unsigned i=p-s->paints;
            clocks[i]=(struct ciuki_w32_paint_clock){.use_cycles=&g_tsc_per_ms && g_tsc_per_ms,
                .user_ticks=(uint32_t)p->user_start,.faults=p->faults_start};
            owner->task->w32_paint_mask|=1u<<i;
            a->status=i+1;
        }
        irq_restore(f);return;
    }
    if (!p) {irq_restore(f);return;}
    if (q.action==CIUKI_W32_PAINT_CANCEL || q.action==CIUKI_W32_PAINT_PUBLISH)
        paint_clock_end(t,p,p-s->paints);
    if (q.action==CIUKI_W32_PAINT_CANCEL) {*p=(struct w32_paint_slot){0};irq_restore(f);return;}
    if (q.action!=CIUKI_W32_PAINT_PUBLISH) {irq_restore(f);return;}
    struct w32_paint_slot v=*p;
    p->hwnd=0; /* next BEGIN resets the whole slot */
    struct proc_thread *owner=proc_thread_find(t->process,v.tid);
    /* A presenter can finish another GUI thread's page while that owner
     * still sleeps. The scheduler commits the open interval only on wake. */
    struct task *task=owner ? owner->task : 0;
    uint64_t blocked=task ? task->blocked_ticks+
        (task->blocked_open ? g_ticks-task->blocked_since : 0)-v.blocked_start : 0;
    uint64_t end=g_ticks,user=task ? task->user_ticks-v.user_start : 0;
    uint64_t kernel=task ? task->kernel_ticks-v.kernel_start : 0;
    uint64_t fault=task ? paint_fault_wall(task,end)-v.fault_start : 0;
    uint64_t fault_blocked=task ? paint_fault_blocked(task,blocked+v.blocked_start)-v.fault_blocked_start : 0;
    uint32_t faults=task ? task->page_fault_count-v.faults_start : 0;
    uint32_t fault_open=task ? task->page_fault_depth : 0;
    if (v.calls.sequence) v.calls.dropped++;
    if (task) {
#define FAULT_DELTA(field) v.classes.field=task->page_fault_classes.field-v.classes.field
        FAULT_DELTA(image);FAULT_DELTA(mapped);FAULT_DELTA(shared);
        FAULT_DELTA(private_vm);FAULT_DELTA(stack);FAULT_DELTA(cow);
#undef FAULT_DELTA
    } else v.classes=(struct task_fault_classes){0};
    uint32_t wait=task && task->blocked_open ? task->wait_kind : 0;
    uint32_t object=wait ? (uint32_t)(uintptr_t)task->wait_object : 0;
    uint32_t peer=wait ? task->wait_peer : 0;
    uint32_t dependency=task && task->depends_on ? task->depends_on->id : 0;
    /* No serial admission at PUBLISH. Freeze every endpoint together,
     * including a different thread's open wait. A new BEGIN for this HWND
     * can now run even while the old presenter is waiting to log. */
    if (g_ticks-s->paint_second>=1000) {s->paint_second=g_ticks;s->paint_records=0;}
    if (s->paint_records>=4) {s->paint_dropped++;irq_restore(f);return;}
    unsigned i=0;
    while (i<W32_PAINT_REPORTS && s->paint_reports[i].publisher) i++;
    if (i==W32_PAINT_REPORTS) {
        /* A terminating presenter can disappear between unlock and
         * DRAIN. Never evict a live thread's queued observation. */
        for (i=0;i<W32_PAINT_REPORTS;i++) {
            uint32_t tid=s->paint_reports[i].publisher;
            if (tid==t->tid) continue;
            struct proc_thread *publisher=proc_thread_find(t->process,tid);
            if (!publisher || !publisher->task) break;
        }
        s->paint_dropped++;
        if (i==W32_PAINT_REPORTS) {irq_restore(f);return;}
    }
    if (q.wall_ms>=W32_PAINT_SLOW_MS) {
        uint32_t address;
        memcpy(&address,a->payload+sizeof(q),sizeof(address));
        if (address && !paint_import(t,address,&v.calls)) v.calls.dropped++;
    }
    s->paint_reports[i]=(struct w32_paint_report){.publisher=t->tid,.slot=v,.page=q,
        .end=end,.user=user,.kernel=kernel,.blocked=blocked,.fault=fault,.fault_blocked=fault_blocked,
        .faults=faults,.fault_open=fault_open,.wait=wait,.object=object,.peer=peer,
        .dependency=dependency,.dropped=s->paint_dropped};
    s->paint_records++;s->paint_dropped=0;
    a->status=1;
    irq_restore(f);
}
/* The disk collector receives every admitted line. On serial, use only
 * spare capacity. Hosted diagnostic fixtures supply a single test sink. */
extern void w32_log_nowait(const char *,...) __attribute__((weak));
static void paint_samples(uint32_t pid,const struct w32_paint_slot *v) {
    void (*emit)(const char *,...)=w32_log_nowait ? w32_log_nowait : w32_log;
    const struct w32_paint_calls *c=&v->calls;
    const struct task_fault_classes *f=&v->classes;
#define COST(k) c->totals[CIUKI_W32_GDI_##k].count,c->totals[CIUKI_W32_GDI_##k].us,c->totals[CIUKI_W32_GDI_##k].faults
    emit("[user32] paint-gdi pid=%u tid=%u hwnd=%u start_ms=%llu kept=%u dropped=%u vram_read=%llu vram_write=%llu device_copy=%llu peer_read=%llu peer_write=%llu pf_image=%u pf_map=%u pf_shared=%u pf_private=%u pf_stack=%u pf_cow=%u other=%u:%llu:%u create=%u:%llu:%u delete=%u:%llu:%u fill=%u:%llu:%u blt=%u:%llu:%u stretch=%u:%llu:%u dib=%u:%llu:%u set=%u:%llu:%u get=%u:%llu:%u mask=%u:%llu:%u key=%u:%llu:%u alpha=%u:%llu:%u glyph=%u:%llu:%u pixel=%u:%llu:%u surface=%u:%llu:%u",
        pid,v->tid,v->hwnd,v->start,c->count,c->dropped,v->vram_read,v->vram_written,v->device_copy,v->peer_read,v->peer_written,
        f->image,f->mapped,f->shared,f->private_vm,f->stack,f->cow,
        COST(OTHER),COST(CREATE),COST(DELETE),COST(FILL),COST(BLT),COST(STRETCH),COST(DIB),
        COST(SET),COST(GET),COST(MASK),COST(KEY),COST(ALPHA),COST(TEXT),COST(PIXEL),COST(SURFACE));
#undef COST
    for (unsigned i=0;i<c->count;i++) {
        const struct w32_paint_sample *a=&c->top[i];
        const struct ciuki_w32_paint_call *q=&a->call;
        emit("[user32] paint-call pid=%u tid=%u hwnd=%u start_ms=%llu rank=%u seq=%u kind=%u src_kind=%u dst_kind=%u src_bpp=%u dst_bpp=%u src_fmt=%u dst_fmt=%u src_w=%d src_h=%d dst_w=%d dst_h=%d stretch_mode=%u rop=%08x brush=%u clips=%u wall_us=%u user_us=%u vram_read=%llu vram_write=%llu faults=%u",
            pid,v->tid,v->hwnd,v->start,i+1,q->sequence,q->kind,q->source,q->target,q->source_bpp,
            q->target_bpp,(unsigned)q->source_format,(unsigned)q->target_format,q->source_width,q->source_height,q->width,q->height,q->stretch,q->rop,
            q->brush,q->clips,a->wall_us,a->user_us,a->read,a->written,a->faults);
    }
}
static void paint_emit(uint32_t pid,const struct w32_paint_report *r) {
    const struct w32_paint_slot *v=&r->slot;
    const struct ciuki_w32_paint q=r->page;
    uint64_t user=r->user,kernel=r->kernel,blocked=r->blocked,end=r->end;
    uint64_t accounted=user+kernel+blocked,elapsed=end-v->start;
    w32_log("[user32] paint-time pid=%u tid=%u hwnd=%u start_ms=%llu end_ms=%llu user_ms=%llu kernel_ms=%llu unaccounted_ms=%llu faults=%u fault_ms=%llu fault_blocked_ms=%llu fault_open=%u wait_kind=%u object=%08x peer=%u dependency_task=%u",
        pid,v->tid,q.hwnd,v->start,end,user,kernel,elapsed>accounted?elapsed-accounted:0,
        r->faults,r->fault,r->fault_blocked,r->fault_open,r->wait,r->object,r->peer,r->dependency);
    for (unsigned i=0;i<W32_PAINT_WAITS;i++) {
        const struct w32_paint_wait_detail *w=&v->waits[i];
        if (!w->count) continue;
        w32_log("[user32] paint-wait pid=%u tid=%u hwnd=%u op=%u object=%08x type=%u owner_tid=%u expected=%08x count=%u blocked_ms=%llu wall_ms=%llu max_ms=%llu dropped=%u",
            pid,v->tid,q.hwnd,w->op,w->object,w->type,w->owner,w->value,w->count,w->blocked,w->wall,w->max_wall,v->wait_dropped);
    }
    uint64_t known=v->word+v->ipc,other=blocked>known?blocked-known:0;
    if (q.wall_ms>=W32_PAINT_SLOW_MS) paint_samples(pid,v);
    w32_log("[user32] paint-page pid=%u tid=%u hwnd=%u wall_ms=%u erase=%u:%u paint=%u:%u draw=%u:%u blocked_ms=%llu word_ms=%llu ipc_ms=%llu other_ms=%llu longest_wait=%u:%u:%llu vram_read=%llu hold_ms=%u invalidations=%u first_caller=%08x last_caller=%08x suppressed=%u",
        pid,v->tid,q.hwnd,q.wall_ms,q.erase_count,q.erase_ms,q.paint_count,q.paint_ms,q.draw_count,q.draw_ms,
        blocked,v->word,v->ipc,other,v->wait_op,v->wait_action,v->wait_ms,v->vram_read,q.hold_ms,q.invalidations,q.first_caller,q.last_caller,r->dropped);
}
static void paint_drain(struct proc_thread *t,struct w32_diagnostic_state *s) {
    /* Match the publishing thread, not the owner whose CPU was measured.
     * Detach one at a time to bound the kernel stack. Never log with IF
     * clear or let another thread's unlock drain a still-locked producer. */
    for (unsigned i=0;i<W32_PAINT_REPORTS;i++) {
        uint32_t f=irq_save();
        if (s->paint_reports[i].publisher!=t->tid) {irq_restore(f);continue;}
        struct w32_paint_report r=s->paint_reports[i];
        s->paint_reports[i].publisher=0;
        irq_restore(f);
        paint_emit(t->process->pid,&r);
    }
}
/* Wine's generic message collector deliberately folds numbers. These two
 * bounded records need the exact tuple. Never forward a user string. */
/* fx-gtatexenv: the GL texture environments wined3d's legacy draw path can
 * apply (wined3d_ffp_legacy_texenv_draw): 0 (texture disabled), GL_ADD,
 * GL_REPLACE, GL_MODULATE, GL_DECAL. */
static bool texenv_applied(uint32_t mode) {
    return !mode || mode==0x0104u || mode==0x1e01u || mode==0x2100u || mode==0x2101u;
}
static void texture_record(struct proc_thread *t,struct w32_diagnostic_state *s,const char *p,bool reject) {
    uint32_t v[15];
    unsigned n=reject ? 15 : 5;
    for(unsigned i=0;i<n;i++) {
        if(i && *p++!=':') return;
        uint32_t word=0;
        for(unsigned j=0;j<8;j++) {
            unsigned c=(uint8_t)*p++;
            if(!((c>='0' && c<='9') || (c>='a' && c<='f'))) return;
            word=word<<4 | (c<='9' ? c-'0' : c-'a'+10);
        }
        v[i]=word;
    }
    if(*p) return;
    if(reject) {
        if(v[0]>=8 || v[8]>1 || v[9]>1 || v[10]>1 || v[11]>1 || v[12]>1 ||
           !(v[13]&0x80000000u) || !texenv_applied(v[14]) || s->texenv>=32) return;
        s->texenv++;
        klog("[win32] texenv pid=%u class=warn stage=%u color=%x:%x:%x alpha=%x:%x:%x d3dformat=%x has_alpha=%u key=%u blend=%u test=%u rt_alpha=%u hr=%08x applied=%x",
             t->process->pid,v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8],v[9],v[10],v[11],v[12],v[13],v[14]);
    } else {
        if(v[0]<1000) return;
        if(g_ticks-s->texture_start>=1000) {s->texture_start=g_ticks;s->texture_bins=0;}
        if(s->texture_bins>=80) return;
        s->texture_bins++;
        klog("[win32] texture-created pid=%u ms=%u d3dformat=%08x count=%u bytes=%llu",
             t->process->pid,v[0],v[1],v[2],((uint64_t)v[4]<<32)|v[3]);
    }
}
void w32_diagnostic_record(struct proc_thread *t,struct ciuki_w32_diagnostic *a){
    /* Lookup completions may arrive inside a recursive user loader lock.
     * Parse the fixed private grammar before any state allocation, observer
     * refresh, logging or other potentially scheduling diagnostic path. */
    if(a->kind==1&&!strncmp((const char *)a->payload,"module-handle check=",20)){
        const char *text=(const char *)a->payload+20;char reason[64];unsigned n=0;
        while(n+1<sizeof(reason)&&text[n]&&text[n]!=' '){reason[n]=text[n];n++;}
        reason[n]=0;
        if(!strncmp(text+n," module=",8)&&t->process->w32)
            module_lookup_record(t,reason,text+n+8);
        return;
    }
    if(a->kind==1&&!strncmp((const char *)a->payload,"proc-address check=",19)){
        const char *text=(const char *)a->payload+19;char reason[64];unsigned n=0;
        while(n+1<sizeof(reason)&&text[n]&&text[n]!=' '){reason[n]=text[n];n++;}
        reason[n]=0;
        if(!strncmp(text+n," module=",8)&&t->process->w32)
            proc_lookup_record(t,reason,text+n+8);
        return;
    }
    /* The image loader reserved the fixed diagnostic state. Leave
     * module-map refreshes to startup and module notifications. Even a
     * cold BEGIN must not walk or page in the loader list under USER. */
    if(a->kind==CIUKI_W32_DIAG_PAINT){paint_record(t,a);return;}
    if(a->kind==CIUKI_W32_DIAG_TRACE){trace_record(t,a);return;}
    /* The resident observer bridge precedes diagnostic allocation/logging. */
    uint32_t enabled=0;
    if(a->kind!=CIUKI_W32_DIAG_UI && play_runtime_diagnostic && play_runtime_diagnostic(t->process,(const char *)a->payload,&enabled))return;
    struct w32_diagnostic_state *s=diag_state(t->process);if(!s)return;
    if(a->kind==CIUKI_W32_DIAG_UI){ui_record(t,s,a);return;}
    const char *p=(const char *)a->payload;
    /* Loader list mutations, after insertion/removal and before any module
     * can execute or its address be reused. Not deduplicated like demands. */
    if(a->kind==1 && !strncmp(p,"module-map check=changed module=",32) && diag_token(p+32)) {
        profile_refresh(t->process);return;
    }
    if(a->kind==3){
        if(strncmp(p,"stub ",5)||!diag_token(p+5))return;
        for(struct w32_stub_record *r=s->stubs;r;r=r->next)if(!diag_cmp(r->name,p+5))return;
        if(s->stub_count>=4096){demand_lost(t,s);return;}
        struct w32_stub_record *r=w32_alloc(sizeof(*r));if(!r){demand_lost(t,s);return;}
        unsigned n=(unsigned)strlen(p+5);if(n>=sizeof(r->name)){w32_free(r,sizeof(*r));return;}
        memcpy(r->name,p+5,n+1);r->next=s->stubs;s->stubs=r;s->stub_count++;
        klog("[win32] stub %s pid=%u tid=%u",r->name,t->process->pid,t->tid);return;
    }
    /* Legacy payload shape is event check=reason module=basename. Never
     * accept arbitrary debug/dialog text at this protected boundary. */
    char event[16],reason[160],module[64];unsigned i=0;
    while(p[i]&&p[i]!=' '&&i+1<sizeof(event)){event[i]=p[i];i++;}event[i]=0;
    bool demand=!diag_cmp(event,"library") || !diag_cmp(event,"library-miss") ||
        !diag_cmp(event,"lookup") || !diag_cmp(event,"lookup-miss") ||
        !diag_cmp(event,"demand-begin") || !diag_cmp(event,"demand-overflow");
    bool startup=!diag_cmp(event,"startup");
    /* fx-is5win16: the Win16 host's IS5 fallback (win16 main.c is5_check). */
    bool is5=!diag_cmp(event,"is5");
    if(is5 && !w32_win16_member(t->process))return;
    /* fx-wormsw16: a Win16 host that stops before its program runs, or
     * whose task cannot be executed, names the step and the error (main.c
     * host_stop): never a silent exit code. Only the host itself. */
    bool w16_stop=!diag_cmp(event,"win16-stop");
    if(w16_stop && !w32_win16_host(t->process))return;
    /* fx-gamesquit round 4: a module loaded away from its preferred base
     * (sdk/win32/ldr/loader.c). The profile tools resolve its addresses
     * with it (scripts/symbol_map.py); built-ins load at their bases. */
    bool relocated=!diag_cmp(event,"module");
    /* fx-dplaylan round 4: a Winsock call that failed (wsock32 fail_at,
     * sdk/win32/offline/wsock.c), "SITE:ERROR" from the wsock32 image. */
    bool winsock=!diag_cmp(event,"winsock");
    /* fx-oopcom: a reused Wine DLL reached an ERR or FIXME message
     * (sdk/win32/ntdll/wine_debug.c): "err:FUNCTION" or "fixme:FUNCTION" from
     * the debug channel MODULE. Never the message text. */
    bool wine=!diag_cmp(event,"wine");
    /* fx-gtad3d: the sanitized text of a WineD3D adapter-creation WARN or
     * ERR (ntdll wine_debug.c wine_text_record): "CLASS:FUNCTION:TEXT". */
    bool wine_text=!diag_cmp(event,"wine-text");
    bool texenv=!diag_cmp(event,"d3d-texenv"),created=!diag_cmp(event,"d3d-created");
    /* fx-gtad3d round 2 (review r1 finding 3): an answer of IDirect3D8 or
     * IDirect3D9 to a program (Wine 9 d3d8/d3d9 directx.c, platform patch
     * d3d8_ciuki_query): "API:ADAPTER:A0:A1:A2:RESULT:V0:V1:V2:V3". */
    bool d3d_query=!diag_cmp(event,"d3d-query");
    bool dinput=!diag_cmp(event,"dinput");
    bool gdi=!diag_cmp(event,"gdi-cpu"),frames=!diag_cmp(event,"frames");
    /* fx-safedisc round 6: "SITE:DETAIL" from KERNEL32 (k32_protect) in a
     * traced process; the answer tells the caller whether to keep sending. */
    bool cd_request=!diag_cmp(event,"cdrom-ioctl"),cd_file=!diag_cmp(event,"cdrom-file");
    bool protect=!diag_cmp(event,"protect");
    bool module_lookup=!diag_cmp(event,"module-handle");
    if(protect){
        a->status=w32_protect_traced(t->process)?CIUKI_W32_DIAG_PROTECT_TRACED:s->configured?CIUKI_W32_DIAG_PROTECT_UNTRACED:0;
        if(a->status!=CIUKI_W32_DIAG_PROTECT_TRACED)return;
    }
    if(!demand&&!startup&&!is5&&!w16_stop&&!relocated&&!winsock&&!wine&&!wine_text&&!texenv&&!created&&!d3d_query&&!dinput&&!gdi&&!frames&&!protect&&!cd_request&&!cd_file&&!module_lookup&&diag_cmp(event,"load")&&diag_cmp(event,"warning"))return;
    if(strncmp(p+i," check=",7))return;p+=i+7;i=0;
    while(p[i]&&p[i]!=' '&&i+1<sizeof(reason)){reason[i]=p[i];i++;}reason[i]=0;
    if(strncmp(p+i," module=",8)||!diag_token(reason))return;
    if(texenv || created) {
        if(!diag_cmp(p+i+8,"wined3d.dll")) texture_record(t,s,reason,texenv);
        return;
    }
    if(module_lookup){module_lookup_record(t,reason,p+i+8);return;}
    if(demand){
        const char *dll=p+i+8;
        if(!diag_token(dll)||strlen(dll)>=sizeof(module))return;
        if(!diag_cmp(event,"demand-begin")){
            if(!s->demand_started){s->demand_started=true;klog("[win32] demand pid=%u op=begin version=1",t->process->pid);}
            return;
        }
        /* Compare full bounded payloads, including success/miss. Repeated
         * per-frame GetProcAddress calls allocate and emit only once. */
        const char *payload=(const char *)a->payload;
        for(struct w32_stub_record *r=s->demands;r;r=r->next)if(!diag_cmp(r->name,payload))return;
        if(!diag_cmp(event,"demand-overflow")||s->demand_count>=4096)goto demand_overflow;
        struct w32_stub_record *r=w32_alloc(sizeof(*r));
        if(!r)goto demand_overflow;
        memcpy(r->name,payload,strlen(payload)+1);r->next=s->demands;s->demands=r;s->demand_count++;
        bool lookup=!diag_cmp(event,"lookup")||!diag_cmp(event,"lookup-miss");
        bool ok=!diag_cmp(event,"lookup")||!diag_cmp(event,"library");
        klog("[win32] demand pid=%u op=%s dll=%s symbol=%s ok=%u",t->process->pid,
             lookup?"lookup":"library",dll,lookup?reason:"-",ok?1u:0u);
        return;
demand_overflow:
        demand_lost(t,s);
        return;
    }
    diag_name(module,sizeof(module),p+i+8);
    if (gdi) {
        static const char *const paths[]={"rows","mono","expand","rop16"};
        if (diag_cmp(module,"gdi32.dll") || !t->task) return;
        bool flush=!diag_cmp(reason,"flush"),wait=!diag_cmp(reason,"wait");
        if (wait || flush) {
            struct w32_word_report words[2];unsigned count=0;
            uint32_t flags=irq_save();
            struct w32_wait_budget *v=wait_budget(s,t->tid,wait);
            if (v) {
                v->defer_word=wait;
                if (wait) a->status=1;
                else {
                    count=v->pending;v->pending=0;
                    for (unsigned i=0;i<count;i++) words[i]=v->words[i];
                    if (t->background) {s->wait_trace_dropped+=count;count=0;}
                }
            }
            irq_restore(flags);
            if (wait) return;
            for (unsigned i=0;i<count;i++)
                wait_report(t,W32_WORD,words[i].object,0,0,words[i].expected,
                            words[i].wall,words[i].blocked,words[i].dropped);
        }
        bool begin=!strncmp(reason,"begin:",6),held=!strncmp(reason,"held:",5);
        unsigned n=0;
        if (!flush) {
            if (!begin && !held && strncmp(reason,"end:",4)) return;
            const char *path=reason+(begin?6:held?5:4);
            while (n<W32_GDI_PATHS && diag_cmp(paths[n],path)) n++;
            if (n==W32_GDI_PATHS) return;
        }
        uint32_t flags=irq_save();
        unsigned slot=0;
        while (slot<W32_GDI_THREADS && s->gdi[slot].tid && s->gdi[slot].tid!=t->tid) slot++;
        if (slot==W32_GDI_THREADS) {s->gdi_dropped++;irq_restore(flags);return;}
        struct w32_gdi_thread *v=&s->gdi[slot];
        if (flush && !v->tid) {irq_restore(flags);return;}
        if (!v->tid) {v->tid=t->tid;v->report_at=g_ticks;}
        if (!flush) w32_gdi_charge(v,n,begin,t->task->user_ticks,t->task->kernel_ticks,g_ticks);
        bool emit=!v->depth && g_ticks-v->report_at>=1000;
        if (emit && t->background) {
            /* Per-thread costs cannot be drained by another thread's
             * release. Retire them here without output, including held
             * markers whose caller will never request a normal DRAIN. */
            for (unsigned k=0;k<W32_GDI_PATHS;k++) if (v->costs[k].calls) s->gdi_dropped++;
            memset(v->costs,0,sizeof(v->costs));v->report_at=g_ticks;emit=false;
        }
        if (held) {a->status=emit;irq_restore(flags);return;}
        struct w32_gdi_thread snapshot={0};
        uint32_t dropped=s->gdi_dropped;
        if (emit) {
            snapshot=*v;memset(v->costs,0,sizeof(v->costs));v->report_at=g_ticks;
        }
        irq_restore(flags);
        if (emit) gdi_cost_report(t->process->pid,&snapshot,dropped);
        return;
    }
    if (frames) {
        if (diag_cmp(module,"comctl32.dll") && diag_cmp(module,"msvfw32.dll")) return;
        uint32_t values[8]={0};unsigned pos=0;
        for (unsigned k=0;k<8;k++) {
            if (reason[pos]<'0' || reason[pos]>'9') return;
            while (reason[pos]>='0' && reason[pos]<='9') {
                unsigned digit=reason[pos++]-'0';
                if (values[k]>(UINT32_MAX-digit)/10) return;
                values[k]=values[k]*10+digit;
            }
            if (k<7 ? reason[pos++]!=':' : reason[pos]!=0) return;
        }
        if (!values[1]) return;
        uint32_t flags=irq_save();
        if (g_ticks-s->frame_second>=1000) {s->frame_second=g_ticks;s->frame_records=0;}
        if (s->frame_records++>=16) {s->frame_dropped++;irq_restore(flags);return;}
        uint32_t dropped=s->frame_dropped;s->frame_dropped=0;irq_restore(flags);
        /* Producer emits at most one summary per stream per second and
         * one final summary. Payload is numbers only, never media text. */
        w32_log("[win32] frames pid=%u tid=%u module=%s stream=%u frames=%u avg_us=%llu max_ms=%u mask_hits=%u source=%ux%u@%u suppressed=%u",
            t->process->pid,t->tid,module,values[0],values[1],(uint64_t)values[2]*1000/values[1],values[3],values[4],values[5],values[6],values[7],dropped);
        return;
    }
    if(relocated || startup || !diag_cmp(event,"load"))profile_refresh(t->process);
    if(cd_request){
        if(t->process->w32->nt_version)protect_note(t,PROTECT_API,"nt-cdrom-ioctl",reason);
        return;
    }
    if(cd_file){protect_note(t,PROTECT_API,"nt-cdrom-file",reason);return;}
    if(protect){
        /* fx-safedisc round 7: "query" only asks for the answer above
         * (ntdll prologue.c, before it measures a DLL's exports). */
        if(!diag_cmp(reason,"query"))return;
        unsigned colon=0;while(reason[colon]&&reason[colon]!=':')colon++;
        if(!colon)return;
        const char *detail=reason[colon]?reason+colon+1:"";
        reason[colon]=0;
        w32_protect_note(t,false,reason,detail);
        return;
    }
    if(winsock){
        /* Bounded per process: 64 records, then one suppressed line. The
         * payload is untrusted: a function name, a colon, a decimal error. */
        unsigned colon=0;while(reason[colon]&&reason[colon]!=':')colon++;
        if(!colon||!reason[colon]||!reason[colon+1]||diag_cmp(module,"wsock32.dll"))return;
        for(unsigned k=colon+1;reason[k];k++)if(reason[k]<'0'||reason[k]>'9')return;
        if(s->winsock>=64){
            if(s->winsock==64){s->winsock++;klog("[win32] winsock pid=%u suppressed",t->process->pid);}
            return;
        }
        s->winsock++;reason[colon]=0;
        klog("[win32] winsock pid=%u tid=%u site=%s error=%s",t->process->pid,t->tid,reason,reason+colon+1);
        return;
    }
    if(wine){
        /* Bounded per process: 64 records, then one suppressed line. The
         * payload is untrusted: a class, a colon and a function token. */
        unsigned colon=0;while(reason[colon]&&reason[colon]!=':')colon++;
        if(!reason[colon]||!reason[colon+1])return;
        reason[colon]=0;
        if(diag_cmp(reason,"err")&&diag_cmp(reason,"fixme"))return;
        if(s->wine>=64){
            if(s->wine==64){s->wine++;klog("[win32] wine pid=%u suppressed",t->process->pid);}
            return;
        }
        s->wine++;
        klog("[win32] wine pid=%u tid=%u class=%s channel=%s function=%s",t->process->pid,t->tid,reason,module,reason+colon+1);
        return;
    }
    if(d3d_query){
        /* Bounded per process: 128 records, then one suppressed line (the
         * DLL sends each distinct answer once, at most 96 plus 16 deciding
         * ones per module), then at most 16 deciding answers. The payload is
         * untrusted: a query of the table below and nine hexadecimal
         * numbers of one to eight digits; the record prints the table's
         * name and the numbers, never received text. */
        unsigned version=!diag_cmp(module,"d3d8.dll")?8u:!diag_cmp(module,"d3d9.dll")?9u:0u;
        if(!version)return;
        unsigned colon=0;while(reason[colon]&&reason[colon]!=':')colon++;
        if(!reason[colon])return;
        reason[colon]=0;
        int api=-1;
        for(unsigned k=0;k<sizeof(d3d_query_apis)/sizeof(*d3d_query_apis);k++)if(!diag_cmp(reason,d3d_query_apis[k]))api=(int)k;
        if(api<0)return;
        uint32_t v[9];unsigned at=colon+1;
        for(unsigned k=0;k<9;k++){
            unsigned digits=0;uint32_t x=0;
            for(;reason[at]&&reason[at]!=':';at++,digits++){
                unsigned c=(uint8_t)reason[at];
                if(digits>=8||!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return;
                x=x<<4|(c<='9'?c-'0':c-'a'+10);
            }
            if(!digits||(k<8&&reason[at]!=':')||(k==8&&reason[at]))return;
            v[k]=x;at++;
        }
        /* fx-gtad3d round 3 (review r2 finding 3): the answers that decide
         * a program's path (GetDeviceCaps, CreateDevice, a failed HRESULT,
         * no adapter or no mode) keep 16 records of their own after the
         * 128: a long enumeration cannot hide them. */
        bool counted=api==0||api==2;
        bool deciding=api==9||api==10||(counted?v[4]==0:(v[4]&0x80000000u)!=0);
        if(s->d3d_query>=128){
            if(s->d3d_query==128){s->d3d_query++;klog("[win32] d3d-query pid=%u suppressed",t->process->pid);}
            if(!deciding||s->d3d_query_reserved>=16)return;
            s->d3d_query_reserved++;
        } else s->d3d_query++;
        klog("[win32] d3d-query pid=%u tid=%u version=%u api=%s adapter=%u args=%x:%x:%x result=%08x values=%x:%x:%x:%x",
             t->process->pid,t->tid,version,d3d_query_apis[api],v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8]);
        return;
    }
    if(dinput){
        /* fx-gtamenu: bounded per process, 64 records, then one suppressed
         * line (the DLL sends one per device, call and answer). The payload
         * is untrusted: a call of the table above and five hexadecimal
         * numbers of one to eight digits (device kind, argument, HRESULT,
         * calls, extra); the record prints the table's name and the
         * numbers, never received text. */
        if(diag_cmp(module,"dinput.dll"))return;
        unsigned colon=0;while(reason[colon]&&reason[colon]!=':')colon++;
        if(!reason[colon])return;
        reason[colon]=0;
        int api=-1;
        for(unsigned k=0;k<sizeof(dinput_apis)/sizeof(*dinput_apis);k++)if(!diag_cmp(reason,dinput_apis[k]))api=(int)k;
        if(api<0)return;
        uint32_t v[5];unsigned at=colon+1;
        for(unsigned k=0;k<5;k++){
            unsigned digits=0;uint32_t x=0;
            for(;reason[at]&&reason[at]!=':';at++,digits++){
                unsigned c=(uint8_t)reason[at];
                if(digits>=8||!((c>='0'&&c<='9')||(c>='a'&&c<='f')))return;
                x=x<<4|(c<='9'?c-'0':c-'a'+10);
            }
            if(!digits||(k<4&&reason[at]!=':')||(k==4&&reason[at]))return;
            v[k]=x;at++;
        }
        if(s->dinput>=64){
            if(s->dinput==64){s->dinput++;klog("[win32] dinput pid=%u suppressed",t->process->pid);}
            return;
        }
        s->dinput++;
        klog("[win32] dinput pid=%u tid=%u api=%s device=%u arg=%x result=%08x calls=%u extra=%x",
             t->process->pid,t->tid,dinput_apis[api],v[0],v[1],v[2],v[3],v[4]);
        return;
    }
    if(wine_text){
        /* Bounded per process: 32 records, then one suppressed line. The
         * payload is untrusted: err or warn, a function token, a text token
         * (diag_token above), from the d3d or winediag channel.
         * fx-gtad3d round 2 (review r1 finding 1): only literals of
         * wine_text_lines and numbers are printed. A text that is no line of
         * its function, class and channel is recorded as "unlisted", without
         * its text; a function that is no WineD3D adapter-creation site is
         * not recorded. */
        unsigned colon=0;while(reason[colon]&&reason[colon]!=':')colon++;
        if(!reason[colon])return;
        unsigned second=colon+1;while(reason[second]&&reason[second]!=':')second++;
        if(second==colon+1||!reason[second]||!reason[second+1])return;
        reason[colon]=0;reason[second]=0;
        bool err=!diag_cmp(reason,"err"),winediag=!diag_cmp(module,"winediag");
        if((!err&&diag_cmp(reason,"warn"))||(!winediag&&diag_cmp(module,"d3d")))return;
        int site=-1,line=-1;uint32_t v[3]={0,0,0};
        for(unsigned k=0;k<sizeof(wine_text_lines)/sizeof(*wine_text_lines)&&line<0;k++){
            if(diag_cmp(wine_text_lines[k].function,reason+colon+1))continue;
            if(site<0)site=(int)k;
            uint32_t got[3]={0,0,0};
            if(wine_text_lines[k].cls==(err?WT_ERR:WT_WARN)&&wine_text_lines[k].channel==(winediag?WT_WINEDIAG:WT_D3D)&&
               wine_text_match(wine_text_lines[k].message,reason+second+1,got,0)){
                line=(int)k;v[0]=got[0];v[1]=got[1];v[2]=got[2];
            }
        }
        if(site<0)return;
        if(s->wine_text>=32){
            if(s->wine_text==32){s->wine_text++;klog("[win32] wine-text pid=%u suppressed",t->process->pid);}
            return;
        }
        s->wine_text++;
        klog("[win32] wine-text pid=%u tid=%u class=%s channel=%s function=%s message=%s values=%x:%x:%x",
             t->process->pid,t->tid,err?"err":"warn",winediag?"winediag":"d3d",wine_text_lines[site].function,
             line>=0?wine_text_lines[line].message:"unlisted",v[0],v[1],v[2]);
        return;
    }
    if(is5){
        if(s->is5_logged)return;
        s->is5_logged=true;
        klog("[win32] is5 path=fallback reason=%s module=%s pid=%u",reason,module,t->process->pid);
        return;
    }
    if(w16_stop){
        if(s->w16_stop_logged)return;
        s->w16_stop_logged=true;
        klog("[win32] win16 host-stop reason=%s module=%s pid=%u",reason,module,t->process->pid);
        return;
    }
    if(relocated){
        /* The payload is untrusted: the base must start a mapped range of
         * the caller's own address space covering the size; the kernel owns
         * the pid. Bounded per process. */
        uint32_t v[3];
        if(!diag_relocated(reason,v)||v[0]==v[1]||!v[2]||(v[1]&4095)||v[2]>UINT32_MAX-v[1]||
           !t->process->memory||!ua_range(t->process->memory,v[1],v[2],PROT_READ))return;
        if(s->modules>=W32_DIAG_MODULE_RECORDS){
            if(s->modules==W32_DIAG_MODULE_RECORDS){s->modules++;klog("[win32] module pid=%u suppressed",t->process->pid);}
            return;
        }
        s->modules++;
        klog("[win32] module pid=%u name=%s preferred=%08x base=%08x size=%08x",t->process->pid,module,v[0],v[1],v[2]);
        return;
    }
    if(startup){
        /* Four bounded, ordered milestones per process. Kernel time/PID/TID
         * correlate loader mapping, graph binding and serialized TLS/DllMain
         * dispatch with desktop first-frame; payloads are still untrusted. */
        static const char *const stages[]={"begin","mapped","bound","ready"};
        if(s->startup_stage>=4 || diag_cmp(reason,stages[s->startup_stage]))return;
        s->startup_stage++;
        klog("[win32] startup pid=%u tid=%u stage=%s tick_ms=%llu module=%s",
             t->process->pid,t->tid,reason,(unsigned long long)w32_now(),module);
        return;
    }
    bool warning=!diag_cmp(event,"warning")||!diag_cmp(reason,"newer-subsystem-version")||
        !diag_cmp(reason,"raw-data-zero-filled")||!diag_cmp(reason,"delay-iat-without-names")||
        !diag_cmp(reason,"bound-iat-without-names")||
        /* fx-gta3: an accepted misaligned import table and an ignored
         * out-of-image OriginalFirstThunk (sdk/pe/pe.c) */
        !diag_cmp(reason,"import-thunk-unaligned-accepted")||
        !diag_cmp(reason,"import-lookup-outside-image-ignored");
    if(warning&&s->warnings>=64){if(s->suppressed!=UINT32_MAX)s->suppressed++;return;}
    if(warning)s->warnings++;
    klog("[win32] %s check=%s module=%s pid=%u tid=%u",event,reason,module,t->process->pid,t->tid);
}
/* The owner is passed, not looked up by pid: a refusal queued while the
 * process is being spawned (w32_spawn) comes before proc_find publishes it. */
static bool diag_enqueue(struct process *owner,const struct ciuki_w32_fault *f){
    if(w32_fault_count==16){klog("[win32] warning check=dialog-queue-full pid=%u",f->pid);return false;}
    const struct ciuki_credential *credential=security_credential(owner);
    if(!credential)return false;
    w32_fault_session[(w32_fault_head+w32_fault_count)%16]=credential->session_id;
    w32_fault_queue[(w32_fault_head+w32_fault_count)%16]=*f;w32_fault_count++;return true;
}
void w32_refusal_queue(struct process *p,uint32_t reason,const char *module,uint32_t error){
    if(reason<1||reason>W32_REFUSE_WIN16)return;
    struct w32_diagnostic_state *s=p->w32?p->w32->diagnostics:0;
    if(s){if(s->refused&(1u<<reason))return;s->refused|=1u<<reason;}
    const char *reasons[]={"","msi","driver","runtime","missing-dll","missing-export","invalid-image","no-server","win16"};
    struct ciuki_w32_fault f={.kind=W32_REPORT_REFUSE,.pid=p->pid,.code=reason,.offset=error};
    diag_name(f.exe,sizeof(f.exe),p->name);diag_name(f.module,sizeof(f.module),module);diag_enqueue(p,&f);
    klog("[win32] refuse %s pid=%u module=%s error=%u",reasons[reason],p->pid,f.module,error);
}
/* fx-ddraw8: the crash dialog must be visible over a full-screen lease. */
extern void display_present_holder_fault(uint32_t) __attribute__((weak));
void w32_crash_capture(struct proc_thread *t,const struct ciuki_w32_context *c,uint32_t code,const char *module,uint32_t base){
    struct w32_diagnostic_state *s=diag_state(t->process);if(!s||s->crashed)return;
    s->crashed=true;t->process->w32->exit_reason=W32_EXIT_CRASH;
    struct ciuki_w32_fault f={.kind=W32_REPORT_CRASH,.pid=t->process->pid,.tid=t->tid,.code=code,.eip=c->eip,.offset=base<=c->eip?c->eip-base:0};
    uint32_t regs[9]={c->eax,c->ebx,c->ecx,c->edx,c->esi,c->edi,c->ebp,c->esp,c->eflags};memcpy(f.registers,regs,sizeof(regs));
    diag_name(f.exe,sizeof(f.exe),t->process->name);diag_name(f.module,sizeof(f.module),module);
    uint32_t resolved=base;diag_module(t->process,c->eip,f.module,&resolved);
    if(resolved<=c->eip)f.offset=c->eip-resolved;
    char clean[64]={0};diag_name(clean,sizeof(clean),f.module);memcpy(f.module,clean,sizeof(clean));
    for(unsigned i=0;i<8;i++)if(c->esp<=UINT32_MAX-4*i&&ua_range(t->process->memory,c->esp+4*i,4,PROT_READ)&&!ua_read(t->process->memory,&f.stack[i],c->esp+4*i,4))f.valid|=1u<<i;
    /* Short keys keep the complete numeric facts inside one protected record.
     * fx-hlnew: f= the x87 control and status words and the MXCSR of the
     * crashing context (ffffffff: no FXSAVE image), u= the first time the
     * kernel saw an unmasked x87/SSE exception in this thread and that
     * FCW:MXCSR (0 = never); trial upd12o's c000008f records had neither. */
    uint32_t mxcsr=0xffffffffu;if(c->flags&0x20)memcpy(&mxcsr,c->extended+24,4);
    const struct task *task=t->task;
    w32_log("[win32] crash pid=%u tid=%u code=%08x module=%s+%08x eip=%08x r=%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x s=%02x:%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x f=%04x:%04x:%08x u=%u:%04x:%04x",
        f.pid,f.tid,f.code,f.module,f.offset,f.eip,regs[0],regs[1],regs[2],regs[3],regs[4],regs[5],regs[6],regs[7],regs[8],f.valid,
        f.stack[0],f.stack[1],f.stack[2],f.stack[3],f.stack[4],f.stack[5],f.stack[6],f.stack[7],
        c->floating.control&0xffffu,c->floating.status&0xffffu,mxcsr,
        task?task->fpu_unmask_ms:0,task?task->fpu_unmask_state&0xffffu:0,task?task->fpu_unmask_state>>16:0);
    s->dialog_queued=diag_enqueue(t->process,&f);
    if(display_present_holder_fault)display_present_holder_fault(f.pid);
}
/* f5-19b P6/f5-16: the Win16 crash record (kind W32_REPORT_WIN16_FAULT,
 * the 64-byte record in `module`); the host process ends as a crash, so the
 * group ledger treats it as an abnormal host exit. */
void w32_win16_crash_report(struct proc_thread *t,const void *record,uint32_t bytes,uint32_t code,uint32_t ip,uint32_t address,
                            const uint32_t registers[9],const uint32_t stack[8],uint32_t valid){
    struct w32_diagnostic_state *s=diag_state(t->process);if(!s||s->crashed||bytes!=64)return;
    s->crashed=true;t->process->w32->exit_reason=W32_EXIT_CRASH;
    struct ciuki_w32_fault f={.kind=W32_REPORT_WIN16_FAULT,.pid=t->process->pid,.tid=t->tid,.code=code,.eip=ip,.offset=address,.valid=valid};
    memcpy(f.registers,registers,sizeof(f.registers));memcpy(f.stack,stack,sizeof(f.stack));
    diag_name(f.exe,sizeof(f.exe),t->process->name);memcpy(f.module,record,64);
    w32_log("[win32] win16 crash pid=%u tid=%u code=%08x ip=%04x address=%08x",f.pid,f.tid,code,ip,address);
    s->dialog_queued=diag_enqueue(t->process,&f);
    if(display_present_holder_fault)display_present_holder_fault(f.pid);
}
/* G13 (ER-1, SY-8): a native program killed by a processor fault goes to the
 * same desktop mailbox as a Win32 crash, so the desktop shows "has performed
 * an illegal operation" and writes the crash file (the Dr. Watson snapshot,
 * RK-tools Table 27.1). Only while a desktop is running or being restarted:
 * nobody would drain the queue otherwise. */
extern bool supervisor_desktop_expected(void) __attribute__((weak));
void native_fault_report(struct proc_thread *t,const struct trap_frame *tf,uint32_t address){
    struct process *p=t->process;
    if(!tf||(tf->cs&3)!=3||p->personality!=PROC_NATIVE)return;
    uint32_t error=tf->err&0xffffffu;
    klog("[fault] native pid=%u tid=%u name=%s vector=%u error=%08x eip=%08x address=%08x",
        p->pid,t->tid,p->name,tf->vector,tf->err,tf->eip,address);
    if(!supervisor_desktop_pid()&&!(supervisor_desktop_expected&&supervisor_desktop_expected()))return;
    for(unsigned i=0;i<w32_fault_count;i++)
        if(w32_fault_queue[(w32_fault_head+i)%16].pid==p->pid&&w32_fault_queue[(w32_fault_head+i)%16].kind==W32_REPORT_NATIVE_FAULT)return;
    struct ciuki_w32_fault f={.kind=W32_REPORT_NATIVE_FAULT,.pid=p->pid,.tid=t->tid,.code=(tf->vector&0xffu)|error<<8,.eip=tf->eip,.offset=address};
    uint32_t regs[9]={tf->eax,tf->ebx,tf->ecx,tf->edx,tf->esi,tf->edi,tf->ebp,tf->user_esp,tf->eflags};memcpy(f.registers,regs,sizeof(regs));
    diag_name(f.exe,sizeof(f.exe),p->name);
    for(unsigned i=0;i<8;i++)
        if(tf->user_esp<=UINT32_MAX-4*i-3&&ua_range(p->memory,tf->user_esp+4*i,4,PROT_READ)&&!ua_read(p->memory,&f.stack[i],tf->user_esp+4*i,4))f.valid|=1u<<i;
    diag_enqueue(p,&f);
}
static bool diag_crash_closed(void *arg){struct process *p=arg;return p->state!=PROC_LIVE||!proc_find(supervisor_desktop_pid());}
/* ---- fx-peimage round 2: the "insert the disk" prompt -------------------
 * A page of a running program's image must be read again from a removable
 * disk that was removed or replaced. Windows 95/98 volume tracking stops and
 * asks for the disk ("Please insert disk with serial number <n> in drive
 * <x>", Microsoft KB Q129973; KB 150582: "prompting users to either insert
 * the original disk or cancel"), as Windows 3.x's INT 24h box did ("Cannot
 * read from drive A: (Cancel) (Retry)", KB Q69027); Windows NT raises the
 * {No Disk} / {Wrong Volume} hard error (MS-ERREF 0xC0000013 / 0xC0000012;
 * IoRaiseHardError, IoIsErrorUserInduced), and its file system resubmits the
 * request after Retry (Microsoft fastfat FatPopUpFileCorrupt/FatRaiseStatus:
 * "The Irp will be completed by Io or resubmitted"). SetErrorMode's
 * SEM_FAILCRITICALERRORS: "the system does not display the
 * critical-error-handler message box. Instead, the system sends the error
 * to the calling process" (Microsoft SetErrorMode). Wine has no such prompt
 * (Wine 10.0 NtRaiseHardError is a stub, dlls/ntdll/unix/system.c).
 * The prompt goes to the desktop through the crash mailbox (kind
 * W32_REPORT_HARD_ERROR); the faulting thread waits for W32_REPORT_ANSWER,
 * the end of its process or of the desktop (Cancel). Prompts are
 * serialized system-wide, as NT's default hard-error mode serializes them
 * (Microsoft "hard error popup mode", mode 0). */
#define W32_HARD_ERRORS 8u
static struct { uint32_t id, pid, response; } w32_hard_errors[W32_HARD_ERRORS];
static uint32_t w32_hard_error_ids;
static void hard_error_unqueue(uint32_t id){
    uint32_t f=irq_save();
    unsigned kept=0,n=w32_fault_count;
    for (unsigned i=0;i<n;i++) {
        unsigned from=(w32_fault_head+i)%16;
        if (w32_fault_queue[from].kind==W32_REPORT_HARD_ERROR&&w32_fault_queue[from].eip==id) continue;
        unsigned to=(w32_fault_head+kept)%16;
        if (to!=from) { w32_fault_queue[to]=w32_fault_queue[from]; w32_fault_session[to]=w32_fault_session[from]; }
        kept++;
    }
    w32_fault_count=kept;irq_restore(f);
}
struct hard_error_wait {unsigned slot;struct process *p;};
static bool hard_error_done(void *arg){
    const struct hard_error_wait *w=arg;
    return w32_hard_errors[w->slot].response||w->p->state!=PROC_LIVE||!proc_find(supervisor_desktop_pid());
}
uint32_t w32_hard_error(struct proc_thread *t,uint32_t status,unsigned drive,uint32_t serial,bool serial_known,const char *label){
    struct process *p=t->process;
    if(!p->w32||(p->w32->error_mode&1u)||!supervisor_desktop_pid()||!proc_find(supervisor_desktop_pid())){
        klog("[win32] hard-error pid=%u tid=%u status=%08x drive=%c response=cancel reason=%s",p->pid,t->tid,status,
             'A'+(drive%26),p->w32&&(p->w32->error_mode&1u)?"sem-failcriticalerrors":"no-desktop");
        return W32_HARD_ERROR_CANCEL;
    }
    unsigned slot=W32_HARD_ERRORS;
    for(unsigned i=0;i<W32_HARD_ERRORS&&slot==W32_HARD_ERRORS;i++)if(!w32_hard_errors[i].id)slot=i;
    if(slot==W32_HARD_ERRORS)return W32_HARD_ERROR_CANCEL;
    uint32_t id=++w32_hard_error_ids;if(!id)id=++w32_hard_error_ids;
    w32_hard_errors[slot].id=id;w32_hard_errors[slot].pid=p->pid;w32_hard_errors[slot].response=0;
    struct ciuki_w32_fault f={.kind=W32_REPORT_HARD_ERROR,.pid=p->pid,.tid=t->tid,.code=status,.eip=id,.offset=drive,.valid=serial};
    f.registers[0]=serial_known;
    diag_name(f.exe,sizeof(f.exe),p->name);diag_name(f.module,sizeof(f.module),label?label:"");
    if(!diag_enqueue(p,&f)){w32_hard_errors[slot].id=0;return W32_HARD_ERROR_CANCEL;}
    klog("[win32] hard-error pid=%u tid=%u status=%08x drive=%c serial=%04x-%04x id=%u",p->pid,t->tid,status,
         'A'+(drive%26),serial>>16,serial&0xffffu,id);
    if(display_present_holder_fault)display_present_holder_fault(p->pid);
    struct hard_error_wait w={slot,p};
    while(!hard_error_done(&w))kwait_wait_until(&w32_changed,hard_error_done,&w,deadline_after_ms(1000));
    uint32_t response=w32_hard_errors[slot].response==W32_HARD_ERROR_RETRY?W32_HARD_ERROR_RETRY:W32_HARD_ERROR_CANCEL;
    w32_hard_errors[slot].id=0;w32_hard_errors[slot].response=0;
    hard_error_unqueue(id); /* never shown: the desktop went away */
    klog("[win32] hard-error pid=%u id=%u response=%s",p->pid,id,response==W32_HARD_ERROR_RETRY?"retry":"cancel");
    return response;
}
static uint32_t hard_error_answer(struct process *desktop,struct ciuki_w32_report_args *a){
    for(unsigned i=0;i<W32_HARD_ERRORS;i++){
        if(w32_hard_errors[i].id!=a->code||w32_hard_errors[i].response)continue;
        struct process *victim=proc_find(w32_hard_errors[i].pid);
        if(!victim||!security_same(desktop,victim))return W32_STATUS_ACCESS_DENIED;
        w32_hard_errors[i].response=a->base;a->result=1;if(w32_changed_wake)w32_changed_wake();
        return 0;
    }
    return 0; /* answered already, or the program ended: nothing waits */
}
uint32_t w32_report_call(struct proc_thread *t,struct ciuki_w32_report_args *a){
    struct process *p=t->process;
    if(a->action==W32_REPORT_NEXT||a->action==W32_REPORT_CLOSE||a->action==W32_REPORT_ANSWER){
        if(!p->w32||p->w32->service!=W32_SERVICE_DESKTOP||p->pid!=supervisor_desktop_pid())return W32_STATUS_ACCESS_DENIED;
        if(a->action==W32_REPORT_ANSWER)return hard_error_answer(p,a);
        if(a->action==W32_REPORT_CLOSE){
            struct process *victim=proc_find(a->code);
            if(victim&&security_same(p,victim)&&victim->w32&&victim->w32->diagnostics&&victim->w32->diagnostics->crashed)proc_stop(victim,victim->raw_exit,0);
            return 0;
        }
        const struct ciuki_credential *credential=security_credential(p);
        if(!credential||!security_process_live(p))return W32_STATUS_ACCESS_DENIED;
        while(w32_fault_count&&w32_fault_session[w32_fault_head]!=credential->session_id){
            w32_fault_head=(w32_fault_head+1)%16;w32_fault_count--;
        }
        if(w32_fault_count){
            if(copy_to_user(a->buffer,&w32_fault_queue[w32_fault_head],sizeof(struct ciuki_w32_fault)))return W32_STATUS_ACCESS_VIOLATION;
            w32_fault_head=(w32_fault_head+1)%16;w32_fault_count--;a->result=1;
        }return 0;
    }
    if(p->personality!=PROC_WIN32)return W32_STATUS_ACCESS_DENIED;
    if(a->action==W32_REPORT_WIN16_FAULT){
        if(!p->w32 || !p->w32->w16_host || !p->w32->w16_group)return W32_STATUS_ACCESS_DENIED;
        struct ciuki_w32_win16_fault f;struct ciuki_w32_context c;
        if(copy_from_user(&f,a->buffer,sizeof(f)) || copy_from_user(&c,a->context,sizeof(c)))return W32_STATUS_ACCESS_VIOLATION;
        if(f.version!=1 || f.module[8] || f.thunk_module[8])return W32_STATUS_INVALID_PARAMETER;
        /* Membership is kernel-owned. The host supplies only diagnostic
         * module/thunk metadata, never an authority or a continuation. */
        f.group=p->w32->w16_group->id;f.generation=p->w32->w16_group->generation;
        w32_log("[win16] fault pid=%u tid=%u cs=%04x ip=%08x ss=%04x sp=%08x ds=%04x es=%04x module=%s segment=%u thunk=%s.%u group=%u gen=%u vector=%u error=%08x address=%08x",
            p->pid,t->tid,f.cs,c.eip,f.ss,c.esp,f.ds,f.es,f.module,f.segment,f.thunk_module,f.thunk_ordinal,
            f.group,f.generation,f.vector,f.error_code,f.address);
        /* One record for kernel-named and host-reported Win16 faults: the
         * desktop gets the 64-byte record and the 16-bit registers. */
        /* Full width: a USE32 (f5-19e) frame needs EIP/ESP and 32-bit registers. */
        uint32_t regs[9]={c.eax,c.ebx,c.ecx,c.edx,c.esi,c.edi,c.ebp,c.esp,c.eflags},stack[8]={0},valid=0;
        w32_win16_stack_words(p,f.ss,c.esp,stack,&valid);
        w32_win16_crash_report(t,&f,sizeof f,(f.vector&0xffu)|(f.error_code&0xffffffu)<<8,c.eip,f.address,regs,stack,valid);
        p->raw_exit=(int)a->code;
        return 0;
    }
    if(a->action==W32_REPORT_REASON){if(a->code!=W32_EXIT_RESTART)return W32_STATUS_INVALID_PARAMETER;p->w32->exit_reason=a->code;return 0;}
    char module[64]={0};
    if(a->module){for(unsigned i=0;i<sizeof(module)-1;i++){if(a->module>UINT32_MAX-i||copy_from_user(module+i,a->module+i,1))return W32_STATUS_ACCESS_VIOLATION;if(!module[i])break;}}
    if(a->action==W32_REPORT_CRASH){
        struct ciuki_w32_context c;if(copy_from_user(&c,a->context,sizeof(c)))return W32_STATUS_ACCESS_VIOLATION;
        w32_crash_capture(t,&c,a->code,module,a->base);p->raw_exit=(int)a->code;
        if(p->w32->diagnostics&&p->w32->diagnostics->dialog_queued&&p->w32->endpoint[0]){
            while(!diag_crash_closed(p))kwait_wait_until(&w32_changed,diag_crash_closed,p,deadline_after_ms(1000));
        }
        return 0;
    }
    if(a->code<1||a->code>7)return W32_STATUS_INVALID_PARAMETER;
    w32_refusal_queue(p,a->code,module,a->base);return 0;
}
uint32_t w32_initial_cw(struct process *p){
    return p&&p->w32&&p->w32->diagnostics&&(p->w32->diagnostics->mask&W32_SHIM_BIT(W32_SH_FPU_CW))?p->w32->diagnostics->cw:0x027f;
}
/* fbdev calls this after actual resident transfers, including gamma
 * readbacks. Keep other threads' overlapping traffic separate from the
 * page owner's GDI endpoints. No process search, allocation or I/O. */
void w32_paint_transfer(uint64_t bytes,bool read,bool copy) {
    struct proc_thread *t=g_current ? proc_thread_for(g_current) : 0;
    if (!t || !t->process) return;
    if (read) w32_paint_vram(t,bytes);
    else w32_paint_store(t,bytes,copy);
}
uint32_t w32_task_cw(const struct task *task){struct proc_thread *t=proc_thread_for(task);return w32_initial_cw(t?t->process:0);}
/* fx-cxfpu: a selected caller image had a zero FCW. Its state was applied,
 * with reserved fields normalized, not replaced by the thread's old state.
 * One record per thread and operation, so a program that keeps doing it is
 * named once with the code address it resumes at. */
void w32_fpu_context_note(struct proc_thread *t,unsigned op,uint32_t zero_fcw,uint32_t eip){
    static const char *const ops[]={"continue","raise","set-context"};
    if(!t||!t->task||op>2||(t->task->fpu_context_noted&(1u<<op)))return;
    t->task->fpu_context_noted|=(uint8_t)(1u<<op);
    w32_log("[win32] fpu-context pid=%u tid=%u op=%s zero_fcw=%s eip=%08x applied=caller-state",
        t->process?t->process->pid:0,t->tid,ops[op],
        zero_fcw==(W32_CONTEXT_FP_ZERO_FLOAT|W32_CONTEXT_FP_ZERO_EXTENDED)?"float+extended":
        zero_fcw&W32_CONTEXT_FP_ZERO_FLOAT?"float":"extended",eip);
}
/* fx-peimage round 2: W32_COMPAT action 3 over action 1's user-memory
 * sources (a file snapshot: RVAs through its section table). */
struct compat_user {struct uaddr *memory;uint32_t base;};
static int compat_user_read(void *cookie,uint32_t offset,void *dst,uint32_t bytes){
    const struct compat_user *u=cookie;return ua_read(u->memory,dst,u->base+offset,bytes)?-EIO:0;
}
static uint32_t compat_attributes_call(struct process *p,struct ciuki_w32_compat_args *a){
    if(!w32_compat_attributes)return W32_STATUS_NOT_IMPLEMENTED;
    struct ciuki_w32_compat_attributes *out=w32_alloc(sizeof(*out));if(!out)return W32_STATUS_NO_MEMORY;
    int e=-ENOENT;
    /* The retained spawn entry (a paged image: its header and resource
     * pages come in from the file), else the snapshot bytes action 1 reads. */
    if(!a->source&&!p->w32_source&&w32_image_cache_source_attributes)e=w32_image_cache_source_attributes(p,out);
    if(e==-ENOENT){
        uint32_t source=a->source?a->source:p->w32_source,bytes=a->source?a->source_bytes:p->w32_source_bytes;
        struct compat_user u={p->memory,source};
        e=!source||bytes<84||bytes>512u*1024*1024||!ua_range(p->memory,source,bytes,PROT_READ)?-ENOEXEC:
            w32_compat_attributes(compat_user_read,&u,bytes,false,bytes,out);
    }
    uint32_t status=e==-EIO||e==-ENXIO?0xC0000006u /* STATUS_IN_PAGE_ERROR */:e?W32_STATUS_INVALID_IMAGE_FORMAT:0;
    struct w32_diagnostic_state *s=status?0:diag_state(p);
    if(!status&&!s)status=W32_STATUS_NO_MEMORY;
    if(!status&&copy_to_user(a->settings,out,sizeof(*out)))status=W32_STATUS_ACCESS_VIOLATION;
    if(!status){
        s->timestamp=out->link_date;s->image_size=out->image_size;
        a->timestamp=out->link_date;a->image_size=out->image_size;a->file_size=out->file_size;
    }
    w32_free(out,sizeof(*out));return status;
}
uint32_t w32_compat_call(struct proc_thread *t,struct ciuki_w32_compat_args *a){
    struct process *p=t->process;
    if(a->action==W32_COMPAT_ATTRIBUTES)return compat_attributes_call(p,a);
    if(a->action==1){
        /* fx-dllcache2: the spawn's EXE retained as an image cache entry:
         * its digest is the SHA-256 of exactly the bytes the spawn read (the
         * fingerprint below would hash), computed once (imagecache.c). */
        if(!a->source&&!p->w32_source&&w32_image_cache_source_identity){
            char hex[65];uint32_t stamp,image,file;
            int e=w32_image_cache_source_identity(p,hex,&stamp,&image,&file);
            if(e==-ENOEXEC)return W32_STATUS_INVALID_IMAGE_FORMAT;
            if(!e){
                if(copy_to_user(a->settings,hex,65))return W32_STATUS_ACCESS_VIOLATION;
                struct w32_diagnostic_state *s=diag_state(p);if(!s)return W32_STATUS_NO_MEMORY;
                a->timestamp=stamp;a->image_size=image;s->timestamp=stamp;s->image_size=image;
                a->file_size=file;return 0;
            }
        }
        uint8_t chunk[256],digest[32];struct sha256_ctx hash;sha256_init(&hash);
        uint32_t source=a->source?a->source:p->w32_source,bytes=a->source?a->source_bytes:p->w32_source_bytes;
        if(!source||bytes<84||bytes>512u*1024*1024||!ua_range(p->memory,source,bytes,PROT_READ))return W32_STATUS_INVALID_IMAGE_FORMAT;
        struct ua_pin pin;if(ua_pin(p->memory,&pin,source,bytes,false))return W32_STATUS_ACCESS_VIOLATION;
        for(uint32_t at=0;at<bytes;){unsigned n=bytes-at;if(n>sizeof(chunk))n=sizeof(chunk);
            if(ua_read(p->memory,chunk,source+at,n)){ua_unpin(p->memory,&pin);return W32_STATUS_ACCESS_VIOLATION;}sha256_update(&hash,chunk,n);at+=n;kpreempt_point();}
        ua_unpin(p->memory,&pin);
        sha256_final(&hash,digest);char hex[65];sha256_hex(digest,hex);
        if(copy_to_user(a->settings,hex,65))return W32_STATUS_ACCESS_VIOLATION;
        uint32_t off;if(ua_read(p->memory,&off,source+60,4)||off>bytes-84)return W32_STATUS_INVALID_IMAGE_FORMAT;
        if(ua_read(p->memory,&a->timestamp,source+off+8,4)||ua_read(p->memory,&a->image_size,source+off+80,4))return W32_STATUS_ACCESS_VIOLATION;
        struct w32_diagnostic_state *s=diag_state(p);if(!s)return W32_STATUS_NO_MEMORY;
        s->timestamp=a->timestamp;s->image_size=a->image_size;
        a->file_size=bytes;return 0;
    }
    /* fx-safedisc round 9 (review L2): the settings record is exactly this
     * kernel's struct ciuki_w32_compat (932 bytes since round 8). An NTDLL
     * built for another size (928 bytes before round 8) is refused before
     * anything is read, here as in the dispatcher's record check (records.c),
     * never copied past its buffer. */
    if(a->bytes!=sizeof(struct ciuki_w32_compat))return W32_STATUS_INVALID_PARAMETER;
    struct w32_diagnostic_state *s=diag_state(p);if(!s)return W32_STATUS_NO_MEMORY;
    if(s->configured)return W32_STATUS_ACCESS_DENIED;
    struct ciuki_w32_compat c;if(copy_from_user(&c,a->settings,sizeof(c)))return W32_STATUS_ACCESS_VIOLATION;
    if(c.mask&~(W32_SHIM_BIT(W32_SHIM_COUNT)-1u)||c.heap_pad>65536||c.memory_mib>4096||c.version>5||c.scale>8||c.width>2048||c.height>2048||
        c.fpu_cw>65535||(c.fpu_cw&~0x1f7fu)||(c.fpu_cw&0x300)==0x100||((c.mask&W32_SHIM_BIT(W32_SH_FPU_CW))&&!(c.fpu_cw&0x40))||c.native_dlls[255]||c.w_exports[511]||c.ddraw_importers[127]||
        (c.inherited&~c.mask)||(c.inherited&~W32_SHIM_LAYERS))return W32_STATUS_INVALID_PARAMETER;
    char list[1024];unsigned at=0;list[0]=0;
    const char *names[]={"version","ddraw-555","ddraw-scale","ddraw-windowed","heap-zero","heap-pad","memstatus-cap","io-pit","io-gameport","dll-native","fpu-cw","w-stubs","ddraw-wined3d","secdrv"};
    _Static_assert(sizeof(names)/sizeof(names[0])==W32_SHIM_COUNT,"shim names");
    for(unsigned i=0;i<W32_SHIM_COUNT;i++)if(c.mask&W32_SHIM_BIT(i)){
        int n=ksnprintf(list+at,sizeof(list)-at,"%s%s@1",at?",":"",names[i]);if(n<0||(unsigned)n>=sizeof(list)-at)return W32_STATUS_INVALID_PARAMETER;at+=(unsigned)n;
        uint32_t value=i==W32_SH_HEAP_PAD?c.heap_pad:i==W32_SH_MEMSTATUS_CAP?c.memory_mib:i==W32_SH_FPU_CW?c.fpu_cw:i==W32_SH_DDRAW_SCALE?c.scale:0;
        const char *arg=i==W32_SH_DLL_NATIVE?c.native_dlls:i==W32_SH_W_STUBS?c.w_exports:
            i==W32_SH_DDRAW_WINED3D&&c.ddraw_importers[0]?c.ddraw_importers:0;
        if(i==W32_SH_VERSION){const char *v[]={"","95","me","nt4","2000","xp"};arg=v[c.version];}
        if(arg){
            for(const char *p=arg;*p;p++){unsigned ch=(uint8_t)*p;if(!((ch>='a'&&ch<='z')||(ch>='A'&&ch<='Z')||(ch>='0'&&ch<='9')||ch=='.'||ch=='_'||ch=='-'||ch=='|'||ch=='@'||ch=='?'||ch=='$'))return W32_STATUS_INVALID_PARAMETER;}
            n=ksnprintf(list+at,sizeof(list)-at,"(%s)",arg);
        }else if(i==W32_SH_DDRAW_SCALE&&!c.scale)n=ksnprintf(list+at,sizeof(list)-at,"(mode:%ux%u)",c.width,c.height);
        else if(value||i==W32_SH_HEAP_PAD)n=ksnprintf(list+at,sizeof(list)-at,"(%u)",value);
        else n=0;
        if(n<0||(unsigned)n>=sizeof(list)-at)return W32_STATUS_INVALID_PARAMETER;at+=(unsigned)n;
    }
    /* fx-safedisc round 8: the layers taken from the parent's __COMPAT_LAYER
     * (ntdll shim_start.c), named as in shims=. */
    char inherited[40];unsigned in_at=0;inherited[0]=0;
    for(unsigned i=0;i<W32_SHIM_COUNT;i++)if(c.inherited&W32_SHIM_BIT(i)){
        const char *v[]={"","95","me","nt4","2000","xp"};
        int n=i==W32_SH_VERSION?ksnprintf(inherited+in_at,sizeof(inherited)-in_at,"%s%s@1(%s)",in_at?",":"",names[i],v[c.version]):
                                ksnprintf(inherited+in_at,sizeof(inherited)-in_at,"%s%s@1",in_at?",":"",names[i]);
        if(n<0||(unsigned)n>=sizeof(inherited)-in_at)return W32_STATUS_INVALID_PARAMETER;in_at+=(unsigned)n;
    }
    /* fx-safedisc round 10: the version layer also answers in the PEB.
     * OSMajorVersion (0xa4), OSMinorVersion (0xa8), OSBuildNumber with
     * OSCSDVersion (0xac) and OSPlatformId (0xb0) are what NT's
     * RtlGetVersion and a program reading the PEB directly see; Wine's
     * version_init writes the per-program version there the same way.
     * personality.c fills them with this system's own 4.10.2222 at process
     * creation; GetVersionEx's answer (ntdll shims.c w32_shim_version, the
     * same table, no service pack) must not disagree with them. */
    if((c.mask&W32_SHIM_BIT(W32_SH_VERSION))&&c.version){
        static const uint32_t peb_versions[5][4]={{4,0,950,1},{4,90,3000,1},{4,0,1381,2},{5,0,2195,2},{5,1,2600,2}};
        if(!p->w32_peb||ua_write(p->memory,p->w32_peb+0xa4,peb_versions[c.version-1],sizeof(peb_versions[0])))return W32_STATUS_ACCESS_VIOLATION;
    }
    s->mask=c.mask;s->cw=c.fpu_cw;s->configured=true;
    p->w32->secdrv=(c.mask&W32_SHIM_BIT(W32_SH_SECDRV))!=0;   /* fx-safedisc round 5: files.c secdrv_file */
    p->w32->nt_version=(c.mask&W32_SHIM_BIT(W32_SH_VERSION))&&c.version>=3;   /* fx-safedisc round 7: exception.c */
    if(play_runtime_shims)play_runtime_shims(p,c.mask);
    uint32_t stamp=s->timestamp,image=s->image_size;
    char exe[260];diag_path(exe,p->w32_source_name[0]?p->w32_source_name:p->name);
    w32_log("[win32] start pid=%u exe=%s pe=%08x:%08x shims=%s inherited=%s tick_ms=%llu",p->pid,exe,stamp,image,list,inherited,(unsigned long long)w32_now());
    if(c.mask&W32_SHIM_BIT(W32_SH_FPU_CW)){
        struct ciuki_w32_context context={0};fpu_w32_export(t->task,&context);context.flags=W32_CONTEXT_FLOAT;
        context.floating.control=c.fpu_cw;fpu_w32_import(t->task,&context);
    }
    return 0;
}
bool w32_io_emulate(struct proc_thread *t,struct trap_frame *tf,const uint8_t *code,unsigned n){
    struct w32_diagnostic_state *s=t->process->w32?t->process->w32->diagnostics:0;
    if(!s||!n)return false;
    uint8_t op=code[0];bool in=op==0xe4||op==0xec,out=op==0xe6||op==0xee;
    if(!in&&!out)return false;
    bool imm=op==0xe4||op==0xe6;if(imm&&n<2)return false;
    uint32_t port=imm?code[1]:tf->edx&65535;
    if(port==0x201&&(s->mask&W32_SHIM_BIT(W32_SH_IO_GAMEPORT))){if(in)tf->eax=(tf->eax&~255u)|255;}
    else if((s->mask&W32_SHIM_BIT(W32_SH_IO_PIT))&&((port==0x40&&in)||(port==0x43&&out&&(tf->eax&255)==0))){
        if((out&&!s->pit_latched)||(in&&!s->pit_latched&&!s->pit_byte)){
            uint64_t now=arch_w32_counter();if(now<s->pit_last)now=s->pit_last;s->pit_last=now;
            s->pit_latch=(uint16_t)(0u-(uint16_t)now);s->pit_byte=0;s->pit_latched=true;
        }
        if(in){uint32_t v=s->pit_byte?s->pit_latch>>8:s->pit_latch&255;tf->eax=(tf->eax&~255u)|v;
            s->pit_byte^=1;if(!s->pit_byte)s->pit_latched=false;}
    }else return false;
    tf->eip+=imm?2:1;return true;
}
void w32_diagnostic_exit(struct process *p){
    if(play_runtime_exit)play_runtime_exit(p);
    struct w32_diagnostic_state *s=p->w32->diagnostics;
    if(p->personality!=PROC_WIN32||!p->published||!s||s->exited)return;s->exited=true;
    for (unsigned i=0;i<W32_GDI_THREADS;i++) if (s->gdi[i].tid) gdi_cost_report(p->pid,&s->gdi[i],s->gdi_dropped);
    if (s->wait_trace_dropped) w32_log("[win32] wait-object pid=%u table_dropped=%u",p->pid,s->wait_trace_dropped);
    if(s->trace_state==1) {
        /* The process can exit without a MessageBox or an END from NTDLL. */
        trace_flush(p,s,"exit");
    }else if(s->trace_state==2&&s->trace_lease&&s->trace_ring){
        /* fx-gtamenu round 3 (review r2 N1): a lease ended the window and
         * printed only its newest TRACE_LEASE_LINES without waiting; the
         * kept ring, unchanged since, is written here, pacing at the wire
         * (the display lease was already released: process.c
         * close_resources). Its newest lines repeat the lease dump's.
         * Round 4: only its newest TRACE_EXIT_LINES, as trace_flush caps
         * the exit of a window still open, because PID 1 runs this. */
        trace_dump(p,s,s->trace_ring,"exit",TRACE_EXIT_LINES,trace_sink(true));
    }
    if(s->suppressed)klog("[win32] warning pid=%u suppressed=%u",p->pid,s->suppressed);
    if(s->demand_started)klog("[win32] demand pid=%u op=end count=%u dropped=%u",p->pid,s->demand_count,s->demand_overflow?1u:0u);
    if(s->protect_class_count||s->protect_class_dropped)protect_class_summary(p,s);
    const char *reasons[]={"normal","crash","killed","restart"};unsigned reason=p->w32->exit_reason;if(reason>3)reason=2;
    klog("[win32] exit pid=%u code=%08x reason=%s peak_commit=%u peak_handles=%u threads=%u",p->pid,(uint32_t)p->raw_exit,reasons[reason],p->memory->peak_backing*PAGE_SIZE,p->w32->peak_handles,p->w32->peak_threads);
}
void w32_process_stopping(struct process *p,uint32_t signal){
    if(p->personality!=PROC_WIN32)return;
    /* fx-gtad3d round 3: an ended process names the calls its threads are in. */
    extern void w32_stop_report(struct process *) __attribute__((weak));
    if(signal&&w32_stop_report)w32_stop_report(p);
    struct w32_diagnostic_state *s=diag_state(p);if(!s)return;
    if(signal&&p->w32->exit_reason==W32_EXIT_NORMAL)p->w32->exit_reason=W32_EXIT_KILLED;
    if(!s->configured){
        char name[260];diag_path(name,p->w32_source_name[0]?p->w32_source_name:p->name);
        w32_log("[win32] start pid=%u exe=%s pe=%08x:%08x shims= inherited= tick_ms=%llu",p->pid,name,s->timestamp,s->image_size,(unsigned long long)w32_now());s->configured=true;
    }
}
void w32_diagnostic_cleanup(struct process *p){
    struct w32_diagnostic_state *s=p->w32->diagnostics;if(!s)return;
    while(s->stubs){struct w32_stub_record *r=s->stubs;s->stubs=r->next;w32_free(r,sizeof(*r));}
    while(s->demands){struct w32_stub_record *r=s->demands;s->demands=r->next;w32_free(r,sizeof(*r));}
    trace_ring_free(s->trace_ring);
    if(s->profile_modules)w32_free(s->profile_modules,sizeof(*s->profile_modules));
    w32_free(s,sizeof(*s));p->w32->diagnostics=0;
}
