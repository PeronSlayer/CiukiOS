/* Authored COM activation probe shared by the guest PE and host fixture.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_DINPUT_COM_PROBE_H
#define CIUKI_DINPUT_COM_PROBE_H
#include <w32/dinput.h>
#ifndef CIUKI_DINPUT_COM_FACTORY_DEFINED
struct di_probe_factory;
struct di_probe_factory_vt {
    HRESULT (W32API *query)(struct di_probe_factory *,const GUID *,void **);
    ULONG (W32API *add)(struct di_probe_factory *);
    ULONG (W32API *release)(struct di_probe_factory *);
    HRESULT (W32API *create)(struct di_probe_factory *,void *,const GUID *,void **);
    HRESULT (W32API *lock)(struct di_probe_factory *,BOOL);
};
struct di_probe_factory { const struct di_probe_factory_vt *vt; };
#endif
typedef HRESULT (W32API *di_probe_create)(const GUID *,void *,DWORD,const GUID *,void **);
typedef HRESULT (W32API *di_probe_get)(const GUID *,const GUID *,void **);
typedef HRESULT (W32API *di_probe_unload)(void);
static unsigned di_com_probe(di_probe_create create,di_probe_get get,
                             di_probe_unload unload,HINSTANCE instance)
{
#define DI_PROOF(expr) do { if (!(expr)) return __LINE__; } while (0)
    GUID classes[]={
        {0x25e609e0,0xb259,0x11cf,{0xbf,0xc7,0x44,0x45,0x53,0x54,0,0}},
        {0x25e609e4,0xb259,0x11cf,{0xbf,0xc7,0x44,0x45,0x53,0x54,0,0}}};
    const GUID local_GUID_SysKeyboard={0x6f1d2b61,0xd5a0,0x11cf,{0xbf,0xc7,0x44,0x45,0x53,0x54,0x0,0x0}};
    const GUID local_IID_IDirectInputA={0x89521360,0xaa8a,0x11cf,{0xbf,0xc7,0x44,0x45,0x53,0x54,0x0,0x0}};
    const GUID local_IID_IDirectInputW={0x89521361,0xaa8a,0x11cf,{0xbf,0xc7,0x44,0x45,0x53,0x54,0x0,0x0}};
    const GUID local_IID_IDirectInput2A={0x5944e662,0xaa8a,0x11cf,{0xbf,0xc7,0x44,0x45,0x53,0x54,0x0,0x0}};
    const GUID local_IID_IDirectInput2W={0x5944e663,0xaa8a,0x11cf,{0xbf,0xc7,0x44,0x45,0x53,0x54,0x0,0x0}};
    const GUID local_IID_IDirectInput7A={0x9a4cb684,0x236d,0x11d3,{0x8e,0x9d,0x0,0xc0,0x4f,0x68,0x44,0xae}};
    const GUID local_IID_IDirectInput7W={0x9a4cb685,0x236d,0x11d3,{0x8e,0x9d,0x0,0xc0,0x4f,0x68,0x44,0xae}};
    const GUID local_IID_IDirectInput8A={0xbf798030,0x483a,0x4da2,{0xaa,0x99,0x5d,0x64,0xed,0x36,0x97,0x0}};
    const GUID local_IID_IDirectInput8W={0xbf798031,0x483a,0x4da2,{0xaa,0x99,0x5d,0x64,0xed,0x36,0x97,0x0}};
    const GUID *ids[]={&local_IID_IDirectInputA,&local_IID_IDirectInputW,
        &local_IID_IDirectInput2A,&local_IID_IDirectInput2W,&local_IID_IDirectInput7A,
        &local_IID_IDirectInput7W,&local_IID_IDirectInput8A,&local_IID_IDirectInput8W};
    GUID factory_id={1,0,0,{0xc0,0,0,0,0,0,0,0x46}};
    GUID unknown_id={0,0,0,{0xc0,0,0,0,0,0,0,0x46}},bad={0xdeadbeef,0,0,{0}};
    DI_PROOF(create && get && unload && instance);
    void *out=(void *)1;
    DI_PROOF(get(&bad,&factory_id,&out)==(HRESULT)0x80040111u && !out);
    DI_PROOF(get(&classes[0],&bad,&out)==DIERR_NOINTERFACE && !out);
    for (unsigned family=0;family<2;family++) {
        struct di_probe_factory *factory=0;
        DI_PROOF(!get(&classes[family],&factory_id,(void **)&factory) && factory);
        DI_PROOF(unload()==1);
        DI_PROOF(!factory->vt->query(factory,&unknown_id,&out) && out==factory);
        factory->vt->release(factory);
        DI_PROOF(!factory->vt->lock(factory,1));
        DI_PROOF(!factory->vt->release(factory) && unload()==1);
        /* Caller holds the module itself: drop both factory and server lock
         * before testing whether each object independently prevents unload. */
        DI_PROOF(!factory->vt->lock(factory,0) && !unload());
        for(unsigned i=0;i<8;i++) {
            IDirectInput *input=0;
            HRESULT hr=create(&classes[family],0,1,ids[i],(void **)&input);
            if ((i>=6)!=!!family) { DI_PROOF(hr==DIERR_NOINTERFACE && !input);continue; }
            DI_PROOF(!hr && input);
            DI_PROOF(unload()==1); /* uninitialized object alone */
            IDirectInputDevice *device=(void *)1;
            DI_PROOF(input->lpVtbl->CreateDevice(input,&local_GUID_SysKeyboard,&device,0)==DIERR_NOTINITIALIZED && !device);
            DI_PROOF(input->lpVtbl->GetDeviceStatus(input,&local_GUID_SysKeyboard)==DIERR_NOTINITIALIZED);
            DWORD version=family ? 0x800 : 0x700;
            DI_PROOF(input->lpVtbl->Initialize(input,0,version)==DIERR_INVALIDPARAM);
            DI_PROOF(input->lpVtbl->Initialize(input,instance,0)==DIERR_NOTINITIALIZED);
            DI_PROOF(!input->lpVtbl->Initialize(input,instance,version));
            DI_PROOF(unload()==1); /* initialized object alone */
            DI_PROOF(!input->lpVtbl->Initialize(input,instance,version));
            DI_PROOF(!input->lpVtbl->CreateDevice(input,&local_GUID_SysKeyboard,&device,0) && device);
            DI_PROOF(!input->lpVtbl->Release(input));
            DI_PROOF(unload()==1);
            DI_PROOF(!device->lpVtbl->Release(device));
            DI_PROOF(!unload());
        }
        out=(void *)1;
        DI_PROOF(create(&classes[family],(void *)factory,1,&unknown_id,&out)==DIERR_NOAGGREGATION && !out);
        DI_PROOF(create(&classes[family],0,1,&bad,&out)==DIERR_NOINTERFACE && !out);
        DI_PROOF(!unload());
    }
#undef DI_PROOF
    return 0;
}
#endif
