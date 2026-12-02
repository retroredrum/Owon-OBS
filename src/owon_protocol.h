/*
 * owon_protocol.h
 *
 * Owon BLE multimeter frame decoding.
 * Faithful port of the decoding logic from IgrekLg/Owon-Multimeters
 * (code/decode_only.c, code/owon_multi_cli.c).
 *
 * This file has no dependency on OBS or on any external library.
 */
#ifndef OWON_PROTOCOL_H
#define OWON_PROTOCOL_H

#include <stdint.h>
#include <stddef.h>

/* A BLE notification payload from the Owon B35T+/B41T+/CM2100B/OW18E is 6 bytes. */
#define OWON_FRAME_LEN 6

/* Non-numeric flags. */
#define OWON_INF_OPEN (-32767)

typedef struct owon_measurement {
	int function;       /* raw function nibble (see OWON_MODE_*) */
	int scale;          /* raw scale */
	int decimal;        /* number of decimals to insert */
	int measurement;    /* raw signed value */
	int is_open;        /* true when the meter reports an open/overload */

	uint16_t mode;      /* status word (bytes 2-3) */
	int low_battery;    /* mode bit 3 ("Bat") */
	int auto_range;     /* mode bit 2 ("AUTO") */
	int hold;           /* mode bit 0 */
	int rel;            /* mode bit 1 */
	int min;            /* mode bit 4 */
	int max;            /* mode bit 5 */
	int ol_flag;        /* mode bit 6 */
	int maxmin;         /* mode bit 7 */

	char value[24];     /* formatted numeric part, e.g. "-0.01", "2.390", "OL" */
	char unit[24];      /* unit / mode, e.g. "K Ohms", "DC V", "Hz" */
	char display[56];   /* convenience: "2.390 K Ohms" */
} owon_measurement;

/* Owon function codes. */
enum {
	OWON_MODE_DC_VOLTS   = 0x00,
	OWON_MODE_AC_VOLTS   = 0x01,
	OWON_MODE_DC_AMPS    = 0x02,
	OWON_MODE_AC_AMPS    = 0x03,
	OWON_MODE_OHMS       = 0x04,
	OWON_MODE_CAPACITANCE= 0x05,
	OWON_MODE_FREQUENCY  = 0x06,
	OWON_MODE_PERCENT    = 0x07,
	OWON_MODE_TEMP_C     = 0x08,
	OWON_MODE_TEMP_F     = 0x09,
	OWON_MODE_DIODE      = 0x0a,
	OWON_MODE_CONTINUITY = 0x0b,
	OWON_MODE_HFE        = 0x0c,
	OWON_MODE_NCV        = 0x0d,
};

/*
 * Decode a 6-byte Owon frame into a measurement.
 * Returns 0 on success, -1 if the frame is too short.
 */
int owon_decode(const uint8_t *bytes, size_t len, owon_measurement *out);

/*
 * Return a human readable unit/mode string for a function/scale combination.
 * (Mirrors funct_to_string() from the reference implementation.)
 */
void owon_unit_string(char *dst, size_t dst_len, int function, int scale,
		      int measurement, int is_open);

#endif /* OWON_PROTOCOL_H */
