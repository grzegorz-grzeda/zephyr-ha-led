/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Tenths as text ("-1.5" <-> -15) for the climate readings and offsets. Pure C
 * (no kernel calls), so the unit tests build it for native_sim.
 */
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#include "app.h"

int climate_format(char *buf, size_t size, int32_t tenths_val)
{
	return snprintf(buf, size, "%s%d.%d", tenths_val < 0 ? "-" : "", abs(tenths_val) / 10,
			abs(tenths_val) % 10);
}

int climate_parse_tenths(const char *s, int32_t min, int32_t max, int32_t *out)
{
	const char *p = s;
	bool neg = false;
	int32_t v = 0;
	int digits = 0, frac = -1;

	if (!s || !*s) {
		return -EINVAL;
	}
	if (*p == '-' || *p == '+') {
		neg = *p++ == '-';
	}
	for (; *p; p++) {
		if (*p == '.' && frac < 0) {
			frac = 0;
		} else if (*p >= '0' && *p <= '9' && frac < 1 && digits < 6) {
			v = v * 10 + (*p - '0');
			digits++;
			frac = frac < 0 ? -1 : frac + 1;
		} else {
			return -EINVAL;
		}
	}
	if (!digits) {
		return -EINVAL;
	}
	v = frac == 1 ? v : v * 10; /* no or empty fraction: whole units */
	v = neg ? -v : v;
	if (v < min || v > max) {
		return -ERANGE;
	}
	*out = v;
	return 0;
}
