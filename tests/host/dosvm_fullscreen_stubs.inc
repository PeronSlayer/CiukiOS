/* The guest instruction runner has no physical VGA or desktop. */
void dosvm_client_priority(struct dosvm *v) { (void)v; }
void dosvm_fullscreen_switch(const struct task *t) { (void)t; }
void dosvm_fullscreen_stopping(struct dosvm *v) { (void)v; }
void dosvm_fullscreen_checkpoint(struct dosvm *v) { (void)v; }
void dosvm_fullscreen_progress(struct dosvm *v,uint32_t c,uint32_t i) { (void)v;(void)c;(void)i; }
void dosvm_fullscreen_io_progress(struct dosvm *v) { (void)v; }
void dosvm_fullscreen_video(struct dosvm *v) { (void)v; }
int dosvm_fullscreen_leave(struct dosvm_key k,bool b) { (void)k;(void)b;return 0; }
void dosvm_fullscreen_model_begin(struct dosvm *v) { (void)v; }
void dosvm_fullscreen_model_end(struct dosvm *v) { (void)v; }
int dosvm_fullscreen_mode_begin(struct dosvm *v) { (void)v;return 0; }
/* dosvm_vga_vbe.c re-enters a retained full screen after 4F02h; no owner here. */
int dosvm_fullscreen_enter(struct dosvm_key k) { (void)k;return -EOPNOTSUPP; }
bool dosvm_fullscreen_admissible(struct dosvm_key k) { (void)k;return false; } /* fx-accfail: no display to take */
void dosvm_fullscreen_mode_changed(struct dosvm *v) { (void)v; }
void dosvm_fullscreen_view_changed(struct dosvm *v) { (void)v; }
int dosvm_fullscreen_vbe_begin(struct dosvm *v) { (void)v;return 0; }
void dosvm_fullscreen_vbe_end(struct dosvm *v,int acquired) { (void)v;(void)acquired; }
bool dosvm_fullscreen_vbe_status(struct dosvm *v,uint8_t *status) { (void)v;(void)status;return false; }
bool dosvm_fullscreen_aperture(struct dosvm *v,uint32_t l,unsigned n,bool w)
{ (void)v;(void)l;(void)n;(void)w;return false; }
bool dosvm_fullscreen_pinned(const struct dosvm *v) { return v->fullscreen_hold; }
const struct task *dosvm_fullscreen_presenter(const struct dosvm *v) { (void)v;return 0; } /* fx-war2cur */
/* fx-dosvga: no native DAC to program; the virtual VGA keeps the write. */
bool dosvm_fullscreen_dac_write(struct dosvm *v,uint16_t p,uint8_t b) { (void)v;(void)p;(void)b;return false; }
bool dosvm_fullscreen_linear_port(struct dosvm *v,unsigned p,bool w,uint8_t *b) { (void)v;(void)p;(void)w;(void)b;return false; }
void dosvm_fullscreen_linear_reclaim(struct dosvm *v) { (void)v; }
bool dosvm_fullscreen_palette_ports(const struct dosvm *v,bool r) { (void)v;(void)r;return false; } /* fx-e500dos round 3 */
bool dosvm_fullscreen_active(struct dosvm_key key) { (void)key;return false; }
bool dosvm_fullscreen_vga_lease(const struct dosvm *v) { (void)v;return false; }
bool dosvm_fullscreen_service(void) { return false; }
bool display_fullscreen_supported(uint16_t mode) { (void)mode;return false; }
/* 101-dosvid2: no provider LFB to borrow, so the direct lease is never taken. */
#include <ciuki/display.h>
#include <ciuki/mtrr.h>
bool display_fullscreen_native(void) { return false; }
int display_fullscreen_vbe(struct biosvm_regs *r,void *data,unsigned bytes)
{ (void)r;(void)data;(void)bytes;return -EOPNOTSUPP; }
int display_fullscreen_vbe_prepare(uint16_t mode) { (void)mode;return -EOPNOTSUPP; }
int display_fullscreen_vbe_mode(uint16_t mode,const uint8_t crtc[59])
{ (void)mode;(void)crtc;return -EOPNOTSUPP; }
int display_fullscreen_lfb(struct display_lfb *lfb) { (void)lfb;return -EOPNOTSUPP; }
/* fx-e500dos: no adapter DAC outside a full screen (display.c answers 0). */
unsigned display_fullscreen_dac_bits(void) { return 0; }
bool vmm_cache_alias_ok(uint32_t p,uint32_t n,uint32_t f) { (void)p;(void)n;(void)f;return false; }
void framebuffer_write_drain(void) { }
int display_fullscreen_write(uint32_t off,const void *p,uint32_t n)
{ (void)off;(void)p;(void)n;return -EOPNOTSUPP; }
int dosvm_fullscreen_port(uint16_t p,unsigned n,bool w,uint32_t *v)
{ (void)p;(void)n;(void)w;(void)v; abort(); }
void dosvm_fullscreen_status(struct dosvm *v,uint16_t p,unsigned n,uint32_t *x)
{ (void)v;(void)p;(void)n;(void)x; abort(); }
