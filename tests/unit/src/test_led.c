/* SPDX-License-Identifier: Apache-2.0 */
/*
 * LED math: output (gamma, brightness, cap), color fades, and every effect on
 * strips of 1, 2, 8 and 300 LEDs. Run with ASan/UBSan, so an index past the
 * strip or a division by zero fails here, not on the board.
 */
#include <zephyr/ztest.h>

#include "led_fx.h"
#include "progress.h"

static struct fx f;
static const uint32_t lengths[] = {1, 2, 3, 8, 60, LED_COUNT_MAX};

ZTEST(led, test_out)
{
	zassert_equal(fx_out(255, 255, 255, 100), 255);
	zassert_equal(fx_out(0, 255, 255, 100), 0);
	zassert_equal(fx_out(255, 255, 0, 100), 0, "brightness 0 is off");
	zassert_equal(fx_out(255, 0, 255, 100), 0, "effect level 0 is off");
	zassert_equal(fx_out(255, 255, 255, 30), 77, "the cap limits the output, 30 % of 255");
	zassert_equal(fx_out(255, 255, 255, 1), 3);
	zassert_equal(fx_out(255, 255, 1, 100), 1, "the dimmest level stays lit");
	zassert_equal(fx_out(255, 255, 1, 1), 1, "even under a 1 % cap");
	for (uint8_t cap = 1; cap <= 100; cap++) {
		uint8_t last = 0;

		for (int c = 0; c < 256; c++) {
			uint8_t o = fx_out((uint8_t)c, 255, 255, cap);

			zassert_true(o >= last, "cap %u: output fell at %d", cap, c);
			zassert_true(o <= (255 * cap + 99) / 100, "cap %u exceeded at %d", cap, c);
			zassert_equal(o == 0, c == 0, "cap %u: off only at 0 (%d)", cap, c);
			last = o;
		}
	}
}

ZTEST(led, test_blend)
{
	const struct shown red = {255, 0, 0, 255}, blue = {0, 0, 255, 255};
	const struct shown black = {0, 0, 0, 0}, white = {255, 255, 255, 255};
	struct led_rgb c;

	c = fx_blend(&red, &blue, 0);
	zassert_true(c.r == 255 && c.g == 0 && c.b == 0);
	c = fx_blend(&red, &blue, 1024);
	zassert_true(c.r == 0 && c.g == 0 && c.b == 255);
	c = fx_blend(&red, &blue, 512);
	zassert_true(c.r > 200 && c.b > 200 && c.g == 0, "through magenta, not a dark mix");
	c = fx_blend(&black, &red, 512);
	zassert_true(c.g == 0 && c.b == 0 && c.r > 100, "from black: the target's hue");
	c = fx_blend(&white, &red, 512);
	zassert_true(c.r == 255 && c.g == c.b && c.g > 0 && c.g < 255, "grey takes the hue");
	zassert_equal(fx_lerp8(0, 255, 512), 127);
	zassert_equal(fx_lerp8(255, 0, 1024), 0);
}

/* Every effect, every length: frames over `ms` of effect time in TICK steps. */
static void run(uint8_t effect, uint32_t n, uint32_t from_ms, uint32_t ms)
{
	const struct shown base = {200, 100, 50, 255};

	memset(&f, 0, sizeof(f));
	f.rng = 0x12345678;
	f.n = n;
	f.effect = effect;
	f.prog = 425;
	fx_reset(&f);
	memset(f.heat + n, 0xee, sizeof(f.heat) - n); /* past the strip: must stay */
	for (uint32_t t = from_ms; t <= from_ms + ms; t += FX_TICK_MS * 7 + 3) {
		f.t = t;
		fx_frame(&f);
		for (size_t p = 0; p < n; p++) {
			struct led_rgb c;
			uint8_t level;

			fx_pixel(&f, p, t, &base, &c, &level);
		}
		for (int m = 0; m < FX_METEORS; m++) {
			zassert_true(f.meteor[m] < (int32_t)n, "fx %u n %u: meteor at %d", effect,
				     n, f.meteor[m]);
		}
		zassert_true(f.head < n, "fx %u n %u: head %u", effect, n, f.head);
	}
	for (size_t p = n; p < LED_COUNT_MAX; p++) {
		zassert_equal(f.heat[p], 0xee, "fx %u n %u wrote heat[%zu]", effect, n, p);
	}
}

ZTEST(led, test_every_effect_every_length)
{
	for (uint8_t e = 0; e < FX_COUNT; e++) {
		for (size_t i = 0; i < ARRAY_SIZE(lengths); i++) {
			run(e, lengths[i], 0, 20000);
			run(e, lengths[i], UINT32_MAX - 20000, 19000); /* clock near wrap */
		}
	}
}

ZTEST(led, test_sunrise_ends_bright)
{
	const struct shown base = {0};
	struct led_rgb c0, c1;
	uint8_t l0, l1;

	f.n = 8;
	f.effect = FX_SUNRISE;
	fx_pixel(&f, 0, 0, &base, &c0, &l0);
	fx_pixel(&f, 0, FX_DAWN_MS, &base, &c1, &l1);
	zassert_true(l0 < 20 && c0.r == 255 && c0.g < 20, "starts deep red, dim");
	zassert_equal(l1, 255);
	zassert_true(c1.g > 150, "ends warm white");
	f.effect = FX_SUNSET;
	fx_pixel(&f, 0, FX_DAWN_MS, &base, &c1, &l1);
	zassert_equal(l1, 0, "Sunset ends dark");
}

ZTEST(led, test_progress_pixels)
{
	const struct shown base = {0, 80, 255, 255};
	struct led_rgb c;
	uint8_t level;

	f.n = 8;
	f.effect = FX_PROGRESS;
	f.prog = PROGRESS_MAX;
	for (size_t p = 0; p < 8; p++) {
		fx_pixel(&f, p, 1234, &base, &c, &level);
		zassert_equal(level, 255, "100 %%: all lit, no pulse");
		zassert_true(c.g == 80 && c.b == 255, "in the chosen color");
	}
	f.prog = 999; /* 99.9 %: the last LED pulses below full */
	uint8_t lo = 255, hi = 0;

	for (uint32_t t = 0; t < 3000; t += 10) {
		fx_pixel(&f, 7, t, &base, &c, &level);
		lo = MIN(lo, level);
		hi = MAX(hi, level);
	}
	zassert_true(hi < 255 && lo < hi / 2, "head pulses: %u..%u", lo, hi);
	f.n = 1;
	f.prog = 500;
	fx_pixel(&f, 0, 0, &base, &c, &level);
	zassert_true(level > 0 && level < 128, "one LED: half, pulsing (%u)", level);
}

ZTEST_SUITE(led, NULL, NULL, NULL, NULL, NULL);

ZTEST(led, test_flash)
{
	zassert_equal(fx_flash_parse("short"), FX_FLASH_SHORT_MS);
	zassert_equal(fx_flash_parse("long"), FX_FLASH_LONG_MS);
	zassert_equal(fx_flash_parse("Short"), -EINVAL);
	zassert_equal(fx_flash_parse(""), -EINVAL);
	zassert_equal(fx_flash_parse("shortx"), -EINVAL);

	zassert_equal(fx_flash_lit(0, 2000), 1, "starts lit");
	zassert_equal(fx_flash_lit(FX_FLASH_HALF_MS - 1, 2000), 1);
	zassert_equal(fx_flash_lit(FX_FLASH_HALF_MS, 2000), 0);
	zassert_equal(fx_flash_lit(2 * FX_FLASH_HALF_MS, 2000), 1);
	zassert_equal(fx_flash_lit(1999, 2000), 0);
	zassert_equal(fx_flash_lit(2000, 2000), -1, "over at its length");
	zassert_equal(fx_flash_lit(UINT32_MAX, 2000), -1);
	zassert_equal(fx_flash_lit(0, 0), -1, "a zero flash is over at once");
	/* 2 s blinks twice, 10 s ten times */
	for (uint32_t ms = FX_FLASH_SHORT_MS; ms <= FX_FLASH_LONG_MS; ms += 8000) {
		int lit = 0, last = 0;

		for (uint32_t t = 0; fx_flash_lit(t, ms) >= 0; t += 10) {
			int now = fx_flash_lit(t, ms);

			lit += now && !last;
			last = now;
		}
		zassert_equal(lit, ms / 1000, "%u ms: %d blinks", ms, lit);
	}
}
