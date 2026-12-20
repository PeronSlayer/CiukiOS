/* SPDX-License-Identifier: MIT
 * fx-d3dtests: real provider contexts, production WGL lookup and callback
 * thunks. Only the module loader is replaced with the host's dlopen. */
#include <dlfcn.h>
static void *d3dtests_module;
void *gl_test_module_load(const char *name)
{
    const char *path=getenv("MESA_WGL_SOFTPIPE");
    if(!path) return glfast_module_load(name);
    assert(!strcmp(name,"ciukigl-softpipe.dll") && !d3dtests_module);
    d3dtests_module=dlopen(path,RTLD_NOW|RTLD_LOCAL);
    if(!d3dtests_module) fprintf(stderr,"softpipe dlopen: %s\n",dlerror());
    assert(d3dtests_module);
    return d3dtests_module;
}
void *gl_test_module_symbol(void *module,const char *name)
{
    if(module!=d3dtests_module) return glfast_module_symbol(module,name);
    return dlsym(module,name);
}
void gl_test_module_free(void *module)
{
    if(module!=d3dtests_module) { glfast_module_free(module);return; }
    assert(!dlclose(module));d3dtests_module=NULL;
}
unsigned gl_test_module_option(char *value,unsigned bytes)
{
    const char *option=getenv("CIUKI_GL_SOFTWARE");
    if(!option) return 0;
    size_t n=strlen(option);assert(n<bytes);
    memcpy(value,option,n+1);return (unsigned)n;
}

enum {
    D3DTESTS_DEBUG_OUTPUT=0x92e0,
    D3DTESTS_DEBUG_SYNCHRONOUS=0x8242,
    D3DTESTS_DEBUG_SOURCE=0x824a, /* APPLICATION */
    D3DTESTS_DEBUG_TYPE=0x8251, /* OTHER */
    D3DTESTS_DEBUG_SEVERITY=0x9146, /* HIGH, enabled by default */
};
static const char d3dtests_message[]="Ciuki WGL debug callback";
static unsigned d3dtests_calls,d3dtests_id;
static const void *d3dtests_user;
/* The generated extension entry points use unsigned enums. TinyGL's host
 * GLenum is signed, so use the boundary's exact C types for indirect calls. */
typedef void (W32API *d3dtests_debug_proc)(unsigned,unsigned,GLuint,unsigned,GLsizei,const char *,const void *);
static void W32API d3dtests_debug_callback(unsigned source,unsigned type,GLuint id,unsigned severity,
    GLsizei length,const char *message,const void *user)
{
    assert(source==D3DTESTS_DEBUG_SOURCE && type==D3DTESTS_DEBUG_TYPE && id==d3dtests_id);
    assert(severity==D3DTESTS_DEBUG_SEVERITY && length==(GLsizei)sizeof(d3dtests_message)-1);
    assert(!memcmp(message,d3dtests_message,(size_t)length) && user==d3dtests_user);
    d3dtests_calls++;
}
static void d3dtests_lookup(const char *name,int expected)
{
    int resolved=wglGetProcAddress(name)!=NULL;
    if(resolved!=expected) {
        fprintf(stderr,"fx-d3dtests: %s resolved=%d expected=%d, version=%s renderer=%s\n",
            name,resolved,expected,w32_glGetString(GL_VERSION),w32_glGetString(GL_RENDERER));
        fprintf(stderr,"fx-d3dtests: GL_EXTENSIONS=%s\n",w32_glGetString(GL_EXTENSIONS));
    }
    assert(resolved==expected);
}
static void d3dtests_extensions(int softpipe)
{
    const char *version=(const char *)w32_glGetString(GL_VERSION);
    const char *renderer=(const char *)w32_glGetString(GL_RENDERER);
    assert(version && renderer);
    if(softpipe) assert(strstr(version,"Mesa 21.3.9") && strstr(renderer,"softpipe"));
    else assert(strstr(version,"Mesa 7.11.2"));
    const char *const names[]={"glTexStorage2D","glDebugMessageCallback","glGetUnsignedBytevEXT"};
    /* Check the external-object entry after the callback block so that a
     * provider capability mismatch cannot hide those independent checks. */
    for(unsigned i=0;i<(softpipe?2:sizeof(names)/sizeof(names[0]));i++)
        d3dtests_lookup(names[i],softpipe);
    if(!softpipe) {
        assert(!wglGetProcAddress("glDebugMessageCallbackARB"));
        puts("PASS fx-d3dtests classic Mesa 7.11.2: newer GL entry points refused");
        return;
    }
    w32_glEnable(D3DTESTS_DEBUG_OUTPUT);
    w32_glEnable(D3DTESTS_DEBUG_SYNCHRONOUS);
    assert(!w32_glGetError());
    const char *const callbacks[]={"glDebugMessageCallback","glDebugMessageCallbackARB"};
    const char *const inserts[]={"glDebugMessageInsert","glDebugMessageInsertARB"};
    for(unsigned i=0;i<2;i++) {
        void (W32API *callback)(d3dtests_debug_proc,const void *)=wglGetProcAddress(callbacks[i]);
        void (W32API *insert)(unsigned,unsigned,GLuint,unsigned,GLsizei,const char *)=wglGetProcAddress(inserts[i]);
        assert(callback && insert);
        unsigned user=0xc1a000u+i;
        d3dtests_user=&user;d3dtests_id=0xc100u+i;d3dtests_calls=0;
        callback(d3dtests_debug_callback,&user);assert(!w32_glGetError());
        insert(D3DTESTS_DEBUG_SOURCE,D3DTESTS_DEBUG_TYPE,d3dtests_id,D3DTESTS_DEBUG_SEVERITY,
            sizeof(d3dtests_message)-1,d3dtests_message);
        assert(d3dtests_calls==1 && !w32_glGetError());
        callback(NULL,NULL);assert(!w32_glGetError());
        insert(D3DTESTS_DEBUG_SOURCE,D3DTESTS_DEBUG_TYPE,d3dtests_id,D3DTESTS_DEBUG_SEVERITY,
            sizeof(d3dtests_message)-1,d3dtests_message);
        assert(d3dtests_calls==1 && !w32_glGetError());
        printf("PASS fx-d3dtests softpipe: %s synchronous payload/user pointer and unregister\n",callbacks[i]);
    }
    /* Lead decision 2026-12-20 (fx-d3dtests report): softpipe advertises neither GL_EXT_memory_object nor
     * GL_EXT_semaphore (no PIPE_CAP_MEMOBJ), so a Windows ICD answers NULL here; the positive lookup is
     * covered by the extension fixture in mesa_wgl_lookup_test.c. */
    d3dtests_lookup("glGetUnsignedBytevEXT",0);
}
