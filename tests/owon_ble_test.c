/*
 * owon_ble_test.c — standalone BLE + protocol smoke test.
 *
 * Usage: owon_ble_test [MAC-or-name]     (default: BDM)
 * Runs for ~20 s and prints decoded measurements.
 */
#include "../src/owon_ble.h"
#include "../src/owon_protocol.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void on_frame(const uint8_t *bytes, size_t len, void *user)
{
	owon_measurement m;
	char hex[64];
	size_t i;
	time_t t = time(NULL);
	struct tm *tm = localtime(&t);

	(void)user;

	if (owon_decode(bytes, len, &m) != 0)
		return;

	hex[0] = '\0';
	for (i = 0; i < len && i < 12; i++)
		snprintf(hex + strlen(hex), sizeof(hex) - strlen(hex), "%02x%s",
			 bytes[i], i + 1 < len ? " " : "");

	printf("%02d:%02d:%02d  %-18s  [%s]\n", tm->tm_hour, tm->tm_min,
	       tm->tm_sec, m.display, hex);
	fflush(stdout);
}

static void on_status(int connected, void *user)
{
	(void)user;
	printf("** status: %s\n", connected ? "connected" : "offline");
	fflush(stdout);
}

int main(int argc, char **argv)
{
	const char *target = argc > 1 ? argv[1] : "BDM";
	int secs = argc > 2 ? atoi(argv[2]) : 20;
	owon_ble_t *ble = owon_ble_create(target, on_frame, on_status, NULL);

	printf("Connecting to '%s' for %d s (Ctrl-C to stop)...\n", target,
	       secs);
	owon_ble_start(ble);

	sleep(secs);
	owon_ble_destroy(ble);
	printf("done.\n");
	return 0;
}
