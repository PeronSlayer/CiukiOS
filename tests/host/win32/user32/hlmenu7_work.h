/* Host work accounting, shared across the USER/GDI typedef boundary. */
#ifndef HLMENU7_WORK_H
#define HLMENU7_WORK_H
enum { HM7_RASTER, HM7_SNAPSHOT, HM7_MOVE, HM7_COMPOSE, HM7_PREPARE, HM7_PATHS };
struct hm7_work {
  uint64_t copied, converted, from565_to32, scalar, ns;
  unsigned calls;
};
extern struct hm7_work hm7_work[HM7_PATHS];
extern unsigned hm7_path;
extern uint64_t hm7_scalar;
extern const void *hm7_shared;
extern void (*hm7_charge)(uint64_t);
void hm7_reset(void);
unsigned hm7_slow_total(void);
unsigned hm7_dc_bpp(uint32_t);
#endif
