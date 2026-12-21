# SPDX-License-Identifier: Apache-2.0
# Sysbuild signs the app with the first SB_CONFIG_BOOT_SIGNATURE_KEY_FILE entry. In the production
# build that is the public half of the production key (sysbuild.conf): imgtool cannot sign with
# it. The app is then built unsigned instead (zephyr.signed.bin carries a hash, no signature) and
# the owner signs zephyr.bin with the arguments the build writes to zephyr.imgtool-args
# (CMakeLists.txt, scripts/sign_release.py). A private first key (the dev variant) signs as usual.

if(SB_CONFIG_BOOTLOADER_MCUBOOT AND NOT SB_CONFIG_BOOT_SIGNATURE_TYPE_NONE)
	# The key sysbuild gives the app (as MAIN_image_default.cmake does).
	sysbuild_mcuboot_application_signature_key_file(zled_key
		"${SB_CONFIG_BOOT_SIGNATURE_KEY_FILE}")
	string(CONFIGURE "${zled_key}" zled_key)
	if(NOT IS_ABSOLUTE "${zled_key}" OR NOT EXISTS "${zled_key}")
		message(FATAL_ERROR "zled: signing key ${zled_key} not found (give an absolute path, "
			"e.g. \${APP_DIR}/keys/...)")
	endif()
	file(READ "${zled_key}" zled_key_pem)
	if(NOT zled_key_pem MATCHES "PRIVATE KEY")
		message(STATUS "zled: ${zled_key} is public-only: the app is built unsigned, "
			"the owner signs it (scripts/sign_release.py)")
		set_property(TARGET ${DEFAULT_IMAGE} APPEND PROPERTY IMAGE_CONF_SCRIPT
			${CMAKE_CURRENT_LIST_DIR}/sysbuild/unsigned_app.cmake)
	endif()
	unset(zled_key_pem)
endif()
