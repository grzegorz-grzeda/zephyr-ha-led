# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(zephyr_ha_led)

target_sources(app PRIVATE
	src/main.c
	src/config.c
	src/led.c
	src/relay.c
	src/wifi.c
	src/mqtt_ha.c
	src/state.c
	src/diag.c
	src/button.c
	src/health.c
	src/fota.c
)
