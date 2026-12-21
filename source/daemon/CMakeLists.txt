cmake_minimum_required (VERSION 3.20)

set(basename "daemon")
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

file(GLOB SrcFiles CONFIGURE_DEPENDS ${D_SRC}/*.c ${D_SRC}/*.cpp ${D_CWD}/packages/*.cpp ${D_CWD}/plugins/*.cpp ${D_CWD}/services/*.cpp ${D_CWD}/fs/*.cpp ${D_CWD}/include/*.h ${D_CWD}/include/*.hpp ${D_CWD}/include/aniketos_backend/*.hpp ${D_SRC}/*.s ${ANIKETOSHEN_THIRD_PARTY_DIR}/cjson/*.cpp ${ANIKETOSHEN_THIRD_PARTY_DIR}/cjson/*.hpp)

set(CMAKE_C_FLAGS "${ANIKETOS_PS5_TARGET_FLAGS} ")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wno-keyword-macro -fPIC -fPIE -march=znver2 -Wall -Werror -fstack-protector-all -ffunction-sections -fdata-sections")
set(CMAKE_CXX_FLAGS "${CMAKE_C_FLAGS} -gfull -gdwarf-2 -pedantic -pedantic-errors")
set(CMAKE_C_FLAGS_RELEASE "-Os -DNDEBUG")
set(CMAKE_CXX_FLAGS_RELEASE "-Os -DNDEBUG")

target_sources(${PROJECT_NAME} PRIVATE ${SrcFiles} "${ANIKETOSHEN_COMMON_DIR}/elfldr_remote.c")
# .incbin in embedded_payloads.c is invisible to the compiler dependency scanner.
# Without OBJECT_DEPENDS, embedded payload rebuilds do not re-embed into daemon.elf.
if(DEFINED ANIKETOSHEN_OUT_BIN)
	set(_aniketos_util_elf "${ANIKETOSHEN_OUT_BIN}/util.elf")
	set(_aniketos_elfldr_elf "${ANIKETOSHEN_OUT_BIN}/onion_elfldr.elf")
else()
	set(_aniketos_util_elf "${PROJECT_ROOT}/bin/util.elf")
	set(_aniketos_elfldr_elf "${PROJECT_ROOT}/bin/onion_elfldr.elf")
endif()
set_source_files_properties(
	${D_SRC}/embedded_payloads.c
	PROPERTIES OBJECT_DEPENDS
		"${ANIKETOSHEN_OUT_BIN}/shellui.elf;${_aniketos_util_elf};${_aniketos_elfldr_elf}"
)
target_compile_definitions(${PROJECT_NAME} PRIVATE
		ANIKETOSHEN_SHELLUI_ELF="${ANIKETOSHEN_OUT_BIN}/shellui.elf"
		ANIKETOSHEN_UTIL_ELF="${_aniketos_util_elf}"
		ANIKETOSHEN_ELFLDR_ELF="${_aniketos_elfldr_elf}"
)
set_source_files_properties(${D_SRC}/embedded_kbm_agent.c PROPERTIES
	OBJECT_DEPENDS "${ANIKETOSHEN_OUT_BIN}/kbm_agent.elf"
	COMPILE_DEFINITIONS "ANIKETOSHEN_KBM_AGENT_ELF=\"${ANIKETOSHEN_OUT_BIN}/kbm_agent.elf\"")
set_source_files_properties(${D_SRC}/embedded_ds4_agent.c PROPERTIES
	OBJECT_DEPENDS "${ANIKETOSHEN_OUT_BIN}/ds4_agent.elf"
	COMPILE_DEFINITIONS "ANIKETOSHEN_DS4_AGENT_ELF=\"${ANIKETOSHEN_OUT_BIN}/ds4_agent.elf\"")
aniketos_target_debug_define(${PROJECT_NAME})
target_include_directories(${PROJECT_NAME} PRIVATE
	"${D_CWD}/include"
	"${ANIKETOSHEN_THIRD_PARTY_DIR}/cjson"
	"${PROJECT_ROOT}/lib/aniketos/settings/include"
	"${PROJECT_ROOT}/lib/aniketos/ipc/include"
	"${PROJECT_ROOT}/lib/aniketos/proc/include"
	"${PROJECT_ROOT}/lib/aniketos/fps/include"
	"${PROJECT_ROOT}/lib/aniketos/lifecycle/include"
	"${PROJECT_ROOT}/lib/aniketos/sprx/include"
	"${PROJECT_ROOT}/lib/aniketos/payload/include"
	"${PROJECT_ROOT}/lib/aniketos/platform/include"
	"${PROJECT_ROOT}/lib/aniketos/plugin_session/include"
	"${PROJECT_ROOT}/lib/aniketos/plugin_ui/include"
	"${PROJECT_ROOT}/lib/aniketos/plugin_bridge/include"
	"${PROJECT_ROOT}/lib/aniketos/plugin_manager/include"
	"${PROJECT_ROOT}/lib/aniketos/kbm/include"
	"${PROJECT_ROOT}/include"
)
target_link_directories	(${PROJECT_NAME} PUBLIC "${ANIKETOSHEN_PS5_STUB_DIR}")
add_dependencies(${PROJECT_NAME} aniketos_version util aniketos_elfldr_server NineS shellui kbm_agent ds4_agent aniketos_kbm_profile hijacker aniketos_settings aniketos_ipc aniketos_proc aniketos_fps aniketos_platform aniketos_ready aniketos_lifecycle aniketos_plugin_session aniketos_plugin_bridge aniketos_plugin_manager aniketos_elfldr aniketos_sprx aniketos_payload)
# Supervises private :9020 via external :9021, then restarts embedded util via :9020.
target_link_libraries	(${PROJECT_NAME} PUBLIC aniketos_ipc aniketos_settings aniketos_proc aniketos_fps aniketos_platform aniketos_ready aniketos_lifecycle aniketos_plugin_session aniketos_plugin_bridge aniketos_plugin_manager aniketos_elfldr aniketos_sprx aniketos_payload aniketos_kbm_profile hijacker SceSystemService SceNotification SceUserService SceNetCtl SceSysCore SceSysmodule kernel_sys NineS)

aniketos_strip_debug(${PROJECT_NAME})
