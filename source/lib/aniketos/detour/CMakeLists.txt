###################################################################################################
# AniketosHEN shared Detour + hde64 (shellui injectees)
###################################################################################################

cmake_minimum_required(VERSION 3.20)

set(basename "aniketos_detour")
project(${basename} C CXX)

aniketos_module_prologue(C_STANDARD 11 CXX_STANDARD 20)

set(D_CWD "${PROJECT_SOURCE_DIR}")

add_library(${PROJECT_NAME} STATIC
  source/detour.cpp
  source/hde64.cpp
  source/hotpatch.cpp
  source/trampoline_arena.cpp
  source/x64_relocator.cpp
)
set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}")

set(CMAKE_C_FLAGS "${ANIKETOS_PS5_TARGET_FLAGS_MARCH} ")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC -fstack-protector-all")
set(CMAKE_CXX_FLAGS "${CMAKE_C_FLAGS} -O2 -Wall -Wextra -Werror -fno-exceptions")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -g0 -O2")

target_include_directories(${PROJECT_NAME}
  PUBLIC  "${D_CWD}/include"
  PRIVATE "${PROJECT_ROOT}/include"
  PUBLIC  "${PROJECT_ROOT}/lib/aniketos/platform/include"
  PRIVATE "${PROJECT_ROOT}/lib/aniketos/ipc/include"
)

# Logging symbols (shellui_log) come from aniketos_ipc at final link.
add_dependencies(${PROJECT_NAME} aniketos_ipc)

