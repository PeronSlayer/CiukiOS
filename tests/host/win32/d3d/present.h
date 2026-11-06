/* Verify the actual GDI client surface after D3D presentation. This is
 * separate from the D3D lock/readback check; scanout still needs a display
 * capture by the runtime controller. SPDX-License-Identifier: MIT */
static int presented_window(HWND window, DWORD *hash) {
    static const DWORD colors[4] = {0xffff00, 0x00ffff, 0xff00ff, 0xffffff};
    HDC dc = GetDC(window);
    if (!dc) return 0;
    int valid = 1;
    *hash = 2166136261u;
    for (unsigned y = 0; y < 64; ++y) for (unsigned x = 0; x < 64; ++x) {
        COLORREF value = GetPixel(dc, x, y);
        DWORD rgb = (value & 255) << 16 | (value & 0xff00) | ((value >> 16) & 255);
        if (value == CLR_INVALID || rgb != colors[(y >= 32) * 2 + (x >= 32)]) valid = 0;
        for (unsigned k = 0; k < 3; ++k) {
            *hash = (*hash ^ (rgb & 255)) * 16777619u;
            rgb >>= 8;
        }
    }
    return ReleaseDC(window, dc) && valid;
}
#if D3D_VERSION >= 8
static int presented_green(HWND window) {
    HDC dc = GetDC(window);
    if (!dc) return 0;
    int valid = 1;
    for (unsigned y = 0; y < 64; ++y) for (unsigned x = 0; x < 64; ++x)
        if (GetPixel(dc, x, y) != RGB(0, 255, 0)) valid = 0;
    return ReleaseDC(window, dc) && valid;
}
#endif
