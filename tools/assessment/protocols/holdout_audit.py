#!/usr/bin/env python3
"""C1 holdout 就绪度审计（CAL-1）：只读盘点真 GP5 truth 的 holdout，不伪造 truth。

目标（threshold_policy §3）：独立于 dev/C3 的真 GP5 holdout **P≥2、V≥1、S≥1**。
当前仓库：`HOLDOUT_UNITS` 的 da_shi/stay_with_me/yuai 都是 `manifest.truth=null`，
只有 audit/stitch truth（da_shi 两者、stay/yuai 仅 audit）；5 个 GP5 truth 单元全在
`DEV_UNITS`；S 类无评估单元 → 本审计应报 `satisfied=false`（P 0/2、V 0/1、S 0/1）。

只读 `assessment/<P|V|S>/<id>/manifest.json` 与 truth 文件魔数；不跑 CLI、不评估、不写文件。
`--strict`：未满足 C1 计数时 exit 1（当前会红，**暂不接入 health**；待 holdout 采集/冻结后
再接入，见 `docs/review/20261214_audit_evidence/calibration/holdout_plan.md`）。

用法：
    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/holdout_audit.py
    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/holdout_audit.py --json --strict
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

try:
    from common import ROOT
    from aiaomr_assess.harness.harness_common import DEV_UNITS, HOLDOUT_UNITS
except ImportError:  # pragma: no cover - 包方式导入
    from .common import ROOT
    from aiaomr_assess.harness.harness_common import DEV_UNITS, HOLDOUT_UNITS


CLASSES = ("P", "V", "S")
REQUIRED = {"P": 2, "V": 1, "S": 1}
GP5_MAGIC = b"FICHIER GUITAR PRO"


def _read_manifest(unit: Path) -> dict[str, Any] | None:
    path = unit / "manifest.json"
    if not path.is_file():
        return None
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    return data if isinstance(data, dict) else None


def _truth_info(unit: Path, manifest: dict[str, Any]) -> dict[str, Any]:
    truth = manifest.get("truth")
    info: dict[str, Any] = {
        "declared": truth is not None,
        "type": None,
        "path": None,
        "exists": False,
        "gp5_magic": False,
        "staff_truth": bool((manifest.get("staff_truth") or {}).get("truth")),
        "expected_measure": (unit / "expected" / "measure.json").is_file(),
        "audit_truth": (unit / "truth" / "audit_truth.json").is_file(),
        "stitch_truth": (unit / "truth" / "stitch_truth.json").is_file(),
    }
    if isinstance(truth, dict):
        info["type"] = truth.get("type")
        info["path"] = truth.get("path")
        rel = truth.get("path")
        if isinstance(rel, str) and rel:
            truth_path = unit / rel
            info["exists"] = truth_path.is_file()
            if info["exists"] and info["type"] == "gp5":
                try:
                    with truth_path.open("rb") as handle:
                        # GP5 文件以长度字节（0x18）+ "FICHIER GUITAR PRO v5.10" 开头，
                        # 与 check_units.py 同口径：魔数出现在头部前 64 字节内。
                        info["gp5_magic"] = GP5_MAGIC in handle.read(64)
                except OSError:
                    info["gp5_magic"] = False
    return info


def scan_holdout(
    root: Path | str = ROOT,
    *,
    holdout_units: tuple[str, ...] | list[str] | None = None,
    dev_units: tuple[str, ...] | list[str] | None = None,
) -> dict[str, Any]:
    """只读扫描：返回各 class 的 C1 计数、缺口与逐单元真值状态。"""
    root = Path(root)
    holdout_set = set(holdout_units if holdout_units is not None else HOLDOUT_UNITS)
    dev_set = set(dev_units if dev_units is not None else DEV_UNITS)
    assessment = root / "assessment"
    units: list[dict[str, Any]] = []
    for cls in CLASSES:
        class_dir = assessment / cls
        if not class_dir.is_dir():
            continue
        for unit in sorted(path for path in class_dir.iterdir() if path.is_dir()):
            manifest = _read_manifest(unit)
            if manifest is None:
                continue
            unit_id = str(manifest.get("id") or unit.name)
            split = "holdout" if unit_id in holdout_set else (
                "dev" if unit_id in dev_set else "unlisted")
            truth = _truth_info(unit, manifest)
            has_gp5 = truth["exists"] and truth["type"] == "gp5" and truth["gp5_magic"]
            units.append({
                "unit": unit_id,
                "class": cls,
                "split": split,
                "truth": truth,
                "has_gp5_truth": has_gp5,
                "c1_eligible": split == "holdout" and has_gp5,
                "issues": _issues(unit_id, split, truth, has_gp5),
            })
    counts = {cls: sum(1 for item in units if item["class"] == cls and item["c1_eligible"])
              for cls in CLASSES}
    deficit = {cls: max(0, REQUIRED[cls] - counts[cls]) for cls in CLASSES}
    holdout_only = [item for item in units if item["split"] == "holdout"]
    return {
        "schema_version": 1,
        "kind": "c1_holdout_readiness",
        "requirements": dict(REQUIRED),
        "counts": counts,
        "deficit": deficit,
        "satisfied": all(deficit[cls] == 0 for cls in CLASSES),
        "holdout_units": [
            {
                "unit": item["unit"],
                "class": item["class"],
                "has_gp5_truth": item["has_gp5_truth"],
                "audit_truth": item["truth"]["audit_truth"],
                "stitch_truth": item["truth"]["stitch_truth"],
                "staff_truth": item["truth"]["staff_truth"],
                "expected_measure": item["truth"]["expected_measure"],
                "truth_type": item["truth"]["type"],
            }
            for item in holdout_only
        ],
        "dev_gp5_units": [
            item["unit"] for item in units
            if item["split"] == "dev" and item["has_gp5_truth"]
        ],
        "units": units,
        "note": (
            "C1 计数只看 split=holdout 且真 GP5 truth（.gp5 魔数通过）的单元；audit/stitch truth "
            "不算准确率。当前 holdout 仅 audit/stitch 最小 truth；S 无单元。未满足时不得声称"
            "已解决泛化，也不得把 dev/C3 通过当 holdout。"
        ),
    }


def _issues(unit_id: str, split: str, truth: dict[str, Any], has_gp5: bool) -> list[str]:
    issues: list[str] = []
    if split == "holdout":
        if not truth["declared"]:
            issues.append("manifest.truth=null（holdout 无真 GP5 truth）")
        elif not has_gp5:
            issues.append("truth 声明非有效 .gp5（缺文件/非 gp5/魔数失败）")
        if not truth["staff_truth"]:
            issues.append("无 staff_symbols_truth")
        if not truth["expected_measure"]:
            issues.append("无 expected/measure.json")
        if truth["audit_truth"] or truth["stitch_truth"]:
            issues.append("仅有 audit/stitch truth（只作观测，不算准确率）")
    return issues


def render_text(result: dict[str, Any]) -> str:
    counts = result["counts"]
    deficit = result["deficit"]
    lines = [
        "C1 holdout readiness: "
        + " ".join(f"{cls}={counts[cls]}/{REQUIRED[cls]}" for cls in CLASSES)
        + f" satisfied={result['satisfied']} deficit={deficit}",
    ]
    if result["holdout_units"]:
        lines.append("HOLDOUT_UNITS truth status:")
        for item in result["holdout_units"]:
            flags = ",".join(
                name for name in ("audit_truth", "stitch_truth", "staff_truth", "expected_measure")
                if item[name]
            ) or "none"
            lines.append(
                f"  {item['class']}/{item['unit']}: gp5_truth={item['has_gp5_truth']} "
                f"truth_type={item['truth_type']} present={flags}"
            )
    else:
        lines.append("HOLDOUT_UNITS: (none)")
    lines.append(
        "dev GP5 truth units (cannot serve as holdout): "
        + (", ".join(result["dev_gp5_units"]) or "none")
    )
    for cls in CLASSES:
        if deficit[cls]:
            lines.append(f"  deficit {cls}: need {deficit[cls]} more true-GP5 holdout unit(s)")
    lines.append(
        "note: audit/stitch truth 不算准确率；C1 未满足 → C3/多尺度网格只作回归；"
        "规格见 holdout_plan.md；当前 --strict 预期 exit 1，不接入 health。"
    )
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    parser = argparse.ArgumentParser(description="C1 holdout readiness audit (read-only)")
    parser.add_argument("--root", default=str(ROOT))
    parser.add_argument("--json", action="store_true", help="print single-line JSON")
    parser.add_argument("--strict", action="store_true",
                        help="exit 1 when C1 requirements (P>=2,V>=1,S>=1) are not met")
    args = parser.parse_args(argv)
    try:
        result = scan_holdout(Path(args.root))
    except (OSError, ValueError, KeyError) as error:
        print(f"holdout_audit: {error}", file=sys.stderr)
        return 2
    if args.json:
        print(json.dumps(result, ensure_ascii=False, separators=(",", ":")))
    else:
        print(render_text(result))
    if args.strict and not result["satisfied"]:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
