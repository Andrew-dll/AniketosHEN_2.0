###################################################################################################
# AniketosHEN keyboard & mouse for games
#   aniketos_kbm_profile  editable profile, names, JSON store, compiler (shellui, daemon)
# The engine (kbm_engine, kbm_analog) runs inside the game, no heap, no JSON: kbm_agent
# compiles those two sources itself.
###################################################################################################

cmake_minimum_required(VERSION 3.20)

set(basename "aniketos_kbm")
project(${basename} C CXX)

aniketos_module_prologue(C_STANDARD 11 CXX_STANDARD 20)

set(D_CWD "${PROJECT_SOURCE_DIR}")

set(CMAKE_C_FLAGS "${ANIKETOS_PS5_TARGET_FLAGS_MARCH} ")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fPIC -fstack-protector-all")
set(CMAKE_CXX_FLAGS "${CMAKE_C_FLAGS} -O2 -Wall -Wextra -Werror -fno-exceptions")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -g0 -O2")

add_library(aniketos_kbm_profile STATIC
  source/kbm_profile.cpp
  source/kbm_names.cpp
  source/kbm_store.cpp
)
set_target_properties(aniketos_kbm_profile PROPERTIES OUTPUT_NAME "aniketos_kbm_profile")
target_include_directories(aniketos_kbm_profile
  PUBLIC  "${D_CWD}/include"
  PUBLIC  "${PROJECT_ROOT}/include"
  PRIVATE "${PROJECT_ROOT}/lib/aniketos/platform/include"
  PRIVATE "${ANIKETOSHEN_THIRD_PARTY_DIR}/cjson"
)
add_dependencies(aniketos_kbm_profile aniketos_platform)

# cJSON and aniketos_platform symbols come from the final link unit (shellui and
# the daemon compile third_party/cjson into their ELF), as in libaniketos_ipc.
