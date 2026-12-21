cmake_minimum_required (VERSION 3.20)

set(basename "unpacker")
project(${basename} C CXX ASM)

aniketos_module_prologue(C_STANDARD 11 CXX_STANDARD 20)

set(D_CWD "${CMAKE_CURRENT_SOURCE_DIR}")
aniketos_output_dirs()
set(D_SRC ${D_CWD}/source)

set(PROJECT_NAME AniketosHEN)
add_executable(${PROJECT_NAME})
set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}.elf")

# Finalize main target sources
target_compile_options(${PROJECT_NAME} PUBLIC
	$<$<COMPILE_LANGUAGE:C>:${C_DEFS} ${C_FLAGS}>
	$<$<COMPILE_LANGUAGE:CXX>:${CXX_DEFS} ${CXX_FLAGS}>
	$<$<COMPILE_LANGUAGE:ASM>:${ASM_FLAGS}>
)

set(LZMA_ROOT "${ANIKETOSHEN_THIRD_PARTY_DIR}/7zip_sdk/C")
set(LZMA_LIB ${LZMA_ROOT}/LzmaLib.c ${LZMA_ROOT}/Alloc.c
				${LZMA_ROOT}/LzmaEnc.c
				${LZMA_ROOT}/LzFind.c
				${LZMA_ROOT}/LzFindMt.c
				${LZMA_ROOT}/CpuArch.c
				${LZMA_ROOT}/LzmaDec.c
				${LZMA_ROOT}/Threads.c
				${LZMA_ROOT}/LzFindOpt.c)

# Unpacker: embedded LZMA payload, disk cache, 9021 via elfldr_remote.
set(SrcFiles
	${D_SRC}/main.c
	${D_SRC}/bootstrap_payload.c
	${D_SRC}/bootstrap_cache.c
	${D_SRC}/sha1.c
	${D_SRC}/update_chain.c
	${D_SRC}/update_chain_run.c
	${ANIKETOSHEN_THIRD_PARTY_DIR}/tweetnacl/tweetnacl.c
	${ANIKETOSHEN_THIRD_PARTY_DIR}/cheat_support/sha256.c
	${ANIKETOSHEN_THIRD_PARTY_DIR}/cheat_support/base64.c
	${ANIKETOSHEN_COMMON_DIR}/elfldr_remote.c
	${LZMA_LIB})

set(CMAKE_C_FLAGS "${ANIKETOS_PS5_TARGET_FLAGS} ")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wno-keyword-macro -fPIC -fPIE -march=znver2 -Wall -Werror -fstack-protector-all")
set(CMAKE_CXX_FLAGS "${CMAKE_C_FLAGS}")

target_sources(${PROJECT_NAME} PRIVATE ${SrcFiles})
set_source_files_properties(
	${D_SRC}/bootstrap_payload.c
	PROPERTIES OBJECT_DEPENDS
		"${ANIKETOSHEN_OUT_BIN}/bootstrapper.elf.lzma;${ANIKETOSHEN_OUT_BIN}/bootstrapper.elf.lzma.size;${ANIKETOSHEN_OUT_BIN}/bootstrapper.elf.sha1"
)
# Vendored as published: their warnings are not ours to fix.
set_source_files_properties(
	${ANIKETOSHEN_THIRD_PARTY_DIR}/tweetnacl/tweetnacl.c
	${ANIKETOSHEN_THIRD_PARTY_DIR}/cheat_support/base64.c
	PROPERTIES COMPILE_OPTIONS "-w")
aniketos_target_debug_define(${PROJECT_NAME})
target_include_directories(${PROJECT_NAME} PRIVATE
	"${D_CWD}/include"
	"${ANIKETOSHEN_THIRD_PARTY_DIR}/cheat_support"
	"${LZMA_ROOT}"
	"${PROJECT_ROOT}/lib/aniketos/platform/include"
	"${ANIKETOSHEN_THIRD_PARTY_DIR}/tweetnacl"
)
target_link_libraries(${PROJECT_NAME} PRIVATE aniketos_platform aniketos_conflict aniketos_payload_catalog)
add_dependencies(${PROJECT_NAME} aniketos_platform aniketos_conflict aniketos_payload_catalog aniketos_version)
set_target_properties(${PROJECT_NAME} PROPERTIES LINKER_LANGUAGE CXX)
target_compile_definitions(${PROJECT_NAME} PRIVATE
	ANIKETOSHEN_BOOTSTRAPPER_LZMA="${ANIKETOSHEN_OUT_BIN}/bootstrapper.elf.lzma"
	ANIKETOSHEN_BOOTSTRAPPER_SIZE="${ANIKETOSHEN_OUT_BIN}/bootstrapper.elf.lzma.size"
	ANIKETOSHEN_BOOTSTRAPPER_SHA1="${ANIKETOSHEN_OUT_BIN}/bootstrapper.elf.sha1"
)
add_dependencies(${PROJECT_NAME} bootstrapper_packed)

# Add post-build command
aniketos_strip_debug(${PROJECT_NAME})
