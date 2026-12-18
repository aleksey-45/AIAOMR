#!/usr/bin/env python3
"""PX-1 绝对 px/luma/chroma 阈值门禁（AGENTS.md §2.6；docs/architecture/threshold_policy.md）。

扫描生产源码（``src/**`` 非 tests/非生成模板 + ``include/**`` 头）里的绝对阈值候选：

1) ``px_constant``：名字带 ``Px`` 的常量（``*Px``/``*_px``）；
2) ``photometric_constant``：名字是绝对光度词（luma/chroma/bright/dark/gray/paper/tint/…）的数值常量；
3) ``photometric_literal``：显式光度访问器（``luma_rgb``/``chroma``/``gray.at``/``row[x]``…）上的数字比较；
4) ``scale_window_constant``：固定候选上限/采样窗口常量（``*Peaks``/``*Pixels``/``*Window``/``*SampleCols``…）；
5) ``smoothing_kernel``：固定像素核的平滑调用（``cv::blur(..., cv::Size(5, 5))``）。

候选必须逐条登记在 ``tools/px_threshold_manifest.json``（PX-1 的 C4 扩展清单）：
- ``legacy_threshold`` / ``legacy_fixed_kernel``：存量绝对阈值，**只减不增**（数量受 ``LEGACY_BUDGET`` 约束）；
  每项带 rule_id/unit/owner/derivation/expiry/C4 交叉引用；迁移后必须删条目并下调预算；
- ``mechanical``：坐标/索引/连通性/插值/抗锯齿等机械量，必须给 ``why_not_decision``；
- ``operational_limit`` / ``format_invariant``：预算/容量/格式不变量，必须给 ``why_not_decision``。

未登记的候选、条目值改了就报错；清单里的过期条目（源码已无该阈值）也报错，防止清单只增不减。
坐标/索引表达式（``rect.x + 2``、循环边界、``< 0`` 守卫）不进入候选，避免误报。

``--strict``（health 使用）额外要求：legacy 条目 owner/derivation/expiry 齐全且未过期、
calibrated 必须有 observed ``{p25, median, n_pos, n_neg}``、C4 rule_id 与 registry 源文件一致、
机械量豁免必须有 ``why_not_decision``；legacy 数量不得超过 ``LEGACY_BUDGET``。

退出码：0 通过；1 违规；2 参数/清单/解析错误。只读、不构建、不联网。
"""
from __future__ import annotations

import argparse
import datetime as _dt
import json
import re
import sys
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / "tools" / "px_threshold_manifest.json"
CALIBRATION_REGISTRY = ROOT / "tools" / "calibration_registry.json"

# 只减不增：迁移 legacy 项后必须同步下调，不得为新增项上调（strict health 会检查）。
LEGACY_BUDGET = 60

ALLOWED_CATEGORIES = (
    "legacy_threshold",
    "legacy_fixed_kernel",
    "mechanical",
    "operational_limit",
    "format_invariant",
)
LEGACY_CATEGORIES = ("legacy_threshold", "legacy_fixed_kernel")
EXEMPT_CATEGORIES = ("mechanical", "operational_limit", "format_invariant")

CONST_RE = re.compile(
    r"^\s*(?:(?:inline|static)\s+)*(?:constexpr|const)\s+[^;=]*?\b([A-Za-z_]\w*)\s*=\s*([^;]+);"
)
NUMERIC_RE = re.compile(r"^-?\d+(?:\.\d+)?[fFuUlL]*$")
PX_NAME_RE = re.compile(r"Px(?:$|[A-Z_])")
PHOTO_NAME_RE = re.compile(
    r"(?:Luma|Lum|Chroma|Bright|Dark|Gray|Grey|Paper|Tint|Otsu|Whiten|Colou?r|Spread|Saturat)",
    re.IGNORECASE,
)
RELATIVE_NAME_RE = re.compile(
    r"(?:Ratio|Fraction|Rate|Deg|Spacing|Spacings|Multiple|Count|Tolerance|Level|Canvas|Ticks|"
    r"AreaDeg2|HalfWidth|Extend)",
    re.IGNORECASE,
)
WINDOW_NAME_RE = re.compile(
    r"^k\w*(?:Peaks|Pixels|Candidates|Window|Kernel|SampleWidth|SampleCols|Samples)$"
)
NON_CONSTANT_VALUE_RE = re.compile(r"[A-Za-z_]")


def _rel(path: Path, root: Path) -> str:
    return path.relative_to(root).as_posix()


def production_sources(root: Path) -> list[Path]:
    """与 C4 同口径的生产源码范围，另含 include/aiaomr 下所有头。"""
    files: list[Path] = []
    src = root / "src"
    for path in sorted(src.rglob("*")):
        if path.suffix not in {".cpp", ".hpp", ".h"} or not path.is_file():
            continue
        if "tests" in path.parts:
            continue
        if "templates" in path.name or "template_data" in path.name:
            continue
        files.append(path)
    include = root / "include" / "aiaomr"
    if include.is_dir():
        for path in sorted(include.rglob("*.hpp")):
            if path.is_file():
                files.append(path)
    return files


def strip_block_comments(lines: list[str]) -> list[str]:
    """去掉 // 与 /* ... */ 注释，保留行号（避免注释里的阈值/坐标被当成候选）。"""
    out: list[str] = []
    in_block = False
    for line in lines:
        kept: list[str] = []
        index = 0
        while index < len(line):
            if in_block:
                end = line.find("*/", index)
                if end < 0:
                    break
                in_block = False
                index = end + 2
                continue
            block = line.find("/*", index)
            line_comment = line.find("//", index)
            if line_comment >= 0 and (block < 0 or line_comment < block):
                kept.append(line[index:line_comment])
                break
            if block < 0:
                kept.append(line[index:])
                break
            kept.append(line[index:block])
            in_block = True
            index = block + 2
        out.append("".join(kept))
    return out


def normalize_value(raw: str) -> str:
    value = raw.strip().rstrip(";").strip()
    value = value.rstrip("fFuUlL") if NUMERIC_RE.match(value) else value
    value = value.removesuffix(".0")
    return value


def normalize_snippet(code: str) -> str:
    return re.sub(r"\s+", " ", code.strip())


PHOTO_ACCESS_RE = re.compile(
    r"luma_rgb|luma_at|\bluma\s*\(|luminance|chroma|maxc\s*-\s*minc|\bmaxc\b|\bminc\b|"
    r"gray\.at|image\.at|\.at<uchar>|row\[x\]|row_dark|dark_fraction|dark\s*\+=|dark\s*=|"
    r"\bdark\s*(?:>=|<=|>|<)|\bink\s*(?:>=|<=|>|<)|\bvalue\s*<|\bmean\s*<|row_ink",
    re.IGNORECASE,
)
CMP_LITERAL_RE = re.compile(r"(?:<=|>=|<|>)\s*(-?\d+(?:\.\d+)?)(?![\w.])")
SMOOTH_CALL_RE = re.compile(
    r"cv::(?:blur|GaussianBlur|boxFilter|medianBlur|stackBlur)\s*\(", re.IGNORECASE
)
SIZE_LITERAL_RE = re.compile(r"cv::Size\s*\(\s*(\d+)\s*,\s*(\d+)\s*\)")


def collect_candidates(root: Path) -> list[dict[str, Any]]:
    """扫描生产源码，返回全部绝对阈值/固定窗口候选（按 key 去重）。"""
    candidates: dict[tuple[str, str, str], dict[str, Any]] = {}
    for path in production_sources(root):
        rel = _rel(path, root)
        try:
            raw = path.read_text(encoding="utf-8")
        except OSError as error:  # pragma: no cover - 文件变化/权限
            raise ValueError(f"无法读取 {rel}: {error}") from error
        lines = strip_block_comments(raw.splitlines())

        def add(kind: str, identity: str, _rel: str = rel, **extra: Any) -> None:
            key = (_rel, kind, identity)
            if key in candidates:
                return
            entry = {"kind": kind, "file": _rel, "line": extra.pop("line"), **extra}
            entry["key"] = key
            candidates[key] = entry

        for number, original in enumerate(lines, start=1):
            code = original.split("//", 1)[0]
            stripped = code.strip()
            match = CONST_RE.match(code)
            if match:
                name = match.group(1)
                raw_value = match.group(2).strip()
                if name.startswith("k") and NUMERIC_RE.match(raw_value):
                    value = normalize_value(raw_value)
                    if PX_NAME_RE.search(name):
                        add("px_constant", name, symbol=name, value=value, line=number)
                    elif (
                        PHOTO_NAME_RE.search(name)
                        and not RELATIVE_NAME_RE.search(name)
                        and abs(float(value)) > 1.0
                    ):
                        add("photometric_constant", name, symbol=name, value=value, line=number)
                    elif WINDOW_NAME_RE.match(name):
                        add("scale_window_constant", name, symbol=name, value=value,
                            line=number)
            if (
                stripped
                and PHOTO_ACCESS_RE.search(stripped)
                and not ("for (" in stripped and "< 256" in stripped)
            ):
                for literal in CMP_LITERAL_RE.finditer(stripped):
                    raw_literal = literal.group(1)
                    if abs(float(raw_literal)) <= 1.0:
                        continue
                    snippet = normalize_snippet(stripped)
                    add("photometric_literal", snippet, snippet=snippet,
                        value=normalize_value(raw_literal), line=number)
                    break
            if SMOOTH_CALL_RE.search(stripped):
                size = SIZE_LITERAL_RE.search(stripped)
                if size:
                    first, second = size.group(1), size.group(2)
                    if int(first) > 1 or int(second) > 1:
                        snippet = normalize_snippet(stripped)
                        add("smoothing_kernel", snippet, snippet=snippet,
                            value=f"{first}x{second}", line=number)
    return sorted(candidates.values(), key=lambda item: (item["file"], item["line"], item["kind"]))


KINDS = (
    "px_constant",
    "photometric_constant",
    "photometric_literal",
    "scale_window_constant",
    "smoothing_kernel",
)
CONSTANT_KINDS = ("px_constant", "photometric_constant", "scale_window_constant")


def entry_key(entry: dict[str, Any]) -> tuple[str, str, str]:
    kind = str(entry.get("kind", ""))
    identity = str(entry.get("symbol") if kind in CONSTANT_KINDS else entry.get("snippet", ""))
    return (str(entry.get("file", "")), kind, identity)


def load_manifest(path: Path) -> dict[str, Any]:
    data = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(data, dict):
        raise TypeError("manifest 需要 {schema_version, entries:[...]}")
    if not isinstance(data.get("entries"), list):
        raise TypeError("manifest 需要 {schema_version, entries:[...]}")
    return data


def load_calibration_rules(path: Path) -> dict[str, dict[str, Any]]:
    if not path.is_file():
        return {}
    data = json.loads(path.read_text(encoding="utf-8"))
    rules: dict[str, dict[str, Any]] = {}
    for section in ("constexpr_rules", "constexpr_exemptions"):
        for rule in data.get(section, []) or []:
            if isinstance(rule, dict) and rule.get("rule_id"):
                rules[str(rule["rule_id"])] = rule
    return rules


def _valid_observed(observed: Any) -> list[str]:
    problems: list[str] = []
    if not isinstance(observed, dict):
        return ["calibrated 需要 observed 分布对象 {p25, median, n_pos, n_neg}"]
    required = ("p25", "median", "n_pos", "n_neg")
    missing = [key for key in required if not isinstance(observed.get(key), (int, float))]
    if missing:
        return [f"calibrated observed 缺数值字段 {missing}"]
    if observed["p25"] > observed["median"]:
        problems.append("observed.p25 > observed.median")
    if observed["n_pos"] <= 0 or observed["n_neg"] <= 0:
        problems.append("observed.n_pos/n_neg 必须为正数（正负样本都要有）")
    return problems


def check(
    root: Path,
    manifest_path: Path | None = None,
    *,
    strict: bool = False,
    today: _dt.date | None = None,
    legacy_budget: int | None = None,
    calibration_path: Path | None = None,
) -> dict[str, Any]:
    """返回 {failures, warnings, stats, candidates}；不打印/不退出。"""
    root = Path(root).resolve()
    manifest_path = Path(manifest_path) if manifest_path else root / "tools" / "px_threshold_manifest.json"
    calibration_path = (
        Path(calibration_path)
        if calibration_path
        else root / "tools" / "calibration_registry.json"
    )
    budget = LEGACY_BUDGET if legacy_budget is None else legacy_budget
    today = today or _dt.date.today()
    failures: list[str] = []
    warnings: list[str] = []

    manifest = load_manifest(manifest_path)
    entries = manifest["entries"]
    if manifest.get("schema_version") != 1:
        failures.append(f"manifest schema_version 应为 1（实际 {manifest.get('schema_version')!r}）")

    seen_ids: set[str] = set()
    seen_keys: set[tuple[str, str, str]] = set()
    indexed: dict[tuple[str, str, str], dict[str, Any]] = {}
    for entry in entries:
        if not isinstance(entry, dict):
            failures.append("manifest 条目必须是对象")
            continue
        rule_id = str(entry.get("rule_id", ""))
        where = f"manifest[{rule_id or '?'}]"
        if not rule_id:
            failures.append(f"{where}: 缺 rule_id")
        elif rule_id in seen_ids:
            failures.append(f"{where}: rule_id 重复")
        seen_ids.add(rule_id)
        kind = entry.get("kind")
        if kind not in KINDS:
            failures.append(f"{where}: 未知 kind {kind!r}")
            continue
        category = entry.get("category")
        if category not in ALLOWED_CATEGORIES:
            failures.append(f"{where}: 未知 category {category!r}")
        if not entry.get("file"):
            failures.append(f"{where}: 缺 file")
        key = entry_key(entry)
        if key in seen_keys:
            failures.append(f"{where}: 重复登记 {key}")
        seen_keys.add(key)
        indexed[key] = entry

    candidates = collect_candidates(root)
    candidate_keys = {candidate["key"] for candidate in candidates}
    for candidate in candidates:
        entry = indexed.get(candidate["key"])
        where = f"{candidate['file']}:{candidate['line']}"
        if entry is None:
            failures.append(
                f"{where}: 未登记的绝对阈值 [{candidate['kind']}] {candidate.get('symbol') or candidate.get('snippet')}"
                f"（值 {candidate.get('value')}）→ 新绝对 px/luma/chroma 阈值默认拒绝；"
                "相对化或登记 legacy/机械豁免（含 owner/derivation/expiry）"
            )
            continue
        if str(entry.get("value")) != str(candidate.get("value")):
            failures.append(
                f"{where}: 阈值值已变 {entry.get('value')!r} → {candidate.get('value')!r}"
                f"（{entry.get('rule_id')}）；修改阈值需更新清单、C4 证据与报告"
            )
    for key, entry in indexed.items():
        if key not in candidate_keys:
            failures.append(
                f"manifest[{entry.get('rule_id')}]: 过期条目，源码中已无 {key[0]} [{key[1]}] "
                f"{key[2]!r}；请删除条目并下调 LEGACY_BUDGET（只减不增）"
            )

    legacy_entries = [e for e in entries if e.get("category") in LEGACY_CATEGORIES]
    legacy_count = len(legacy_entries)
    if legacy_count > budget:
        failures.append(
            f"legacy 绝对阈值数量 {legacy_count} 超过预算 LEGACY_BUDGET={budget}（只减不增）"
        )

    if strict:
        rules = load_calibration_rules(calibration_path)
        for entry in entries:
            if not isinstance(entry, dict):
                continue
            rule_id = str(entry.get("rule_id", "?"))
            where = f"manifest[{rule_id}]"
            owner = str(entry.get("owner", "")).strip()
            if not owner or owner == "unassigned":
                failures.append(f"{where}: strict 需要 owner（不得 unassigned）")
            derivation = str(entry.get("derivation", "")).strip()
            if not derivation:
                failures.append(f"{where}: strict 需要 derivation（推导/实测/legacy 原因）")
            category = entry.get("category")
            if category in EXEMPT_CATEGORIES and not str(entry.get("why_not_decision", "")).strip():
                failures.append(f"{where}: 机械/运营豁免必须有 why_not_decision")
            expiry = entry.get("expiry")
            try:
                expiry_date = _dt.date.fromisoformat(str(expiry))
            except ValueError:
                expiry_date = None
            if category in LEGACY_CATEGORIES and expiry_date is None:
                failures.append(f"{where}: legacy 条目 strict 需要 expiry（YYYY-MM-DD）")
            if expiry_date is not None and expiry_date < today:
                failures.append(f"{where}: 已过期（{expiry}），请迁移或续期并给证据")
            status = entry.get("status")
            if category in LEGACY_CATEGORIES and status not in ("calibrated", "uncalibrated"):
                failures.append(f"{where}: legacy status 必须是 calibrated/uncalibrated")
            if status == "calibrated":
                for problem in _valid_observed(entry.get("observed")):
                    failures.append(f"{where}: {problem}")
            if not entry.get("unit"):
                failures.append(f"{where}: strict 需要 unit")
            c4_rule_id = entry.get("c4_rule_id")
            if c4_rule_id:
                rule = rules.get(str(c4_rule_id))
                if rule is None:
                    failures.append(f"{where}: c4_rule_id {c4_rule_id} 不在 C4 registry")
                else:
                    source = str(rule.get("source", ""))
                    if source and not source.startswith(str(entry.get("file")) + ":"):
                        failures.append(
                            f"{where}: c4_rule_id {c4_rule_id} 源文件 {source} 与清单 {entry.get('file')} 不一致"
                        )
            elif entry.get("kind") in CONSTANT_KINDS:
                failures.append(f"{where}: strict 要求命名常量登记 C4 rule_id")
            elif str(entry.get("c4_status", "")) != "px_manifest_only":
                failures.append(
                    f"{where}: 无 c4_rule_id 的内联字面量必须标 c4_status=px_manifest_only"
                )
    else:
        for entry in entries:
            if not isinstance(entry, dict):
                continue
            category = entry.get("category")
            if category in EXEMPT_CATEGORIES and not str(entry.get("why_not_decision", "")).strip():
                failures.append(
                    f"manifest[{entry.get('rule_id')}]: 机械/运营豁免必须有 why_not_decision"
                )
            if not str(entry.get("owner", "")).strip():
                failures.append(f"manifest[{entry.get('rule_id')}]: 缺 owner")

    stats = {
        "candidates": len(candidates),
        "entries": len(entries),
        "legacy": legacy_count,
        "legacy_budget": budget,
        "mechanical": sum(1 for e in entries if e.get("category") == "mechanical"),
        "operational_limit": sum(1 for e in entries if e.get("category") == "operational_limit"),
        "format_invariant": sum(1 for e in entries if e.get("category") == "format_invariant"),
        "calibrated": sum(1 for e in entries if e.get("status") == "calibrated"),
        "uncalibrated": sum(1 for e in entries if e.get("status") == "uncalibrated"),
        "by_kind": {
            kind: sum(1 for c in candidates if c["kind"] == kind) for kind in KINDS
        },
    }
    return {
        "failures": failures,
        "warnings": warnings,
        "stats": stats,
        "candidates": candidates,
        "entries": entries,
    }


def main(argv: list[str] | None = None) -> int:
    if hasattr(sys.stdout, "reconfigure"):
        try:
            sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, OSError):  # pragma: no cover
            pass
    parser = argparse.ArgumentParser(
        description="PX-1 绝对 px/luma/chroma 阈值门禁（只读；--strict 供 health）"
    )
    parser.add_argument("--root", default=str(ROOT), help="仓库根（默认脚本上级目录）")
    parser.add_argument("--manifest", default=None, help="px 清单路径（默认 tools/px_threshold_manifest.json）")
    parser.add_argument("--strict", action="store_true", help="要求 evidence/owner/expiry/C4 交叉校验齐全")
    parser.add_argument("--verbose", action="store_true", help="逐条列出候选与分类")
    args = parser.parse_args(argv)
    try:
        result = check(Path(args.root), Path(args.manifest) if args.manifest else None,
                       strict=args.strict)
    except (OSError, ValueError, json.JSONDecodeError) as error:
        print(f"check_px_thresholds: {error}", file=sys.stderr)
        return 2
    if args.verbose:
        for candidate in result["candidates"]:
            print(f"CAND {candidate['file']}:{candidate['line']} [{candidate['kind']}] "
                  f"{(candidate.get('symbol') or candidate.get('snippet'))} = {candidate['value']}")
        for entry in result["entries"]:
            print(f"ENTRY {entry.get('rule_id')} [{entry.get('category')}] "
                  f"{entry.get('file')} {entry.get('symbol') or entry.get('snippet')}")
    for warning in result["warnings"]:
        print(f"WARN {warning}")
    for failure in result["failures"]:
        print(f"FAIL {failure}")
    stats = result["stats"]
    print(
        "px_thresholds: candidates={candidates} entries={entries} legacy={legacy}/{legacy_budget} "
        "mechanical={mechanical} operational={operational_limit} invariant={format_invariant} "
        "calibrated={calibrated} uncalibrated={uncalibrated} kinds={by_kind}".format(**stats)
    )
    print(f"RESULT px_thresholds: {'PASS' if not result['failures'] else 'FAIL'} "
          f"({len(result['failures'])} failures)")
    return 0 if not result["failures"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
