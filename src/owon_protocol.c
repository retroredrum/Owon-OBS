/*
 * owon_protocol.c
 *
 * Owon BLE multimeter frame decoding.
 * Faithful port of code/decode_only.c and code/owon_multi_cli.c from
 * IgrekLg/Owon-Multimeters. No external dependencies.
 */
#include "owon_protocol.h"

#include <stdio.h>
#include <string.h>

void owon_unit_string(char *dst, size_t dst_len, int function, int scale,
		      int measurement)
{
	const char *s = "???";

	switch (function) {
	case OWON_MODE_DC_VOLTS:
		if (scale == 3)      s = "DC mV";
		else if (scale == 4) s = "DC V";
		else                 s = "??DC V";
		break;
	case OWON_MODE_AC_VOLTS:
		if (scale == 4)      s = "AC V";
		else if (scale == 3) s = "AC mV";
		else                 s = "??AC V";
		break;
	case OWON_MODE_AC_AMPS:
		if (scale == 2)      s = "AC uA";
		else if (scale == 3) s = "AC mA";
		else if (scale == 4) s = "AC A";
		else                 s = "??AC A";
		break;
	case OWON_MODE_DC_AMPS:
		if (scale == 2)      s = "DC uA";
		else if (scale == 3) s = "DC mA";
		else if (scale == 4) s = "DC A";
		else                 s = "??DC A";
		break;
	case OWON_MODE_NCV:
		s = "NCV";
		break;
	case OWON_MODE_OHMS:
		if (measurement == OWON_INF_OPEN)
			s = "Ohms Open";
		else if (scale == 4) s = "Ohms";
		else if (scale == 5) s = "K Ohms";
		else if (scale == 6) s = "M Ohms";
		else                 s = "??Ohms";
		break;
	case OWON_MODE_CAPACITANCE:
		if (scale == 1)      s = "nF";
		else if (scale == 2) s = "uF";
		else                 s = "??Farads";
		break;
	case OWON_MODE_DIODE:
		s = (measurement == OWON_INF_OPEN) ? "Diode Open" : "Diode";
		break;
	case OWON_MODE_CONTINUITY:
		s = (measurement == OWON_INF_OPEN) ? "Continuity Open"
						   : "Continuity Closed";
		break;
	case OWON_MODE_FREQUENCY:
		s = "Hz";
		break;
	case OWON_MODE_PERCENT:
		s = "%";
		break;
	case OWON_MODE_TEMP_C:
		s = "Deg C";
		break;
	case OWON_MODE_TEMP_F:
		s = "Deg F";
		break;
	case OWON_MODE_HFE:
		s = "HFE";
		break;
	default:
		s = "???";
		break;
	}

	snprintf(dst, dst_len, "%s", s);
}

int owon_decode(const uint8_t *d, size_t len, owon_measurement *out)
{
	uint16_t r0;
	char tmp[16];
	char fixed[24];
	int tlen, tv, fv;

	if (!d || !out || len < OWON_FRAME_LEN)
		return -1;

	memset(out, 0, sizeof(*out));

	/* bytes -> 3 little-endian 16-bit words */
	r0 = (uint16_t)((d[1] << 8) | d[0]);

	out->function = (r0 >> 6) & 0x0f;
	out->scale    = (r0 >> 3) & 0x07;
	out->decimal  = r0 & 0x07;

	{
		int m = (d[5] << 8) | d[4];
		if (m >= 0x7fff)
			m = -1 * (m & 0x7fff);
		out->measurement = m;
	}

	/* status word: bytes 2-3 (HOLD, REL, AUTO, Bat, MIN, MAX, OL, MAXMIN) */
	out->mode = (uint16_t)((d[3] << 8) | d[2]);
	out->hold = (out->mode & 0x0001) ? 1 : 0;
	out->rel = (out->mode & 0x0002) ? 1 : 0;
	out->auto_range = (out->mode & 0x0004) ? 1 : 0;
	out->low_battery = (out->mode & 0x0008) ? 1 : 0;
	out->min = (out->mode & 0x0010) ? 1 : 0;
	out->max = (out->mode & 0x0020) ? 1 : 0;
	out->ol_flag = (out->mode & 0x0040) ? 1 : 0;
	out->maxmin = (out->mode & 0x0080) ? 1 : 0;

	/*
	 * "open" is reported two ways: the reference uses measurement == -32767,
	 * while the B41T protocol marks it with decimal (magnitude) == 0b111.
	 */
	out->is_open =
		(out->measurement == OWON_INF_OPEN) || (out->decimal == 0x07);

	/* numeric string with the decimal point inserted */
	tlen = snprintf(tmp, sizeof(tmp), "%04d", out->measurement);
	if (tlen < 0)
		tlen = 0;

	fv = 0;
	for (tv = 0; tv < tlen && fv < (int)sizeof(fixed) - 1; tv++) {
		if (tv == (tlen - out->decimal) && fv < (int)sizeof(fixed) - 2)
			fixed[fv++] = '.';
		fixed[fv++] = tmp[tv];
	}
	fixed[fv] = '\0';

	if (out->is_open)
		snprintf(out->value, sizeof(out->value), "OL");
	else
		snprintf(out->value, sizeof(out->value), "%s", fixed);

	owon_unit_string(out->unit, sizeof(out->unit), out->function, out->scale,
			 out->measurement);

	snprintf(out->display, sizeof(out->display), "%s %s", out->value,
		 out->unit);

	return 0;
}
