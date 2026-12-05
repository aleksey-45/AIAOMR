# 可选 PCH：把每个 TU 都要解析的固定大头（nlohmann/json，图像层再加 OpenCV core/imgproc）
# 预编译一次。只改构建配置，不改源码、public 头或层依赖。
include_guard(GLOBAL)

# aiaomr_enable_pch(<target> [OPENCV])
#   OPENCV：该 target 直接使用 OpenCV（图像层）；缺省只预编译 common/json。
function(aiaomr_enable_pch target)
    cmake_parse_arguments(ARG "OPENCV" "" "" ${ARGN})
    if(NOT AIAOMR_ENABLE_PCH)
        return()
    endif()
    if(ARG_OPENCV)
        set(_pch_header "${PROJECT_SOURCE_DIR}/cmake/aiaomr_pch.hpp")
    else()
        set(_pch_header "${PROJECT_SOURCE_DIR}/cmake/aiaomr_pch_base.hpp")
    endif()
    target_precompile_headers(${target} PRIVATE "${_pch_header}")
endfunction()
