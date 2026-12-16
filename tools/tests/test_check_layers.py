"""tools/check_layers.py 自测：include 方向/引号/尖括号/反斜杠、MeasureCrop 数据流、
measure 子模块边界、evidence/audit 只读方向、公共头预算、当前树与 CLI 退出码。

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
    # A12-2：cross_measure 只收 MeasureInput/MeasureNeighbor 投影，不再直接投影或读 MeasureCrop。
    text = path.read_text(encoding="utf-8")
    assert "MeasureInput" in text
    assert "measure_crop_input" not in text
    assert "measure_neighbor" not in text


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


# ---- measure 子模块边界 / evidence·audit 只读 ----


@pytest.mark.parametrize(
    "rel_source,include_line,needle",
    [
        (
            "src/measure/staff/marks/probe.cpp",
            '#include "../rest/rest_template.hpp"',
            "staff.marks -> staff.rest",
        ),
        (
            "src/measure/staff/rest/probe.cpp",
            '#include "../marks/slide_scan.hpp"',
            "staff.rest -> staff.marks",
        ),
        (
            "src/measure/staff/symbols/probe.cpp",
            '#include "../../audit/internal.hpp"',
            "staff.symbols -> audit",
        ),
        (
            "src/measure/evidence/probe.cpp",
            '#include "../staff/rest_internal.hpp"',
            "evidence -> staff.rest",
        ),
        (
            "src/measure/staff/head/probe.cpp",
            '#include "../../api/internal.hpp"',
            "staff.head -> api",
        ),
        (
            "src/measure/staff/marks/probe.cpp",
            '#include "src/measure/staff/rest/rest_template.hpp"',
            "staff.marks -> staff.rest",
        ),
        (
            # 共享核心 TU 仍受同一白名单：不能借 shared 映射 include 别的模块。
            "src/measure/staff/rest/rest_template_match.cpp",
            '#include "../head/head_scan.hpp"',
            "shared -> staff.head",
        ),
        (
            "src/measure/staff/marks/dot_scan.cpp",
            '#include "../marks/slide_scan.hpp"',
            "shared -> staff.marks",
        ),
    ],
)
def test_measure_submodule_illegal_edges_rejected(
    tmp_path: Path, rel_source: str, include_line: str, needle: str
) -> None:
    root = _make_valid_tree(tmp_path)
    _write(root / rel_source, include_line + "\n")
    _write(root / Path(rel_source).parent / "helper.cpp", "int helper() { return 0; }\n")
    report = check_layers.collect_checks(root, exemptions={})
    assert len(report.errors) == 1, report.errors
    assert needle in report.errors[0] and rel_source in report.errors[0]


def test_measure_submodule_legal_edges_pass(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    _write(
        root / "src/measure/staff/symbols/probe.cpp",
        '#include "../head/head_scan.hpp"\n'
        '#include "../rest/rest_template.hpp"\n'
        '#include "../beam/beam_scan.hpp"\n'
        '#include "../../internal/dot_scan.hpp"\n'
        '#include "../../internal/template_match.hpp"\n'
        '#include "../../internal/row_frame.hpp"\n'
        '#include "../../internal/image.hpp"\n'
        '#include "../staff_common.hpp"\n',
    )
    _write(
        root / "src/measure/audit/probe.cpp",
        '#include "../internal/image.hpp"\n#include "../internal/row_frame.hpp"\n',
    )
    _write(
        root / "src/measure/evidence/probe.cpp",
        '#include "../internal/rest_kind.hpp"\n#include "../internal.hpp"\n',
    )
    _write(
        root / "src/measure/api/probe.cpp",
        '#include "../tab/tab_digits.hpp"\n'
        '#include "../evidence/trace_json.hpp"\n'
        '#include "../audit/internal.hpp"\n',
    )
    # 避免“单文件空壳子域”与测试目标无关的布局错误：每个新目录放 2 个源文件。
    for extra in ("audit", "evidence", "api"):
        _write(root / f"src/measure/{extra}/helper.cpp", "int helper() { return 0; }\n")
    _write(root / "src/measure/staff/symbols/helper.cpp", "int helper() { return 0; }\n")
    report = check_layers.collect_checks(root, exemptions={})
    assert report.errors == [], report.errors
    assert report.submodule_edge_count >= 6


def test_shared_cores_are_mapped_shared_and_legacy_allowlist_removed(tmp_path: Path) -> None:
    assert not hasattr(check_layers, "MEASURE_SUBMODULE_LEGACY_ALLOWLIST")
    assert check_layers.measure_submodule(
        "src/measure/staff/rest/rest_template_match.cpp"
    ) == "shared"
    assert check_layers.measure_submodule("src/measure/staff/marks/dot_scan.cpp") == "shared"
    root = _make_valid_tree(tmp_path)
    _write(
        root / "src/measure/staff/rest/rest_template_match.cpp",
        '#include "../../internal/template_match.hpp"\n#include "../staff_common.hpp"\n',
    )
    _write(
        root / "src/measure/staff/marks/dot_scan.cpp",
        '#include "../../internal/dot_scan.hpp"\n#include "../staff_common.hpp"\n',
    )
    _write(
        root / "src/measure/staff/marks/accidental_scan.cpp",
        '#include "../../internal/template_match.hpp"\n'
        '#include "../../internal/rest_glyph.hpp"\n',
    )
    scan = check_layers.check_submodule_boundaries(root)
    assert scan.errors == [], scan.errors


def test_submodule_violation_fails_in_default_and_compat_strict_mode(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    src = "src/measure/staff/symbols/probe.cpp"
    _write(root / src, '#include "../../audit/internal.hpp"\n')
    _write(root / "src/measure/staff/symbols/helper.cpp", "int helper() { return 0; }\n")
    report = check_layers.collect_checks(root, exemptions={})
    assert len(report.errors) == 1, report.errors
    assert "staff.symbols -> audit" in report.errors[0]
    script = _copy_checker_into_tree(root)
    for args in ((), ("--strict-submodules",)):
        proc = _run_script(script, root, *args)
        assert proc.returncode == 1, proc.stdout + proc.stderr
        assert "staff.symbols -> audit" in proc.stderr


def test_unregistered_measure_submodule_rejected(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    _write(
        root / "src/measure/mystery/probe.cpp",
        '#include "../staff/staff_common.hpp"\n',
    )
    _write(root / "src/measure/mystery/helper.cpp", "int helper() { return 0; }\n")
    report = check_layers.collect_checks(root, exemptions={})
    assert any("mystery" in error and "未登记" in error for error in report.errors), report.errors


@pytest.mark.parametrize(
    "rel_source,include_line,needle",
    [
        (
            "src/purify/stitch/probe.cpp",
            '#include "../evidence/dump.hpp"',
            "evidence 只读",
        ),
        (
            "src/recognition/classify/probe.cpp",
            '#include "../evidence/dump.hpp"',
            "evidence 只读",
        ),
        (
            "src/measure/staff/head/probe.cpp",
            '#include "../../audit/internal.hpp"',
            "audit 只读",
        ),
    ],
)
def test_evidence_and_audit_are_read_only_sinks(
    tmp_path: Path, rel_source: str, include_line: str, needle: str
) -> None:
    root = _make_valid_tree(tmp_path)
    _write(root / "src/purify/evidence/dump.hpp", "// evidence\n")
    _write(root / "src/purify/evidence/helper.hpp", "// evidence\n")
    _write(root / "src/recognition/evidence/dump.hpp", "// evidence\n")
    _write(root / "src/recognition/evidence/helper.hpp", "// evidence\n")
    _write(root / "src/measure/audit/internal.hpp", "// audit\n")
    _write(root / "src/measure/audit/helper.hpp", "// audit\n")
    _write(root / rel_source, include_line + "\n")
    report = check_layers.collect_checks(root, exemptions={})
    assert any(needle in error and rel_source in error for error in report.errors), report.errors


def test_evidence_read_only_allows_layer_api_entry(tmp_path: Path) -> None:
    root = _make_valid_tree(tmp_path)
    _write(root / "src/purify/evidence/dump.hpp", "// evidence\n")
    _write(root / "src/purify/evidence/helper.hpp", "// evidence\n")
    _write(root / "src/purify/api.cpp", '#include "evidence/dump.hpp"\n')
    _write(root / "src/measure/evidence/probe.cpp", '#include "../audit/internal.hpp"\n')
    _write(root / "src/measure/evidence/helper.cpp", "int helper() { return 0; }\n")
    _write(root / "src/measure/audit/internal.hpp", "// audit\n")
    _write(root / "src/measure/audit/helper.hpp", "// audit\n")
    report = check_layers.collect_checks(root, exemptions={})
    assert report.errors == [], report.errors


def test_repo_submodule_strict_and_compat_flag_pass() -> None:
    report = check_layers.collect_checks(REPO_ROOT)
    assert report.errors == []
    assert report.submodule_edge_count > 0
    assert not hasattr(check_layers, "MEASURE_SUBMODULE_LEGACY_ALLOWLIST")
    for args in ((), ("--strict-submodules",)):
        proc = _run_script(TOOLS_DIR / "check_layers.py", REPO_ROOT, *args)
        assert proc.returncode == 0, proc.stderr


def test_repo_measure_submodule_edges_are_classified() -> None:
    report = check_layers.collect_checks(REPO_ROOT)
    assert report.submodule_edge_count > 0
    proc = _run_script(TOOLS_DIR / "check_layers.py", REPO_ROOT, "--verbose")
    assert proc.returncode == 0, proc.stderr
    assert "子模块边界" in proc.stdout and "MEASURE_SUBMODULE_ALLOWED" in proc.stdout
    assert "已知待迁移" not in proc.stdout
    # 原 9 条 legacy 边的生产者 include 不得残留（对应 shared 头替代）。
    for rel, banned in (
        ("src/measure/evidence/rest_dump.cpp", "staff/rest_internal.hpp"),
        ("src/measure/staff/marks/accidental_scan.cpp", "rest/rest_template.hpp"),
        ("src/measure/staff/marks/accidental_scan.cpp", "rest/rest_template_match.hpp"),
        ("src/measure/staff/rest/rest_dots.cpp", "marks/dot_scan.hpp"),
        ("src/measure/staff/rest/rests.cpp", "audit/"),
        ("src/measure/staff/symbols/heads.cpp", "audit/"),
        ("src/measure/staff/symbols/merge.cpp", "audit/"),
        ("src/measure/staff/symbols/staff_symbols.cpp", "audit/"),
    ):
        assert banned not in (REPO_ROOT / rel).read_text(encoding="utf-8"), (rel, banned)
