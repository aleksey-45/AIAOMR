file(GLOB_RECURSE AIAOMR_WRITERS_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
list(FILTER AIAOMR_WRITERS_SOURCES EXCLUDE REGEX "/tests/")
add_library(aiaomr_writers STATIC ${AIAOMR_WRITERS_SOURCES})
target_include_directories(aiaomr_writers PUBLIC "${PROJECT_SOURCE_DIR}/include")
# public 头依赖 common + assemble 的 public API，依赖必须显式 PUBLIC（A5）；不再直接依赖 measure/skeleton。
target_link_libraries(aiaomr_writers PUBLIC aiaomr_common aiaomr_assemble)
aiaomr_enable_pch(aiaomr_writers)

if(BUILD_TESTING)
    file(GLOB_RECURSE AIAOMR_WRITERS_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    list(FILTER AIAOMR_WRITERS_TEST_SOURCES EXCLUDE REGEX "/fixtures/")
    if(AIAOMR_WRITERS_TEST_SOURCES)
        aiaomr_add_test(aiaomr_writers_tests
            SOURCES ${AIAOMR_WRITERS_TEST_SOURCES}
            LABELS writers
        )
        target_link_libraries(aiaomr_writers_tests PRIVATE aiaomr_writers)
    endif()
endif()
