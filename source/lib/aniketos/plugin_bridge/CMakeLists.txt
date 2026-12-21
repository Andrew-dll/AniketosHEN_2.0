cmake_minimum_required(VERSION 3.20)

set(basename "aniketos_plugin_bridge")
project(${basename} CXX)

aniketos_module_prologue(CXX_STANDARD 20)
set(D_CWD "${PROJECT_SOURCE_DIR}")

add_library(${PROJECT_NAME} STATIC source/plugin_ui_bridge.cpp)
set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${PROJECT_NAME}")
set(CMAKE_CXX_FLAGS "${ANIKETOS_PS5_TARGET_FLAGS_MARCH} -fPIC -fstack-protector-all -O2 -Wall -Wextra -Werror")

target_include_directories(${PROJECT_NAME}
  PUBLIC "${D_CWD}/include"
  PRIVATE "${PROJECT_ROOT}/lib/aniketos/plugin_ui/include")
target_link_libraries(${PROJECT_NAME} PUBLIC aniketos_plugin_ui)
add_dependencies(${PROJECT_NAME} aniketos_plugin_ui)
