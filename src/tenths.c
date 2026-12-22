/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Tenths as text ("-1.5" <-> -15) for the climate readings and offsets, and the
 * climate JSON (SPEC-0002). Pure C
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

int climate_json(char *buf, size_t size, const struct climate *c)
{
	char v[12];
	size_t n = 0;
	int rc;

	if (!c->ok && !c->p_ok) {
		return 0;
	}
#define PUT(...)                                                                                   \
	do {                                                                                       \
		rc = snprintf(buf + n, size - n, __VA_ARGS__);                                     \
		if (rc < 0 || (size_t)rc >= size - n) {                                            \
			return -ENOMEM;                                                            \
		}                                                                                  \
		n += rc;                                                                           \
	} while (0)
	PUT("{");
	if (c->ok) {
		climate_format(v, sizeof(v), c->t);
		PUT("\"temperature\":%s,", v);
		climate_format(v, sizeof(v), c->h);
		PUT("\"humidity\":%s,", v);
	}
	if (c->p_ok) {
		climate_format(v, sizeof(v), c->p);
		PUT("\"pressure\":%s,", v);
	}
#undef PUT
	buf[n - 1] = '}'; /* the last comma */
	return (int)n;
}
