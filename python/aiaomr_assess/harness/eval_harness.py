"""统一 V/P audit + stitch evaluation harness（"正常方案" Phase 0，不改检测算法）。

输入：
- dump root（`<root>/<unit>/dump/{measure,staff,purify,skeleton}`，由 CLI `--until measure --dump` 产生）；
- truth：`assessment/<class>/<unit>/truth/audit_truth.json` 与 `stitch_truth.json`（小集标注）。

输出：
- per-unit audit 指标：candidate site precision/recall/F1（对 truth 标注）、归一化
  unexplained_ink_rate / site_rate_per_100_symbols / attachment_ratio / explained_coverage
  （优先用 C++ audit.summary，缺失时用 truth 现场计算）、按 kind/guess/benign 分类计数；
- per-unit stitch 指标（V row-mode）：row precision/recall/F1、merge precision、
  unmerged correctness、unique rows（actual vs expected）、按 relation 明细；
- 聚合：按 unit / domain（P_scan / V_video / V_row）/ split（dev / holdout）。

holdout 约定：`HOLDOUT_UNITS` 内的单元只做 test 评估，不参与调参；调参只看 dev split。
用法：
    python -m aiaomr_assess.harness.eval_harness --dump-root build/tmp/eval_runs \
        --json-out build/tmp/eval_harness.json --md-out build/tmp/eval_harness.md
"""
from __future__ import annotations

from ..measure import measure as measure_mod
from ..truth import audit_truth as audit_truth_mod
from ..truth import stitch_truth as stitch_truth_mod
from .harness_audit import (
    _audit_candidate_ink,
    _bbox_center,
    _content_match,
    evaluate_audit,
)
from .harness_cli import main
from .harness_common import (
    _COVERED_RE,
    _DUPLICATE_RE,
    _MERGE_RE,
    _UNMERGED_RE,
    ASSESSMENT,
    DEV_UNITS,
    HARNESS_SCHEMA_VERSION,
    HOLDOUT_UNITS,
    ROOT,
    _f1,
    _iou,
    _ratio,
    _sha256_file,
    all_units,
    domain_of,
    dump_hashes,
    select_units,
    split_of,
)
from .harness_report import (
    _attach_identity,
    _fmt,
    _mean,
    _micro,
    _short,
    aggregate,
    load_unit_inputs,
    render_markdown,
    run_harness,
)
from .harness_stitch import (
    ASSEMBLY_FILE,
    ASSEMBLY_SCHEMA_VERSION,
    _assembly_observation_ids,
    _observation_ref,
    _pair_key,
    _ref,
    assembly_duplicate_leakage,
    evaluate_stitch,
    load_stitch_assembly,
    parse_stitch_actual,
    parse_stitch_actual_from_assembly,
)

__all__ = [
    "ASSEMBLY_FILE", "ASSEMBLY_SCHEMA_VERSION", "ASSESSMENT", "DEV_UNITS", "HARNESS_SCHEMA_VERSION", "HOLDOUT_UNITS",
    "ROOT", "_COVERED_RE", "_DUPLICATE_RE", "_MERGE_RE", "_UNMERGED_RE", "_assembly_observation_ids",
    "_attach_identity", "_audit_candidate_ink", "_bbox_center", "_content_match", "_f1", "_fmt",
    "_iou", "_mean", "_micro", "_observation_ref", "_pair_key", "_ratio",
    "_ref", "_sha256_file", "_short", "aggregate", "all_units", "assembly_duplicate_leakage", "audit_truth_mod",
    "domain_of", "dump_hashes", "evaluate_audit", "evaluate_stitch", "load_stitch_assembly", "load_unit_inputs",
    "main", "measure_mod", "parse_stitch_actual", "parse_stitch_actual_from_assembly", "render_markdown", "run_harness",
    "select_units", "split_of", "stitch_truth_mod",
]


if __name__ == "__main__":
    raise SystemExit(main())
