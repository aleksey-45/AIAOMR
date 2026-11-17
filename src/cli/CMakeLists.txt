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
