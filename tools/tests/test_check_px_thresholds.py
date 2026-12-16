"""tools/check_px_thresholds.py 自测：PX-1 禁新增绝对 px/luma/chroma 阈值门禁。

覆盖：新 px/luma/chroma/固定核/窗口阈值红→登记后绿；坐标/索引不误报；值改动/过期条目/
legacy 预算；strict 的 owner/derivation/expiry/C4/measured 证据；真实仓库清单一致。
运行：.venv\\Scripts\\python.exe -m pytest tools/tests -q
"""
from __future__ import annotations

import datetime as dt
import json
import sys
from pathlib import Path
from typing import Any

TOOLS_DIR = Path(__file__).resolve().parents[1]
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

import check_px_thresholds as c

ROOT = TOOLS_DIR.parent
TODAY = dt.date(2026, 12, 16)
LEGACY_SOURCE = "src/purify/legacy.cpp"
LEGACY_TEXT = "namespace aiaomr {\nconstexpr int kLegacyPx = 7;\n} // namespace\n"


def _entry(rule_id: str, file: str, **extra: Any) -> dict[str, Any]:
    kind = str(extra.pop("kind", "px_constant"))
    value = str(extra.pop("value", "7"))
    category = str(extra.pop("category", "legacy_threshold"))
    entry: dict[str, Any] = {
        "rule_id": rule_id,
        "kind": kind,
        "file": file,
        "value": value,
        "category": category,
        "unit": "px" if kind in ("px_constant", "smoothing_kernel") else "luma8",
        "owner": "purify",
        "derivation": "test legacy threshold",
        "c4_rule_id": f"cal.ce.test.{rule_id}",
    }
    if category == "legacy_threshold":
        entry["status"] = "uncalibrated"
        entry["expiry"] = "2099-01-01"
    elif category in ("legacy_fixed_kernel",):
        entry["status"] = "uncalibrated"
        entry["expiry"] = "2099-01-01"
    else:
        entry["why_not_decision"] = "test mechanical/operational exemption"
    entry.update(extra)
    return entry


def _write_manifest(root: Path, entries: list[dict[str, Any]]) -> Path:
    tools = root / "tools"
    tools.mkdir(parents=True, exist_ok=True)
    path = tools / "px_threshold_manifest.json"
    path.write_text(
        json.dumps({"schema_version": 1, "entries": entries}, ensure_ascii=False),
        encoding="utf-8",
    )
    return path


def _write_registry(root: Path, entries: list[dict[str, Any]]) -> Path:
    """按清单条目录出 C4 constexpr 规则（source 与 file 一致，满足 strict 交叉校验）。"""
    tools = root / "tools"
    tools.mkdir(parents=True, exist_ok=True)
    rules = [
        {
            "rule_id": entry["c4_rule_id"],
            "symbol": entry.get("symbol", ""),
            "source": f"{entry['file']}:1",
        }
        for entry in entries
        if entry.get("c4_rule_id")
    ]
    path = tools / "calibration_registry.json"
    path.write_text(
        json.dumps({"constexpr_rules": rules, "constexpr_exemptions": []}, ensure_ascii=False),
        encoding="utf-8",
    )
    return path


def _source(root: Path, rel: str, text: str) -> Path:
    path = root / rel
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


def _setup(tmp_path: Path, entries: list[dict[str, Any]], *, legacy: bool = True) -> Path:
    _write_manifest(tmp_path, entries)
    _write_registry(tmp_path, entries)
    if legacy:
        _source(tmp_path, LEGACY_SOURCE, LEGACY_TEXT)
    return tmp_path


def _legacy_entry(**overrides: Any) -> dict[str, Any]:
    base = _entry("px.test.legacy.purify.kLegacyPx", LEGACY_SOURCE, symbol="kLegacyPx")
    base.update(overrides)
    return base


def _check(root: Path, **kwargs: Any) -> dict[str, Any]:
    return c.check(root, strict=kwargs.pop("strict", False), today=TODAY, **kwargs)


def test_new_px_constant_is_rejected_until_registered(tmp_path: Path) -> None:
    # 先红：源码新增 kNewRunMinPx 但清单没有 → 默认/strict 都失败。
    _setup(tmp_path, [], legacy=False)
    _source(tmp_path, "src/purify/new.cpp", "constexpr int kNewRunMinPx = 25;\n")
    red = _check(tmp_path)
    assert any("未登记的绝对阈值" in item and "kNewRunMinPx" in item for item in red["failures"])

    # 登记成 legacy 后绿；strict 要求 owner/derivation/expiry/C4 齐全。
    entries = [
        _entry(
            "px.test.legacy.purify.kNewRunMinPx",
            "src/purify/new.cpp",
            value="25",
            symbol="kNewRunMinPx",
        )
    ]
    _write_manifest(tmp_path, entries)
    _write_registry(tmp_path, entries)
    green = _check(tmp_path, strict=True)
    assert green["failures"] == []
    assert green["stats"]["legacy"] == 1


def test_photometric_constant_literal_kernel_and_window_are_all_caught(tmp_path: Path) -> None:
    _setup(tmp_path, [], legacy=False)
    _source(
        tmp_path,
        "src/purify/photo.cpp",
        "\n".join(
            [
                "constexpr int kMinChroma = 8;",
                "constexpr int kMaxCoarsePeaks = 64;",
                "void f(const cv::Mat& source, cv::Mat& smoothed, const Image& image) {",
                "    if (luma_rgb(image.pixel(0, 0), 3) < 128) { return; }",
                "    cv::blur(source, smoothed, cv::Size(5, 5));",
                "}",
            ]
        )
        + "\n",
    )
    result = _check(tmp_path)
    text = "\n".join(result["failures"])
    for kind in (
        "photometric_constant",
        "scale_window_constant",
        "photometric_literal",
        "smoothing_kernel",
    ):
        assert kind in text, kind
    assert result["stats"]["by_kind"] == {
        "px_constant": 0,
        "photometric_constant": 1,
        "photometric_literal": 1,
        "scale_window_constant": 1,
        "smoothing_kernel": 1,
    }


def test_coordinates_indices_and_guards_are_not_flagged(tmp_path: Path) -> None:
    _setup(tmp_path, [], legacy=False)
    _source(
        tmp_path,
        "src/purify/geometry.cpp",
        "\n".join(
            [
                "int f(const Rect& rect, const Image& image) {",
                "    const int x = rect.x + 4;",
                "    for (int i = 0; i < 8; ++i) {",
                "        if (x < 0 || x >= image.width || i >= image.height) { return 0; }",
                "    }",
                "    paint(image, 0, 640, 0, 8);",
                "    return rect.y1() + 2;",
                "}",
            ]
        )
        + "\n",
    )
    result = _check(tmp_path)
    assert result["candidates"] == []
    assert result["failures"] == []


def test_value_change_is_rejected(tmp_path: Path) -> None:
    _setup(tmp_path, [_legacy_entry(value="7")])
    _source(tmp_path, LEGACY_SOURCE, "constexpr int kLegacyPx = 9;\n")
    result = _check(tmp_path)
    assert any("阈值值已变" in item and "7" in item and "9" in item for item in result["failures"])


def test_stale_manifest_entry_is_rejected(tmp_path: Path) -> None:
    _setup(tmp_path, [_legacy_entry()])
    _source(tmp_path, LEGACY_SOURCE, "namespace aiaomr {}\n")
    result = _check(tmp_path)
    assert any("过期条目" in item for item in result["failures"])


def test_legacy_budget_is_a_hard_cap(tmp_path: Path) -> None:
    _setup(tmp_path, [_legacy_entry()])
    assert _check(tmp_path, legacy_budget=1)["failures"] == []
    over = _check(tmp_path, legacy_budget=0)
    assert any("超过预算 LEGACY_BUDGET=0" in item for item in over["failures"])


def test_mechanical_exemption_needs_why_not_decision(tmp_path: Path) -> None:
    entry = _legacy_entry(category="mechanical", why_not_decision="坐标/索引机械量")
    _setup(tmp_path, [entry])
    ok = _check(tmp_path, strict=True)
    assert ok["failures"] == []
    assert ok["stats"]["legacy"] == 0
    entry.pop("why_not_decision")
    _write_manifest(tmp_path, [entry])
    bad = _check(tmp_path)
    assert any("why_not_decision" in item for item in bad["failures"])


def test_strict_evidence_fields_and_calibrated_observed(tmp_path: Path) -> None:
    _setup(tmp_path, [_legacy_entry()])
    assert _check(tmp_path, strict=True)["failures"] == []

    # owner 缺失/过期/无 observed 的 calibrated 都 fail。
    bad_entry = _legacy_entry(owner="unassigned", expiry="2020-01-01", status="calibrated")
    _write_manifest(tmp_path, [bad_entry])
    bad = _check(tmp_path, strict=True)
    text = "\n".join(bad["failures"])
    assert "owner" in text
    assert "已过期" in text
    assert "observed" in text

    # calibrated 必须正负样本都 >0 且 p25 <= median；补齐后通过。
    measured = _legacy_entry(
        status="calibrated",
        observed={"p25": 0.04, "median": 0.07, "n_pos": 12, "n_neg": 30},
    )
    _write_manifest(tmp_path, [measured])
    assert _check(tmp_path, strict=True)["failures"] == []
    measured["observed"] = {"p25": 0.09, "median": 0.07, "n_pos": 12, "n_neg": 0}
    _write_manifest(tmp_path, [measured])
    problems = "\n".join(_check(tmp_path, strict=True)["failures"])
    assert "p25 > observed.median" in problems
    assert "n_pos/n_neg" in problems


def test_strict_cross_checks_c4_rule_and_inline_status(tmp_path: Path) -> None:
    _setup(tmp_path, [])
    _source(tmp_path, LEGACY_SOURCE, LEGACY_TEXT)
    _write_manifest(tmp_path, [_legacy_entry(c4_rule_id="cal.ce.missing")])
    _write_registry(tmp_path, [])
    result = _check(tmp_path, strict=True)
    assert any("不在 C4 registry" in item for item in result["failures"])

    _write_manifest(tmp_path, [_legacy_entry()])
    _write_registry(tmp_path, [{**_legacy_entry(), "file": "src/purify/other.cpp"}])
    mismatch = _check(tmp_path, strict=True)
    assert any("源文件" in item and "不一致" in item for item in mismatch["failures"])

    # 内联字面量：无 C4 rule_id，必须显式 c4_status=px_manifest_only。
    (tmp_path / LEGACY_SOURCE).unlink()
    literal = _entry(
        "px.test.legacy.purify.inline.01",
        "src/purify/photo.cpp",
        kind="photometric_literal",
        value="128",
        snippet="if (luma_rgb(image.pixel(0, 0), 3) < 128) { return; }",
    )
    literal["c4_rule_id"] = None
    _source(
        tmp_path,
        "src/purify/photo.cpp",
        literal["snippet"] + "\n",
    )
    _write_manifest(tmp_path, [literal])
    missing_status = _check(tmp_path, strict=True)
    assert any("px_manifest_only" in item for item in missing_status["failures"])
    literal["c4_status"] = "px_manifest_only"
    _write_manifest(tmp_path, [literal])
    assert _check(tmp_path, strict=True)["failures"] == []


def test_main_exit_codes(tmp_path: Path) -> None:
    assert c.main(["--root", str(tmp_path), "--manifest", str(tmp_path / "missing.json")]) == 2
    _setup(tmp_path, [], legacy=False)
    _source(tmp_path, "src/purify/new.cpp", "constexpr int kNewPx = 3;\n")
    assert c.main(["--root", str(tmp_path)]) == 1
    (tmp_path / "src/purify/new.cpp").write_text("int main() { return 0; }\n", encoding="utf-8")
    assert c.main(["--root", str(tmp_path)]) == 0


def test_repository_manifest_is_complete_and_budget_tight() -> None:
    result = c.check(ROOT, strict=True)
    assert result["failures"] == []
    stats = result["stats"]
    # 预算必须等于当前 legacy 数：迁移删除 legacy 条目后必须同步下调（只减不增）。
    assert stats["legacy"] == c.LEGACY_BUDGET == stats["legacy_budget"]
    assert stats["legacy"] <= 61
    assert stats["candidates"] == stats["entries"]
    rule_ids = [entry["rule_id"] for entry in result["entries"]]
    assert len(rule_ids) == len(set(rule_ids))
    # 迁移项：kSolidRunMinPx 已不在候选/清单中；相对化常数已进 C4。
    assert all(entry.get("symbol") != "kSolidRunMinPx" for entry in result["entries"])
    registry = c.load_calibration_rules(ROOT / "tools" / "calibration_registry.json")
    for symbol in ("kSolidRunMinPageFraction", "kSpacingGapToleranceRatio"):
        assert any(rule.get("symbol") == symbol for rule in registry.values()), symbol
