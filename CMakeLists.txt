# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
# The Node core's Zephyr configuration (g2labs-zephyr-node-core, snippets/node-core): Wi-Fi,
# Setup mode, Configuration page, FOTA, SMP, clock, watchdog, shell.
list(APPEND SNIPPET node-core)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(zephyr_ha_led)

# The imgtool sign arguments of zephyr.signed.bin without --key, one per line, in
# zephyr/zephyr.imgtool-args: the owner signs the release's zephyr.bin with exactly these
# (scripts/sign_release.py), so the signed image has the header this build gives it.
# Taken from the post-build command cmake/mcuboot.cmake set up, never written by hand.
if(CONFIG_BOOTLOADER_MCUBOOT)
	get_property(zled_post_build GLOBAL PROPERTY extra_post_build_commands)
	set(zled_cmd)
	set(zled_sign_args)
	foreach(word ${zled_post_build} COMMAND)
		if(word STREQUAL "COMMAND")
			list(LENGTH zled_cmd n)
			list(FIND zled_cmd sign sign_at)
			if(n GREATER 2 AND sign_at GREATER -1)
				math(EXPR last "${n} - 1")
				list(GET zled_cmd ${last} out)
				if(out STREQUAL "${ZEPHYR_BINARY_DIR}/${KERNEL_NAME}.signed.bin")
					math(EXPR first "${sign_at} + 1")
					math(EXPR count "${n} - 2 - ${first}")
					list(SUBLIST zled_cmd ${first} ${count} zled_sign_args)
				endif()
			endif()
			set(zled_cmd)
		else()
			list(APPEND zled_cmd "${word}")
		endif()
	endforeach()
	if(NOT zled_sign_args)
		message(FATAL_ERROR "zled: no imgtool sign command for ${KERNEL_NAME}.signed.bin found")
	endif()
	list(FIND zled_sign_args --key key_at)
	if(key_at GREATER -1)
		math(EXPR key_file_at "${key_at} + 1")
		list(REMOVE_AT zled_sign_args ${key_at} ${key_file_at})
	endif()
	list(JOIN zled_sign_args "\n" zled_sign_args)
	file(WRITE ${ZEPHYR_BINARY_DIR}/${KERNEL_NAME}.imgtool-args "${zled_sign_args}\n")
endif()

target_sources(app PRIVATE
	src/main.c
	src/fields.c
	src/ha.c
	src/web_app.c
	src/led.c
	src/led_fx.c
	src/relay.c
	src/state.c
	src/climate.c
	src/progress.c
	src/tenths.c
	src/policy.c
	src/light_json.c
)
