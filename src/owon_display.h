/*
 * owon_display.h
 *
 * Software rasterizer for the "blue Owon LCD" look: 7-segment digits with a
 * glow, plus a small bitmap font for mode/unit labels and a status LED.
 *
 * Produces a premultiplied RGBA buffer ready to be uploaded to a gs_texture.
 * No dependency on OBS.
 */
#ifndef OWON_DISPLAY_H
#define OWON_DISPLAY_H

#include <stdint.h>
#include "owon_protocol.h"

typedef struct owon_rgba {
	unsigned char r, g, b, a;
} owon_rgba;

typedef struct owon_display_cfg {
	int width, height;

	owon_rgba bg;     /* panel background */
	owon_rgba digit;  /* 7-segment digits */
	owon_rgba glow;   /* halo around the digits (alpha matters) */
	owon_rgba label;  /* mode / unit text */
	owon_rgba ok;     /* status LED when online */
	owon_rgba err;    /* status LED when offline */

	int show_unit;
	int show_mode;
	int show_status;
	int show_battery;
	int show_flags;   /* HOLD / REL / AUTO / MIN / MAX */
	int digit_glow;   /* soft halo around the 7-segment digits */
	int padding;      /* internal padding, in pixels (text to edge) */
} owon_display_cfg;

/*
 * Render a measurement into `rgba` (width*height*4 bytes, premultiplied).
 * When `online` is 0 the panel shows "----" and a red LED.
 */
void owon_display_render(const owon_measurement *m, int online,
			 const owon_display_cfg *cfg, uint8_t *rgba);

#endif /* OWON_DISPLAY_H */
