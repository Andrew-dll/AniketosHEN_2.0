###################################################################################################
# AniketosHEN platform leaves: fs / log / net / notify
###################################################################################################

cmake_minimum_required(VERSION 3.20)

set(basename "aniketos_platform")
project(${basename} C)

aniketos_module_prologue(C_STANDARD 11)
set(D_CWD "${PROJECT_SOURCE_DIR}")

set(ANIKETOS_CJSON_SOURCE "${ANIKETOSHEN_THIRD_PARTY_DIR}/cjson/cJSON.cpp")
set_source_files_properties("${ANIKETOS_CJSON_SOURCE}" PROPERTIES
  LANGUAGE C
  COMPILE_OPTIONS "-Wno-unreachable-code-generic-assoc"
)

add_library(${PROJECT_NAME} STATIC
  source/boot_safety.c
  source/fs.c
  source/fs_if_changed.c
  source/migrate.c
  source/migrate_config.c
  source/migrate_tree.c
  source/net.c
  source/notify.c
  source/notify_i18n.c
  source/notify_toast.c
  source/report.c
  "${ANIKETOS_CJSON_SOURCE}"
)
set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}")

find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(I18N_DIR "${PROJECT_ROOT}/i18n")
set(I18N_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(NOTIFY_I18N_CATALOG "${I18N_GENERATED_DIR}/notify_i18n_catalog.inc")
file(GLOB I18N_LOCALE_JSON CONFIGURE_DEPENDS "${I18N_DIR}/*.json")
add_custom_command(
  OUTPUT "${NOTIFY_I18N_CATALOG}"
  COMMAND "${Python3_EXECUTABLE}" "${I18N_DIR}/generate_catalog.py"
    --locales-dir "${I18N_DIR}"
    --catalog notifications
    --output "${NOTIFY_I18N_CATALOG}"
  DEPENDS
    "${I18N_DIR}/generate_catalog.py"
    ${I18N_LOCALE_JSON}
  COMMENT "Generating notification i18n catalog"
  VERBATIM
)
add_custom_target(aniketos_platform_i18n_catalog DEPENDS "${NOTIFY_I18N_CATALOG}")
add_dependencies(${PROJECT_NAME} aniketos_platform_i18n_catalog)
if(TARGET aniketos_version)
  add_dependencies(${PROJECT_NAME} aniketos_version)
endif()

set(CMAKE_C_FLAGS "${ANIKETOS_PS5_TARGET_FLAGS_MARCH} -fPIC -fstack-protector-all -O2 -Wall -Wextra -Werror")

target_include_directories(${PROJECT_NAME}
  PUBLIC  "${D_CWD}/include"
  PRIVATE "${PROJECT_ROOT}/include" "${I18N_GENERATED_DIR}"
          "${ANIKETOSHEN_THIRD_PARTY_DIR}/cjson"
)
