# 第三方依赖：路径固定在 third_party/（不提交），CI/本地由 tools/fetch_deps.py 准备。
include_guard(GLOBAL)

set(AIAOMR_THIRD_PARTY "${CMAKE_CURRENT_LIST_DIR}/../third_party"
    CACHE PATH "Path to prebuilt third-party dependencies")

set(_aiaomr_include "${AIAOMR_THIRD_PARTY}/include")

# --- header-only: nlohmann/json / toml++ / CLI11 ---
add_library(aiaomr_json INTERFACE)
target_include_directories(aiaomr_json INTERFACE "${_aiaomr_include}")

add_library(aiaomr_toml INTERFACE)
target_include_directories(aiaomr_toml INTERFACE "${_aiaomr_include}")

add_library(aiaomr_cli11 INTERFACE)
target_include_directories(aiaomr_cli11 INTERFACE "${_aiaomr_include}")

# --- OpenCV（prebuilt，core/imgproc/imgcodecs 足够） ---
set(OpenCV_DIR "${AIAOMR_THIRD_PARTY}/opencv/build" CACHE PATH "OpenCV build dir")
find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs)
add_library(aiaomr_opencv INTERFACE)
target_include_directories(aiaomr_opencv INTERFACE ${OpenCV_INCLUDE_DIRS})
target_link_libraries(aiaomr_opencv INTERFACE ${OpenCV_LIBS})

# 运行期把 OpenCV DLL 拷到可执行文件旁，测试/CLI 免改 PATH。
file(GLOB AIAOMR_OPENCV_DLLS "${AIAOMR_THIRD_PARTY}/opencv/build/x64/vc16/bin/*.dll")
function(aiaomr_copy_runtime_dlls target)
    foreach(dll IN LISTS AIAOMR_OPENCV_DLLS)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dll}"
                    "$<TARGET_FILE_DIR:${target}>")
    endforeach()
endfunction()

# --- libcurl（recognition 的 VLM 客户端） ---
set(CURL_ROOT "${AIAOMR_THIRD_PARTY}/curl/install" CACHE PATH "libcurl install prefix")
set(CURL_USE_STATIC_LIBS ON)
list(PREPEND CMAKE_PREFIX_PATH "${CURL_ROOT}")
find_package(CURL REQUIRED)
add_library(aiaomr_curl INTERFACE)
target_include_directories(aiaomr_curl INTERFACE ${CURL_INCLUDE_DIRS})
target_link_libraries(aiaomr_curl INTERFACE ${CURL_LIBRARIES})

# --- Catch2 amalgamated（测试） ---
add_library(aiaomr_catch2 STATIC "${AIAOMR_THIRD_PARTY}/catch2/catch_amalgamated.cpp")
target_include_directories(aiaomr_catch2 SYSTEM PUBLIC "${_aiaomr_include}/catch2")
target_compile_definitions(aiaomr_catch2 PUBLIC CATCH_AMALGAMATED_CUSTOM_MAIN)
