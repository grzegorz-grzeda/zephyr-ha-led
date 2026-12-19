/* SPDX-License-Identifier: Apache-2.0 */
/*
 * ISSUE-0009 review: led.c reads app/led_count, which a Field save (HTTP, shell, SMP thread)
 * may change under the frame code. led_count_used() is the count the frame code uses: always
 * 1..LED_COUNT_MAX, so the pixel loops never pass the strip (pixels[LED_COUNT_MAX]).
 */
#include <zephyr/ztest.h>

#include "led_fx.h"

ZTEST(led_count, test_zero_uses_one_led)
{
	zassert_equal(led_count_used(0), 1);
}

ZTEST(led_count, test_past_the_strip_uses_the_whole_strip)
{
	zassert_equal(led_count_used(LED_COUNT_MAX + 1), LED_COUNT_MAX);
	zassert_equal(led_count_used(511), LED_COUNT_MAX);
	zassert_equal(led_count_used(UINT16_MAX), LED_COUNT_MAX);
}

ZTEST(led_count, test_in_range_is_unchanged)
{
	static const uint16_t v[] = {1, 2, 60, LED_COUNT_MAX - 1, LED_COUNT_MAX};

	for (size_t i = 0; i < ARRAY_SIZE(v); i++) {
		zassert_equal(led_count_used(v[i]), v[i], "%u", v[i]);
	}
}

ZTEST_SUITE(led_count, NULL, NULL, NULL, NULL, NULL);
