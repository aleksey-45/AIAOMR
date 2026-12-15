"""tools/check_layers.py 自测：include 方向/引号/尖括号/反斜杠、MeasureCrop 数据流、
公共头预算、当前树与 CLI 退出码。

运行：.venv\\Scripts\\python.exe -m pytest tools/tests -q
"""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

TOOLS_DIR = Path(__file__).resolve().parents[1]
REPO_ROOT = TOOLS_DIR.parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import check_layers

LAYERS = ("common", "recognition", "purify", "skeleton", "measure", "writers")
BUDGET_RELS = tuple(sorted(check_layers.PUBLIC_HEADER_BUDGETS))


def _write(path: Path, text: str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


def _make_valid_tree(root: Path) -> Path:
    """最小合法树：2 个 measure 源文件 + 6 个公共头（预算表全覆盖）。"""
    _write(root / "src/measure/staff/a.cpp", '#include "aiaomr/measure/api.hpp"\n')
    _write(root / "src/measure/staff/helper.cpp", "int helper() { return 0; }\n")
    for layer in LAYERS:
        rel = f"include/aiaomr/{layer}/api.hpp"
        _write(root / rel, "// public header\n" * 2)
    return root


def _run_script(script: Path, cwd: Path, *args: str) -> subprocess.CompletedProcess[str]:
    env = dict(os.environ)
    env["PYTHONIOENCODING"] = "utf-8"
    return subprocess.run(
        [sys.executable, str(script), *args],
        cwd=cwd,
        env=env,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
    )


def _copy_checker_into_tree(root: Path) -> Path:
    script = root / "tools" / "check_layers.py"
    script.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(TOOLS_DIR / "check_layers.py", script)
    return script


# ---------------------------------------------------------------------------
# docstring 现状
# ---------------------------------------------------------------------------


def test_docstring_reflects_standalone_status():
    doc = check_layers.__doc__ or ""
    assert "接 ctest label=health" not in doc
    assert "未接入" in doc
    assert "P2-4" in doc


# ---------------------------------------------------------------------------
# include 检查
# ---------------------------------------------------------------------------

INCLUDE_CASES = [
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        '#include "aiaomr/skeleton/api.hpp"',
        None,
        id="quote-allowed",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        "#include <aiaomr/skeleton/api.hpp>",
        None,
        id="angle-allowed",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        '#include "aiaomr\\skeleton\\api.hpp"',
        None,
        id="backslash-quote-allowed",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        '#include "aiaomr/purify/api.hpp"',
        "非允许层",
        id="quote-disallowed",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        "#include <aiaomr/purify/api.hpp>",
        "非允许层",
        id="angle-disallowed",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        "#include <aiaomr\\purify\\api.hpp>",
        "非允许层",
        id="backslash-angle-disallowed",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        "#include <vector>",
        None,
        id="system-header-ignored",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        '#include "src/measure/internal.hpp"',
        None,
        id="src-prefix-same-layer",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        '#include "src/skeleton/internal.hpp"',
        "跨层",
        id="src-prefix-other-layer",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        '#include "..\\api\\internal.hpp"',
        None,
        id="relative-backslash-same-layer",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        '#include "../../skeleton/internal.hpp"',
        "跨层",
        id="relative-other-layer-internal",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        '#include "../../../include/aiaomr/skeleton/api.hpp"',
        None,
        id="relative-allowed-public",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        '#include "../../../include/aiaomr/purify/api.hpp"',
        "非允许层",
        id="relative-disallowed-public",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        '#include "../../../../outside.hpp"',
        "越出仓库",
        id="relative-escapes-repo",
    ),
    pytest.param(
        "measure",
        "src/measure/staff/probe.cpp",
        '// #include "aiaomr/purify/api.hpp"',
        None,
        id="commented-include-ignored",
    ),
    # public 头：反向依赖 / include 内部头
    pytest.param(
        "measure",
        "include/aiaomr/measure/api.hpp",
        "#include <aiaomr/skeleton/api.hpp>",
        None,
        id="public-angle-allowed",
    ),
    pytest.param(
        "measure",
        "include/aiaomr/measure/api.hpp",
        '#include "../skeleton/api.hpp"',
        None,
        id="public-relative-allowed",
    ),
    pytest.param(
        "measure",
        "include/aiaomr/measure/api.hpp",
        '#include "aiaomr/purify/api.hpp"',
        "非允许层",
        id="public-quote-disallowed",
    ),
    pytest.param(
        "measure",
        "include/aiaomr/measure/api.hpp",
        '#include "../purify/api.hpp"',
        "非允许层",
        id="public-relative-disallowed",
    ),
    pytest.param(
        "measure",
        "include/aiaomr/measure/api.hpp",
        '#include "src/measure/internal.hpp"',
        "public 头 include 了内部头",
        id="public-src-prefix-internal",
    ),
    pytest.param(
        "measure",
        "include/aiaomr/measure/api.hpp",
        '#include "../../../src/measure/internal.hpp"',
        "public 头 include 了内部头",
        id="public-relative-internal",
    ),
]


@pytest.mark.parametrize("layer,rel_source,include_line,needle", INCLUDE_CASES)
def test_include_direction_cases(
    tmp_path: Path, layer: str, rel_source: str, include_line: str, needle: str | None
) -> None:
    path = _write(tmp_path / rel_source, include_line + "\n")
    errors = check_layers.check_includes(path, layer, tmp_path)
    if needle is None:
        assert errors == []
    else:
        assert any(needle in error for error in errors), errors


def test_include_check_reports_line_numbers(tmp_path: Path) -> None:
    path = _write(
        tmp_path / "src/measure/staff/probe.cpp",
        '#include "aiaomr/skeleton/api.hpp"\n'
        '#include "aiaomr/purify/api.hpp"\n',
    )
    errors = check_layers.check_includes(path, "measure", tmp_path)
    assert len(errors) == 1
    assert "src/measure/staff/probe.cpp:2:" in errors[0]
    assert "非允许层" in errors[0]


# ---------------------------------------------------------------------------
# MeasureCrop 契约扫描
# ---------------------------------------------------------------------------

PROBE_SIG = (
    "void probe(const skeleton::MeasureCrop& crop, "
    "const skeleton::MeasureCrop* ptr) {"
)


def _probe(body: str) -> str:
    return (
        '#include "aiaomr/skeleton/api.hpp"\n'
        f"{PROBE_SIG}\n"
        f"{body}\n"
        "}\n"
    )


def _contract_scan(
    tmp_path: Path,
    code: str,
    rel: str = "src/measure/staff/probe.cpp",
    exemptions: dict[tuple[str, str], str] | None = None,
):
    path = _write(tmp_path / rel, code)
    return check_layers.analyze_measure_contract(path, tmp_path, exemptions)


VIOLATION_CASES = [
    pytest.param(
        "const auto& c = crop; int v = c.page;", "MeasureCrop", "page", id="alias-read"
    ),
    pytest.param("int v = ptr->box.x;", "MeasureCrop", "box", id="pointer-arrow"),
    pytest.param(
        "int v = (*ptr).time_beats;", "MeasureCrop", "time_beats", id="pointer-deref"
    ),
    pytest.param(
        "int v = (*crop).time_beats;", "MeasureCrop", "time_beats", id="deref-value-crop"
    ),
    pytest.param("int v = ptr[0].page;", "MeasureCrop", "page", id="pointer-index"),
    pytest.param(
        "int v = crop.rows[0].time_beats;",
        "MeasureRow",
        "time_beats",
        id="rows-index",
    ),
    pytest.param(
        "for (const auto& row : crop.rows) { int v = row.time_beats; }",
        "MeasureRow",
        "time_beats",
        id="rows-for-auto",
    ),
    pytest.param(
        "for (const skeleton::MeasureRow& row : crop.rows) "
        "{ int v = row.time_beats; }",
        "MeasureRow",
        "time_beats",
        id="rows-for-typed",
    ),
    pytest.param(
        "auto& row = crop.rows[0]; int v = row.page;", "MeasureRow", "page", id="rows-alias"
    ),
    pytest.param(
        "auto* p = &crop; int v = p->system;", "MeasureCrop", "system", id="pointer-alias"
    ),
    pytest.param(
        "const auto& c = *ptr; int v = c.time_beats;",
        "MeasureCrop",
        "time_beats",
        id="deref-alias",
    ),
    pytest.param(
        "int v = crop.rows.at(0).time_beats;",
        "MeasureRow",
        "time_beats",
        id="rows-at",
    ),
    pytest.param(
        "int v = crop.rows.front().page;", "MeasureRow", "page", id="rows-front"
    ),
    pytest.param(
        "const auto& c = crop.rows[0]; int v = c.time_beats;",
        "MeasureRow",
        "time_beats",
        id="rows-alias-auto",
    ),
]


@pytest.mark.parametrize("body,owner,field", VIOLATION_CASES)
def test_measure_out_of_contract_reads_rejected(
    tmp_path: Path, body: str, owner: str, field: str
) -> None:
    scan = _contract_scan(tmp_path, _probe(body))
    assert any(f"'{field}'" in error and owner in error for error in scan.errors), scan.errors


def test_measure_allowed_fields_pass(tmp_path: Path) -> None:
    code = _probe(
        "    (void)crop.image.empty();\n"
        "    (void)crop.staff_image.empty();\n"
        "    (void)crop.tab_image.empty();\n"
        "    (void)crop.slide_margin_left.empty();\n"
        "    (void)crop.slide_margin_right.empty();\n"
        "    (void)crop.staff_local_box;\n"
        "    (void)crop.tab_local_box;\n"
        "    (void)crop.staff_lines;\n"
        "    (void)crop.tab_lines;\n"
        "    (void)crop.deg;\n"
        "    (void)crop.index;\n"
        "    (void)crop.glyph_exclusions;\n"
        "    (void)crop.rows.size();\n"
        "    (void)crop.rows.at(0).local_box;\n"
        "    (void)crop.rows.front().kind;\n"
        "    for (const auto& row : crop.rows) {\n"
        "        (void)row.kind;\n"
        "        (void)row.box;\n"
        "        (void)row.local_box;\n"
        "        (void)row.image;\n"
        "        (void)row.lines;\n"
        "    }"
    )
    scan = _contract_scan(tmp_path, code)
    assert scan.errors == []
    assert scan.write_only_rows == []


def test_measure_span_param_and_range_for(tmp_path: Path) -> None:
    code = (
        '#include "aiaomr/skeleton/api.hpp"\n'
        "void probe(std::span<const skeleton::MeasureCrop> crops) {\n"
        "    int a = crops[0].page;\n"
        "    int c = crops.data()[0].box.x;\n"
        "    for (const auto& c : crops) { int b = c.system; }\n"
        "}\n"
    )
    scan = _contract_scan(tmp_path, code)
    assert any("'page'" in e and "MeasureCrop" in e for e in scan.errors), scan.errors
    assert any("'box'" in e and "MeasureCrop" in e for e in scan.errors), scan.errors
    assert any("'system'" in e and "MeasureCrop" in e for e in scan.errors), scan.errors


def test_measure_vector_row_pointer_param(tmp_path: Path) -> None:
    code = (
        '#include "aiaomr/skeleton/api.hpp"\n'
        "void probe(std::vector<const skeleton::MeasureRow*> rows) {\n"
        "    for (const auto* row : rows) { int v = row->time_beats; }\n"
        "}\n"
    )
    scan = _contract_scan(tmp_path, code)
    assert any("'time_beats'" in e and "MeasureRow" in e for e in scan.errors), scan.errors


def test_measure_scan_ignores_non_crop_rows_and_shadowed_names(tmp_path: Path) -> None:
    code = (
        '#include "aiaomr/skeleton/api.hpp"\n'
        "struct Matrix { int rows; };\n"
        "struct Rest { int box; };\n"
        "void unrelated(const common::Image& left, const common::Image& right) {\n"
        "    int a = left.width + right.height;\n"
        "    (void)a;\n"
        "}\n"
        "void lambda_shadow(const skeleton::MeasureCrop& crop, std::vector<int>& v) {\n"
        "    std::sort(v.begin(), v.end(), [](const Rest& left, const Rest& right) {\n"
        "        return left.box < right.box;\n"
        "    });\n"
        "}\n"
        "void matrix_rows() {\n"
        "    Matrix m;\n"
        "    int r = m.rows;\n"
        "    for (int row = 0; row < 3; ++row) { (void)row; }\n"
        "    (void)r;\n"
        "}\n"
        "void comments_and_strings(const skeleton::MeasureCrop& crop) {\n"
        "    // crop.page 与 crop.box 在注释里不应被扫描\n"
        '    const char* s = "crop.page";\n'
        "    (void)crop.deg;\n"
        "    (void)s;\n"
        "}\n"
    )
    scan = _contract_scan(tmp_path, code)
    assert scan.errors == []


def test_measure_write_only_box_not_error_but_reported(tmp_path: Path) -> None:
    scan = _contract_scan(
        tmp_path,
        _probe(
            "    skeleton::MeasureCrop temp = crop;\n"
            "    temp.box = crop.staff_local_box;\n"
            "    int v = crop.box.x;\n"
            "    (void)v;"
        ),
    )
    assert len(scan.errors) == 1, scan.errors
    assert "'box'" in scan.errors[0]
    assert len(scan.write_only_rows) == 1, scan.write_only_rows
    assert "MeasureCrop.box" in scan.write_only_rows[0]


def test_measure_exemption_suppresses_and_reports(tmp_path: Path) -> None:
    rel = "src/measure/staff/probe.cpp"
    code = _probe("int v = crop.page;")
    exemptions = {(rel, "page"): "TODO A4: 测试豁免"}
    scan = _contract_scan(tmp_path, code, exemptions=exemptions)
    assert scan.errors == []
    assert len(scan.exemption_rows) == 1, scan.exemption_rows
    row = scan.exemption_rows[0]
    assert "MeasureCrop.page" in row
    assert "TODO A4: 测试豁免" in row
    assert f"{rel}:" in row
    assert scan.hit_exemptions == {(rel, "page")}

    plain = _contract_scan(tmp_path, code)
    assert plain.errors
    assert "契约外 MeasureCrop 字段 'page'" in plain.errors[0]


def test_measure_tests_are_skipped(tmp_path: Path) -> None:
    path = _write(tmp_path / "src/measure/tests/unit/probe.cpp", _probe("int v = crop.page;"))
    scan = check_layers.analyze_measure_contract(path, tmp_path)
    assert scan.errors == []


def test_stale_exemption_reported(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    stale_key = ("src/measure/staff/a.cpp", "page")
    report = check_layers.collect_checks(root, exemptions={stale_key: "TODO A4: stale"})
    assert report.errors == []
    assert report.exemption_rows == []
    assert any("src/measure/staff/a.cpp: page" in row for row in report.stale_exemptions)


# ---------------------------------------------------------------------------
# 公共头预算
# ---------------------------------------------------------------------------


def test_budget_rows_cover_all_public_headers(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    errors, rows = check_layers.check_public_header_budgets(root)
    assert errors == []
    assert len(rows) == len(check_layers.PUBLIC_HEADER_BUDGETS)
    for rel in BUDGET_RELS:
        assert any(row.startswith(f"{rel}: ") for row in rows)


def test_public_header_over_budget_fails(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    rel = "include/aiaomr/common/api.hpp"
    budget = check_layers.PUBLIC_HEADER_BUDGETS[rel]
    _write(root / rel, "// line\n" * (budget + 1) + "\n" * 10)
    errors, rows = check_layers.check_public_header_budgets(root)
    assert any(rel in error and "预算" in error for error in errors)
    assert any(f"{rel}: {budget + 1}/{budget}" in row for row in rows)
    report = check_layers.collect_checks(root, exemptions={})
    assert any(rel in error for error in report.errors)


def test_public_header_exact_budget_and_blank_lines_pass(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    rel = "include/aiaomr/measure/api.hpp"
    budget = check_layers.PUBLIC_HEADER_BUDGETS[rel]
    _write(root / rel, "// line\n" * budget + "\n" * 25)
    errors, rows = check_layers.check_public_header_budgets(root)
    assert errors == []
    assert any(f"{rel}: {budget}/{budget}" in row for row in rows)


def test_public_header_budget_missing_or_unregistered(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    (root / "include/aiaomr/writers/api.hpp").unlink()
    errors, _ = check_layers.check_public_header_budgets(root)
    assert any("writers/api.hpp" in error and "不存在" in error for error in errors)

    _write(root / "include/aiaomr/extra/api.hpp", "// extra\n")
    errors, _ = check_layers.check_public_header_budgets(root)
    assert any("extra/api.hpp" in error and "未登记" in error for error in errors)


# ---------------------------------------------------------------------------
# 合法树 / 公共头 include / CLI 退出码
# ---------------------------------------------------------------------------


def test_valid_tree_passes_collect_and_cli(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    report = check_layers.collect_checks(root, exemptions={})
    assert report.errors == []
    assert report.source_count == 2
    assert report.header_count == len(check_layers.PUBLIC_HEADER_BUDGETS)

    script = _copy_checker_into_tree(root)
    proc = _run_script(script, root, "--verbose")
    assert proc.returncode == 0, proc.stderr
    assert "ok:" in proc.stdout
    for rel in BUDGET_RELS:
        assert f"{rel}: " in proc.stdout


def test_violation_fixture_cli_exits_1(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    script = _copy_checker_into_tree(root)
    _write(
        root / "src/measure/staff/a.cpp",
        '#include "aiaomr/measure/api.hpp"\n'
        "void probe(const skeleton::MeasureCrop& crop) {\n"
        "    int v = crop.page;\n"
        "}\n",
    )
    proc = _run_script(script, root)
    assert proc.returncode == 1
    assert "契约外 MeasureCrop 字段 'page'" in proc.stderr


def test_collect_checks_scans_public_header_includes(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    _write(root / "include/aiaomr/measure/api.hpp", '#include "aiaomr/purify/api.hpp"\n')
    report = check_layers.collect_checks(root, exemptions={})
    assert any(
        "include/aiaomr/measure/api.hpp" in error and "非允许层" in error
        for error in report.errors
    ), report.errors


# ---------------------------------------------------------------------------
# 当前仓库树（A7 验收：--verbose 报出预算与 A4 豁免）
# ---------------------------------------------------------------------------


def test_repo_tree_passes_collect() -> None:
    report = check_layers.collect_checks(REPO_ROOT)
    assert report.errors == []
    assert report.source_count > 0
    assert report.header_count == len(check_layers.PUBLIC_HEADER_BUDGETS)
    assert len(report.budget_rows) == len(check_layers.PUBLIC_HEADER_BUDGETS)


def test_repo_cli_verbose_reports_budget_and_a4_exemptions() -> None:
    report = check_layers.collect_checks(REPO_ROOT)
    proc = _run_script(TOOLS_DIR / "check_layers.py", REPO_ROOT, "--verbose")
    assert proc.returncode == 0, proc.stderr
    assert "ok:" in proc.stdout
    for rel in BUDGET_RELS:
        assert f"{rel}: " in proc.stdout
    for row in report.exemption_rows:
        assert row in proc.stdout
        assert "TODO A4" in row
    for row in report.write_only_rows:
        assert row in proc.stdout


def test_repo_a4_exemptions_match_cross_measure_reads() -> None:
    """当前树若仍读 cross_measure 的 page/system/box，必须走豁免而非报错。"""
    path = REPO_ROOT / "src/measure/staff/cross_measure.cpp"
    scan = check_layers.analyze_measure_contract(path, REPO_ROOT)
    assert scan.errors == []
    for row in scan.exemption_rows:
        assert "TODO A4" in row
        assert "MeasureCrop." in row
