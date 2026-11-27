/* Authored USB PID descriptor/endpoint fixture; no physical-device claim.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/force.h>
#include <ciuki/usb.h>
#include <ciuki/security.h>
struct security_subject { unsigned refs; bool live; };
static struct security_subject subject_a={1,true},subject_b={1,true};
int security_subject_get(struct security_subject *s){if(!s)return -13;s->refs++;return 0;}
void security_subject_put(struct security_subject *s){assert(s->refs>1);s->refs--;}
bool security_subject_live(const struct security_subject *s){return s&&s->live;}
bool security_process_live(const struct process *p){return p&&security_subject_live(p->subject);}
#define CIUKI_FORCE_SECURITY_MODEL
static struct usb_host host;
static unsigned transfers,stops,disables,resets,allocations,fail_transfer,next_block=3,load_full;
static unsigned allocate_requested,seen[14];
static uint64_t tick;
void *(kzalloc)(size_t n){assert(n<=KHEAP_MAX_REQUEST);void *p=calloc(1,n);if(p)allocations++;return p;}
void kfree(void *p){if(p){assert(allocations);allocations--;free(p);}}
unsigned usb_count(void){return 1;}
const struct usb_host *usb_get(unsigned i){return i?NULL:&host;}
bool usb_host_take_until(struct usb_host *h,uint64_t deadline){assert(h==&host&&deadline>tick);assert(!h->busy);h->busy=true;return true;}
void usb_host_drop(struct usb_host *h){assert(h->busy);h->busy=false;}
static uint64_t now(void *cookie){(void)cookie;return tick;}
/* Access parser roles to build an independent wire decoder; test commands
 * still go through the public provider and the actual USB control boundary. */
#include "../../../src/kernel/usb/usb_force.c"
void usb_device_quarantine(struct usb_device *d,const char *why){assert(why);usb_force_device_detach(d,false);d->quarantined=true;}
int usb_control(struct usb_device *d,uint8_t request_type,uint8_t request,uint16_t value,uint16_t index,void *data,unsigned length){
 assert(d==&host.devices[0]&&index==2&&length>1&&length<=64);transfers++;
 if(fail_transfer){fail_transfer=0;return -USB_ETIMEDOUT;}
 struct usb_hid *h=&d->hid[0];struct usb_force *p=h->force;
 unsigned r=0;for(;r<REPORTS;r++)if(p->report[r].id==(value&255)&&p->report[r].kind==(value>>8))break;
 assert(r<REPORTS&&length==1+(p->report[r].bits+7)/8&&((uint8_t *)data)[0]==(value&255));seen[r]++;
 uint8_t *b=data;
 if(request==1){assert(request_type==0xa1);if(r==POOL){raw(p,r,0xa9,b,1);}else if(r==LOAD){assert(allocate_requested);allocate_requested=0;raw(p,r,0x8b,b,p->load[load_full?1:0]);raw(p,r,0x22,b,next_block++);}else assert(0);}
 else {assert(request==9&&request_type==0x21);if(r==CONTROL){unsigned op=(unsigned)get(p,r,0x96,b);if(op==p->control[2])stops++;if(op==p->control[1])disables++;if(op==p->control[3])resets++;}if(r==CREATE){assert(get(p,r,0x25,b)>0);allocate_requested=1;}if(r==SET){assert(get(p,r,0x22,b)>=3);assert(get(p,r,0x50,b)==1234);assert(get(p,r,0x52,b)==10000);}}
 return (int)length;
}
static uint8_t descriptor[2040];static unsigned length;
static void byte(unsigned v){assert(length<sizeof(descriptor));descriptor[length++]=(uint8_t)v;}
static void item(unsigned tag,unsigned v,unsigned n){byte(tag|(n==4?3:n));for(unsigned i=0;i<n;i++)byte(v>>(i*8));}
static void usage(unsigned u){item(4,15,1);item(8,u,1);}
static void collection(unsigned u){usage(u);item(0xa0,2,1);}
static void report(unsigned role,unsigned kind){collection(report_usage[role]);item(0x84,2+role,1);(void)kind;}
static void value(unsigned u,int low,unsigned high,unsigned size,unsigned kind){usage(u);item(0x14,(unsigned)low,4);item(0x24,high,4);item(0x34,0,1);item(0x44,0,1);item(0x54,0,1);item(0x64,0,1);item(0x74,size,1);item(0x94,1,1);item(kind==1?0x80:kind==3?0xb0:0x90,2,1);}
static void array(unsigned parent,const uint8_t *us,unsigned n,unsigned kind){collection(parent);for(unsigned i=0;i<n;i++)usage(us[i]);item(0x14,1,1);item(0x24,n,1);item(0x74,8,1);item(0x94,1,1);item(kind==3?0xb0:0x90,0,1);byte(0xc0);}
static void make_descriptor(void){
 length=0;item(4,1,1);item(8,4,1);item(0xa0,1,1);
 /* Normal input report lives alongside 13 PID reports. */
 item(0x84,1,1);item(8,0x30,1);item(0x14,0,1);item(0x24,255,2);item(0x74,8,1);item(0x94,1,1);item(0x80,2,1);
 for(unsigned r=0;r<REPORTS;r++){
  unsigned kind=r==STATE?1:(r==POOL||r==LOAD||r==CREATE)?3:2;report(r,kind);
  if(r==SET){value(0x22,1,255,8,kind);array(0x25,effect_usage,11,kind);value(0x50,0,65535,16,kind);/* duration exponent milliseconds */
   item(0x54,0x0d,1); /* no effect on earlier field: next values reset globals */
   value(0x52,0,10000,16,kind);value(0x53,0,32,8,kind);value(0x54,0,65535,16,kind);value(0x56,0,1,1,kind);
   collection(0x55);item(4,1,1);item(8,0x30,1);item(8,0x31,1);item(0x14,0,1);item(0x24,1,1);item(0x74,1,1);item(0x94,2,1);item(0x90,2,1);byte(0xc0);
   collection(0x57);item(4,10,1);item(8,1,1);item(8,2,1);item(0x24,35999,4);item(0x74,16,1);item(0x94,2,1);item(0x90,2,1);byte(0xc0);
  }else if(r==ENV){value(0x22,1,255,8,kind);for(unsigned u=0x5b;u<=0x5e;u++)value(u,0,65535,16,kind);}
  else if(r==COND){value(0x22,1,255,8,kind);value(0x23,0,1,8,kind);for(unsigned u=0x60;u<=0x65;u++)value(u,u<=0x62?-10000:0,10000,16,kind);}
  else if(r==PERIODIC){value(0x22,1,255,8,kind);value(0x70,0,10000,16,kind);value(0x6f,-10000,10000,16,kind);value(0x71,0,35999,16,kind);value(0x72,0,65535,16,kind);}
  else if(r==CONSTANT){value(0x22,1,255,8,kind);value(0x70,-10000,10000,16,kind);}
  else if(r==RAMP){value(0x22,1,255,8,kind);value(0x75,-10000,10000,16,kind);value(0x76,-10000,10000,16,kind);}
  else if(r==OP){static const uint8_t op[]={0x79,0x7a,0x7b};value(0x22,1,255,8,kind);array(0x78,op,3,kind);value(0x7c,0,255,8,kind);}
  else if(r==GAIN)value(0x7e,0,10000,16,kind);
  else if(r==POOL)value(0xa9,0,1,8,kind);
  else if(r==LOAD){static const uint8_t status[]={0x8c,0x8d,0x8e};value(0x22,1,255,8,kind);array(0x8b,status,3,kind);}
  else if(r==FREE)value(0x22,1,255,8,kind);
  else if(r==CONTROL){static const uint8_t control[]={0x97,0x98,0x99,0x9a,0x9b,0x9c};array(0x96,control,6,kind);}
  else if(r==CREATE)array(0x25,effect_usage,11,kind);
  else if(r==STATE){value(0x22,1,255,8,kind);value(0x94,0,1,1,kind);value(0xa0,0,1,1,kind);value(0x9f,0,1,1,kind);}
  byte(0xc0);
 }
 byte(0xc0);
}
static struct ciuki_force_control query(unsigned op){return (struct ciuki_force_control){.version=1,.size=sizeof(struct ciuki_force_control),.device=1,.generation=7,.operation=op,.token=5};}
int main(void){
 make_descriptor();struct usb_force *p=usb_force_parse(descriptor,length);assert(p&&p->types==0x7ff&&p->axes==3);
 /* Constant duration field has seconds per spec; use 1234 seconds here to
  * keep the independent wire oracle an exact integer. */
 host.io.now=now;host.ready=true;host.device_count=1;
 struct usb_device *d=&host.devices[0];d->host=&host;d->generation=7;d->present=d->configured=true;
 struct usb_hid *h=&d->hid[0];h->interface=2;h->active=true;h->force=p;
 struct usb_hid_reports reports={.caps={.classes=CIUKI_HID_JOYSTICK}};h->reports=&reports;
 struct process owner_record={.subject=&subject_a};struct process *owner=&owner_record,*other=calloc(1,sizeof(*other));assert(other);other->subject=&subject_b;struct ciuki_force_control q=query(CIUKI_FORCE_QUERY);assert(!usb_force_control(owner,&q)&&q.types==0x7ff&&q.axes==3&&!transfers);
 q=query(CIUKI_FORCE_ACQUIRE);assert(!usb_force_control(owner,&q)&&stops==1&&disables==1&&resets==1&&subject_a.refs==2);
 assert(usb_force_control(other,&q)==-16);q.token=6;assert(usb_force_control(owner,&q)==-16);
 unsigned handles[11];
 for(unsigned type=0;type<11;type++){
  q=query(CIUKI_FORCE_DOWNLOAD);q.type=type;q.axes=3;q.duration=1234000000;q.gain=10000;q.trigger=UINT32_MAX;
  if(type>=2&&type<7){q.parameters[0][0]=9000;q.parameters[0][2]=18000;q.parameters[0][3]=1000000;}
  if(type>=7){q.parameters[0][3]=q.parameters[0][4]=q.parameters[1][3]=q.parameters[1][4]=10000;}
  assert(!usb_force_control(owner,&q)&&q.effect);handles[type]=q.effect;
  struct ciuki_force_control start=query(CIUKI_FORCE_START);start.effect=q.effect;start.iterations=3;assert(!usb_force_control(owner,&start));
  start.operation=CIUKI_FORCE_STATUS;assert(!usb_force_control(owner,&start)&&start.state==1);
  /* A device's finite-effect completion report is authoritative even when
   * the client has issued no Stop or intermediate status request. */
  uint8_t complete[64]={0};complete[0]=p->report[STATE].id;
  unsigned block=0;for(unsigned i=0;i<EFFECTS;i++)if(p->slot[i].handle==q.effect)block=p->slot[i].block;
  assert(block);raw(p,STATE,0x22,complete,block);raw(p,STATE,0xa0,complete,1);
  unsigned before=transfers;
  assert(usb_force_input(h,complete,1+(p->report[STATE].bits+7)/8)==1);
  assert(!usb_force_control(owner,&start)&&!start.state&&transfers==before);
  start.operation=CIUKI_FORCE_STOP;assert(!usb_force_control(owner,&start));start.operation=CIUKI_FORCE_UNLOAD;assert(!usb_force_control(owner,&start));
  assert(usb_force_control(owner,&start)==-2);
 }
 assert(handles[10]>handles[0]&&seen[COND]>=8&&seen[PERIODIC]>=5&&seen[CONSTANT]&&seen[RAMP]);
 q=query(CIUKI_FORCE_DOWNLOAD);q.type=0;q.axes=1;q.duration=1234000000;q.gain=10000;q.trigger=UINT32_MAX;load_full=1;assert(usb_force_control(owner,&q)==-ENOSPC);load_full=0;
 q=query(CIUKI_FORCE_RELEASE);assert(!usb_force_control(owner,&q));q.operation=CIUKI_FORCE_ACQUIRE;assert(!usb_force_control(other,&q));
 usb_force_process_exit(other);assert(usb_force_control(owner,&q)==-16);
 subject_b.live=false;free(other);other=NULL; /* worker must never dereference the dead process */
 usb_force_service(&host);assert(!p->owner&&subject_b.refs==1);assert(!usb_force_control(owner,&q));
 q.generation=8;unsigned before=transfers;assert(usb_force_control(owner,&q)==-19&&transfers==before);
 q=query(CIUKI_FORCE_RELEASE);fail_transfer=1;assert(usb_force_control(owner,&q)==-USB_ETIMEDOUT&&d->quarantined&&!p->owner);
 assert(subject_a.refs==1);
 d->quarantined=false;d->present=d->configured=true;
 q=query(CIUKI_FORCE_ACQUIRE);assert(!usb_force_control(owner,&q));
 unsigned old_stops=stops;usb_force_detach(h);assert(p->revoked&&p->owner&&stops==old_stops);
 h->active=false;usb_force_service(&host);assert(!p->owner&&stops==old_stops+1&&subject_a.refs==1);
 h->active=true;assert(!usb_force_control(owner,&q));
 host.busy=true;old_stops=stops;usb_force_device_detach(d,false);host.busy=false;
 assert(!p->owner&&stops==old_stops+1&&subject_a.refs==1);
 assert(!usb_force_control(owner,&q));old_stops=stops;usb_force_device_detach(d,true);
 assert(!p->owner&&stops==old_stops&&subject_a.refs==1);
 kfree(p);h->force=NULL;assert(!allocations);
 descriptor[length++]=0xff;assert(!usb_force_parse(descriptor,length)&&!allocations);
 puts("PASS USB PID: descriptor roles/selectors, all 11 real effect reports, allocation/full/unload, exclusive tokens, process death stop/reset, generation and transport quarantine");return 0;
}
