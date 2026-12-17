"""check_config_defaults 自测：全仓 spec 覆盖、显式 skip/内部豁免、缺表 fail-closed、漂移检出。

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

from check_config_defaults_lib import ROOT
from check_config_defaults_lib.exemptions import (
    INTERNAL_EXEMPTIONS,
    audit_internal_exemptions,
)
from check_config_defaults_lib.registry import CONFIGS
from check_config_defaults_lib.spec_parser import collect_spec_defaults
from check_config_defaults_lib.toml_reader import flatten_toml, load_toml

# checker 审计所需的最小仓库子树（保持与 configs/映射/默认值表相关）。
AUDIT_FILES = (
    "configs/recognition.toml",
    "configs/purify.toml",
    "configs/skeleton.toml",
    "configs/measure.toml",
    "include/aiaomr/recognition/api.hpp",
    "include/aiaomr/purify/api.hpp",
    "include/aiaomr/skeleton/api.hpp",
    "include/aiaomr/measure/api.hpp",
    "src/recognition/config.cpp",
    "src/purify/config.cpp",
    "src/skeleton/config.cpp",
    "src/measure/config.cpp",
    "src/measure/staff/rest/rest_config.cpp",
    "docs/spec/recognition_spec.md",
    "docs/spec/purify_spec.md",
    "docs/spec/purify_system_contract_spec.md",
    "docs/spec/skeleton_spec.md",
    "docs/spec/measure_spec.md",
)


def _run(script: Path, *args: str, cwd: Path = REPO_ROOT) -> subprocess.CompletedProcess[str]:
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


def _copy_audit_tree(tmp_path: Path) -> Path:
    """复制 checker 审计所需的最小仓库子树（tools + configs + 源码映射 + specs）。"""
    root = tmp_path / "repo"
    for rel in AUDIT_FILES:
        dst = root / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(REPO_ROOT / rel, dst)
    (root / "tools").mkdir(parents=True, exist_ok=True)
    shutil.copy2(
        TOOLS_DIR / "check_config_defaults.py", root / "tools" / "check_config_defaults.py"
    )
    shutil.copytree(
        TOOLS_DIR / "check_config_defaults_lib",
        root / "tools" / "check_config_defaults_lib",
        ignore=shutil.ignore_patterns("__pycache__"),
    )
    return root


def _edit_first(path: Path, old: str, new: str) -> None:
    text = path.read_text(encoding="utf-8")
    assert old in text, f"{path} 缺少待改文本: {old!r}"
    path.write_text(text.replace(old, new, 1), encoding="utf-8")


# ---------------------------------------------------------------------------
# 当前树：全量覆盖（唯一 skip 显式登记）+ 显式内部豁免
# ---------------------------------------------------------------------------


def test_current_tree_full_spec_coverage_with_explicit_skip() -> None:
    proc = _run(TOOLS_DIR / "check_config_defaults.py", "--quiet")
    assert proc.returncode == 0, proc.stdout + proc.stderr
    out = proc.stdout
    # 21/53 -> 53/53：skeleton 22 阈值、measure 9 rests 与 recognition optional hint 补上默认值表；
    # string_count 仍显式 skip 三方值比较（optional hint 无 struct 默认值，行为由 recognition config_test 覆盖）。
    assert (
        "skip recognition.toml string_count=0 (映射到 optional string_count_hint（无 struct 默认值）)"
        in out
    )
    assert (
        "summary recognition.toml: checked=7 ok=6 drift=0 skip=1 uncovered=0 spec_covered=7/7"
        in out
    )
    assert (
        "summary purify.toml: checked=13 ok=13 drift=0 skip=0 uncovered=0 spec_covered=13/13" in out
    )
    assert (
        "summary skeleton.toml: checked=24 ok=24 drift=0 skip=0 uncovered=0 spec_covered=24/24"
        in out
    )
    assert "summary measure.toml: checked=9 ok=9 drift=0 skip=0 uncovered=0 spec_covered=9/9" in out
    assert (
        "summary total: configs=4 checked=53 ok=52 drift=0 skip=1 uncovered=0 spec_covered=53/53"
        in out
    )
    assert "summary exemptions: surfaces=8 fields=292" in out
    assert "PASS: configs/api.hpp/spec 默认值三方一致" in out
    # skeleton/measure 的“默认”表应已找到（不再有覆盖率 note）。
    assert "未找到匹配上下文" not in proc.stderr


def test_verbose_lists_internal_exemptions() -> None:
    proc = _run(TOOLS_DIR / "check_config_defaults.py")
    assert proc.returncode == 0, proc.stderr
    out = proc.stdout
    assert "exempt internal measure::StaffSymbolOptions fields=95" in out
    assert "exempt internal measure::AuditOptions fields=1" in out
    assert "exempt internal measure::MeasureThresholds fields=20" in out
    assert "exempt internal measure::RestThresholds::types fields=84" in out
    assert "exempt internal skeleton::SkeletonThresholds::header fields=28" in out
    assert "exempt internal skeleton::SkeletonThresholds::marks fields=33" in out
    assert "exempt internal skeleton::SkeletonThresholds::printed fields=17" in out
    assert "exempt internal skeleton::SkeletonThresholds::count fields=14" in out


def test_toml_keys_are_spec_covered_or_explicitly_skipped() -> None:
    """直接锁不变量：每个 TOML 键要么有 spec 默认值，要么在 registry 显式 skip/override。"""
    for check in CONFIGS:
        table, _backend = load_toml(ROOT / "configs" / check.name)
        keys = [key for _section, key, _value in flatten_toml(table)]
        spec = collect_spec_defaults(check)
        explicit_skip = set(check.skip_keys)
        for source in check.sections:
            for key, override in source.overrides.items():
                if override and override[0] == "skip":
                    explicit_skip.add(key)
        missing = [key for key in keys if key not in spec and key not in explicit_skip]
        assert missing == [], f"{check.name}: spec 缺默认值且未显式 skip: {missing}"
        assert explicit_skip <= set(keys), (
            f"{check.name}: 显式 skip 了不存在的键: {sorted(explicit_skip - set(keys))}"
        )


def test_internal_exemptions_are_current() -> None:
    lines, errors, total_fields, surfaces = audit_internal_exemptions()
    assert errors == []
    assert surfaces == len(INTERNAL_EXEMPTIONS) == 8
    assert total_fields == 292
    joined = "\n".join(lines)
    expected = {
        "measure::StaffSymbolOptions": 95,
        "measure::AuditOptions": 1,
        "measure::MeasureThresholds": 20,
        "measure::RestThresholds::types": 84,
        "skeleton::SkeletonThresholds::header": 28,
        "skeleton::SkeletonThresholds::marks": 33,
        "skeleton::SkeletonThresholds::printed": 17,
        "skeleton::SkeletonThresholds::count": 14,
    }
    for label, fields in expected.items():
        assert f"exempt internal {label} fields={fields}" in joined
    # StaffSymbolOptions/AuditOptions 等绝不能同时出现在 TOML 键里（否则豁免清单与配置自相矛盾）。
    all_toml_keys: set[str] = set()
    for check in CONFIGS:
        table, _backend = load_toml(ROOT / "configs" / check.name)
        all_toml_keys.update(key for _section, key, _value in flatten_toml(table))
    assert "StaffSymbolOptions" not in all_toml_keys
    assert "min_uncovered_ratio" not in all_toml_keys
    assert "noteheads" not in all_toml_keys


# ---------------------------------------------------------------------------
# fail-closed：缺 spec 默认值表 / spec 默认值漂移 / 豁免字段数漂移都必须红
# ---------------------------------------------------------------------------


@pytest.mark.parametrize(
    ("spec_rel", "row_prefix", "config_name", "key"),
    [
        ("docs/spec/skeleton_spec.md", "| `merge_gap_deg` |", "skeleton.toml", "merge_gap_deg"),
        ("docs/spec/measure_spec.md", "| `band_pad_deg` |", "measure.toml", "band_pad_deg"),
    ],
)
def test_missing_spec_default_is_uncovered_failure(
    tmp_path: Path, spec_rel: str, row_prefix: str, config_name: str, key: str
) -> None:
    root = _copy_audit_tree(tmp_path)
    spec = root / spec_rel
    lines = spec.read_text(encoding="utf-8").splitlines(keepends=True)
    kept = [line for line in lines if not line.strip().startswith(row_prefix)]
    assert len(kept) == len(lines) - 1
    spec.write_text("".join(kept), encoding="utf-8")

    proc = _run(root / "tools" / "check_config_defaults.py", "--quiet", cwd=root)
    assert proc.returncode == 1, proc.stdout + proc.stderr
    assert f"UNCOVERED {config_name}:{key}:" in proc.stdout
    assert "uncovered=1" in proc.stdout
    assert "spec_covered=52/53" in proc.stdout
    assert "FAIL:" in proc.stderr


@pytest.mark.parametrize(
    ("spec_rel", "old", "new", "config_name", "key"),
    [
        (
            "docs/spec/skeleton_spec.md",
            "| `crop_margin_deg` | `0.5` |",
            "| `crop_margin_deg` | `0.6` |",
            "skeleton.toml",
            "crop_margin_deg",
        ),
        (
            "docs/spec/measure_spec.md",
            "| `band_pad_deg` | `0.5` |",
            "| `band_pad_deg` | `0.6` |",
            "measure.toml",
            "band_pad_deg",
        ),
    ],
)
def test_spec_default_drift_is_caught(
    tmp_path: Path, spec_rel: str, old: str, new: str, config_name: str, key: str
) -> None:
    root = _copy_audit_tree(tmp_path)
    _edit_first(root / spec_rel, old, new)
    proc = _run(root / "tools" / "check_config_defaults.py", "--quiet", cwd=root)
    assert proc.returncode == 1, proc.stdout + proc.stderr
    assert f"MISMATCH {config_name}:{key}:" in proc.stdout
    assert "spec=0.6(" in proc.stdout
    assert "drift=1" in proc.stdout
    assert "FAIL:" in proc.stderr


def test_internal_exemption_field_count_drift_is_caught(tmp_path: Path) -> None:
    root = _copy_audit_tree(tmp_path)
    header = root / "include" / "aiaomr" / "measure" / "api.hpp"
    _edit_first(
        header,
        "    double min_uncovered_ratio{0.06}; // uncovered_ink warning 阈值\n",
        "    double min_uncovered_ratio{0.06}; // uncovered_ink warning 阈值\n"
        "    double exempt_probe_threshold{0.1};\n",
    )
    proc = _run(root / "tools" / "check_config_defaults.py", "--quiet", cwd=root)
    assert proc.returncode == 1, proc.stdout + proc.stderr
    assert "内部豁免项 measure::AuditOptions: 字段数漂移" in proc.stderr
    assert "登记 1，实际 2" in proc.stderr
    assert "FAIL:" in proc.stderr


def test_missing_internal_exemption_struct_is_caught(tmp_path: Path) -> None:
    root = _copy_audit_tree(tmp_path)
    header = root / "include" / "aiaomr" / "measure" / "api.hpp"
    _edit_first(header, "struct AuditOptions {", "struct AuditOptionsRenamed {")
    # 仅改名 struct；映射里的 AuditOptions 不再存在。
    proc = _run(root / "tools" / "check_config_defaults.py", "--quiet", cwd=root)
    assert proc.returncode == 1, proc.stdout + proc.stderr
    assert "内部豁免项 measure::AuditOptions" in proc.stderr
    assert "AuditOptions" in proc.stderr
