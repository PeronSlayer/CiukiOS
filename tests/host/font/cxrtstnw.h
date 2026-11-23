/* Run the exact runtime font fixture over production GDI/FreeType using the
 * existing corpus's file/registry transport. SPDX-License-Identifier: MIT */
static const char *mode_name;
static unsigned failed;
static char cxrt_folder[2048];
static void report(unsigned bit,unsigned step)
{
  if (step) { failed|=1u<<bit; fprintf(stderr,"cxrt fonts bit=%u step=%u\n",bit,step); }
}
static int same(const void *a,const void *b,size_t n) { return !memcmp(a,b,n); }
static int equal(const char *a,const char *b) { return !w32_stricmp(a,b); }
static int sample(const char *name,const void *bytes,DWORD size,char *path,size_t cap)
{
  (void)name;
  if (snprintf(path,cap,"%s/external/rtfm-private.fon",cxrt_folder)>=(int)cap) return 0;
  FILE *out=fopen(path,"wb");
  if (!out) return 0;
  int ok=fwrite(bytes,1,size,out)==size;
  return !fclose(out) && ok;
}
#define RTFM_MODE 9
#define run cxrt_fonts_run
#include "../../../src/probes/win32_rtfm/cxrtstnw.inc"
#undef run
#undef RTFM_MODE
static void test_cxrt_fonts(const char *folder)
{
  snprintf(cxrt_folder,sizeof(cxrt_folder),"%s",folder);
  failed=0; cxrt_fonts_run(); assert(mode_name && !strcmp(mode_name,"fonts"));
  assert(!failed);
  char path[2048]; assert(snprintf(path,sizeof(path),"%s/external/rtfm-private.fon",folder)<(int)sizeof(path));
  assert(!remove(path));
  puts("PASS exact cxrt runtime font fixture over production GDI");
}
