"""measure truth 门面：逐小节 beats/notes（TAB 语义；`.gp`、alphaTab JSON 或用户手写 JSON）。

口径（docs/archive/plan/20261117measure_plan.md §6.2）：

- tick 以「拍」为基准：expected 固定 `ticks_per_beat = 480`（quarter=480）；JSON truth 原生
  960/quarter 在 loader 统一缩放到 480，GP7 reader 直接按 480 输出；C++ 侧若用别的分辨率，
  assessment loader 会用小节总时值反推并归一化。
- `tick` 为小节内相对 tick（0 起），`duration_ticks` 为实际时长（附点 ×1.5，连音/三连音按
  tuplet 折算）；本语料 tuplet 仅在 staff_gallery。
- 弦号按计划统一成 TAB 语义：**1 = 最低音弦**。GP7 truth 的 String/Fret 由
  `truth/gp7_truth.py` 读回；JSON truth 保持 alphaTab 1=最低弦口径。
- 空小节段（多小节休止）在 truth 里是 N 个全休止小节；expected 把它压成 skeleton 的显示格
  （`multi_rest_count=N`，M3 对该格返回空 beats，展开由 M4 负责），与 skeleton expected 的
  `display_model`/`truth_scope` 保持一致。
- tie：延续音的 `tie_in` 与前一音的 `tie_out`（跨小节也连）；GP7 由 Tie origin/destination 读回。
- 奏法：slides 列表（无则省略）、hammer bool（无则省略）；来自 truth 的 Slide flags/HopoOrigin。

本模块只读 truth，不读图片、不猜图上没有的东西。
"""
from __future__ import annotations

from ..truth import truth as structure_truth
from .measure_truth_build import (
    backfill_measure_expected_trace,
    build_expected_cells,
    build_measure_expected,
)
from .measure_truth_load import (
    LAYER,
    ROOT,
    TICKS_PER_BEAT,
    MeasureTruth,
    MeasureTruthError,
    load_measure_truth,
    resolve_truth_path,
)

__all__ = [
    "LAYER",
    "ROOT",
    "TICKS_PER_BEAT",
    "MeasureTruth",
    "MeasureTruthError",
    "backfill_measure_expected_trace",
    "build_expected_cells",
    "build_measure_expected",
    "load_measure_truth",
    "resolve_truth_path",
    "structure_truth",
]
