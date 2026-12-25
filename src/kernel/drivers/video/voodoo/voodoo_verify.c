/* SPDX-License-Identifier: GPL-2.0-only
 * fx-voodoo12: Voodoo Graphics / Voodoo2 stream verifier (voodoo_verify.h).
 * Register numbers: glide3x/cvg/incsrc/cvgregs.h, sst1/incsrc/sst.h. Bit
 * fields and packets: cvg/incsrc/cvgdefs.h (SSTCP_*, fbzMode, lfbMode,
 * SSTG_*). Blit form: cvg/glide3/src/gglide.c:684-777 (grBufferClear). */
#include "voodoo_verify.h"
#include "voodoo_regs.h"

#define EINVAL_ 22
enum { K_REFUSE, K_DATA, K_DRAW, K_SWAP, K_BLIT };

static unsigned reg_class(enum voodoo_chip chip, uint32_t i, uint32_t value)
{
    bool cvg = chip == VOODOO_CVG;
    if (i <= 0x01u || i == VR_RESERVEDA || i == VR_RESERVEDB) return K_REFUSE;
    if (i == VR_TRIANGLECMD || i == VR_FTRIANGLECMD || i == VR_FASTFILLCMD) return K_DRAW;
    if (i == VR_SWAPBUFFERCMD) return K_SWAP;
    if (i == VR_CHROMARANGE) return cvg ? K_DATA : K_REFUSE;
    if (i < VR_STATS) return K_DATA;                                  /* vertices .. c1, nopCMD */
    if (i < VR_FOGTABLE) return K_REFUSE;                             /* statistics, read only */
    if (i < VR_CMDFIFOBASE) return K_DATA;                            /* fogTable */
    if (i < VR_SSETUPMODE) return K_REFUSE;                           /* cmdFifo*, init, video, DAC, CLUT, retrace */
    if (!cvg && i < VR_TEXTUREMODE) return K_REFUSE;                  /* no setup unit or blitter on SST-1 */
    if (i < VR_SDRAWTRICMD) return K_DATA;                            /* sSetupMode .. sTow1 */
    if (i == VR_SDRAWTRICMD || i == VR_SBEGINTRICMD) return K_DRAW;
    if (i < VR_BLTSRCBASE) return K_REFUSE;
    if (i == VR_RESERVEDF || i == VR_RESERVEDG || i == VR_BLTDATA) return K_REFUSE;  /* no host blits */
    if ((i == VR_BLTDSTXY || i == VR_BLTSIZE) && (value & SSTG_GO)) return K_REFUSE;  /* launch only by bltCommand */
    if (i == VR_BLTCOMMAND) return K_BLIT;
    if (i < VR_TEXTUREMODE) return K_DATA;
    if (i == VR_TREXINIT0 || i == VR_TREXINIT1) return K_REFUSE;
    if (i <= VR_NCCTABLE1 + 11u) return K_DATA;
    if (i == VR_TCHROMAKEY || i == VR_TCHROMARANGE) return cvg ? K_DATA : K_REFUSE;
    return K_REFUSE;
}

static int refuse(struct voodoo_verifier *v, const char *why) { v->why = why; return -EINVAL_; }

/* fbzMode/clip state of the FBI shadow at a drawing command. */
static int check_draw(struct voodoo_verifier *v)
{
    const uint32_t *f = v->next[0];
    uint32_t fbz = f[VR_FBZMODE], lr = f[VR_CLIPLEFTRIGHT], bt = f[VR_CLIPBOTTOMTOP];
    uint32_t mask = v->l.chip == VOODOO_CVG ? 0xfffu : 0x3ffu;
    if (!(fbz & VD_ENRECTCLIP)) return refuse(v, "clip_disabled");
    if (((fbz & VD_DRAWBUFFER) >> VD_DRAWBUFFER_SHIFT) > 1u) return refuse(v, "draw_buffer");
    if ((fbz & VD_ZAWRMASK) && !v->l.naux) return refuse(v, "aux_absent");
    if ((lr & ~((mask << 16) | mask)) || (bt & ~((mask << 16) | mask))) return refuse(v, "clip_bits");
    uint32_t left = (lr >> 16) & mask, right = lr & mask, low = (bt >> 16) & mask, high = bt & mask;
    if (left > right || right > v->l.width || low > high || high > v->l.height) return refuse(v, "clip_range");
    return 0;
}
/* Glide's SGRAM page fill: bltCommand = SSTG_FRECTFILL | SSTG_GO, x 0, page
 * rows [row, row + rows) inside the colour/aux buffers. */
static int check_blit(struct voodoo_verifier *v, uint32_t command)
{
    const uint32_t *f = v->next[0];
    if (command != (SSTG_FRECTFILL | SSTG_GO)) return refuse(v, "blit_kind");
    uint32_t xy = f[VR_BLTDSTXY], size = f[VR_BLTSIZE];
    uint32_t row = (xy >> 16) & 0xfffu, rows = ((size >> 16) & 0xfffu) + 1u;
    uint32_t pages = (v->l.ncol + v->l.naux) * v->l.mem_offset;
    if ((xy & 0xffffu) || (xy >> 28) || (size & 0xfffu) > 511u || (size & 0xf000f000u)) return refuse(v, "blit_shape");
    if (row >= pages || rows > pages - row) return refuse(v, "blit_range");
    return 0;
}
static unsigned write_reg(struct voodoo_verifier *v, uint32_t chip, uint32_t i, uint32_t value)
{
    if (i > 0xffu) { v->why = "register"; return K_REFUSE; }
    unsigned k = reg_class(v->l.chip, i, value);
    if (k == K_REFUSE) { v->why = "register"; return k; }
    /* chip field (cvgdefs.h SST_CHIP, fxglide.h FifoChipField): 0 and 0xf
     * reach every unit, 1 FBI, 2 TMU0, 4 TMU1, 8 TMU2. A unit that is not
     * fitted ignores its writes, as Glide's one-TMU paths expect (the h5
     * port records the same for Banshee, fx-tdfxold); only the shadows of
     * FBI, TMU0 and TMU1 are kept. */
    uint32_t units = (chip == 0u || chip == 0xfu) ? 7u : chip & 7u;
    for (unsigned u = 0; u < 3; u++) if (units & (1u << u)) v->next[u][i] = value;
    if (k == K_DRAW) {
        if (check_draw(v)) return K_REFUSE;
        if (i == VR_FASTFILLCMD) v->pending.fills++; else v->pending.draws++;
    } else if (k == K_BLIT) {
        if (check_blit(v, value)) return K_REFUSE;
        v->pending.blits++;
    } else if (k == K_SWAP) v->pending.swaps++;
    return k;
}
/* fbzMode enable alpha planes (cvgdefs.h/sst.h SST_ENALPHABUFFER, bit 18):
 * the aux buffer holds alpha, which raw 1555/8888 LFB stores write. */
#define VD_ENALPHAPLANES_ (1u << 18)
/* An LFB store of `bytes` at LFB offset `at` (bytes) under the shadow lfbMode.
 * fx-voodoo12 round 3 (every lock type): a store reaches the aux buffer
 * when its format carries depth (12-15) or, with alpha planes on, alpha
 * (1555, 8888); through the pixel pipeline (lfbMode ENPIXPIPE) it is drawn
 * like a triangle's pixel into fbzMode's draw buffer and, with ZAWRMASK,
 * the aux buffer. Without an aux buffer (naux 0) such a store would land in
 * the pages after the colour buffers (memory/command FIFO): refused, as
 * check_draw refuses the same state for triangles. The pixel address is
 * inside the visible buffer after the protected fbiInit3 origin is applied.
 * Original CVG SLI uses height, so logical y=0 can reach the next physical
 * row and logical y=height can reach row zero with origin reversal. */
static int check_lfb(struct voodoo_verifier *v, uint32_t at, uint32_t bytes)
{
    uint32_t mode = v->next[0][VR_LFBMODE], format = mode & VD_LFB_FORMAT, fbz = v->next[0][VR_FBZMODE];
    uint32_t wbuf = (mode >> VD_LFB_WRITEBUF_SHIFT) & 3u;
    bool wide = format == 4u || format == 5u || (format >= 12u && format <= 14u);
    bool pipe = (mode & VD_LFB_ENPIXPIPE) != 0;
    bool aux = format >= 12u || (!pipe && (fbz & VD_ENALPHAPLANES_) && (format == 2u || format == 5u)) ||
               (pipe && (fbz & VD_ZAWRMASK));
    if ((format > 5u && format < 12u) || format == 3u) return refuse(v, "lfb_format");
    if (wbuf > 1u) return refuse(v, "lfb_buffer");
    if (pipe && ((fbz & VD_DRAWBUFFER) >> VD_DRAWBUFFER_SHIFT) > 1u) return refuse(v, "draw_buffer");
    if (aux && !v->l.naux) return refuse(v, "aux_absent");
    if (((at & 3u) && bytes == 4u) || (at & 1u)) return refuse(v, "lfb_align");
    uint32_t x = wide ? (at >> 2) & 0x3ffu : (at >> 1) & 0x3ffu, y = wide ? (at >> 12) & 0x3ffu : (at >> 11) & 0x3ffu;
    uint32_t pixels = wide ? 1u : bytes / 2u;
    if (wide && (at & 3u)) return refuse(v, "lfb_align");
    if (at >= (wide ? 0x400000u : 0x200000u)) return refuse(v, "lfb_range");
    bool flip = pipe ? (fbz & (1u << 17)) != 0 : (mode & VD_LFB_YORIGIN) != 0;
    uint32_t physical_y = flip ? (v->l.yorigin-y) & 1023u : y;
    uint32_t peer_y = flip ? (v->l.peer_yorigin-y) & 1023u : y;
    if ((physical_y >= v->l.height && (!v->l.sli || !(physical_y & 1u))) ||
        (v->l.sli && peer_y >= v->l.height && (peer_y & 1u)) || x + pixels > v->l.width)
        return refuse(v, "lfb_range");
    v->pending.lfb_words++;
    return 0;
}
static int check_tex(struct voodoo_verifier *v, uint32_t at)
{
    /* fx-voodoo12 round 2: Glide sst1's packer-bug workaround
     * (sst1/glide3/src/fxglide.h PACKER_WORKAROUND, disst.c:124-126) stores
     * 0 to texture space with TMU select 3, LOD 1, between writes to
     * different chips; no TMU decodes select 3 (at most three are fitted),
     * so the store only separates the PCI writes, as upstream intends. */
    if ((at >> 21) == 3u) return 0;
    if ((at >> 21) >= v->l.tmus) return refuse(v, "tex_unit");   /* TMU select, cvg info.c sense() */
    v->pending.texture_words++;
    return 0;
}

static void begin(struct voodoo_verifier *v)
{
    for (unsigned u = 0; u < 3; u++) for (unsigned i = 0; i < 256; i++) v->next[u][i] = v->cur[u][i];
    v->pending = (struct voodoo_vstats){0};
    v->replay_words = 0;
    v->why = 0;
}
int voodoo_verify_records(struct voodoo_verifier *v, const uint32_t *w, uint32_t n)
{
    if (!v || !w || !n || (n & 1u) || n > VOODOO_MAX_WORDS) return -EINVAL_;
    begin(v);
    for (uint32_t k = 0; k < n; k += 2) {
        uint32_t h = w[k], value = w[k + 1], at = h & 0xffffffu;
        bool half = (h & VOODOO_REC_16BIT) != 0;
        if (h & ~(0xffffffu | VOODOO_REC_16BIT)) return refuse(v, "record_header");
        if (at < 0x200000u) {                        /* register space (no alt map, no byte swap) */
            if (half || (at & 3u) || (at & 0x1fc000u) || v->l.chip == VOODOO_CVG) return refuse(v, "register_address");
            if (write_reg(v, (at >> VD_CHIP_SHIFT) & 0xfu, (at >> 2) & 0xffu, value) == K_REFUSE) return -EINVAL_;
        } else if (at >= VD_LFB_ADDR && at < VD_TEX_ADDR) {
            if (check_lfb(v, at - VD_LFB_ADDR, half ? 2u : 4u)) return -EINVAL_;
        } else if (at >= VD_TEX_ADDR) {
            if (half || (at & 3u) || check_tex(v, at - VD_TEX_ADDR)) return refuse(v, "texture_address");
        } else return refuse(v, "address");
    }
    return 0;
}

static uint32_t pkt3_vertex_words(uint32_t h)           /* sSetupMode parameter order */
{
    uint32_t mask = VD_PKT3_PMASK(h), n = 2;                 /* x, y */
    if (h & VD_PKT3_PACKED) n += (mask & 3u) ? 1u : 0u;
    else n += ((mask & 1u) ? 3u : 0u) + ((mask & 2u) ? 1u : 0u);
    n += ((mask >> 2) & 1u) + ((mask >> 3) & 1u) + ((mask >> 4) & 1u) + ((mask >> 5) & 1u) * 2u +
         ((mask >> 6) & 1u) + ((mask >> 7) & 1u) * 2u;
    return n;
}
static uint32_t popcount(uint32_t x) { uint32_t n = 0; for (; x; x &= x - 1u) n++; return n; }
uint32_t voodoo_packet_words(const uint32_t *p, uint32_t avail)
{
    if (!avail) return 0;
    uint32_t h = p[0], n;
    switch (VD_PKT(h)) {
    case 0: n = 1; break;
    case 1: n = 1u + VD_PKT1_NWORDS(h); if (n == 1u) return 0; break;
    case 3: if (!VD_PKT3_NVERTEX(h)) return 0; n = 1u + VD_PKT3_NVERTEX(h) * pkt3_vertex_words(h); break;
    case 4: n = 1u + popcount(VD_PKT4_MASK(h)); if (n == 1u) return 0; break;
    case 5: if (avail < 2u) return 0; n = 2u + VD_PKT5_NWORDS(h); if (n == 2u) return 0; break;
    default: return 0;                                        /* 2 (unused by Glide cvg), 6, 7 */
    }
    return n <= avail ? n : 0;
}
int voodoo_verify_packets(struct voodoo_verifier *v, const uint32_t *w, uint32_t count)
{
    if (!v || !w || !count || count > VOODOO_MAX_WORDS || v->l.chip != VOODOO_CVG) return -EINVAL_;
    begin(v);
    for (uint32_t at = 0; at < count;) {
        uint32_t h = w[at], n = voodoo_packet_words(w + at, count - at);
        if (!n) return refuse(v, "packet_size");
        switch (VD_PKT(h)) {
        case 0:
            if (VD_PKT0_FUNC(h) == VD_PKT0_NOP && !(h >> 6)) break;
            if (VD_PKT0_FUNC(h) == VD_PKT0_JMP_LOCAL && at + 1u == count && VD_PKT0_ADDR(h) == v->l.fifo_start >> 2) {
                v->pending.jumps++;               /* Glide's wrap: consumed, the kernel ring wraps itself */
                v->replay_words = at;
                goto done;
            }
            return refuse(v, "packet0");
        case 1: {
            uint32_t reg = VD_PKT_REG(h), chip = VD_PKT_CHIP(h), words = VD_PKT1_NWORDS(h);
            for (uint32_t i = 0; i < words; i++)
                if (write_reg(v, chip, reg + ((h & VD_PKT1_INC) ? i : 0u), w[at + 1u + i]) == K_REFUSE) return -EINVAL_;
            break;
        }
        case 3:
            if (VD_PKT3_CMD(h) > 2u || (VD_PKT3_PMASK(h) & 0xf00u) || (h >> 29)) return refuse(v, "packet3");
            if (check_draw(v)) return -EINVAL_;
            v->pending.draws++;
            break;
        case 4: {
            uint32_t reg = VD_PKT_REG(h), chip = VD_PKT_CHIP(h), mask = VD_PKT4_MASK(h), k = at + 1u;
            if (h >> 29) return refuse(v, "packet4");
            for (uint32_t bit = 0; bit < 14u; bit++)
                if ((mask & (1u << bit)) && write_reg(v, chip, reg + bit, w[k++]) == K_REFUSE) return -EINVAL_;
            break;
        }
        case 5: {
            uint32_t space = VD_PKT5_SPACE(h), words = VD_PKT5_NWORDS(h), base = w[at + 1u];
            if (base & ~VD_PKT5_BASE) return refuse(v, "packet5_base");
            if (space == VD_PKT5_3DLFB) {
                for (uint32_t i = 0; i < words; i++)
                    if (check_lfb(v, base + 4u * i, 4u)) return -EINVAL_;
            } else if (space == VD_PKT5_TEXPORT) {
                if ((base & 3u) || ((base + 4u * words - 4u) >> 21) != (base >> 21)) return refuse(v, "packet5_tex");
                if (check_tex(v, base)) return -EINVAL_;
                v->pending.texture_words += words - 1u;
            } else return refuse(v, "packet5_space");
            break;
        }
        default:
            return refuse(v, "packet");
        }
        at += n;
    }
    v->replay_words = count;
done:
    return 0;
}
void voodoo_verify_commit(struct voodoo_verifier *v)
{
    for (unsigned u = 0; u < 3; u++) for (unsigned i = 0; i < 256; i++) v->cur[u][i] = v->next[u][i];
    v->stats.submissions++;
    v->stats.draws += v->pending.draws;
    v->stats.fills += v->pending.fills;
    v->stats.blits += v->pending.blits;
    v->stats.swaps += v->pending.swaps;
    v->stats.lfb_words += v->pending.lfb_words;
    v->stats.texture_words += v->pending.texture_words;
    v->stats.jumps += v->pending.jumps;
}
void voodoo_verify_init(struct voodoo_verifier *v, const struct voodoo_layout *l)
{
    unsigned char *p = (unsigned char *)v;
    for (unsigned long i = 0; i < sizeof(*v); i++) p[i] = 0;
    v->l = *l;
}
void voodoo_layout_of(const struct voodoo_board *b, struct voodoo_layout *l)
{
    *l = (struct voodoo_layout){.chip = b->chip, .width = b->mode ? b->mode->width : 0u,
        .height = b->mode ? b->mode->height : 0u, .ncol = b->ncol, .naux = b->naux,
        .mem_offset = b->mode ? b->mode->mem_offset : 0u, .tmus = b->tmus, .fifo_start = b->fifo_start,
        .yorigin = b->mode && b->mode->height ? b->mode->height-1u : 0u,
        .peer_yorigin = b->mode && b->mode->height ? b->mode->height-1u : 0u, .sli = b->sli_enabled};
}
