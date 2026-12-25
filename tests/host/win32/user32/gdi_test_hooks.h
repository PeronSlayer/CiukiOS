/* Optional mechanisms shared by hosts of the production USER/GDI schedules.
 * Each binary links exactly one GDI host. SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef USER32_GDI_TEST_HOOKS_H
#define USER32_GDI_TEST_HOOKS_H
#ifndef USER32_GDI_TEST_THREADS_EXIST
uint32_t (*host_gdi_thread_id)(void);
void (*host_gdi_wait_word)(void);
#endif

/* A known glyph makes the ETO_CLIPPED regression independent of font files. */
static int accounting_metrics(void *face,unsigned em,struct w32_gdi_font_metrics *m) {
  (void)face;(void)em;*m=(struct w32_gdi_font_metrics){8*64,0,0,8*64};return 1;
}
static int accounting_glyph(void *face,unsigned em,DWORD cp,int index,struct w32_gdi_glyph *g) {
  (void)face;(void)em;(void)cp;(void)index;static uint8_t bits[64]={[0 ... 63]=255};
  *g=(struct w32_gdi_glyph){8,8,8,0,8,8*64,bits};return 1;
}
static void accounting_free(void *face,struct w32_gdi_glyph *g) {(void)face;(void)g;}
DWORD host_gdi_accounting_font(void) {
  const struct w32_gdi_font_provider provider={.metrics=accounting_metrics,.raster=accounting_glyph,.free_glyph=accounting_free};
  return w32_gdi_create_font(&provider,0,8*64);
}
#endif
