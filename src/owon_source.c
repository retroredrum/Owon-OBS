/*
 * owon_source.c
 *
 * OBS source: displays live measurements from an Owon B35T+/B41T+ BLE
 * multimeter as a blue 7-segment panel.
 *
 * Only the stable core of libobs is used (no Qt, no precompiled shader), so the
 * plugin keeps working across OBS 30/31/32.
 */
#include <obs-module.h>
#include <graphics/graphics.h>
#include <util/platform.h>

#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "owon_ble.h"
#include "owon_protocol.h"
#include "owon_display.h"

/* OBS color format is 0xAABBGGRR. */
#define COL_CYAN   0xFFFFD000u /* r=0   g=208 b=255 */
#define COL_NAVY   0xFF20160Au /* r=10  g=22  b=32  */
#define COL_LABEL  0xFFE1CD78u /* r=120 g=205 b=225 */
#define COL_GREEN  0xFF5ADC3Cu /* r=60  g=220 b=90  */
#define COL_RED    0xFF3C3CE6u /* r=230 g=60  b=60  */

typedef struct owon_ctx {
	pthread_mutex_t lock;
	owon_measurement meas;
	uint64_t seq;
	double last_rx;      /* seconds, monotonic */
	int have_frame;
	int connected;

	owon_ble_t *ble;
	char device[64];

	/* display settings */
	owon_display_cfg cfg;
	int width, height;
	int timeout_ms;
	int refresh_ms;

	/* rendering */
	uint8_t *rgba;
	size_t rgba_size;
	gs_texture_t *tex;
	uint64_t last_seq;
	int last_online;
	int dirty;
} owon_ctx_t;

static owon_rgba to_rgba(uint32_t c)
{
	owon_rgba r;
	r.r = (unsigned char)(c & 0xff);
	r.g = (unsigned char)((c >> 8) & 0xff);
	r.b = (unsigned char)((c >> 16) & 0xff);
	r.a = (unsigned char)((c >> 24) & 0xff);
	return r;
}

static double now_sec(void)
{
	return (double)os_gettime_ns() / 1e9;
}

/* ------------------------------------------------------------------ */
/* BLE callbacks (worker thread)                                       */
/* ------------------------------------------------------------------ */

static void on_frame(const uint8_t *bytes, size_t len, void *user)
{
	owon_ctx_t *ctx = user;
	owon_measurement m;

	if (owon_decode(bytes, len, &m) != 0)
		return;

	pthread_mutex_lock(&ctx->lock);
	ctx->meas = m;
	ctx->seq++;
	ctx->last_rx = now_sec();
	ctx->have_frame = 1;
	pthread_mutex_unlock(&ctx->lock);
}

static void on_status(int connected, void *user)
{
	owon_ctx_t *ctx = user;
	pthread_mutex_lock(&ctx->lock);
	ctx->connected = connected;
	pthread_mutex_unlock(&ctx->lock);
	blog(LOG_INFO, "Owon Multimeter: %s", connected ? "connected" : "offline");
}

static void ble_log_bridge(const char *msg)
{
	blog(LOG_INFO, "[owon-ble] %s", msg);
}

/* ------------------------------------------------------------------ */
/* Source lifecycle                                                    */
/* ------------------------------------------------------------------ */

static void stop_ble(owon_ctx_t *ctx)
{
	if (ctx->ble) {
		owon_ble_destroy(ctx->ble);
		ctx->ble = NULL;
	}
	pthread_mutex_lock(&ctx->lock);
	ctx->connected = 0;
	pthread_mutex_unlock(&ctx->lock);
}

static void start_ble(owon_ctx_t *ctx)
{
	if (!ctx->device[0])
		return;
	ctx->ble = owon_ble_create(ctx->device, on_frame, on_status, ctx);
	owon_ble_start(ctx->ble);
}

static void apply_settings(owon_ctx_t *ctx, obs_data_t *settings)
{
	const char *device = obs_data_get_string(settings, "device");
	int w = (int)obs_data_get_int(settings, "width");
	int h = (int)obs_data_get_int(settings, "height");

	if (!device)
		device = "";

	if (strcmp(device, ctx->device) != 0) {
		snprintf(ctx->device, sizeof(ctx->device), "%s", device);
		stop_ble(ctx);
		start_ble(ctx);
	}

	ctx->timeout_ms = (int)obs_data_get_int(settings, "timeout_ms");
	ctx->refresh_ms = (int)obs_data_get_int(settings, "refresh_ms");

	ctx->cfg.width = w;
	ctx->cfg.height = h;
	ctx->cfg.bg = to_rgba((uint32_t)obs_data_get_int(settings, "bg_color"));
	ctx->cfg.digit =
		to_rgba((uint32_t)obs_data_get_int(settings, "digit_color"));
	ctx->cfg.label =
		to_rgba((uint32_t)obs_data_get_int(settings, "label_color"));
	ctx->cfg.glow = ctx->cfg.digit;
	ctx->cfg.ok = to_rgba(COL_GREEN);
	ctx->cfg.err = to_rgba(COL_RED);
	ctx->cfg.show_unit = (int)obs_data_get_bool(settings, "show_unit");
	ctx->cfg.show_mode = (int)obs_data_get_bool(settings, "show_mode");
	ctx->cfg.show_status = (int)obs_data_get_bool(settings, "show_status");
	ctx->cfg.show_battery = (int)obs_data_get_bool(settings, "show_battery");
	ctx->cfg.show_flags = (int)obs_data_get_bool(settings, "show_flags");
	ctx->cfg.digit_glow = (int)obs_data_get_bool(settings, "digit_glow");
	ctx->cfg.padding = (int)obs_data_get_int(settings, "padding");

	if (w != ctx->width || h != ctx->height) {
		ctx->width = w;
		ctx->height = h;
		if (ctx->tex) {
			obs_enter_graphics();
			gs_texture_destroy(ctx->tex);
			obs_leave_graphics();
			ctx->tex = NULL;
		}
		bfree(ctx->rgba);
		ctx->rgba = NULL;
		ctx->rgba_size = 0;
	}
	ctx->dirty = 1;
}

static const char *owon_get_name(void *unused)
{
	(void)unused;
	return "Owon Multimeter";
}

static void *owon_create(obs_data_t *settings, obs_source_t *source)
{
	owon_ctx_t *ctx = bzalloc(sizeof(*ctx));

	(void)source;

	pthread_mutex_init(&ctx->lock, NULL);
	ctx->width = 480;
	ctx->height = 160;
	ctx->timeout_ms = 3000;
	ctx->refresh_ms = 100;
	apply_settings(ctx, settings);
	return ctx;
}

static void owon_destroy(void *data)
{
	owon_ctx_t *ctx = data;

	stop_ble(ctx);
	if (ctx->tex) {
		obs_enter_graphics();
		gs_texture_destroy(ctx->tex);
		obs_leave_graphics();
	}
	bfree(ctx->rgba);
	pthread_mutex_destroy(&ctx->lock);
	bfree(ctx);
}

static void owon_update(void *data, obs_data_t *settings)
{
	apply_settings(data, settings);
}

static uint32_t owon_width(void *data)
{
	return (uint32_t)((owon_ctx_t *)data)->width;
}

static uint32_t owon_height(void *data)
{
	return (uint32_t)((owon_ctx_t *)data)->height;
}

/* ------------------------------------------------------------------ */
/* Rendering                                                           */
/* ------------------------------------------------------------------ */

static void ensure_texture(owon_ctx_t *ctx)
{
	const uint8_t *init;

	obs_enter_graphics();
	if (ctx->tex)
		gs_texture_destroy(ctx->tex);
	init = ctx->rgba;
	ctx->tex = gs_texture_create((uint32_t)ctx->width,
				     (uint32_t)ctx->height, GS_RGBA, 1, &init,
				     GS_DYNAMIC);
	obs_leave_graphics();
}

static void owon_render(void *data, gs_effect_t *effect)
{
	owon_ctx_t *ctx = data;
	owon_measurement m;
	uint64_t seq;
	double last_rx;
	int connected, online;
	size_t need;
	gs_eparam_t *image;

	pthread_mutex_lock(&ctx->lock);
	m = ctx->meas;
	seq = ctx->seq;
	last_rx = ctx->last_rx;
	connected = ctx->connected;
	pthread_mutex_unlock(&ctx->lock);

	online = connected && m.value[0] &&
		 (now_sec() - last_rx) * 1000.0 < (double)ctx->timeout_ms;

	need = (size_t)ctx->width * ctx->height * 4;
	if (!ctx->rgba || ctx->rgba_size < need) {
		bfree(ctx->rgba);
		ctx->rgba = bmalloc(need);
		ctx->rgba_size = need;
	}

	if (!ctx->tex)
		ensure_texture(ctx);

	if (seq != ctx->last_seq || online != ctx->last_online || ctx->dirty) {
		owon_display_render(online ? &m : NULL, online, &ctx->cfg,
				    ctx->rgba);
		gs_texture_set_image(ctx->tex, ctx->rgba,
				     (uint32_t)ctx->width * 4, false);
		ctx->last_seq = seq;
		ctx->last_online = online;
		ctx->dirty = 0;
	}

	image = gs_effect_get_param_by_name(effect, "image");
	gs_effect_set_texture(image, ctx->tex);
	gs_draw_sprite(ctx->tex, 0, (uint32_t)ctx->width,
		       (uint32_t)ctx->height);
}

/* ------------------------------------------------------------------ */
/* Properties                                                          */
/* ------------------------------------------------------------------ */

static void owon_defaults(obs_data_t *settings)
{
	obs_data_set_default_string(settings, "device", "");
	obs_data_set_default_string(settings, "model", "b35t_41t");
	obs_data_set_default_int(settings, "refresh_ms", 100);
	obs_data_set_default_int(settings, "timeout_ms", 3000);
	obs_data_set_default_bool(settings, "show_unit", true);
	obs_data_set_default_bool(settings, "show_mode", true);
	obs_data_set_default_bool(settings, "show_status", true);
	obs_data_set_default_bool(settings, "show_battery", true);
	obs_data_set_default_bool(settings, "show_flags", true);
	obs_data_set_default_bool(settings, "digit_glow", false);
	obs_data_set_default_int(settings, "padding", 16);
	obs_data_set_default_int(settings, "digit_color", COL_CYAN);
	obs_data_set_default_int(settings, "bg_color", COL_NAVY);
	obs_data_set_default_int(settings, "label_color", COL_LABEL);
	obs_data_set_default_int(settings, "width", 480);
	obs_data_set_default_int(settings, "height", 160);
}

static obs_properties_t *owon_properties(void *data)
{
	obs_properties_t *p = obs_properties_create();
	obs_property_t *l;

	(void)data;

	l = obs_properties_add_list(p, "model", "Meter model",
				    OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(l, "B35T+ / B41T+", "b35t_41t");

	obs_properties_add_text(
		p, "device",
		"Bluetooth address or name (e.g. 00:35:FF:DB:8A:18 or BDM)",
		OBS_TEXT_DEFAULT);

	obs_properties_add_int(p, "refresh_ms", "Refresh interval (ms)", 16,
			       2000, 1);
	obs_properties_add_int(p, "timeout_ms", "Offline timeout (ms)", 500,
			       60000, 100);

	obs_properties_add_bool(p, "show_unit", "Show unit");
	obs_properties_add_bool(p, "show_mode", "Show mode (DC / AC)");
	obs_properties_add_bool(p, "show_status", "Show connection LED");
	obs_properties_add_bool(p, "show_battery", "Show low-battery warning");
	obs_properties_add_bool(p, "digit_glow", "Digit glow (soft halo)");
	obs_properties_add_bool(p, "show_flags", "Show status flags (HOLD/REL/AUTO/MIN/MAX)");
	obs_properties_add_int(p, "padding", "Internal padding, text to edge (px)", 0, 64,
			       1);

	obs_properties_add_color(p, "digit_color", "Digit color");
	obs_properties_add_color(p, "bg_color", "Background color");
	obs_properties_add_color(p, "label_color", "Label color");

	obs_properties_add_int(p, "width", "Width", 64, 1920, 1);
	obs_properties_add_int(p, "height", "Height", 32, 1080, 1);

	return p;
}

/* ------------------------------------------------------------------ */
/* Registration                                                        */
/* ------------------------------------------------------------------ */

struct obs_source_info owon_source_info = {
	.id = "owon_multimeter",
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO,
	.get_name = owon_get_name,
	.create = owon_create,
	.destroy = owon_destroy,
	.update = owon_update,
	.get_defaults = owon_defaults,
	.get_properties = owon_properties,
	.get_width = owon_width,
	.get_height = owon_height,
	.video_render = owon_render,
};

OBS_DECLARE_MODULE()

bool obs_module_load(void)
{
	owon_ble_set_log_cb(ble_log_bridge);
	obs_register_source(&owon_source_info);
	return true;
}
