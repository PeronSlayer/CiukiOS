/* DirectInput effect lifecycle over real admitted USB PID endpoints.
 * Included once in directinput.c; all helpers have internal linkage.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
struct force_effect {
  IDirectInputEffect iface;
  struct force_effect *next;
  struct device *device;
  ULONG refs;
  DWORD type,defined,handle,iterations;
  BOOL playing,dirty;
  DIEFFECT params;
  DWORD axes[2];
  LONG directions[2];
  DIENVELOPE envelope;
  uint8_t specific[48];
};
static const GUID *const force_guids[]={&GUID_ConstantForce,&GUID_RampForce,&GUID_Square,&GUID_Sine,&GUID_Triangle,&GUID_SawtoothUp,&GUID_SawtoothDown,&GUID_Spring,&GUID_Damper,&GUID_Inertia,&GUID_Friction};
static const char *const force_names[]={"Constant Force","Ramp Force","Square","Sine","Triangle","Sawtooth Up","Sawtooth Down","Spring","Damper","Inertia","Friction"};
static DWORD force_category(DWORD type){return type==0?DIEFT_CONSTANTFORCE:type==1?DIEFT_RAMPFORCE:type<7?DIEFT_PERIODIC:DIEFT_CONDITION;}
static HRESULT force_call(struct device *d,struct ciuki_force_control *q) {
  q->version=CIUKI_FORCE_VERSION;q->size=sizeof(*q);q->device=d->locator.device;q->generation=d->locator.generation;q->token=d->play_id;
  struct ciuki_w32_system_args a={.header=K32_HEADER(W32_SYSTEM,a),.action=W32_S_JOYSTICK,.value=4,.low=K32_PTR(q),.extra=sizeof(*q)};
  if(w32_ciuki_call(&a,sizeof(a)))return DIERR_INPUTLOST;
  if(a.result&&!a.error)return DI_OK;
  return a.error==50?DIERR_UNSUPPORTED:a.error==87?DIERR_INVALIDPARAM:a.error==170?DIERR_OTHERAPPHASPRIO:a.error==5?DIERR_NOTEXCLUSIVEACQUIRED:a.error==112?DIERR_DEVICEFULL:DIERR_INPUTLOST;
}
static DWORD force_types(struct device *d) {
  if(!d->joystick)return 0;
  struct ciuki_force_control q={.operation=CIUKI_FORCE_QUERY};return force_call(d,&q)?0:q.types;
}
static BOOL force_axis(struct device *d,UINT axis) {
  if(!d->joystick||axis>=2)return 0;
  struct ciuki_force_control q={.operation=CIUKI_FORCE_QUERY};return !force_call(d,&q)&&(q.axes&(1u<<axis));
}
static HRESULT force_claim(struct device *d) {
  if(!force_types(d))return DI_OK;
  struct ciuki_force_control q={.operation=CIUKI_FORCE_ACQUIRE};HRESULT hr=force_call(d,&q);if(!hr){d->force_acquired=1;struct ciuki_force_control gain={.operation=CIUKI_FORCE_GAIN,.gain=d->force_gain};HRESULT gain_hr=force_call(d,&gain);if(gain_hr&&gain_hr!=DIERR_UNSUPPORTED){force_release(d);return gain_hr;}}return hr;
}
static void force_release(struct device *d) {
  if(d->force_acquired){struct ciuki_force_control q={.operation=CIUKI_FORCE_RELEASE};force_call(d,&q);d->force_acquired=0;}
  for(struct force_effect *e=d->effects;e;e=e->next)e->handle=e->playing=0;
}
static HRESULT force_ready(struct device *d) {
  if(d->lost)return DIERR_INPUTLOST;
  return d->acquired&&(d->coop&DISCL_EXCLUSIVE)&&d->force_acquired?DI_OK:DIERR_NOTEXCLUSIVEACQUIRED;
}
static LONG force_angle(LONG x,LONG y) {
  /* Integer CORDIC, hundredths of degrees; bounds are widened before negation. */
  static const LONG angles[]={4500,2657,1404,713,358,179,90,45,22,11,6,3,1,1};
  int64_t vx=(int64_t)x*65536,vy=(int64_t)y*65536;LONG a=0;
  if(!vx&&!vy)return 0;
  if(vx<0){vx=-vx;vy=-vy;a=18000;}
  for(UINT i=0;i<sizeof(angles)/sizeof(angles[0]);i++) {
    int64_t old=vx,div=INT64_C(1)<<i;
    if(vy>0){vx+=vy/div;vy-=old/div;a+=angles[i];}
    else if(vy<0){vx-=vy/div;vy+=old/div;a-=angles[i];}
  }
  a%=36000;if(a<0)a+=36000;return a;
}
static HRESULT force_native(struct force_effect *e,struct ciuki_force_control *q) {
  const DIEFFECT *p=&e->params;struct device *d=e->device;
  if((e->defined&0x1ffu)!=0x1ffu)return DIERR_INCOMPLETEEFFECT;
  if(p->cAxes<1||p->cAxes>2||p->dwGain>10000)return DIERR_INVALIDPARAM;
  q->type=e->type;q->duration=p->dwDuration;q->sample_period=p->dwSamplePeriod;q->gain=p->dwGain;
  q->trigger=DI_INFINITE;q->trigger_repeat=p->dwTriggerRepeatInterval;q->start_delay=p->dwStartDelay;
  DWORD how=(p->dwFlags&DIEFF_OBJECTIDS)?DIPH_BYID:DIPH_BYOFFSET;
  UINT native_axis[2]={0};
  for(UINT i=0;i<p->cAxes;i++) {
    int object=object_id(d,e->axes[i],how);
    if(object<0 || d->objects[object]>=2 || q->axes&(1u<<d->objects[object]))return DIERR_INVALIDPARAM;
    native_axis[i]=d->objects[object];q->axes|=1u<<native_axis[i];
  }
  if(p->dwTriggerButton!=DI_INFINITE){int object=object_id(d,p->dwTriggerButton,how);if(object<0||d->objects[object]<12)return DIERR_INVALIDPARAM;q->trigger=d->objects[object]-12;}
  DWORD coords=p->dwFlags&(DIEFF_CARTESIAN|DIEFF_POLAR|DIEFF_SPHERICAL);
  LONG angle=0;
  if(p->cAxes==1){angle=native_axis[0]==0?0:9000;if(e->directions[0]<0)angle+=18000;}
  else if(coords==DIEFF_CARTESIAN) {
    LONG x=e->directions[native_axis[0]==0?0:1],y=e->directions[native_axis[0]==1?0:1];angle=force_angle(x,y);
  }else if(coords==DIEFF_POLAR||coords==DIEFF_SPHERICAL){if(e->directions[1])return DIERR_INVALIDPARAM;angle=e->directions[0]%36000;if(coords==DIEFF_POLAR)angle-=9000;if(native_axis[0]==1)angle=9000-angle;}
  else return DIERR_INVALIDPARAM;
  angle%=36000;if(angle<0)angle+=36000;q->direction[0]=(DWORD)angle;
  if(p->lpEnvelope){q->flags|=2;q->attack_level=e->envelope.dwAttackLevel;q->attack_time=e->envelope.dwAttackTime;q->fade_level=e->envelope.dwFadeLevel;q->fade_time=e->envelope.dwFadeTime;}
  if(e->type==0)q->parameters[0][0]=((DICONSTANTFORCE *)e->specific)->lMagnitude;
  else if(e->type==1){DIRAMPFORCE *r=(void *)e->specific;q->parameters[0][0]=r->lStart;q->parameters[0][1]=r->lEnd;}
  else if(e->type<7){DIPERIODIC *r=(void *)e->specific;q->parameters[0][0]=(LONG)r->dwMagnitude;q->parameters[0][1]=r->lOffset;q->parameters[0][2]=(LONG)r->dwPhase;q->parameters[0][3]=(LONG)r->dwPeriod;}
  else {
    DICONDITION *v=(void *)e->specific;
    if(p->cbTypeSpecificParams==sizeof(*v)&&p->cAxes>1)q->flags|=4;
    else if(p->cbTypeSpecificParams!=sizeof(*v)*p->cAxes)return DIERR_INVALIDPARAM;
    for(UINT i=0;i<((q->flags&4)?1:p->cAxes);i++){q->parameters[(q->flags&4)?0:native_axis[i]][0]=v[i].lOffset;q->parameters[(q->flags&4)?0:native_axis[i]][1]=v[i].lPositiveCoefficient;q->parameters[(q->flags&4)?0:native_axis[i]][2]=v[i].lNegativeCoefficient;q->parameters[(q->flags&4)?0:native_axis[i]][3]=(LONG)v[i].dwPositiveSaturation;q->parameters[(q->flags&4)?0:native_axis[i]][4]=(LONG)v[i].dwNegativeSaturation;q->parameters[(q->flags&4)?0:native_axis[i]][5]=v[i].lDeadBand;}
  }
  return DI_OK;
}
static struct force_effect *fv(IDirectInputEffect *p){return (struct force_effect *)p;}
static HRESULT force_refresh(struct force_effect *e) {
  struct ciuki_force_control q={.operation=CIUKI_FORCE_STATUS,.effect=e->handle};
  HRESULT hr=force_call(e->device,&q);if(!hr)e->playing=q.state!=0;return hr;
}
static HRESULT W32API force_unload(IDirectInputEffect *p) {
  GUARD;struct force_effect *e=fv(p);if(!e->handle)return DI_NOEFFECT;
  HRESULT hr=force_ready(e->device);if(hr)return hr;
  struct ciuki_force_control q={.operation=CIUKI_FORCE_UNLOAD,.effect=e->handle};hr=force_call(e->device,&q);if(!hr)e->handle=e->playing=0;return hr;
}
static HRESULT W32API force_download(IDirectInputEffect *p) {
  GUARD;struct force_effect *e=fv(p);HRESULT hr=force_ready(e->device);if(hr)return hr;
  if(e->handle&&!e->dirty)return DI_NOEFFECT;
  if(e->handle){hr=force_refresh(e);if(hr)return hr;if(e->playing)return DIERR_EFFECTPLAYING;hr=force_unload(p);if(hr<0)return hr;}
  struct ciuki_force_control q={.operation=CIUKI_FORCE_DOWNLOAD};hr=force_native(e,&q);if(!hr)hr=force_call(e->device,&q);if(!hr){e->handle=q.effect;e->dirty=0;}return hr;
}
static HRESULT W32API force_stop(IDirectInputEffect *p);
static HRESULT W32API force_start(IDirectInputEffect *p,DWORD iterations,DWORD flags) {
  GUARD;struct force_effect *e=fv(p);HRESULT hr=force_ready(e->device);if(hr)return hr;
  if(!iterations||flags&~(DIES_SOLO|DIES_NODOWNLOAD))return DIERR_INVALIDPARAM;
  if(flags&DIES_NODOWNLOAD){if(!e->handle)return DIERR_NOTDOWNLOADED;}
  else if(!e->handle || e->dirty){
    if(e->handle){hr=force_refresh(e);if(hr)return hr;if(e->playing){hr=force_stop(p);if(hr<0)return hr;}}
    hr=force_download(p);if(hr<0)return hr;
  }
  struct ciuki_force_control q={.operation=CIUKI_FORCE_START,.effect=e->handle,.iterations=iterations,.flags=flags&DIES_SOLO};
  hr=force_call(e->device,&q);if(!hr){if(flags&DIES_SOLO)for(struct force_effect *o=e->device->effects;o;o=o->next)o->playing=0;e->playing=1;e->iterations=iterations;}return hr;
}
static HRESULT W32API force_stop(IDirectInputEffect *p) {
  GUARD;struct force_effect *e=fv(p);HRESULT hr=force_ready(e->device);if(hr)return hr;if(!e->handle)return DIERR_NOTDOWNLOADED;
  struct ciuki_force_control q={.operation=CIUKI_FORCE_STOP,.effect=e->handle};hr=force_call(e->device,&q);if(!hr)e->playing=0;return hr;
}
static HRESULT W32API force_status(IDirectInputEffect *p,DWORD *state) {
  GUARD;if(!state)return DIERR_INVALIDPARAM;*state=0;struct force_effect *e=fv(p);HRESULT hr=force_ready(e->device);if(hr)return hr;
  if(!e->handle)return DIERR_NOTDOWNLOADED;
  hr=force_refresh(e);if(!hr)*state=e->playing?DIEGES_PLAYING:0;return hr;
}
static void force_fix_pointers(struct force_effect *e) {
  e->params.rgdwAxes=e->axes;e->params.rglDirection=e->directions;e->params.lpvTypeSpecificParams=e->specific;
  if(e->params.lpEnvelope)e->params.lpEnvelope=&e->envelope;
}
static HRESULT W32API force_set(IDirectInputEffect *p,const DIEFFECT *params,DWORD flags) {
  GUARD;struct force_effect *e=fv(p);
  if(!params || (params->dwSize!=sizeof(*params)&&params->dwSize!=__builtin_offsetof(DIEFFECT,dwStartDelay)) || flags&~(DIEP_ALLPARAMS|DIEP_START|DIEP_NORESTART|DIEP_NODOWNLOAD))return DIERR_INVALIDPARAM;
  DWORD behavior=flags&(DIEP_NODOWNLOAD|DIEP_START|DIEP_NORESTART);
  if(behavior && (behavior&(behavior-1)))return DIERR_INVALIDPARAM;
  DWORD coords=params->dwFlags&(DIEFF_CARTESIAN|DIEFF_POLAR|DIEFF_SPHERICAL),how=params->dwFlags&(DIEFF_OBJECTIDS|DIEFF_OBJECTOFFSETS);
  struct force_effect copy=*e;DIEFFECT *q=&copy.params;
  if(flags&(DIEP_AXES|DIEP_DIRECTION)){if(params->cAxes<1||params->cAxes>2||!coords||coords&(coords-1)||!how||how&(how-1))return DIERR_INVALIDPARAM;q->dwFlags=params->dwFlags;}
  if(flags&DIEP_AXES){if(!params->rgdwAxes)return DIERR_INVALIDPARAM;if(e->defined&DIEP_AXES){if(params->cAxes!=q->cAxes)return DIERR_INVALIDPARAM;for(UINT i=0;i<q->cAxes;i++)if(params->rgdwAxes[i]!=copy.axes[i])return DIERR_INVALIDPARAM;}q->cAxes=params->cAxes;w32_copy(copy.axes,params->rgdwAxes,q->cAxes*4);}
  if(flags&DIEP_DIRECTION){if(params->cAxes!=q->cAxes||!params->rglDirection)return DIERR_INVALIDPARAM;w32_copy(copy.directions,params->rglDirection,q->cAxes*4);}
  if(flags&DIEP_DURATION)q->dwDuration=params->dwDuration;
  if(flags&DIEP_SAMPLEPERIOD)q->dwSamplePeriod=params->dwSamplePeriod;
  if(flags&DIEP_GAIN){if(params->dwGain>10000)return DIERR_INVALIDPARAM;q->dwGain=params->dwGain;}
  if(flags&DIEP_TRIGGERBUTTON)q->dwTriggerButton=params->dwTriggerButton;
  if(flags&DIEP_TRIGGERREPEATINTERVAL)q->dwTriggerRepeatInterval=params->dwTriggerRepeatInterval;
  if(flags&DIEP_STARTDELAY)q->dwStartDelay=params->dwSize==sizeof(*params)?params->dwStartDelay:0;
  if(flags&DIEP_ENVELOPE){if(params->lpEnvelope){if(params->lpEnvelope->dwSize!=sizeof(DIENVELOPE)||params->lpEnvelope->dwAttackLevel>10000||params->lpEnvelope->dwFadeLevel>10000)return DIERR_INVALIDPARAM;copy.envelope=*params->lpEnvelope;q->lpEnvelope=&copy.envelope;}else q->lpEnvelope=NULL;}
  if(flags&DIEP_TYPESPECIFICPARAMS){DWORD expected=e->type==0?4:e->type==1?8:e->type<7?16:24*q->cAxes;if(!expected||(params->cbTypeSpecificParams!=expected&&!(e->type>=7&&params->cbTypeSpecificParams==24))||!params->lpvTypeSpecificParams)return DIERR_INVALIDPARAM;q->cbTypeSpecificParams=params->cbTypeSpecificParams;w32_copy(copy.specific,params->lpvTypeSpecificParams,q->cbTypeSpecificParams);}
  copy.dirty=1;
  copy.defined|=flags&DIEP_ALLPARAMS;force_fix_pointers(&copy);
  struct ciuki_force_control native={0};HRESULT hr=force_native(&copy,&native);if(hr<0&&hr!=DIERR_INCOMPLETEEFFECT)return hr;
  if(!(flags&DIEP_NODOWNLOAD) && e->handle && !force_ready(e->device)){
    hr=force_refresh(e);if(hr)return hr;copy.playing=e->playing;
  }
  BOOL playing=e->playing;DWORD iterations=e->iterations;
  /* Reject an unsupported live update before modifying either cached or
   * downloaded parameters. NODOWNLOAD never changes the motor's state. */
  if(playing && (flags&DIEP_NORESTART) && e->handle && !force_ready(e->device))return DIERR_EFFECTPLAYING;
  if(!(flags&DIEP_NODOWNLOAD)&&!force_ready(e->device)&&e->handle){hr=force_unload(p);if(hr<0)return hr;copy.handle=0;copy.playing=0;}
  *e=copy;force_fix_pointers(e);
  if(flags&DIEP_NODOWNLOAD||force_ready(e->device))return DI_DOWNLOADSKIPPED;
  hr=force_download(p);if(hr<0)return hr;
  if(flags&DIEP_START || playing)return force_start(p,(flags&DIEP_START)?1:iterations?iterations:1,0);
  return DI_OK;
}
static HRESULT W32API force_get(IDirectInputEffect *p,DIEFFECT *out,DWORD flags) {
  GUARD;struct force_effect *e=fv(p);if(!out||(out->dwSize!=sizeof(*out)&&out->dwSize!=__builtin_offsetof(DIEFFECT,dwStartDelay))||flags&~DIEP_ALLPARAMS)return DIERR_INVALIDPARAM;
  DWORD axes=out->cAxes,bytes=out->cbTypeSpecificParams;
  if(flags&(DIEP_AXES|DIEP_DIRECTION)){out->cAxes=e->params.cAxes;if(axes<out->cAxes)return DIERR_MOREDATA;}
  if(flags&DIEP_TYPESPECIFICPARAMS){out->cbTypeSpecificParams=e->params.cbTypeSpecificParams;if(bytes<out->cbTypeSpecificParams)return DIERR_MOREDATA;if(out->cbTypeSpecificParams&&!out->lpvTypeSpecificParams)return DIERR_INVALIDPARAM;w32_copy(out->lpvTypeSpecificParams,e->specific,out->cbTypeSpecificParams);}
  if(flags&DIEP_AXES){if(!out->rgdwAxes)return DIERR_INVALIDPARAM;w32_copy(out->rgdwAxes,e->axes,out->cAxes*4);}
  if(flags&DIEP_DIRECTION){if(!out->rglDirection)return DIERR_INVALIDPARAM;w32_copy(out->rglDirection,e->directions,out->cAxes*4);}
  out->dwFlags=e->params.dwFlags;
  if(flags&DIEP_DURATION)out->dwDuration=e->params.dwDuration;
  if(flags&DIEP_SAMPLEPERIOD)out->dwSamplePeriod=e->params.dwSamplePeriod;
  if(flags&DIEP_GAIN)out->dwGain=e->params.dwGain;
  if(flags&DIEP_TRIGGERBUTTON)out->dwTriggerButton=e->params.dwTriggerButton;
  if(flags&DIEP_TRIGGERREPEATINTERVAL)out->dwTriggerRepeatInterval=e->params.dwTriggerRepeatInterval;
  if(flags&DIEP_STARTDELAY&&out->dwSize==sizeof(*out))out->dwStartDelay=e->params.dwStartDelay;
  if(flags&DIEP_ENVELOPE){if(e->params.lpEnvelope){if(!out->lpEnvelope)return DIERR_MOREDATA;*out->lpEnvelope=e->envelope;}else out->lpEnvelope=NULL;}
  return DI_OK;
}
static ULONG W32API force_add(IDirectInputEffect *p){GUARD;return ++fv(p)->refs;}
static ULONG W32API force_drop(IDirectInputEffect *p){GUARD;struct force_effect *e=fv(p);ULONG refs=--e->refs;if(!refs){if(e->handle&&!force_ready(e->device))force_unload(p);struct device *d=e->device;struct force_effect **link=&d->effects;while(*link&&*link!=e)link=&(*link)->next;if(*link)*link=e->next;drop(e);drelease(&d->views[0].iface);}return refs;}
static HRESULT W32API force_query(IDirectInputEffect *p,const GUID *iid,void **out){GUARD;if(!out)return DIERR_INVALIDPARAM;*out=NULL;if(!unknown(iid)&&!same(iid,&IID_IDirectInputEffect))return DIERR_NOINTERFACE;*out=p;force_add(p);return DI_OK;}
static HRESULT W32API force_initialize(IDirectInputEffect *p,HINSTANCE h,DWORD version,const GUID *g){(void)h;return version>=0x500&&version<=0x800&&same(g,force_guids[fv(p)->type])?DI_OK:DIERR_INVALIDPARAM;}
static HRESULT W32API force_guid(IDirectInputEffect *p,GUID *g){if(!g)return DIERR_INVALIDPARAM;*g=*force_guids[fv(p)->type];return DI_OK;}
static HRESULT W32API force_escape(IDirectInputEffect *p,void *data){(void)p;(void)data;return DIERR_UNSUPPORTED;}
static const IDirectInputEffectVtbl force_vtable={force_query,force_add,force_drop,force_initialize,force_guid,force_get,force_set,force_start,force_stop,force_status,force_download,force_unload,force_escape};
static HRESULT W32API effect(IDirectInputDevice *p,const GUID *g,const void *params,void **out,void *outer) {
  GUARD;if(!out)return DIERR_INVALIDPARAM;*out=NULL;if(outer)return DIERR_NOAGGREGATION;
  struct device *d=dv(p)->owner;UINT type=0;for(;type<11;type++)if(same(g,force_guids[type]))break;
  if(type==11||!(force_types(d)&(1u<<type)))return DIERR_UNSUPPORTED;
  struct force_effect *e=allocate(sizeof(*e));if(!e)return DIERR_OUTOFMEMORY;
  e->iface.lpVtbl=&force_vtable;e->refs=1;e->device=d;e->type=type;e->params.dwSize=sizeof(DIEFFECT);e->params.dwGain=10000;e->params.dwTriggerButton=DI_INFINITE;
  e->next=d->effects;d->effects=e;d->refs++;
  if(params){const DIEFFECT *desc=params;HRESULT hr=force_set(&e->iface,desc,DIEP_ALLPARAMS|(force_ready(d)?DIEP_NODOWNLOAD:0));if(hr<0){force_drop(&e->iface);return hr;}}
  *out=&e->iface;return DI_OK;
}
static HRESULT fill_effect_info(struct device_view *v,void *out,UINT type) {
  if(!out)return DIERR_INVALIDPARAM;BOOL wide=v->index&1;DWORD size=wide?sizeof(DIEFFECTINFOW):sizeof(DIEFFECTINFOA);
  if(w32_u32(out)!=size)return DIERR_INVALIDPARAM;w32_fill(out,0,size);w32_put32(out,size);w32_copy((uint8_t *)out+4,force_guids[type],16);
  w32_put32((uint8_t *)out+20,force_category(type));w32_put32((uint8_t *)out+24,DIEP_ALLPARAMS);
  UINT count=0;while(force_names[type][count]){if(wide)((WCHAR *)((uint8_t *)out+32))[count]=(uint8_t)force_names[type][count];else ((char *)out)[32+count]=force_names[type][count];count++;}return DI_OK;
}
static HRESULT W32API enum_effects(IDirectInputDevice *p,DIENUM cb,void *ctx,DWORD flags) {
  GUARD;if(!cb||flags>DIEFT_CONDITION)return DIERR_INVALIDPARAM;struct device *d=dv(p)->owner;DWORD types=force_types(d);if(!types)return DIERR_UNSUPPORTED;
  d->refs++;
  for(UINT i=0;i<11;i++)if((types&(1u<<i))&&(!flags||flags==force_category(i))){DIEFFECTINFOW info;info.dwSize=(dv(p)->index&1)?sizeof(info):sizeof(DIEFFECTINFOA);fill_effect_info(dv(p),&info,i);if(!cb(&info,ctx))break;}drelease(p);return DI_OK;
}
static HRESULT W32API effect_info(IDirectInputDevice *p,void *out,const GUID *g) {
  GUARD;DWORD types=force_types(dv(p)->owner);for(UINT i=0;i<11;i++)if(same(g,force_guids[i])&&types&(1u<<i))return fill_effect_info(dv(p),out,i);return DIERR_UNSUPPORTED;
}
static HRESULT W32API enum_created(IDirectInputDevice *p,DIENUM cb,void *ctx,DWORD flags) {
  GUARD;struct device *d=dv(p)->owner;if(!force_types(d))return DIERR_UNSUPPORTED;
  if(!cb||flags)return DIERR_INVALIDPARAM;
  /* Snapshot strong refs: callbacks may release effects, device, or create more. */
  UINT count=0;for(struct force_effect *e=d->effects;e;e=e->next)count++;
  if(!count)return DI_OK;struct force_effect **list=allocate(count*sizeof(*list));if(!list)return DIERR_OUTOFMEMORY;
  UINT at=0;for(struct force_effect *e=d->effects;e;e=e->next){e->refs++;list[at++]=e;}
  BOOL active=1;for(UINT i=0;i<count;i++){if(active)active=cb(&list[i]->iface,ctx);force_drop(&list[i]->iface);}drop(list);return DI_OK;
}
static HRESULT W32API ffstate(IDirectInputDevice *p,DWORD *out) {
  GUARD;if(!out)return DIERR_INVALIDPARAM;*out=0;struct device *d=dv(p)->owner;if(!force_types(d))return DIERR_UNSUPPORTED;HRESULT hr=force_ready(d);if(hr)return hr;
  struct ciuki_force_control q={.operation=CIUKI_FORCE_STATE};hr=force_call(d,&q);if(!hr)*out=(q.state&1?DIGFFS_ACTUATORSON:DIGFFS_ACTUATORSOFF)|(q.state&2?DIGFFS_PAUSED:0)|(q.state&4?0:DIGFFS_STOPPED);return hr;
}
static HRESULT W32API command(IDirectInputDevice *p,DWORD cmd) {
  GUARD;if(cmd<1||cmd>6)return DIERR_INVALIDPARAM;struct device *d=dv(p)->owner;if(!force_types(d))return DIERR_UNSUPPORTED;HRESULT hr=force_ready(d);if(hr)return hr;
  struct ciuki_force_control q={.operation=CIUKI_FORCE_COMMAND,.state=cmd};hr=force_call(d,&q);
  if(!hr)for(struct force_effect *e=d->effects;e;e=e->next){if(cmd==DISFFC_RESET)e->handle=0;if(cmd==DISFFC_RESET||cmd==DISFFC_STOPALL)e->playing=0;}return hr;
}
static HRESULT force_gain_property(struct device *d,DIPROPHEADER *h,BOOL set,UINT property) {
  if(!h||h->dwSize!=sizeof(DIPROPDWORD)||h->dwHeaderSize!=sizeof(*h)||h->dwHow!=DIPH_DEVICE||h->dwObj)return DIERR_INVALIDPARAM;
  if(!force_types(d))return DIERR_UNSUPPORTED;
  DIPROPDWORD *value=(void *)h;
  /* PID Reset removes any resident spring; automatic centering enable needs
   * a device-specific driver and is not falsely exposed as a standard PID bit. */
  if(property==9){if(!set){value->dwData=0;return DI_OK;}return value->dwData?DIERR_UNSUPPORTED:DI_OK;}
  if(!set){value->dwData=d->force_gain;return DI_OK;}
  if(value->dwData>10000)return DIERR_INVALIDPARAM;
  if(d->force_acquired){struct ciuki_force_control q={.operation=CIUKI_FORCE_GAIN,.gain=value->dwData};HRESULT hr=force_call(d,&q);if(hr)return hr;}
  d->force_gain=value->dwData;return DI_OK;
}
