/* Exact shared span traversal; instantiated as scalar and packed workers.
 * SPDX-License-Identifier: MIT */
static SW_TARGET void SW_TRIANGLE_FN(struct sw_state *s,
                                     const struct sw_vertex *a,
                                     const struct sw_vertex *b,
                                     const struct sw_vertex *c) {
  int64_t area = edge(a, b, c->x, c->y);
  if (!area || !s->width || !s->height)
    return;
  if (area < 0) {
    const struct sw_vertex *t = b;
    b = c;
    c = t;
    area = -area;
  }
  int x0 = clamp((a->x < b->x ? (a->x < c->x ? a->x : c->x)
                              : (b->x < c->x ? b->x : c->x)) >>
                     4,
                 0, (int)s->width - 1);
  int y0 = clamp((a->y < b->y ? (a->y < c->y ? a->y : c->y)
                              : (b->y < c->y ? b->y : c->y)) >>
                     4,
                 0, (int)s->height - 1);
  int x1 = clamp((a->x > b->x ? (a->x > c->x ? a->x : c->x)
                              : (b->x > c->x ? b->x : c->x)) >>
                     4,
                 0, (int)s->width - 1);
  int y1 = clamp((a->y > b->y ? (a->y > c->y ? a->y : c->y)
                              : (b->y > c->y ? b->y : c->y)) >>
                     4,
                 0, (int)s->height - 1);
  if (s->scissor) {
    if (x0 < s->box[0])
      x0 = s->box[0];
    if (y0 < s->box[1])
      y0 = s->box[1];
    if (x1 >= s->box[0] + s->box[2])
      x1 = s->box[0] + s->box[2] - 1;
    if (y1 >= s->box[1] + s->box[3])
      y1 = s->box[1] + s->box[3] - 1;
  }
  if (x0 > x1 || y0 > y1)
    return;
  SW_COUNT(SW_TRIANGLE, 1);
  int textured[2], fixed_lod[2] = {-1, -1};
#ifdef SW_PACKED
  unsigned base[2] = {0};
#endif
  struct gradient gradients[2][2] = {0};
  for (int t = 0; t < 2; t++) {
    textured[t] = s->unit[t].enabled && complete(s->unit[t].texture);
    if (!textured[t])
      continue;
    for (int k = 0; k < 2; k++) {
      gradients[t][0].u[k] = gradient(a->uv[t][k], b->uv[t][k], c->uv[t][k],
                                      a->y, b->y, c->y, area);
      gradients[t][1].u[k] = -gradient(a->uv[t][k], b->uv[t][k], c->uv[t][k],
                                       a->x, b->x, c->x, area);
    }
    gradients[t][0].q =
        gradient(a->qw[t], b->qw[t], c->qw[t], a->y, b->y, c->y, area);
    gradients[t][1].q =
        -gradient(a->qw[t], b->qw[t], c->qw[t], a->x, b->x, c->x, area);
    const struct sw_texture *tex = s->unit[t].texture;
#ifdef SW_PACKED
    base[t] = sw_base_format(tex->image[0].internal);
#endif
    if (tex->min == tex->mag)
      fixed_lod[t] = 0;
    else if (a->qw[t] == b->qw[t] && a->qw[t] == c->qw[t])
      fixed_lod[t] = mip_lod(tex, gradients[t], a->uv[t], a->qw[t]);
  }
  int64_t row[3] = {edge(b, c, x0 * 16 + 8, y0 * 16 + 8),
                    edge(c, a, x0 * 16 + 8, y0 * 16 + 8),
                    edge(a, b, x0 * 16 + 8, y0 * 16 + 8)};
  int64_t dx[3] = {-(c->y - b->y) * 16, -(a->y - c->y) * 16,
                   -(b->y - a->y) * 16};
  int64_t dy[3] = {(c->x - b->x) * 16, (a->x - c->x) * 16, (b->x - a->x) * 16};
  int bias[3] = {!top(b, c), !top(c, a), !top(a, b)};
  struct plane planes[12] = {0};
  int values[3][12];
  const struct sw_vertex *vertices[3] = {a, b, c};
  int varying[12], varying_count = 0;
#ifdef SW_PACKED
  int stepping[12], stepping_count = 0;
#endif
  for (int j = 0; j < 3; j++) {
    const struct sw_vertex *v = vertices[j];
    values[j][0] = v->z;
    for (int k = 0; k < 4; k++)
      values[j][1 + k] = v->color[k];
    values[j][5] = s->fog ? v->fog : 0;
    for (int t = 0; t < 2; t++) {
      values[j][6 + t * 3] = textured[t] ? v->uv[t][0] : 0;
      values[j][7 + t * 3] = textured[t] ? v->uv[t][1] : 0;
      values[j][8 + t * 3] = textured[t] ? v->qw[t] : 0;
    }
  }
  for (int k = 0; k < 12; k++) {
    struct plane *p = &planes[k];
    if (values[0][k] == values[1][k] && values[0][k] == values[2][k]) {
      p->value = values[0][k];
      continue;
    }
    varying[varying_count++] = k;
    for (int j = 0; j < 3; j++) {
      p->row += row[j] * values[j][k];
      p->dx += dx[j] * values[j][k];
      p->dy += dy[j] * values[j][k];
    }
    p->step = p->dx / area;
    p->step_rem = p->dx % area;
    if (p->step_rem < 0) {
      p->step--;
      p->step_rem += area;
    }
#ifdef SW_PACKED
    if (p->dx)
      stepping[stepping_count++] = k;
#endif
  }
  int early_depth = s->depth_test && !(s->stencil && s->stencil_test);
#ifdef SW_PACKED
  int flat_color = 1;
  for (int k = 1; k <= 4; k++)
    if (planes[k].dx || planes[k].dy)
      flat_color = 0;
  px64 constant_color = px_load((unsigned)planes[4].value << 24 |
                                (unsigned)planes[1].value << 16 |
                                (unsigned)planes[2].value << 8 |
                                (unsigned)planes[3].value);
  int commit_mode = -1, depth_format = 0;
  if (!s->alpha_test && !s->color_disabled && !s->rgb565 && !s->color2 &&
      s->color_mask == ~0u)
    commit_mode = !s->blend                    ? 0
                  : s->sfactor == GL_ONE       ? 3
                  : s->sfactor == GL_DST_COLOR ? 2
                                               : 1;
  if (s->depth_test && s->depth_write)
    depth_format = s->depth24 ? 24 : 16;
#endif
  /* Reuse only for an identical denominator. Horizontal spans commonly have
   * constant Q, including the two lightmap units; no approximation is made. */
  unsigned reciprocal_q[2] = {0, 0};
  uint64_t reciprocal[2] = {0, 0};
  for (int y = y0; y <= y1; y++) {
    int first = 0, last = x1 - x0;
    /* Intersect the three half-open edge inequalities to visit the span only.
     */
    for (int j = 0; j < 3; j++) {
      int64_t e = row[j] - bias[j];
      if (dx[j] > 0 && e < 0) {
        int64_t lo = (-e + dx[j] - 1) / dx[j];
        if (lo > first)
          first = lo > last ? last + 1 : (int)lo;
      } else if (dx[j] < 0) {
        if (e < 0) {
          last = -1;
          break;
        }
        int64_t hi = e / -dx[j];
        if (hi < last)
          last = (int)hi;
      } else if (!dx[j] && e < 0) {
        last = -1;
        break;
      }
    }
    if (first <= last) {
#ifdef SW_PACKED
      int span_lod[2] = {fixed_lod[0], fixed_lod[1]};
      int checked_lod[2] = {fixed_lod[0] >= 0, fixed_lod[1] >= 0};
      struct px_filter filters[2];
      for (int t = 0; t < 2; t++)
        if (textured[t] && fixed_lod[t] >= 0)
          filters[t] = px_select(s->unit[t].texture, fixed_lod[t]);
#else
      int row_lod[2] = {fixed_lod[0], fixed_lod[1]};
      int row_checked[2] = {0, 0};
#endif
      SW_COUNT(SW_SPAN, 1);
      SW_COUNT(SW_ATTRIBUTE_SETUP, varying_count);
      for (int j = 0; j < varying_count; j++)
        plane_start(&planes[varying[j]], first, area);
      for (int x = x0 + first; x <= x0 + last; x++) {
        SW_COUNT(SW_COVERED, 1);
        int z = plane_value(&planes[0]);
        unsigned at = (s->height - 1 - (unsigned)y) * s->width + (unsigned)x;
#ifdef SW_PACKED
        int depth_z =
            early_depth ? clamp(z + s->offset, 0, s->depth24 ? 16777215 : 65535)
                        : 0;
#endif
        if (early_depth &&
            !compare(s->depth_func,
#ifdef SW_PACKED
                     depth_z,
#else
                     clamp(z + s->offset, 0, s->depth24 ? 16777215 : 65535),
#endif
                     s->depth24 ? (int)s->depth24[at] : s->depth[at])) {
          SW_COUNT(SW_EARLY_REJECT, 1);
          goto next_pixel;
        }
        SW_COUNT(SW_SHADED, 1);
#ifdef SW_PACKED
        SW_COUNT(SW_PACKED_PIXEL, 1);
        px64 col = flat_color ? constant_color
                             : px_load((unsigned)plane_value(&planes[4]) << 24 |
                           (unsigned)plane_value(&planes[1]) << 16 |
                           (unsigned)plane_value(&planes[2]) << 8 |
                           (unsigned)plane_value(&planes[3]));
#else
        int primary[4], col[4];
        for (int k = 0; k < 4; k++)
          primary[k] = col[k] = plane_value(&planes[1 + k]);
#endif
        for (int t = 0; t < 2; t++)
          if (textured[t]) {
            const struct sw_texture *tex = s->unit[t].texture;
            int q = plane_value(&planes[8 + t * 3]), uv[2], projected[2],
                pixel[4];
#ifdef SW_PACKED
            (void)pixel;
#else
            /* Delay the certificate until a fragment survives early depth.
             * Occluded rows do no extra texture/LOD work. The current planes
             * and last covered pixel bound every remaining shaded fragment. */
            if (row_lod[t] < 0 && !row_checked[t]) {
              row_checked[t] = 1;
              if (x0 + last - x >= 7 && !planes[8 + t * 3].dx) {
                int start[2], end[2];
                for (int k = 0; k < 2; k++) {
                  const struct plane *p = &planes[6 + t * 3 + k];
                  start[k] = plane_value(p);
                  end[k] = p->dx ? (int)((p->row + p->dx * last) / area) : start[k];
                }
                row_lod[t] = span_lod(tex, gradients[t], start, end, q);
              }
            }
#endif
            unsigned den = q < 0 ? (unsigned)-q : (unsigned)q;
            if (den >= 4096 && den != 1048576 && den != reciprocal_q[t]) {
              reciprocal_q[t] = den;
              if (den == reciprocal_q[1 - t])
                reciprocal[t] = reciprocal[1 - t];
              else {
                SW_COUNT(SW_PERSPECTIVE_DIV, 1);
                reciprocal[t] = reciprocal48(den);
              }
            }
            for (int k = 0; k < 2; k++) {
              uv[k] = plane_value(&planes[6 + t * 3 + k]);
              projected[k] = coordinate(project(uv[k], q, reciprocal[t]),
                                        k ? tex->wrap_t : tex->wrap_s);
            }
#ifdef SW_PACKED
            if (!checked_lod[t]) {
              checked_lod[t] = 1;
              span_lod[t] =
                  packed_lod(tex, gradients[t], &planes[6 + t * 3], last, area);
              if (span_lod[t] >= 0)
                filters[t] = px_select(tex, span_lod[t]);
            }
            int lod = span_lod[t] >= 0 ? span_lod[t]
                                       : mip_lod(tex, gradients[t], uv, q);
            px64 pixel_color =
                span_lod[t] >= 0
                    ? px_sample_selected(tex, &filters[t], projected[0],
                                         projected[1])
                    : px_sample(tex, projected[0], projected[1], lod);
            col = px_environment_base(&s->unit[t], base[t], pixel_color, col);
#else
            int lod = row_lod[t] >= 0 ? row_lod[t]
                                        : mip_lod(tex, gradients[t], uv, q);
            sample(tex, projected[0], projected[1], lod, pixel);
            if (sw_base_format(tex->image[0].internal) == GL_ALPHA)
              pixel[0] = pixel[1] = pixel[2] = 255;
            environment(&s->unit[t], pixel, primary, col);
#endif
          }
        if (s->fog) {
          int f = clamp(plane_value(&planes[5]), 0, 255), fog[4];
#ifdef SW_PACKED
          (void)fog;
          px64 n = px_add16(
              px_mullo(col, px_weight(f)),
              px_mullo(px_load((unsigned)s->fog_color), px_weight(255 - f)));
          n = px_add16(n, px_weight(128));
          n = px_shr16(px_add16(n, px_shr16(n, 8)), 8);
          col = px_or(px_and(n, px_pair(0x0000ffff, -1)),
                      px_and(col, px_pair((int)0xffff0000u, 0)));
#else
          unpack((unsigned)s->fog_color, fog);
          for (int k = 0; k < 3; k++)
            col[k] = (col[k] * f + fog[k] * (255 - f) + 127) / 255;
#endif
        }
#ifdef SW_PACKED
        if (commit_mode >= 0)
          px_commit(s, at, depth_z, col, depth_format, commit_mode);
        else
          px_fragment(s, at, z, col);
#else
        sw_fragment(s, x, y, z, col);
#endif
      next_pixel:
#ifdef SW_PACKED
        SW_COUNT(SW_ATTRIBUTE_STEP, stepping_count);
        for (int j = 0; j < stepping_count; j++)
          plane_step(&planes[stepping[j]], area);
#else
        SW_COUNT(SW_ATTRIBUTE_STEP, varying_count);
        for (int j = 0; j < varying_count; j++)
          plane_step(&planes[varying[j]], area);
#endif
      }
    }
    for (int j = 0; j < varying_count; j++)
      planes[varying[j]].row += planes[varying[j]].dy;
    for (int j = 0; j < 3; j++)
      row[j] += dy[j];
  }
#ifdef SW_PACKED
  px_empty();
#endif
}
