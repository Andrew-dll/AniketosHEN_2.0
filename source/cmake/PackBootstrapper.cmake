if(NOT DEFINED TARGET_ELF OR TARGET_ELF STREQUAL "")
  message(FATAL_ERROR "TARGET_ELF not set")
endif()
if(NOT EXISTS "${TARGET_ELF}")
  message(FATAL_ERROR "missing ${TARGET_ELF}")
endif()

file(SIZE "${TARGET_ELF}" ELF_SIZE)
file(WRITE "${TARGET_ELF}.lzma.size" "${ELF_SIZE}\n")

file(SHA1 "${TARGET_ELF}" ELF_SHA1)
string(TOLOWER "${ELF_SHA1}" ELF_SHA1)
string(LENGTH "${ELF_SHA1}" ELF_SHA1_LENGTH)
if(NOT ELF_SHA1_LENGTH EQUAL 40 OR NOT ELF_SHA1 MATCHES "^[0-9a-f]+$")
  message(FATAL_ERROR "invalid sha1 for ${TARGET_ELF}: ${ELF_SHA1}")
endif()
file(WRITE "${TARGET_ELF}.sha1" "${ELF_SHA1}\n")

find_program(XZ_EXECUTABLE NAMES xz)
if(NOT XZ_EXECUTABLE)
  message(FATAL_ERROR "xz required")
endif()

execute_process(
  COMMAND "${XZ_EXECUTABLE}" -F lzma -f -9 -c "${TARGET_ELF}"
  OUTPUT_FILE "${TARGET_ELF}.lzma"
  RESULT_VARIABLE XZ_RESULT
)
if(NOT XZ_RESULT EQUAL 0)
  message(FATAL_ERROR "failed to compress ${TARGET_ELF}")
endif()
if(NOT EXISTS "${TARGET_ELF}.lzma")
  message(FATAL_ERROR "failed to produce ${TARGET_ELF}.lzma")
endif()

message(STATUS "packed: ${TARGET_ELF}.lzma (size: ${TARGET_ELF}.lzma.size, sha1: ${TARGET_ELF}.sha1)")
