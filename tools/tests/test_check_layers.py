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
        _write(root / f"include/aiaomr/{layer}/api.hpp", "// public header\n" * 2)
    return root


def _run_script(script: Path, cwd: Path, *args: str) -> subprocess.CompletedProcess[str]:
    env = dict(os.environ, PYTHONIOENCODING="utf-8")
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


# ---- include 检查 ----

INCLUDE_CASES = [
    ("src/measure/staff/probe.cpp", '#include "aiaomr/skeleton/api.hpp"', None),
    ("src/measure/staff/probe.cpp", "#include <aiaomr/skeleton/api.hpp>", None),
    ("src/measure/staff/probe.cpp", '#include "aiaomr\\skeleton\\api.hpp"', None),
    ("src/measure/staff/probe.cpp", '#include "aiaomr/purify/api.hpp"', "非允许层"),
    ("src/measure/staff/probe.cpp", "#include <aiaomr/purify/api.hpp>", "非允许层"),
    ("src/measure/staff/probe.cpp", "#include <aiaomr\\purify\\api.hpp>", "非允许层"),
    ("src/measure/staff/probe.cpp", "#include <vector>", None),
    ("src/measure/staff/probe.cpp", '#include "src/measure/internal.hpp"', None),
    ("src/measure/staff/probe.cpp", '#include "src/skeleton/internal.hpp"', "跨层"),
    ("src/measure/staff/probe.cpp", '#include "..\\api\\internal.hpp"', None),
    ("src/measure/staff/probe.cpp", '#include "../../skeleton/internal.hpp"', "跨层"),
    ("src/measure/staff/probe.cpp", '#include "../../../include/aiaomr/skeleton/api.hpp"', None),
    ("src/measure/staff/probe.cpp", '#include "../../../../outside.hpp"', "越出仓库"),
    ("src/measure/staff/probe.cpp", '// #include "aiaomr/purify/api.hpp"', None),
    ("include/aiaomr/measure/api.hpp", "#include <aiaomr/skeleton/api.hpp>", None),
    ("include/aiaomr/measure/api.hpp", '#include "../skeleton/api.hpp"', None),
    ("include/aiaomr/measure/api.hpp", '#include "aiaomr/purify/api.hpp"', "非允许层"),
    ("include/aiaomr/measure/api.hpp", '#include "src/measure/internal.hpp"', "内部头"),
    ("include/aiaomr/measure/api.hpp", '#include "../../../src/measure/internal.hpp"', "内部头"),
]


@pytest.mark.parametrize("rel_source,include_line,needle", INCLUDE_CASES)
def test_include_direction_cases(
    tmp_path: Path, rel_source: str, include_line: str, needle: str | None
) -> None:
    path = _write(tmp_path / rel_source, include_line + "\n")
    errors = check_layers.check_includes(path, "measure", tmp_path)
    if needle is None:
        assert errors == []
    else:
        assert any(needle in error for error in errors), errors


def test_include_check_reports_line_numbers(tmp_path: Path) -> None:
    path = _write(
        tmp_path / "src/measure/staff/probe.cpp",
        '#include "aiaomr/skeleton/api.hpp"\n#include "aiaomr/purify/api.hpp"\n',
    )
    errors = check_layers.check_includes(path, "measure", tmp_path)
    assert len(errors) == 1 and "probe.cpp:2:" in errors[0] and "非允许层" in errors[0]


# ---- MeasureCrop 契约扫描 ----

PROBE_SIG = "void probe(const skeleton::MeasureCrop& crop, const skeleton::MeasureCrop* ptr) {"


def _probe(body: str) -> str:
    return f'#include "aiaomr/skeleton/api.hpp"\n{PROBE_SIG}\n{body}\n}}\n'


def _scan(tmp_path: Path, code: str, exemptions=None, rel: str = "src/measure/staff/probe.cpp"):
    path = _write(tmp_path / rel, code)
    return check_layers.analyze_measure_contract(path, tmp_path, exemptions)


VIOLATION_CASES = [
    ("const auto& c = crop; int v = c.page;", "MeasureCrop", "page"),
    ("int v = ptr->box.x;", "MeasureCrop", "box"),
    ("int v = (*ptr).time_beats;", "MeasureCrop", "time_beats"),
    ("int v = ptr[0].page;", "MeasureCrop", "page"),
    ("int v = crop.rows[0].time_beats;", "MeasureRow", "time_beats"),
    ("int v = crop.rows.at(0).time_beats;", "MeasureRow", "time_beats"),
    ("int v = crop.rows.front().page;", "MeasureRow", "page"),
    ("auto& row = crop.rows[0]; int v = row.page;", "MeasureRow", "page"),
    ("const auto& c = crop.rows[0]; int v = c.time_beats;", "MeasureRow", "time_beats"),
    ("auto* p = &crop; int v = p->system;", "MeasureCrop", "system"),
    ("const auto& c = *ptr; int v = c.time_beats;", "MeasureCrop", "time_beats"),
]


@pytest.mark.parametrize("body,owner,field", VIOLATION_CASES)
def test_measure_out_of_contract_reads_rejected(
    tmp_path: Path, body: str, owner: str, field: str
) -> None:
    scan = _scan(tmp_path, _probe(body))
    assert any(f"'{field}'" in error and owner in error for error in scan.errors), scan.errors


def test_measure_allowed_fields_pass(tmp_path: Path) -> None:
    code = _probe(
        "    (void)crop.image; (void)crop.staff_image; (void)crop.tab_image;\n"
        "    (void)crop.slide_margin_left; (void)crop.slide_margin_right; (void)crop.rows.size();\n"
        "    (void)crop.staff_local_box; (void)crop.tab_local_box; (void)crop.staff_lines;\n"
        "    (void)crop.tab_lines; (void)crop.deg; (void)crop.index; (void)crop.glyph_exclusions;\n"
        "    auto& row = crop.rows[0];\n"
        "    (void)row.kind; (void)row.box; (void)row.local_box; (void)row.image; (void)row.lines;\n"
    )
    assert _scan(tmp_path, code).errors == []


def test_measure_scan_ignores_comments_strings_and_unrelated_names(tmp_path: Path) -> None:
    code = _probe(
        "    // crop.page 与 crop.box 在注释里不应被扫描\n"
        '    const char* s = "crop.page";\n'
        "    (void)crop.deg; (void)s;\n"
    )
    code += (
        "struct Matrix { int rows; int page; };\n"
        "void matrix_rows(Matrix m) { int r = m.rows + m.page; (void)r; }\n"
    )
    assert _scan(tmp_path, code).errors == []


def test_measure_write_only_box_reported_not_error(tmp_path: Path) -> None:
    scan = _scan(
        tmp_path,
        _probe(
            "    skeleton::MeasureCrop temp = crop;\n"
            "    temp.box = crop.staff_local_box;\n"
            "    int v = crop.box.x;\n"
            "    (void)v;"
        ),
    )
    assert len(scan.errors) == 1 and "'box'" in scan.errors[0]
    assert len(scan.write_only_rows) == 1 and "MeasureCrop.box" in scan.write_only_rows[0]


def test_measure_exemption_suppresses_and_reports(tmp_path: Path) -> None:
    rel = "src/measure/staff/probe.cpp"
    code = _probe("int v = crop.page;")
    scan = _scan(tmp_path, code, exemptions={(rel, "page"): "TODO A4: 测试豁免"})
    assert scan.errors == [] and len(scan.exemption_rows) == 1
    row = scan.exemption_rows[0]
    assert "MeasureCrop.page" in row and "TODO A4: 测试豁免" in row and f"{rel}:" in row
    assert scan.hit_exemptions == {(rel, "page")}
    assert "契约外 MeasureCrop 字段 'page'" in _scan(tmp_path, code).errors[0]


def test_measure_tests_are_skipped(tmp_path: Path) -> None:
    path = _write(tmp_path / "src/measure/tests/unit/probe.cpp", _probe("int v = crop.page;"))
    assert check_layers.analyze_measure_contract(path, tmp_path).errors == []


def test_stale_exemption_reported(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    stale = {("src/measure/staff/a.cpp", "page"): "TODO A4: stale"}
    report = check_layers.collect_checks(root, exemptions=stale)
    assert report.errors == [] and report.exemption_rows == []
    assert any("src/measure/staff/a.cpp: page" in row for row in report.stale_exemptions)


# ---- 公共头预算 ----

def test_public_header_budget_rows_and_limits(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    errors, rows = check_layers.check_public_header_budgets(root)
    assert errors == [] and len(rows) == len(check_layers.PUBLIC_HEADER_BUDGETS)
    for rel in BUDGET_RELS:
        assert any(row.startswith(f"{rel}: ") for row in rows)
    rel = "include/aiaomr/common/api.hpp"
    budget = check_layers.PUBLIC_HEADER_BUDGETS[rel]
    _write(root / rel, "// line\n" * (budget + 1) + "\n" * 10)
    errors, rows = check_layers.check_public_header_budgets(root)
    assert any(rel in error and "预算" in error for error in errors)
    assert any(f"{rel}: {budget + 1}/{budget}" in row for row in rows)
    _write(root / rel, "// line\n" * budget + "\n" * 25)
    assert check_layers.check_public_header_budgets(root)[0] == []
    (root / "include/aiaomr/writers/api.hpp").unlink()
    errors, _ = check_layers.check_public_header_budgets(root)
    assert any("writers/api.hpp" in error and "不存在" in error for error in errors)
    _write(root / "include/aiaomr/extra/api.hpp", "// extra\n")
    errors, _ = check_layers.check_public_header_budgets(root)
    assert any("extra/api.hpp" in error and "未登记" in error for error in errors)


# ---- 合法树 / CLI / 当前仓库树 ----

def test_valid_tree_passes_collect_and_cli(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    report = check_layers.collect_checks(root, exemptions={})
    assert report.errors == []
    assert report.source_count == 2
    assert report.header_count == len(check_layers.PUBLIC_HEADER_BUDGETS)
    proc = _run_script(_copy_checker_into_tree(root), root, "--verbose")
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


def test_repo_tree_passes_and_verbose_reports_budget_and_exemptions() -> None:
    doc = check_layers.__doc__ or ""
    assert "ctest" in doc and "health" in doc and "未接入" not in doc
    report = check_layers.collect_checks(REPO_ROOT)
    assert report.errors == []
    assert report.source_count > 0
    assert report.header_count == len(check_layers.PUBLIC_HEADER_BUDGETS)
    proc = _run_script(TOOLS_DIR / "check_layers.py", REPO_ROOT, "--verbose")
    assert proc.returncode == 0, proc.stderr
    assert "ok:" in proc.stdout
    for rel in BUDGET_RELS:
        assert f"{rel}: " in proc.stdout
    # A4 收口后 cross_measure 6 处越界已迁到 skeleton 投影，当前零豁免。
    assert report.exemption_rows == []
    assert report.stale_exemptions == []
    assert "越界豁免" not in proc.stdout
    for row in report.write_only_rows:
        assert row in proc.stdout


def test_repo_a4_cross_measure_has_no_out_of_contract_reads() -> None:
    assert check_layers.CONTRACT_EXEMPTIONS == {}
    path = REPO_ROOT / "src/measure/staff/cross_measure.cpp"
    scan = check_layers.analyze_measure_contract(path, REPO_ROOT)
    assert scan.errors == []
    assert scan.exemption_rows == []
    assert scan.hit_exemptions == set()
    # 相邻对几何走 skeleton 的显式投影，不再直接读 MeasureCrop 页面字段。
    assert "measure_neighbor" in path.read_text(encoding="utf-8")


def test_a4_old_cross_measure_style_reads_are_rejected_without_exemption(tmp_path: Path) -> None:
    # 旧 cross_measure 写法（直接读 page/system/box 判相邻）不得再被白名单/豁免放行。
    code = _probe(
        "    int p = crop.page;\n"
        "    int s = crop.system;\n"
        "    int x = crop.box.x;\n"
        "    (void)p; (void)s; (void)x;\n"
    )
    scan = _scan(tmp_path, code, exemptions=check_layers.CONTRACT_EXEMPTIONS)
    joined = "\n".join(scan.errors)
    for field_name in ("page", "system", "box"):
        assert f"MeasureCrop 字段 '{field_name}'" in joined, scan.errors
