# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: GPL-3.0-or-later
idf_component_register(
	SRCS
		"main.c"
	PRIV_REQUIRES
		esp_app_format
		fatfs
		nvs_flash
		badge-bsp
		pax-gfx
		julius
		tpk_sdlog
		tpk_crashlog
	INCLUDE_DIRS
		"."
)
if(JULIUS_RELEASE)
	target_compile_definitions(${COMPONENT_LIB} PRIVATE JULIUS_RELEASE=1)
endif()
