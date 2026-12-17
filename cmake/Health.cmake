# 健康门禁：把离线静态检查器注册为 ctest `health` 测试（fail-closed）。
#
# 约定：
# - 只放离线检查器，不启动 CLI/评估/基准，不发网络请求；
# - 检查器违规必须以非 0 退出码结束，这里不加 WILL_FAIL，ctest 直接红；
# - 解释器优先显式 -DAIAOMR_HEALTH_PYTHON=<python>，其次 CMake 找到的 Python 3.10+，
#   最后是仓库本地 .venv；都没有时 configure 直接失败，避免门禁被静默跳过。
include_guard(GLOBAL)

find_package(Python3 3.10 COMPONENTS Interpreter QUIET)
set(AIAOMR_HEALTH_PYTHON "" CACHE FILEPATH
    "Python 3.10+ interpreter for ctest health checks (auto-detected when empty)")
set(_aiaomr_health_python "${AIAOMR_HEALTH_PYTHON}")
if(NOT _aiaomr_health_python)
    if(Python3_Interpreter_FOUND)
        set(_aiaomr_health_python "${Python3_EXECUTABLE}")
    elseif(EXISTS "${CMAKE_SOURCE_DIR}/.venv/Scripts/python.exe")
        set(_aiaomr_health_python "${CMAKE_SOURCE_DIR}/.venv/Scripts/python.exe")
    elseif(EXISTS "${CMAKE_SOURCE_DIR}/.venv/bin/python3")
        set(_aiaomr_health_python "${CMAKE_SOURCE_DIR}/.venv/bin/python3")
    endif()
endif()
if(NOT EXISTS "${_aiaomr_health_python}")
    message(FATAL_ERROR
        "ctest health 需要 Python 3.10+（离线检查器），未找到可用解释器。"
        "请安装 Python 3.10+、创建 .venv，或传 -DAIAOMR_HEALTH_PYTHON=<python.exe>。")
endif()
message(STATUS "Health checks Python: ${_aiaomr_health_python}")

# 健康测试：aiaomr_add_health_test(<name> <repo-relative script> [ARGS ...])
function(aiaomr_add_health_test name script)
    cmake_parse_arguments(ARG "" "" "ARGS" ${ARGN})
    add_test(NAME ${name}
        COMMAND "${_aiaomr_health_python}" "${CMAKE_SOURCE_DIR}/${script}" ${ARG_ARGS}
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(${name} PROPERTIES
        LABELS "health"
        ENVIRONMENT "PYTHONIOENCODING=utf-8")
endfunction()

aiaomr_add_health_test(health_layers tools/check_layers.py)
aiaomr_add_health_test(health_format tools/check_format.py)
aiaomr_add_health_test(health_config_defaults tools/check_config_defaults.py ARGS --quiet)
aiaomr_add_health_test(health_spec_counts tools/check_spec_counts.py)
aiaomr_add_health_test(health_units tools/assessment/check_units.py ARGS --strict)
# C4 证据准入（CAL-1）：--strict-evidence 以 tools/calibration_evidence_manifest.json 为基线
# 只减不增放行未变 legacy；新/改阈值缺 measured/derivation+owner+selection、calibrated 回退、
# uncalibrated/comment_only/owner/selection/px/legacy 预算超出均 fail-closed。
aiaomr_add_health_test(health_calibration_registry tools/check_calibration_registry.py ARGS --strict-evidence)
# PX-1 绝对 px/luma/chroma 阈值门禁：新绝对阈值未登记/legacy 超预算/strict 证据缺失均 fail-closed。
aiaomr_add_health_test(health_px_thresholds tools/check_px_thresholds.py ARGS --strict)
