# AIAOMR 顶层 CMake。每层一个 target，依赖方向固定：
# recognition -> purify -> skeleton -> measure -> assemble -> writers，cli 只依赖各层 public API。

cmake_minimum_required(VERSION 3.25)

project(aiaomr LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# PCH 默认开：只影响编译速度，不改源码/头文件/层依赖；要 A/B 时 -DAIAOMR_ENABLE_PCH=OFF。
option(AIAOMR_ENABLE_PCH "Precompile common/json + OpenCV headers for heavy targets" ON)

if(MSVC)
    # VS generator 默认按工程并行；/MP 让同一工程内的多个 .cpp 也并行编译。
    # Ninja 已经按 -j 并行，叠加 /MP 只会产生嵌套并发，故仅 VS generator 启用。
    if(CMAKE_GENERATOR MATCHES "Visual Studio")
        add_compile_options(/MP)
    endif()
    add_compile_options(/W4 /permissive- /utf-8 /EHsc)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CTest)
include(Dependencies)
include(Helpers)
include(Pch)
include(Health)

add_subdirectory(src/common)
add_subdirectory(src/recognition)
add_subdirectory(src/purify)
add_subdirectory(src/skeleton)
add_subdirectory(src/measure)
add_subdirectory(src/assemble)
add_subdirectory(src/writers)
add_subdirectory(src/cli)
