cmake_minimum_required (VERSION 3.20)

set(basename "shellui")
project(${basename} C CXX ASM)

aniketos_module_prologue(C_STANDARD 11 CXX_STANDARD 20)

set(D_CWD "${CMAKE_CURRENT_SOURCE_DIR}")
aniketos_output_dirs()
set(D_SRC ${D_CWD}/source)

add_executable(${PROJECT_NAME})
set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}.elf")

# Finalize main target sources
target_compile_options(${PROJECT_NAME} PUBLIC
	$<$<COMPILE_LANGUAGE:C>:${C_DEFS} ${C_FLAGS}>
	$<$<COMPILE_LANGUAGE:CXX>:${CXX_DEFS} ${CXX_FLAGS}>
	$<$<COMPILE_LANGUAGE:ASM>:${ASM_FLAGS}>
)
target_link_options(${PROJECT_NAME} PRIVATE "-Wl,--gc-sections" "-Wl,--icf=safe")

# A/B: disable HomeUI top-nav Hermes patch without editing sources.
#   cmake -DANIKETOSHEN_SHELLUI_HOMEUI_TOP_NAV_PATCH=OFF ...
option(ANIKETOSHEN_SHELLUI_HOMEUI_TOP_NAV_PATCH
	"Patch HomeUI top-nav Fps slot into AniketosHEN entry" ON)
if(NOT ANIKETOSHEN_SHELLUI_HOMEUI_TOP_NAV_PATCH)
	target_compile_definitions(${PROJECT_NAME} PRIVATE SHELLUI_HOMEUI_TOP_NAV_PATCH=0)
	message(STATUS "shellui: HomeUI top-nav patch DISABLED")
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(I18N_DIR "${D_CWD}/../i18n")
set(I18N_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(I18N_CATALOG "${I18N_GENERATED_DIR}/toolbox_i18n_catalog.inc")
file(GLOB I18N_LOCALE_JSON CONFIGURE_DEPENDS "${I18N_DIR}/*.json")
add_custom_command(
	OUTPUT "${I18N_CATALOG}"
	COMMAND "${Python3_EXECUTABLE}" "${I18N_DIR}/generate_catalog.py"
		--locales-dir "${I18N_DIR}"
		--catalog toolbox
		--output "${I18N_CATALOG}"
	DEPENDS
		"${I18N_DIR}/generate_catalog.py"
		${I18N_LOCALE_JSON}
	COMMENT "Generating toolbox i18n catalog"
	VERBATIM
)
add_custom_target(shellui_i18n_catalog DEPENDS "${I18N_CATALOG}")

include(AniketosShellAssets)

file(GLOB SrcFiles CONFIGURE_DEPENDS ${D_SRC}/*.c ${D_SRC}/*.cpp ${D_CWD}/headers/*.h ${D_CWD}/headers/*.hpp ${D_SRC}/*.s ${ANIKETOSHEN_THIRD_PARTY_DIR}/cjson/*.cpp ${ANIKETOSHEN_THIRD_PARTY_DIR}/cjson/*.hpp)

set(CMAKE_C_FLAGS "${ANIKETOS_PS5_TARGET_FLAGS} ")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wno-nested-anon-types -Wno-gnu-anonymous-struct -Wno-zero-length-array -Wno-keyword-macro -fPIC -fPIE -march=znver2 -Wall -Werror -fstack-protector-all -ffunction-sections -fdata-sections")
set(CMAKE_CXX_FLAGS "${CMAKE_C_FLAGS} -gfull -gdwarf-2 -pedantic -pedantic-errors")
set(CMAKE_C_FLAGS_RELEASE "-Os -DNDEBUG")
set(CMAKE_CXX_FLAGS_RELEASE "-Os -DNDEBUG")

target_sources(${PROJECT_NAME} PRIVATE ${SrcFiles} ${AniketosSrc} "${EMBEDDED_ASSETS_ASSEMBLY}" "${PARTICLE_TEXTURES_ASSEMBLY}" "${D_CWD}/../util/source/update/update_manifest.cpp" "${PROJECT_ROOT}/lib/aniketos/sprx/source/plugin_folder.cpp" "${ANIKETOSHEN_THIRD_PARTY_DIR}/cheat_support/sha256.c" "${ANIKETOSHEN_THIRD_PARTY_DIR}/qrcodegen/qrcodegen.c")
set_source_files_properties("${ANIKETOSHEN_THIRD_PARTY_DIR}/cheat_support/sha256.c" "${ANIKETOSHEN_THIRD_PARTY_DIR}/qrcodegen/qrcodegen.c"
	PROPERTIES COMPILE_FLAGS "-Wno-error -Wno-unused-function -Wno-sign-compare")
add_dependencies(${PROJECT_NAME} shellui_i18n_catalog aniketos_version aniketos_ipc aniketos_settings aniketos_payload_catalog aniketos_detour aniketos_proc aniketos_platform aniketos_ready aniketos_plugin_ui aniketos_plugin_bridge aniketos_kbm_profile)
aniketos_target_debug_define(${PROJECT_NAME})
target_include_directories(${PROJECT_NAME} PRIVATE
	"${PROJECT_ROOT}/lib/aniketos/kbm/include"
	"${PROJECT_ROOT}/lib/aniketos/sprx/include"
	"${D_CWD}/headers"
	"${D_CWD}/features"
	"${D_CWD}/toolbox"
	"${I18N_GENERATED_DIR}"
	"${ANIKETOSHEN_THIRD_PARTY_DIR}/cjson"
	"${ANIKETOSHEN_THIRD_PARTY_DIR}/msf_gif"
	"${ANIKETOSHEN_THIRD_PARTY_DIR}/sha1"
	"${ANIKETOSHEN_THIRD_PARTY_DIR}/cheat_support"
	"${ANIKETOSHEN_THIRD_PARTY_DIR}/stb"
	"${ANIKETOSHEN_THIRD_PARTY_DIR}/qrcodegen"
	"${PROJECT_ROOT}/lib/aniketos/ipc/include"
	"${PROJECT_ROOT}/lib/aniketos/settings/include"
	"${PROJECT_ROOT}/lib/aniketos/payload_catalog/include"
	"${PROJECT_ROOT}/lib/aniketos/detour/include"
	"${PROJECT_ROOT}/lib/aniketos/proc/include"
	"${PROJECT_ROOT}/lib/aniketos/platform/include"
	"${PROJECT_ROOT}/lib/aniketos/fps/include"
	"${PROJECT_ROOT}/lib/aniketos/plugin_ui/include"
	"${PROJECT_ROOT}/lib/aniketos/plugin_bridge/include"
	"${PROJECT_ROOT}/include"
)
target_link_directories	(${PROJECT_NAME} PUBLIC "${ANIKETOSHEN_PS5_STUB_DIR}")
target_link_libraries	(${PROJECT_NAME} PUBLIC aniketos_kbm_profile aniketos_payload aniketos_payload_catalog aniketos_detour aniketos_proc aniketos_platform aniketos_ipc aniketos_settings aniketos_ready aniketos_plugin_ui aniketos_plugin_bridge SceRegMgr SceSystemService SceSysCore SceUserService SceNet SceNetCtl ScePad)

# Add post-build command
aniketos_strip_debug(${PROJECT_NAME})
