/* SPDX-License-Identifier: MIT
 * fx-browser2-js round 4: getComputedStyle() for the properties whose libcss accessors return structures (font-family,
 * cursor, content, quotes, counters, clip, border radii, shadows, transforms, filters, grid, aspect-ratio, object-fit)
 * and the helpers of the generated table (css_computed_gen.inc). Included by web.inc after web_px/web_colour.
 * CSSOM resolved values: https://drafts.csswg.org/cssom/#resolved-values; serialisations follow CSS Values 4 section 9
 * and the properties' own grammars (CSS Transforms 1, CSS Box Alignment, CSS Grid 1, Filter Effects 1, Backgrounds 3). */
#include <libcss/visual.h>
#include <libcss/grid.h>
#include <math.h>
#include <ctype.h>

struct cs_kw { unsigned value; const char *text; };

static void cs_keyword(char *out, size_t size, unsigned value, const struct cs_kw *table, unsigned count)
{
	unsigned i;
	for (i = 0; i < count; i++)
		if (table[i].value == value && table[i].text != NULL) {
			snprintf(out, size, "%s", table[i].text);
			return;
		}
	if (size) out[0] = 0;
}

static bool cs_is_current(unsigned value, const struct cs_kw *table, unsigned count)
{
	unsigned i;
	for (i = 0; i < count; i++)
		if (table[i].value == value && table[i].text != NULL && !strcmp(table[i].text, "current-color"))
			return true;
	return false;
}

/* a number as CSS serialises it: at most 6 significant digits, no trailing zeros */
static void cs_number(char *out, size_t size, double v)
{
	snprintf(out, size, "%.6g", v);
	if (!strcmp(out, "-0")) snprintf(out, size, "0");
}

/* a length or percentage; font-relative and viewport units resolve to px (css_unit_len2css_px) */
static void cs_length(char *out, size_t size, const css_computed_style *style, const css_unit_ctx *ctx,
		css_fixed length, css_unit unit)
{
	if (unit == CSS_UNIT_PCT) {
		char n[32];
		cs_number(n, sizeof(n), FIXTOFLT(length));
		snprintf(out, size, "%s%%", n);
	} else if (unit == CSS_UNIT_CALC) {
		web_px(out, size, FIXTOFLT(css_unit_calc_device_px(style, ctx, length, INTTOFIX(0))));
	} else if (unit == CSS_UNIT_DEG || unit == CSS_UNIT_RAD || unit == CSS_UNIT_GRAD) {
		char n[32];
		cs_number(n, sizeof(n), FIXTOFLT(length));
		snprintf(out, size, "%s%s", n, unit == CSS_UNIT_DEG ? "deg" : unit == CSS_UNIT_RAD ? "rad" : "grad");
	} else {
		web_px(out, size, FIXTOFLT(css_unit_len2css_px(style, ctx, length, unit)));
	}
}

static void cs_cat(char *out, size_t size, const char *text)
{
	size_t n = strlen(out);
	if (n < size) snprintf(out + n, size - n, "%s", text);
}

static void cs_string(char *out, size_t size, lwc_string *s)
{
	size_t n = strlen(out), i;
	if (n + 3 >= size) return;
	out[n++] = '"';
	for (i = 0; i < lwc_string_length(s) && n + 3 < size; i++) {
		char c = lwc_string_data(s)[i];
		if (c == '"' || c == '\\') out[n++] = '\\';
		out[n++] = c;
	}
	out[n++] = '"';
	out[n] = 0;
}

static void cs_ident_or_string(char *out, size_t size, lwc_string *s)
{
	size_t i;
	bool plain = lwc_string_length(s) > 0;
	for (i = 0; plain && i < lwc_string_length(s); i++) {
		unsigned char c = (unsigned char) lwc_string_data(s)[i];
		plain = isalnum(c) || c == '-' || c == '_' || c >= 0x80;
	}
	if (plain) {
		char tmp[160];
		snprintf(tmp, sizeof(tmp), "%.*s", (int) lwc_string_length(s), lwc_string_data(s));
		cs_cat(out, size, tmp);
	} else
		cs_string(out, size, s);
}

/* CSS Transforms 1 section 8: the 2D matrix of an operation list (translate percentages refer to the border box) */
struct cs_matrix { double a, b, c, d, e, f; };

static void cs_mul(struct cs_matrix *m, const struct cs_matrix *n)
{
	struct cs_matrix r;
	r.a = m->a * n->a + m->c * n->b;
	r.b = m->b * n->a + m->d * n->b;
	r.c = m->a * n->c + m->c * n->d;
	r.d = m->b * n->c + m->d * n->d;
	r.e = m->a * n->e + m->c * n->f + m->e;
	r.f = m->b * n->e + m->d * n->f + m->f;
	*m = r;
}

static double cs_lu(const css_computed_style *style, const css_unit_ctx *ctx, css_fixed v, css_unit u, double basis)
{
	if (u == CSS_UNIT_PCT) return basis * FIXTOFLT(v) / 100.0;
	return FIXTOFLT(css_unit_len2css_px(style, ctx, v, u));
}

static void cs_apply_ops(struct cs_matrix *m, const css_visual_transform *t, const css_computed_style *style,
		const css_unit_ctx *ctx, double bw, double bh)
{
	unsigned i;
	for (i = 0; i < t->count && i < CSS_VISUAL_TRANSFORMS_MAX; i++) {
		const css_visual_transform_op *o = &t->op[i];
		struct cs_matrix n = { 1, 0, 0, 1, 0, 0 };
		switch (o->type) {
		case CSS_VISUAL_TF_TRANSLATE:
			n.e = cs_lu(style, ctx, o->v[0], (css_unit) o->unit[0], bw);
			n.f = cs_lu(style, ctx, o->v[1], (css_unit) o->unit[1], bh);
			break;
		case CSS_VISUAL_TF_SCALE:
			n.a = FIXTOFLT(o->v[0]); n.d = FIXTOFLT(o->v[1]);
			break;
		case CSS_VISUAL_TF_ROTATE: {
			double r = FIXTOFLT(o->v[0]) * 3.14159265358979323846 / 180.0;
			n.a = cos(r); n.b = sin(r); n.c = -sin(r); n.d = cos(r);
			break;
		}
		case CSS_VISUAL_TF_SKEW:
			n.c = tan(FIXTOFLT(o->v[0]) * 3.14159265358979323846 / 180.0);
			n.b = tan(FIXTOFLT(o->v[1]) * 3.14159265358979323846 / 180.0);
			break;
		case CSS_VISUAL_TF_MATRIX:
			n.a = FIXTOFLT(o->v[0]); n.b = FIXTOFLT(o->v[1]); n.c = FIXTOFLT(o->v[2]);
			n.d = FIXTOFLT(o->v[3]); n.e = FIXTOFLT(o->v[4]); n.f = FIXTOFLT(o->v[5]);
			break;
		default:
			continue;
		}
		cs_mul(m, &n);
	}
}

static void cs_matrix_text(char *out, size_t size, const struct cs_matrix *m)
{
	char v[6][32];
	cs_number(v[0], 32, m->a); cs_number(v[1], 32, m->b); cs_number(v[2], 32, m->c);
	cs_number(v[3], 32, m->d); cs_number(v[4], 32, m->e); cs_number(v[5], 32, m->f);
	snprintf(out, size, "matrix(%s, %s, %s, %s, %s, %s)", v[0], v[1], v[2], v[3], v[4], v[5]); /* l10n-ignore: CSS serialisation */
}

static const char *cs_breadth(char *out, size_t size, const css_computed_style *style, const css_unit_ctx *ctx,
		const css_grid_breadth *b)
{
	switch (b->type) {
	case CSS_GRID_BREADTH_LENGTH: cs_length(out, size, style, ctx, b->value, (css_unit) b->unit); break;
	case CSS_GRID_BREADTH_FR: {
		char n[32];
		cs_number(n, sizeof(n), FIXTOFLT(b->value));
		snprintf(out, size, "%sfr", n);
		break;
	}
	case CSS_GRID_BREADTH_MIN_CONTENT: snprintf(out, size, "min-content"); break;
	case CSS_GRID_BREADTH_MAX_CONTENT: snprintf(out, size, "max-content"); break;
	case CSS_GRID_BREADTH_FIT_CONTENT: {
		char n[32];
		cs_length(n, sizeof(n), style, ctx, b->value, (css_unit) b->unit);
		snprintf(out, size, "fit-content(%s)", n);
		break;
	}
	default: snprintf(out, size, "auto"); break;
	}
	return out;
}

static void cs_track(char *out, size_t size, const css_computed_style *style, const css_unit_ctx *ctx,
		const css_grid_track *t)
{
	char lo[48], hi[48];
	cs_breadth(lo, sizeof(lo), style, ctx, &t->min);
	cs_breadth(hi, sizeof(hi), style, ctx, &t->max);
	/* CSS Grid 1 section 7.2.3: `<flex>` is minmax(auto, <flex>) and serialises as the flex alone */
	if (t->min.type == CSS_GRID_BREADTH_AUTO && t->max.type == CSS_GRID_BREADTH_FR)
		cs_cat(out, size, hi);
	else if (t->min.type == t->max.type && t->min.unit == t->max.unit && t->min.value == t->max.value)
		cs_cat(out, size, hi);
	else {
		cs_cat(out, size, "minmax(");
		cs_cat(out, size, lo);
		cs_cat(out, size, ", ");
		cs_cat(out, size, hi);
		cs_cat(out, size, ")");
	}
}

static void cs_tracklist(char *out, size_t size, const css_computed_style *style, const css_unit_ctx *ctx,
		const css_grid_tracklist *l)
{
	unsigned i;
	out[0] = 0;
	if (l == NULL || l->count == 0 || l->tracks == NULL) {
		cs_cat(out, size, "none");
		return;
	}
	for (i = 0; i < l->count; i++) {
		if (i) cs_cat(out, size, " ");
		if (l->auto_repeat != CSS_GRID_REPEAT_NONE && i == l->repeat_first) {
			unsigned j;
			cs_cat(out, size, l->auto_repeat == CSS_GRID_REPEAT_AUTO_FIT ? "repeat(auto-fit, " : "repeat(auto-fill, ");
			for (j = 0; j < l->repeat_count && i + j < l->count; j++) {
				if (j) cs_cat(out, size, " ");
				cs_track(out, size, style, ctx, &l->tracks[i + j]);
			}
			cs_cat(out, size, ")");
			i += l->repeat_count ? l->repeat_count - 1 : 0;
			continue;
		}
		cs_track(out, size, style, ctx, &l->tracks[i]);
	}
}

static void cs_corner(char *out, size_t size, const css_computed_style *style, const css_unit_ctx *ctx,
		const struct box *box, unsigned corner)
{
	const css_visual_radius *r = css_computed_border_radius(style, corner);
	char h[40], v[40];
	(void) box;
	if (r == NULL) { snprintf(out, size, "0px"); return; }
	cs_length(h, sizeof(h), style, ctx, r->h, (css_unit) r->hu);
	cs_length(v, sizeof(v), style, ctx, r->v, (css_unit) r->vu);
	if (!strcmp(h, v)) snprintf(out, size, "%s", h); else snprintf(out, size, "%s %s", h, v);
}

/* the properties with structured values; returns true when `name` is one of them */
static bool cs_special(const css_computed_style *style, const css_unit_ctx *ctx, const struct box *box, const char *name,
		char *out, size_t size)
{
	out[0] = 0;
	if (!strcmp(name, "font-family")) {
		lwc_string **names = NULL;
		uint8_t v = css_computed_font_family(style, &names);
		unsigned i;
		for (i = 0; names != NULL && names[i] != NULL; i++) {
			if (i) cs_cat(out, size, ", ");
			cs_ident_or_string(out, size, names[i]);
		}
		if (v != CSS_FONT_FAMILY_INHERIT) {
			static const char *const generic[] = { "", "serif", "sans-serif", "cursive", "fantasy", "monospace" };
			if (v < 6 && v != 0) {
				if (i) cs_cat(out, size, ", ");
				cs_cat(out, size, generic[v]);
			}
		}
		return true;
	}
	if (!strcmp(name, "cursor")) {
		lwc_string **urls = NULL;
		uint8_t v = css_computed_cursor(style, &urls);
		static const char *const k[] = { "", "auto", "crosshair", "default", "pointer", "move", "e-resize", "ne-resize",
			"nw-resize", "n-resize", "se-resize", "sw-resize", "s-resize", "w-resize", "text", "wait", "help", "progress" };
		unsigned i;
		for (i = 0; urls != NULL && urls[i] != NULL; i++) {
			cs_cat(out, size, "url(");
			cs_string(out, size, urls[i]);
			cs_cat(out, size, "), ");
		}
		cs_cat(out, size, v > 0 && v < sizeof(k) / sizeof(k[0]) ? k[v] : "auto");
		return true;
	}
	if (!strcmp(name, "content")) {
		const css_computed_content_item *c = NULL;
		uint8_t v = css_computed_content(style, &c);
		if (v == CSS_CONTENT_NONE) cs_cat(out, size, "none");
		else if (v == CSS_CONTENT_NORMAL || c == NULL) cs_cat(out, size, "normal");
		else for (; c->type != CSS_COMPUTED_CONTENT_NONE; c++) {
			if (out[0]) cs_cat(out, size, " ");
			switch (c->type) {
			case CSS_COMPUTED_CONTENT_STRING: cs_string(out, size, c->data.string); break;
			case CSS_COMPUTED_CONTENT_URI: cs_cat(out, size, "url("); cs_string(out, size, c->data.uri); cs_cat(out, size, ")"); break;
			case CSS_COMPUTED_CONTENT_ATTR: cs_cat(out, size, "attr("); cs_cat(out, size, lwc_string_data(c->data.attr)); cs_cat(out, size, ")"); break;
			case CSS_COMPUTED_CONTENT_COUNTER: cs_cat(out, size, "counter("); cs_cat(out, size, lwc_string_data(c->data.counter.name)); cs_cat(out, size, ")"); break;
			case CSS_COMPUTED_CONTENT_COUNTERS: cs_cat(out, size, "counters("); cs_cat(out, size, lwc_string_data(c->data.counters.name)); cs_cat(out, size, ")"); break;
			case CSS_COMPUTED_CONTENT_OPEN_QUOTE: cs_cat(out, size, "open-quote"); break;
			case CSS_COMPUTED_CONTENT_CLOSE_QUOTE: cs_cat(out, size, "close-quote"); break;
			case CSS_COMPUTED_CONTENT_NO_OPEN_QUOTE: cs_cat(out, size, "no-open-quote"); break;
			case CSS_COMPUTED_CONTENT_NO_CLOSE_QUOTE: cs_cat(out, size, "no-close-quote"); break;
			default: break;
			}
		}
		return true;
	}
	if (!strcmp(name, "quotes")) {
		lwc_string **q = NULL;
		(void) css_computed_quotes(style, &q);
		unsigned i;
		for (i = 0; q != NULL && q[i] != NULL; i++) {
			if (i) cs_cat(out, size, " ");
			cs_string(out, size, q[i]);
		}
		if (!out[0]) cs_cat(out, size, "none");
		return true;
	}
	if (!strcmp(name, "counter-increment") || !strcmp(name, "counter-reset")) {
		const css_computed_counter *c = NULL;
		if (name[8] == 'i') (void) css_computed_counter_increment(style, &c);
		else (void) css_computed_counter_reset(style, &c);
		for (; c != NULL && c->name != NULL; c++) {
			char n[32];
			if (out[0]) cs_cat(out, size, " ");
			cs_cat(out, size, lwc_string_data(c->name));
			cs_cat(out, size, " ");
			cs_number(n, sizeof(n), FIXTOINT(c->value));
			cs_cat(out, size, n);
		}
		if (!out[0]) cs_cat(out, size, "none");
		return true;
	}
	if (!strcmp(name, "clip")) {
		css_computed_clip_rect r;
		memset(&r, 0, sizeof(r));
		if (css_computed_clip(style, &r) != CSS_CLIP_RECT) { cs_cat(out, size, "auto"); return true; }
		cs_cat(out, size, "rect(");
		{
			static const char *const nm[4] = { "", "", "", "" };
			css_fixed v[4] = { r.top, r.right, r.bottom, r.left };
			css_unit u[4] = { r.tunit, r.runit, r.bunit, r.lunit };
			bool a[4] = { r.top_auto, r.right_auto, r.bottom_auto, r.left_auto };
			unsigned i;
			for (i = 0; i < 4; i++) {
				char t[40];
				if (i) cs_cat(out, size, ", ");
				if (a[i]) cs_cat(out, size, "auto");
				else { cs_length(t, sizeof(t), style, ctx, v[i], u[i]); cs_cat(out, size, t); }
				(void) nm;
			}
		}
		cs_cat(out, size, ")");
		return true;
	}
	if (!strcmp(name, "border-top-left-radius")) { cs_corner(out, size, style, ctx, box, CSS_VISUAL_CORNER_TL); return true; }
	if (!strcmp(name, "border-top-right-radius")) { cs_corner(out, size, style, ctx, box, CSS_VISUAL_CORNER_TR); return true; }
	if (!strcmp(name, "border-bottom-right-radius")) { cs_corner(out, size, style, ctx, box, CSS_VISUAL_CORNER_BR); return true; }
	if (!strcmp(name, "border-bottom-left-radius")) { cs_corner(out, size, style, ctx, box, CSS_VISUAL_CORNER_BL); return true; }
	if (!strcmp(name, "box-shadow")) {
		const css_visual_shadow_list *l = css_computed_box_shadow(style);
		unsigned i;
		if (l == NULL || l->count == 0) { cs_cat(out, size, "none"); return true; }
		for (i = 0; i < l->count && i < CSS_VISUAL_SHADOWS_MAX; i++) {
			const css_visual_shadow *s = &l->item[i];
			char t[48];
			css_color c = s->current ? 0 : s->colour;
			if (s->current) (void) css_computed_color(style, &c);
			if (i) cs_cat(out, size, ", ");
			web_colour(t, sizeof(t), c);
			cs_cat(out, size, t);
			cs_cat(out, size, " ");
			cs_length(t, sizeof(t), style, ctx, s->x, (css_unit) s->xu); cs_cat(out, size, t); cs_cat(out, size, " ");
			cs_length(t, sizeof(t), style, ctx, s->y, (css_unit) s->yu); cs_cat(out, size, t); cs_cat(out, size, " ");
			cs_length(t, sizeof(t), style, ctx, s->blur, (css_unit) s->bu); cs_cat(out, size, t); cs_cat(out, size, " ");
			cs_length(t, sizeof(t), style, ctx, s->spread, (css_unit) s->su); cs_cat(out, size, t);
			if (s->inset) cs_cat(out, size, " inset");
		}
		return true;
	}
	if (!strcmp(name, "transform") || !strcmp(name, "translate") || !strcmp(name, "rotate") || !strcmp(name, "scale")) {
		const css_visual_transform *t = !strcmp(name, "transform") ? css_computed_transform(style) :
				!strcmp(name, "translate") ? css_computed_translate(style) :
				!strcmp(name, "rotate") ? css_computed_rotate(style) : css_computed_scale(style);
		double bw = box != NULL ? box->width + box->padding[LEFT] + box->padding[RIGHT] +
				box->border[LEFT].width + box->border[RIGHT].width : 0;
		double bh = box != NULL ? box->height + box->padding[TOP] + box->padding[BOTTOM] +
				box->border[TOP].width + box->border[BOTTOM].width : 0;
		if (t == NULL || t->count == 0) { cs_cat(out, size, "none"); return true; }
		if (!strcmp(name, "transform")) {
			struct cs_matrix m = { 1, 0, 0, 1, 0, 0 };
			cs_apply_ops(&m, t, style, ctx, bw, bh);
			cs_matrix_text(out, size, &m);
		} else if (!strcmp(name, "translate")) {
			char x[40], y[40];
			cs_length(x, sizeof(x), style, ctx, t->op[0].v[0], (css_unit) t->op[0].unit[0]);
			cs_length(y, sizeof(y), style, ctx, t->op[0].v[1], (css_unit) t->op[0].unit[1]);
			snprintf(out, size, "%s %s", x, y);
		} else if (!strcmp(name, "rotate")) {
			char x[32];
			cs_number(x, sizeof(x), FIXTOFLT(t->op[0].v[0]));
			snprintf(out, size, "%sdeg", x);
		} else {
			char x[32], y[32];
			cs_number(x, sizeof(x), FIXTOFLT(t->op[0].v[0]));
			cs_number(y, sizeof(y), FIXTOFLT(t->op[0].v[1]));
			if (t->op[0].v[0] == t->op[0].v[1]) snprintf(out, size, "%s", x); else snprintf(out, size, "%s %s", x, y);
		}
		return true;
	}
	if (!strcmp(name, "transform-origin")) {
		const css_visual_origin *o = css_computed_transform_origin(style);
		double bw = box != NULL ? box->width + box->padding[LEFT] + box->padding[RIGHT] +
				box->border[LEFT].width + box->border[RIGHT].width : 0;
		double bh = box != NULL ? box->height + box->padding[TOP] + box->padding[BOTTOM] +
				box->border[TOP].width + box->border[BOTTOM].width : 0;
		char x[40], y[40];
		if (o == NULL) { cs_cat(out, size, "50% 50%"); return true; }
		web_px(x, sizeof(x), cs_lu(style, ctx, o->x, (css_unit) o->xu, bw));
		web_px(y, sizeof(y), cs_lu(style, ctx, o->y, (css_unit) o->yu, bh));
		snprintf(out, size, "%s %s", x, y);
		return true;
	}
	if (!strcmp(name, "filter")) {
		const css_visual_filter_list *l = css_computed_filter(style);
		static const char *const fn[] = { "", "grayscale", "sepia", "saturate", "contrast", "brightness", "invert",
			"opacity", "hue-rotate", "blur" };
		unsigned i;
		if (l == NULL || l->count == 0) { cs_cat(out, size, "none"); return true; }
		for (i = 0; i < l->count && i < CSS_VISUAL_FILTERS_MAX; i++) {
			char n[32], t[64];
			unsigned type = l->item[i].type;
			if (type < 1 || type > 9) continue;
			cs_number(n, sizeof(n), FIXTOFLT(l->item[i].amount));
			snprintf(t, sizeof(t), "%s%s(%s%s)", i ? " " : "", fn[type], n, type == 8 ? "deg" : type == 9 ? "px" : "");
			cs_cat(out, size, t);
		}
		return true;
	}
	if (!strcmp(name, "text-wrap")) {
		static const char *const k[] = { "wrap", "nowrap", "balance", "pretty", "stable" };
		uint8_t v = css_computed_text_wrap(style);
		cs_cat(out, size, v < 5 ? k[v] : "wrap");
		return true;
	}
	if (!strcmp(name, "grid-template-columns")) { cs_tracklist(out, size, style, ctx, css_computed_grid_template_columns(style)); return true; }
	if (!strcmp(name, "grid-template-rows")) { cs_tracklist(out, size, style, ctx, css_computed_grid_template_rows(style)); return true; }
	if (!strcmp(name, "grid-auto-columns")) {
		const css_grid_tracklist *l = css_computed_grid_auto_columns(style);
		cs_tracklist(out, size, style, ctx, l);
		if (!strcmp(out, "none")) snprintf(out, size, "auto");
		return true;
	}
	if (!strcmp(name, "grid-auto-rows")) {
		const css_grid_tracklist *l = css_computed_grid_auto_rows(style);
		cs_tracklist(out, size, style, ctx, l);
		if (!strcmp(out, "none")) snprintf(out, size, "auto");
		return true;
	}
	if (!strcmp(name, "grid-template-areas")) {
		const css_grid_areas *a = css_computed_grid_template_areas(style);
		if (a == NULL || a->rows == 0) cs_cat(out, size, "none");
		else cs_cat(out, size, "(areas)");
		return true;
	}
	if (!strcmp(name, "grid-auto-flow")) {
		uint8_t v = css_computed_grid_auto_flow(style);
		cs_cat(out, size, v & CSS_GRID_AUTO_FLOW_COLUMN ? "column" : "row");
		if (v & CSS_GRID_AUTO_FLOW_DENSE) cs_cat(out, size, " dense");
		return true;
	}
	if (!strcmp(name, "grid-column-start") || !strcmp(name, "grid-column-end") ||
			!strcmp(name, "grid-row-start") || !strcmp(name, "grid-row-end")) {
		int32_t value = 0;
		unsigned which = name[5] == 'c' ? (name[12] == 's' ? CSS_GRID_COLUMN_START : CSS_GRID_COLUMN_END) :
				(name[9] == 's' ? CSS_GRID_ROW_START : CSS_GRID_ROW_END);
		uint8_t type = css_computed_grid_placement(style, (uint8_t) which, &value);
		if (type == CSS_GRID_LINE_NUMBER) snprintf(out, size, "%d", (int) value);
		else if (type == CSS_GRID_LINE_SPAN) snprintf(out, size, "span %d", (int) value); /* l10n-ignore: CSS serialisation */
		else if (type == CSS_GRID_LINE_NAME) snprintf(out, size, "area");
		else snprintf(out, size, "auto");
		return true;
	}
	if (!strcmp(name, "justify-items") || !strcmp(name, "justify-self")) {
		static const char *const k[] = { "normal", "stretch", "start", "end", "center" };
		uint8_t v = name[8] == 'i' ? css_computed_justify_items(style) : css_computed_justify_self(style);
		cs_cat(out, size, v < 5 ? k[v] : "normal");
		return true;
	}
	if (!strcmp(name, "aspect-ratio")) {
		css_fixed r = 0;
		bool automatic = true;
		if (!css_computed_aspect_ratio(style, &r, &automatic) || (automatic && r <= 0)) { cs_cat(out, size, "auto"); return true; }
		{
			char n[32];
			snprintf(n, sizeof(n), "%.4g", (double) FIXTOFLT(r));	/* the ratio is a 22.10 fixed point */
			snprintf(out, size, "%s%s / 1", automatic ? "auto " : "", n);
		}
		return true;
	}
	if (!strcmp(name, "object-fit")) {
		static const char *const k[] = { "fill", "contain", "cover", "none", "scale-down" };
		uint8_t v = css_computed_object_fit(style);
		cs_cat(out, size, v < 5 ? k[v] : "fill");
		return true;
	}
	if (!strcmp(name, "object-position")) {
		css_fixed x, y;
		css_unit xu, yu;
		char a[40], b[40];
		css_computed_object_position(style, &x, &xu, &y, &yu);
		cs_length(a, sizeof(a), style, ctx, x, xu);
		cs_length(b, sizeof(b), style, ctx, y, yu);
		snprintf(out, size, "%s %s", a, b);
		return true;
	}
	return false;
}

static const char *const cs_special_names[] = {
	"aspect-ratio", "border-bottom-left-radius", "border-bottom-right-radius", "border-top-left-radius",
	"border-top-right-radius", "box-shadow", "clip", "content", "counter-increment", "counter-reset", "cursor", "filter",
	"font-family", "grid-auto-columns", "grid-auto-flow", "grid-auto-rows", "grid-column-end", "grid-column-start",
	"grid-row-end", "grid-row-start", "grid-template-areas", "grid-template-columns", "grid-template-rows",
	"justify-items", "justify-self", "object-fit", "object-position", "quotes", "rotate", "scale", "text-wrap",
	"transform", "transform-origin", "translate"
};
/* the box-derived properties web_computed answers itself (used values), the keyword/length ones it adds */
static const char *const cs_box_names[] = {
	"width", "height", "padding-top", "padding-right", "padding-bottom", "padding-left", "margin-top", "margin-right",
	"margin-bottom", "margin-left", "border-top-width", "border-right-width", "border-bottom-width", "border-left-width",
	"display", "position", "visibility", "opacity", "color", "background-color", "font-size", "font-weight", "column-gap",
	"row-gap", "overflow-x", "overflow-y", "z-index", "text-align"
};
