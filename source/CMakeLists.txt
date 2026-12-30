cmake_minimum_required (VERSION 3.20)

project("AniketosHEN")
include(CheckCXXCompilerFlag)
set(CMAKE_REQUIRED_FLAGS "-Werror")
check_cxx_compiler_flag(-Wno-c2y-extensions ANIKETOS_CLANG_C2Y_EXT)
unset(CMAKE_REQUIRED_FLAGS)
if(ANIKETOS_CLANG_C2Y_EXT)
	add_compile_options(-Wno-c2y-extensions)
endif()

set(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(AniketosTarget)
get_filename_component(ANIKETOSHEN_ROOT "${PROJECT_ROOT}/.." ABSOLUTE)
set(ANIKETOSHEN_THIRD_PARTY_DIR "${ANIKETOSHEN_ROOT}/third_party" CACHE PATH
	"Third-party dependency source directory")
set(ANIKETOSHEN_COMMON_DIR "${PROJECT_ROOT}/common")
set(ANIKETOSHEN_PS5_STUB_DIR "${PROJECT_ROOT}/platform/ps5/stubs")
set(ANIKETOSHEN_KSTUFF_ELF "${ANIKETOSHEN_ROOT}/prebuilt/kstuff.elf"
	CACHE FILEPATH "Path to the embedded kstuff ELF for firmware up to 13.60")
set(ANIKETOSHEN_KSTUFF_14XX_ELF "${ANIKETOSHEN_ROOT}/prebuilt/kstuff-14xx.elf"
	CACHE FILEPATH "Path to the embedded kstuff ELF for firmware 14.00 to 14.42")
set(ANIKETOSHEN_SERVICE_ELF_DIR "${ANIKETOSHEN_ROOT}/prebuilt"
	CACHE PATH "Directory holding the service ELFs embedded by the bootstrapper")
include(AniketosOptions)
set(ANIKETOSHEN_GENERATED_INCLUDE_DIR "${CMAKE_BINARY_DIR}/generated/include")
set(ANIKETOSHEN_VERSION_HEADER
	"${ANIKETOSHEN_GENERATED_INCLUDE_DIR}/aniketos/version.h")

# Re-evaluate Git state on every build. The script preserves the header mtime
# when the version is unchanged, so incremental compilation remains cheap.
add_custom_target(aniketos_version
	COMMAND "${CMAKE_COMMAND}"
		"-DREPO_ROOT=${ANIKETOSHEN_ROOT}"
		"-DOUTPUT_FILE=${ANIKETOSHEN_VERSION_HEADER}"
		"-DVERSION_OVERRIDE=${ANIKETOSHEN_VERSION}"
		-P "${PROJECT_ROOT}/cmake/GenerateVersionHeader.cmake"
	BYPRODUCTS "${ANIKETOSHEN_VERSION_HEADER}"
	COMMENT "Generating AniketosHEN build version"
	VERBATIM
)

# ---------------------------------------------------------------------------
# Artifact layout
#   ${CMAKE_BINARY_DIR}/bin  — ELFs (daemon, util, bootstrapper, AniketosHEN, …)
#   ${CMAKE_BINARY_DIR}/lib  — built static libs (libaniketos_*, …)
# PS5 system-library stubs stay under source/platform/ps5/stubs.
#
# The out-of-tree build uses -B <repo>/build so products land at repo/build/.
# ---------------------------------------------------------------------------
set(ANIKETOSHEN_OUT_BIN "${CMAKE_BINARY_DIR}/bin" CACHE PATH "ELF output directory")
set(ANIKETOSHEN_OUT_LIB "${CMAKE_BINARY_DIR}/lib" CACHE PATH "Built static-lib output directory")

file(MAKE_DIRECTORY "${ANIKETOSHEN_OUT_BIN}" "${ANIKETOSHEN_OUT_LIB}")

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${ANIKETOSHEN_OUT_BIN})
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${ANIKETOSHEN_OUT_LIB})
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${ANIKETOSHEN_OUT_LIB})

include_directories(BEFORE "${ANIKETOSHEN_GENERATED_INCLUDE_DIR}")
# First-party shared contracts — not SYSTEM, so warnings in them are visible.
include_directories("${PROJECT_ROOT}/include")
include_directories(SYSTEM "${PS5_PAYLOAD_SDK}")
include_directories(SYSTEM "${PS5_PAYLOAD_SDK}/include")

# Built libraries first, then PS5 system stubs.
link_directories("${ANIKETOSHEN_OUT_LIB}" "${ANIKETOSHEN_PS5_STUB_DIR}")

add_subdirectory(lib)
add_subdirectory(tools/elfldr_server)
add_subdirectory(shellui)
add_subdirectory(util)
add_subdirectory(agents/kbm_agent)
add_subdirectory(agents/ds4_agent)
add_subdirectory(daemon)
add_subdirectory(bootstrapper)
add_subdirectory(unpacker)
