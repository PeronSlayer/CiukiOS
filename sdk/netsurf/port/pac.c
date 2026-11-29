/* PAC uses its own QuickJS runtime: no DOM, storage, modules or credentials.
 * SPDX-License-Identifier: MIT */
#include "pac.h"
#include "quickjs.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
struct evaluation { ciuki_pac_resolve resolve; void *ctx; uint64_t until; unsigned ticks; };
static uint64_t milliseconds(void)
{ struct timespec t;if(clock_gettime(CLOCK_MONOTONIC,&t))return 0;return (uint64_t)t.tv_sec*1000+(unsigned)t.tv_nsec/1000000; }
static int interrupt(JSContext *rt,void *v)
{ (void)rt;struct evaluation *e=v;return ++e->ticks>1000 || milliseconds()>=e->until; }
static JSValue dns(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv)
{
    (void)self;struct evaluation *e=JS_GetContextOpaque(ctx);char ip[16];
    if(!argc)return JS_NULL;
    const char *name=JS_ToCString(ctx,argv[0]);if(!name)return JS_EXCEPTION;
    int ok=e->resolve && !e->resolve(e->ctx,name,ip);JS_FreeCString(ctx,name);
    return ok?JS_NewString(ctx,ip):JS_NULL;
}
/* Navigator PAC primitives, also used by IE automatic proxy configuration.
 * Date helpers use the script runtime's clock, with optional GMT. */
static const char helpers[]=
"function isPlainHostName(h){return h.indexOf('.')<0;}\n"   /* l10n-ignore: PAC JavaScript */
"function dnsDomainIs(h,d){return h.slice(-d.length)===d;}\n"   /* l10n-ignore: PAC JavaScript */
"function localHostOrDomainIs(h,d){return h===d||(isPlainHostName(h)&&d.indexOf(h+'.')===0);}\n"   /* l10n-ignore: PAC JavaScript */
"function dnsDomainLevels(h){return h.split('.').length-1;}\n"   /* l10n-ignore: PAC JavaScript */
"function isResolvable(h){return dnsResolve(h)!==null;}\n"   /* l10n-ignore: PAC JavaScript */
"function myIpAddress(){return dnsResolve('')||'127.0.0.1';}\n"   /* l10n-ignore: PAC JavaScript */
"function shExpMatch(s,p){var a=0,b=0,star=-1,save=0;while(a<s.length){if(b<p.length&&(p[b]==='?'||p[b]===s[a])){a++;b++;}else if(p[b]==='*'){star=b++;save=a;}else if(star>=0){b=star+1;a=++save;}else return false;}while(p[b]==='*')b++;return b===p.length;}\n"   /* l10n-ignore: PAC JavaScript */
"function isInNet(h,p,m){function ip(s){var a=s.split('.');if(a.length!==4)return null;var n=0;for(var i=0;i<4;i++){if(!/^\\d+$/.test(a[i])||+a[i]>255)return null;n=(n<<8)|+a[i];}return n;}var a=ip(h);if(a===null)a=ip(dnsResolve(h)||'');var b=ip(p),c=ip(m);return a!==null&&b!==null&&c!==null&&(a&c)===(b&c);}\n"   /* l10n-ignore: PAC JavaScript */
"function _pacRange(v,a,b){return a<=b?v>=a&&v<=b:v>=a||v<=b;}\n"   /* l10n-ignore: PAC JavaScript */
"function weekdayRange(a,b,g){var ds=['SUN','MON','TUE','WED','THU','FRI','SAT'],d=new Date();if(b==='GMT'){g=b;b=a;}if(b===undefined)b=a;return _pacRange(g==='GMT'?d.getUTCDay():d.getDay(),ds.indexOf(a),ds.indexOf(b));}\n"   /* l10n-ignore: PAC JavaScript */
"function timeRange(){var a=Array.prototype.slice.call(arguments),g=a[a.length-1]==='GMT';if(g)a.pop();var d=new Date(),h=g?d.getUTCHours():d.getHours(),m=g?d.getUTCMinutes():d.getMinutes(),s=g?d.getUTCSeconds():d.getSeconds();if(a.length===1)return h===a[0];if(a.length===2)return _pacRange(h,a[0],a[1]);if(a.length===4)return _pacRange(h*60+m,a[0]*60+a[1],a[2]*60+a[3]);if(a.length===6)return _pacRange(h*3600+m*60+s,a[0]*3600+a[1]*60+a[2],a[3]*3600+a[4]*60+a[5]);return false;}\n"   /* l10n-ignore: PAC JavaScript */
"function dateRange(){var a=Array.prototype.slice.call(arguments),g=a[a.length-1]==='GMT';if(g)a.pop();var d=new Date(),day=g?d.getUTCDate():d.getDate(),mon=g?d.getUTCMonth():d.getMonth(),yr=g?d.getUTCFullYear():d.getFullYear(),ms=['JAN','FEB','MAR','APR','MAY','JUN','JUL','AUG','SEP','OCT','NOV','DEC'];function mo(x){return ms.indexOf(x);}function stamp(y,m,n){return Date.UTC(y,m,n);}if(a.length===1){return typeof a[0]==='string'?mon===mo(a[0]):a[0]>31?yr===a[0]:day===a[0];}if(a.length===2){return typeof a[0]==='string'?_pacRange(mon,mo(a[0]),mo(a[1])):a[0]>31?_pacRange(yr,a[0],a[1]):_pacRange(day,a[0],a[1]);}if(a.length===4){return typeof a[0]==='string'?_pacRange(yr*12+mon,a[1]*12+mo(a[0]),a[3]*12+mo(a[2])):_pacRange(mon*32+day,mo(a[1])*32+a[0],mo(a[3])*32+a[2]);}if(a.length===6)return _pacRange(stamp(yr,mon,day),stamp(a[2],mo(a[1]),a[0]),stamp(a[5],mo(a[4]),a[3]));return false;}\n";   /* l10n-ignore: PAC JavaScript */
int ciuki_pac_parse(const char *text,struct ciuki_pac_routes *out)
{
    memset(out,0,sizeof(*out));if(!text || strlen(text)>4096)return -1;
    while(*text) {
        while(*text==' ' || *text=='\t' || *text==';')text++;
        if(!*text)break;
        const char *end=strchr(text,';');if(!end)end=text+strlen(text);
        const char *trim=end;while(trim>text && (trim[-1]==' ' || trim[-1]=='\t'))trim--;
        struct ciuki_pac_route r={0};
        if(trim-text==6 && !memcmp(text,"DIRECT",6)) {}
        else if(trim-text>6 && !memcmp(text,"PROXY ",6)) {
            const char *h=text+6,*colon=memchr(h,':',(size_t)(trim-h));
            if(!colon || colon==h || colon-h>253)return -1;
            for(const char *p=h;p<colon;p++)if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='.'||*p=='-'))return -1;
            memcpy(r.host,h,(size_t)(colon-h));
            if(++colon==trim)return -1;
            for(;colon<trim;colon++) {if(*colon<'0'||*colon>'9'||r.port>6553)return -1;r.port=r.port*10+(unsigned)(*colon-'0');}
            if(!r.port || r.port>65535)return -1;
        } else return -1;
        if(out->count==CIUKI_PAC_ROUTES)return -1;
        out->route[out->count++]=r;text=end;
    }
    return out->count?0:-1;
}
int ciuki_pac_evaluate(const char *script,size_t bytes,const char *url,const char *host,ciuki_pac_resolve resolve,void *ctx,struct ciuki_pac_routes *out)
{
    memset(out,0,sizeof(*out));if(!bytes || bytes>CIUKI_PAC_SCRIPT_MAX || memchr(script,0,bytes) || !url || !host)return -1;
    /* The caller supplies a credential-free URL. Reject authority userinfo
     * here too so a future caller cannot expose it by accident. */
    const char *authority=strstr(url,"://");if(!authority)return -1;authority+=3;
    size_t n=strcspn(authority,"/?#");if(memchr(authority,'@',n))return -1;
    JSRuntime *rt=JS_NewRuntime();if(!rt)return -1;
    JS_SetMemoryLimit(rt,2*1024*1024);JS_SetMaxStackSize(rt,128*1024);
    struct evaluation e={resolve,ctx,milliseconds()+50,0};JS_SetInterruptHandler(rt,interrupt,&e);
    JSContext *js=JS_NewContext(rt);int result=-1;
    if(js) {
        JS_SetContextOpaque(js,&e);JSValue global=JS_GetGlobalObject(js);
        JS_SetPropertyStr(js,global,"dnsResolve",JS_NewCFunction(js,dns,"dnsResolve",1));
        JSValue value=JS_Eval(js,helpers,sizeof(helpers)-1,"pac-helpers",JS_EVAL_TYPE_GLOBAL);
        if(!JS_IsException(value)) {
            JS_FreeValue(js,value);value=JS_Eval(js,script,bytes,"proxy.pac",JS_EVAL_TYPE_GLOBAL);
            if(!JS_IsException(value)) {
                JSValue fn=JS_GetPropertyStr(js,global,"FindProxyForURL");
                JSValue args[2]={JS_NewString(js,url),JS_NewString(js,host)};
                JSValue answer=JS_Call(js,fn,global,2,args);
                if(JS_IsString(answer)) {const char *s=JS_ToCString(js,answer);if(s) {result=ciuki_pac_parse(s,out);JS_FreeCString(js,s);}}
                JS_FreeValue(js,answer);JS_FreeValue(js,args[0]);JS_FreeValue(js,args[1]);JS_FreeValue(js,fn);
            }
        }
        JS_FreeValue(js,value);JS_FreeValue(js,global);JS_FreeContext(js);
    }
    JS_FreeRuntime(rt);return result;
}
