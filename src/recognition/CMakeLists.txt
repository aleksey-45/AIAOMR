# recognition 层 target。团队只增删本目录源码，不改顶层 CMake。
# 目录约定：classify/ layout/ prompts/ evidence/ tests/。
# 源文件统一用根递归 glob + 排除 /tests/（与其它层一致）。

add_library(aiaomr_recognition_api INTERFACE)
target_include_directories(aiaomr_recognition_api INTERFACE "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(aiaomr_recognition_api INTERFACE aiaomr_common)

file(GLOB_RECURSE AIAOMR_RECOGNITION_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
list(FILTER AIAOMR_RECOGNITION_SOURCES EXCLUDE REGEX "/tests/")

add_library(aiaomr_recognition STATIC ${AIAOMR_RECOGNITION_SOURCES})
target_include_directories(aiaomr_recognition PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(aiaomr_recognition
    PUBLIC aiaomr_recognition_api
    PRIVATE aiaomr_opencv aiaomr_curl
)
aiaomr_enable_pch(aiaomr_recognition OPENCV)

if(BUILD_TESTING)
    file(GLOB_RECURSE AIAOMR_RECOGNITION_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    list(FILTER AIAOMR_RECOGNITION_TEST_SOURCES EXCLUDE REGEX "/fixtures/")
    if(AIAOMR_RECOGNITION_TEST_SOURCES)
        aiaomr_add_test(aiaomr_recognition_tests
            SOURCES ${AIAOMR_RECOGNITION_TEST_SOURCES}
            LABELS recognition
        )
        target_link_libraries(aiaomr_recognition_tests PRIVATE aiaomr_recognition)
        target_compile_definitions(aiaomr_recognition_tests PRIVATE
            AIAOMR_TEST_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
        )
    endif()
endif()
