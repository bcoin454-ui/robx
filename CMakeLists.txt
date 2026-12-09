cmake_minimum_required(VERSION 3.20)
project(robx LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# BTI/PAC for every object (Luau included) so the final .so carries the BTI
# GNU property and can be pc-called from a BTI-enabled Android process.
add_compile_options(-mbranch-protection=standard)
add_link_options(-Wl,-z,force-bti)

# Path to a vendored Luau checkout (build Luau as a static lib first).
#   git clone --depth 1 https://github.com/luau-lang/luau.git third_party/luau
set(LUAU_DIR "${CMAKE_SOURCE_DIR}/third_party/luau" CACHE PATH "Luau source root")

if(EXISTS "${LUAU_DIR}/VM/include/lua.h")
    set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
    set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(LUAU_BUILD_WEB OFF CACHE BOOL "" FORCE)
    add_subdirectory("${LUAU_DIR}" "${CMAKE_BINARY_DIR}/luau")
else()
    message(FATAL_ERROR "Luau not found at ${LUAU_DIR}. Run scripts/fetch_luau.sh first.")
endif()

find_package(Threads REQUIRED)

add_library(robx SHARED
    src/executor.cpp
    src/unc_api.cpp
    src/loader.cpp
    src/ban_shield.cpp
)

target_include_directories(robx PRIVATE
    src
    "${LUAU_DIR}/VM/include"
    "${LUAU_DIR}/Compiler/include"
)

target_link_libraries(robx PRIVATE
    Luau.VM
    Luau.Compiler
    Threads::Threads
    log
    android
    dl
)

# /W4-equivalent for clang.
# BTI/PAC is mandatory: Android's own binaries are BTI-enabled, and an
# indirectly-called function (our pc-based robx_init) faults unless the library
# carries the BTI GNU property and landing pads.
target_compile_options(robx PRIVATE
    -Wall -Wextra -Wpedantic -Werror=return-type
    -mbranch-protection=standard)

# Export only the documented JNI entrypoint + init hooks.
target_link_options(robx PRIVATE
    "-Wl,--version-script=${CMAKE_SOURCE_DIR}/src/exports.map"
    -Wl,-z,force-bti)

# Root injector executable (module-free deployment path).
add_subdirectory(injector)
