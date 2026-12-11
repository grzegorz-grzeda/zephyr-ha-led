# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(zephyr_ha_led)

target_sources(app PRIVATE
	src/main.c
	src/config.c
	src/led.c
	src/led_fx.c
	src/relay.c
	src/wifi.c
	src/mqtt_ha.c
	src/state.c
	src/diag.c
	src/button.c
	src/health.c
	src/fota.c
	src/fota_image.c
	src/provision.c
	src/web.c
	src/form.c
	src/climate.c
	src/clock.c
	src/tz.c
	src/progress.c
	src/tenths.c
	src/policy.c
	src/light_json.c
	src/smp_hooks.c
)

# HTTP server resources live in an iterable section per service.
zephyr_linker_sources(SECTIONS sections-rom.ld)
zephyr_linker_section(NAME http_resource_desc_zled_http
	KVMA RAM_REGION GROUP RODATA_REGION)
