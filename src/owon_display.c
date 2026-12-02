/*
 * owon_display.c
 *
 * Software rasterizer for the "blue Owon LCD" look.
 * Output is premultiplied RGBA (as expected by OBS's default effect).
 */
#include "owon_display.h"
#include "font8x8.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Tiny canvas helpers (premultiplied alpha, source-over)              */
/* ------------------------------------------------------------------ */

typedef struct {
	int w, h;
	int stride; /* pixels per row (allows sub-canvas offsetting) */
	uint8_t *px;
} canvas_t;

static void blend_px(uint8_t *p, int r, int g, int b, int a)
{
	int ia;

	if (a <= 0)
		return;
	if (a >= 255) {
		p[0] = (uint8_t)r;
		p[1] = (uint8_t)g;
		p[2] = (uint8_t)b;
		p[3] = 255;
		return;
	}
	ia = 255 - a;
	p[0] = (uint8_t)(r + p[0] * ia / 255);
	p[1] = (uint8_t)(g + p[1] * ia / 255);
	p[2] = (uint8_t)(b + p[2] * ia / 255);
	p[3] = (uint8_t)(a + p[3] * ia / 255);
}

static void fill_rect(canvas_t *c, int x, int y, int w, int h, owon_rgba col)
{
	int i, j;
	int r, g, b;

	if (w <= 0 || h <= 0 || col.a == 0)
		return;
	r = col.r * col.a / 255;
	g = col.g * col.a / 255;
	b = col.b * col.a / 255;

	for (j = y; j < y + h; j++) {
		if (j < 0 || j >= c->h)
			continue;
		for (i = x; i < x + w; i++) {
			if (i < 0 || i >= c->w)
				continue;
			blend_px(c->px + (j * c->stride + i) * 4, r, g, b,
				 col.a);
		}
	}
}

static void fill_circle(canvas_t *c, int cx, int cy, int rad, owon_rgba col)
{
	int x, y, r2 = rad * rad;

	for (y = -rad; y <= rad; y++) {
		for (x = -rad; x <= rad; x++) {
			int px = cx + x, py = cy + y;
			if (x * x + y * y > r2)
				continue;
			if (px < 0 || px >= c->w || py < 0 || py >= c->h)
				continue;
			blend_px(c->px + (py * c->stride + px) * 4,
				 col.r * col.a / 255, col.g * col.a / 255,
				 col.b * col.a / 255, col.a);
		}
	}
}

/* Battery icon with `levels` bars out of 5, drawn in a single color. */
static void draw_battery(canvas_t *c, int x, int y, int w, int h, int levels,
			 owon_rgba col)
{
	int t, nub_w, nub_h, inner_x, inner_w, gap, bw, i;

	if (w < 6 || h < 5)
		return;
	if (levels < 0)
		levels = 0;
	if (levels > 5)
		levels = 5;

	t = h / 8;
	if (t < 1)
		t = 1;

	fill_rect(c, x, y, w, t, col);
	fill_rect(c, x, y + h - t, w, t, col);
	fill_rect(c, x, y, t, h, col);
	fill_rect(c, x + w - t, y, t, h, col);

	nub_w = h / 3;
	if (nub_w < 2)
		nub_w = 2;
	nub_h = h / 2;
	fill_rect(c, x + w, y + (h - nub_h) / 2, nub_w, nub_h, col);

	inner_x = x + t + 2;
	inner_w = w - 2 * t - 4;
	if (inner_w < 5)
		return;
	gap = 2;
	bw = (inner_w - gap * 4) / 5;
	if (bw < 1)
		bw = 1;
	for (i = 0; i < levels; i++)
		fill_rect(c, inner_x + i * (bw + gap), y + t + 2, bw,
			  h - 2 * t - 4, col);
}

/* Right-pointing filled triangle (used for the diode symbol). */
static void draw_triangle_right(canvas_t *c, int x, int y, int w, int h,
				owon_rgba col)
{
	int j;

	if (w < 1 || h < 1)
		return;
	for (j = 0; j < h; j++) {
		double t = (h > 1) ? (double)j / (double)(h - 1) : 0.5;
		int rw = (int)((1.0 - fabs(1.0 - 2.0 * t)) * (double)w);
		if (rw > 0)
			fill_rect(c, x, y + j, rw, 1, col);
	}
}

/* Diode symbol: a triangle + cathode bar. */
static void draw_diode_icon(canvas_t *c, int x, int y, int w, int h,
			    owon_rgba col)
{
	int t = h / 6;
	int triw = (w * 3) / 4;

	if (t < 1)
		t = 1;
	draw_triangle_right(c, x, y, triw, h, col);
	fill_rect(c, x + triw + t, y, t, h, col);
}

static void draw_arc(canvas_t *c, int cx, int cy, int rad, double a0,
		     double a1, owon_rgba col)
{
	double a, step = 0.12;
	int th = 2;

	for (a = a0; a <= a1; a += step) {
		int px = cx + (int)(rad * cos(a));
		int py = cy + (int)(rad * sin(a));
		fill_rect(c, px - th / 2, py - th / 2, th, th, col);
	}
}

/* Continuity symbol: sound waves ")))". */
static void draw_continuity_icon(canvas_t *c, int x, int y, int w, int h,
				 owon_rgba col)
{
	int cy = y + h / 2;
	int base = h / 6;
	int cx;

	(void)w;
	if (base < 2)
		base = 2;
	cx = x + base;
	draw_arc(c, cx, cy, base, -1.1, 1.1, col);
	draw_arc(c, cx, cy, base * 2, -0.9, 0.9, col);
	draw_arc(c, cx, cy, base * 3, -0.75, 0.75, col);
}

/* Ohm symbol (Omega): a ring open at the bottom with two feet. */
static void draw_ohm_icon(canvas_t *c, int x, int y, int w, int h,
			  owon_rgba col)
{
	int s = (w < h) ? w : h;
	int r, cx, cy, th, foot_top, foot_bottom;

	if (s < 5)
		return;
	r = s * 30 / 100;
	if (r < 3)
		r = 3;
	th = s / 8;
	if (th < 2)
		th = 2;
	cx = x + w / 2;
	cy = y + h / 2 - s / 12;

	/* ring from ~110 deg to ~430 deg (skips the bottom) */
	draw_arc(c, cx, cy, r, 1.92, 7.50, col);

	foot_top = cy + r * 8 / 10;
	foot_bottom = y + h - 1;
	if (foot_bottom - foot_top > 0) {
		fill_rect(c, cx - r * 34 / 100 - th / 2, foot_top, th,
			  foot_bottom - foot_top, col);
		fill_rect(c, cx + r * 34 / 100 - th / 2, foot_top, th,
			  foot_bottom - foot_top, col);
	}
}

/* extra glyphs not present in the base 8x8 font */
#define SYM_MU  0x01
#define SYM_DEG 0x02
#define SYM_OHM 0x03
static const unsigned char sym_mu[8] = { 0x00, 0x00, 0x33, 0x33, 0x33, 0x33, 0x6E, 0x03 };
static const unsigned char sym_deg[8] = { 0x0C, 0x12, 0x12, 0x0C, 0x00, 0x00, 0x00, 0x00 };
static const unsigned char sym_ohm[8] = { 0x00, 0x3C, 0x66, 0x66, 0x66, 0x66, 0xC3, 0xC3 };

static void draw_glyph(canvas_t *c, int x, int y, int s, owon_rgba col,
		       unsigned char ch)
{
	const unsigned char *bmp;
	int row, bit;

	if (ch == SYM_MU)
		bmp = sym_mu;
	else if (ch == SYM_DEG)
		bmp = sym_deg;
	else if (ch == SYM_OHM)
		bmp = sym_ohm;
	else {
		if (ch < 0x20 || ch > 0x7f)
			ch = '?';
		bmp = font8x8_basic[ch];
	}

	for (row = 0; row < 8; row++) {
		unsigned char bits = bmp[row];
		for (bit = 0; bit < 8; bit++)
			if (bits & (1 << bit))
				fill_rect(c, x + bit * s, y + row * s, s, s,
					  col);
	}
}

/* Turn an ASCII unit into a display string with real symbols. */
static void unit_glyphs(const char *in, char *out, size_t n)
{
	if (!strcmp(in, "Deg C"))
		snprintf(out, n, "%cC", SYM_DEG);
	else if (!strcmp(in, "Deg F"))
		snprintf(out, n, "%cF", SYM_DEG);
	else if (!strcmp(in, "Ohms"))
		snprintf(out, n, "%c", SYM_OHM);
	else if (!strcmp(in, "K Ohms"))
		snprintf(out, n, "k%c", SYM_OHM);
	else if (!strcmp(in, "M Ohms"))
		snprintf(out, n, "M%c", SYM_OHM);
	else if (!strcmp(in, "??Ohms"))
		snprintf(out, n, "??%c", SYM_OHM);
	else if (!strcmp(in, "uA"))
		snprintf(out, n, "%cA", SYM_MU);
	else if (!strcmp(in, "uF"))
		snprintf(out, n, "%cF", SYM_MU);
	else if (!strcmp(in, "HFE"))
		snprintf(out, n, "hFE");
	else
		snprintf(out, n, "%s", in);
}

static int text_width(const char *t, int s)
{
	return (int)strlen(t) * 8 * s;
}

static void draw_text(canvas_t *c, int x, int y, int s, owon_rgba col,
		      const char *t)
{
	for (; *t; t++, x += 8 * s)
		draw_glyph(c, x, y, s, col, (unsigned char)*t);
}

/* ------------------------------------------------------------------ */
/* 7-segment digits                                                    */
/* ------------------------------------------------------------------ */

/* segment bits: a=1 b=2 c=4 d=8 e=16 f=32 g=64 ; 0 = blank, -1 = unknown */
static int seg_mask(int ch)
{
	switch (ch) {
	case '0': return 0x3f;
	case '1': return 0x06;
	case '2': return 0x5b;
	case '3': return 0x4f;
	case '4': return 0x66;
	case '5': return 0x6d;
	case '6': return 0x7d;
	case '7': return 0x07;
	case '8': return 0x7f;
	case '9': return 0x6f;
	case '-': return 0x40;
	case ' ': return 0;
	case 'O': case 'o': case 'D': case 'U': case 'd': return 0x3f;
	case 'L': case 'l': return 0x38;
	case 'P': case 'p': return 0x73;
	case 'A': case 'a': return 0x77;
	case 'F': case 'f': return 0x71;
	case 'C': case 'c': return 0x39;
	case 'E': case 'e': return 0x79;
	case 'H': case 'h': return 0x76;
	case 'N': case 'n': return 0x37;
	default:  return -1;
	}
}

static void seg_rect(canvas_t *c, int x, int y, int w, int h, owon_rgba col,
		     int glow)
{
	if (w <= 0 || h <= 0)
		return;
	if (glow) {
		owon_rgba g = col;
		g.a = (unsigned char)(col.a / 3);
		fill_rect(c, x - 2, y - 2, w + 4, h + 4, g);
	}
	fill_rect(c, x, y, w, h, col);
}

static void draw_segments(canvas_t *c, int x, int y, int cw, int ch,
			  owon_rgba col, int mask, int glow)
{
	int t = cw / 5;
	int h2 = ch / 2;
	int vt_y, vt_h, vb_y, vb_h;

	if (t < 2)
		t = 2;
	vt_y = t;
	vt_h = (h2 - t / 2) - t;
	vb_y = h2 + t / 2;
	vb_h = (ch - t) - vb_y;
	if (vt_h < 1)
		vt_h = 1;
	if (vb_h < 1)
		vb_h = 1;

	if (mask & 0x01) /* a */
		seg_rect(c, x + t, y, cw - 2 * t, t, col, glow);
	if (mask & 0x40) /* g */
		seg_rect(c, x + t, y + h2 - t / 2, cw - 2 * t, t, col, glow);
	if (mask & 0x08) /* d */
		seg_rect(c, x + t, y + ch - t, cw - 2 * t, t, col, glow);
	if (mask & 0x20) /* f */
		seg_rect(c, x, y + vt_y, t, vt_h, col, glow);
	if (mask & 0x02) /* b */
		seg_rect(c, x + cw - t, y + vt_y, t, vt_h, col, glow);
	if (mask & 0x10) /* e */
		seg_rect(c, x, y + vb_y, t, vb_h, col, glow);
	if (mask & 0x04) /* c */
		seg_rect(c, x + cw - t, y + vb_y, t, vb_h, col, glow);
}

/* ------------------------------------------------------------------ */
/* Main render                                                         */
/* ------------------------------------------------------------------ */

void owon_display_render(const owon_measurement *m, int online,
			 const owon_display_cfg *cfg, uint8_t *rgba)
{
	canvas_t c;
	int W = cfg->width, H = cfg->height;
	int iw, ih;
	int margin, top_h, value_col_w;
	int dh, dw, dotw, gap;
	const char *value;
	char mode[16] = "", unit[24] = "", unit_disp[24] = "";
	char flags[64] = "";
	int has_mode = 0, unit_icon = 0; /* 0 text, 1 diode, 2 continuity */
	int total_w, n, i, x, y;
	owon_rgba digit_col;
	owon_rgba label = cfg->label;
	int us, uw, icon_h, ix, iy, s;
	int lr, bh, bw, bx, by, flags_end, bat_shown;

	memset(rgba, 0, (size_t)W * H * 4);

	iw = W;
	ih = H;
	c.w = iw;
	c.h = ih;
	c.stride = W;
	c.px = rgba;

	fill_rect(&c, 0, 0, iw, ih, cfg->bg);

	/* internal padding: distance between the content and the panel edge */
	margin = cfg->padding;
	if (margin < 0)
		margin = 0;
	if (margin > iw / 3)
		margin = iw / 3;
	if (margin > ih / 3)
		margin = ih / 3;
	top_h = ih / 3;

	/* split "DC mV" -> mode "DC" + unit "mV"; strip " Open" suffix */
	if (m && m->unit[0]) {
		if ((m->unit[0] == 'D' || m->unit[0] == 'A') &&
		    m->unit[1] == 'C' && m->unit[2] == ' ') {
			mode[0] = m->unit[0];
			mode[1] = m->unit[1];
			mode[2] = '\0';
			snprintf(unit, sizeof(unit), "%s", m->unit + 3);
			has_mode = 1;
		} else {
			snprintf(unit, sizeof(unit), "%s", m->unit);
		}
		{
			size_t ul = strlen(unit);
			if (ul > 5 && !strcmp(unit + ul - 5, " Open"))
				unit[ul - 5] = '\0';
		}
	}
	if (!strncmp(unit, "Diode", 5))
		unit_icon = 1;
	else if (!strncmp(unit, "Continuity", 10))
		unit_icon = 2;
	unit_glyphs(unit, unit_disp, sizeof(unit_disp));

	value = (online && m) ? m->value : "----";
	digit_col = cfg->digit;
	if (!online) {
		digit_col.r = (unsigned char)(digit_col.r / 2);
		digit_col.g = (unsigned char)(digit_col.g / 2);
		digit_col.b = (unsigned char)(digit_col.b / 2);
	}

	/* status flags (HOLD / REL / AUTO / MIN / MAX / MAXMIN) */
	if (cfg->show_flags && m) {
		struct {
			int on;
			const char *name;
		} fl[] = {
			{ m->hold, "HOLD" }, { m->rel, "REL" },
			{ m->auto_range, "AUTO" }, { m->min, "MIN" },
			{ m->max, "MAX" }, { m->maxmin, "MAXMIN" },
		};
		for (i = 0; i < (int)(sizeof(fl) / sizeof(fl[0])); i++) {
			if (!fl[i].on)
				continue;
			if (flags[0])
				strncat(flags, " ", sizeof(flags) - strlen(flags) - 1);
			strncat(flags, fl[i].name,
				sizeof(flags) - strlen(flags) - 1);
		}
	}

	/* right-side reserve: low-battery icon (only when low) + LED */
	bat_shown = (cfg->show_battery && m && m->low_battery) ? 1 : 0;
	lr = cfg->show_status ? (ih / 22 < 2 ? 2 : ih / 22) : 0;
	bh = ih / 14;
	if (bh < 5)
		bh = 5;
	bw = bh * 2;
	bx = iw - margin - (cfg->show_status ? (2 * lr + margin) : 0) - bw;
	if (bx < margin)
		bx = margin;
	by = margin + lr - bh / 2;
	if (by < 0)
		by = 0;

	/* unit width: text, or icon(s) + unit symbol */
	us = ih / 44;
	if (us < 1)
		us = 1;
	icon_h = ih / 5;
	{
		int gap2 = ih / 20;
		if (unit_icon == 1)
			uw = icon_h + gap2 + 8 * us; /* diode icon + "V" */
		else if (unit_icon == 2)
			uw = icon_h + gap2 + icon_h; /* continuity + ohm */
		else
			uw = (cfg->show_unit && unit_disp[0])
				     ? text_width(unit_disp, us)
				     : 0;
	}
	value_col_w = iw - 2 * margin - (uw ? uw + margin : 0);
	if (value_col_w < 16)
		value_col_w = iw - 2 * margin;

	/* digit metrics */
	dh = ih - top_h - 2 * margin;
	if (dh < 6)
		dh = 6;
	dw = dh * 62 / 100;
	dotw = dh * 24 / 100;
	gap = dh * 12 / 100;
	if (dw < 3)
		dw = 3;

	n = (int)strlen(value);
	total_w = 0;
	for (i = 0; i < n; i++) {
		total_w += (value[i] == '.') ? dotw : dw;
		if (i)
			total_w += gap;
	}
	if (total_w > value_col_w && total_w > 0) {
		double f = (double)value_col_w / (double)total_w;
		dh = (int)(dh * f);
		if (dh < 6)
			dh = 6;
		dw = dh * 62 / 100;
		dotw = dh * 24 / 100;
		gap = dh * 12 / 100;
		if (dw < 3)
			dw = 3;
		total_w = 0;
		for (i = 0; i < n; i++) {
			total_w += (value[i] == '.') ? dotw : dw;
			if (i)
				total_w += gap;
		}
	}

	x = margin;
	if (total_w < value_col_w)
		x = margin + (value_col_w - total_w) / 2;
	y = top_h + ((ih - top_h) - dh) / 2;

	for (i = 0; i < n; i++) {
		int ch = value[i];
		int cw = (ch == '.') ? dotw : dw;
		if (ch == '.') {
			int t = dw / 5;
			if (t < 2)
				t = 2;
			fill_rect(&c, x + cw / 2, y + dh - t, t, t, digit_col);
		} else {
			int mask = seg_mask(ch);
			if (mask > 0)
				draw_segments(&c, x, y, cw, dh, digit_col, mask,
					      cfg->digit_glow);
		}
		x += cw + gap;
	}

	/* mode (top-left) */
	s = ih / 40;
	if (s < 1)
		s = 1;
	if (cfg->show_mode && has_mode && mode[0])
		draw_text(&c, margin, margin, s, label, mode);

	/* flags (top, right-aligned before the battery/LED) */
	if (flags[0]) {
		int fs = ih / 40;
		int fx;
		if (fs < 1)
			fs = 1;
		flags_end = bat_shown
				    ? bx - margin
				    : (cfg->show_status
					       ? iw - margin - (2 * lr + margin)
					       : iw - margin);
		while (fs > 1 && text_width(flags, fs) > flags_end - margin)
			fs--;
		fx = flags_end - text_width(flags, fs);
		if (fx < margin)
			fx = margin;
		draw_text(&c, fx, margin, fs, label, flags);
	}

	/* unit: icon(s) + unit symbol, or text (bottom-right) */
	if (cfg->show_unit && unit_icon) {
		int gap2 = ih / 20;
		iy = ih - margin - icon_h;
		ix = iw - margin - uw;
		if (unit_icon == 1) {
			/* diode icon + "V" */
			draw_diode_icon(&c, ix, iy, icon_h, icon_h, label);
			draw_text(&c, ix + icon_h + gap2,
				  ih - margin - 8 * us, us, label, "V");
		} else {
			/* continuity + ohm */
			draw_continuity_icon(&c, ix, iy, icon_h, icon_h,
					     label);
			draw_ohm_icon(&c, ix + icon_h + gap2, iy, icon_h,
				      icon_h, label);
		}
	} else if (cfg->show_unit && unit_disp[0]) {
		int ts = us;
		while (ts > 1 && text_width(unit_disp, ts) > iw - 2 * margin)
			ts--;
		draw_text(&c, iw - margin - text_width(unit_disp, ts),
			  ih - margin - 8 * ts, ts, label, unit_disp);
	}

	/* low-battery icon (only when needed), in the text color */
	if (bat_shown)
		draw_battery(&c, bx, by, bw, bh, 1, label);

	/* connection LED (top-right corner) */
	if (cfg->show_status) {
		int r = lr;
		fill_circle(&c, iw - margin - r, margin + r, r,
			    online ? cfg->ok : cfg->err);
	}
}
