/*
 * owon_ble.c
 *
 * Minimal BlueZ (org.bluez) GATT client for Owon BLE multimeters, using GIO's
 * GDBus. Everything runs in a dedicated worker thread with its own
 * GMainContext, so the caller (OBS render thread) is never blocked.
 *
 * Sequence:
 *   1. find the adapter (org.bluez.Adapter1)
 *   2. find the device by address or name (starting a LE discovery if needed)
 *   3. org.bluez.Device1.Connect
 *   4. locate the Owon data characteristic 0000fff4 (service 0000fff0)
 *   5. GattCharacteristic1.StartNotify + PropertiesChanged -> frames
 *   6. automatic reconnection on disconnect
 */
#include "owon_ble.h"

#include <gio/gio.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define OWON_SERVICE_UUID "0000fff0-0000-1000-8000-00805f9b34fb"
#define OWON_CHAR_UUID    "0000fff4-0000-1000-8000-00805f9b34fb"

static owon_ble_log_cb g_log_cb;

void owon_ble_set_log_cb(owon_ble_log_cb cb)
{
	g_log_cb = cb;
}

static void ble_log(const char *fmt, ...)
{
	char buf[256];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);

	if (g_log_cb)
		g_log_cb(buf);
	else
		fprintf(stderr, "[owon-ble] %s\n", buf);
}

#define LOG(fmt, ...) ble_log(fmt, ##__VA_ARGS__)

/* Attach a timeout to OUR context (not the global default one that OBS
 * iterates on its main thread). */
static guint timeout_add_ctx(GMainContext *ctx, guint ms, GSourceFunc fn,
			     gpointer data)
{
	GSource *s = g_timeout_source_new(ms);
	guint id;

	g_source_set_callback(s, fn, data, NULL);
	id = g_source_attach(s, ctx);
	g_source_unref(s);
	return id;
}

struct owon_ble {
	char target[64];
	int target_is_mac;
	owon_frame_cb frame_cb;
	owon_status_cb status_cb;
	void *user;

	GMainContext *ctx;
	GDBusConnection *mconn;  /* private bus connection */
	pthread_t thread;
	int thread_started;
	volatile int running;

	char adapter_path[128];
	char device_path[256];
	char char_path[256];

	guint poll_id;
	guint retry_id;

	int connected;
	int notifying;
	int resolve_attempts;
	int fail_count;

	GCancellable *cancel;
};

/* ------------------------------------------------------------------ */
/* D-Bus helpers                                                       */
/* ------------------------------------------------------------------ */

static GVariant *get_managed_objects(GDBusConnection *conn, GCancellable *cancel)
{
	GError *err = NULL;
	GVariant *res;

	res = g_dbus_connection_call_sync(
		conn, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager",
		"GetManagedObjects", NULL, G_VARIANT_TYPE("(a{oa{sa{sv}}})"),
		G_DBUS_CALL_FLAGS_NONE, 3000, cancel, &err);
	if (!res) {
		LOG("GetManagedObjects failed: %s",
		    err ? err->message : "unknown");
		if (err)
			g_error_free(err);
		return NULL;
	}

	GVariant *dict = g_variant_get_child_value(res, 0);
	g_variant_unref(res);
	return dict; /* a{oa{sa{sv}}} */
}

static int find_adapter(owon_ble_t *b)
{
	GVariant *objs = get_managed_objects(b->mconn, b->cancel);
	if (!objs)
		return -1;

	GVariantIter iter;
	const char *path;
	GVariant *ifaces;
	int found = 0;

	g_variant_iter_init(&iter, objs);
	while (!found && g_variant_iter_next(&iter, "{&o@a{sa{sv}}}", &path,
					     &ifaces)) {
		if (g_variant_lookup_value(ifaces, "org.bluez.Adapter1",
					   G_VARIANT_TYPE("a{sv}"))) {
			snprintf(b->adapter_path, sizeof(b->adapter_path), "%s",
				 path);
			found = 1;
		}
		g_variant_unref(ifaces);
	}
	g_variant_unref(objs);
	return found ? 0 : -1;
}

static int find_device(owon_ble_t *b)
{
	GVariant *objs = get_managed_objects(b->mconn, b->cancel);
	if (!objs)
		return -1;

	GVariantIter iter;
	const char *path;
	GVariant *ifaces;
	int found = 0;

	g_variant_iter_init(&iter, objs);
	while (!found && g_variant_iter_next(&iter, "{&o@a{sa{sv}}}", &path,
					     &ifaces)) {
		GVariant *dev = g_variant_lookup_value(
			ifaces, "org.bluez.Device1", G_VARIANT_TYPE("a{sv}"));
		if (dev) {
			GVariant *addr = g_variant_lookup_value(
				dev, "Address", G_VARIANT_TYPE_STRING);
			GVariant *name = g_variant_lookup_value(
				dev, "Name", G_VARIANT_TYPE_STRING);
			GVariant *alias = g_variant_lookup_value(
				dev, "Alias", G_VARIANT_TYPE_STRING);

			const char *a = addr ? g_variant_get_string(addr, NULL) : "";
			const char *n = name ? g_variant_get_string(name, NULL) : "";
			const char *al = alias ? g_variant_get_string(alias, NULL)
					       : "";

			int match;
			if (b->target_is_mac)
				match = a && !g_ascii_strcasecmp(a, b->target);
			else
				match = (n && !g_ascii_strcasecmp(n, b->target)) ||
					(al && !g_ascii_strcasecmp(al, b->target));

			if (match) {
				snprintf(b->device_path, sizeof(b->device_path),
					 "%s", path);
				found = 1;
			}
			if (addr)
				g_variant_unref(addr);
			if (name)
				g_variant_unref(name);
			if (alias)
				g_variant_unref(alias);
			g_variant_unref(dev);
		}
		g_variant_unref(ifaces);
	}
	g_variant_unref(objs);
	return found ? 0 : -1;
}

static void discovery_start(owon_ble_t *b)
{
	GError *err = NULL;
	GVariantBuilder filter;

	g_variant_builder_init(&filter, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&filter, "{sv}", "Transport",
			      g_variant_new_string("le"));
	g_variant_builder_add(&filter, "{sv}", "DuplicateData",
			      g_variant_new_boolean(TRUE));

	GVariant *r = g_dbus_connection_call_sync(
		b->mconn, "org.bluez", b->adapter_path, "org.bluez.Adapter1",
		"SetDiscoveryFilter", g_variant_new("(a{sv})", &filter), NULL,
		G_DBUS_CALL_FLAGS_NONE, 3000, b->cancel, &err);
	if (r)
		g_variant_unref(r);
	if (err)
		g_error_free(err);

	err = NULL;
	r = g_dbus_connection_call_sync(
		b->mconn, "org.bluez", b->adapter_path, "org.bluez.Adapter1",
		"StartDiscovery", NULL, NULL, G_DBUS_CALL_FLAGS_NONE, 3000,
		b->cancel, &err);
	if (r)
		g_variant_unref(r);
	if (err) {
		/* "InProgress" is harmless */
		g_error_free(err);
	}
}

static void discovery_stop(owon_ble_t *b)
{
	GError *err = NULL;
	GVariant *r = g_dbus_connection_call_sync(
		b->mconn, "org.bluez", b->adapter_path, "org.bluez.Adapter1",
		"StopDiscovery", NULL, NULL, G_DBUS_CALL_FLAGS_NONE, 3000,
		b->cancel, &err);
	if (r)
		g_variant_unref(r);
	if (err)
		g_error_free(err);
}

static int find_device_with_discovery(owon_ble_t *b)
{
	int i;

	if (find_device(b) == 0)
		return 0;

	LOG("device '%s' not known, starting discovery...", b->target);
	discovery_start(b);
	for (i = 0; i < 40 && b->running &&
		    !g_cancellable_is_cancelled(b->cancel); i++) {
		g_usleep(150 * 1000);
		if (find_device(b) == 0) {
			discovery_stop(b);
			LOG("found device at %s", b->device_path);
			return 0;
		}
	}
	discovery_stop(b);
	return -1;
}

static int connect_device(owon_ble_t *b)
{
	GError *err = NULL;
	GVariant *r = g_dbus_connection_call_sync(
		b->mconn, "org.bluez", b->device_path, "org.bluez.Device1",
		"Connect", NULL, NULL, G_DBUS_CALL_FLAGS_NONE, 10000, b->cancel,
		&err);
	if (r)
		g_variant_unref(r);
	if (err) {
		if (strstr(err->message, "Already Connected")) {
			g_error_free(err);
			return 0;
		}
		LOG("Connect failed: %s", err->message);
		g_error_free(err);
		return -1;
	}
	return 0;
}

static int find_char(owon_ble_t *b)
{
	GVariant *objs = get_managed_objects(b->mconn, b->cancel);
	if (!objs)
		return -1;

	GVariantIter iter;
	const char *path;
	GVariant *ifaces;
	int found = 0;

	g_variant_iter_init(&iter, objs);
	while (!found && g_variant_iter_next(&iter, "{&o@a{sa{sv}}}", &path,
					     &ifaces)) {
		GVariant *ch = g_variant_lookup_value(
			ifaces, "org.bluez.GattCharacteristic1",
			G_VARIANT_TYPE("a{sv}"));
		if (ch) {
			GVariant *uuid = g_variant_lookup_value(
				ch, "UUID", G_VARIANT_TYPE_STRING);
			if (uuid) {
				const char *u = g_variant_get_string(uuid, NULL);
				if (u && !g_ascii_strcasecmp(u, OWON_CHAR_UUID)) {
					snprintf(b->char_path,
						 sizeof(b->char_path), "%s",
						 path);
					found = 1;
				}
				g_variant_unref(uuid);
			}
			g_variant_unref(ch);
		}
		g_variant_unref(ifaces);
	}
	g_variant_unref(objs);
	return found ? 0 : -1;
}

static int wait_char(owon_ble_t *b)
{
	int i;
	for (i = 0; i < 20 && b->running &&
		    !g_cancellable_is_cancelled(b->cancel); i++) {
		if (find_char(b) == 0)
			return 0;
		g_usleep(150 * 1000);
	}
	return -1;
}

/* ------------------------------------------------------------------ */
/* Notification polling (no D-Bus signals)                             */
/* ------------------------------------------------------------------ */

static void schedule_retry(owon_ble_t *b);
static void schedule_retry_ms(owon_ble_t *b, int ms);
static void disconnect_device(owon_ble_t *b);

static int read_device_connected(owon_ble_t *b)
{
	GError *err = NULL;
	GVariant *r, *child, *inner;
	int conn;

	r = g_dbus_connection_call_sync(
		b->mconn, "org.bluez", b->device_path,
		"org.freedesktop.DBus.Properties", "Get",
		g_variant_new("(ss)", "org.bluez.Device1", "Connected"),
		G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 2000, b->cancel,
		&err);
	if (!r) {
		if (err)
			g_error_free(err);
		return 0;
	}
	child = g_variant_get_child_value(r, 0);
	inner = g_variant_get_variant(child);
	conn = g_variant_get_boolean(inner);
	g_variant_unref(inner);
	g_variant_unref(child);
	g_variant_unref(r);
	return conn;
}

static gboolean poll_cb(gpointer user)
{
	owon_ble_t *b = user;
	GError *err = NULL;
	GVariant *r, *inner;

	if (!b->running || !b->notifying || !b->char_path[0]) {
		b->poll_id = 0;
		return G_SOURCE_REMOVE;
	}

	/* has the link dropped (meter switched off)? */
	if (!read_device_connected(b)) {
		if (g_cancellable_is_cancelled(b->cancel)) {
			b->poll_id = 0;
			return G_SOURCE_REMOVE;
		}
		LOG("device offline");
		b->connected = 0;
		b->notifying = 0;
		b->char_path[0] = '\0';
		b->poll_id = 0;
		disconnect_device(b);
		if (b->status_cb)
			b->status_cb(0, b->user);
		schedule_retry(b);
		return G_SOURCE_REMOVE;
	}

	r = g_dbus_connection_call_sync(
		b->mconn, "org.bluez", b->char_path,
		"org.freedesktop.DBus.Properties", "Get",
		g_variant_new("(ss)", "org.bluez.GattCharacteristic1", "Value"),
		G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 2000, b->cancel,
		&err);

	if (!r) {
		if (err)
			g_error_free(err);
		if (g_cancellable_is_cancelled(b->cancel)) {
			b->poll_id = 0;
			return G_SOURCE_REMOVE;
		}
		LOG("value read failed, reconnecting");
		b->connected = 0;
		b->notifying = 0;
		b->char_path[0] = '\0';
		b->poll_id = 0;
		disconnect_device(b);
		if (b->status_cb)
			b->status_cb(0, b->user);
		schedule_retry(b);
		return G_SOURCE_REMOVE;
	}

	{
		GVariant *child = g_variant_get_child_value(r, 0);
		gsize n = 0;
		const guint8 *bytes;

		inner = g_variant_get_variant(child);
		g_variant_unref(child);
		bytes = g_variant_get_fixed_array(inner, &n, 1);
		if (bytes && n && b->frame_cb)
			b->frame_cb(bytes, n, b->user);
	}
	g_variant_unref(inner);
	g_variant_unref(r);

	return G_SOURCE_CONTINUE;
}

static void stop_poll(owon_ble_t *b)
{
	if (b->poll_id) {
		g_source_remove(b->poll_id);
		b->poll_id = 0;
	}
}

static int start_notify(owon_ble_t *b)
{
	GError *err = NULL;
	GVariant *r = g_dbus_connection_call_sync(
		b->mconn, "org.bluez", b->char_path,
		"org.bluez.GattCharacteristic1", "StartNotify", NULL, NULL,
		G_DBUS_CALL_FLAGS_NONE, 5000, b->cancel, &err);
	if (r)
		g_variant_unref(r);
	if (err) {
		LOG("StartNotify failed: %s", err->message);
		g_error_free(err);
		return -1;
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* Connection state machine                                            */
/* ------------------------------------------------------------------ */

static int device_services_resolved(owon_ble_t *b)
{
	GError *err = NULL;
	GVariant *inner;
	int resolved;

	GVariant *r = g_dbus_connection_call_sync(
		b->mconn, "org.bluez", b->device_path,
		"org.freedesktop.DBus.Properties", "Get",
		g_variant_new("(ss)", "org.bluez.Device1", "ServicesResolved"),
		G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 3000, b->cancel,
		&err);
	if (!r) {
		if (err)
			g_error_free(err);
		return 0;
	}
	inner = g_variant_get_variant(g_variant_get_child_value(r, 0));
	resolved = g_variant_get_boolean(inner);
	g_variant_unref(inner);
	g_variant_unref(r);
	return resolved;
}

static void disconnect_device(owon_ble_t *b)
{
	GError *err = NULL;

	if (!b->device_path[0])
		return;
	GVariant *r = g_dbus_connection_call_sync(
		b->mconn, "org.bluez", b->device_path, "org.bluez.Device1",
		"Disconnect", NULL, NULL, G_DBUS_CALL_FLAGS_NONE, 5000,
		b->cancel, &err);
	if (r)
		g_variant_unref(r);
	if (err)
		g_error_free(err);
}

/* Make BlueZ forget the (possibly stale) device so it can be rediscovered. */
static void remove_device(owon_ble_t *b)
{
	GError *err = NULL;
	GVariant *r;

	if (!b->adapter_path[0] || !b->device_path[0])
		return;
	r = g_dbus_connection_call_sync(
		b->mconn, "org.bluez", b->adapter_path, "org.bluez.Adapter1",
		"RemoveDevice", g_variant_new("(o)", b->device_path), NULL,
		G_DBUS_CALL_FLAGS_NONE, 5000, b->cancel, &err);
	if (r)
		g_variant_unref(r);
	if (err)
		g_error_free(err);
	else
		LOG("removed stale device %s", b->device_path);
}

static void ble_ensure(owon_ble_t *b)
{
	if (b->connected && b->notifying)
		return;

	if (!b->adapter_path[0] && find_adapter(b) != 0) {
		LOG("no Bluetooth adapter found");
		schedule_retry(b);
		return;
	}

	if (!b->device_path[0]) {
		if (find_device_with_discovery(b) != 0) {
			LOG("device '%s' not found", b->target);
			b->fail_count++;
			schedule_retry(b);
			return;
		}
	}

	if (!b->connected) {
		if (connect_device(b) != 0) {
			b->fail_count++;
			if (b->fail_count >= 3) {
				remove_device(b);
				b->device_path[0] = '\0';
				b->fail_count = 0;
			}
			schedule_retry(b);
			return;
		}
		b->connected = 1;
		b->resolve_attempts = 0;
		LOG("connected to %s", b->device_path);
	}

	/*
	 * BlueZ resolves GATT services asynchronously after Connect. Calling
	 * StartNotify too early returns org.bluez.Error.NotSupported, so wait
	 * until ServicesResolved is true (and force a clean reconnect if it
	 * never resolves).
	 */
	if (!device_services_resolved(b)) {
		if (++b->resolve_attempts > 5) {
			LOG("services never resolved, reconnecting");
			disconnect_device(b);
			b->connected = 0;
			b->char_path[0] = '\0';
			b->resolve_attempts = 0;
		} else {
			LOG("waiting for services to be resolved...");
		}
		schedule_retry_ms(b, 400);
		return;
	}

	if (!b->char_path[0] && wait_char(b) != 0) {
		LOG("Owon data characteristic not found");
		schedule_retry(b);
		return;
	}

	if (!b->notifying) {
		LOG("starting notifications on %s", b->char_path);
		if (start_notify(b) != 0) {
			/* hard reset so the next retry reconnects cleanly */
			disconnect_device(b);
			b->connected = 0;
			b->char_path[0] = '\0';
			schedule_retry(b);
			return;
		}
		b->notifying = 1;
		b->fail_count = 0;
		LOG("notifications started on %s", b->char_path);
		if (b->status_cb)
			b->status_cb(1, b->user);
		if (!b->poll_id)
			b->poll_id = timeout_add_ctx(b->ctx, 100, poll_cb, b);
	}
}

static gboolean retry_cb(gpointer user)
{
	owon_ble_t *b = user;
	b->retry_id = 0;
	if (b->running)
		ble_ensure(b);
	return G_SOURCE_REMOVE;
}

static void schedule_retry_ms(owon_ble_t *b, int ms)
{
	if (!b->running || b->retry_id)
		return;
	b->retry_id = timeout_add_ctx(b->ctx, ms, retry_cb, b);
}

static void schedule_retry(owon_ble_t *b)
{
	int delay;

	if (!b->running || b->retry_id)
		return;

	/* back off when the meter stays unreachable (up to 15 s) */
	delay = 2000 << (b->fail_count > 3 ? 3 : b->fail_count);
	if (delay > 15000)
		delay = 15000;
	b->retry_id = timeout_add_ctx(b->ctx, delay, retry_cb, b);
}

/* ------------------------------------------------------------------ */
/* Worker thread                                                       */
/* ------------------------------------------------------------------ */

static gpointer worker(gpointer user)
{
	owon_ble_t *b = user;
	GError *err = NULL;

	g_main_context_push_thread_default(b->ctx);

	/*
	 * Use a single *private* bus connection: it never touches OBS's shared
	 * system-bus connection, and we poll the characteristic value instead of
	 * subscribing to signals, so nothing is dispatched on OBS's main thread.
	 */
	{
		char *addr = g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SYSTEM,
							     b->cancel, &err);
		if (addr) {
			b->mconn = g_dbus_connection_new_for_address_sync(
				addr,
				G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
					G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
				NULL, b->cancel, &err);
			g_free(addr);
		}
		if (!b->mconn) {
			LOG("cannot open private bus connection: %s",
			    err ? err->message : "unknown");
			if (err)
				g_error_free(err);
			b->running = 0;
			g_main_context_pop_thread_default(b->ctx);
			return NULL;
		}
	}

	ble_ensure(b);

	while (b->running)
		g_main_context_iteration(b->ctx, TRUE);

	/* cleanup */
	stop_poll(b);
	if (b->notifying && b->char_path[0]) {
		GError *e = NULL;
		GVariant *r = g_dbus_connection_call_sync(
			b->mconn, "org.bluez", b->char_path,
			"org.bluez.GattCharacteristic1", "StopNotify", NULL,
			NULL, G_DBUS_CALL_FLAGS_NONE, 1000, NULL, &e);
		if (r)
			g_variant_unref(r);
		if (e)
			g_error_free(e);
	}
	if (b->mconn) {
		g_object_unref(b->mconn);
		b->mconn = NULL;
	}

	g_main_context_pop_thread_default(b->ctx);
	return NULL;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

owon_ble_t *owon_ble_create(const char *target, owon_frame_cb frame_cb,
			    owon_status_cb status_cb, void *user)
{
	owon_ble_t *b = g_new0(owon_ble_t, 1);

	snprintf(b->target, sizeof(b->target), "%s",
		 target && *target ? target : "BDM");
	b->target_is_mac =
		(strlen(b->target) == 17 && strchr(b->target, ':') != NULL);
	b->frame_cb = frame_cb;
	b->status_cb = status_cb;
	b->user = user;
	b->ctx = g_main_context_new();
	b->cancel = g_cancellable_new();
	return b;
}

void owon_ble_start(owon_ble_t *b)
{
	if (!b || b->thread_started)
		return;
	b->running = 1;
	if (pthread_create(&b->thread, NULL, worker, b) == 0)
		b->thread_started = 1;
	else
		b->running = 0;
}

void owon_ble_destroy(owon_ble_t *b)
{
	if (!b)
		return;
	b->running = 0;
	if (b->cancel)
		g_cancellable_cancel(b->cancel);
	if (b->ctx)
		g_main_context_wakeup(b->ctx);
	if (b->thread_started)
		pthread_join(b->thread, NULL);
	if (b->cancel)
		g_object_unref(b->cancel);
	if (b->ctx)
		g_main_context_unref(b->ctx);
	g_free(b);
}
