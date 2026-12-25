#define AGP_SIZE (4u << 20)
static uint8_t *agp;
static DWORD chip_ver = 6;
/* Round 12: SIS_CAPMAX (MiB, at most 32) raises the capture's bound for the zcap scene. */
static FILE *capf; static long cap_bytes, cap_cap = 4L << 20;
static void cap_put(DWORD tag, DWORD n, const DWORD *p)
{
    if (getenv("SIS_CAPMAX") && atoi(getenv("SIS_CAPMAX")) > 4 && atoi(getenv("SIS_CAPMAX")) <= 32)
        cap_cap = (long)atoi(getenv("SIS_CAPMAX")) << 20;
    if (!capf || cap_bytes + 8 + 4L * n > cap_cap) return;
    fwrite(&tag, 4, 1, capf); fwrite(&n, 4, 1, capf); if (n) fwrite(p, 4, n, capf);
    cap_bytes += 8 + 4L * n; fflush(capf);
}
static void capture_mark(const char *what)
{
    DWORD b[16] = {0}; strncpy((char *)b, what, 63);
    cap_put(0x4d41524b /* MARK */, 16, b);
}
static void capture_dispatch(DWORD sub, DWORD *in)
{
    DWORD n = in[4]; const DWORD *p = (const DWORD *)(uintptr_t)in[5];
    lg("  DISPATCH sub=%x flags=%x dwords=%u buf=%p in6=%x in9=%x\n", sub, in[1], n, p, in[6], in[9]);
    DWORD hdr[8] = { sub, in[1], in[2], in[3], in[6], in[7], in[8], in[9] };
    cap_put(0x48445220 /* HDR */, 8, hdr);
    if (p && n < (8u << 20)) cap_put(0x434d4453 /* CMDS */, n, p);
}
/* Display-driver escape 0x1100 stand-in. Logs every sub-command; answers the ones the ICD needs. */
int escape_1100(DWORD *in, DWORD insz, DWORD *out, DWORD outsz)
{
    DWORD sub = in[0];
    lg("  esc1100 sub=%x in:", sub);
    for (DWORD i = 0; i < insz / 4 && i < 12; i++) lg(" %08x", in[i]);
    lg("\n");
    if (out) memset(out, 0, outsz);
    DWORD last = outsz / 4 - 1;
    switch (sub) {
    case 0x13: /* CMD_GET_VM_BASE: linear video memory base */
        out[last] = (DWORD)(uintptr_t)vram + (getenv("SIS_VMDELTA") ? strtoul(getenv("SIS_VMDELTA"), 0, 0) : 0); return 1;
    case 0x17: /* CMD_GET_ENG_IO: linear engine register base */
        out[last] = (DWORD)(uintptr_t)mmio; return 1;
    case 0x0f: /* CMD_GETCHIPVER: 0x100 is the ICD's own SiS310 default */
        out[4] = chip_ver; out[last] = 0; return 1; /* [4] chip type (6 = 315, 16 = 330), [6] revision */
    case 0x12: /* CMD_GET_AGP_PHY */
        out[last] = 0xe0000000u; return 1;
    case 0x15: /* CMD_GET_AGP_Buffer: linear address, size */
        out[last - 1] = (DWORD)(uintptr_t)agp; out[last] = AGP_SIZE; return 1;
    case 0x0c: case 0x16: case 0x18: case 0x19: /* CMD_DISPATCH: [4] = dwords, [5] = buffer */
        capture_dispatch(sub, in);
        return 1;
    default:
        return 1;
    }
}

static void dump_capture(void)
{
    FILE *f = getenv("SIS_MMIO") ? fopen(getenv("SIS_MMIO"), "w") : 0;
    if (!f) return;
    for (DWORD r = 0; r < MMIO_SIZE; r += 4) if (mmio_r32(r)) fprintf(f, "%05x %08x\n", r, mmio_r32(r));
    fclose(f);
}
