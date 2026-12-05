# common 层 target。源文件统一用根递归 glob + 排除 /tests/（与其它层一致）。
file(GLOB_RECURSE AIAOMR_COMMON_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
list(FILTER AIAOMR_COMMON_SOURCES EXCLUDE REGEX "/tests/")

add_library(aiaomr_common STATIC ${AIAOMR_COMMON_SOURCES})

target_include_directories(aiaomr_common PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(aiaomr_common
    PUBLIC aiaomr_json aiaomr_toml
    PRIVATE aiaomr_opencv
)
aiaomr_enable_pch(aiaomr_common)

if(BUILD_TESTING)
    file(GLOB_RECURSE AIAOMR_COMMON_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    list(FILTER AIAOMR_COMMON_TEST_SOURCES EXCLUDE REGEX "/fixtures/")
    aiaomr_add_test(aiaomr_common_tests
        SOURCES ${AIAOMR_COMMON_TEST_SOURCES}
        LABELS common
    )
    target_link_libraries(aiaomr_common_tests PRIVATE aiaomr_common)
endif()
