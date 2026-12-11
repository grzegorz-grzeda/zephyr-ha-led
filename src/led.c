/* SPDX-License-Identifier: Apache-2.0 */
/*
 * LED strip: color, brightness, output cap, effects and transitions.
 *
 * A command sets the target state. The displayed color and brightness fade
 * from what is shown now to the target over the transition time: the color
 * through HSV (the short way round the hue wheel, so red → blue passes
 * magenta, not a dark mix), the brightness linearly. Effects shape each pixel
 * on top of that, on their own clock scaled by the effect speed (app/fx_speed);
 * app/fx_reverse runs them from the other end. Gamma correction maps the result to LED duty, so equal
 * steps look equal; the output cap applies after it, on the physical output.
 * The effects themselves are in led_fx.c. A delayed work item renders every FX_TICK_MS while an effect runs or a fade
 * is in progress, and stops after.
 *
 * Progress is a bar: the share of the strip that matches the progress is lit
 * in the color, the LED at its edge partly (progress.c). A new value slides
 * the bar there over PROG_MS. Below 100 % the head LED pulses, so nearly done
 * and done look different; empty or full, no frames run.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/led_strip.h>
#include <zephyr/drivers/pinctrl.h>
#include <zephyr/dt-bindings/pinctrl/esp32c6-gpio-sigmap.h>
#include <zephyr/logging/log.h>
#include <zephyr/random/random.h>
#include <zephyr/settings/settings.h>
#include <zephyr/shell/shell.h>

#include "app.h"
#include "led_fx.h"
#include "progress.h"

LOG_MODULE_REGISTER(led, LOG_LEVEL_INF);

#define STRIP_NODE DT_ALIAS(led_strip)
#define STRIP_LEN  DT_PROP(STRIP_NODE, chain_length)
#define PROG_MS    400 /* Progress: a new value slides there this long */

/*
 * The data pin is chosen at runtime (app/led_pin): devicetree routes the I2S
 * data to the board's LED (GPIO8), route() moves it through the GPIO matrix.
 * Free pins only: no strapping (4, 5, 9, 15), I2C (6, 7), USB (12, 13),
 * UART0 (16, 17), relays (18-21) or flash (24-30) pins.
 */
#define BOARD_LED_PIN 8
static const uint8_t pins[] = {BOARD_LED_PIN, 22, 0, 1, 2, 3, 10, 11, 23};
static const struct device *const gpio0 = DEVICE_DT_GET(DT_NODELABEL(gpio0));
static uint8_t pin_now = BOARD_LED_PIN;

/* The driver always sends chain-length pixels; those past app/led_count stay dark. */
BUILD_ASSERT(STRIP_LEN == LED_COUNT_MAX, "chain-length must match LED_COUNT_MAX");
#define N ((size_t)app_cfg.led_count)


static const char *const fx_names[FX_COUNT] = {
	"None", "Rainbow", "Breathe", "Chase", "Fire", "Candle", "Strobe", "Twinkle",
	"Comet", "Theater", "Scanner", "Wipe", "Meteor rain", "Color cycle", "Aurora",
	"Gradient", "Lava", "Sunrise", "Sunset", "Police", "Sparkle", "Heartbeat",
	"Progress",
};



static const struct device *const strip = DEVICE_DT_GET(STRIP_NODE);
static struct led_rgb pixels[STRIP_LEN];
static struct led_state state = {.brightness = 255, .r = 255, .g = 255, .b = 255};
static struct shown from, to;
static int64_t fade_start, last_frame;
/* Effect clock: ms since the effect started, scaled by app/fx_speed. */
static struct fx fx;
static bool sunset_done;
/* Progress bar: slides from prog_from to state.progress, from prog_start. */
static uint16_t prog_from;
static int64_t prog_start;
static uint32_t fade_ms;
/* Flash: `flash_look` blinks over everything until flash_start + flash_ms. */
static struct shown flash_look;
static int64_t flash_start;
static uint32_t flash_ms;
static K_MUTEX_DEFINE(lock);

static void tick_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(tick, tick_handler);


static bool fading(int64_t now)
{
	return fade_ms && now < fade_start + fade_ms;
}

static bool prog_moving(int64_t now)
{
	return now < prog_start + PROG_MS && prog_from != state.progress;
}

/* Where the bar stands at `now`: eased out, so it settles softly. */
static uint16_t prog_at(int64_t now)
{
	if (!prog_moving(now)) {
		return state.progress;
	}
	uint32_t q = (uint32_t)((now - prog_start) * 1024 / PROG_MS);
	uint32_t e = 1024 - (1024 - q) * (1024 - q) / 1024;
	int32_t d = (int32_t)state.progress - prog_from;

	return (uint16_t)(prog_from + d * (int32_t)e / 1024);
}

/* Effects that change on their own; the rest only while fading or sliding.
 * Progress pulses its head while it is neither empty nor full. */
static bool animated(uint8_t fx)
{
	return fx == FX_PROGRESS ? progress_head(N, state.progress) >= 0 : fx != FX_NONE;
}


static struct shown shown_at(int64_t now)
{
	if (!fading(now)) {
		return to;
	}
	uint32_t p = (uint32_t)((now - fade_start) * 1024 / fade_ms);
	struct led_rgb c = fx_blend(&from, &to, p);

	return (struct shown){.r = c.r, .g = c.g, .b = c.b, .bri = fx_lerp8(from.bri, to.bri, p)};
}


/* A flash frame: every LED in use lit in flash_look, or dark. */
static void render_flash(bool lit)
{
	for (size_t i = 0; i < STRIP_LEN; i++) {
		const struct shown *l = &flash_look;

		pixels[i] = i < N && lit ? (struct led_rgb){
			.r = fx_out(l->r, 255, l->bri, app_cfg.led_max_pct),
			.g = fx_out(l->g, 255, l->bri, app_cfg.led_max_pct),
			.b = fx_out(l->b, 255, l->bri, app_cfg.led_max_pct),
		} : (struct led_rgb){0};
	}
}

/* Render the frame for `now`. Returns true while more frames are needed. */
static bool render(int64_t now)
{
	int flash = flash_ms ? fx_flash_lit((uint32_t)MIN(now - flash_start, UINT32_MAX),
					    flash_ms) : -1;

	if (flash >= 0) {
		render_flash(flash);
		last_frame = now; /* effects pause under a flash */
		int rc = led_strip_update_rgb(strip, pixels, STRIP_LEN);

		if (rc) {
			LOG_ERR("LED update failed: %d", rc);
		}
		return true;
	}
	flash_ms = 0;

	struct shown s = shown_at(now);
	/* A paused clock (no frames while idle) resumes without a jump. */
	uint32_t dt = (uint32_t)MIN(now - last_frame, 200);

	last_frame = now;
	fx.n = N;
	fx.effect = state.effect;
	fx.prog = prog_at(now);
	fx.t += dt * app_cfg.led_speed / 100;
	fx_frame(&fx);
	if (state.effect == FX_SUNSET && state.on && fx.t >= FX_DAWN_MS) {
		sunset_done = true;
	}

	for (size_t i = 0; i < STRIP_LEN; i++) {
		struct led_rgb c;
		uint8_t level;

		if (i >= N) {
			pixels[i] = (struct led_rgb){0};
			continue;
		}
		fx_pixel(&fx, app_cfg.led_reverse ? N - 1 - i : i, fx.t, &s, &c, &level);
		pixels[i] = (struct led_rgb){
			.r = fx_out(c.r, level, s.bri, app_cfg.led_max_pct),
			.g = fx_out(c.g, level, s.bri, app_cfg.led_max_pct),
			.b = fx_out(c.b, level, s.bri, app_cfg.led_max_pct),
		};
	}
	int rc = led_strip_update_rgb(strip, pixels, STRIP_LEN);

	if (rc) {
		LOG_ERR("LED update failed: %d", rc);
	}
	return fading(now) || prog_moving(now) || (animated(state.effect) && s.bri > 0);
}

static void tick_handler(struct k_work *work)
{
	k_mutex_lock(&lock, K_FOREVER);
	bool more = render(k_uptime_get());
	bool off = sunset_done;

	sunset_done = false;
	k_mutex_unlock(&lock);
	if (off) {
		/* Sunset ran its course: off, so Home Assistant shows it. */
		struct led_state s = led_get();

		s.on = false;
		led_set_fade(&s, 0);
		mqtt_ha_state_changed();
		return;
	}
	if (more) {
		k_work_reschedule(&tick, K_MSEC(FX_TICK_MS));
	}
}

/* Move the data to `pin`. WS2812s keep their last color, so the old pin's
 * LEDs get a black frame first (also after a reboot without power loss); the
 * old pin then stays low. Called with the lock held, or before frames run. */
static int route(uint8_t pin)
{
	pinctrl_soc_pin_t p = {.pinmux = ESP32_PINMUX(pin, ESP_NOSIG, ESP_I2SO_SD_OUT)};

	memset(pixels, 0, sizeof(pixels));
	led_strip_update_rgb(strip, pixels, STRIP_LEN);
	k_msleep(20); /* 300 LEDs take 9 ms, then the latch */
	if (pin == pin_now) {
		return 0;
	}
	int rc = gpio_pin_configure(gpio0, pin_now, GPIO_OUTPUT_LOW);

	rc = rc ?: pinctrl_configure_pins(&p, 1, PINCTRL_REG_NONE);
	if (rc) {
		LOG_ERR("LED data to GPIO%u failed: %d", pin, rc);
		return rc;
	}
	pin_now = pin;
	LOG_INF("LED data on GPIO%u", pin);
	return 0;
}

int led_init(void)
{
	if (!device_is_ready(strip) || !device_is_ready(gpio0)) {
		LOG_ERR("LED strip not ready");
		return -ENODEV;
	}
	fx.rng = sys_rand32_get() | 1;
	route(app_cfg.led_pin);

	/* Start dark, then fade to the boot state (policy app/led_boot). */
	struct led_state s = state;
	bool saved = state_saved_light(&s);

	s.on = boot_policy_apply(app_cfg.led_boot, saved && s.on);
	led_set_fade(&state, 0);
	return led_set(&s);
}

struct led_state led_get(void)
{
	k_mutex_lock(&lock, K_FOREVER);
	struct led_state s = state;

	k_mutex_unlock(&lock);
	return s;
}

int led_set_fade(const struct led_state *s, uint32_t transition_ms)
{
	int64_t now = k_uptime_get();

	k_mutex_lock(&lock, K_FOREVER);
	from = shown_at(now);
	/* A new effect, or turning on, starts the effect over (Sunrise from dark). */
	if (s->effect != state.effect || (s->on && !state.on)) {
		fx_reset(&fx);
	}
	if (!fading(now) && !(animated(state.effect) && to.bri > 0)) {
		last_frame = now; /* no frames ran: don't count the idle time */
	}
	/* The bar slides from where it stands; into Progress, or on, from empty. */
	bool fill = s->effect == FX_PROGRESS &&
		    (state.effect != FX_PROGRESS || (s->on && !state.on));
	uint16_t at = fill ? 0 : prog_at(now);

	state = *s;
	state.progress = MIN(state.progress, PROGRESS_MAX);
	if (fill || at != state.progress) {
		prog_from = at;
		prog_start = now;
	}
	if (state.effect >= FX_COUNT) {
		state.effect = FX_NONE;
	}
	to = (struct shown){
		.r = s->r, .g = s->g, .b = s->b, .bri = s->on ? s->brightness : 0,
	};
	fade_start = now;
	fade_ms = transition_ms;
	flash_ms = 0; /* a command ends a flash */
	k_mutex_unlock(&lock);

	/* Render the first frame now; the tick continues if needed. */
	k_work_reschedule(&tick, K_NO_WAIT);
	state_changed();
	return 0;
}

int led_flash(const struct led_state *look, uint32_t ms)
{
	k_mutex_lock(&lock, K_FOREVER);
	flash_look = (struct shown){
		.r = look->r, .g = look->g, .b = look->b,
		.bri = look->brightness ? look->brightness : 255,
	};
	/* black blinks nothing: white then */
	if (!(look->r | look->g | look->b)) {
		flash_look.r = flash_look.g = flash_look.b = 255;
	}
	flash_start = k_uptime_get();
	flash_ms = ms;
	k_mutex_unlock(&lock);
	k_work_reschedule(&tick, K_NO_WAIT);
	return 0;
}

int led_identify(void)
{
	static const struct led_state white = {.brightness = 255, .r = 255, .g = 255, .b = 255};

	LOG_INF("identify");
	return led_flash(&white, FX_FLASH_SHORT_MS);
}

int led_set(const struct led_state *s)
{
	return led_set_fade(s, app_cfg.led_fade_ms);
}

int led_set_default_fade(uint16_t ms)
{
	char val[6];

	app_cfg.led_fade_ms = MIN(ms, 60000);
	snprintf(val, sizeof(val), "%u", app_cfg.led_fade_ms);
	/* Stored like `settings write string`: the characters, no NUL. */
	return settings_save_one("app/fade_ms", val, strlen(val));
}

int led_set_count(uint16_t n)
{
	char val[6];

	n = CLAMP(n, 1, LED_COUNT_MAX);
	snprintf(val, sizeof(val), "%u", n);
	k_mutex_lock(&lock, K_FOREVER);
	app_cfg.led_count = n;
	k_mutex_unlock(&lock);
	k_work_reschedule(&tick, K_NO_WAIT);
	/* Stored like `settings write string`: the characters, no NUL. */
	return settings_save_one("app/led_count", val, strlen(val));
}

const uint8_t *led_pins(size_t *count)
{
	*count = ARRAY_SIZE(pins);
	return pins;
}

bool led_pin_valid(int pin)
{
	for (size_t i = 0; i < ARRAY_SIZE(pins); i++) {
		if (pins[i] == pin) {
			return true;
		}
	}
	return false;
}

int led_set_pin(uint8_t pin)
{
	char val[4];

	if (!led_pin_valid(pin)) {
		return -EINVAL;
	}
	k_mutex_lock(&lock, K_FOREVER);
	int rc = route(pin);

	if (!rc) {
		app_cfg.led_pin = pin;
	}
	k_mutex_unlock(&lock);
	k_work_reschedule(&tick, K_NO_WAIT);
	if (rc) {
		return rc;
	}
	snprintf(val, sizeof(val), "%u", pin);
	return settings_save_one("app/led_pin", val, strlen(val));
}

int led_set_speed(uint16_t pct)
{
	char val[6];

	pct = CLAMP(pct, LED_SPEED_MIN, LED_SPEED_MAX);
	snprintf(val, sizeof(val), "%u", pct);
	k_mutex_lock(&lock, K_FOREVER);
	app_cfg.led_speed = pct;
	k_mutex_unlock(&lock);
	mqtt_ha_settings_changed();
	return settings_save_one("app/fx_speed", val, strlen(val));
}

int led_set_reverse(bool reverse)
{
	k_mutex_lock(&lock, K_FOREVER);
	app_cfg.led_reverse = reverse;
	k_mutex_unlock(&lock);
	k_work_reschedule(&tick, K_NO_WAIT);
	mqtt_ha_settings_changed();
	return settings_save_one("app/fx_reverse", reverse ? "1" : "0", 1);
}

int led_effect_count(void)
{
	return FX_COUNT;
}

const char *led_effect_name(int idx)
{
	return idx >= 0 && idx < FX_COUNT ? fx_names[idx] : fx_names[FX_NONE];
}

int led_effect_find(const char *name)
{
	for (int i = 0; i < FX_COUNT; i++) {
		if (!strcasecmp(name, fx_names[i])) {
			return i;
		}
	}
	return -ENOENT;
}

int led_set_max_pct(uint8_t pct)
{
	char val[4];

	pct = CLAMP(pct, 1, 100);
	snprintf(val, sizeof(val), "%u", pct);
	k_mutex_lock(&lock, K_FOREVER);
	app_cfg.led_max_pct = pct;
	k_mutex_unlock(&lock);
	k_work_reschedule(&tick, K_NO_WAIT);
	mqtt_ha_settings_changed();
	/* Stored like `settings write string`: the characters, no NUL. */
	return settings_save_one("app/max_bri", val, strlen(val));
}

int led_set_boot(uint8_t policy)
{
	if (policy > BOOT_LAST) {
		return -EINVAL;
	}
	app_cfg.led_boot = policy;
	mqtt_ha_settings_changed();
	return app_config_save_policy("led_boot", policy);
}

static int cmd_flash(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();
	int ms = fx_flash_parse(argc == 2 ? argv[1] : "short");

	if (ms < 0) {
		shell_error(sh, "use short or long");
		return ms;
	}
	return led_flash(&s, ms);
}

/*
 * Shell: led on | off | rgb <r> <g> <b> [ms] | bri <0-255> | fx [name] | progress [%] |
 * max [1-100] | speed [10-400] | reverse [on|off] | pin [gpio] | count [1-300] | fade [ms] |
 * flash [short|long] | boot [off|on|last]. Without [ms] changes use the default fade.
 */
static int cmd_on_off(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();

	s.on = argv[0][1] == 'n';
	int rc = led_set(&s);

	mqtt_ha_state_changed();
	return rc;
}

static int cmd_rgb(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();

	s.on = true;
	s.r = (uint8_t)strtoul(argv[1], NULL, 0);
	s.g = (uint8_t)strtoul(argv[2], NULL, 0);
	s.b = (uint8_t)strtoul(argv[3], NULL, 0);
	int rc = argc > 4 ? led_set_fade(&s, strtoul(argv[4], NULL, 0)) : led_set(&s);

	mqtt_ha_state_changed();
	return rc;
}

static int cmd_bri(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();

	s.brightness = (uint8_t)strtoul(argv[1], NULL, 0);
	int rc = led_set(&s);

	mqtt_ha_state_changed();
	return rc;
}

static int cmd_fx(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();

	if (argc == 2) {
		int fx = led_effect_find(argv[1]);

		if (fx < 0) {
			shell_error(sh, "unknown effect");
			return fx;
		}
		s.on = true;
		s.effect = (uint8_t)fx;
		led_set(&s);
		mqtt_ha_state_changed();
	}
	for (int i = 0; i < FX_COUNT; i++) {
		shell_print(sh, "%c %s", i == s.effect ? '*' : ' ', fx_names[i]);
	}
	return 0;
}

static int cmd_progress(const struct shell *sh, size_t argc, char **argv)
{
	struct led_state s = led_get();
	char buf[8];

	if (argc == 2) {
		if (progress_parse(argv[1], strlen(argv[1]), &s.progress)) {
			shell_error(sh, "0-100, one decimal");
			return -EINVAL;
		}
		s.on = true;
		s.effect = FX_PROGRESS;
		led_set(&s);
		mqtt_ha_state_changed();
	}
	progress_format(buf, sizeof(buf), s.progress);
	shell_print(sh, "progress %s%%%s", buf, s.effect == FX_PROGRESS ? "" : " (effect off)");
	return 0;
}

static int cmd_max(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		int rc = led_set_max_pct((uint8_t)CLAMP(strtoul(argv[1], NULL, 0), 1, 100));

		if (rc) {
			shell_error(sh, "failed: %d", rc);
			return rc;
		}
	}
	shell_print(sh, "max brightness %u%%", app_cfg.led_max_pct);
	return 0;
}

static int cmd_speed(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		unsigned long n = strtoul(argv[1], NULL, 0);

		if (n < LED_SPEED_MIN || n > LED_SPEED_MAX) {
			shell_error(sh, "%d-%d", LED_SPEED_MIN, LED_SPEED_MAX);
			return -EINVAL;
		}
		int rc = led_set_speed((uint16_t)n);

		if (rc) {
			shell_error(sh, "failed: %d", rc);
			return rc;
		}
	}
	shell_print(sh, "effect speed %u%%", app_cfg.led_speed);
	return 0;
}

static int cmd_reverse(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		bool on = !strcmp(argv[1], "on");

		if (!on && strcmp(argv[1], "off")) {
			shell_error(sh, "use on or off");
			return -EINVAL;
		}
		int rc = led_set_reverse(on);

		if (rc) {
			shell_error(sh, "failed: %d", rc);
			return rc;
		}
	}
	shell_print(sh, "reverse %s", app_cfg.led_reverse ? "on" : "off");
	return 0;
}

static int cmd_pin(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		int rc = led_set_pin((uint8_t)strtoul(argv[1], NULL, 10));

		if (rc == -EINVAL) {
			shell_error(sh, "pins: 8 (board LED), 22, 0, 1, 2, 3, 10, 11, 23");
		}
		if (rc) {
			return rc;
		}
	}
	shell_print(sh, "LED data on GPIO%u%s", app_cfg.led_pin,
		    app_cfg.led_pin == BOARD_LED_PIN ? " (board LED)" : "");
	return 0;
}

static int cmd_count(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		unsigned long n = strtoul(argv[1], NULL, 0);

		if (n < 1 || n > LED_COUNT_MAX) {
			shell_error(sh, "1-%d", LED_COUNT_MAX);
			return -EINVAL;
		}
		int rc = led_set_count((uint16_t)n);

		if (rc) {
			shell_error(sh, "failed: %d", rc);
			return rc;
		}
	}
	shell_print(sh, "%u LEDs", app_cfg.led_count);
	return 0;
}

static int cmd_fade(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		int rc = led_set_default_fade((uint16_t)MIN(strtoul(argv[1], NULL, 0), 60000));

		if (rc) {
			shell_error(sh, "failed: %d", rc);
			return rc;
		}
	}
	shell_print(sh, "default fade %u ms", app_cfg.led_fade_ms);
	return 0;
}

static int cmd_boot(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2) {
		int p = boot_policy_parse(argv[1]);

		if (p < 0) {
			shell_error(sh, "use off, on or last");
			return p;
		}
		p = led_set_boot((uint8_t)p);
		if (p) {
			shell_error(sh, "failed: %d", p);
			return p;
		}
	}
	shell_print(sh, "at boot: %s", boot_policy_name(app_cfg.led_boot));
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(led_cmds,
	SHELL_CMD(on, NULL, "Turn on", cmd_on_off),
	SHELL_CMD(off, NULL, "Turn off", cmd_on_off),
	SHELL_CMD_ARG(rgb, NULL, "Set color: rgb <r> <g> <b> [fade ms]", cmd_rgb, 4, 1),
	SHELL_CMD_ARG(bri, NULL, "Set brightness: bri <0-255>", cmd_bri, 2, 0),
	SHELL_CMD_ARG(fx, NULL, "Effects: fx [name]", cmd_fx, 1, 1),
	SHELL_CMD_ARG(progress, NULL, "Progress bar in the color: progress [0-100]",
		      cmd_progress, 1, 1),
	SHELL_CMD_ARG(max, NULL, "Output cap, stored: max [1-100]", cmd_max, 1, 1),
	SHELL_CMD_ARG(speed, NULL, "Effect speed, stored: speed [10-400 %]", cmd_speed, 1, 1),
	SHELL_CMD_ARG(reverse, NULL, "Effects run backwards, stored: reverse [on|off]",
		      cmd_reverse, 1, 1),
	SHELL_CMD_ARG(pin, NULL, "LED data pin, stored: pin [8|22|0|1|2|3|10|11|23]", cmd_pin, 1,
		      1),
	SHELL_CMD_ARG(count, NULL, "Number of LEDs, stored: count [1-300]", cmd_count, 1, 1),
	SHELL_CMD_ARG(fade, NULL, "Default fade, stored: fade [0-60000 ms]", cmd_fade, 1, 1),
	SHELL_CMD_ARG(flash, NULL, "Blink in the color, then back: flash [short|long]",
		      cmd_flash, 1, 1),
	SHELL_CMD_ARG(boot, NULL, "State at power-on, stored: boot [off|on|last]", cmd_boot, 1, 1),
	SHELL_SUBCMD_SET_END);
SHELL_CMD_REGISTER(led, &led_cmds, "LED strip", NULL);
