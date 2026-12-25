/* Startup selection precedes all EXE/DLL callbacks. SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/shims.h>
/* fx-safedisc round 8: compatibility layers pass to child processes, as on
 * Windows XP. Microsoft KB 286705 ("HOW TO: Script Compatibility Layers in
 * Windows XP"): "set __COMPAT_LAYER=[!]layer_name1 [layer_name2 ...]" applies
 * layers, and "the compatibility layer is passed on recursively to any other
 * process that might be spawned"; "set __COMPAT_LAYER=" disables it. A child
 * gets its parent's environment when CreateProcess's lpEnvironment is NULL
 * (CreateProcessW). ReactOS's shim engine (dll/appcompat/apphelp/shimeng.c
 * SeiSetLayerEnvVar, r75262 "Propagate applied layers to child processes")
 * sets the variable to the layers it applied, so the children of a program
 * whose layers came from the database inherit them too.
 * Here the shims that are layers (W32_SHIM_LAYERS: version@1(...),
 * secdrv@1) are the tokens: the process takes those its own entry does not
 * set (the entry wins), the start record names them (ciuki_w32_compat
 * .inherited), and the variable is set to the process's layers, the other
 * tokens (Windows layer names, "!") kept as they are. A child started with
 * the variable cleared, or with an environment without it, inherits none. */
#define LAYER_KEY "__COMPAT_LAYER"
#define LAYER_KEY_CHARS 14u
#define LAYER_ENV_MAX 32767u /* kernel32 environment.c: the block's bound */
static uint32_t wide_len(const WCHAR *s){uint32_t n=0;while(s[n])n++;return n;}
static int layer_entry(const WCHAR *e){
    for(unsigned i=0;i<LAYER_KEY_CHARS;i++){WCHAR c=e[i];if(c>='a'&&c<='z')c=(WCHAR)(c-32);if(c!=(uint8_t)LAYER_KEY[i])return 0;}
    return e[LAYER_KEY_CHARS]=='=';
}
static int layer_space(WCHAR c){return c==' '||c=='\t';}
/* A token that is one of the layer shims: its settings in *out. */
static int layer_token(const WCHAR *t,uint32_t n,struct ciuki_w32_compat *out){
    char text[64];
    if(n&&t[0]=='!'){t++;n--;}
    if(!n||n>=sizeof(text))return 0;
    for(uint32_t i=0;i<n;i++){if(t[i]<0x21||t[i]>0x7e)return 0;text[i]=(char)t[i];}
    text[n]=0;
    return w32_shim_list(text,out)&&out->mask&&!(out->mask&~W32_SHIM_LAYERS);
}
/* Out of line, one settings record: w32_shim_start keeps its own frame under
 * the 4 KiB bound (sizeof(struct ciuki_w32_compat) is 932). */
static __attribute__((noinline)) void shim_layers(const struct w32_services *s){
    struct w32_teb *teb=NtCurrentTeb();
    struct w32_peb *peb=teb?teb->ProcessEnvironmentBlock:0;
    struct w32_process_parameters *p=peb?peb->ProcessParameters:0;
    WCHAR *env=p?p->Environment:0;
    const WCHAR *value=0;uint32_t entry=0,entry_chars=0,chars=0;
    for(uint32_t i=0;env&&env[i];){
        uint32_t k=wide_len(env+i)+1;
        if(!value&&layer_entry(env+i)){value=env+i+LAYER_KEY_CHARS+1;entry=i;entry_chars=k;}
        i+=k;chars=i;
    }
    struct ciuki_w32_compat one;
    uint32_t layer_mask=0,layer_version=0;
    uint32_t foreign=0; /* characters of the tokens that are not layer shims */
    for(uint32_t i=0;value&&value[i];){
        while(layer_space(value[i]))i++;
        uint32_t t=i;while(value[i]&&!layer_space(value[i]))i++;
        if(i==t)continue;
        if(layer_token(value+t,i-t,&one)){
            if((one.mask&W32_SHIM_BIT(W32_SH_VERSION))&&!(layer_mask&W32_SHIM_BIT(W32_SH_VERSION)))layer_version=one.version;
            layer_mask|=one.mask;
        }else foreign+=i-t+1;
    }
    uint32_t inherited=layer_mask&~w32_shims.mask;
    if(inherited&W32_SHIM_BIT(W32_SH_VERSION))w32_shims.version=layer_version;
    w32_shims.mask|=inherited;
    w32_shims.inherited=inherited;
    /* The variable carries the process's layers on to its children. */
    uint32_t mine=w32_shims.mask&W32_SHIM_LAYERS;
    if(!env||!s->alloc||!mine||(mine==layer_mask&&
       (!(mine&W32_SHIM_BIT(W32_SH_VERSION))||w32_shims.version==layer_version)))return;
    char text[64];
    w32_fill(&one,0,sizeof(one));one.mask=mine;one.version=w32_shims.version;
    if(!w32_shim_format(&one,text,sizeof(text))){w32_diag("warning","shims","layer-format");return;}
    uint32_t ours=w32_strlen(text),length=foreign+ours;
    uint32_t total=chars-entry_chars+LAYER_KEY_CHARS+1+length+1+1;
    if(!value)total=chars+LAYER_KEY_CHARS+1+length+1+1;
    if(total>LAYER_ENV_MAX){w32_diag("warning","shims","layer-environment-full");return;}
    WCHAR *block=s->alloc(s->opaque,total*2);
    if(!block){w32_diag("warning","shims","layer-no-memory");return;}
    uint32_t at=0,from=value?entry:chars;
    for(uint32_t i=0;i<from;i++)block[at++]=env[i];
    for(unsigned i=0;i<LAYER_KEY_CHARS;i++)block[at++]=(WCHAR)(uint8_t)LAYER_KEY[i];
    block[at++]='=';
    for(uint32_t i=0;value&&value[i];){
        while(layer_space(value[i]))i++;
        uint32_t t=i;while(value[i]&&!layer_space(value[i]))i++;
        if(i==t||layer_token(value+t,i-t,&one))continue;
        for(uint32_t j=t;j<i;j++)block[at++]=value[j];
        block[at++]=' ';
    }
    for(uint32_t i=0;i<ours;i++)block[at++]=text[i]==','?' ':(WCHAR)(uint8_t)text[i];
    block[at++]=0;
    for(uint32_t i=value?entry+entry_chars:chars;i<chars;i++)block[at++]=env[i];
    block[at++]=0;
    while(at<total)block[at++]=0;
    /* The start block lives as long as the process (services/start.c), as
     * kernel32 keeps it under its own copies (environment.c). */
    p->Environment=block;
}
int w32_shim_start(struct w32_loader *l,const char *exe){
    const struct w32_services *s=l->services;
    w32_fill(&w32_shims,0,sizeof(w32_shims));
    w32_fill(w32_shim_registry,0,sizeof(w32_shim_registry));w32_shim_registry_marker[0]=0;
    struct w32_shim_identity id={.exe=exe};
    if(!s->fingerprint)return 1; /* structural adapters without a kernel identity */
    if(!s->fingerprint(s->opaque,&id))return 0;
    struct w32_shim_match selected={0},override={0};
    struct w32_file f={0};
    if(s->open(s->opaque,"C:\\System\\Win32\\SHIMS.INI",&f)){
        if(!w32_shim_parse(f.bytes,f.size,&id,&selected))w32_diag("warning","shims","invalid-database");
        s->close(s->opaque,&f);
    }
    if(s->compat_database){
        uint8_t *text=s->alloc(s->opaque,W32_SHIM_TEXT_MAX);uint32_t bytes=0;
        if(!text)return 0;
        int result=s->compat_database(s->opaque,text,W32_SHIM_TEXT_MAX,&bytes);
        if(result>0){if(!w32_shim_parse(text,bytes,&id,&override))w32_diag("warning","shims","invalid-override");}
        else if(result<0)w32_diag("warning","shims","override-unavailable");
        s->free(s->opaque,text,W32_SHIM_TEXT_MAX);
    }
    if(selected.conflicts||override.conflicts||(selected.rank&&override.rank))w32_diag("warning","shims","match-conflict");
    w32_shims=override.rank?override.settings:selected.settings;
    shim_layers(s); /* fx-safedisc round 8: __COMPAT_LAYER */
    /* fx-hlplay-gl: the chosen entry's registry-once value, applied by the
     * process start before the entry point (services/start.c). */
    const struct w32_shim_match *chosen=override.rank?&override:&selected;
    w32_fill(w32_shim_registry,0,sizeof(w32_shim_registry));w32_shim_registry_marker[0]=0;
    if(chosen->registry[0]&&w32_shim_registry_marker_name(w32_shim_registry_marker,sizeof(w32_shim_registry_marker),
                                                          exe,id.timestamp,chosen->registry))
        w32_copy_string(w32_shim_registry,sizeof(w32_shim_registry),chosen->registry);
    if(w32_shims.mask&(W32_SHIM_BIT(W32_SH_DDRAW_555)|W32_SHIM_BIT(W32_SH_DDRAW_SCALE)|W32_SHIM_BIT(W32_SH_DDRAW_WINDOWED)))
        w32_diag("warning","ddraw.dll","shim-hook-unavailable");
    return !s->configure||s->configure(s->opaque,&w32_shims,&id);
}
void w32_report_exception(struct w32_exception *r,struct w32_context *c){
    const struct w32_services *s=w32_get_services();
    /* Corrupted loader lists must not fault again while reporting a fault.
     * The kernel resolves the copied EIP through safe user reads. */
    if(s&&s->report)s->report(s->opaque,W32_REPORT_CRASH,r->ExceptionCode,c,"unknown",0);
    else w32_diag("crash","exception","unhandled");
}
void w32_report_refusal(uint32_t reason,const char *name,uint32_t code){
    const struct w32_services *s=w32_get_services();
    if(s&&s->report)s->report(s->opaque,W32_REPORT_REFUSE,reason,0,name,code);
}
