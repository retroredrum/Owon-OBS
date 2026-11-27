/*
 * owon_ble.h
 *
 * Minimal BlueZ (org.bluez) GATT client for Owon BLE multimeters.
 * Talks to the system D-Bus, no root privileges required.
 *
 * No dependency on OBS. Depends only on GIO (already used by OBS).
 */
#ifndef OWON_BLE_H
#define OWON_BLE_H

#include <stddef.h>
#include <stdint.h>

typedef struct owon_ble owon_ble_t;

/* Called for every notification payload (6 bytes for Owon meters). */
typedef void (*owon_frame_cb)(const uint8_t *bytes, size_t len, void *user);

/* Called when the connection state changes (1 = connected, 0 = offline). */
typedef void (*owon_status_cb)(int connected, void *user);

/* Optional log sink. If unset, messages go to stderr. */
typedef void (*owon_ble_log_cb)(const char *msg);
void owon_ble_set_log_cb(owon_ble_log_cb cb);

/*
 * Create a client. `target` is either a Bluetooth address
 * ("00:35:FF:DB:8A:18") or a device name ("BDM").
 */
owon_ble_t *owon_ble_create(const char *target, owon_frame_cb frame_cb,
			    owon_status_cb status_cb, void *user);

/* Start the worker thread (non-blocking). */
void owon_ble_start(owon_ble_t *ble);

/* Stop the worker thread, join it and free everything. */
void owon_ble_destroy(owon_ble_t *ble);

#endif /* OWON_BLE_H */
