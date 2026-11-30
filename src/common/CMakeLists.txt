file(GLOB AIAOMR_COMMON_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/review/*.cpp"
)
add_library(aiaomr_common STATIC ${AIAOMR_COMMON_SOURCES})

target_include_directories(aiaomr_common PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(aiaomr_common
    PUBLIC aiaomr_json aiaomr_toml
    PRIVATE aiaomr_opencv
)

if(BUILD_TESTING)
    file(GLOB AIAOMR_COMMON_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_main.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/*.cpp"
    )
    aiaomr_add_test(aiaomr_common_tests
        SOURCES ${AIAOMR_COMMON_TEST_SOURCES}
        LABELS common
    )
    target_link_libraries(aiaomr_common_tests PRIVATE aiaomr_common)
endif()
