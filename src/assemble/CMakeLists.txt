file(GLOB_RECURSE AIAOMR_ASSEMBLE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
list(FILTER AIAOMR_ASSEMBLE_SOURCES EXCLUDE REGEX "/tests/")
add_library(aiaomr_assemble STATIC ${AIAOMR_ASSEMBLE_SOURCES})
target_include_directories(aiaomr_assemble PUBLIC "${PROJECT_SOURCE_DIR}/include")
# public 头直接包含 common/measure/skeleton 的 public API，依赖必须显式 PUBLIC（A5）。
target_link_libraries(aiaomr_assemble PUBLIC aiaomr_common aiaomr_measure aiaomr_skeleton)
aiaomr_enable_pch(aiaomr_assemble)

if(BUILD_TESTING)
    file(GLOB_RECURSE AIAOMR_ASSEMBLE_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    list(FILTER AIAOMR_ASSEMBLE_TEST_SOURCES EXCLUDE REGEX "/fixtures/")
    if(AIAOMR_ASSEMBLE_TEST_SOURCES)
        aiaomr_add_test(aiaomr_assemble_tests
            SOURCES ${AIAOMR_ASSEMBLE_TEST_SOURCES}
            LABELS assemble
        )
        target_link_libraries(aiaomr_assemble_tests PRIVATE aiaomr_assemble)
    endif()
endif()
