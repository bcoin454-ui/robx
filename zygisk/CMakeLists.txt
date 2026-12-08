cmake_minimum_required(VERSION 3.20)
project(robx_zygisk LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Point ZYGISK_DIR at a Zygisk-API checkout (e.g. the one shipped with Magisk
# or the zygisk-api repo). It must provide include/zygisk.hpp.
set(ZYGISK_DIR "${CMAKE_SOURCE_DIR}/third_party/zygisk" CACHE PATH "Zygisk API root")

add_library(zygisk SHARED module.cpp)
target_include_directories(zygisk PRIVATE "${ZYGISK_DIR}/include")
target_link_libraries(zygisk PRIVATE log dl)
target_compile_options(zygisk PRIVATE -Wall -Wextra -fvisibility=hidden)

# Zygisk loads modules by the literal name arm64-v8a.so.
set_target_properties(zygisk PROPERTIES PREFIX "" OUTPUT_NAME "arm64-v8a")
