/* SPDX-License-Identifier: Apache-2.0 */
/* Tenths as text: the climate offsets typed on the page and in the shell. */
#include <errno.h>
#include <string.h>
#include <zephyr/ztest.h>

#include "app.h"

ZTEST(tenths, test_parse)
{
	static const struct {
		const char *s;
		int32_t v;
	} ok[] = {{"0", 0}, {"1.5", 15}, {"-1.5", -15}, {"+2", 20}, {"3.", 30}, {"-0.1", -1},
		  {"10", 100}, {"-10.0", -100}};
	static const char *const bad[] = {"", "-", ".", "1.55", "1..5", "a", "1 ", "1e1",
					  "1234567"};
	int32_t v;

	for (size_t i = 0; i < ARRAY_SIZE(ok); i++) {
		zassert_ok(climate_parse_tenths(ok[i].s, -100, 100, &v), "%s", ok[i].s);
		zassert_equal(v, ok[i].v, "%s", ok[i].s);
	}
	for (size_t i = 0; i < ARRAY_SIZE(bad); i++) {
		zassert_equal(climate_parse_tenths(bad[i], -100, 100, &v), -EINVAL, "'%s'",
			      bad[i]);
	}
	zassert_equal(climate_parse_tenths(NULL, -100, 100, &v), -EINVAL);
	zassert_equal(climate_parse_tenths("10.1", -100, 100, &v), -ERANGE);
	zassert_equal(climate_parse_tenths("-10.1", -100, 100, &v), -ERANGE);
}

ZTEST(tenths, test_format)
{
	char b[12];

	climate_format(b, sizeof(b), 215);
	zassert_str_equal(b, "21.5");
	climate_format(b, sizeof(b), -5);
	zassert_str_equal(b, "-0.5", "the sign stays below one degree");
	climate_format(b, sizeof(b), 0);
	zassert_str_equal(b, "0.0");
}

/* SPEC-0002: <base>/climate carries the readings there are. */
ZTEST(tenths, test_climate_json_every_combination)
{
	char b[96];
	struct climate c = {.ok = true, .t = 215, .h = 452};

	zassert_equal(climate_json(b, sizeof(b), &c), (int)strlen(b));
	zassert_str_equal(b, "{\"temperature\":21.5,\"humidity\":45.2}", "SHT3x payload unchanged");

	c.p_ok = true;
	c.p = 10132;
	climate_json(b, sizeof(b), &c);
	zassert_str_equal(b, "{\"temperature\":21.5,\"humidity\":45.2,\"pressure\":1013.2}");

	c.ok = false;
	climate_json(b, sizeof(b), &c);
	zassert_str_equal(b, "{\"pressure\":1013.2}");

	c.p_ok = false;
	zassert_equal(climate_json(b, sizeof(b), &c), 0, "nothing to publish");
}

ZTEST(tenths, test_climate_json_too_small_buffer)
{
	char b[8];
	struct climate c = {.ok = true, .t = 215, .h = 452, .p_ok = true, .p = 10132};

	zassert_equal(climate_json(b, sizeof(b), &c), -ENOMEM);
}

ZTEST_SUITE(tenths, NULL, NULL, NULL, NULL, NULL);
