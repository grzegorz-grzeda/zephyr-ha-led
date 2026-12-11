/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The light's JSON, shared by MQTT (HA's JSON schema) and the HTTP API:
 *
 *   {"state":"ON"|"OFF"|"TOGGLE","brightness":0-255,"color":{"r":..,"g":..,"b":..},
 *    "effect":"Rainbow","transition":1.5,"progress":42.5,"flash":"short"|"long"}
 *
 * All keys are optional. "progress" (0-100 %, one decimal) also selects the
 * Progress effect and turns the light on, unless the command says otherwise.
 * "flash" blinks the command's color and brightness (2 s or 10 s), then the
 * light shows as before: nothing else in that command is applied.
 * A bad value rejects the whole command, so nothing half-applies.
 */
#include <stdio.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/data/json.h>

#include "app.h"
#include "led_fx.h"
#include "progress.h"

struct color {
	int32_t r, g, b;
};
struct command {
	const char *state;
	int32_t brightness;
	struct color color;
	const char *effect;
	struct json_obj_token transition; /* seconds, may have a fraction */
	struct json_obj_token progress;   /* percent, may have a fraction */
	const char *flash;                /* "short" or "long" */
};
static const struct json_obj_descr color_descr[] = {
	JSON_OBJ_DESCR_PRIM(struct color, r, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct color, g, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_PRIM(struct color, b, JSON_TOK_NUMBER),
};
static const struct json_obj_descr command_descr[] = {
	JSON_OBJ_DESCR_PRIM(struct command, state, JSON_TOK_STRING),
	JSON_OBJ_DESCR_PRIM(struct command, brightness, JSON_TOK_NUMBER),
	JSON_OBJ_DESCR_OBJECT(struct command, color, color_descr),
	JSON_OBJ_DESCR_PRIM(struct command, effect, JSON_TOK_STRING),
	JSON_OBJ_DESCR_PRIM(struct command, transition, JSON_TOK_FLOAT),
	JSON_OBJ_DESCR_PRIM(struct command, progress, JSON_TOK_FLOAT),
	JSON_OBJ_DESCR_PRIM(struct command, flash, JSON_TOK_STRING),
};
enum { F_STATE, F_BRI, F_COLOR, F_EFFECT, F_TRANSITION, F_PROGRESS, F_FLASH };

/* "1.25" seconds → 1250 ms, without floating point; capped at 1 hour. */
static uint32_t seconds_to_ms(const struct json_obj_token *tok)
{
	uint32_t sec = 0, frac_ms = 0, scale = 100;
	bool frac = false;

	for (size_t i = 0; i < tok->length; i++) {
		char c = tok->start[i];

		if (c == '.' && !frac) {
			frac = true;
		} else if (c < '0' || c > '9') {
			break;
		} else if (!frac) {
			sec = MIN(sec * 10 + (c - '0'), 3600U);
		} else {
			frac_ms += (c - '0') * scale; /* digits past ms add 0 */
			scale /= 10;
		}
	}
	return sec * 1000 + frac_ms;
}

int light_json_apply(char *buf, size_t len, const char **err)
{
	struct command cmd = {0};
	int fields = json_obj_parse(buf, len, command_descr, ARRAY_SIZE(command_descr), &cmd);
	struct led_state s = led_get();
	static const char *dummy;

	err = err ? err : &dummy;
	if (fields < 0) {
		*err = "not a JSON object with known keys";
		return -EINVAL;
	}
	if (fields == 0) {
		*err = "no known keys";
		return -EINVAL;
	}
	if (fields & BIT(F_STATE)) {
		if (!strcmp(cmd.state, "ON") || !strcmp(cmd.state, "OFF")) {
			s.on = cmd.state[1] == 'N';
		} else if (!strcmp(cmd.state, "TOGGLE")) {
			s.on = !s.on;
		} else {
			*err = "state: ON, OFF or TOGGLE";
			return -EINVAL;
		}
	}
	if (fields & BIT(F_BRI)) {
		s.brightness = CLAMP(cmd.brightness, 0, 255);
	}
	if (fields & BIT(F_COLOR)) {
		s.r = CLAMP(cmd.color.r, 0, 255);
		s.g = CLAMP(cmd.color.g, 0, 255);
		s.b = CLAMP(cmd.color.b, 0, 255);
	}
	if (fields & BIT(F_PROGRESS)) {
		if (progress_parse(cmd.progress.start, cmd.progress.length, &s.progress)) {
			*err = "progress: 0-100";
			return -EINVAL;
		}
		s.effect = (uint8_t)led_effect_find("Progress");
		if (!(fields & BIT(F_STATE))) {
			s.on = true;
		}
	}
	if (fields & BIT(F_EFFECT)) {
		int fx = led_effect_find(cmd.effect);

		if (fx < 0) {
			*err = "unknown effect";
			return -ENOENT;
		}
		s.effect = (uint8_t)fx;
	}
	if (fields & BIT(F_FLASH)) {
		int ms = fx_flash_parse(cmd.flash);

		if (ms < 0) {
			*err = "flash: short or long";
			return -EINVAL;
		}
		return led_flash(&s, ms);
	}
	if (fields & BIT(F_TRANSITION)) {
		led_set_fade(&s, seconds_to_ms(&cmd.transition));
	} else {
		led_set(&s); /* default fade */
	}
	mqtt_ha_state_changed();
	return 0;
}

int light_json_state(char *buf, size_t size)
{
	struct led_state s = led_get();
	char prog[8];

	progress_format(prog, sizeof(prog), s.progress);
	return snprintf(buf, size,
			"{\"state\":\"%s\",\"color_mode\":\"rgb\",\"brightness\":%u,"
			"\"color\":{\"r\":%u,\"g\":%u,\"b\":%u},\"effect\":\"%s\","
			"\"progress\":%s}",
			s.on ? "ON" : "OFF", s.brightness, s.r, s.g, s.b,
			led_effect_name(s.effect), prog);
}
