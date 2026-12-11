/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/ztest.h>

#include "progress.h"

static int parse(const char *s, uint16_t *out)
{
	return progress_parse(s, strlen(s), out);
}

ZTEST(progress, test_level)
{
	for (int p = 0; p < 8; p++) {
		zassert_equal(progress_level(p, 8, 0), 0);
		zassert_equal(progress_level(p, 8, 1000), 255);
		zassert_equal(progress_level(p, 8, 500), p < 4 ? 255 : 0); /* 4 of 8 full */
	}
	/* 30 % of 8 is 2.4 LEDs: two full, the third at 0.4 */
	zassert_equal(progress_level(1, 8, 300), 255);
	zassert_equal(progress_level(2, 8, 300), 102);
	zassert_equal(progress_level(3, 8, 300), 0);
	zassert_equal(progress_level(0, 1, 250), 63);
	zassert_equal(progress_level(0, 8, 5000), 255, "clamped");
}

ZTEST(progress, test_level_never_drops)
{
	unsigned int last = 0;

	for (unsigned int t = 0; t <= PROGRESS_MAX; t++) {
		unsigned int sum = 0;

		for (int p = 0; p < 300; p++) {
			sum += progress_level(p, 300, t);
		}
		zassert_true(sum >= last, "total fell at %u", t);
		last = sum;
	}
}

ZTEST(progress, test_head)
{
	zassert_equal(progress_head(8, 0), -1, "empty: no head");
	zassert_equal(progress_head(8, 1000), -1, "full: no head, so 99.9 % differs");
	zassert_equal(progress_head(8, 999), 7);
	zassert_equal(progress_head(8, 300), 2);
	zassert_equal(progress_head(8, 500), 3);
	zassert_equal(progress_head(8, 1), 0);
	zassert_equal(progress_head(1, 500), 0);
	zassert_equal(progress_head(300, 999), 299);
}

ZTEST(progress, test_parse)
{
	static const char *const bad[] = {"100.1", "101", "-1", "", ".5", "5.", "abc", "1e2",
					  "99999999999"};
	uint16_t v;

	zassert_ok(parse("42", &v));
	zassert_equal(v, 420);
	zassert_ok(parse("42.5", &v));
	zassert_equal(v, 425);
	zassert_ok(parse("42.57", &v));
	zassert_equal(v, 425);
	zassert_ok(parse("0", &v));
	zassert_equal(v, 0);
	zassert_ok(parse("100.0", &v));
	zassert_equal(v, 1000);
	for (size_t i = 0; i < ARRAY_SIZE(bad); i++) {
		zassert_equal(parse(bad[i], &v), -EINVAL, "accepted '%s'", bad[i]);
	}
}

ZTEST(progress, test_format)
{
	char b[8];

	progress_format(b, sizeof(b), 425);
	zassert_str_equal(b, "42.5");
	progress_format(b, sizeof(b), 1000);
	zassert_str_equal(b, "100");
	progress_format(b, sizeof(b), 0);
	zassert_str_equal(b, "0");
}

ZTEST_SUITE(progress, NULL, NULL, NULL, NULL, NULL);
