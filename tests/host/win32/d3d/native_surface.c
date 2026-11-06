/* CiukiOS GDI storage for the Wine native Windows-boundary fixture.
 * SPDX-License-Identifier: MIT */
#include "../gdi32/support.h"
#include <w32/opengl32.h>
#include <assert.h>
#include <stdio.h>
void gl_kernel_setup(int);
void gl_kernel_mode(unsigned, unsigned);
void gl_kernel_teardown(void);
void gl_hardware_native(int);
unsigned gl_kernel_draws(void);
unsigned gl_kernel_writes(void);
static HDC dc;
static unsigned start_draws, start_writes;
static HBITMAP bitmap;
static HGDIOBJ old;
unsigned int d3d_native_surface_dc(void) { return dc; }
void d3d_native_surface_open(int hardware) {
    if (hardware) { gl_kernel_mode(64,64); gl_kernel_setup(2); gl_hardware_native(1); start_draws=gl_kernel_draws(); start_writes=gl_kernel_writes(); }
    dc = CreateCompatibleDC(0);
    BITMAPINFO info = {.bmiHeader={.biSize=40,.biWidth=64,.biHeight=-64,.biPlanes=1,.biBitCount=32}};
    void *bits;
    bitmap = CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,0,0);
    old = SelectObject(dc,bitmap);
    assert(dc && bitmap && bits && old);
}
void d3d_native_surface_close(int hardware) {
    assert(SelectObject(dc,old) && DeleteObject(bitmap) && DeleteDC(dc));
    dc=0; bitmap=0;
    if (hardware) {
        printf("WINE_SAVAGE draws=%u mmio_writes=%u\n", gl_kernel_draws()-start_draws, gl_kernel_writes()-start_writes);
        assert(gl_kernel_draws() > start_draws && gl_kernel_writes() > start_writes);
        gl_hardware_native(0); gl_kernel_teardown();
    }
}
