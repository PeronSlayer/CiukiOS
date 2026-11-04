/* Four channels in MMX words. PSHUFW is SSE1, not SSE2.
 * Called only inside the integer-only packed triangle worker. That worker
 * executes EMMS before returning to the x87 transform caller.
 * SPDX-License-Identifier: MIT */
#define PX __attribute__((target("mmx,sse,no-sse2"), always_inline)) inline
/* Clang 23 implements its legacy MMX intrinsics with SSE2. Explicit MMX
 * constraints retain the actual Pentium III instruction set on both targets.
 * Keep computed operands in registers: "ym" otherwise spills each use.
 * Constants may use memory; forcing some constant masks into "y" triggers
 * a Clang 23 MMX instruction-selection failure in sanitizer/i686 builds. */
typedef uint64_t px64;
#define PX_BINARY(name, instruction)                                           \
  static PX px64 name(px64 a, px64 b) {                                        \
    if (__builtin_constant_p(b))                                               \
      __asm__(instruction " %1, %0" : "+y"(a) : "ym"(b));                    \
    else                                                                       \
      __asm__(instruction " %1, %0" : "+y"(a) : "y"(b));                     \
    return a;                                                                  \
  }
PX_BINARY(px_add16, "paddw")
PX_BINARY(px_add32, "paddd")
PX_BINARY(px_sub16, "psubw")
PX_BINARY(px_mullo, "pmullw")
PX_BINARY(px_mulhi, "pmulhuw")
PX_BINARY(px_madd, "pmaddwd")
PX_BINARY(px_unpack8, "punpcklbw")
PX_BINARY(px_unpacklo16, "punpcklwd")
PX_BINARY(px_unpackhi16, "punpckhwd")
PX_BINARY(px_pack32, "packssdw")
PX_BINARY(px_pack16, "packuswb")
PX_BINARY(px_sat8, "paddusb")
PX_BINARY(px_and, "pand")
PX_BINARY(px_or, "por")
PX_BINARY(px_xor, "pxor")
#undef PX_BINARY
#define PX_SHIFT(name, instruction)                                            \
  static PX px64 name(px64 a, int n) {                                         \
    __asm__(instruction " %1, %0" : "+y"(a) : "i"(n));                         \
    return a;                                                                  \
  }
PX_SHIFT(px_shr16, "psrlw")
PX_SHIFT(px_shr32, "psrld")
PX_SHIFT(px_shr64, "psrlq")
#undef PX_SHIFT
static PX px64 px_words(int n) {
  return (uint64_t)(unsigned short)n * 0x0001000100010001ULL;
}
static PX px64 px_dwords(int n) {
  return (uint64_t)(unsigned)n * 0x0000000100000001ULL;
}
static PX px64 px_pair(int hi, int lo) {
  return (uint64_t)(unsigned)hi << 32 | (unsigned)lo;
}
static PX void px_empty(void) {
  __asm__ volatile("emms" ::
                       : "mm0", "mm1", "mm2", "mm3", "mm4", "mm5", "mm6",
                         "mm7");
}
static int packed_state(const struct sw_state *s) {
  if (s->stencil && s->stencil_test)
    return 0;
  if (s->blend &&
      !((s->sfactor == GL_ONE && s->dfactor == GL_ONE) ||
        (s->sfactor == GL_SRC_ALPHA && s->dfactor == GL_ONE_MINUS_SRC_ALPHA) ||
        (s->sfactor == GL_DST_COLOR && s->dfactor == GL_ZERO)))
    return 0;
  for (unsigned t = 0; t < 2; t++)
    if (s->unit[t].enabled && complete(s->unit[t].texture)) {
      const struct sw_unit *u = &s->unit[t];
      const struct sw_texture *tex = u->texture;
      unsigned base = sw_base_format(tex->image[0].internal);
      if ((base != GL_RGB && base != GL_RGBA) ||
          (u->mode != GL_MODULATE && u->mode != GL_REPLACE &&
           u->mode != GL_ADD) ||
          tex->wrap_s == GL_CLAMP || tex->wrap_t == GL_CLAMP)
        return 0;
    }
  return 1;
}
/* Constant horizontal Q makes each determinant affine in the monotone
 * truncated UV plane. Bound its absolute value on the complete segment.
 * Maxima of the individual minima/maxima enclose the footprint. Only reuse
 * an identical LOD decision at both bounds; uncertainty keeps per-pixel LOD.
 * No shifted overflow, gradient rescaling or small-Q approximation. */
static int packed_lod(const struct sw_texture *t, const struct gradient g[2],
                      const struct plane p[3], int end, int64_t area) {
  SW_COUNT(SW_LOD_BOUND, 1);
  if (p[2].dx)
    return -1;
  int q = plane_value(&p[2]);
  if (!q)
    return 11 * 256;
  uint64_t low = 0, high = 0, den = (uint64_t)((int64_t)q * q);
  for (int k = 0; k < (t->target == GL_TEXTURE_1D ? 1 : 2); k++) {
    struct plane last = p[k];
    if (last.dx || last.dy)
      plane_start(&last, end, area);
    int u0 = plane_value(&p[k]), u1 = plane_value(&last);
    unsigned size = k ? t->image[0].h : t->image[0].w;
    unsigned shift = 12 + (size > 1 ? 31u - (unsigned)__builtin_clz(size) : 0);
    for (int axis = 0; axis < 2; axis++) {
      int64_t du = g[axis].u[k], dq = g[axis].q;
      if (du > (1LL << 30) || du < -(1LL << 30) || dq > (1LL << 30) ||
          dq < -(1LL << 30))
        return -1;
      int64_t d0 = du * q - (int64_t)u0 * dq, d1 = du * q - (int64_t)u1 * dq;
      uint64_t a = d0 < 0 ? (uint64_t)-d0 : (uint64_t)d0;
      uint64_t b = d1 < 0 ? (uint64_t)-d1 : (uint64_t)d1;
      uint64_t hi = a > b ? a : b, lo = a < b ? a : b;
      if ((d0 < 0) != (d1 < 0))
        lo = 0;
      if (hi > (UINT64_MAX >> shift))
        return -1;
      hi <<= shift;
      lo <<= shift;
      if (hi > high)
        high = hi;
      if (lo > low)
        low = lo;
    }
  }
  int lo = footprint_lod(t, low, den, 0), hi = footprint_lod(t, high, den, 0);
  return lo == hi ? lo : -1;
}
static PX px64 px_load(unsigned p) {
  return px_unpack8((uint64_t)(uint32_t)((int)p), 0);
}
static PX px64 px_weight(int n) { return px_words((short)n); }
static PX px64 px_alpha(px64 col) {
  px64 out;
  __asm__("pshufw $255, %1, %0" : "=y"(out) : "y"(col));
  return out;
}
static PX px64 px_sign16(void) {
  px64 out;
  __asm__("pcmpeqw %0, %0; psllw $15, %0" : "=y"(out));
  return out;
}
static PX px64 px_mul(px64 a, px64 b) {
  /* Exact round(a*b/255), with a,b in [0,255]. Maximum 65407. */
  px64 n = px_add16(px_mullo(a, b), px_weight(128));
  return px_shr16(px_add16(n, px_shr16(n, 8)), 8);
}
static PX px64 px_mix(px64 a, px64 b, int f) {
  px64 n = px_add16(px_mullo(a, px_weight(256 - f)), px_mullo(b, px_weight(f)));
  return px_shr16(px_add16(n, px_weight(128)), 8);
}
static PX px64 px_sample_level(const struct sw_texture *t, int level, int u,
                               int v, int linear) {
  const struct sw_image *m = &t->image[level];
  int64_t sx = (int64_t)u * m->w, sy = (int64_t)v * m->h;
  if (!linear) {
    SW_COUNT(SW_TEXEL, 1);
    return px_load(texel(t, m, (int)(sx >> 16), (int)(sy >> 16)));
  }
  sx -= 32768;
  sy -= 32768;
  int x = (int)(sx >> 16), y = (int)(sy >> 16);
  int fx = (int)(sx & 65535) >> 8, fy = (int)(sy & 65535) >> 8;
  unsigned x0 = wrap(x, (int)m->w, t->wrap_s),
           x1 = wrap(x + 1, (int)m->w, t->wrap_s);
  unsigned y0 = wrap(y, (int)m->h, t->wrap_t) * m->w;
  unsigned y1 = wrap(y + 1, (int)m->h, t->wrap_t) * m->w;
  SW_COUNT(SW_TEXEL, 4);
  px64 a = px_load(m->pixels[y0 + x0]), b = px_load(m->pixels[y0 + x1]);
  px64 c = px_load(m->pixels[y1 + x0]), d = px_load(m->pixels[y1 + x1]);
  px64 upper =
      px_add16(px_mullo(a, px_weight(256 - fx)), px_mullo(b, px_weight(fx)));
  px64 lower =
      px_add16(px_mullo(c, px_weight(256 - fx)), px_mullo(d, px_weight(fx)));
  /* Horizontal sums are unsigned [0,65280]. Bias into signed words for
   * PMADDWD, then restore 32768*256 and the single final rounding bias. */
  px64 sign = px_sign16();
  upper = px_xor(upper, sign);
  lower = px_xor(lower, sign);
  px64 weights = px_dwords(fy << 16 | (256 - fy));
  px64 lo = px_madd(px_unpacklo16(upper, lower), weights);
  px64 hi = px_madd(px_unpackhi16(upper, lower), weights);
  lo = px_shr32(px_add32(lo, px_dwords(32768 * 257)), 16);
  hi = px_shr32(px_add32(hi, px_dwords(32768 * 257)), 16);
  return px_pack32(lo, hi);
}
struct px_filter {
  int level, next, linear, fraction;
};
static struct px_filter px_select(const struct sw_texture *t, int lod) {
  struct px_filter p = {0};
  int crossover = t->mag == GL_LINEAR && (t->min == GL_NEAREST_MIPMAP_NEAREST ||
                                          t->min == GL_NEAREST_MIPMAP_LINEAR)
                      ? 128
                      : 0;
  if (lod <= crossover) {
    p.linear = t->mag == GL_LINEAR;
    return p;
  }
  p.linear = t->min == GL_LINEAR || t->min == GL_LINEAR_MIPMAP_NEAREST ||
             t->min == GL_LINEAR_MIPMAP_LINEAR;
  if (t->min == GL_NEAREST || t->min == GL_LINEAR)
    return p;
  unsigned size = t->image[0].w > t->image[0].h ? t->image[0].w : t->image[0].h;
  int last = clamp(31 - (int)__builtin_clz(size), 0, SW_LEVELS - 1);
  if (t->min == GL_NEAREST_MIPMAP_LINEAR || t->min == GL_LINEAR_MIPMAP_LINEAR) {
    p.level = clamp(lod >> 8, 0, last);
    p.next = p.level < last ? p.level + 1 : p.level;
    p.fraction = lod > 0 ? lod & 255 : 0;
  } else {
    p.level = p.next = clamp((lod + 128) >> 8, 0, last);
  }
  return p;
}
static PX px64 px_sample_selected(const struct sw_texture *t,
                                  const struct px_filter *p, int u, int v) {
  if (t->target == GL_TEXTURE_1D)
    v = 0;
  px64 a = px_sample_level(t, p->level, u, v, p->linear);
  if (p->fraction && p->level != p->next)
    a = px_mix(a, px_sample_level(t, p->next, u, v, p->linear), p->fraction);
  return a;
}
static PX px64 px_sample(const struct sw_texture *t, int u, int v, int lod) {
  struct px_filter p = px_select(t, lod);
  return px_sample_selected(t, &p, u, v);
}
static PX px64 px_environment_base(const struct sw_unit *u, unsigned base,
                                   px64 tex, px64 col) {
  SW_COUNT(SW_STAGE, 1);
  px64 result;
  if (u->mode == GL_REPLACE)
    result = tex;
  else if (u->mode == GL_MODULATE)
    result = px_mul(col, tex);
  else {
    result = px_load((
        unsigned)(uint32_t)(px_sat8(px_pack16(col, col), px_pack16(tex, tex))));
    /* GL_ADD still modulates alpha. */
    result = px_or(px_and(result, px_pair(0x0000ffff, -1)),
                   px_and(px_mul(col, tex), px_pair((int)0xffff0000u, 0)));
  }
  if (base == GL_RGB)
    result = px_or(px_and(result, px_pair(0x0000ffff, -1)),
                   px_and(col, px_pair((int)0xffff0000u, 0)));
  return result;
}
static PX px64 px_environment(const struct sw_unit *u, px64 tex, px64 col) {
  return px_environment_base(u, sw_base_format(u->texture->image[0].internal),
                             tex, col);
}
static PX px64 px_blend(px64 col, px64 dst, int mode) {
  if (mode == 3)
    return px_load(
        (unsigned)(uint32_t)px_sat8(px_pack16(col, col), px_pack16(dst, dst)));
  if (mode == 2)
    return px_mul(col, dst);
  px64 alpha = px_alpha(col);
  px64 n = px_add16(px_mullo(col, alpha),
                    px_mullo(dst, px_sub16(px_weight(255), alpha)));
  n = px_add16(n, px_weight(128));
  return px_shr16(px_add16(n, px_shr16(n, 8)), 8);
}
static PX void px_commit(struct sw_state *s, unsigned at, int depth_z, px64 col,
                         int depth_format, int blend_mode) {
  SW_COUNT(SW_FRAGMENT, 1);
  SW_COUNT(SW_WRITE, 1);
  if (depth_format == 16)
    s->depth[at] = (uint16_t)depth_z;
  else if (depth_format == 24)
    s->depth24[at] = (unsigned)depth_z;
  if (blend_mode)
    col = px_blend(col, px_load(s->color[at]), blend_mode);
  s->color[at] = (uint32_t)px_pack16(col, col);
}
static PX void px_fragment(struct sw_state *s, unsigned at, int z, px64 col) {
  SW_COUNT(SW_FRAGMENT, 1);
  int alpha = (uint32_t)(px_shr64(col, 48));
  if (s->alpha_test && !compare(s->alpha_func, alpha, s->alpha_ref))
    return;
  SW_COUNT(SW_WRITE, 1);
  if (s->depth_test && s->depth_write) {
    z = clamp(z + s->offset, 0, s->depth24 ? 16777215 : 65535);
    if (s->depth24)
      s->depth24[at] = (unsigned)z;
    else
      s->depth[at] = (uint16_t)z;
  }
  if (s->color_disabled)
    return;
  uint32_t *buffers[2] = {s->color, s->color2};
  for (unsigned i = 0; i < (s->color2 ? 2u : 1u); i++) {
    unsigned old = buffers[i][at];
    px64 out = col;
    if (s->blend) {
      out = px_blend(col, px_load(old),
                     s->sfactor == GL_ONE         ? 3
                     : s->sfactor == GL_DST_COLOR ? 2
                                                  : 1);
    }
    unsigned p = (unsigned)(uint32_t)(px_pack16(out, out));
    buffers[i][at] =
        sw_color_format(s, (old & ~s->color_mask) | (p & s->color_mask));
  }
}
#undef PX
