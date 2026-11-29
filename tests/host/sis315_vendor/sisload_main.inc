typedef void (WINAPI *pfv)(void);
static void *proc_table;
static void WINAPI set_proc_table(void *t) { lg("SetProcTable callback %p\n", t); proc_table = t; }

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: sisload sisgl.dll [scene]\n"); return 1; }
    logf_ = fopen(getenv("SIS_LOG") ? getenv("SIS_LOG") : "/dev/null", "w");
    capf = fopen(getenv("SIS_CAP") ? getenv("SIS_CAP") : "capture.bin", "wb");
    struct sigaction sa = { .sa_sigaction = segv, .sa_flags = SA_SIGINFO };
    sigaction(SIGSEGV, &sa, 0); sigaction(SIGILL, &sa, 0); sigaction(SIGFPE, &sa, 0); sigaction(SIGBUS, &sa, 0);
    vram = mmap((void *)(uintptr_t)(getenv("SIS_VRAM") ? strtoul(getenv("SIS_VRAM"), 0, 0) : 0x30000000u), VRAM_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    mmio = mmap((void *)0x2f000000u, MMIO_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    dd_init();
    agp = mmap((void *)0x2e000000u, AGP_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (getenv("SIS_CHIPVER")) chip_ver = strtoul(getenv("SIS_CHIPVER"), 0, 0);
    if (getenv("SIS_W")) win_w = atoi(getenv("SIS_W"));
    if (getenv("SIS_H")) win_h = atoi(getenv("SIS_H"));
    load_pe(argv[1]);
    setup_fs();
    DWORD (WINAPI *dllmain)(DWORD, DWORD, DWORD) = export_of("DllMain");
    lg("== DllMain\n");
    DWORD r = dllmain(0x69000000, 1, 0);
    lg("DllMain -> %u\n", r);
    DWORD (WINAPI *validate)(DWORD) = export_of("DrvValidateVersion");
    lg("== DrvValidateVersion -> %u\n", validate(1));
    int (WINAPI *describe)(DWORD, int, DWORD, void *) = export_of("DrvDescribePixelFormat");
    uint8_t pfd[40];
    int npf = describe(FAKE_HDC, 1, 40, pfd);
    lg("== DrvDescribePixelFormat -> %d formats\n", npf);
    int chosen = 0;
    for (int i = 1; i <= npf && i < 200; i++) {
        memset(pfd, 0, sizeof pfd);
        describe(FAKE_HDC, i, 40, pfd);
        DWORD fl = *(DWORD *)(pfd + 4);
        lg("  pf %d flags=%x type=%d color=%d depth=%d stencil=%d accum=%d\n", i, fl, pfd[8], pfd[9], pfd[23], pfd[24], pfd[18]);
        if (!chosen && (fl & 0x25) == 0x25 && pfd[9] == 32 && pfd[23] >= 16) chosen = i;
    }
    if (getenv("SIS_PF")) chosen = atoi(getenv("SIS_PF"));
    if (!chosen) chosen = 1;
    cur_pf = chosen;
    DWORD (WINAPI *setpf)(DWORD, int) = export_of("DrvSetPixelFormat");
    lg("== DrvSetPixelFormat %d -> %u\n", chosen, setpf(FAKE_HDC, chosen));
    DWORD (WINAPI *create)(DWORD) = export_of("DrvCreateContext");
    DWORD ctx = create(FAKE_HDC);
    lg("== DrvCreateContext -> %x\n", ctx);
    if (!ctx) { fprintf(stderr, "no context\n"); return 3; }
    void *(WINAPI *setctx)(DWORD, DWORD, void *) = export_of("DrvSetContext");
    DWORD *tbl = setctx(FAKE_HDC, ctx, (void *)set_proc_table);
    lg("== DrvSetContext -> %p entries=%u\n", tbl, tbl ? tbl[0] : 0);
    if (!tbl) { fprintf(stderr, "no table\n"); return 3; }
    run_scene(tbl, argc > 2 ? argv[2] : "tri");
    DWORD (WINAPI *swap)(DWORD) = export_of("DrvSwapBuffers");
    lg("== DrvSwapBuffers -> %u\n", swap(FAKE_HDC));
    dump_capture();
    if (getenv("SIS_TEXDUMP")) { FILE *f = fopen(getenv("SIS_TEXDUMP"), "wb"); if (f) { fwrite(vram + 0x1080000, 1, 8192, f); fclose(f); } }
    lg("== done\n");
    fprintf(stderr, "ok\n");
    return 0;
}
