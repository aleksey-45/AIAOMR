file(GLOB_RECURSE AIAOMR_MEASURE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
list(FILTER AIAOMR_MEASURE_SOURCES EXCLUDE REGEX "/tests/")
add_library(aiaomr_measure STATIC ${AIAOMR_MEASURE_SOURCES})
target_include_directories(aiaomr_measure PUBLIC "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(aiaomr_measure PUBLIC aiaomr_skeleton PRIVATE aiaomr_opencv)
aiaomr_enable_pch(aiaomr_measure OPENCV)

if(BUILD_TESTING)
    file(GLOB_RECURSE AIAOMR_MEASURE_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    list(FILTER AIAOMR_MEASURE_TEST_SOURCES EXCLUDE REGEX "/fixtures/")
    if(AIAOMR_MEASURE_TEST_SOURCES)
        aiaomr_add_test(aiaomr_measure_tests
            SOURCES ${AIAOMR_MEASURE_TEST_SOURCES}
            LABELS measure
        )
        target_link_libraries(aiaomr_measure_tests PRIVATE aiaomr_measure aiaomr_opencv)
    endif()
endif()
