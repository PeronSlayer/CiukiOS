/* fx-dpmi21: protected-mode INT 21h behind the advertised MS-DOS DPMI
 * extensions (Microsoft "MS-DOS API Extensions for DPMI Hosts" 0.04,
 * sections 5-8), one test per function family for a 16-bit and a 32-bit
 * client. The fake DOS below serves only real-mode registers and memory:
 * a selector passed through as a segment, or a DOS segment returned as a
 * selector, shows up as wrong bytes or a wrong base. Before fx-dpmi21 the
 * host reflected these calls with DS=ES=0 and the caller's selectors
 * restored (Borland RTM's mov byte es:[bx],1 on the InDOS pointer, Jazz
 * Jackrabbit, fx-dosvm-beta1 item 5). Included by dosvm_test.c after
 * dosvm_dpmi_test.inc. SPDX-License-Identifier: GPL-2.0-only */
#define T21_DOS_DATA 0x0070u             /* the fake DOS's data segment */
#define T21_TLB_SEG 0xC200u              /* DPMI_TLB_SEG: the host's transfer buffer */
static char dos_out[16384];             /* 09h/40h output */
static unsigned dos_out_len;
static char dos_path[300];              /* last 3Dh/4Eh/4Bh path */
static uint8_t dos_tail[128];           /* last 4Bh command tail */
static uint32_t dos_file_pos, dos_file_size;
static uint16_t dos_dta_seg = PSP_SEG, dos_dta_off = 0x80, dos_last_ds;
static uint8_t t21_byte(uint32_t i) { return (uint8_t)(i * 7u + 3u); }   /* the fake file's bytes */

/* Bytes at a real-mode address up to `end` (not stored) or max-1; returns
 * how many were read (a NUL inside a '$' string is a byte like any other). */
static unsigned dos_string(struct dosvm *v, uint32_t at, char *out, unsigned max, char end)
{
    unsigned i = 0;
    for (; i + 1 < max; i++) { CHECK(!dosvm_read(v, at + i, &out[i], 1)); if (out[i] == end) break; }
    out[i] = 0;
    return i;
}
static bool dos_xlat_service(struct dosvm *v, uint8_t ah)
{
    uint8_t al = (uint8_t)cur.tf.eax;
    uint16_t cx = (uint16_t)cur.tf.ecx;
    uint32_t dsdx = ((cur.ds & 0xFFFFu) << 4) + (uint16_t)cur.tf.edx;
    dos_last_ds = (uint16_t)cur.ds;
    switch (ah) {
    case 0x34: cur.es = T21_DOS_DATA; vm_low(&cur.tf.ebx, 0x0321); return true;
    case 0x52: cur.es = T21_DOS_DATA; vm_low(&cur.tf.ebx, 0x0026); return true;
    case 0x5D:
        if (al != 0x06) return false;
        cur.ds = T21_DOS_DATA; vm_low(&cur.tf.esi, 0x0320); vm_low(&cur.tf.ecx, 0x0E7E); vm_low(&cur.tf.edx, 0x001A);
        return true;
    case 0x51: vm_low(&cur.tf.ebx, dos_psp); return true;
    case 0x50: dos_psp = (uint16_t)cur.tf.ebx; return true;
    case 0x09: {
        char s[4096];
        unsigned at = 0;
        for (;;) {
            unsigned n = dos_string(v, dsdx + at, s, sizeof(s), '$');
            CHECK(dos_out_len + n <= sizeof(dos_out));
            memcpy(dos_out + dos_out_len, s, n); dos_out_len += n; at += n;
            uint8_t c; CHECK(!dosvm_read(v, dsdx + at, &c, 1));
            if (c == '$') break;
        }
        cur.tf.eax = (cur.tf.eax & ~0xFFu) | '$';
        return true;
    }
    case 0x3D: dos_string(v, dsdx, dos_path, sizeof(dos_path), 0); dos_file_pos = 0; vm_low(&cur.tf.eax, 5); return true;
    case 0x3F: {
        uint32_t n = dos_file_size - dos_file_pos < cx ? dos_file_size - dos_file_pos : cx;
        for (uint32_t i = 0; i < n; i++) { uint8_t b = t21_byte(dos_file_pos + i); CHECK(!dosvm_write(v, dsdx + i, &b, 1)); }
        dos_file_pos += n; vm_low(&cur.tf.eax, (uint16_t)n);
        return true;
    }
    case 0x40:
        CHECK(dos_out_len + cx <= sizeof(dos_out) && !dosvm_read(v, dsdx, dos_out + dos_out_len, cx));
        dos_out_len += cx; vm_low(&cur.tf.eax, cx);
        return true;
    case 0x1A: dos_dta_seg = (uint16_t)cur.ds; dos_dta_off = (uint16_t)cur.tf.edx; return true;
    case 0x2F: cur.es = dos_dta_seg; vm_low(&cur.tf.ebx, dos_dta_off); return true;
    case 0x4E: {
        uint8_t find[43];
        dos_string(v, dsdx, dos_path, sizeof(dos_path), 0);
        memset(find, 0x11, 21); find[21] = 0x20; vm_w16(find + 22, 0x1234); vm_w16(find + 24, 0x5678);
        vm_w32(find + 26, 1000); memset(find + 30, 0, 13); memcpy(find + 30, "FILE.TXT", 8);
        CHECK(!dosvm_write(v, ((uint32_t)dos_dta_seg << 4) + dos_dta_off, find, sizeof(find)));
        vm_low(&cur.tf.eax, 0);
        return true;
    }
    case 0x4B: {
        uint8_t blk[14];
        uint32_t esbx = ((cur.es & 0xFFFFu) << 4) + (uint16_t)cur.tf.ebx;
        dos_string(v, dsdx, dos_path, sizeof(dos_path), 0);
        CHECK(!dosvm_read(v, esbx, blk, sizeof(blk)));
        CHECK(!dosvm_read(v, ((uint32_t)vm_u16(blk + 4) << 4) + vm_u16(blk + 2), dos_tail, sizeof(dos_tail)));
        vm_low(&cur.tf.eax, 0);
        return true;
    }
    default: return false;
    }
}

/* A protected-mode INT 21h; DOS served as many times as the host calls it. */
static unsigned pm_dos(struct dosvm *v)
{
    unsigned before = dos_calls;
    pm_int(v, 0x21);
    while (!in_pm() && cur.tf.cs == DOS_SEG && !cur.tf.eip) dos_roundtrip(v);
    CHECK(in_pm() && !v->dpmi.depth);
    return dos_calls - before;
}
/* bytes of fresh DPMI memory (above 1 MiB) behind one data selector */
static uint16_t t21_block(struct dosvm *v, uint32_t bytes, uint32_t *lin)
{
    cur.tf.ebx = bytes >> 16; cur.tf.ecx = bytes & 0xFFFFu; int31(v, 0x0501); CHECK(!cf());
    *lin = ((uint32_t)r16(cur.tf.ebx) << 16) | r16(cur.tf.ecx);
    cur.tf.ecx = 1; int31(v, 0x0000); CHECK(!cf());
    uint16_t sel = r16(cur.tf.eax);
    cur.tf.ebx = sel; cur.tf.ecx = *lin >> 16; cur.tf.edx = *lin & 0xFFFFu; int31(v, 0x0007); CHECK(!cf());
    cur.tf.ebx = sel; cur.tf.ecx = (bytes - 1) >> 16; cur.tf.edx = (bytes - 1) & 0xFFFFu; int31(v, 0x0008); CHECK(!cf());
    CHECK(*lin >= 0x100000u);
    return sel;
}
static struct dosvm *t21_start(unsigned bits, uint16_t *psp_sel)
{
    struct dosvm *v = dpmi_vm(true);
    v86_start(); enter(v, bits != 0); CHECK(in_pm() && !cf());
    *psp_sel = r16(cur.tf.es);
    dos_out_len = 0; dos_path[0] = 0; dos_dta_seg = PSP_SEG; dos_dta_off = 0x80;
    return v;
}
static void t21_end(struct dosvm *v)
{
    cur.tf.eax = 0x4C00; pm_int(v, 0x21); CHECK(!in_pm() && !v->dpmi.clients);
    dos_service(v);
    destroy(v, true); empty();
}

/* 34h, 52h, 5D06h: DOS's segment results come back as selectors whose base
 * is that segment; a 32-bit client's offset register is zero-extended. */
static void test_dpmi21_pointers(unsigned bits)
{
    uint16_t psp;
    struct dosvm *v = t21_start(bits, &psp);
    uint8_t indos = 0x5A;
    CHECK(!dosvm_write(v, (T21_DOS_DATA << 4) + 0x321, &indos, 1));
    cur.tf.eax = 0x3400; cur.tf.ebx = 0xDEAD0006u;
    CHECK(pm_dos(v) == 1);
    uint16_t es = r16(cur.tf.es);
    CHECK((es & 4) && seg_base(v, es) == T21_DOS_DATA << 4 && r16(cur.tf.ebx) == 0x0321);
    CHECK(bits ? cur.tf.ebx == 0x0321 : cur.tf.ebx >> 16 == 0xDEAD);
    uint32_t lin; uint8_t got = 0;
    CHECK(dpmi_ptr(v, es, dpmi_off(v, cur.tf.ebx), 1, true, &lin) && !dosvm_read(v, lin, &got, 1) && got == 0x5A);
    cur.tf.eax = 0x5200; cur.tf.es = psp; CHECK(pm_dos(v) == 1 && r16(cur.tf.es) == es && r16(cur.tf.ebx) == 0x0026);
    uint16_t ds = r16(cur.tf.ds);
    cur.tf.eax = 0x5D06; cur.tf.esi = 0xBEEF0000u;
    CHECK(pm_dos(v) == 1 && !cf());
    CHECK(r16(cur.tf.ds) == es && r16(cur.tf.esi) == 0x0320 && r16(cur.tf.ecx) == 0x0E7E && r16(cur.tf.edx) == 0x001A);
    CHECK(bits ? cur.tf.esi == 0x0320 : cur.tf.esi >> 16 == 0xBEEF);
    cur.tf.ds = ds;
    t21_end(v);
}

/* 51h/62h return the client's PSP selector (another PSP: a selector for
 * it); 50h gives DOS the segment a selector names, and refuses one that
 * names no DOS memory without calling DOS. */
static void test_dpmi21_psp(unsigned bits)
{
    uint16_t psp;
    struct dosvm *v = t21_start(bits, &psp);
    cur.tf.eax = 0x5100; cur.tf.ebx = 0xCAFE0000u;
    CHECK(pm_dos(v) == 1 && r16(cur.tf.ebx) == psp && cur.tf.ebx >> 16 == 0xCAFE);
    cur.tf.eax = 0x6200; CHECK(pm_dos(v) == 1 && r16(cur.tf.ebx) == psp);
    dos_psp = 0; cur.tf.eax = 0x5000; cur.tf.ebx = psp;
    CHECK(pm_dos(v) == 1 && dos_psp == PSP_SEG && r16(cur.tf.ebx) == psp);
    cur.tf.ebx = 0x2000; int31(v, 0x0002); CHECK(!cf());
    uint16_t other = r16(cur.tf.eax);
    cur.tf.eax = 0x5000; cur.tf.ebx = other; CHECK(pm_dos(v) == 1 && dos_psp == 0x2000);
    cur.tf.eax = 0x5100; CHECK(pm_dos(v) == 1 && r16(cur.tf.ebx) == other);
    uint32_t lin; uint16_t high = t21_block(v, 0x1000, &lin);
    unsigned calls = dos_calls, refused = dpmi_refused_logs;
    cur.tf.eax = 0x5000; cur.tf.ebx = high; pm_int(v, 0x21);
    CHECK(in_pm() && cf() && dos_calls == calls && dos_psp == 0x2000 && dpmi_refused_logs == refused + 1);
    CHECK(strstr(dpmi_refused_log, "ax=5000") != 0);
    cur.tf.eax = 0x5000; cur.tf.ebx = psp; CHECK(pm_dos(v) == 1 && dos_psp == PSP_SEG);
    t21_end(v);
}

/* 09h, 3Dh, 3Fh, 40h with buffers above 1 MiB go through the transfer
 * buffer in as many DOS calls as needed; a buffer below 1 MiB goes to DOS
 * by its segment. Pointer and count registers keep their values; 3Fh/40h
 * return the whole count in AX (EAX for a 32-bit client, section 8.2.4). */
static void test_dpmi21_buffers(unsigned bits)
{
    uint16_t psp;
    struct dosvm *v = t21_start(bits, &psp);
    uint16_t data = r16(cur.tf.ds);
    uint32_t lin; uint16_t high = t21_block(v, 0xC000, &lin);
    uint32_t hi = bits ? 0 : 0x77770000u;
    CHECK(!dosvm_write(v, lin, "Hello, Ciuki$", 13));
    cur.tf.ds = high; cur.tf.edx = hi; cur.tf.eax = 0x0900;
    CHECK(pm_dos(v) == 1 && dos_out_len == 12 && !memcmp(dos_out, "Hello, Ciuki", 12) && (uint8_t)cur.tf.eax == '$');
    CHECK(cur.tf.edx == hi && r16(cur.tf.ds) == high && dos_last_ds != high);
    char text[5001];
    for (unsigned i = 0; i < 5000; i++) text[i] = (char)('a' + i % 26);
    text[5000] = '$';
    CHECK(!dosvm_write(v, lin + 0x100, text, sizeof(text)));
    dos_out_len = 0; cur.tf.edx = hi | 0x100; cur.tf.eax = 0x0900;
    CHECK(pm_dos(v) >= 3 && dos_out_len == 5000 && !memcmp(dos_out, text, 5000));
    CHECK(!dosvm_write(v, lin + 0x2000, "C:\\JAZZ\\BLOCKS.000", 19));
    cur.tf.edx = hi | 0x2000; cur.tf.eax = 0x3D00;
    CHECK(pm_dos(v) == 1 && !cf() && r16(cur.tf.eax) == 5 && !strcmp(dos_path, "C:\\JAZZ\\BLOCKS.000") && cur.tf.edx == (hi | 0x2000));
    /* 20000 bytes into memory above 1 MiB */
    dos_file_pos = 0; dos_file_size = 30000;
    uint32_t count = bits ? 20000 : 0xABCD0000u | 20000;
    cur.tf.ebx = 5; cur.tf.ecx = count; cur.tf.edx = hi | 0x3000; cur.tf.eax = 0x3F00;
    CHECK(pm_dos(v) >= 2 && !cf() && r16(cur.tf.eax) == 20000 && (!bits || cur.tf.eax == 20000));
    CHECK(cur.tf.ecx == count && cur.tf.edx == (hi | 0x3000) && r16(cur.tf.ds) == high && dos_file_pos == 20000);
    for (uint32_t i = 0; i < 20000; i++) { uint8_t b; CHECK(!dosvm_read(v, lin + 0x3000 + i, &b, 1) && b == t21_byte(i)); }
    /* end of file: the short read ends the transfer (the count is cut at
     * the segment limit first: 0x9000 + 20000 lies past 0xBFFF) */
    dos_file_pos = 29000; cur.tf.ecx = count; cur.tf.edx = hi | 0x9000; cur.tf.eax = 0x3F00;
    CHECK(pm_dos(v) == 1 && !cf() && r16(cur.tf.eax) == 1000);
    for (uint32_t i = 0; i < 1000; i++) { uint8_t b; CHECK(!dosvm_read(v, lin + 0x9000 + i, &b, 1) && b == t21_byte(29000 + i)); }
    /* a conventional buffer: DOS reads into it directly, one call */
    dos_file_pos = 0; cur.tf.ds = data; cur.tf.edx = 0x400; cur.tf.ecx = 3000; cur.tf.eax = 0x3F00;
    CHECK(pm_dos(v) == 1 && !cf() && r16(cur.tf.eax) == 3000 && dos_last_ds == ((DATA_SEG << 4) + 0x400) >> 4);
    for (uint32_t i = 0; i < 3000; i++) { uint8_t b; CHECK(!dosvm_read(v, (DATA_SEG << 4) + 0x400 + i, &b, 1) && b == t21_byte(i)); }
    /* 10000 bytes written from memory above 1 MiB */
    dos_out_len = 0; cur.tf.ds = high; cur.tf.edx = hi | 0x3000; cur.tf.ecx = bits ? 10000 : 0x55550000u | 10000; cur.tf.eax = 0x4000;
    CHECK(pm_dos(v) >= 1 && !cf() && r16(cur.tf.eax) == 10000 && dos_out_len == 10000);
    for (uint32_t i = 0; i < 10000; i++) CHECK((uint8_t)dos_out[i] == t21_byte(i));
    cur.tf.ds = data;
    t21_end(v);
}

/* Section 7: the DTA starts as PSP:80h, so 2Fh names it with the PSP
 * selector; 1Ah sets a protected-mode DTA, which 2Fh returns, and find
 * results reach it also above 1 MiB. */
static void test_dpmi21_dta(unsigned bits)
{
    uint16_t psp;
    struct dosvm *v = t21_start(bits, &psp);
    uint16_t data = r16(cur.tf.ds);
    cur.tf.eax = 0x2F00; cur.tf.ebx = 0x12340000u;
    CHECK(pm_dos(v) == 1 && r16(cur.tf.es) == psp && r16(cur.tf.ebx) == 0x80 && (!bits || cur.tf.ebx == 0x80));
    uint32_t lin; uint16_t high = t21_block(v, 0x4000, &lin);
    cur.tf.ds = high; cur.tf.edx = 0x200; cur.tf.eax = 0x1A00;
    CHECK(pm_dos(v) == 1 && dos_dta_seg == T21_TLB_SEG && r16(cur.tf.ds) == high);
    cur.tf.eax = 0x2F00; cur.tf.es = data;
    CHECK(pm_dos(v) == 0 && r16(cur.tf.es) == high && dpmi_off(v, cur.tf.ebx) == 0x200);
    CHECK(!dosvm_write(v, lin + 0x1000, "*.TXT", 6));
    cur.tf.edx = 0x1000; cur.tf.ecx = 0x20; cur.tf.eax = 0x4E00;
    CHECK(pm_dos(v) == 1 && !cf() && !strcmp(dos_path, "*.TXT"));
    uint8_t find[43]; CHECK(!dosvm_read(v, lin + 0x200, find, sizeof(find)));
    CHECK(find[0] == 0x11 && find[21] == 0x20 && vm_u32(find + 26) == 1000 && !memcmp(find + 30, "FILE.TXT", 9));
    /* a DTA below 1 MiB is DOS's DTA itself */
    cur.tf.ds = data; cur.tf.edx = 0x500; cur.tf.eax = 0x1A00;
    CHECK(pm_dos(v) == 1 && dos_dta_seg == ((DATA_SEG << 4) + 0x500) >> 4 && dos_dta_off == 0);
    cur.tf.eax = 0x2F00; CHECK(pm_dos(v) == 0 && r16(cur.tf.es) == data && dpmi_off(v, cur.tf.ebx) == 0x500);
    t21_end(v);
}

/* Section 8.2.1: 25h/35h set and get the protected-mode vector; the
 * real-mode IVT keeps its entry. */
static void test_dpmi21_vectors(unsigned bits)
{
    uint16_t psp;
    struct dosvm *v = t21_start(bits, &psp);
    struct dpmi *d = &v->dpmi;
    uint16_t code = r16(cur.tf.cs), data = r16(cur.tf.ds), ivt[2];
    cur.tf.eax = 0x2566; cur.tf.ds = code; cur.tf.edx = 0x500;
    CHECK(pm_dos(v) == 0 && d->vec[0x66].sel == code && d->vec[0x66].off == 0x500);
    CHECK(!dosvm_read(v, 0x66 * 4, ivt, 4) && ivt[1] == IRET_SEG && !ivt[0]);
    cur.tf.ds = data; cur.tf.eax = 0x3566; cur.tf.ebx = 0x99990000u;
    CHECK(pm_dos(v) == 0 && r16(cur.tf.es) == code && dpmi_off(v, cur.tf.ebx) == 0x500 && (bits || cur.tf.ebx >> 16 == 0x9999));
    t21_end(v);
}

/* Section 8.2.7: 48h-4Ah allocate client memory with selectors; -1 asks for
 * the largest block (CF, AX=8). A 16-bit client's block above 64 KiB is
 * tiled, the first selector covering it all. */
static void test_dpmi21_memory(unsigned bits)
{
    uint16_t psp;
    struct dosvm *v = t21_start(bits, &psp);
    uint32_t pool = v->info.pool_used;
    unsigned calls = dos_calls;
    cur.tf.eax = 0x4800; cur.tf.ebx = 0x100;
    CHECK(pm_dos(v) == 0 && !cf());
    uint16_t m = r16(cur.tf.eax);
    struct dpmi_seg s;
    CHECK((m & 4) && dpmi_seg(v, m, &s) && s.base >= 0x100000u && s.limit == 0xFFF && s.writable);
    CHECK(!dosvm_write(v, s.base + 0xFF0, "block", 5));
    cur.tf.es = m; cur.tf.ebx = 0x2000; cur.tf.eax = 0x4A00;
    CHECK(pm_dos(v) == 0 && !cf() && dpmi_seg(v, m, &s) && s.limit == 0x1FFFF);
    char back[5]; CHECK(!dosvm_read(v, s.base + 0xFF0, back, 5) && !memcmp(back, "block", 5));
    if (!bits) { struct dpmi_seg t; CHECK(dpmi_seg(v, (uint16_t)(m + 8), &t) && t.base == s.base + 0x10000 && t.limit == 0xFFFF); }
    cur.tf.ebx = bits ? 0xFFFFFFFFu : 0xFFFF; cur.tf.eax = 0x4800;
    CHECK(pm_dos(v) == 0 && cf() && r16(cur.tf.eax) == 8 && r16(cur.tf.ebx));
    cur.tf.es = m; cur.tf.eax = 0x4900;
    CHECK(pm_dos(v) == 0 && !cf() && !r16(cur.tf.es) && !dpmi_seg(v, m, &s) && v->info.pool_used == pool);
    CHECK(dos_calls == calls);
    t21_end(v);
}

/* Section 8.1: FCB I/O and other unsupported calls fail without DOS;
 * 4Bh/00h copies the command tail and gives DOS a real-mode block. */
static void test_dpmi21_refused_exec(unsigned bits)
{
    uint16_t psp;
    struct dosvm *v = t21_start(bits, &psp);
    uint16_t data = r16(cur.tf.ds);
    unsigned calls = dos_calls, refused = dpmi_refused_logs;
    cur.tf.eax = 0x0F00; cur.tf.edx = 0x600; pm_int(v, 0x21);
    CHECK(in_pm() && cf() && (uint8_t)cur.tf.eax == 0xFF && dos_calls == calls && dpmi_refused_logs == refused + 1);
    CHECK(strstr(dpmi_refused_log, "ax=0f00") && strstr(dpmi_refused_log, "why=fcb_unsupported"));
    cur.tf.eax = 0x4B03; pm_int(v, 0x21); CHECK(in_pm() && cf() && r16(cur.tf.eax) == 1 && dos_calls == calls);
    cur.tf.eax = 0x7305; pm_int(v, 0x21); CHECK(in_pm() && cf() && r16(cur.tf.eax) == 0x7300 && dos_calls == calls);
    /* EXEC: path, block and command tail in the client's data segment */
    uint8_t blk[24] = {0};
    static const char tail[] = "\x05 /NOS\r";
    CHECK(!dosvm_write(v, (DATA_SEG << 4) + 0x800, "C:\\JAZZ\\RTM.000", 16));
    CHECK(!dosvm_write(v, (DATA_SEG << 4) + 0x780, tail, sizeof(tail)));
    if (bits) { vm_w32(blk, 0x780); vm_w16(blk + 4, data); }
    else { vm_w16(blk + 2, 0x780); vm_w16(blk + 4, data); }
    CHECK(!dosvm_write(v, (DATA_SEG << 4) + 0x700, blk, sizeof(blk)));
    memset(dos_tail, 0, sizeof(dos_tail));
    cur.tf.eax = 0x4B00; cur.tf.es = data; cur.tf.ebx = 0x700; cur.tf.edx = 0x800;
    CHECK(pm_dos(v) == 1 && !cf() && !strcmp(dos_path, "C:\\JAZZ\\RTM.000") && !memcmp(dos_tail, tail, sizeof(tail) - 1));
    CHECK(dpmi_off(v, cur.tf.ebx) == 0x700 && dpmi_off(v, cur.tf.edx) == 0x800 && r16(cur.tf.es) == data);
    t21_end(v);
}

static void test_dpmi21(const char *only)
{
    static const struct { const char *name; void (*run)(unsigned); } family[] = {
        {"pointers", test_dpmi21_pointers}, {"psp", test_dpmi21_psp}, {"buffers", test_dpmi21_buffers},
        {"dta", test_dpmi21_dta}, {"vectors", test_dpmi21_vectors}, {"memory", test_dpmi21_memory},
        {"refused", test_dpmi21_refused_exec},
    };
    /* CIUKI_VM_DPMI21=all, a family name, or name:16 / name:32 for one client width */
    const char *colon = only ? strchr(only, ':') : 0;
    size_t named = colon ? (size_t)(colon - only) : only ? strlen(only) : 0;
    for (unsigned i = 0; i < sizeof(family) / sizeof(family[0]); i++) {
        if (named && strncmp(only, "all", named) && (strlen(family[i].name) != named || strncmp(only, family[i].name, named)))
            continue;
        for (unsigned bits = 0; bits < 2; bits++) {
            if (colon && atoi(colon + 1) != (bits ? 32 : 16)) continue;
            family[i].run(bits);
            printf("fx-dpmi21 %s %u-bit client PASS\n", family[i].name, bits ? 32 : 16);
        }
    }
}
