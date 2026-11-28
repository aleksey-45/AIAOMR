file(GLOB AIAOMR_CLI_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp")
add_executable(aiaomr ${AIAOMR_CLI_SOURCES})
target_link_libraries(aiaomr PRIVATE
    aiaomr_recognition
    aiaomr_purify
    aiaomr_skeleton
    aiaomr_measure
    aiaomr_writers
    aiaomr_cli11
)

aiaomr_copy_runtime_dlls(aiaomr)

if(BUILD_TESTING)
    file(GLOB_RECURSE AIAOMR_CLI_TEST_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp")
    if(AIAOMR_CLI_TEST_SOURCES)
        # 测 CLI 编排辅助（timing / --input 顺序）与跨层配置 parity（configs/*.toml vs struct 默认值）。
        aiaomr_add_test(aiaomr_cli_tests
            SOURCES ${AIAOMR_CLI_TEST_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/timing.cpp"
                    "${CMAKE_CURRENT_SOURCE_DIR}/paths.cpp"
            LABELS cli
        )
        target_link_libraries(aiaomr_cli_tests PRIVATE
            aiaomr_common
            aiaomr_recognition
            aiaomr_purify
            aiaomr_skeleton
            aiaomr_measure
        )
        target_compile_definitions(aiaomr_cli_tests PRIVATE
            AIAOMR_CONFIGS_DIR="${PROJECT_SOURCE_DIR}/configs")
        target_include_directories(aiaomr_cli_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endif()
