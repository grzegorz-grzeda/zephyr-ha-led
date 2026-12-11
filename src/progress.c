/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <stdio.h>

#include "progress.h"

uint8_t progress_level(uint32_t p, uint32_t n, uint32_t tenths)
{
	if (tenths > PROGRESS_MAX) {
		tenths = PROGRESS_MAX;
	}
	/* Bar end and this LED's start, in thousandths of an LED. */
	uint32_t end = tenths * n, start = p * 1000U;

	if (end <= start) {
		return 0;
	}
	uint32_t cover = end - start;

	return cover >= 1000U ? 255 : (uint8_t)(cover * 255U / 1000U);
}

int progress_head(uint32_t n, uint32_t tenths)
{
	if (tenths == 0 || tenths >= PROGRESS_MAX || n == 0) {
		return -1;
	}
	return (int)((tenths * n - 1U) / 1000U);
}

int progress_parse(const char *s, size_t len, uint16_t *out)
{
	uint32_t whole = 0, tenth = 0;
	size_t i = 0, digits = 0;

	for (; i < len && s[i] >= '0' && s[i] <= '9'; i++, digits++) {
		whole = whole * 10 + (uint32_t)(s[i] - '0');
		if (whole > 100) {
			return -EINVAL;
		}
	}
	if (digits == 0) {
		return -EINVAL;
	}
	if (i < len && s[i] == '.') {
		size_t f = ++i;

		for (; i < len && s[i] >= '0' && s[i] <= '9'; i++) {
			if (i == f) {
				tenth = (uint32_t)(s[i] - '0');
			}
		}
		if (i == f) {
			return -EINVAL; /* "5." */
		}
	}
	if (i != len || whole * 10 + tenth > PROGRESS_MAX) {
		return -EINVAL;
	}
	*out = (uint16_t)(whole * 10 + tenth);
	return 0;
}

int progress_format(char *buf, size_t size, uint16_t tenths)
{
	return tenths % 10 ? snprintf(buf, size, "%u.%u", tenths / 10, tenths % 10)
			   : snprintf(buf, size, "%u", tenths / 10);
}
