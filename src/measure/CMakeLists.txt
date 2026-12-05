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
    list(FILTER AIAOMR_MEASURE_TEST_SOURCES EXCLUDE REGEX "/diagnostics/")
    list(FILTER AIAOMR_MEASURE_TEST_SOURCES EXCLUDE REGEX "/fixtures/")
    if(AIAOMR_MEASURE_TEST_SOURCES)
        aiaomr_add_test(aiaomr_measure_tests
            SOURCES ${AIAOMR_MEASURE_TEST_SOURCES}
            LABELS measure
        )
        target_link_libraries(aiaomr_measure_tests PRIVATE aiaomr_measure aiaomr_opencv)
    endif()

    # 真实页诊断（env-gated，需 AIAOMR_ASSESSMENT_DIR）：默认不进 aiaomr_measure_tests，
    # 也不参与默认 ctest；显式构建 aiaomr_measure_diagnostics 后手动运行。
    # 否则默认 ctest 全绿但诊断用例只 SUCCEED 跳过，掩盖未覆盖。
    file(GLOB_RECURSE AIAOMR_MEASURE_DIAGNOSTIC_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/diagnostics/*.cpp")
    list(FILTER AIAOMR_MEASURE_DIAGNOSTIC_SOURCES EXCLUDE REGEX "/fixtures/")
    if(AIAOMR_MEASURE_DIAGNOSTIC_SOURCES)
        aiaomr_add_test(aiaomr_measure_diagnostics
            SOURCES ${AIAOMR_MEASURE_DIAGNOSTIC_SOURCES}
                    "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_main.cpp"
            LABELS measure-diagnostics
        )
        target_link_libraries(aiaomr_measure_diagnostics PRIVATE aiaomr_measure aiaomr_opencv)
        set_tests_properties(aiaomr_measure_diagnostics PROPERTIES DISABLED TRUE)
    endif()
endif()
