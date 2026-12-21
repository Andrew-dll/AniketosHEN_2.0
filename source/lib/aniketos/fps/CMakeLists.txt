cmake_minimum_required(VERSION 3.20)
set(basename "aniketos_fps")
project(${basename} C CXX)

aniketos_module_prologue(C_STANDARD 11 CXX_STANDARD 20)
set(D_CWD "${PROJECT_SOURCE_DIR}")

add_library(${PROJECT_NAME} STATIC
  source/fps_formula.cpp
  source/fps_dce.cpp
  source/fps_agc.cpp
  source/fps_publish.cpp
  source/fps_bc.cpp
  ${PROJECT_ROOT}/lib/aniketos/detour/source/hde64.cpp
)
set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}")

set(CMAKE_C_FLAGS "${ANIKETOS_PS5_TARGET_FLAGS_MARCH} -fPIC -fstack-protector-all")
set(CMAKE_CXX_FLAGS "${CMAKE_C_FLAGS} -O2 -Wall -Wextra -Werror -fno-exceptions")

target_include_directories(${PROJECT_NAME}
  PUBLIC  "${D_CWD}/include"
  PRIVATE "${PROJECT_ROOT}/include"
  PRIVATE "${PROJECT_ROOT}/lib/aniketos/proc/include"
  PRIVATE "${PROJECT_ROOT}/lib/aniketos/platform/include"
  PRIVATE "${PROJECT_ROOT}/lib/hijacker/include"
  PRIVATE "${PROJECT_ROOT}/lib/aniketos/detour/include"
)

add_dependencies(${PROJECT_NAME} aniketos_proc aniketos_platform hijacker)
