/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Last light and relay state, kept in settings ("state/...") so a reboot,
 * power cut or FOTA comes back as it was (see the boot policies in app.h).
 * Saves run a few seconds after the last change, so a burst of commands
 * (a fade slider, an automation) costs one flash write.
 */
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include "app.h"

LOG_MODULE_REGISTER(state, LOG_LEVEL_INF);

#define SAVE_DELAY K_SECONDS(3)

struct saved_light {
	uint8_t on, brightness, r, g, b, effect;
	uint16_t progress; /* v0.16.0; older saves end before it (read as 0) */
};
#define SAVED_LIGHT_V1 6

static struct saved_light light;
static bool have_light;
static uint8_t relays;

static void save_handler(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(save_work, save_handler);

static int state_set(const char *key, size_t len, settings_read_cb read_cb, void *cb_arg)
{
	if (!strcmp(key, "light") && (len == sizeof(light) || len == SAVED_LIGHT_V1)) {
		memset(&light, 0, sizeof(light));
		have_light = read_cb(cb_arg, &light, len) == (ssize_t)len;
		return 0;
	} else if (!strcmp(key, "relays") && len == sizeof(relays)) {
		return read_cb(cb_arg, &relays, sizeof(relays)) == sizeof(relays) ? 0 : -EIO;
	}
	return -ENOENT;
}

SETTINGS_STATIC_HANDLER_DEFINE(state, "state", NULL, state_set, NULL, NULL);

bool state_saved_light(struct led_state *s)
{
	if (!have_light) {
		return false;
	}
	*s = (struct led_state){
		.on = light.on, .brightness = light.brightness,
		.r = light.r, .g = light.g, .b = light.b, .effect = light.effect,
		.progress = light.progress,
	};
	return true;
}

bool state_saved_relay(int idx)
{
	return relays & BIT(idx);
}

static void save_handler(struct k_work *work)
{
	struct led_state s = led_get();
	struct saved_light l = {
		.on = s.on, .brightness = s.brightness,
		.r = s.r, .g = s.g, .b = s.b, .effect = s.effect,
		.progress = s.progress,
	};
	uint8_t r = 0;

	for (int i = 0; i < relay_count(); i++) {
		r |= relay_get(i) ? BIT(i) : 0;
	}
	if (!have_light || memcmp(&l, &light, sizeof(l))) {
		if (settings_save_one("state/light", &l, sizeof(l)) == 0) {
			light = l;
			have_light = true;
		}
	}
	if (r != relays && settings_save_one("state/relays", &r, sizeof(r)) == 0) {
		relays = r;
	}
}

void state_changed(void)
{
	k_work_reschedule(&save_work, SAVE_DELAY);
}

static const char *const policy_names[] = {"off", "on", "last"};

const char *boot_policy_name(uint8_t p)
{
	return p < ARRAY_SIZE(policy_names) ? policy_names[p] : "?";
}

int boot_policy_parse(const char *s)
{
	for (size_t i = 0; i < ARRAY_SIZE(policy_names); i++) {
		if (!strcmp(s, policy_names[i])) {
			return (int)i;
		}
	}
	return -EINVAL;
}

bool boot_policy_apply(uint8_t policy, bool last)
{
	return policy == BOOT_ON || (policy == BOOT_LAST && last);
}
