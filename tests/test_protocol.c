/*
 * test_protocol.c — unit tests for owon_decode().
 * Values taken from IgrekLg/Owon-Multimeters README / decode_only.c.
 * Build: see Makefile (`make test`).
 */
#include "../src/owon_protocol.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;

static void check(const char *name, const uint8_t *bytes, const char *expect)
{
	owon_measurement m;
	int rc = owon_decode(bytes, OWON_FRAME_LEN, &m);
	if (rc != 0) {
		printf("FAIL %-22s decode error\n", name);
		failures++;
		return;
	}
	if (strcmp(m.display, expect) != 0) {
		printf("FAIL %-22s got \"%s\" expected \"%s\"\n", name,
		       m.display, expect);
		failures++;
		return;
	}
	printf("ok   %-22s %-16s (fn=%d scale=%d dec=%d val=%d)\n", name,
	       m.display, m.function, m.scale, m.decimal, m.measurement);
}

int main(void)
{
	/* ow18e, from README debug example */
	const uint8_t ow18e_2390[] = { 0x2b, 0xf1, 0x04, 0x00, 0x56, 0x09 };
	/* ow18e, 22.23 K Ohms */
	const uint8_t ow18e_2223[] = { 0x2a, 0xf1, 0x04, 0x00, 0xaf, 0x08 };
	/* decode_only.c comment: 45.11 Ohms */
	const uint8_t ohms_4511[] = { 0x22, 0xf1, 0x04, 0x00, 0x9f, 0x11 };
	/* live capture: Ohms range, open probes => OL */
	const uint8_t live[] = { 0x37, 0xf1, 0x04, 0x00, 0x00, 0x00 };
	/* 22.23 K Ohms with the low-battery flag set (mode bit 3) */
	const uint8_t lowbat[] = { 0x2a, 0xf1, 0x0c, 0x00, 0xaf, 0x08 };
	/* captured modes from the user's meter */
	const uint8_t dc_ua[] = { 0x91, 0xf0, 0x04, 0x00, 0x01, 0x00 };
	const uint8_t dc_ma[] = { 0x9a, 0xf0, 0x04, 0x00, 0x00, 0x00 };
	const uint8_t dc_a[] = { 0xa3, 0xf0, 0x04, 0x00, 0x00, 0x00 };
	const uint8_t temp_c[] = { 0x20, 0xf2, 0x00, 0x00, 0x15, 0x00 };
	const uint8_t hfe[] = { 0x20, 0xf3, 0x00, 0x00, 0x91, 0x00 };
	const uint8_t hz[] = { 0xa2, 0xf1, 0x04, 0x00, 0x8e, 0x13 };
	const uint8_t pct[] = { 0xe1, 0xf1, 0x00, 0x00, 0xf6, 0x01 };
	const uint8_t dc_mv[] = { 0x1a, 0xf0, 0x04, 0x00, 0x0e, 0x00 };
	const uint8_t ovl_cont[] = { 0xe7, 0xf2, 0x00, 0x00, 0x00, 0x00 };
	owon_measurement mm;

	check("ow18e 2.390 K Ohms", ow18e_2390, "2.390 K Ohms");
	check("ow18e 22.23 K Ohms", ow18e_2223, "22.23 K Ohms");
	check("45.11 Ohms", ohms_4511, "45.11 Ohms");
	check("live OL Ohms Open", live, "OL Ohms Open");
	check("DC 000.1 uA", dc_ua, "000.1 DC uA");
	check("DC 00.00 mA", dc_ma, "00.00 DC mA");
	check("DC 0.000 A", dc_a, "0.000 DC A");
	check("TEMP 0021 Deg C", temp_c, "0021 Deg C");
	check("hFE 0145 HFE", hfe, "0145 HFE");
	check("50.06 Hz", hz, "50.06 Hz");
	check("050.2 %", pct, "050.2 %");
	check("00.14 DC mV", dc_mv, "00.14 DC mV");
	check("OL Continuity Open", ovl_cont, "OL Continuity Open");

	if (owon_decode(ow18e_2223, 6, &mm) == 0 && mm.low_battery) {
		printf("FAIL battery flag should be clear in ow18e frame\n");
		failures++;
	} else {
		printf("ok   battery flag clear (mode=0x%04x)\n", mm.mode);
	}
	if (owon_decode(lowbat, 6, &mm) == 0 && !mm.low_battery) {
		printf("FAIL battery flag should be set (mode=0x%04x)\n",
		       mm.mode);
		failures++;
	} else {
		printf("ok   battery flag set (mode=0x%04x)\n", mm.mode);
	}

	if (owon_decode(live, 3, NULL) != -1) {
		printf("FAIL short frame should be rejected\n");
		failures++;
	}

	printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "PASSED",
	       failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
