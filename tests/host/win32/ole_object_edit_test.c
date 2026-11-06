/* Production OLE edit loop; provider and message queue boundary fixture. MIT */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <assert.h>
typedef int32_t HRESULT;
typedef unsigned DWORD;
typedef struct {int unused;} IOleObject,IOleClientSite,IAdviseSink;
typedef struct {int left,top,right,bottom;} RECT;
typedef struct {unsigned message;} MSG;
#define S_OK 0
#define E_ABORT ((HRESULT)0x80004004)
#define E_FAIL ((HRESULT)0x80004005)
#define OLEOBJ_S_CANNOT_DOVERB_NOW ((HRESULT)0x00040181)
#define OLEOBJ_S_INVALIDHWND ((HRESULT)0x00040182)
#define OLEOBJ_S_INVALIDVERB ((HRESULT)0x00040180)
#define FAILED(h) ((h)<0)
#define SUCCEEDED(h) ((h)>=0)
#define OLEIVERB_OPEN -2
#define PM_REMOVE 1
#define WM_QUIT 18
struct object_site {
    IOleClientSite site;IAdviseSink sink;int closed;
    IOleObject *object;HRESULT save_error;
};
static struct object_site *active;
static HRESULT advise_result,run_result,verb_result;
static unsigned advised,ran,verbs,unadvised,sleeps,quit;
static HRESULT IOleObject_Advise(IOleObject *object,IAdviseSink *sink,DWORD *connection)
{assert(object==active->object&&sink==&active->sink);advised++;if(SUCCEEDED(advise_result))*connection=42;return advise_result;}
static HRESULT OleRun(void *object){assert(object==active->object);ran++;return run_result;}
typedef IOleObject IUnknown;
static void *GetDesktopWindow(void){return (void*)1;}
static HRESULT IOleObject_DoVerb(IOleObject *object,int verb,void *message,IOleClientSite *site,int index,void *parent,RECT *rect)
{assert(object==active->object&&verb==OLEIVERB_OPEN&&!message&&site==&active->site&&!index&&parent==(void*)1&&rect->right==640);verbs++;return verb_result;}
static int PeekMessageW(MSG *message,void *window,unsigned low,unsigned high,unsigned flags)
{assert(!window&&!low&&!high&&flags==PM_REMOVE);if(quit){quit=0;message->message=WM_QUIT;return 1;}return 0;}
static void TranslateMessage(MSG *message){(void)message;assert(0);}
static void DispatchMessageW(MSG *message){(void)message;assert(0);}
static void Sleep(unsigned ms)
{
    assert(ms==10);
    /* A busy provider never opens an editor or sends OnClose. */
    assert(++sleeps<4);
    if(verb_result!=OLEOBJ_S_CANNOT_DOVERB_NOW)active->closed=1;
}
static void IOleObject_Unadvise(IOleObject *object,DWORD connection)
{assert(object==active->object&&connection==42);unadvised++;}
#include "../../../sdk/win32/ole_object_edit.inc"
static HRESULT edit(HRESULT verb,HRESULT advice,HRESULT run,HRESULT save,unsigned quitting)
{
    static IOleObject object;
    struct object_site site={.object=&object,.save_error=save};
    active=&site;verb_result=verb;advise_result=advice;run_result=run;
    advised=ran=verbs=unadvised=sleeps=0;quit=quitting;
    HRESULT hr=edit_object(&site);
    assert(advised==1&&unadvised==(SUCCEEDED(advice)?1u:0u));
    return hr;
}
int main(void)
{
    assert(FAILED(edit(OLEOBJ_S_CANNOT_DOVERB_NOW,S_OK,S_OK,S_OK,0))&&!sleeps);
    assert(edit(S_OK,S_OK,S_OK,S_OK,0)==S_OK&&sleeps==1);
    assert(edit(OLEOBJ_S_INVALIDHWND,S_OK,S_OK,S_OK,0)==S_OK&&sleeps==1);
    assert(edit(OLEOBJ_S_INVALIDVERB,S_OK,S_OK,S_OK,0)==S_OK&&sleeps==1);
    assert(edit(E_FAIL,S_OK,S_OK,S_OK,0)==E_FAIL&&!sleeps);
    assert(edit(S_OK,E_FAIL,S_OK,S_OK,0)==E_FAIL&&!ran&&!verbs&&!sleeps);
    assert(edit(S_OK,S_OK,E_FAIL,S_OK,0)==E_FAIL&&ran&&!verbs&&!sleeps);
    assert(edit(S_OK,S_OK,S_OK,E_FAIL,0)==E_FAIL&&sleeps==1);
    assert(edit(S_OK,S_OK,S_OK,S_OK,1)==E_ABORT&&!sleeps);
    puts("PASS OLE edit: busy status, valid success statuses, provider/save errors, close, quit and advice cleanup");
}
