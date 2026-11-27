/* Private scalar CRT boundary. SPDX-License-Identifier: MIT */
#ifndef W32_HOST_MODEL
#include <w32/kernel32.h>
#include <stddef.h>
void *malloc(size_t n) { return n <= 64u*1024*1024 ? HeapAlloc(GetProcessHeap(),0,n) : 0; }
void *calloc(size_t n,size_t size) {
  if (size && n > 64u*1024*1024/size) return 0;
  return HeapAlloc(GetProcessHeap(),8,n*size);
}
void free(void *p) { if(p) HeapFree(GetProcessHeap(),0,p); }
void *memcpy(void *d,const void *s,size_t n) {
  unsigned char *a=d; const unsigned char *b=s;
  for(size_t i=0;i<n;i++) a[i]=b[i];
  return d;
}
void *memset(void *d,int c,size_t n) {
  unsigned char *a=d; for(size_t i=0;i<n;i++) a[i]=(unsigned char)c; return d;
}
double fabs(double x) { return x < 0 ? -x : x; }
double floor(double x) {
  if (!(x > -2147483647.0 && x < 2147483647.0)) return x;
  int i=(int)x;
  return i>x ? i-1.0 : i;
}
double sqrt(double x) { double r; __asm__("fsqrt":"=t"(r):"0"(x)); return r; }
double sin(double x) { double r; __asm__("fsin":"=t"(r):"0"(x)); return r; }
double cos(double x) { double r; __asm__("fcos":"=t"(r):"0"(x)); return r; }
int _fltused=1;
int W32API GluDllMain(void *module,unsigned reason,void *reserved) {
  (void)module; (void)reason; (void)reserved; return 1;
}
#endif
