/*
 * test_display.c — render sample panels to a PPM for visual inspection.
 * Usage: test_display out.ppm
 */
#include "../src/owon_display.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PANELS 7

static void panel(uint8_t *rgb, int W, int H, int row, const uint8_t *rgba)
{
	int x, y;
	for (y = 0; y < H; y++)
		for (x = 0; x < W; x++) {
			const uint8_t *p = rgba + (y * W + x) * 4;
			uint8_t *d = rgb + (((row * H) + y) * W + x) * 3;
			d[0] = p[0];
			d[1] = p[1];
			d[2] = p[2];
		}
}

int main(int argc, char **argv)
{
	const char *out = argc > 1 ? argv[1] : "/tmp/opencode/owon_panel.ppm";
	int W = 480, H = 160;
	owon_display_cfg cfg = {
		.width = W, .height = H,
		.bg = { 10, 22, 32, 255 },
		.digit = { 0, 208, 255, 255 },
		.glow = { 0, 208, 255, 255 },
		.label = { 120, 205, 225, 255 },
		.ok = { 60, 220, 90, 255 },
		.err = { 230, 60, 60, 255 },
		.show_unit = 1, .show_mode = 1, .show_status = 1,
		.show_battery = 1, .show_flags = 1, .padding = 16,
	};
	uint8_t rgba[480 * 160 * 4];
	uint8_t *rgb = calloc((size_t)W * H * 3 * PANELS, 1);
	owon_measurement m;
	const uint8_t f_ohms[] = { 0x2a, 0xf1, 0x04, 0x00, 0xaf, 0x08 };
	const uint8_t f_ua[] = { 0x91, 0xf0, 0x04, 0x00, 0x01, 0x00 };
	const uint8_t f_temp[] = { 0x20, 0xf2, 0x00, 0x00, 0x15, 0x00 };
	const uint8_t f_hfe[] = { 0x20, 0xf3, 0x00, 0x00, 0x91, 0x00 };
	FILE *f;

	/* 0: ohms (kΩ) + HOLD + MIN */
	owon_decode(f_ohms, 6, &m);
	m.hold = 1;
	m.min = 1;
	owon_display_render(&m, 1, &cfg, rgba);
	panel(rgb, W, H, 0, rgba);

	/* 1: DC µA */
	owon_decode(f_ua, 6, &m);
	owon_display_render(&m, 1, &cfg, rgba);
	panel(rgb, W, H, 1, rgba);

	/* 2: temperature (°C) */
	owon_decode(f_temp, 6, &m);
	owon_display_render(&m, 1, &cfg, rgba);
	panel(rgb, W, H, 2, rgba);

	/* 3: hFE + low battery */
	owon_decode(f_hfe, 6, &m);
	m.low_battery = 1;
	owon_display_render(&m, 1, &cfg, rgba);
	panel(rgb, W, H, 3, rgba);

	/* 4: diode icon + "V" */
	memset(&m, 0, sizeof(m));
	snprintf(m.value, sizeof(m.value), "0.612");
	snprintf(m.unit, sizeof(m.unit), "Diode");
	owon_display_render(&m, 1, &cfg, rgba);
	panel(rgb, W, H, 4, rgba);

	/* 5: continuity icon + Ω + REL */
	memset(&m, 0, sizeof(m));
	snprintf(m.value, sizeof(m.value), "0.001");
	snprintf(m.unit, sizeof(m.unit), "Continuity");
	m.rel = 1;
	owon_display_render(&m, 1, &cfg, rgba);
	panel(rgb, W, H, 5, rgba);

	/* 6: offline */
	owon_display_render(NULL, 0, &cfg, rgba);
	panel(rgb, W, H, 6, rgba);

	f = fopen(out, "wb");
	if (!f) {
		perror("fopen");
		return 1;
	}
	fprintf(f, "P6\n%d %d\n255\n", W, H * PANELS);
	fwrite(rgb, 1, (size_t)W * H * 3 * PANELS, f);
	fclose(f);
	printf("wrote %s\n", out);
	free(rgb);
	return 0;
}
