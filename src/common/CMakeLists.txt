file(GLOB AIAOMR_COMMON_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
add_library(aiaomr_common STATIC ${AIAOMR_COMMON_SOURCES})

target_include_directories(aiaomr_common PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(aiaomr_common
    PUBLIC aiaomr_json aiaomr_toml
    PRIVATE aiaomr_opencv
)

if(BUILD_TESTING)
    aiaomr_add_test(aiaomr_common_tests
        SOURCES
            tests/test_main.cpp
            tests/unit/result_test.cpp
            tests/unit/rect_test.cpp
            tests/unit/sha256_test.cpp
            tests/unit/review_test.cpp
        LABELS common
    )
    target_link_libraries(aiaomr_common_tests PRIVATE aiaomr_common)
endif()
